#!/usr/bin/env bash
# usage: scripts/lint-workflows.sh [<workflow>...] : lint .github/workflows/*.yml (every action pinned to a commit; actionlint when installed, else a YAML parse)
# A workflow GitHub can't parse never runs and says so nowhere but its own run list: a tag would start no release.
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -gt 0 ] || set -- .github/workflows/*.y*ml
# every action pinned to a commit, its tag in a comment (pb#182): a moved tag never runs with the release's credentials
# (a step's `uses:` or a flow mapping's `{uses: …}`, quoted or not)
if unpinned=$(grep -nE '(^[[:space:]-]*|\{[[:space:]]*)uses:' "$@" .github/actions/*/action.yml |
  grep -vE '^[^#]*uses:[[:space:]]*["'"'"']?(\./|[^@[:space:]"'"'"']+@[0-9a-f]{40}(["'"'"'[:space:],}]|$))'); then
  echo "lint-workflows.sh: pin these to a commit SHA, with the tag in a comment:" >&2
  echo "$unpinned" >&2
  exit 1
fi
if command -v actionlint >/dev/null; then exec actionlint -shellcheck= "$@"; fi
command -v python3 >/dev/null && python3 -c 'import yaml' 2>/dev/null ||
  { echo "lint-workflows.sh: needs actionlint, or python3 with PyYAML (python3-yaml)" >&2; exit 1; }
python3 - "$@" <<'PY'
import sys, yaml
bad = 0
for f in sys.argv[1:]:
    try:
        doc = yaml.safe_load(open(f))
        # `on` parses as True in YAML 1.1
        if not isinstance(doc, dict) or "jobs" not in doc or not ({"on", True} & doc.keys()):
            raise ValueError("not a workflow: no `on` or `jobs`")
        print(f"ok   {f}")
    except (yaml.YAMLError, ValueError) as e:
        bad += 1
        print(f"FAIL {f}: {e}", file=sys.stderr)
sys.exit(1 if bad else 0)
PY
