The OpenModelica runtime's library: `serve.pl`, session mode (paperboat-runtime/0) in front of omc's
ZeroMQ server, so the container keeps `--network=none`. Perl with core modules only: the upstream omc
image has no Python.

Natively (`[native]`, `--native`) omc's ZeroMQ server is on the host's loopback with no authentication, so
serve.pl refuses to start it where other users have an account or processes on the computer; run omc in a
container (podman) there. Accounts come from `getpwent`: local ones always, a directory's (SSSD, LDAP) only
when it enumerates them, which SSSD doesn't by default. A directory user is then seen only while they have
processes running here, so on a shared machine with directory logins use podman anyway.
