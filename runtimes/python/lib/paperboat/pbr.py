"""The Paperboat container, `.pbr` (docs/pbr/container.md): read and write it, as a zip or a folder.

    from paperboat import pbr
    with pbr.open("runs/motor-step.pbr") as c:
        c.kind, c.manifest["title"], c.parts            # what it is, the manifest as TOML values, every part
        header, rows = c.csv("tables/main.csv")          # a table, row by row: a missing cell is None
        c.check("tables/main.csv")                       # "ok", "wrong" or "unchecked"

    w = pbr.Writer("out.pbr", {"kind": "results", "kind_version": "1.0", "created": ..., "origin": {...}})
    w.add("tables/main.csv", "t,x\\n0,1\\n", type="text/csv", role="table")
    w.close()                                            # the zip, or w.close(form="folder")

A reader refuses what the container's rules refuse (Refused, its `reason` one of the conformance words: not-container,
path, link, method, version) and flags the rest: a part not listed, a hash that doesn't match, what a newer minor
added (`unknown`). The kinds this library knows (results, paperboat.results) are read as their kind; any other opens
as a container only. The standard library only.

In a session ($PAPERBOAT_PBR) a file of the project is read through the pbr service (_service.py): the same values.
"""

import builtins
import copy
import datetime
import hashlib
import io
import json
import math
import os
import platform
import re
import shutil
import socket
import sys
import tomllib
import unicodedata
import zipfile

VERSION = '1.0'  # what a new file says: a writer writes the lowest version that has what the file uses
VERSION_READ = '1.1'  # the container's spec this library knows; an edit mark makes a file 1.1
MAJOR = 1
MANIFEST = 'manifest.toml'
MANIFEST_LIMIT = 16 << 20


class PbrError(ValueError):
    """A container, a part or a value that breaks the container's rules."""


class Refused(PbrError):
    """A reader refuses the file. `reason`: not-container, path, link, method or version (with `needs`)."""

    def __init__(self, reason, message, path=None, needs=None):
        super().__init__(message)
        self.reason, self.path, self.needs = reason, path, needs


# ---- numbers (container.md 3.3) ----

def format_double(x):
    """A double in the one spelling every writer gives it: the shortest round trip, laid out as ECMAScript's
    Number.prototype.toString lays it out, with -0, NaN, Inf and -Inf."""
    x = float(x)
    if math.isnan(x):
        return 'NaN'
    if math.isinf(x):
        return 'Inf' if x > 0 else '-Inf'
    sign = '-' if math.copysign(1.0, x) < 0 else ''
    if x == 0:
        return sign + '0'
    mantissa, _, exp = repr(abs(x)).partition('e')  # repr gives the shortest digits that round-trip
    whole, _, frac = mantissa.partition('.')
    all_digits = whole + frac
    digits = all_digits.lstrip('0')
    n = len(whole) + int(exp or 0) - (len(all_digits) - len(digits))  # the value is 0.digits x 10^n
    digits = digits.rstrip('0')
    k = len(digits)
    if k <= n <= 21:
        s = digits + '0' * (n - k)
    elif 0 < n <= 21:
        s = digits[:n] + '.' + digits[n:]
    elif -6 < n <= 0:
        s = '0.' + '0' * -n + digits
    else:
        e = n - 1
        s = digits[0] + ('.' + digits[1:] if k > 1 else '') + 'e' + ('+' if e >= 0 else '-') + str(abs(e))
    return sign + s


_NUMBER = re.compile(r'[+-]?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?', re.ASCII)
_SPECIAL = re.compile(r'[+-]?(nan|inf|infinity)', re.IGNORECASE | re.ASCII)


def parse_double(text):
    """A cell's text to a double, correctly rounded; PbrError for what a reader refuses (a space, a hex float, an
    empty cell, ...)."""
    if text is not None:
        if _SPECIAL.fullmatch(text):
            if text.lstrip('+-').lower() == 'nan':
                return math.nan
            return -math.inf if text.startswith('-') else math.inf
        if _NUMBER.fullmatch(text):
            return float(text)
    raise PbrError(f'not a number: {text!r}')


I64_MIN, I64_MAX = -(1 << 63), (1 << 63) - 1
_INTEGER = re.compile(r'-?[0-9]+', re.ASCII)


def parse_i64(text):
    if text is None or not _INTEGER.fullmatch(text) or not I64_MIN <= int(text) <= I64_MAX:
        raise PbrError(f'not an i64: {text!r}')
    return int(text)


def parse_bool(text):
    if text == '0':
        return False
    if text == '1':
        return True
    raise PbrError(f'not a bool (0 or 1): {text!r}')


_OFFSET_TIME = re.compile(r'\d{4}-\d\d-\d\d[Tt ]\d\d:\d\d:\d\d(\.\d+)?([Zz]|[+-]\d\d:\d\d)')


def format_time(value):
    """A date and time, or its RFC 3339 text, as a writer spells it (container.md 2.7): in UTC with Z, whole seconds
    without a fraction, else milliseconds as three digits. One without an offset has no Z; any other text is as it is."""
    if isinstance(value, str):
        if not _OFFSET_TIME.fullmatch(value):
            return value
        value = datetime.datetime.fromisoformat(value.upper().replace('Z', '+00:00'))
    if value.tzinfo is not None:
        value = value.astimezone(datetime.timezone.utc)
    ms = value.microsecond // 1000
    return value.strftime('%Y-%m-%dT%H:%M:%S') + (f'.{ms:03}' if ms else '') + ('Z' if value.tzinfo is not None else '')


