#!/usr/bin/env python3
"""The pbr conformance fixtures (docs/pbr/conformance, paperboat#510): make their zips, check them, and check a copy.

  scripts/pbr-fixtures.py zip                     make every case's zip again from its folder
  scripts/pbr-fixtures.py check                   CI: each zip made again is byte-identical to the one kept; every
                                                  manifest is valid against docs/pbr/manifest.schema.json; numbers.csv
                                                  agrees with the reference spelling (float.hex, repr's digits); every
                                                  part's hash and size agree with the manifest where the case says so;
                                                  the edit marks chain (container.md 2.8) and agree with expected.json;
                                                  every kinds/*.toml is valid against kinds/kind.schema.json; every
                                                  conformance/api case is valid against api/case.schema.json and names
                                                  routes of docs/pbr/api.md and files that exist
  scripts/pbr-fixtures.py pin <dir> <commit>      write the fixtures at that paperboat commit into <dir>, with <dir>/PIN
  scripts/pbr-fixtures.py pin-check <dir>         <dir> is byte for byte the fixtures at the commit in <dir>/PIN

pin and pin-check take --repo <url or path> (default: paperboat on GitHub). Another repository runs the check it pins:
  curl -fsSL https://raw.githubusercontent.com/paperboatlab/paperboat/$(cat tests/pbr/PIN)/scripts/pbr-fixtures.py \
    | python3 - pin-check tests/pbr

Python 3.11 or newer, the standard library only; `check` also needs the jsonschema package.

The zips are written by this script's own zip writer and its own deflate (fixed Huffman codes, greedy LZ77), not by
zipfile and zlib: their bytes then depend on nothing but this file, so CI and every machine make the same zip.
"""
import argparse
import binascii
import bz2
import hashlib
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f'pbr-fixtures.py: needs Python 3.11 or newer, this is {sys.version.split()[0]}')
import tomllib  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONFORMANCE = 'docs/pbr/conformance'
SCHEMA = 'docs/pbr/manifest.schema.json'
KINDS = 'docs/pbr/kinds'
API_CASES = CONFORMANCE + '/api'
API_DOC = 'docs/pbr/api.md'
REPO = 'https://github.com/paperboatlab/paperboat.git'
FORMS = {'folder': 'file.pbr', 'source': 'source.pbr'}  # a case's folder form and the zip made from it

# ---- deflate: fixed Huffman codes, greedy LZ77 (RFC 1951) ----

LEN_BASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258]
LEN_EXTRA = [0] * 8 + [1] * 4 + [2] * 4 + [3] * 4 + [4] * 4 + [5] * 4 + [0]
DIST_BASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
             6145, 8193, 12289, 16385, 24577]
DIST_EXTRA = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13]


class Bits:
    def __init__(self):
        self.out, self.acc, self.n = bytearray(), 0, 0

    def put(self, value, count):  # count bits of value, least significant first
        self.acc |= value << self.n
        self.n += count
        while self.n >= 8:
            self.out.append(self.acc & 0xFF)
            self.acc >>= 8
            self.n -= 8

    def code(self, code, length):  # a Huffman code, most significant bit first
        self.put(int(format(code, f'0{length}b')[::-1], 2), length)

    def done(self):
        if self.n:
            self.out.append(self.acc & 0xFF)
        return bytes(self.out)


def literal(bits, sym):
    if sym < 144:
        bits.code(0x30 + sym, 8)
    elif sym < 256:
        bits.code(0x190 + sym - 144, 9)
    elif sym < 280:
        bits.code(sym - 256, 7)
    else:
        bits.code(0xC0 + sym - 280, 8)


def deflate(data):
    bits = Bits()
    bits.put(1, 1)  # the final block
    bits.put(1, 2)  # fixed Huffman codes
    heads, i, n = {}, 0, len(data)
    while i < n:
        best_len, best_dist = 0, 0
        if i + 3 <= n:
            key = data[i:i + 3]
            for j in reversed(heads.get(key, [])[-64:]):
                if i - j > 32768:
                    break
                k = 3
                while k < 258 and i + k < n and data[j + k] == data[i + k]:
                    k += 1
                if k > best_len:
                    best_len, best_dist = k, i - j
                    if k == 258:
                        break
        if best_len >= 3:
            c = max(x for x in range(29) if LEN_BASE[x] <= best_len)
            literal(bits, 257 + c)
            bits.put(best_len - LEN_BASE[c], LEN_EXTRA[c])
            d = max(x for x in range(30) if DIST_BASE[x] <= best_dist)
            bits.code(d, 5)
            bits.put(best_dist - DIST_BASE[d], DIST_EXTRA[d])
            step = best_len
        else:
            literal(bits, data[i])
            step = 1
        for p in range(i, min(i + step, n - 2)):
            heads.setdefault(data[p:p + 3], []).append(p)
        i += step
    literal(bits, 256)
    return bits.done()


