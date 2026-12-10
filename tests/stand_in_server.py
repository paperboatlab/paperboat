# The CLI tests' stand-in app server: `stand_in_server.py <port> <folder>` serves the folder on 127.0.0.1:<port>, as
# `python3 -m http.server <port> --bind 127.0.0.1 --directory <folder>` does, without the reverse DNS lookup of its
# address that http.server's HTTPServer makes after it binds and before it listens (socket.getfqdn). On a macOS runner
# that lookup could take longer than the 30 s `app open` waits for an app's port: the CLI was killed by the tests' own
# 30 s timeout first, and said nothing (the v0.6.0 tag's package run).
import functools
import http.server
import socketserver
import sys


class Server(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


port, folder = int(sys.argv[1]), sys.argv[2]
Server(("127.0.0.1", port), functools.partial(http.server.SimpleHTTPRequestHandler, directory=folder)).serve_forever()