# ---- the CSV dialect (container.md 3.1, 3.4) ----

def format_cell(value):
    """One cell: None is missing (an empty cell); text is quoted only when it must be, the empty string as ""."""
    if value is None:
        return ''
    if value == '' or any(c in value for c in ',"\r\n') or value[0] == ' ' or value[-1] == ' ':
        return '"' + value.replace('"', '""') + '"'
    return value


def format_row(cells):
    return ','.join(format_cell(c) for c in cells) + '\n'


def iter_csv(lines):
    """Rows of cells from lines of text (each with its line end); an empty unquoted cell is None, \\r\\n is \\n."""
    row, cell, quoted, state = [], [], False, 0  # state: 0 a cell's start, 1 in a bare cell, 2 in quotes, 3 a quote in quotes
    for line in lines:
        if line.endswith('\r\n'):
            line = line[:-2] + '\n'
        if state == 0 and not row and '"' not in line:  # the fast path: a whole row with no quote
            body = line[:-1] if line.endswith('\n') else line
            yield [c if c else None for c in body.split(',')]
            continue
        for ch in line:
            if state in (0, 1):
                if ch == ',' or ch == '\n':
                    row.append(''.join(cell) if quoted or cell else None)
                    cell, quoted, state = [], False, 0
                    if ch == '\n':
                        yield row
                        row = []
                elif ch == '"':
                    if state == 1:
                        raise PbrError(f'a quote inside a bare cell: {"".join(cell)!r}')
                    quoted, state = True, 2
                else:
                    cell.append(ch)
                    state = 1
            elif state == 2:
                if ch == '"':
                    state = 3
                else:
                    cell.append(ch)
            elif ch == '"':  # state 3: a doubled quote
                cell.append('"')
                state = 2
            elif ch == ',' or ch == '\n':
                row.append(''.join(cell))
                cell, quoted, state = [], False, 0
                if ch == '\n':
                    yield row
                    row = []
            else:
                raise PbrError(f'text after a closing quote: {"".join(cell)!r}')
    if state == 2:
        raise PbrError('a quoted cell is not closed')
    if row or state != 0:
        row.append(''.join(cell) if quoted or cell else None)
        yield row


# ---- paths (container.md 1.2) ----

_RESERVED = re.compile(r'(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?', re.IGNORECASE)
_BAD_CHARS = re.compile(r'[\\:<>"|?*\x00-\x1f\x7f]')


def path_problem(path):
    """Why a part's path breaks the container's rules, or None."""
    if not path or path.startswith('/'):
        return 'an absolute or empty path'
    if not unicodedata.is_normalized('NFC', path):
        return 'not in Unicode NFC'
    if len(path.encode('utf-8', 'surrogateescape')) > 255:
        return 'longer than 255 bytes'
    if _BAD_CHARS.search(path):
        return 'a character a path may not hold'
    for name in path.split('/'):
        if name in ('', '.', '..'):
            return f'a name {name!r}'
        if _RESERVED.fullmatch(name):
            return f'a name Windows reserves, {name!r}'
        if name[-1] in ' .':
            return f'a name ending in a space or a dot, {name!r}'
    return None


def check_paths(paths):
    """Refuse a path that breaks the rules, or two that differ only by case."""
    seen = {}
    for p in paths:
        problem = path_problem(p)
        if problem:
            raise Refused('path', f'{p}: {problem}', path=p)
        low = p.lower()
        if low in seen:
            raise Refused('path', f'{p} and {seen[low]} differ only by case', path=p)
        seen[low] = p


# ---- media types (container.md 1.3) ----

_TEXT_TYPE = re.compile(r'(text/.*|application/(toml|json|x-ndjson)|image/svg\+xml|.*\+(json|xml))')


def is_text(media_type):
    return bool(_TEXT_TYPE.fullmatch(media_type or ''))


_TYPES = {'.csv': 'text/csv', '.toml': 'application/toml', '.json': 'application/json',
          '.ndjson': 'application/x-ndjson', '.svg': 'image/svg+xml'}


def media_type(path):
    """The media type a writer gives a copied source by its extension; text/plain for any other (results.md)."""
    return _TYPES.get(os.path.splitext(path)[1].lower(), 'text/plain')


# ---- the canonical manifest (container.md 2.7) ----

# The keys the container names, in its order: a writer writes them so, a reader counts the others as unknown.
CONTAINER_KEYS = {
    (): ['format', 'kind', 'version', 'kind_version', 'state', 'created', 'title', 'description', 'origin',
         'environment', 'source', 'component', 'seed', 'part', 'edit'],
    ('origin',): ['app', 'app_version', 'engine_version', 'paperboat_version', 'saved'],
    ('environment',): ['os', 'os_version', 'arch', 'cpu', 'cores'],
    ('source',): ['path', 'role', 'sha256', 'bytes', 'copied'],
    ('component',): ['kind', 'name', 'version', 'sha256'],
    ('seed',): ['path', 'value'],
    ('part',): ['path', 'type', 'bytes', 'sha256', 'role'],
    ('edit',): ['at', 'app', 'app_version', 'via', 'by', 'account', 'what', 'summary', 'note', 'undoes', 'from',
                'parts', 'before', 'after', 'spans', 'undo'],
}
CONTAINER_ROLES = {'source', 'log', 'extension', 'undo'}


