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
printf '#!/bin/sh\necho "dpkg $*" >> "%s"\n' "$t/log" > "$t/bin/dpkg"
# every call written down; an `update` hangs while `hangs` is above 0
cat > "$t/bin/apt-get" <<STUB
#!/bin/sh
for a; do case \$a in update|install) verb=\$a ;; esac; done
echo "apt-get \$verb" >> "$t/log"
[ \$verb = install ] && echo "\$*" >> "$t/installed"
n=\$(cat "$t/hangs")
if [ \$verb = update ] && [ \$n -gt 0 ]; then echo \$((n - 1)) > "$t/hangs"; exec sleep 60; fi
STUB
chmod +x "$t/bin/"*
run() {  # <updates that hang>
  echo "$1" > "$t/hangs"
  : > "$t/log"
  : > "$t/installed"
  PATH="$t/bin:$PATH" APT_INSTALL_LIMIT=2 timeout 30 "$here/apt-install.sh" --no-upgrade ninja-build > "$t/out" 2>&1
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
echo "apt-install-test.sh: passed"