# ---- the zip writer ----

DOS_DATE, DOS_TIME = (0 << 9) | (1 << 5) | 1, 0  # 1980-01-01 00:00
BINARY_OK = re.compile(r'^(text/.*|application/(toml|json|x-ndjson)|image/svg\+xml|.*\+(json|xml))$')


def make_zip(entries, zip64=False, descriptors=False):
    """entries: dicts of name (str), data (bytes), method (0, 8 or 12), symlink (bool). Returns the archive's bytes."""
    out, central = bytearray(), bytearray()
    for e in entries:
        name, data, method = e['name'].encode('utf-8'), e['data'], e['method']
        packed = {0: lambda d: d, 8: deflate, 12: bz2.compress}[method](data)
        crc = binascii.crc32(data) & 0xFFFFFFFF
        flags = 0x0800 | (0x0008 if descriptors else 0)  # names are UTF-8; sizes after the data
        need = 45 if zip64 else 20
        mode = 0o120777 if e.get('symlink') else 0o100644
        offset = len(out)
        if zip64:
            extra = struct.pack('<HHQQ', 1, 16, len(data), len(packed))
            sizes = (0xFFFFFFFF, 0xFFFFFFFF)
        else:
            extra, sizes = b'', (len(packed), len(data))
        local_crc, local_sizes = (0, (0, 0)) if descriptors else (crc, sizes)
        out += struct.pack('<IHHHHHIIIHH', 0x04034B50, need, flags, method, DOS_TIME, DOS_DATE, local_crc, *local_sizes,
                           len(name), len(extra)) + name + extra + packed
        if descriptors:
            out += struct.pack('<IIII', 0x08074B50, crc, len(packed), len(data))
        cextra = struct.pack('<HHQQQ', 1, 24, len(data), len(packed), offset) if zip64 else b''
        coffset = 0xFFFFFFFF if zip64 else offset
        central += struct.pack('<IHHHHHHIIIHHHHHII', 0x02014B50, 0x031E, need, flags, method, DOS_TIME, DOS_DATE, crc,
                               *sizes, len(name), len(cextra), 0, 0, 0, mode << 16, coffset) + name + cextra
    cd_offset, count = len(out), len(entries)
    out += central
    if zip64:
        eocd64 = len(out)
        out += struct.pack('<IQHHIIQQQQ', 0x06064B50, 44, 0x031E, 45, 0, 0, count, count, len(central), cd_offset)
        out += struct.pack('<IIQI', 0x07064B50, 0, eocd64, 1)
        out += struct.pack('<IHHHHIIH', 0x06054B50, 0, 0, 0xFFFF, 0xFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0)
    else:
        out += struct.pack('<IHHHHIIH', 0x06054B50, 0, 0, count, count, len(central), cd_offset, 0)
    return bytes(out)


def files_of(folder):
    """Every file under folder, as {relative path: bytes}."""
    found = {}
    for base, dirs, names in os.walk(folder):
        dirs.sort()
        for n in names:
            p = os.path.join(base, n)
            found[os.path.relpath(p, folder).replace(os.sep, '/')] = open(p, 'rb').read()
    return found


def zip_of(case, form):
    """The zip of a case's folder form, as its zip.json says (the defaults: the manifest first and stored, then every
    other file in path order, deflated, or stored when the manifest gives it a binary media type)."""
    spec = {}
    if os.path.exists(os.path.join(case, 'zip.json')):
        spec = json.load(open(os.path.join(case, 'zip.json')))
    files = files_of(os.path.join(case, form))
    types = {}
    if 'manifest.toml' in files:
        try:
            types = {p['path']: p.get('type', '') for p in tomllib.loads(files['manifest.toml'].decode()).get('part', [])}
        except (tomllib.TOMLDecodeError, UnicodeDecodeError):
            pass
    names = sorted(files, key=lambda p: (p != 'manifest.toml', p.encode()))
    entries = []
    for n in names:
        method = 0 if n == 'manifest.toml' or (n in types and not BINARY_OK.match(types[n])) else 8
        entries.append({'name': n, 'data': files[n], 'method': spec.get('methods', {}).get(n, method)})
    for x in spec.get('add', []):  # entries no folder can hold: '..', a case clash, a reserved name, a symbolic link
        data = x['text'].encode() if 'text' in x else x['symlink'].encode()
        entries.append({'name': x['name'], 'data': data, 'method': x.get('method', 0), 'symlink': 'symlink' in x})
    if 'first' in spec:
        entries.sort(key=lambda e: e['name'] != spec['first'])
    return make_zip(entries, zip64=spec.get('zip64', False), descriptors=spec.get('descriptors', False))


