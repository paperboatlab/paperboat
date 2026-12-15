#!/usr/bin/env bash
# usage: scripts/check-install-doc.sh : the macOS lines of docs/user/install.md say what they must, and its quarantine
# lines run without an error (paperboat#638, #639): on a Mac, for files with and without the quarantine attribute, from
# the folder they were saved in (not ~/Downloads). The text checks run anywhere; the run needs macOS's xattr.
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd) guide=$(dirname "$here")/docs/user/install.md
fail=0
must() {  # must <what> <fixed text>
  grep -qF -- "$2" "$guide" || { echo "FAIL: install.md does not say $1: $2" >&2; fail=1; }
}
mustnot() {  # mustnot <what> <fixed text>
  ! grep -qF -- "$2" "$guide" || { echo "FAIL: install.md still has $1: $2" >&2; fail=1; }
}
must "the minimum macOS" "**macOS 14** or newer"
must "that Articula can't simulate on a Mac, and links paperboat#1" "Articula opens but can't check or simulate yet"
must "that Articula links paperboat#1" "https://github.com/paperboatlab/paperboat/issues/1"
must "when Simplicial's Mac build comes" "Simplicial 0.7.0"
must "the Launcher's name on a Mac" "**paperboat-launcher** in Applications"
mustnot "the Launcher's name on a Mac as Linux's" "no Simplicial release yet"
mustnot "the quarantine line tied to ~/Downloads" "~/Downloads"

# the sh block that clears the quarantine: the fence after the line that names it
block=$(awk '/the pkg and the dmg aren.t notarized/ {f = 1} f && !c && /^ *```sh/ {c = 1; next} c && /^ *```/ {exit} c {print}' "$guide")
[ -n "$block" ] || { echo "FAIL: no quarantine lines in $guide" >&2; exit 1; }
printf '%s\n' "$block"
if [ "$(uname)" != Darwin ]; then echo "not macOS: the quarantine lines were not run"; exit $fail; fi

work=$(mktemp -d "${TMPDIR:-/tmp}/install-doc.XXXXXX") && trap 'rm -rf "$work"' EXIT
for how in "a browser's" "no browser's"; do  # a browser sets the attribute; curl and gh don't
  rm -rf "$work/files" "$work/Applications"
  mkdir -p "$work/files/saved here" "$work/Applications/paperboat-launcher.app/Contents"
  touch "$work/files/saved here/paperboat-0.9.0-Darwin.pkg" "$work/files/saved here/paperboat-launcher-0.9.0-arm64.dmg" \
    "$work/Applications/paperboat-launcher.app/Contents/Info.plist"
  if [ "$how" = "a browser's" ]; then
    { find "$work/files/saved here" -type f; find "$work/Applications/paperboat-launcher.app"; } | while IFS= read -r f; do xattr -w com.apple.quarantine '0083;5f;Safari;' "$f"; done
  fi
  # the guide's lines as written, with /Applications this test's own; run from the folder the files were saved in
  out=$(cd "$work/files/saved here" && HOME=$work/nohome bash -c "${block//\/Applications\//$work/Applications/}" 2>&1); rc=$?
  left=$(xattr -lr "$work/files/saved here"/* "$work/Applications/paperboat-launcher.app" | grep -c com.apple.quarantine)
  if [ $rc != 0 ] || [ -n "$out" ] || [ "$left" != 0 ]; then
    echo "FAIL: with $how download: rc=$rc, $left quarantined left, output: $out" >&2; fail=1
  else echo "ok: with $how download"; fi
done
exit $fail