class Kind:
    """What the library knows of a kind: its major and minor, its part roles, its section's keys in order (a path of
    keys, the kind's name first, to the keys in order), the sections written inline though they sit directly inside
    the kind's table, and what a reader of it counts as unknown (unknown(container) -> list of words)."""

    def __init__(self, name, version, roles, keys, inline=(), unknown=None):
        self.name, self.version, self.roles, self.keys = name, version, set(roles), keys
        self.major, self.minor = (int(x) for x in version.split('.'))
        self.inline, self.unknown = set(inline), unknown


KINDS = {}


def register(kind):
    KINDS[kind.name] = kind


def _kinds():
    if 'results' not in KINDS:
        from . import results  # noqa: F401, PLC0415: registers the results kind
    return KINDS


_BARE_KEY = re.compile(r'[A-Za-z0-9_-]+', re.ASCII)
_ESCAPES = {'"': '\\"', '\\': '\\\\', '\b': '\\b', '\t': '\\t', '\n': '\\n', '\f': '\\f', '\r': '\\r'}


def _string(s):
    out = []
    for c in s:
        if c in _ESCAPES:
            out.append(_ESCAPES[c])
        elif c < ' ' or c == '\x7f':
            out.append('\\u%04X' % ord(c))
        else:
            out.append(c)
    return '"' + ''.join(out) + '"'


def _key(k):
    return k if _BARE_KEY.fullmatch(k) else _string(k)


def toml_double(x):
    """A double in a manifest: the canonical spelling, .0 on a whole number, nan, inf and -inf."""
    s = format_double(x)
    s = {'NaN': 'nan', 'Inf': 'inf', '-Inf': '-inf'}.get(s, s)
    if s[-1].isdigit() and '.' not in s and 'e' not in s:
        s += '.0'
    return s


def _value(v, path, order):
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, int):
        if not I64_MIN <= v <= I64_MAX:
            raise PbrError(f'{".".join(path)}: {v} is past TOML\'s integers: give it as a string of digits')
        return str(v)
    if isinstance(v, float):
        return toml_double(v)
    if isinstance(v, str):
        return _string(v)
    if isinstance(v, datetime.datetime):
        return format_time(v)
    if isinstance(v, (datetime.date, datetime.time)):
        return v.isoformat()
    if isinstance(v, (list, tuple)):
        return '[' + ', '.join(_value(x, path, order) for x in v) + ']'
    if isinstance(v, dict):
        if not v:
            return '{}'
        return '{ ' + ', '.join(f'{_key(k)} = {_value(v[k], path + (k,), order)}'
                                for k in _ordered(v, path, order)) + ' }'
    raise PbrError(f'{".".join(path)}: a {type(v).__name__} has no TOML form')


def _ordered(table, path, order, last=()):
    known = order.get(path, [])
    keys = [k for k in known if k in table]
    keys += [k for k in table if k not in known and k not in last]
    return keys + [k for k in last if k in table and k not in known]


def _is_tables(v):
    return isinstance(v, (list, tuple)) and len(v) > 0 and all(isinstance(x, dict) for x in v)


def dump_manifest(manifest, kind=None):
    """The canonical text of a manifest (container.md 2.7), or of a fragment of one that an edit keeps (2.8), its
    `absent` first. `kind` (a Kind) gives its section's order; without it the kind's keys come in the order given."""
    order = dict(CONTAINER_KEYS)
    name = manifest.get('kind') or (kind.name if kind else None)
    order[()] = ([] if 'kind' in manifest else ['absent']) + CONTAINER_KEYS[()] + ([name] if name else [])
    inline = set()
    if kind is not None:
        order.update(kind.keys)
        inline = {(kind.name, k) for k in kind.inline}
    lines = []

    def header(title, array):
        if lines:
            lines.append('')
        lines.append(('[[%s]]' if array else '[%s]') % '.'.join(_key(t) for t in title))

    def own_header(v, path, depth, headed):
        """A table, or an array of tables, at the top level or directly inside a top-level table gets a header."""
        return depth < 2 and not headed and path not in inline and (isinstance(v, dict) or _is_tables(v))

    def body(table, path, depth, headed):
        """A table's key = value lines, then its sub-tables with their headers. depth 0 is the top level."""
        subs = []
        for k in _ordered(table, path, order, last=('extensions',) if depth == 0 else ()):
            if own_header(table[k], path + (k,), depth, headed):
                subs.append(k)
            else:
                lines.append(f'{_key(k)} = {_value(table[k], path + (k,), order)}')
        for k in subs:
            v = table[k]
            if isinstance(v, dict):
                if not v or any(not own_header(x, path + (k, kk), depth + 1, False) for kk, x in v.items()):
                    header(path + (k,), False)
                body(v, path + (k,), depth + 1, headed=False)
            else:
                items = sorted(v, key=lambda p: str(p.get('path', '')).encode()) if path + (k,) == ('part',) else v
                for item in items:
                    header(path + (k,), True)
                    body(item, path + (k,), depth + 1, headed=True)

    body(manifest, (), 0, headed=False)
    return '\n'.join(lines) + '\n'


# ---- the edit marks (container.md 2.8) ----