def cases():
    """(case folder, form folder name, zip name) for every folder form under the conformance fixtures."""
    for base, dirs, _ in os.walk(os.path.join(ROOT, CONFORMANCE)):
        dirs.sort()
        for form in sorted(set(dirs) & set(FORMS)):
            yield base, form, FORMS[form]
        dirs[:] = [d for d in dirs if d not in FORMS]


def wants_zip(case):
    p = os.path.join(case, 'zip.json')
    return not os.path.exists(p) or json.load(open(p)).get('zip', True)


def cmd_zip(_):
    for case, form, name in cases():
        if wants_zip(case):
            open(os.path.join(case, name), 'wb').write(zip_of(case, form))
            print(os.path.relpath(os.path.join(case, name), ROOT))


# ---- numbers: the reference spelling (docs/pbr/container.md, 3.3) ----

def bits_of(x):
    return struct.pack('>d', x).hex()


def double(bits):
    return struct.unpack('>d', bytes.fromhex(bits))[0]


def format_double(x):
    """ECMAScript's Number.prototype.toString layout of repr's shortest digits, with -0, NaN, Inf and -Inf."""
    if math.isnan(x):
        return 'NaN'
    if math.isinf(x):
        return 'Inf' if x > 0 else '-Inf'
    sign = '-' if math.copysign(1, x) < 0 else ''
    if x == 0:
        return sign + '0'
    mantissa, _, exp = repr(abs(x)).partition('e')
    whole, _, frac = mantissa.partition('.')
    digits, point = (whole + frac).lstrip('0'), len(whole) + int(exp or 0)
    point -= len(whole + frac) - len((whole + frac).lstrip('0'))
    digits = digits.rstrip('0')
    k, n = len(digits), point  # the value is 0.digits x 10^n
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


NUMBER = re.compile(r'[+-]?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?')
SPECIAL = re.compile(r'[+-]?(nan|inf|infinity)', re.IGNORECASE)


def parse_double(s):
    """A cell's text to a double; None when a reader must refuse it."""
    if SPECIAL.fullmatch(s):
        if s.lstrip('+-').lower() == 'nan':
            return math.nan
        return -math.inf if s.startswith('-') else math.inf
    if NUMBER.fullmatch(s):
        return float(s)
    return None


def check_numbers(errors):
    path = os.path.join(ROOT, CONFORMANCE, 'numbers.csv')
    raw = open(path, 'rb').read().decode()
    rows = parse_csv(raw)
    if rows[0] != ['bits', 'hex', 'text', 'use', 'note']:
        errors.append(f'numbers.csv: header {rows[0]}')
    for i, (bits, hexs, text, use, _) in enumerate(rows[1:], 2):
        where = f'numbers.csv:{i}'
        got = parse_double(text if text is not None else '')
        if use == 'refuse':
            if got is not None or bits is not None:
                errors.append(f'{where}: {text!r} must be refused')
            continue
        x = double(bits)
        if (hexs or '') != x.hex():
            errors.append(f'{where}: hex {hexs} is not float.hex of {bits}: {x.hex()}')
        if got is None:
            errors.append(f'{where}: {text!r} does not read')
        elif math.isnan(x) != math.isnan(got) or (not math.isnan(x) and bits_of(got) != bits):
            errors.append(f'{where}: {text!r} reads as {bits_of(got)}, not {bits}')
        if use == 'both' and format_double(x) != text:
            errors.append(f'{where}: {bits} is written {format_double(x)!r}, not {text!r}')
        if use not in ('both', 'read'):
            errors.append(f'{where}: use {use!r}')


def parse_csv(text):
    """The container's CSV dialect (container.md, 3.1) as rows of cells: an empty unquoted cell is None."""
    rows, row, i, n = [], [], 0, len(text)
    text = text.replace('\r\n', '\n')
    n = len(text)
    while i < n:
        if text[i] == '"':
            j, cell = i + 1, []
            while True:
                k = text.index('"', j)
                cell.append(text[j:k])
                if k + 1 < n and text[k + 1] == '"':
                    cell.append('"')
                    j = k + 2
                else:
                    i = k + 1
                    break
            row.append(''.join(cell))
        else:
            m = re.compile(r'[^,\n]*').match(text, i)
            row.append(m.group() or None)
            i = m.end()
        if i >= n or text[i] == '\n':
            rows.append(row)
            row = []
        i += 1
    return rows


