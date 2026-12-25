#!/usr/bin/env bash
# take.sh [<name>...]: takes the scenes beside this script (all, or those named) and moves the pictures into
# ../docs/shots/. In a shell that sourced a test copy's env.sh (see README.md). A scene that fails is named at the
# end; the rest are taken.
set -uo pipefail
: "${PBD_NAME:?first: . <docs-next-env>/copies/<name>/env.sh}"
here=$(cd "$(dirname "$0")" && pwd)
names=("$@")
[ ${#names[@]} -gt 0 ] || { names=("$here"/*.scene.toml); names=("${names[@]##*/}"); names=("${names[@]%.scene.toml}"); }
mkdir -p "$here/../docs/shots"
# what the folders' setup scripts read, and the release list they write (lib.sh, pretend)
export SHOTS_DIR=$here PAPERBOAT_GITHUB_API=file:///home/mei/pretend/github
failed=()
for n in "${names[@]}"; do
  SECONDS=0
  # <name>.env, when there is one, sets what this scene alone needs (a pretend update, no network, another program)
  if (set -a; [ ! -f "$here/$n.env" ] || . "$here/$n.env"; nice -n 15 shots run "$here/$n.scene.toml") > /dev/null; then
    mv "$here/$n-light.webp" "$here/$n-dark.webp" "$here/../docs/shots/"
    echo "$n ${SECONDS}s  light $(du -k --apparent-size "$here/../docs/shots/$n-light.webp" | cut -f1) KB, dark $(du -k --apparent-size "$here/../docs/shots/$n-dark.webp" | cut -f1) KB"
  else
    failed+=("$n"); echo "$n FAILED after ${SECONDS}s"
  fi
done
[ ${#failed[@]} -eq 0 ] || { echo "failed: ${failed[*]}"; exit 1; }
