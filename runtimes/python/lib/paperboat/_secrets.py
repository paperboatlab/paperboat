"""What a writer leaves out of a container (docs/pbr/container.md 5.6): what looks like a key, a token or a password.
The rules of the C++ library (src/pbr/secrets.cpp), step for step, so both leave the same bytes."""

import json
import re

REMOVED = '[removed]'
_REMOVED = REMOVED.encode()

# A token by the prefix its maker gives it, at least so many characters after it; True: letters and digits only, so that
# a long name (hf_..._..., npm_config_...) is not one.
_PREFIXES = [
    (b'ghp_', 20, True), (b'gho_', 20, True), (b'ghu_', 20, True), (b'ghs_', 20, True), (b'ghr_', 20, True),
    (b'github_pat_', 22, False), (b'glpat-', 20, False), (b'sk-', 20, False),
    (b'sk_live_', 16, True), (b'rk_live_', 16, True),
    (b'xoxb-', 10, False), (b'xoxp-', 10, False), (b'xoxa-', 10, False), (b'xoxr-', 10, False), (b'xoxs-', 10, False),
    (b'AKIA', 16, False), (b'ASIA', 16, False), (b'AIza', 35, False), (b'hf_', 30, True), (b'npm_', 36, True),
    (b'pypi-AgE', 40, False),
    (b'eyJ', 30, False),  # a JSON web token: three parts with a dot between
]
_PLAIN, _TOKEN, _JWT = (re.compile(p) for p in (rb'[A-Za-z0-9]*', rb'[A-Za-z0-9_-]*', rb'[A-Za-z0-9_.-]*'))
_BEARER = re.compile(rb'(bearer )[A-Za-z0-9_.=+/~-]{16,}', re.IGNORECASE)
_KEY_LINE = re.compile(rb'[A-Za-z0-9+/=]+')

# The names whose value is a secret. A password of any length; the others from 8 characters, as "token=3" is a count.
_NAMES = [(re.compile(name + rb' *=(?!=) *(["\']?)', re.IGNORECASE), least) for name, least in (
    (b'password', 1), (b'passwd', 1), (b'secret', 8), (b'token', 8), (b'api_key', 8), (b'apikey', 8))]
_SAY_SECRET = ('password', 'passwd', 'secret', 'token', 'api_key', 'apikey')
# A value removed for its name is followed when it has this many bytes, a letter and a digit among them.
_FOLLOWED = 8
_LETTER, _DIGIT = re.compile(rb'[A-Za-z]'), re.compile(rb'[0-9]')
# The keys of a JSON text whose strings name things, and the keys of a manifest whose strings a followed value is taken
# out of: the rest of a manifest names things.
_NAMES_THINGS = frozenset(('app', 'created', 'format', 'from', 'hash', 'id', 'ids', 'kind', 'name', 'part', 'path',
                           'sha256', 'table', 'to', 'type', 'unit', 'version', 'wall'))
_TEXTS = frozenset(('description', 'note', 'summary', 'title', 'value'))
_END = re.compile(rb'[ \t\r\n&;,)\]}<>"\']')
_HOST_END = re.compile(rb'[/ \t\r\n"\']')

_STRING = re.compile(rb'"[^"\\]*(?:\\.[^"\\]*)*"')
_SAYS_NAME = ('name', 'key', 'id')  # beside a `value`
_JSON_DEPTH, _JSON_IN_JSON = 200, 8

# A program's text, by its path; and there a value that stands for another: "password={pw}", "$PW", "%s".
_PROGRAMS = ('.c', '.cc', '.cpp', '.h', '.hpp', '.jl', '.js', '.lua', '.m', '.mjs', '.mo', '.py', '.r', '.rs', '.ts')
_STANDS_FOR_ANOTHER = (b'{', b'$', b'%')


def names_secret(name):
    """Whether a setting of this name is a secret, all of it."""
    return name.lower().endswith(_SAY_SECRET)


def secret_by(name, path):
    """The name a parameter's row goes by: its own, or a part of its path that says it is a secret."""
    if path is None or names_secret(name):
        return name
    return next((part for part in str(path).split('.') if names_secret(part)), name)


class Followed:
    """The values a writer removed for their names, which it takes out of what comes after them (container.md 5.6)."""

    def __init__(self):
        self.by_start = {}  # by their first bytes
        self.count = 0

    def note(self, value):
        data = value.encode('utf-8', 'surrogatepass')
        if len(data) < _FOLLOWED or not _LETTER.search(data) or not _DIGIT.search(data):
            return
        values = self.by_start.setdefault(data[:_FOLLOWED], set())
        if data not in values:
            values.add(data)
            self.count += 1

    def take(self, text):
        """`text` (bytes) with [removed] for each followed value, the longest where more than one begins; how many."""
        if len(self.by_start) <= 16 and not any(start in text for start in self.by_start):
            return text, 0
        kept, at, done = [], 0, 0
        while at + _FOLLOWED <= len(text):
            values = self.by_start.get(text[at:at + _FOLLOWED])
            length = max((len(v) for v in values if text.startswith(v, at)), default=0) if values else 0
            if length:
                kept += text[done:at], _REMOVED
                done = at = at + length
            else:
                at += 1
        return b''.join([*kept, text[done:]]), len(kept) // 2