# ---- check ----

def plain(value):
    """A parsed manifest as JSON values for the schema: dates and times as their RFC 3339 text."""
    if isinstance(value, dict):
        return {k: plain(v) for k, v in value.items()}
    if isinstance(value, list):
        return [plain(v) for v in value]
    if hasattr(value, 'isoformat'):
        return value.isoformat().replace('+00:00', 'Z')
    return value


def refused_as(case):
    """The refusal expected.json gives a case that doesn't open, or None."""
    path = os.path.join(case, 'expected.json')
    if not os.path.exists(path):
        return None
    expected = json.load(open(path))
    return expected.get('refusal') if expected.get('opens') is False else None


def check_manifest(path, data, validator, errors, refused=False):
    if len(data) > 1 << 20:
        errors.append(f'{path}: over 1 MiB')
    try:
        manifest = tomllib.loads(data.decode('utf-8'))
    except (tomllib.TOMLDecodeError, UnicodeDecodeError) as e:
        if not refused:  # a case a reader refuses as not-container may hold what TOML 1.0 doesn't read
            errors.append(f'{path}: not TOML: {e}')
        return None
    for e in sorted(validator.iter_errors(plain(manifest)), key=lambda e: list(e.path)):
        errors.append(f'{path}: {"/".join(map(str, e.path)) or "(top)"}: {e.message}')
    return manifest


def check_parts(case, form, manifest, errors):
    """Where expected.json says a part's hash is ok, its sha256 and size are the manifest's; where it says wrong,
    they are not."""
    expected_path = os.path.join(case, 'expected.json')
    if not os.path.exists(expected_path) or manifest is None or form != 'folder':
        return
    expected = json.load(open(expected_path))
    if expected.get('opens') is False:  # refused: nothing to compare
        return
    files = files_of(os.path.join(case, form))
    listed = {p['path']: p for p in manifest.get('part', [])}
    for path, want in expected.get('parts', {}).items():
        where = f'{os.path.relpath(case, ROOT)}: {path}'
        if path not in files:
            errors.append(f'{where}: in expected.json, not in the folder')
            continue
        if want.get('listed', True) != (path in listed):
            errors.append(f'{where}: listed should be {want.get("listed", True)}')
        if path in listed and want.get('hash') in ('ok', 'wrong'):
            p = listed[path]
            ok = p.get('sha256') == hashlib.sha256(files[path]).hexdigest() and p.get('bytes') == len(files[path])
            if ok != (want['hash'] == 'ok'):
                errors.append(f'{where}: the hash is {"right" if ok else "wrong"}, expected.json says {want["hash"]}')
    for path in files:
        if path not in ('manifest.toml', '.writer') and path not in expected.get('parts', {}):  # container.md 1.6
            errors.append(f'{os.path.relpath(case, ROOT)}: {path} is not in expected.json\'s parts')



# ---- edit marks (container.md 2.8) ----

UNDO_DO = {'restore', 'put', 'remove', 'manifest', 'cells', 'rows', 'delete', 'column', 'drop'}


def in_force(marks):
    """The numbers of the marks in force: not named by `undoes` of a later mark in force."""
    dead = set()
    for i in range(len(marks), 0, -1):
        if i not in dead and marks[i - 1]['what'] == 'undo':
            dead.add(marks[i - 1]['undoes'])
    return [i for i in range(1, len(marks) + 1) if i not in dead]


def undoable(marks, n):
    live = in_force(marks)
    if n not in live or 'undo' not in marks[n - 1]:
        return False
    if marks[n - 1]['what'] == 'undo':
        return all(i <= n for i in live)
    return all(marks[i - 1]['what'] == 'undo' for i in live if i > n)


