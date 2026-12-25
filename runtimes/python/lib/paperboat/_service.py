"""A session's own way to the pbr service (docs/pbr/api.md 1.1): the socket $PAPERBOAT_PBR names, which reaches the
session's project and its work folder with the session's rights. Where there is none, or it has no service behind it, or
a file is elsewhere, the library reads and writes by itself."""

import errno
import http.client
import io
import json
import os
import socket
import urllib.parse

from . import pbr


class Gone(OSError):
    """No service answers on the socket."""


class _Connection(http.client.HTTPConnection):
    def __init__(self, path):
        super().__init__('localhost')
        self._path = path

    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(self._path)


class _Body(io.RawIOBase):
    """An answer's body as it comes; one that breaks off is an OSError, never a short file."""

    def __init__(self, connection, answer):
        self._connection, self._answer = connection, answer

    def readable(self):
        return True

    def readinto(self, into):
        try:
            return self._answer.readinto(into)
        except http.client.HTTPException as e:
            raise OSError(errno.EIO, f'the pbr service stopped half-way: {e!r}') from e

    def close(self):
        if not self.closed:
            self._answer.close()
            self._connection.close()
        super().close()


class File:
    """A file the session's socket reaches: its `root` there and its `path` in it; `given` is as the caller has it."""

    def __init__(self, socket_, root, path, given):
        self.socket, self.root, self.path, self.given = socket_, root, path, given

    def ask(self, method, route, query=None, body=None, type_='application/json', headers=None):
        """The answer's body, a stream; its error is the one the library alone would raise for it."""
        query = ({'root': self.root} if self.root else {}) | (query or {})
        q = urllib.parse.urlencode(query, quote_via=urllib.parse.quote)
        if isinstance(body, (dict, list)):
            body = json.dumps(body, ensure_ascii=False, allow_nan=False)
        connection = _Connection(self.socket)
        try:
            sent = {'Paperboat-Pbr': '0'} | ({} if body is None else {'Content-Type': type_}) | (headers or {})
            connection.request(method, f'/pbr/0/{route}?{q}', body.encode() if isinstance(body, str) else body, sent)
            answer = connection.getresponse()
        except (OSError, http.client.HTTPException) as e:
            connection.close()
            raise Gone(errno.EIO, f'the pbr service went away: {e!r}') from e
        stream = io.BufferedReader(_Body(connection, answer), 1 << 16)
        if answer.status == 200:
            return stream
        with stream:
            text = stream.read()
        try:
            error = json.loads(text)['error']
            code, message = error['code'], error['message']
        except (ValueError, KeyError, TypeError):
            code, message = 'io', f'the pbr service answered {answer.status}'
        if answer.status == 503:
            raise Gone(errno.EIO, message)
        if code == 'refused':
            raise PermissionError(errno.EACCES, message, self.given)
        if code == 'missing':
            raise FileNotFoundError(errno.ENOENT, message, self.given)
        if code == 'io':
            raise OSError(errno.EIO, message, self.given)
        raise pbr.PbrError(f'{self.given}: {message}')

    def take(self, *args, **kwargs):
        with self.ask(*args, **kwargs) as answer:
            return json.load(answer)

    def of_file(self, method, route, query=None, **kwargs):
        """A route that takes the file's path."""
        return self.ask(method, route, {'path': self.path, **(query or {})}, **kwargs)


APPS_OWN = {'.paperboat', '.malachite'}  # in a project: the service refuses a file there
_roots = {}  # by socket: (which one is there, its roots)


def _roots_of(path):
    s = os.stat(path)
    there = (s.st_ino, s.st_ctime_ns)
    if _roots.get(path, (None,))[0] != there:
        hello = File(path, '', '', path).take('GET', 'hello')
        roots = [(os.path.realpath(r['dir']), r['root']) for r in hello.get('roots', ())]
        _roots[path] = (there, sorted(roots, key=lambda r: -len(r[0])))  # the work folder may be in the project
    return _roots[path][1]


def file(path, last_link=False):
    """The File at `path` when the session's socket reaches it, else None. `last_link`: a link at `path` itself is
    followed, as reading a file does; one that is written over is replaced."""
    sock = os.environ.get('PAPERBOAT_PBR')
    if not sock:
        return None
    given = os.path.abspath(os.fsdecode(path))
    parent, name = os.path.split(given)
    at = os.path.realpath(given) if last_link else os.path.join(os.path.realpath(parent), name)
    if not at.endswith(('.pbr', '.pbr.writing')):
        return None
    try:
        roots = _roots_of(sock)
    except (OSError, pbr.PbrError):
        return None  # no service behind it: alone
    for folder, root in roots:
        if at.startswith(os.path.join(folder, '')):
            names = os.path.relpath(at, folder).split(os.sep)
            hidden = [n for n in names if n[0] == '.' and not (n is names[-1] and n.endswith('.writing'))]
            if hidden and names[0].lower() not in APPS_OWN:
                return None  # a hidden folder of the person's own is nothing to the service
            return File(sock, root, '/'.join(names), os.fsdecode(path))
    return None


class Unsaid(ValueError):
    """A value of a manifest that JSON can't carry to the service as it is."""


def said(v, times=(), path=()):
    """A manifest's values as JSON, each double one that reads back to its bits. `times`: the keys whose text the
    service makes a time of; a time anywhere else would come out as text there, and text there as a time."""
    from datetime import datetime  # noqa: PLC0415

    if isinstance(v, dict):
        return {k: said(x, times, (*path, k)) for k, x in v.items()}
    if isinstance(v, (list, tuple)):
        return [said(x, times, path) for x in v]
    if path in times:
        if isinstance(v, datetime) and v.tzinfo is not None:
            return pbr.format_time(v)
        raise Unsaid('.'.join(path))
    if isinstance(v, (bool, str)) or isinstance(v, int) and pbr.I64_MIN <= v <= pbr.I64_MAX:
        return v
    if isinstance(v, float) and v == v and abs(v) != float('inf'):
        return v
    raise Unsaid('.'.join(path))
