#!/usr/bin/env bash
# usage: scripts/sandbox.sh <dir> <command>... | scripts/sandbox.sh -- <command>... | scripts/sandbox.sh --check : paperboat's sandbox
# The one copy is paperboat's scripts/sandbox.sh, at the commit below. It is fetched once, and run only when it is that
# file: with no copy, or another one, this ends here and nothing runs. A newer one: its commit and `sha256sum` below.
set -euo pipefail
pin=  # a commit on paperboat's main
sum=  # the sha256 of scripts/sandbox.sh there
me=$(getent passwd "$(id -u)" 2>/dev/null | cut -d: -f6) || true
[ -n "$me" ] || me=$(dscl . -read "/Users/$(id -un)" NFSHomeDirectory 2>/dev/null | sed -n 's/^NFSHomeDirectory: //p') || true
f=${XDG_CACHE_HOME:-${me:-$HOME}/.cache}/paperboatlab/sandbox-$sum.sh  # your cache: the same one inside a sandbox
if [ ! -f "$f" ]; then  # 20 s a try: a download that stalls ends, and nothing runs
  mkdir -p "${f%/*}" && curl -fsSL --max-time 20 --retry 3 -o "$f.$$" "https://raw.githubusercontent.com/paperboatlab/paperboat/$pin/scripts/sandbox.sh" && mv "$f.$$" "$f" ||
    { echo "sandbox.sh: paperboat's sandbox.sh at $pin isn't here and can't be fetched: nothing was run" >&2; exit 1; }
fi
[ "$(sha256sum < "$f" | cut -d' ' -f1)" = "$sum" ] || { echo "sandbox.sh: $f isn't the file this checkout pins (delete it): nothing was run" >&2; exit 1; }
. "$f"
