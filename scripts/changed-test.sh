#!/usr/bin/env bash
# usage: scripts/changed-test.sh : changed.sh's own test, in a throwaway git repository: a group whose files changed is
# true and names them, one that didn't is false. With a paste that, as macOS's, reads no stdin unless told `-`
# (paperboat-examples#89, the same script there).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
t=$(cd "$(mktemp -d)" && pwd -P)
trap 'rm -rf "$t"' EXIT
fail() { echo "changed-test.sh: $*" >&2; exit 1; }
# BSD paste: with no file operand it prints its usage and fails
real=$(command -v paste)
mkdir "$t/bin"
printf '#!/bin/sh\nfor a; do case $a in -s|-d*|-sd*) ;; *) exec %s "$@" ;; esac; done\necho "usage: paste [-s] [-d delimiters] file ..." >&2; exit 1\n' "$real" > "$t/bin/paste"
chmod +x "$t/bin/paste"
git init -q "$t/repo"
cd "$t/repo"
g() { git -c user.name=t -c user.email=t@t -c commit.gpgsign=false "$@"; }
mkdir a b && echo 1 > a/x && echo 1 > b/y && g add . && g commit -qm one
echo 2 > a/x && echo 2 > a/z && g add . && g commit -qm two
out=$(env -u GITHUB_EVENT_NAME -u GITHUB_OUTPUT -u GITHUB_STEP_SUMMARY -u GH_TOKEN BASE=HEAD^ PATH="$t/bin:$PATH" \
  "$here/changed.sh" a=a b=b 2> "$t/err") || fail "changed.sh failed: $(cat "$t/err")"
[ "$out" = "$(printf 'a=true\nb=false')" ] || fail "groups: $out"
grep -qx '  changed: a/x a/z' "$t/err" || fail "why: $(cat "$t/err")"
# in the merge queue: from the base the workflow gives it, in a shallow clone too, fetched; with none it fails
git clone -q --depth 1 "file://$t/repo" "$t/queue"
base=$(git rev-parse HEAD^)
out=$(cd "$t/queue" && env -u GITHUB_OUTPUT -u GITHUB_STEP_SUMMARY GITHUB_EVENT_NAME=merge_group BASE="$base" "$here/changed.sh" a=a b=b 2> "$t/err") ||
  fail "merge_group: $(cat "$t/err")"
[ "$out" = "$(printf 'a=true\nb=false')" ] || fail "merge_group groups: $out"
! env -u BASE -u GITHUB_OUTPUT -u GITHUB_STEP_SUMMARY GITHUB_EVENT_NAME=merge_group "$here/changed.sh" a=a >/dev/null 2>&1 ||
  fail "merge_group with no base passed"
echo "changed-test.sh: ok"