def marks(manifest):
    """The file's edit marks, oldest first: each [[edit]] entry with `n`, its number from 1, `in_force` (no later mark
    in force undoes it) and `undoable` (it may be undone now)."""
    edits = manifest.get('edit')
    edits = edits if isinstance(edits, list) else []
    out = [dict(e if isinstance(e, dict) else {}, n=n) for n, e in enumerate(edits, 1)]
    for i in reversed(range(len(out))):  # it depends only on those after it
        out[i]['in_force'] = not any(m['in_force'] and m.get('what') == 'undo' and m.get('undoes') == i + 1
                                     for m in out[i + 1:])
    for i, m in enumerate(out):
        after = [x for x in out[i + 1:] if x['in_force']]
        m['undoable'] = (m['in_force'] and 'undo' in m and m.get('what') != 'subset'
                         and not (after if m.get('what') == 'undo' else [x for x in after if x.get('what') != 'undo']))
    return out


def edited(marks):
    """Whether the file shows as Edited: a mark in force that changed its data (one of an unknown `what` did)."""
    return any(m['in_force'] and m.get('what') not in ('meta', 'parts', 'undo') for m in marks)


def stamp():
    """Who writes a mark and when: `at`, `via` (this library, by its Python) and `by` (user@host, or "unknown")."""
    try:
        import pwd  # noqa: PLC0415: a Unix module
        by = f'{pwd.getpwuid(os.getuid()).pw_name}@{socket.gethostname()}'
    except (ImportError, KeyError, OSError):
        by = 'unknown'
    return {'at': datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0),
            'via': f'python {platform.python_version()}', 'by': by if by[-1] != '@' else 'unknown'}


def _at(table, path):
    """The value at a path of keys and True, or None and False."""
    for key in path:
        if not isinstance(table, dict) or key not in table:
            return None, False
        table = table[key]
    return table, True


def _put(table, path, value):
    for key in path[:-1]:
        table = table.setdefault(key, {})
    table[path[-1]] = value


def _summary(before, words):
    """"Changed title, description": the words `before` has not, after those it has."""
    lead = 'Changed '
    head, found, said = before.rpartition(lead)
    if found and (not head or head.endswith('; ')):
        said = said.split(', ') if said else []
    else:
        head, said = before + '; ' if before else '', []
    return head + lead + ', '.join(said + [w for w in dict.fromkeys(words) if w not in said])


def mark_meta(c, manifest, was, changed, app='script', app_version=None, note=None):
    """Leaves the mark of a change of the title, the description or the like: `changed` is [(path of keys, its word in
    the summary)], `was` the manifest before it. It joins the mark before when that one is of the same app and person,
    and keeps the oldest values of both. Returns the parts it writes, as rewrite's `add` takes them."""
    edits = manifest.setdefault('edit', [])
    if not isinstance(edits, list):
        raise PbrError("the manifest's edit is not a list of marks")
    who, fragment, n = stamp(), {}, len(edits)

    def record(n):
        return f'edits/{n}.ndjson', f'edits/{n}/{MANIFEST}', f'{{"do":"manifest","from":"edits/{n}/{MANIFEST}"}}\n'

    path, kept, text = record(n)
    last = edits[-1] if edits and isinstance(edits[-1], dict) else {}
    merge = (last.get('what') == 'meta' and (last.get('app'), last.get('by'), last.get('undo')) == (app, who['by'], path)
             and path in c.parts and kept in c.parts and c.read(path) == text.encode())
    if merge:
        fragment = parse_manifest(c.read(kept))
    else:
        path, kept, text = record(n + 1)
        last = {'app': app, 'by': who['by'], 'what': 'meta', 'undo': path}
        edits.append(last)
    last.update(at=who['at'], via=who['via'], summary=_summary(last.get('summary', ''), [w for _, w in changed]))
    last.pop('app_version', None)
    last.update({k: v for k, v in (('app_version', app_version), ('note', note)) if v})

    absent = fragment.pop('absent', [])
    for keys, _ in changed:
        name = '.'.join(keys)
        if name in absent or _at(fragment, keys)[1]:
            continue
        old, there = _at(was, keys)
        if there:
            _put(fragment, keys, copy.deepcopy(old))
        else:
            absent.append(name)
    if absent:
        fragment['absent'] = absent
    if _major_minor(manifest.get('version'), 'version')[1] < 1:
        manifest['version'] = VERSION_READ
    return {path: {'data': text, 'type': 'application/x-ndjson', 'role': 'undo'},
            kept: {'data': dump_manifest(fragment, c.kind_spec), 'type': 'application/toml', 'role': 'undo'}}


# ---- reading ----

# TOML 1.0's strings and comments, to look at what is between them.
_TOML_STRING = re.compile(r'"""(?:\\.|[^\\])*?"{3,5}|\'\'\'.*?\'{3,5}|"(?:\\.|[^"\\\n])*"|\'[^\'\n]*\'|#[^\n]*',
                          re.DOTALL)
_TOML_1_1 = re.compile(r'(?<![\d:+-])\d\d:\d\d(?![\d:])')  # a time without seconds


