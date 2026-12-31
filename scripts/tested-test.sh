#!/usr/bin/env bash
# usage: scripts/tested-test.sh : the test of .github/actions/tested, with a stand-in gh that answers from a file and runs
# the action's --jq over it
set -euo pipefail
action=$(cd "$(dirname "$0")/.." && pwd -P)/.github/actions/tested/tested.sh
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
fail() { echo "tested-test.sh: $*" >&2; exit 1; }
mkdir "$t/bin"
cat > "$t/bin/gh" <<'GH'
#!/usr/bin/env bash
# gh api <path> --jq <filter>
[ "$1" = api ] && [ "$3" = --jq ] || { echo "stand-in gh: $*" >&2; exit 2; }
echo "$2" >> "$ASKED"
[ -f "$ANSWER" ] || { echo "HTTP 502" >&2; exit 1; }
exec jq -r "$4" "$ANSWER"
GH
chmod +x "$t/bin/gh"
# <event> <ref> [<GitHub's answer>; none: the question fails] : what the action writes
run() {
  rm -f "$t/answer"
  : > "$t/out"
  : > "$t/asked"
  [ $# -lt 3 ] || printf '%s' "$3" > "$t/answer"
  env -u GITHUB_STEP_SUMMARY PATH="$t/bin:$PATH" ANSWER="$t/answer" ASKED="$t/asked" GITHUB_OUTPUT="$t/out" \
    GITHUB_EVENT_NAME="$1" GITHUB_REF="$2" GITHUB_SHA=abc GITHUB_REPOSITORY=o/r "$action" > "$t/log" 2>&1 ||
    fail "$1 $2: the action failed: $(cat "$t/log")"
  cat "$t/out"
}
# <event> <conclusion> <commit> : an answer with one run
of() { printf '{"workflow_runs":[{"event":"%s","conclusion":"%s","head_sha":"%s","html_url":"u"}]}' "$@"; }
main=refs/heads/main green=$(of merge_group success abc)

[ "$(run push $main "$green")" = queued=true ] || fail "a green run of the queue: $(cat "$t/log")"
grep -q '^repos/o/r/actions/workflows/ci.yml/runs?head_sha=abc&event=merge_group&' "$t/asked" || fail "asked: $(cat "$t/asked")"
[ "$(run push $main "$(of pull_request success abc)")" = queued=false ] || fail "a pull request's run counted"
[ "$(run push $main "$(of merge_group failure abc)")" = queued=false ] || fail "a red run of the queue counted"
[ "$(run push $main "$(of merge_group success def)")" = queued=false ] || fail "another commit's run counted"
[ "$(run push $main '{"workflow_runs":[]}')" = queued=false ] || fail "no run"
[ "$(run push $main)" = queued=false ] || fail "a failed question"
[ "$(run push $main 'no JSON')" = queued=false ] || fail "an answer that doesn't read"
# nothing else leaves a job out, and GitHub isn't asked
for other in "pull_request refs/pull/1/merge" "merge_group refs/heads/gh-readonly-queue/main/pr-1" "push refs/tags/v1.0.0" "workflow_dispatch $main"; do
  # shellcheck disable=SC2086  # the event and the ref
  [ "$(run $other "$green")" = queued=false ] || fail "$other: left out"
  [ ! -s "$t/asked" ] || fail "$other: asked GitHub"
done
echo "tested-test.sh: ok"
