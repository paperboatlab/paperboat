#!/usr/bin/env bash
# usage: scripts/apt-install-test.sh : apt-install.sh's own test, with an apt-get, dpkg and sudo of its own. An apt-get
# that hangs, as on a stuck mirror, ends at its limit and is tried again; after three tries the step fails.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
fail() { echo "apt-install-test.sh: $*" >&2; cat "$t/log" "$t/out" >&2; exit 1; }
mkdir "$t/bin"
printf '#!/bin/sh\nexec "$@"\n' > "$t/bin/sudo"
# dpkg's lock is held while the process in `lock` runs
cat > "$t/bin/dpkg" <<STUB
#!/bin/sh
p=\$(cat "$t/lock" 2>/dev/null)
if [ -n "\$p" ] && kill -0 "\$p" 2>/dev/null; then
  echo "dpkg: error: dpkg database lock was locked by another process with pid \$p" >&2; exit 2
fi
echo "dpkg \$*" >> "$t/log"
STUB
# every call written down; an `update` hangs while `hangs` is above 0. An `install` with seconds in `dpkg` leaves a process
# of its own behind, in a process group of its own as apt's dpkg is, which holds the lock that long, and hangs
cat > "$t/bin/apt-get" <<STUB
#!/bin/sh
for a; do case \$a in update|install) verb=\$a ;; esac; done
echo "apt-get \$verb" >> "$t/log"
[ \$verb = install ] && echo "\$*" >> "$t/installed"
s=\$(cat "$t/dpkg")
if [ \$verb = install ] && [ -n "\$s" ]; then
  : > "$t/dpkg"
  setsid sh -c "sleep \$s; echo 'dpkg ended by itself' >> '$t/log'" > /dev/null 2>&1 &
  echo \$! > "$t/lock"
  exec sleep 60
fi
n=\$(cat "$t/hangs")
if [ \$verb = update ] && [ \$n -gt 0 ]; then echo \$((n - 1)) > "$t/hangs"; exec sleep 60; fi
STUB
chmod +x "$t/bin/"*
run() {  # <updates that hang> [<seconds the first install's dpkg keeps the lock>]
  echo "$1" > "$t/hangs"
  echo "${2:-}" > "$t/dpkg"
  : > "$t/lock"
  : > "$t/log"
  : > "$t/installed"
  PATH="$t/bin:$PATH" APT_INSTALL_LIMIT=2 APT_INSTALL_HOLD=6 timeout 30 "$here/apt-install.sh" --no-upgrade ninja-build > "$t/out" 2>&1
}
said() { paste -sd, "$t/log"; }
run 0 || fail "a healthy mirror: exit $?"
[ "$(said)" = "apt-get update,apt-get install" ] || fail "a healthy mirror: $(said)"
grep -qE -- '(^| )install -y --no-upgrade ninja-build$' "$t/installed" || fail "arguments: $(cat "$t/installed")"
run 1 || fail "one hung try: exit $?"
[ "$(said)" = "apt-get update,dpkg --configure -a,apt-get update,apt-get install" ] || fail "one hung try: $(said)"
rc=0
run 3 || rc=$?
[ "$rc" = 1 ] || fail "a mirror that stays stuck: exit $rc"
[ "$(grep -c '^apt-get update$' "$t/log")" = 3 ] || fail "a mirror that stays stuck: $(said)"
! grep -q '^apt-get install$' "$t/log" || fail "installed without its lists: $(said)"
# a try ended at its limit whose dpkg runs on with the lock: waited for, then dpkg --configure -a and the next try
run 0 3 || fail "a dpkg that runs on: exit $?"
[ "$(said)" = "apt-get update,apt-get install,dpkg ended by itself,dpkg --configure -a,apt-get update,apt-get install" ] ||
  fail "a dpkg that runs on: $(said)"
# one that does not let go is ended
run 0 600 || fail "a dpkg that stays: exit $?"
[ "$(said)" = "apt-get update,apt-get install,dpkg --configure -a,apt-get update,apt-get install" ] || fail "a dpkg that stays: $(said)"
! kill -0 "$(cat "$t/lock")" 2>/dev/null || fail "what the try left still runs"
echo "apt-install-test.sh: passed"