def parse_manifest(data):
    """The values of a manifest's bytes. A manifest is TOML 1.0: what only 1.1 has, which tomllib takes from Python 3.15
    on, is refused as it was before."""
    text = data.decode('utf-8')
    m = tomllib.loads(text)
    if sys.version_info >= (3, 15):
        def bare(found):
            if found[0][0] == '"' and {'e', 'x'} & set(re.findall(r'\\(.)', found[0], re.DOTALL)):
                raise tomllib.TOMLDecodeError(f'{found[0]} has an escape of TOML 1.1', text, found.start())
            return '' if found[0][0] == '#' else '""'

        rest, inside = _TOML_STRING.sub(bare, text), []
        for found in re.finditer(r'[][{}\n]|,(?=\s*\})', rest):
            if found[0] in '[{':
                inside.append(found[0])
            elif found[0] in ']}':
                inside.pop()
            elif inside[-1:] == ['{']:
                raise tomllib.TOMLDecodeError('an inline table of TOML 1.1', rest, found.start())
        if found := _TOML_1_1.search(rest):
            raise tomllib.TOMLDecodeError('a time without seconds, of TOML 1.1', rest, found.start())
    return m


class Part:
    """A file in the container: `path`, `listed` (in [[part]]), and from its entry `type`, `role`, `bytes`, `sha256`
    and `entry` (every key of it)."""

    def __init__(self, path, entry):
        self.path, self.listed, self.entry = path, entry is not None, entry or {}
        self.type, self.role = self.entry.get('type'), self.entry.get('role')
        self.bytes, self.sha256 = self.entry.get('bytes'), self.entry.get('sha256')

    @property
    def text(self):
        return self.type is None or is_text(self.type)

    def __repr__(self):
        return f'Part({self.path!r}, {self.type!r}, listed={self.listed})'


def _major_minor(v, what):
    m = re.fullmatch(r'([0-9]+)\.([0-9]+)', v) if isinstance(v, str) else None
    if not m:
        raise Refused('not-container', f'{what} is {v!r}, not "major.minor"')
    return int(m.group(1)), int(m.group(2))


class Rows:
    """A CSV part's rows after its header, read as they are needed; closes its stream at the end or on close()."""

    def __init__(self, path, stream):
        self.path, self._stream, self._rows = path, stream, iter_csv(stream)
        self.header, self._n = next(self._rows, None), 1
        if self.header is None:
            self.close()
            raise PbrError(f'{path}: no header')

    def __iter__(self):
        return self

    def __next__(self):
        try:
            row = next(self._rows)
        except StopIteration:
            self.close()
            raise
        except PbrError as e:
            self.close()
            raise PbrError(f'{self.path}, row {self._n + 1}: {e}') from None
        self._n += 1
        if len(row) != len(self.header):
            self.close()
            raise PbrError(f'{self.path}, row {self._n}: {len(row)} cells, the header has {len(self.header)}')
        return row

    def close(self):
        self._stream.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