def _key_line(line):
    """A line of a private key's body, or of its headers."""
    body = line.strip(b' \t\r')
    if body.startswith((b'Proc-Type:', b'DEK-Info:')):
        return True
    return bool(_KEY_LINE.fullmatch(body)) and (len(body) >= 16 or body.endswith(b'='))


def _end_of_key(text, start):
    """The end of the -----END …----- line at or after `start`; -1 when there is none."""
    end = text.find(b'-----END ', start)
    if end < 0:
        return -1
    dashes = text.find(b'-----', end + 9)
    return len(text) if dashes < 0 else dashes + 5


def _key_blocks(text, open_):
    """Private key blocks. `open_` says one has begun and not ended, over the lines of a log."""
    n = at = 0
    if open_:
        end = _end_of_key(text, 0)
        if end < 0:
            return (_REMOVED if _key_line(text) else text), 0, True
        text, at = _REMOVED + text[end:], len(_REMOVED)
        open_ = False
    while (at := text.find(b'-----BEGIN ', at)) >= 0:
        dashes = text.find(b'-----', at + 11)
        if dashes < 0 or b'PRIVATE KEY' not in text[at:dashes]:
            at += 11
            continue
        end = _end_of_key(text, dashes + 5)
        open_ = end < 0
        text = text[:at] + _REMOVED + (b'' if open_ else text[end:])
        at += len(_REMOVED)
        n += 1
    return text, n, open_


def _url_passwords(text, program=False):
    """The password of a URL (scheme://user:password@host)."""
    n = 0
    at = text.find(b'://')
    while at >= 0:
        end = _HOST_END.search(text, at + 3)
        host = text.rfind(b'@', at + 3, end.start() if end else len(text))
        colon = text.find(b':', at + 3, max(host, 0))
        if 0 <= colon and colon + 1 != host and not text.startswith(_REMOVED, colon + 1) \
                and not (program and text.startswith(_STANDS_FOR_ANOTHER, colon + 1)):
            text = text[:colon + 1] + _REMOVED + text[host:]
            n += 1
        at = text.find(b'://', at + 3)
    return text, n


def _tokens(text):
    n = 0
    for prefix, least, plain in _PREFIXES:
        run = _PLAIN if plain else _JWT if prefix == b'eyJ' else _TOKEN
        at = text.find(prefix)
        while at >= 0:
            rest = run.match(text, at + len(prefix)).group()
            # AWS's ids are capitals and digits; "sk-" also begins words and CSS classes: a key has both of these
            if (len(rest) >= least and not text[max(at - 1, 0):at].isalnum()
                    and (prefix != b'eyJ' or rest.count(b'.') == 2)
                    and (prefix not in (b'AKIA', b'ASIA') or re.fullmatch(rb'[A-Z0-9]*', rest))
                    and (prefix != b'sk-' or re.search(rb'[0-9]', rest) and re.search(rb'[A-Z]', rest))):
                text = text[:at] + _REMOVED + text[at + len(prefix) + len(rest):]
                n += 1
            at = text.find(prefix, at + 1)
    return text, n


def _value(text, name, least):
    """name=value, quoted or not (PGPASSWORD=…, client_secret="…"): the value of the name that `name` matched, as where
    it is and the quote before it, or None."""
    end = text.find(name[1], name.end()) if name[1] else (e.start() if (e := _END.search(text, name.end())) else -1)
    end = len(text) if end < 0 else end
    if end - name.end() >= least and not text.startswith(_REMOVED, name.end()):
        return name.end(), end, name[1]


def _assigned(text):
    n = 0
    for name, least in _NAMES:
        kept, at = [], 0
        for m in name.finditer(text):
            if m.start() >= at and (value := _value(text, m, least)):
                kept += text[at:value[0]], _REMOVED
                at = value[1]
        text = b''.join([*kept, text[at:]])
        n += len(kept) // 2
    return text, n


# ---- a JSON text ----

class _Table(list):
    """A JSON table: its (key, value) in their order."""


def _number(text):
    if abs(float(text)) == float('inf'):
        raise ValueError(text)


def _refuse(text):
    raise ValueError(text)


def _strings(value, name='', follow=True, deep=0):
    """A JSON value's strings in their order, each with its name: its key, or for a `value` what the `name`, `key` or
    `id` beside it says, else its table's own; a key is a text with no name. And whether a followed value is taken out
    of it: not of a key, nor of what names a thing."""
    if isinstance(value, str):
        value.encode()  # half a surrogate pair is no text
        yield value, name, follow
    elif isinstance(value, list):
        if deep == _JSON_DEPTH:
            raise ValueError('nested too deep')
        if isinstance(value, _Table):
            own = next((v for said in _SAYS_NAME for k, v in value if k == said and isinstance(v, str)), name)
            for key, v in value:
                yield from _strings(key, follow=False)
                yield from _strings(v, own if key == 'value' else key, key not in _NAMES_THINGS, deep + 1)
        else:
            for v in value:
                yield from _strings(v, name, follow, deep + 1)


