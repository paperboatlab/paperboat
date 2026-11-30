The OpenModelica runtime's library: `serve.pl`, session mode (paperboat-runtime/0) in front of omc's
ZeroMQ server, so the container keeps `--network=none`. Perl with core modules only: the upstream omc
image has no Python.

Natively (`[native]`, `--native`) omc's ZeroMQ server is on the host's loopback with no authentication, so
serve.pl refuses to start it where other users have an account or processes on the computer; run omc in a
container (podman) there.
