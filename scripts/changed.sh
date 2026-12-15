#!/usr/bin/env bash
# usage: scripts/changed.sh <name>=<pathspec>[,<pathspec>...]... : prints <name>=true|false per group (and appends it to $GITHUB_OUTPUT in CI)
# A group is true when a file it names changed since BASE (default: HEAD^1 on a pull request, else the merge-base with
# origin/<default branch>). Pathspecs are git's, no comma inside one: a folder (engine), a glob (':(glob)**/x.txt'), ':!docs'. Off a pull
# request in CI (push, schedule, workflow_dispatch) every group is true: those runs do everything. So is every group of a
# pull request labelled full-ci, read from GitHub when the run starts (GH_TOKEN): label it, then re-run or push. If the
# labels can't be read, it fails, and a job that runs unless told false runs.
set -euo pipefail
[ $# -gt 0 ] || { sed -n 2p "$0" >&2; exit 2; }
all=
labels=
if [ "${GITHUB_EVENT_NAME:-}" = pull_request ] && [ -n "${GH_TOKEN:-}" ]; then
  pr=$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["pull_request"]["number"])' "$GITHUB_EVENT_PATH")
  labels=$(gh api "repos/$GITHUB_REPOSITORY/issues/$pr/labels" --jq '.[].name') || { echo "changed.sh: can't read the pull request's labels" >&2; exit 1; }
fi
if [ -n "${GITHUB_EVENT_NAME:-}" ] && [ "$GITHUB_EVENT_NAME" != pull_request ]; then
  all="a $GITHUB_EVENT_NAME run does everything"
elif grep -qx full-ci <<< "$labels"; then
  all="the pull request is labelled full-ci"
else
  if [ -z "${BASE:-}" ]; then
    if [ "${GITHUB_EVENT_NAME:-}" = pull_request ]; then BASE=HEAD^1  # the merge commit's first parent: the base branch
    else BASE=$(git merge-base "$(git rev-parse --abbrev-ref origin/HEAD 2>/dev/null || echo origin/main)" HEAD); fi
  fi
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
