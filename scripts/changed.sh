#!/usr/bin/env bash
# usage: scripts/changed.sh <name>=<pathspec>[,<pathspec>...]... : prints <name>=true|false per group (and appends it to $GITHUB_OUTPUT in CI)
# A group is true when a file it names changed since BASE (default: HEAD^1 on a pull request, else the merge-base with
# origin/<default branch>; in the merge queue the workflow gives it, github.event.merge_group.base_sha, fetched if this
# clone lacks it). Pathspecs are git's, no comma inside one: a folder (engine), a glob (':(glob)**/x.txt'), ':!docs'.
# Off a pull request and the merge queue in CI (push, schedule, workflow_dispatch) every group is true: those runs do
# everything. If the base can't be told, it fails, and a job that runs unless told false runs.
set -euo pipefail
[ $# -gt 0 ] || { sed -n 2p "$0" >&2; exit 2; }
all=
if [ -n "${GITHUB_EVENT_NAME:-}" ] && [ "$GITHUB_EVENT_NAME" != pull_request ] && [ "$GITHUB_EVENT_NAME" != merge_group ]; then
  all="a $GITHUB_EVENT_NAME run does everything"
else
  if [ -z "${BASE:-}" ]; then
    if [ "${GITHUB_EVENT_NAME:-}" = pull_request ]; then BASE=HEAD^1  # the merge commit's first parent: the base branch
    elif [ "${GITHUB_EVENT_NAME:-}" = merge_group ]; then echo "changed.sh: no BASE (github.event.merge_group.base_sha)" >&2; exit 1
    else BASE=$(git merge-base "$(git rev-parse --abbrev-ref origin/HEAD 2>/dev/null || echo origin/main)" HEAD); fi
  fi
  # a queue's base can lie below the checkout's depth
  [ "${GITHUB_EVENT_NAME:-}" != merge_group ] || git rev-parse -q --verify "$BASE^{commit}" >/dev/null || git fetch -q --depth 1 origin "$BASE" || true
  git rev-parse -q --verify "$BASE^{commit}" >/dev/null || { echo "changed.sh: no commit $BASE (fetch-depth: 2 on a pull request)" >&2; exit 1; }
fi
for group in "$@"; do
  name=${group%%=*}
  [ "$name" != "$group" ] || { echo "changed.sh: '$group' is not <name>=<pathspec>" >&2; exit 2; }
  IFS=, read -ra specs <<< "${group#*=}"
  if [ -n "$all" ]; then v=true why=$all
  else
    files=$(git diff --name-only "$BASE" HEAD -- "${specs[@]}") || { echo "changed.sh: git diff failed for $name" >&2; exit 1; }
    if [ -n "$files" ]; then v=true why="changed: $(echo "$files" | head -3 | paste -sd' ' -)"
    else v=false why="nothing under ${group#*=} changed"; fi
  fi
  echo "$name=$v" | tee -a "${GITHUB_OUTPUT:-/dev/null}"
  echo "  $why" >&2
  [ -z "${GITHUB_STEP_SUMMARY:-}" ] || echo "- **$name**: $v ($why)" >> "$GITHUB_STEP_SUMMARY"
done
