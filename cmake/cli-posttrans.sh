#!/bin/sh
# paperboat-cli, after an install or upgrade (rpm's posttrans; deb's postinst configure): a user's share that runs
# starts again on the new version (at the end of this file), and a user's paperboatd that
# still runs the binary this upgrade replaced serves the version before, with its runtime registry (QA of 0.5.0, B1).
# Each such one is asked, as its user and on its own socket, to stop if nothing runs in it (`paperboat daemon stop
# --if-idle`); the next client starts the new one in the user's own session. One that runs something is left alone:
# the CLI says so when it connects, and paperboatd itself exits once nothing runs in it (one from 0.5.0 on).
# No daemon is signalled, killed or started from here, and a failure never fails the install. The daemon is only ever
# reached through its socket, by the CLI running as the daemon's user with a clean environment, within 30 s: a daemon
# that doesn't answer (stopped, hung) can't hold up the transaction.
# Only daemons the CLI started from /usr/bin (a checkout's, a sandbox's or another prefix's are not this package's).
case "${1:-}" in abort-* | triggered | remove | purge) exit 0 ;; esac
proc=${PAPERBOAT_PROC:-/proc}  # the tests' stand-in for /proc
# at most $1 s (coreutils' timeout; the tests also run where there is none)
limit() { if command -v timeout >/dev/null 2>&1; then timeout -k 5 "$@"; else shift; "$@"; fi; }
# the rule for Arduino boards (lib/udev/rules.d) counts at once, for a board that is plugged in already. Where there is
# no udevadm (a container) there is nothing to tell, and a udev that can't be asked reads it at its next start
if command -v udevadm >/dev/null 2>&1; then
  limit 30 udevadm control --reload >/dev/null 2>&1 </dev/null || :
  limit 30 udevadm trigger --subsystem-match=tty >/dev/null 2>&1 </dev/null || :
fi
for d in "$proc"/[0-9]*; do
  # in braces: redirections apply left to right, so a < that fails (a process that ended since the glob) is said
  # before a 2> after it applies (QA of 0.5.0, P1)
  sock=$({ tr '\0' '\n' <"$d/cmdline"; } 2>/dev/null | sed -n '/^--socket$/{n;p;q;}')
  uid=$(sed -n 's/^Uid:[[:space:]]*\([0-9]*\).*/\1/p' "$d/status" 2>/dev/null)
  [ -n "$uid" ] && [ -n "$sock" ] || continue
  entry=$(getent passwd "$uid") || continue
  # no percent sign anywhere: CPack puts this file in the rpm spec, whose macros would change it
  user=$(echo "$entry" | cut -d: -f1) home=$(echo "$entry" | cut -d: -f6)
  # root without CAP_SYS_PTRACE (a container's) can't read another user's exe link: its owner can
  exe=$(readlink "$d/exe" 2>/dev/null) || exe=$(limit 10 runuser -u "$user" -- readlink "$d/exe" 2>/dev/null) || continue
  [ "$exe" = "/usr/bin/paperboatd (deleted)" ] || continue
  limit 30 runuser -u "$user" -- env -i HOME="$home" PATH=/usr/bin:/bin \
    /usr/bin/paperboat daemon stop --if-idle --socket "$sock" >/dev/null 2>&1 </dev/null || :
done
# A share (a user's paperboat-share.service) goes on with the version before until it starts again, so each user's
# systemd is asked for that, and doesn't keep the transaction waiting. try-restart leaves one that isn't running off;
# one in a terminal is no unit's. Where a user's systemd can't be asked (none runs, a container), the next `paperboat`
# command says that the share runs the version before.
runtime=${PAPERBOAT_USER_RUNTIME_DIRS:-/run/user}  # the tests' stand-in for /run/user
for rt in "$runtime"/[0-9]*; do
  [ -e "$rt/systemd" ] || continue  # no systemd of this user's runs
  entry=$(getent passwd "${rt##*/}") || continue
  user=$(echo "$entry" | cut -d: -f1) home=$(echo "$entry" | cut -d: -f6)
  [ -n "$user" ] || continue
  limit 30 runuser -u "$user" -- env -i HOME="$home" PATH=/usr/bin:/bin XDG_RUNTIME_DIR="$rt" \
    systemctl --user daemon-reload >/dev/null 2>&1 </dev/null || :
  limit 30 runuser -u "$user" -- env -i HOME="$home" PATH=/usr/bin:/bin XDG_RUNTIME_DIR="$rt" \
    systemctl --user --no-block try-restart paperboat-share.service >/dev/null 2>&1 </dev/null || :
done
exit 0
