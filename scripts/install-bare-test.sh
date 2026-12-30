#!/usr/bin/env bash
# usage: scripts/install-bare-test.sh : install-bare.sh's refresh, with a zypper of its own and nothing of this machine's
# on the PATH. A mirror that fails is asked again after a pause; after three tries the step fails and nothing is installed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
fail() { echo "install-bare-test.sh: $*" >&2; cat "$t/log" "$t/out" >&2; exit 1; }
mkdir "$t/bin" "$t/pkg"
for tool in cat tee grep sed; do ln -s "$(command -v "$tool")" "$t/bin/$tool"; done
# every call written down; a refresh fails while `fails` is above 0, as zypper does when one repository is skipped
cat > "$t/bin/zypper" <<STUB
#!/bin/sh
echo "zypper \$*" >> "$t/log"
case \$* in *refresh)
  n=\$(cat "$t/fails")
  if [ \$n -gt 0 ]; then echo \$((n - 1)) > "$t/fails"; echo "Skipping repository" >&2; exit 4; fi ;;
esac
STUB
printf '#!/bin/sh\necho "sleep $1" >> "%s"\n' "$t/log" > "$t/bin/sleep"
printf '#!/bin/sh\necho "paperboatlab fetched"\n' > "$t/bin/paperboat"
for program in git curl ssh-keygen tar; do printf '#!/bin/sh\n' > "$t/bin/$program"; done
chmod +x "$t/bin/zypper" "$t/bin/sleep" "$t/bin/paperboat" "$t/bin/git" "$t/bin/curl" "$t/bin/ssh-keygen" "$t/bin/tar"
run() {  # <refreshes that fail>
  echo "$1" > "$t/fails"
  : > "$t/log"
  PATH="$t/bin" TMPDIR="$t" /bin/sh "$here/install-bare.sh" "$t/pkg" > "$t/out" 2>&1
}
said() { sed "s|$t/pkg|pkg|" "$t/log" | paste -sd, -; }
refresh="zypper -n --no-gpg-checks refresh"
install="zypper -n --no-gpg-checks install --no-recommends pkg/paperboat-cli-*.rpm"
run 0 || fail "a mirror that answers: exit $?"
[ "$(said)" = "$refresh,$install" ] || fail "a mirror that answers"
run 2 || fail "two tries that fail: exit $?"
[ "$(said)" = "$refresh,sleep 60,$refresh,sleep 240,$refresh,$install" ] || fail "two tries that fail"
rc=0
run 3 || rc=$?
[ "$rc" = 1 ] || fail "a mirror that stays broken: exit $rc"
[ "$(said)" = "$refresh,sleep 60,$refresh,sleep 240,$refresh" ] || fail "a mirror that stays broken"
grep -q '^::error::.*mirror' "$t/out" || fail "it does not say it is the mirror"
echo "install-bare-test.sh: passed"