def check_edits(where, files, manifest, errors):
    """The marks of a manifest agree with its parts: the hashes chain, the undo parts are there and read, the numbers
    are right. A subset starts a new chain (container.md 5.7)."""
    marks = manifest.get('edit', [])
    undo_parts = {p for p in files if p.startswith('edits/')}
    if not marks:
        if undo_parts:
            errors.append(f'{where}: edits/ parts without an [[edit]]')
        return
    if manifest.get('version') != '1.1':
        errors.append(f'{where}: [[edit]] in a container that is version {manifest.get("version")}, not 1.1')
    listed = {p['path']: p for p in manifest.get('part', [])}
    started = max([i for i, e in enumerate(marks) if e['what'] == 'subset'], default=-1)
    state = {}
    restored = {}
    for i, e in enumerate(marks, 1):
        if e['what'] == 'undo' and not 1 <= e.get('undoes', 0) < i:
            errors.append(f'{where}: mark {i} undoes {e.get("undoes")}')
        parts = e.get('parts', [])
        if not len(parts) == len(e.get('before', [])) == len(e.get('after', [])):
            errors.append(f'{where}: mark {i}: parts, before and after differ in length')
        if i - 1 > started:
            for p, b, a in zip(parts, e.get('before', []), e.get('after', [])):
                if p in state and state[p] != b:
                    errors.append(f'{where}: mark {i}: {p} was {state[p]}, but before says {b}')
                state[p] = a
        if 'undo' in e:
            if e['undo'] not in files:
                errors.append(f'{where}: mark {i}: {e["undo"]} is not in the container')
                continue
            for n, line in enumerate(files[e['undo']].decode().split('\n')[:-1], 1):
                try:
                    rec = json.loads(line)
                except ValueError:
                    errors.append(f'{where}: {e["undo"]}:{n} is not JSON')
                    continue
                if line != json.dumps(rec, separators=(',', ':'), ensure_ascii=False):
                    errors.append(f'{where}: {e["undo"]}:{n} is not compact JSON')
                if rec.get('do') not in UNDO_DO:
                    errors.append(f'{where}: {e["undo"]}:{n} does: {rec.get("do")}')
                for key in ('from', 'part'):
                    if key == 'from' and 'from' in rec and rec['from'] not in files:
                        errors.append(f'{where}: {e["undo"]}:{n} takes {rec["from"]}, which is not there')
                if rec.get('do') == 'restore':
                    # a table is kept whole once: no second restore of one part (results.md, Edits)
                    if rec.get('part') in restored:
                        errors.append(f'{where}: {e["undo"]}:{n} keeps {rec.get("part")} whole again (first at {restored[rec["part"]]})')
                    restored.setdefault(rec.get('part'), e['undo'])
    for p, h in state.items():
        have = 'sha256:' + hashlib.sha256(files[p]).hexdigest() if p in files else ''
        if have != h:
            errors.append(f'{where}: {p} is {have}, the last mark that changed it says {h}')
    for p in undo_parts:
        if listed.get(p, {}).get('role') != 'undo':
            errors.append(f'{where}: {p} is not listed with role undo')
    for p, d in files.items():
        if p.endswith('manifest.toml') and p.startswith('edits/'):
            try:
                tomllib.loads(d.decode())
            except (tomllib.TOMLDecodeError, UnicodeDecodeError) as x:
                errors.append(f'{where}: {p} is not TOML: {x}')


def check_listed(where, files, manifest, errors):
    """A complete container's every part is listed once with its own size and hash."""
    if manifest is None or manifest.get('state') != 'complete':
        return
    listed = {p['path']: p for p in manifest.get('part', [])}
    for path, data in files.items():
        if path == 'manifest.toml':
            continue
        p = listed.get(path)
        if p is None:
            errors.append(f'{where}: {path} is not listed')
        elif p.get('sha256') != hashlib.sha256(data).hexdigest() or p.get('bytes') != len(data):
            errors.append(f'{where}: {path} is not what the manifest says')
    for path in listed:
        if path not in files:
            errors.append(f'{where}: {path} is listed but not there')


def check_marks_expected(case, manifest, errors):
    """expected.json's `edits` and `edited` are what the marks make of them (container.md 2.8)."""
    path = os.path.join(case, 'expected.json')
    if manifest is None or not os.path.exists(path):
        return
    expected = json.load(open(path))
    if 'edits' not in expected:
        return
    marks = manifest.get('edit', [])
    live = in_force(marks)
    want = [{'n': i, 'what': e['what'], 'in_force': i in live, 'undoable': undoable(marks, i)} for i, e in enumerate(marks, 1)]
    where = os.path.relpath(case, ROOT)
    if expected['edits'] != want:
        errors.append(f'{where}: expected.json edits are {expected["edits"]}, the marks make {want}')
    edited = any(marks[i - 1]['what'] in ('data', 'subset') for i in live)
    if expected.get('edited') != edited:
        errors.append(f'{where}: expected.json edited is {expected.get("edited")}, the marks make {edited}')


# ---- the kinds registry and the API's cases ----

def pointer(doc, ref):
    """The part of a JSON document a `#/a/b` pointer names; None when it isn't there."""
    for key in [k for k in ref.lstrip('#').split('/') if k]:
        if not isinstance(doc, dict) or key not in doc:
            return None
        doc = doc[key]
    return doc


