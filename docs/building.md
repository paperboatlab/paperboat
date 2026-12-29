# Building from source

What to install to build and check the Paperboat repositories from a checkout: the platform
(`paperboat`), the UI kit (`paperboat-ui`) and the apps (`simplicial`, `articula`, `julix`,
`malachite`). The commands are the ones each repository's `.github/workflows/ci.yml` runs.

GitHub often has no Mac to give a job, so no pull request, check of `main`, tag or release waits for
one. `ci.yml` and `package.yml` are Linux's. What only a Mac answers is `mac.yml`'s: on `main`, the
newest commit alone, and by Run workflow on a branch; its last job says when there was no machine. A
`v*` tag's release is out with Linux's files as soon as Linux's jobs and the journeys pass, and macOS's
files are added to it once theirs do (`package.yml`'s `release-macos`). When GitHub had no Mac, Re-run
failed jobs on the tag's run adds them later.

Julia, Python and OpenModelica are **not** on this list: they run in containers that `paperboatd`
pulls on first use. The C++ libraries (nlohmann/json, toml++, IXWebSocket, Eigen, Boost.Math,
SUNDIALS, Catch2) are not either: CMake downloads them on the first configure, so that one needs
the network.

## Toolchain

| Tool | Version | Needed for |
| --- | --- | --- |
| Git, with an SSH key on GitHub | any | every app: `package-lock.json` pins `@paperboatlab/ui` as `git+ssh://git@github.com/paperboatlab/paperboat-ui.git#<commit>` |
| Node.js and npm | ≥ 22.18 (`engines`) | every repository: the apps, the kit, the platform's client, TUI and Launcher |
| CMake | ≥ 3.25 | `paperboat`, `simplicial/engine`, `articula/server` |
| Ninja | any | the C++ builds (`-G Ninja`) |
| A C++20 compiler | GCC ≥ 14 on Linux; Xcode ≥ 16.3 on macOS (its libc++ has `std::jthread`) | the C++ builds |
| Podman (or Docker) | rootless | running the runtimes; `paperboat_container_tests` |
| Python 3 | ≥ 3.11 (`tomllib`); macOS's `/usr/bin/python3` is 3.9, so `brew install python` there | `paperboat`'s checks in `scripts/` (`check_toolkits.py`, `pbr-fixtures.py`, the index scripts); `simplicial`: `protocol/gen_ts.py --check` |

Optional, for one check each:

| Tool | Needed for |
| --- | --- |
| `rpmbuild` | `cpack -G RPM` (the `paperboat-cli` and `paperboat-devel` packages) |
| Chromium (`chromium`, `google-chrome`, the Flatpak, or `CHROME=<binary>`) | `simplicial`'s `npm run e2e`; skipped without one |
| Xvfb (`xvfb-run`) | the Launcher's Electron e2e: its window opens in an Xvfb, never on your desktop |
| Sphinx and the `shibuya` theme (`pip install sphinx shibuya`) | building an app's `docs/` the way the org site does |
| OpenCV (development package) | the optional toolkit `simplicial-toolkit-opencv` |
| Julia | the `native` backend's tests; skipped without it |

### Fedora

```sh
sudo dnf install -y git nodejs npm cmake ninja-build gcc-c++ podman python3
sudo dnf install -y rpm-build chromium xorg-x11-server-Xvfb    # optional
```

### Ubuntu 24.04

```sh
sudo apt-get install -y git cmake ninja-build g++-14 podman python3
export CXX=g++-14 CC=gcc-14   # the default g++ 13 is too old
```

Ubuntu's `nodejs` package is older than Node 22: install Node 22 from <https://nodejs.org> or with a
version manager (nvm, fnm).

### macOS

Install Xcode 16.3 or newer (or its Command Line Tools), then:

```sh
brew install git node cmake ninja podman
podman machine init && podman machine start
```

## Workspace

Clone the repositories side by side, with the design documents hub beside them
(`paperboat_design_documents/`, [cyyth/paperboat_design_documents](https://github.com/cyyth/paperboat_design_documents)):
the guidelines every repository follows, read in place; nothing is copied out of it.

```text
paperboat/        the platform: CLI, paperboatd, client, TUI, Launcher
paperboat-ui/     the UI kit
simplicial/  articula/  julix/  malachite/
paperboat_design_documents/   the design hub: designs, plans and the agent guidelines
```

## Checks

In `paperboat`, run `npm run check` before every commit: it checks the formatting (Biome for the
TypeScript, JavaScript, JSON and CSS; clang-format for the C++), lints (Biome) and type-checks, in
seconds and offline once `npm ci` has run. CI's `check` job runs the same command.

```sh
npm run check          # before every commit: format check, lint, type check
npm run format         # rewrite the files the format check would fail
npm run lint:fix       # apply Biome's safe lint fixes
```

Lint warnings are a baseline to work down and don't fail the check; errors do. `biome.jsonc` and
`.clang-format` hold the settings, and `scripts/check.sh` is the C++ half. To have `git blame` skip
the commit that formatted everything: `git config blame.ignoreRevsFile .git-blame-ignore-revs`.

## `npm audit`

`npm audit` reports what is left after the safe updates (QA of 0.7.0, P8): 11 moderate advisories, `glob`, `minimatch` and
what depends on them (`@electron/asar`, `@electron/universal`, `app-builder-lib`, `dmg-builder`, `electron-builder`,
`electron-builder-squirrel-windows`, `electron-winstaller`, `rimraf`, `temp`). All come through `electron-builder`, the
Launcher's packager (a dev dependency, run in CI and by you to make the packages; none of it is in the app), and the
advisories are a denial of service in a glob pattern a malicious input would have to feed it. Their fix is
`electron-builder` 27, still an alpha, so they stay until it is released: `npm audit fix --force` would install an older
`electron-builder` that has them too. `tar` is overridden to 8 in the root `package.json` (`electron-builder` and
`node-gyp` ask for 7, whose last release has the high advisories), and `cross-spawn` is the lock file's newest.
Re-check with `npm audit` when `electron-builder` moves, and drop the `tar` override once its own range takes 8.

## Build and check

**`paperboat`**

```sh
npm ci && npm run check                       # format, lint, type check: before every commit
scripts/build.sh && scripts/test.sh           # scripts/README.md: what CI runs
scripts/build.sh -DPAPERBOAT_WERROR=ON        # a warning in paperboat's code is an error, as in CI's macOS build
scripts/sandbox.sh ../pb-sandbox scripts/container-test.sh   # needs podman; its own store, never yours
python3 -m unittest discover -s tests/python   # the .pbr library (paperboat.pbr, paperboat.results) over the fixtures
npm ci
npm run typecheck -w @paperboat/client && npm test -w @paperboat/client
npm run typecheck -w @paperboat/cli && npm test -w @paperboat/cli && npm run build -w @paperboat/cli
npm run typecheck -w @paperboat/launcher && npm run build -w @paperboat/launcher
npm run e2e -w @paperboat/launcher            # in an Xvfb of the sandbox's own, never on your desktop
```

**`paperboat-ui`**

```sh
npm ci && npm run typecheck && npm test && npm run demo
```

**`simplicial`**

```sh
cmake -S engine -B engine/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPAPERBOAT_BUILD_TESTS=ON
cmake --build engine/build && ctest --test-dir engine/build --output-on-failure
python3 protocol/gen_ts.py --check
npm ci && npm run typecheck && npm test && npm run build
npm run e2e                                   # needs Chromium and the engine build
```

**`articula`**

```sh
npm ci && npm run typecheck && npm test && npm run build
cmake -S server -B server/build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DARTICULA_BUILD_TESTS=ON
cmake --build server/build && server/build/articula_tests
```

**`julix`, `malachite`**

```sh
npm ci && npm run typecheck && npm test && npm run build
```

## Using your own `paperboatd`

The apps and some tests look for `paperboatd` on `PATH` (the `paperboat-cli` package) or in
`PAPERBOATD`. Point them at the platform you built:

```sh
export PAPERBOATD="$PWD/paperboat/build/paperboatd"
```

Without it these are skipped, not failed: `simplicial`'s remote-station test ("no paperboatd") and
`articula`'s omc tests ("omc not installed"). The first run pulls the runtime's image (Julia,
Python or OpenModelica), which takes a while.

These skips are expected on any machine: the Python debugger tests ("no debugger for python yet"),
and the `native` Julia tests when Julia is not installed.