class Container:
    """A container opened for reading, from a zip or a folder. Use open()."""

    def __init__(self, source):
        self.source = os.fspath(source)
        self._zip, self._entries = None, {}
        self.form = 'folder' if os.path.isdir(self.source) else 'zip'
        try:
            if self._open_session():
                pass
            elif self.form == 'folder':
                self._open_folder()
            else:
                self._open_zip()
            self._read_manifest()
        except BaseException:
            self.close()
            raise

    def _open_session(self):
        """Through the session's socket to the pbr service, when it reaches the file. What the service refuses the
        library then refuses itself, with its own reason."""
        from . import _service  # noqa: PLC0415: it imports this module

        self._session = _service.file(self.source, last_link=True)
        if not self._session:
            return False
        try:
            self._was = os.stat(self.source)
            with self._session.of_file('GET', 'manifest', {'as': 'toml'}) as f:
                self._text = f.read()
            with self._session.of_file('GET', 'parts') as f:
                self._entries = {MANIFEST: None} | {p['path']: p for p in json.load(f)['parts']}
        except (OSError, PbrError):
            self._session = None
            return False
        return True

    def _open_folder(self):
        names = []
        for base, dirs, files in os.walk(self.source):
            dirs.sort()
            for n in dirs + sorted(files):
                p = os.path.join(base, n)
                rel = os.path.relpath(p, self.source).replace(os.sep, '/')
                if os.path.islink(p):
                    raise Refused('link', f'{rel} is a symbolic link', path=rel)
                if n in files and rel != WRITER:
                    names.append(rel)
        check_paths(names)
        if MANIFEST not in names:
            raise Refused('not-container', f'no {MANIFEST} in {self.source}')
        self._entries = {n: os.path.join(self.source, *n.split('/')) for n in names}

    def _open_zip(self):
        try:
            self._zip = zipfile.ZipFile(self.source)
        except zipfile.BadZipFile as e:
            raise Refused('not-container', f'{self.source}: not a zip: {e}') from None
        infos = sorted(self._zip.infolist(), key=lambda i: i.header_offset)
        if not infos or infos[0].filename != MANIFEST:
            raise Refused('not-container', f'{self.source}: its first entry is not {MANIFEST}')
        names = []
        for info in infos:
            name = info.filename
            if (info.external_attr >> 16) & 0o170000 == 0o120000:
                raise Refused('link', f'{name} is a symbolic link', path=name)
            if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) or info.flag_bits & 1:
                raise Refused('method', f'{name}: compression method {info.compress_type}, or encrypted: only '
                                        'stored and deflated', path=name)
            if name.endswith('/'):  # a directory entry: allowed, means nothing
                continue
            if name in self._entries:
                raise Refused('path', f'{name} is in the zip twice', path=name)
            self._entries[name] = info
            names.append(name)
        check_paths(names)

    def _raw(self, name):
        """A binary stream of an entry's bytes as they are."""
        e = self._entries[name]
        if self._session:
            if name == MANIFEST:
                return io.BytesIO(self._text)
            stream = self._session.of_file('GET', 'part', {'part': name})
            now = os.stat(self.source)  # the service opens the file again for each part
            if self.form == 'zip' and (now.st_ino, now.st_size, now.st_mtime_ns) != \
                    (self._was.st_ino, self._was.st_size, self._was.st_mtime_ns):
                stream.close()
                raise PbrError(f'{self.source} has changed since it was opened: open it again')
            return stream
        return self._zip.open(e) if self._zip else builtins.open(e, 'rb')

    def _read_manifest(self):
        with self._raw(MANIFEST) as f:
            data = f.read(MANIFEST_LIMIT + 1)
        if len(data) > MANIFEST_LIMIT:
            raise Refused('not-container', f'{MANIFEST} is over 16 MiB')
        try:
            m = parse_manifest(data)
        except (UnicodeDecodeError, tomllib.TOMLDecodeError) as e:
            raise Refused('not-container', f'{MANIFEST} is not TOML: {e}') from None
        if m.get('format') != 'paperboat':
            raise Refused('not-container', f'{MANIFEST} does not say format = "paperboat"')
        major, _ = _major_minor(m.get('version'), 'version')
        if major > MAJOR:
            raise Refused('version', f'container {m["version"]}: this reader knows {VERSION_READ}; a newer '
                                     'Paperboat reads it', needs=m['version'])
        if not isinstance(m.get('kind'), str):
            raise Refused('not-container', f'{MANIFEST} has no kind')
        self.manifest = m
        self.kind, self.version, self.state = m['kind'], m['version'], m.get('state')
        self.kind_version = m.get('kind_version')
        self.stopped = self.state == 'writing'
        known = _kinds().get(self.kind)
        kind_major = _major_minor(self.kind_version, 'kind_version')[0]
        self.kind_spec = known if known and kind_major == known.major else None
        self.opens = 'kind' if self.kind_spec else 'container'
        listed = {}
        for p in m.get('part', []):
            if isinstance(p, dict) and isinstance(p.get('path'), str):
                listed[p['path']] = p
        self.edits = marks(m)
        self.edited = edited(self.edits)
        self.parts = {n: Part(n, listed.get(n)) for n in sorted(self._entries, key=lambda s: s.encode()) if n != MANIFEST}
        self.unknown = self._unknown()

    def _unknown(self):
        """What a reader of container 1.1 (and of the kind, when it knows it) doesn't know: kept, and counted."""
        found = []
        m = self.manifest
        top = set(CONTAINER_KEYS[()]) | {self.kind, 'extensions'}
        found += [f'key {k}' for k in m if k not in top]
        for section, keys in CONTAINER_KEYS.items():
            if not section or section == ('part',) and self.opens != 'kind':
                continue  # a part's other keys are its kind's
            value = m.get(section[0])
            items = value if isinstance(value, list) else [value] if isinstance(value, dict) else []
            for i, item in enumerate(items):
                if isinstance(item, dict):
                    where = section[0] + (f'[{i}]' if isinstance(value, list) else '')
                    found += [f'key {where}.{k}' for k in item if k not in keys]
        if self.opens == 'kind':
            roles = CONTAINER_ROLES | self.kind_spec.roles
            found += [f'part {p.path}' for p in self.parts.values()
                      if p.listed and p.role not in roles and not p.path.startswith('extensions/')]
            if self.kind_spec.unknown:
                found += self.kind_spec.unknown(self)
        return found

    # -- parts --

    def open(self, path):
        """A binary stream of a part. In a `writing` container a text part ends at its last whole line."""
        if path not in self._entries:
            raise KeyError(path)
        if self.stopped and self.parts.get(path, Part(path, None)).text:
            return io.BytesIO(self.read(path))
        return self._raw(path)

    def read(self, path):
        """A part's bytes (in a `writing` container, a text part up to its last whole line)."""
        if path not in self._entries:
            raise KeyError(path)
        with self._raw(path) as f:
            data = f.read()
        if self.stopped and path != MANIFEST and self.parts[path].text:
            data = data[:data.rfind(b'\n') + 1]
        return data

    def text(self, path):
        return self.read(path).decode('utf-8')

    def csv(self, path):
        """A CSV part as (header, rows): rows an iterator of lists of cells, read as they are needed (close it when
        not read to its end). A missing cell is None; a row with another number of cells than the header is an
        error."""
        rows = Rows(path, io.TextIOWrapper(self.open(path), encoding='utf-8', newline=''))
        return rows.header, rows

    def check(self, path):
        """A part's hash and size against its [[part]]: "ok", "wrong", or "unchecked" (not listed, or the container
        is still `writing`)."""
        part = self.parts[path]
        if not part.listed or self.stopped:
            return 'unchecked'
        h, n = hashlib.sha256(), 0
        with self._raw(path) as f:
            while chunk := f.read(1 << 20):
                h.update(chunk)
                n += len(chunk)
        return 'ok' if part.sha256 == h.hexdigest() and part.bytes == n else 'wrong'

    def close(self):
        if self._zip:
            self._zip.close()
            self._zip = None

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()