def _json(text, depth, followed=None):
    """A JSON table or list, each string of it as a setting, and how many secrets there were; None for any other text.
    The rest stays as it is spelt."""
    if depth == _JSON_IN_JSON or text.lstrip(b' \t\r\n')[:1] not in (b'{', b'['):
        return None
    try:
        strings = list(_strings(json.loads(text.decode('utf-8'), object_pairs_hook=_Table, parse_int=_number,
                                           parse_float=_number, parse_constant=_refuse)))
    except (ValueError, RecursionError):
        return None
    kept, at, n = [], 0, 0
    for m, (string, name, follow) in zip(_STRING.finditer(text), strings):
        string, k = _remove_value(string, name, depth + 1, followed, follow)
        if k:
            kept += text[at:m.start()], json.dumps(string, ensure_ascii=False).encode()
            at = m.end()
            n += k
    return b''.join([*kept, text[at:]]), n


def _all(text, open_, depth, followed=None, follow=True):
    if not open_ and (found := _json(text, depth, followed)):
        return *found, False
    text, n, open_ = _key_blocks(text, open_)
    for step in (_url_passwords, None, _tokens, _assigned):
        text, k = step(text) if step else _BEARER.subn(rb'\1' + _REMOVED, text)
        n += k
    if followed is not None and follow:  # last: what a pattern finds is longer
        text, k = followed.take(text)
        n += k
    return text, n, open_


def _remove_value(value, name, depth, followed=None, follow=True):
    if names_secret(name):
        if value in ('', REMOVED):
            return value, 0
        if followed is not None:
            followed.note(value)
        return REMOVED, 1
    out, n, _ = _all(value.encode('utf-8', 'surrogatepass'), False, depth, followed, follow)
    return out.decode('utf-8', 'surrogatepass'), n


def remove(text, open_=False, followed=None):
    """`text` with [removed] for each secret, how many there were, and whether a private key block goes on in the next
    line (`open_`: one does from the line before)."""
    out, n, open_ = _all(text.encode('utf-8', 'surrogatepass'), open_, 0, followed)
    return out.decode('utf-8', 'surrogatepass'), n, open_


def remove_value(value, name='', followed=None, follow=True):
    """A setting's value: all of it when its name says that it is a secret; and how many were removed. A manifest's
    table or list: a copy, with every text in it a setting. `followed`: the writer's followed values; `follow`: whether
    they are taken out of this text (a manifest's keys say which of its texts)."""
    if isinstance(value, str):
        return _remove_value(value, name, 0, followed, follow)
    if isinstance(value, dict):
        own = next((value[said] for said in _SAYS_NAME if isinstance(value.get(said), str)), name)
        out = {k: remove_value(v, own if k == 'value' else k, followed, k in _TEXTS) for k, v in value.items()}
        return {k: v for k, (v, _) in out.items()}, sum(n for _, n in out.values())
    if isinstance(value, list):
        out = [remove_value(v, name, followed, follow) for v in value]
        return [v for v, _ in out], sum(n for _, n in out)
    return value, 0


# ---- a source ----

def _quote_around(line):
    """The quote that is open at the end of `line`, None for none."""
    quote, escaped = None, False
    for c in line:
        if escaped:
            escaped = False
        elif quote is None:
            quote = c if c in b'"\'`' else None
        elif c == 0x5C:
            escaped = True
        elif c == quote:
            quote = None
    return quote


def _assigns_secret(text):
    """A value written out: in quotes, a number, or in a text that is in quotes. password = input() and password=pw are
    none."""
    for name, least in _NAMES:
        for m in name.finditer(text):
            value = _value(text, m, least)
            if not value or text.startswith(_STANDS_FOR_ANOTHER, value[0]):
                continue
            around = _quote_around(text[text.rfind(b'\n', 0, m.start()) + 1:m.start()])
            if around and value[2] == bytes([around]):
                continue  # "password=" + pw
            if value[2] or around or text[value[0]:value[0] + 1].isdigit():
                return True
    return False


def holds_secret(data, path, followed=None):
    """Whether the bytes of a source hold a secret; in a program, one that is written out; or a followed value."""
    if not path.lower().endswith(_PROGRAMS):
        if _all(data, False, 0, followed)[1] > 0:  # what a JSON text names is followed from here on
            return True
    else:
        text, n, _ = _key_blocks(data, False)
        if n > 0 or _url_passwords(text, program=True)[1] > 0 or _BEARER.search(text) or _tokens(text)[1] > 0 \
                or _assigns_secret(text):
            return True
    return followed is not None and followed.take(data)[1] > 0  # anywhere in it, a name's place too
