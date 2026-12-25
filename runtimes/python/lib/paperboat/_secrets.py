"""What a writer leaves out of a container (docs/pbr/container.md 5.6): what looks like a key, a token or a password.
The rules of the C++ library (src/pbr/secrets.cpp), step for step, so both leave the same bytes."""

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
_NAMES = [(b'password', 1), (b'passwd', 1), (b'secret', 8), (b'token', 8), (b'api_key', 8), (b'apikey', 8)]
_END = re.compile(rb'[ \t\r\n&;,)\]}<>"\']')
_HOST_END = re.compile(rb'[/ \t\r\n"\']')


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


def _url_passwords(text):
    """The password of a URL (scheme://user:password@host)."""
    n = 0
    at = text.find(b'://')
    while at >= 0:
        end = _HOST_END.search(text, at + 3)
        host = text.rfind(b'@', at + 3, end.start() + 1 if end else len(text))
        colon = text.find(b':', at + 3)
        if 0 <= colon < host and colon + 1 != host and not text.startswith(_REMOVED, colon + 1):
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


def _assigned(text):
    """name=value, quoted or not (PGPASSWORD=…, client_secret="…")."""
    n = 0
    for name, least in _NAMES:
        for_name = re.compile(name + rb' *=(?!=) *(["\']?)', re.IGNORECASE)
        at = 0
        while m := for_name.search(text, at):
            at = m.start() + 1
            end = text.find(m[1], m.end()) if m[1] else (e.start() if (e := _END.search(text, m.end())) else -1)
            end = len(text) if end < 0 else end
            if end - m.end() >= least and not text.startswith(_REMOVED, m.end()):
                text = text[:m.end()] + _REMOVED + text[end:]
                n += 1
    return text, n


def _all(text, open_):
    text, n, open_ = _key_blocks(text, open_)
    for step in (_url_passwords, None, _tokens, _assigned):
        text, k = step(text) if step else _BEARER.subn(rb'\1' + _REMOVED, text)
        n += k
    return text, n, open_


def remove(text, open_=False):
    """`text` with [removed] for each secret, how many there were, and whether a private key block goes on in the next
    line (`open_`: one does from the line before)."""
    out, n, open_ = _all(text.encode('utf-8', 'surrogatepass'), open_)
    return out.decode('utf-8', 'surrogatepass'), n, open_


def remove_value(value, name):
    """A setting's value: all of it when its name says that it is a secret; and how many were removed."""
    if name.lower().endswith(tuple(n.decode() for n, _ in _NAMES)):
        return (value, 0) if value in ('', REMOVED) else (REMOVED, 1)
    return remove(value)[:2]


def holds_key(data):
    """Whether the bytes of a source hold a private key or a token."""
    text, n, _ = _key_blocks(data, False)
    return n > 0 or _tokens(text)[1] > 0