def check_kinds(errors):
    import jsonschema  # noqa: PLC0415

    folder = os.path.join(ROOT, KINDS)
    schema = json.load(open(os.path.join(folder, 'kind.schema.json')))
    jsonschema.Draft202012Validator.check_schema(schema)
    validator = jsonschema.Draft202012Validator(schema)
    n = 0
    for name in sorted(os.listdir(folder)):
        if not name.endswith('.toml'):
            continue
        n += 1
        where = f'{KINDS}/{name}'
        try:
            kind = tomllib.loads(open(os.path.join(folder, name), encoding='utf-8').read())
        except tomllib.TOMLDecodeError as e:
            errors.append(f'{where}: not TOML: {e}')
            continue
        for e in sorted(validator.iter_errors(kind), key=lambda e: list(e.path)):
            errors.append(f'{where}: {"/".join(map(str, e.path)) or "(top)"}: {e.message}')
        if kind.get('kind') != name[:-5]:
            errors.append(f'{where}: holds kind {kind.get("kind")}')
        for section in kind.get('layout', {}):
            if section.split('.')[0] != kind.get('kind'):
                errors.append(f'{where}: layout names {section}, outside the kind\'s section')
        ref = kind.get('schema', '')
        path, _, frag = ref.partition('#')
        target = os.path.normpath(os.path.join(folder, path))
        if not os.path.exists(target):
            errors.append(f'{where}: schema {ref} is not there')
        elif frag and pointer(json.load(open(target)), frag) is None:
            errors.append(f'{where}: schema {ref} points at nothing')
        if not set(kind.get('data_roles', [])) <= set(kind.get('roles', [])):
            errors.append(f'{where}: data_roles are not all in roles')
    return n


def api_routes():
    """The routes api.md lists, as regular expressions of the path after /pbr/0/: `METHOD route?query` in backticks."""
    text = open(os.path.join(ROOT, API_DOC), encoding='utf-8').read()
    routes = {}
    for method, route in re.findall(r'`(GET|POST|PUT|PATCH|DELETE) ([a-z{}/-]+)[^`]*`', text):
        routes.setdefault(method, []).append(re.compile('^' + re.sub(r'\{[a-z]+\}', '[^/]+', route) + '$'))
    return routes


def check_api(errors):
    import jsonschema  # noqa: PLC0415

    folder = os.path.join(ROOT, API_CASES)
    schema = json.load(open(os.path.join(folder, 'case.schema.json')))
    jsonschema.Draft202012Validator.check_schema(schema)
    validator = jsonschema.Draft202012Validator(schema)
    routes = api_routes()
    conformance = os.path.join(ROOT, CONFORMANCE)
    n = 0
    for name in sorted(os.listdir(folder)):
        path = os.path.join(folder, name, 'case.json')
        if not os.path.exists(path):
            continue
        n += 1
        where = f'{API_CASES}/{name}'
        case = json.load(open(path))
        for e in sorted(validator.iter_errors(case), key=lambda e: list(e.path)):
            errors.append(f'{where}: {"/".join(map(str, e.path)) or "(top)"}: {e.message}')
        if not isinstance(case, dict) or not isinstance(case.get('steps'), list):
            continue
        refs = [v for v in case.get('root', {}).get('files', {}).values() if isinstance(v, str)]
        for step in case['steps']:
            req, resp = step.get('request', {}), step.get('response', {})
            refs += [x['file'] for x in (req, resp) if 'file' in x]
            if not any(r.match(req.get('path', '')) for r in routes.get(req.get('method'), [])):
                errors.append(f'{where}: {req.get("method")} {req.get("path")} is not a route of {API_DOC}')
            if resp.get('registry') == 'results' and not os.path.exists(os.path.join(ROOT, KINDS, 'results.toml')):
                errors.append(f'{where}: no kinds/results.toml')
        for ref in refs:
            if not os.path.exists(os.path.join(conformance, ref)):
                errors.append(f'{where}: {ref} is not a fixture')
    return n


