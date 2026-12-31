#!/usr/bin/env bash
# take.sh [<name>...]: takes the scenes beside this script (all, or those named) and moves the pictures into
# ../docs/shots/. In a shell that sourced a test copy's env.sh (see README.md). A scene that fails is named at the
# end; the rest are taken.
set -uo pipefail
: "${PBD_NAME:?first: . <docs-next-env>/copies/<name>/env.sh}"
here=$(cd "$(dirname "$0")" && pwd)
names=("$@")
[ ${#names[@]} -gt 0 ] || {
  names=("$here"/*.scene.toml); names=("${names[@]##*/}"); names=("${names[@]%.scene.toml}")
  for k in "$here"/terminal/*.keys; do k=${k##*/}; names+=("${k%.keys}"); done
  names+=(paperboat-organise-folder-menu paperboat-open-hub-over-app paperboat-join-page)
}
mkdir -p "$here/../docs/shots"
# what the folders' setup scripts read, and the release list they write (lib.sh, pretend)
export SHOTS_DIR=$here PAPERBOAT_GITHUB_API=file:///home/mei/pretend/github
failed=()
for n in "${names[@]}"; do
  SECONDS=0
  if [ -f "$here/terminal/$n.keys" ]; then
    # a terminal, not an app: terminal/<name>.keys says its size in its first line ("# 100 28") and what is typed
    read -r _ columns rows < "$here/terminal/$n.keys"
    if (set -e
        [ ! -f "$here/terminal/$n.sh" ] || inhome sh "$here/terminal/$n.sh" > /dev/null
        inhome node "$here/terminal/take.mjs" "$n" "$columns" "$rows" "$here/terminal/$n.keys" "$here/terminal"
        for t in light dark; do nice -n 15 magick "$here/terminal/$n-$t.raw.png" -define webp:lossless=true "$here/../docs/shots/$n-$t.webp"; done); then
      echo "$n ${SECONDS}s  light $(du -k --apparent-size "$here/../docs/shots/$n-light.webp" | cut -f1) KB, dark $(du -k --apparent-size "$here/../docs/shots/$n-dark.webp" | cut -f1) KB"
    else
      failed+=("$n"); echo "$n FAILED after ${SECONDS}s"
    fi
    continue
  fi
  case $n in paperboat-organise-folder-menu | paperboat-open-hub-over-app)
    # a window of the Launcher (window/take.sh)
    t=$(mktemp -d)
    if "$here/window/take.sh" "$n" "$t" > /dev/null; then
      for s in light dark; do nice -n 15 magick "$t/$n-$s.png" -define webp:lossless=true "$here/../docs/shots/$n-$s.webp"; done
      echo "$n ${SECONDS}s"
    else
      failed+=("$n"); echo "$n FAILED after ${SECONDS}s"
    fi
    rm -rf "$t"
    continue
    ;;
  esac
  if [ "$n" = paperboat-join-page ]; then
    # a page in a browser (page/take.sh)
    t=$(mktemp -d)
    if "$here/page/take.sh" "$n" "$t" > "$t/log"; then
      for s in light dark; do nice -n 15 magick "$t/$n-$s.png" -define webp:lossless=true "$here/../docs/shots/$n-$s.webp"; done
      # the card's own rounded border (corners.sh)
      "$here/corners.sh" "$(awk 'NR == 1 {print $NF}' "$t/log")" "$here/../docs/shots/$n-light.webp" "$here/../docs/shots/$n-dark.webp"
      echo "$n ${SECONDS}s"
    else
      failed+=("$n"); echo "$n FAILED after ${SECONDS}s"
    fi
    rm -rf "$t"
    continue
  fi
  # <name>.env, when there is one, sets what this scene alone needs (a pretend update, no network, another program)
  if (set -a; [ ! -f "$here/$n.env" ] || . "$here/$n.env"; if [ -n "${SHOTS_LAUNCHER_OVERRIDE-}" ]; then
         # another program for the Launcher: named inside the copy's mount, or its env.sh puts the usual one back
         nice -n 15 inhome env SHOTS_LAUNCHER_BIN="$SHOTS_LAUNCHER_OVERRIDE" shots run "$here/$n.scene.toml"
       else nice -n 15 shots run "$here/$n.scene.toml"; fi) > /dev/null; then
    mv "$here/$n-light.webp" "$here/$n-dark.webp" "$here/../docs/shots/"
    # what a scene asks for in its first comments: "# cut-top 1" and "# cut-bottom 20" drop rows the crop took too many,
    # "# corners 14" clears what lies outside its rounded border (corners.sh)
    pictures=("$here/../docs/shots/$n-light.webp" "$here/../docs/shots/$n-dark.webp")
    top=$(sed -n 's/^# cut-top \([0-9]*\).*/\1/p' "$here/$n.scene.toml")
    [ -z "$top" ] || for f in "${pictures[@]}"; do magick "$f" -chop "0x$top" -define webp:lossless=true "$f"; done
    bottom=$(sed -n 's/^# cut-bottom \([0-9]*\).*/\1/p' "$here/$n.scene.toml")
    [ -z "$bottom" ] || for f in "${pictures[@]}"; do magick "$f" -gravity south -chop "0x$bottom" -define webp:lossless=true "$f"; done
    radius=$(sed -n 's/^# corners \([0-9]*\).*/\1/p' "$here/$n.scene.toml")
    [ -z "$radius" ] || "$here/corners.sh" "$radius" "${pictures[@]}"
    echo "$n ${SECONDS}s  light $(du -k --apparent-size "$here/../docs/shots/$n-light.webp" | cut -f1) KB, dark $(du -k --apparent-size "$here/../docs/shots/$n-dark.webp" | cut -f1) KB"
  else
    failed+=("$n"); echo "$n FAILED after ${SECONDS}s"
  fi
done
[ ${#failed[@]} -eq 0 ] || { echo "failed: ${failed[*]}"; exit 1; }
