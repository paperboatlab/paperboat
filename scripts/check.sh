#!/usr/bin/env bash
# The C++ half of `npm run check` and `npm run format`: clang-format (.clang-format) over the C++ sources.
#   scripts/check.sh           check only: lists the files that differ, fails if any do
#   scripts/check.sh --write   rewrites them
# clang-format is the one pinned in package.json (@wasm-fmt/clang-format, a WebAssembly build): `npm ci` once, then
# offline. A system clang-format of another version would format differently, so it isn't used.
set -euo pipefail
cd "$(dirname "$0")/.."
fmt=node_modules/.bin/clang-format
[ -x "$fmt" ] || { echo "check.sh: no $fmt: run npm ci" >&2; exit 2; }
# tests/data, docs/pbr/conformance and tests/pbr hold fixtures, exact bytes; .cpp.in files are templates CMake fills in
# a read loop, not mapfile: macOS's bash is 3.2 (#540)
files=()
while IFS= read -r f; do files+=("$f"); done < <(git ls-files -- '*.cpp' '*.hpp' '*.h' ':!tests/data' ':!docs/pbr/conformance' ':!tests/pbr')
case "${1:-}" in
  --write) "$fmt" -i "${files[@]}" ;;
  "") "$fmt" --dry-run -Werror "${files[@]}" 2>/dev/null || {
        bad=()
        for f in "${files[@]}"; do "$fmt" --dry-run -Werror "$f" >/dev/null 2>&1 || bad+=("$f"); done
        printf 'not formatted: %s\n' "${bad[@]}" >&2
        echo "run: npm run format" >&2
        exit 1
      } ;;
  *) echo "usage: scripts/check.sh [--write]" >&2; exit 2 ;;
esac