def check_results(where, files, manifest, errors):
    """Results 1.1 checks (results.md): labels match shape, events.csv signal cells name a declared signal,
    and kind_version is at least 1.1 when any 1.1 feature is used."""
    if manifest.get('kind') != 'results':
        return
    kv = manifest.get('kind_version', '')
    m = re.fullmatch(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)', kv)
    if not m:
        return
    ver = (int(m.group(1)), int(m.group(2)))
    if ver[0] != 1:
        return
    section = manifest.get('results')
    if not isinstance(section, dict):
        return
    signals = [s for s in section.get('signal', []) if isinstance(s, dict)]
    signal_ids = {s['id'] for s in signals if isinstance(s.get('id'), str)}
    uses_1_1 = []
    for i, s in enumerate(signals):
        if 'start_date' in s:
            uses_1_1.append(f'results.signal[{i}].start_date')
        if 'labels' in s:
            uses_1_1.append(f'results.signal[{i}].labels')
            shape = s.get('shape')
            if isinstance(shape, list) and all(isinstance(d, int) and not isinstance(d, bool) and d >= 1 for d in shape):
                if len(s['labels']) != math.prod(shape):
                    errors.append(f'{where}: results.signal[{i}] has {len(s["labels"])} labels for shape {shape}')
    if 'events.csv' in files and manifest.get('state') == 'complete':
        try:
            rows = parse_csv(files['events.csv'].decode('utf-8'))
        except (UnicodeDecodeError, ValueError):
            rows = []
        if rows and 'signal' in rows[0]:
            uses_1_1.append('events.csv signal column')
            col = rows[0].index('signal')
            for r_idx, row in enumerate(rows[1:], 2):
                sig = row[col] if col < len(row) else None
                if sig is not None and sig not in signal_ids:
                    errors.append(f'{where}: events.csv:{r_idx} names signal {sig!r}, not in results.signal')
    if uses_1_1 and ver < (1, 1):
        errors.append(f'{where}: uses {", ".join(uses_1_1)} with kind_version {kv}, needs at least 1.1')


def cmd_check(_):
    import jsonschema  # noqa: PLC0415: only check needs it

    schema = json.load(open(os.path.join(ROOT, SCHEMA)))
    jsonschema.Draft202012Validator.check_schema(schema)
    validator = jsonschema.Draft202012Validator(schema)
    errors, zips = [], 0
    check_numbers(errors)
    for case, form, name in cases():
        rel = os.path.relpath(os.path.join(case, name), ROOT)
        files = files_of(os.path.join(case, form))
        manifest = None
        if 'manifest.toml' in files:
            manifest = check_manifest(f'{os.path.relpath(case, ROOT)}/{form}/manifest.toml', files['manifest.toml'], validator, errors,
                                      refused_as(case) == 'not-container')
        check_parts(case, form, manifest, errors)
        if manifest is not None:
            check_edits(f'{os.path.relpath(case, ROOT)}/{form}', files, manifest, errors)
            check_results(f'{os.path.relpath(case, ROOT)}/{form}', files, manifest, errors)
            if '/write/' in case.replace(os.sep, '/'):
                check_listed(f'{os.path.relpath(case, ROOT)}/{form}', files, manifest, errors)
        if form == 'folder':
            check_marks_expected(case, manifest, errors)
        if not wants_zip(case):
            if os.path.exists(os.path.join(case, name)):
                errors.append(f'{rel}: zip.json says no zip, but there is one')
            continue
        if not os.path.exists(os.path.join(case, name)):
            errors.append(f'{rel}: missing: run scripts/pbr-fixtures.py zip')
            continue
        kept = open(os.path.join(case, name), 'rb').read()
        if zip_of(case, form) != kept:
            errors.append(f'{rel}: not what its folder makes: run scripts/pbr-fixtures.py zip')
        zips += 1
        for entry in read_zip(kept):  # every deflated entry inflates to its folder's bytes
            if entry['method'] == 8 and zlib.decompress(entry['packed'], -15) != entry['data']:
                errors.append(f'{rel}: {entry["name"]} does not inflate to its bytes')
    kinds, api = check_kinds(errors), check_api(errors)
    for e in errors:
        print(f'pbr-fixtures: {e}', file=sys.stderr)
    if errors:
        sys.exit(1)
    print(f'pbr-fixtures: {zips} zips made again byte for byte, every manifest valid, numbers.csv agrees, '
          f'{kinds} kind file(s) and {api} API cases valid')


def read_zip(data):
    """The entries of a zip this script made, from its central directory (enough to check them, not a reader)."""
    end = data.rindex(b'PK\x05\x06')
    count, _, offset = struct.unpack('<HII', data[end + 10:end + 20])
    if count == 0xFFFF:
        loc = data.rindex(b'PK\x06\x07')
        eocd64 = struct.unpack('<Q', data[loc + 8:loc + 16])[0]
        count, _, offset = struct.unpack('<QQQ', data[eocd64 + 32:eocd64 + 56])
    entries = []
    for _ in range(count):
        (_, _, _, _, method, _, _, _, csize, usize, nlen, xlen, clen, _, _, _, local) = struct.unpack(
            '<IHHHHHHIIIHHHHHII', data[offset:offset + 46])
        name = data[offset + 46:offset + 46 + nlen].decode()
        extra = data[offset + 46 + nlen:offset + 46 + nlen + xlen]
        if extra[:2] == b'\x01\x00':
            usize, csize, local = struct.unpack('<QQQ', extra[4:28])
        lnlen, lxlen = struct.unpack('<HH', data[local + 26:local + 30])
        start = local + 30 + lnlen + lxlen
        packed = data[start:start + csize]
        body = packed if method == 0 else zlib.decompress(packed, -15) if method == 8 else bz2.decompress(packed)
        entries.append({'name': name, 'method': method, 'packed': packed, 'data': body})
        offset += 46 + nlen + xlen + clen
    return entries


