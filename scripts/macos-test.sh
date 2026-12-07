#!/usr/bin/env bash
# usage: scripts/macos-test.sh [--wait] [--no-e2e] : CI's linux job on this Mac, in the background
# macOS runners are too slow for these, so a change that touches macOS is checked here before it is pushed. It runs
# detached at low priority (nice; not taskpolicy -b: on the efficiency cores alone the CLI tests' timeouts fail) with its log in
# build/macos-test.log, and says when it ends in a notification; the Launcher's e2e runs with no Dock icon and windows
# that never take the focus (PAPERBOAT_E2E_BACKGROUND), so the Mac stays usable. --wait: in this terminal instead.
# No container tests: podman on macOS is a VM the sandbox can't use yet (paperboat#418); runtimes there: #1.
set -eEuo pipefail
cd "$(dirname "$0")/.."
[ "$(uname)" = Darwin ] || { echo "macos-test.sh: for macOS; elsewhere run the scripts CI runs (scripts/README.md)" >&2; exit 2; }
wait= e2e=1
for a in "$@"; do case $a in --wait) wait=1 ;; --no-e2e) e2e= ;; *) sed -n 2p "$0" >&2; exit 2 ;; esac; done
log=${BUILD_DIR:-build}/macos-test.log

if [ -z "${PAPERBOAT_MACOS_TEST:-}" ]; then
  mkdir -p "$(dirname "$log")"
  args=(); [ -n "$e2e" ] || args+=(--no-e2e)
  if [ -n "$wait" ]; then PAPERBOAT_MACOS_TEST=1 nice -n 10 "$0" ${args[@]+"${args[@]}"} 2>&1 | tee "$log"; exit "${PIPESTATUS[0]}"; fi
  PAPERBOAT_MACOS_TEST=1 nohup nice -n 10 "$0" ${args[@]+"${args[@]}"} > "$log" 2>&1 < /dev/null &
  echo "macos-test.sh: running in the background (pid $!); its log: $log"
  exit 0
fi

notify() { osascript -e "display notification \"$1\" with title \"Paperboat tests\"" 2>/dev/null || true; }
step=start
trap 'notify "failed at: $step (build/macos-test.log)"; echo "== failed at: $step"' ERR
run() { step=$1; shift; printf '\n== %s\n' "$step"; "$@"; }

# Command Line Tools installed over an older one can leave a partial usr/include/c++/v1, which clang searches before
# the SDK's libc++: <algorithm> is then not found. Build against the SDK's headers, and say how to fix them.
sdk=$(xcrun --show-sdk-path) cxx=
if ! printf '#include <algorithm>\n' | c++ -std=c++20 -isysroot "$sdk" -x c++ -fsyntax-only - 2>/dev/null; then
  echo "macos-test.sh: the Command Line Tools' C++ headers are broken; building with the SDK's. To fix them:"
  echo "  sudo rm -rf /Library/Developer/CommandLineTools && xcode-select --install"
  cxx="-isystem $sdk/usr/include/c++/v1"
fi

run "build" scripts/build.sh -DCMAKE_OSX_SYSROOT="$sdk" -DCMAKE_CXX_FLAGS="$cxx"
run "unit and CLI tests" scripts/test.sh
echo "macos-test.sh: no container tests on macOS yet (#418)"
run "npm ci" npm ci --no-audit --no-fund
run "client" sh -c 'npm run typecheck -w @paperboat/client && npm test -w @paperboat/client'
run "terminal UI" sh -c 'npm run typecheck -w @paperboat/cli && npm test -w @paperboat/cli && npm run build -w @paperboat/cli'
run "launcher" sh -c 'npm run typecheck -w @paperboat/launcher && npm run build -w @paperboat/launcher'
if [ -n "$e2e" ]; then run "launcher e2e" env PAPERBOAT_E2E_BACKGROUND=1 npm run e2e -w @paperboat/launcher; fi
step=done
echo; echo "== all passed"
notify "all passed"
