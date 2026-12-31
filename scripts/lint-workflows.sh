#!/usr/bin/env bash
# usage: scripts/lint-workflows.sh [<workflow>...] : lint .github/workflows/*.yml as every repository does
# (.github/actions/lint-workflows/lint.sh), and every action pinned to a commit, as paperboat's must be
set -euo pipefail
cd "$(dirname "$0")/.."
.github/actions/lint-workflows/lint.sh "$@"
[ $# -gt 0 ] || set -- .github/workflows/*.y*ml
# every action pinned to a commit, its tag in a comment (pb#182): a moved tag never runs with the release's credentials
# (a step's `uses:` or a flow mapping's `{uses: …}`, quoted or not)
if unpinned=$(grep -nE '(^[[:space:]-]*|\{[[:space:]]*)uses:' "$@" .github/actions/*/action.yml |
  grep -vE '^[^#]*uses:[[:space:]]*["'"'"']?(\./|[^@[:space:]"'"'"']+@[0-9a-f]{40}(["'"'"'[:space:],}]|$))'); then
  echo "lint-workflows.sh: pin these to a commit SHA, with the tag in a comment:" >&2
  echo "$unpinned" >&2
  exit 1
fi