def open(path):  # noqa: A001: pbr.open, as the module is used
    """Open a container, the zip form or the folder form. Raises Refused when a reader must refuse it."""
    return Container(path)


# ---- writing ----

def _sha256_file(path):
    h, n = hashlib.sha256(), 0
    with builtins.open(path, 'rb') as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
            n += len(chunk)
    return h.hexdigest(), n


ZIP_DATE = (1980, 1, 1, 0, 0, 0)
QUICK_TABLE = 4 << 20  # from this size on a table is compressed for speed


class _Entry(zipfile.ZipInfo):
    """An entry with the UTF-8 flag (bit 11) set whatever its name (container.md 1.5): zipfile sets it only for a
    name past ASCII before Python 3.15."""

    def _encodeFilenameFlags(self):  # noqa: N802: zipfile's name
        return self.filename.encode('utf-8'), self.flag_bits | 0x800


try:
    import fcntl
except ImportError:  # Windows: no mark, as before
    fcntl = None
WRITER = '.writer'  # in a run's folder while a Writer writes into it: its lock and its computer's name, no part


def _mark(folder):
    """The mark of a run being written, locked until it is closed; None where there is no such lock."""
    if fcntl is None:
        return None
    path = os.path.join(folder, WRITER)
    try:
        f = builtins.open(path, 'x', encoding='utf-8')
    except OSError:
        return None
    try:
        fcntl.flock(f, fcntl.LOCK_EX)  # waited for: a reader that asks who writes holds it for a moment
        f.write(socket.gethostname())
        f.flush()
    except OSError:
        f.close()
        os.remove(path)
        return None
    return f


def zip_folder(folder, target, types=None):
    """The zip of a folder form: the manifest first and stored, then every part in path order, deflated, stored when
    its media type (`types`, by path) is binary; every entry dated 1980-01-01 00:00."""
    names = []
    for base, dirs, files in os.walk(folder):
        dirs.sort()
        for n in files:
            names.append(os.path.relpath(os.path.join(base, n), folder).replace(os.sep, '/'))
    names.sort(key=lambda p: (p != MANIFEST, p.encode()))
    types = types or {}
    with zipfile.ZipFile(target, 'w', allowZip64=True) as z:
        for name in names:
            src = os.path.join(folder, *name.split('/'))
            info = _Entry(name, date_time=ZIP_DATE)
            stored = name == MANIFEST or (name in types and not is_text(types[name]))
            info.compress_type = zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            info.file_size = os.path.getsize(src)
            if info.file_size >= QUICK_TABLE and name.endswith('.csv'):
                info._compresslevel = 1  # several times as fast as the default, for a file 8 to 10 % larger (#1154)
            with builtins.open(src, 'rb') as f, z.open(info, 'w') as out:
                shutil.copyfileobj(f, out, 1 << 20)


def _too_large(manifest, size):
    """Why a manifest of `size` bytes isn't written: a results file names every variable there, so it says how many
    there are and about how many like them fit."""
    results = manifest.get('results') or {}
    variables = sum(len(results.get(k) or []) for k in ('signal', 'parameter'))
    def mib(n):
        return f'{(n + (1 << 20) - 1) >> 20} MiB'
    over = f"{mib(size)}, over the {mib(MANIFEST_LIMIT)} a file's may be"
    if not variables:
        return f'the manifest is {over}'
    return (f'the manifest naming these {variables} variables is {over}: '
            f'about {variables * MANIFEST_LIMIT // size // 100 * 100} like them fit')