# ---- pin and pin-check ----

def git(*args, cwd=None, binary=False):
    r = subprocess.run(['git', *args], cwd=cwd, capture_output=True, check=False)
    if r.returncode:
        sys.exit(f'pbr-fixtures: git {" ".join(args)}: {r.stderr.decode().strip()}')
    return r.stdout if binary else r.stdout.decode()


def fixtures_at(commit, repo):
    """{path under the fixtures: bytes} at that paperboat commit, from a local clone holding it or fetched."""
    if not re.fullmatch(r'[0-9a-f]{40}', commit):
        sys.exit(f'pbr-fixtures: {commit!r} is not a full commit hash')
    tmp = None
    if os.path.isdir(repo) and subprocess.run(['git', 'cat-file', '-e', f'{commit}^{{commit}}'], cwd=repo,
                                              capture_output=True).returncode == 0:
        where = repo
    else:
        tmp = tempfile.mkdtemp(prefix='pbr-pin-')
        git('init', '-q', tmp)
        git('fetch', '-q', '--depth', '1', repo, commit, cwd=tmp)
        where = tmp
    try:
        listing = git('ls-tree', '-r', '-z', commit, '--', CONFORMANCE, cwd=where)
        found = {}
        for line in filter(None, listing.split('\0')):
            meta, path = line.split('\t', 1)
            mode, kind, sha = meta.split()
            if kind != 'blob' or mode not in ('100644', '100755'):
                sys.exit(f'pbr-fixtures: {path} is not a plain file at {commit}')
            found[path[len(CONFORMANCE) + 1:]] = git('cat-file', 'blob', sha, cwd=where, binary=True)
        if not found:
            sys.exit(f'pbr-fixtures: no {CONFORMANCE} at {commit}')
        return found
    finally:
        if tmp:
            shutil.rmtree(tmp)


def cmd_pin(args):
    commit = git('rev-parse', args.commit, cwd=args.repo).strip() if os.path.isdir(args.repo) else args.commit
    found = fixtures_at(commit, args.repo)
    if os.path.exists(args.dir):
        shutil.rmtree(args.dir)
    for path, data in found.items():
        os.makedirs(os.path.dirname(os.path.join(args.dir, path)), exist_ok=True)
        open(os.path.join(args.dir, path), 'wb').write(data)
    open(os.path.join(args.dir, 'PIN'), 'w').write(commit + '\n')
    print(f'pbr-fixtures: {len(found)} files at {commit} in {args.dir}')


def cmd_pin_check(args):
    pin = open(os.path.join(args.dir, 'PIN')).read().strip()
    want = fixtures_at(pin, args.repo)
    have = {p: d for p, d in files_of(args.dir).items() if p != 'PIN'}
    bad = [f'differs: {p}' for p in sorted(want) if p in have and have[p] != want[p]]
    bad += [f'missing: {p}' for p in sorted(set(want) - set(have))]
    bad += [f'not in paperboat: {p}' for p in sorted(set(have) - set(want))]
    for b in bad:
        print(f'pbr-fixtures: {args.dir}: {b}', file=sys.stderr)
    if bad:
        sys.exit(f'pbr-fixtures: {args.dir} is not the fixtures at paperboat {pin}: run scripts/pbr-fixtures.py pin '
                 f'{args.dir} <commit>')
    print(f'pbr-fixtures: {args.dir} is the fixtures at paperboat {pin}, {len(want)} files')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('zip').set_defaults(run=cmd_zip)
    sub.add_parser('check').set_defaults(run=cmd_check)
    p = sub.add_parser('pin')
    p.add_argument('dir')
    p.add_argument('commit')
    p.add_argument('--repo', default=REPO)
    p.set_defaults(run=cmd_pin)
    p = sub.add_parser('pin-check')
    p.add_argument('dir')
    p.add_argument('--repo', default=REPO)
    p.set_defaults(run=cmd_pin_check)
    args = ap.parse_args()
    args.run(args)


if __name__ == '__main__':
    main()
