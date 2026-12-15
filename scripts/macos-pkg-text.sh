#!/usr/bin/env bash
# usage: scripts/macos-pkg-text.sh <pkg> : macOS: the Installer shows Paperboat's own title, Welcome and Read Me (pb#640),
# not CPack's defaults. Reads the pkg with pkgutil; installs nothing.
set -euo pipefail
[ "$(uname)" = Darwin ] || { echo "macos-pkg-text.sh: macOS only" >&2; exit 2; }
[ $# = 1 ] || { sed -n 2p "$0" >&2; exit 2; }
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
pkgutil --expand-full "$1" "$dir/x"
fail() { echo "macos-pkg-text.sh: $1" >&2; exit 1; }
grep -q '<title>Paperboat</title>' "$dir/x/Distribution" || fail "the title isn't Paperboat: $(grep '<title>' "$dir/x/Distribution")"
grep -qi 'created using CPack\|Welcome to installation' "$dir"/x/Resources/*.txt && fail "a CPack default text is left in Resources"
grep -q '^Welcome to Paperboat' "$dir/x/Resources/Welcome.txt" || fail "Welcome.txt isn't Paperboat's"
grep -q '/usr/local' "$dir/x/Resources/ReadMe.txt" && grep -q 'macOS 14' "$dir/x/Resources/ReadMe.txt" || fail "ReadMe.txt isn't Paperboat's"
echo "the pkg's title, Welcome and Read Me are Paperboat's"