class Writer:
    """Writes a container: the folder form in `.<name>.writing/` beside the target while it writes (container.md
    1.6), its manifest first with state = "writing", then at close() the manifest complete, the zip made and renamed
    to the target in one step (or the folder renamed, with form="folder").

    `manifest` is every manifest key but `format`, `state` and [[part]] (`version` defaults to this library's);
    `kind` and `kind_version` are required. Parts are listed in [[part]] with their size and hash at close."""

    def __init__(self, target, manifest, kind=None):
        self.target = os.path.abspath(os.fspath(target))
        if 'kind' not in manifest or 'kind_version' not in manifest:
            raise PbrError('a manifest needs its kind and kind_version')
        self.manifest = copy.deepcopy(manifest)
        self.manifest.pop('part', None)
        self.kind = kind or _kinds().get(self.manifest['kind'])
        self._parts = {}  # path -> its [[part]] entry, without bytes and sha256
        self._listed_as_is = {}  # path -> an entry kept as it was (a rewrite's parts it doesn't change)
        parent, name = os.path.split(self.target)
        self.folder = os.path.join(parent, f'.{name}.writing')
        if os.path.exists(self.folder):
            raise PbrError(f'{self.folder} is there: a write that stopped. Open it (it reads as a container) or '
                           'remove it')
        os.makedirs(self.folder)
        self._open = {}
        self._writer = _mark(self.folder)
        try:
            self.write_manifest()
        except BaseException:  # nothing was written: no folder stays to stand in the way of the next write
            self.abort()
            raise

    def _full(self, state, parts):
        m = {'format': 'paperboat', 'kind': self.manifest['kind'], 'version': self.manifest.get('version', VERSION),
             'kind_version': self.manifest['kind_version'], 'state': state}
        m.update((k, v) for k, v in self.manifest.items() if k not in m)
        if parts:
            m['part'] = parts
        return m

    def write_manifest(self, state='writing', parts=None):
        if parts is None:
            parts = [dict(e) for e in self._listed_as_is.values()] + [dict(e) for e in self._parts.values()]
        text = dump_manifest(self._full(state, parts), self.kind)
        if len(text.encode()) > MANIFEST_LIMIT:
            raise PbrError(_too_large(self.manifest, len(text.encode())))
        with builtins.open(os.path.join(self.folder, MANIFEST), 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)

    def _file(self, path):
        problem = path_problem(path)
        if problem or path == MANIFEST:
            raise PbrError(f'{path}: {problem or "the manifest is written by the writer"}')
        clash = [p for p in list(self._parts) + list(self._listed_as_is) if p.lower() == path.lower() and p != path]
        if clash:
            raise PbrError(f'{path} and {clash[0]} differ only by case')
        full = os.path.join(self.folder, *path.split('/'))
        os.makedirs(os.path.dirname(full), exist_ok=True)
        return full

    def _entry(self, path, type, role, extra):
        entry = {'path': path, 'type': type}
        if role is not None:
            entry['role'] = role
        entry.update(extra)
        self._listed_as_is.pop(path, None)
        self._parts[path] = entry

    def add(self, path, data, type, role=None, **extra):
        """A whole part: `data` bytes, or text (written UTF-8). `extra`: keys the kind adds to its [[part]]."""
        if isinstance(data, str):
            data = data.encode('utf-8')
        with builtins.open(self._file(path), 'wb') as f:
            f.write(data)
        self._entry(path, type, role, extra)

    def append(self, path, type, role=None, **extra):
        """A text part written as it goes (a run's table): a file object to write and flush; closed at close()."""
        if path not in self._open:
            self._open[path] = builtins.open(self._file(path), 'w', encoding='utf-8', newline='\n')
            self._entry(path, type, role, extra)
        return self._open[path]

    def keep(self, path, data, entry=None):
        """A part kept as it was, by a rewrite: its bytes, and its [[part]] entry as it was (None: not listed)."""
        with builtins.open(self._file(path), 'wb') as f:
            f.write(data)
        if entry is not None:
            self._listed_as_is[path] = entry

    def close(self, form='zip'):
        """Finish: the manifest complete (each part's size and hash), then the zip renamed onto the target, or, with
        form="folder", the folder renamed to the target."""
        for f in self._open.values():
            f.close()
        self._open = {}
        parts = [dict(e) for e in self._listed_as_is.values()]
        for path, entry in self._parts.items():
            digest, size = _sha256_file(os.path.join(self.folder, *path.split('/')))
            full = {'path': path, 'type': entry['type'], 'bytes': size, 'sha256': digest}
            full.update((k, v) for k, v in entry.items() if k not in full)
            parts.append(full)
        self.write_manifest('complete', parts)
        if self._writer is not None:
            os.remove(os.path.join(self.folder, WRITER))  # before its lock goes: no reader finds it left
        self._unlock()
        if form == 'folder':
            if os.path.isdir(self.target):  # a folder written again in place: the old one goes once the new is there
                parent, name = os.path.split(self.target)
                old = os.path.join(parent, f'.{name}.old')
                os.rename(self.target, old)
                os.rename(self.folder, self.target)
                shutil.rmtree(old)
            else:
                os.rename(self.folder, self.target)
        elif form == 'zip':
            parent, name = os.path.split(self.target)
            zipping = os.path.join(parent, f'.{name}.zipping')
            zip_folder(self.folder, zipping, {p['path']: p.get('type', '') for p in parts})
            os.replace(zipping, self.target)
            shutil.rmtree(self.folder)
        else:
            raise PbrError(f'form {form!r}: zip or folder')

    def _unlock(self):
        if self._writer is not None:
            self._writer.close()
            self._writer = None

    def abort(self):
        """Stop without a file: the folder is removed."""
        for f in self._open.values():
            f.close()
        self._open = {}
        shutil.rmtree(self.folder, ignore_errors=True)  # the mark with it
        self._unlock()


def rewrite(source, target, edit=None, replace=None, form='zip', add=None):
    """Write `source` again as `target` (the same path is fine), keeping every part, key and column as it was
    (container.md 5.1): `edit(manifest)` changes the manifest in place; `replace` maps a part's path to its new
    bytes (its size and hash are then made again); `add` a new part's path to {'data', 'type', 'role'}. Only what
    changed differs, and it leaves no edit mark: results.rewrite leaves one."""
    replace, add = replace or {}, add or {}
    with Container(source) as c:
        manifest = copy.deepcopy(c.manifest)
        listed = {p['path']: p for p in manifest.pop('part', []) if isinstance(p, dict) and 'path' in p}
        for k in ('format', 'state'):
            manifest.pop(k, None)
        if edit:
            edit(manifest)
        w = Writer(target, manifest, c.kind_spec)
        try:
            for path in c.parts:
                if path in replace or path in add:
                    continue
                w.keep(path, c.read(path), listed.get(path))
            for path, data in replace.items():
                old = listed.get(path, {})
                extra = {k: v for k, v in old.items() if k not in ('path', 'type', 'role', 'bytes', 'sha256')}
                w.add(path, data, type=old.get('type') or media_type(path), role=old.get('role'), **extra)
            for path, part in add.items():
                w.add(path, **part)
        except BaseException:
            w.abort()
            raise
    w.close(form)
