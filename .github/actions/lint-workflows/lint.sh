#!/usr/bin/env bash
# usage: .github/actions/lint-workflows/lint.sh [<workflow or action.yml>...] : lint the .github/workflows/*.yml of the
# repository it is run in (actionlint when installed, else a YAML parse) and its .github/actions/*/action.yml (a YAML
# parse: actionlint reads no action). One copy for every repository: this folder's action runs it.
# A workflow GitHub can't parse never runs and says so nowhere but its own run list: a tag would start no release.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
shopt -s nullglob
[ $# -gt 0 ] || set -- .github/workflows/*.y*ml .github/actions/*/action.y*ml
flows=() actions=()
for f in "$@"; do
  case $f in */action.y*ml) actions+=("$f") ;; *) flows+=("$f") ;; esac
done
if command -v actionlint >/dev/null && [ ${#flows[@]} -gt 0 ]; then
  actionlint -shellcheck= "${flows[@]}"
  flows=()
fi
[ ${#flows[@]} -gt 0 ] || [ ${#actions[@]} -gt 0 ] || exit 0
command -v python3 >/dev/null && python3 -c 'import yaml' 2>/dev/null ||
  { echo "lint-workflows: needs python3 with PyYAML (python3-yaml), or actionlint for workflows alone" >&2; exit 1; }
# either list can be empty here: a Mac's bash 3.2 takes an empty "${list[@]}" for an unbound variable
python3 - "${#flows[@]}" ${flows[@]+"${flows[@]}"} ${actions[@]+"${actions[@]}"} <<'PY'
import sys, yaml
n = int(sys.argv[1])
bad = 0
for i, f in enumerate(sys.argv[2:]):
    try:
        doc = yaml.safe_load(open(f))
        if not isinstance(doc, dict):
            raise ValueError("not a mapping")
        if i < n:
            # `on` parses as True in YAML 1.1
            if "jobs" not in doc or not ({"on", True} & doc.keys()):
                raise ValueError("not a workflow: no `on` or `jobs`")
        else:
            runs = doc.get("runs")
            if not doc.get("name") or not isinstance(runs, dict) or "using" not in runs:
                raise ValueError("not an action: no `name`, or no `runs.using`")
            if runs["using"] == "composite":
                for j, s in enumerate(runs.get("steps") or [None]):
                    if not isinstance(s, dict) or not ({"run", "uses"} & s.keys()):
                        raise ValueError(f"step {j + 1}: no `run` or `uses`")
                    if "run" in s and "shell" not in s:
                        raise ValueError(f"step {j + 1}: a composite action's `run` needs a `shell`")
            for k, v in (doc.get("inputs") or {}).items():
                if not isinstance(v, dict) or "description" not in v:
                    raise ValueError(f"input {k}: no `description`")
        print(f"ok   {f}")
    except (yaml.YAMLError, ValueError, OSError) as e:
        bad += 1
        print(f"FAIL {f}: {e}", file=sys.stderr)
sys.exit(1 if bad else 0)
PY
