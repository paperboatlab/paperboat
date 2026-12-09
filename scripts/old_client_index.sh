#!/usr/bin/env bash
# usage: scripts/old_client_index.sh <version> [<index folder>] : paperboat <version>'s own client (its Linux x86_64 deb, from
# its GitHub release) reads an index with app packages (P9, pb#261): `index add` takes it, `package search` lists every
# package and exits 0, and `app list` still works. An older client skips what it can't read and says so; it never fails
# on the whole index. An app's app.toml (packages/<name>/<version>/app.toml) is a folder it never reads, so it says
# nothing about one (QA of 0.6.0, N11: a <version>.app.toml beside the entry was a warning on every command). Default index: tests/data/index-apps.
# Needs gh (GH_TOKEN in CI), ar and tar. Its home is a temporary folder, its platform index none.
set -euo pipefail
cd "$(dirname "$0")/.."
v=${1:?usage: scripts/old_client_index.sh <version> [<index folder>]}
idx=$(realpath "${2:-tests/data/index-apps}")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
gh release download "v$v" -R paperboatlab/paperboat -p "paperboat-cli_${v}-1_amd64.deb" -D "$work"
(cd "$work" && ar x ./*.deb && mkdir root && tar -xf data.tar.* -C root)
pb="$work/root/usr/bin/paperboat"
mkdir -p "$work/data" "$work/home"
: > "$work/data/indexes.toml"  # no platform index: only this one (its other data files are the release's own)
export PAPERBOAT_HOME="$work/home" PAPERBOAT_DATA_DIR="$work/data" PAPERBOAT_RUNTIME_DIR="$work/run"
"$pb" --version
"$pb" index add fixture "$idx"
"$pb" package search --json > "$work/search.json" 2> "$work/search.err" || { cat "$work/search.err" >&2; echo "paperboat $v: package search failed over the index" >&2; exit 1; }
cat "$work/search.err" >&2
"$pb" app list > /dev/null 2>> "$work/search.err"
if grep -q "app\.toml" "$work/search.err"; then echo "paperboat $v warns about an app's app.toml in the index" >&2; exit 1; fi
python3 - "$work/search.json" "$idx" <<'PY'
import json, sys
from pathlib import Path
found = {p["name"] for p in json.load(open(sys.argv[1]))}
want = {d.name for d in (Path(sys.argv[2]) / "packages").iterdir() if d.is_dir()}
if not want <= found:
    sys.exit(f"an older paperboat lost packages it can read: {sorted(want - found)} (it listed {sorted(found)})")
print(f"paperboat lists {len(found)} packages: {', '.join(sorted(found))}")
PY
