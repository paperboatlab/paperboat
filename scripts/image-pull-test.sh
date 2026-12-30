#!/usr/bin/env bash
# usage: scripts/image-pull-test.sh : image-pull.sh's own test, with a docker of its own. A pull that fails, as of a
# registry that doesn't answer, is tried again; after three tries the step fails.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
fail() { echo "image-pull-test.sh: $*" >&2; cat "$t/log" "$t/out" >&2; exit 1; }
mkdir "$t/bin"
# every call written down; it fails while `fails` is above 0
cat > "$t/bin/docker" <<STUB
#!/bin/sh
echo "docker \$*" >> "$t/log"
n=\$(cat "$t/fails")
if [ \$n -gt 0 ]; then echo \$((n - 1)) > "$t/fails"; echo "i/o timeout" >&2; exit 1; fi
STUB
chmod +x "$t/bin/docker"
run() {  # <pulls that fail>
  echo "$1" > "$t/fails"
  : > "$t/log"
  PATH="$t/bin:$PATH" IMAGE_PULL_PAUSE=0 "$here/image-pull.sh" docker --platform linux/amd64 example.org/image:1 > "$t/out" 2>&1
}
pulled="docker pull -q --platform linux/amd64 example.org/image:1"
run 0 || fail "a registry that answers: exit $?"
[ "$(cat "$t/log")" = "$pulled" ] || fail "a registry that answers"
run 2 || fail "two tries that fail: exit $?"
[ "$(grep -cxF "$pulled" "$t/log")" = 3 ] || fail "two tries that fail"
rc=0
run 3 || rc=$?
[ "$rc" = 1 ] || fail "a registry that stays silent: exit $rc"
[ "$(grep -cxF "$pulled" "$t/log")" = 3 ] || fail "a registry that stays silent"
echo "image-pull-test.sh: passed"
