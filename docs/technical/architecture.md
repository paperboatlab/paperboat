# How Paperboat fits together

The pieces of the platform and what talks to what: the `paperboat` CLI and its command registry, the Launcher and the terminal UI over the same client, `paperboatd` and its runtimes, and the apps' servers. The repository's [ARCHITECTURE.md](https://github.com/paperboatlab/paperboat/blob/main/ARCHITECTURE.md) is the map of the code (its folders, modules, and where to make a change); this page says how each part behaves.

> [!note]
> Diagram needed: `paperboat-architecture-light.svg` (and `-dark`): CLI, Launcher, TUI, paperboatd, runtimes, app servers, and the protocol on each arrow.

## The parts

- `paperboat` (`src/cli`): every command is an entry of `src/cli/commands.toml`, embedded at build time; each installed app adds its own ([Configuration files](config.md)). Its refusals are its message catalogue, `src/cli/messages.toml`, embedded the same way and said by id (`src/cli/said.hpp`): `--json` prints the id as `msg` beside `error`, and the client reads it off its own stderr line in text mode (`PAPERBOAT_SAY_ID`), so the Launcher's toast of a failed command has Learn more on the message's page. `npm run docs:export -w @paperboat/launcher` writes the catalogue to `docs/export/paperboat/`.
- The Launcher (`apps/launcher`, Electron) and the terminal UI (`apps/cli`, Ink) run the CLI's own words through `@paperboat/client` (`packages/client`); neither has logic of its own. The Launcher's own words (its toasts) are its catalogue, `apps/launcher/src/messages.ts`; its help ids (`src/docs.ts`), keys and messages are exported to `docs/export/launcher/` by `npm run docs:export -w @paperboat/launcher`, and CI checks that they are current.
- `paperboatd` (`src/daemon`, `src/lib`): leases runtimes on a backend (Podman, Docker, or natively) and speaks `paperboat-control/0`. Its own refusals are messages of the same catalogue (`said::error`): a refused request's reply carries the id as `msg`, which the CLI passes on.
- The runtimes (`runtimes/<name>/runtime.toml` and `lib/`): Julia, Python and OpenModelica, speaking `paperboat-runtime/0`.
- `paperboat-station` (`src/station`): the host that runs a Simplicial station compiled to WebAssembly, in Wasmtime ([Writing a station](stations.md)).
- The apps: each a server started by `paperboat app open`, its page in a Paperboat window.

## Where things live

`<PAPERBOAT_HOME>` (`$PAPERBOAT_HOME`, else `$XDG_DATA_HOME/paperboat`, else `~/.local/share/paperboat`; on Windows `%LOCALAPPDATA%\paperboat`): `config.toml`, `apps/<app>` and `apps/<app>.toml`, `toolkits/<name>`, `cache/` (from `src/lib/paths.cpp` and `src/cli/main.cpp`). The runtime directory (`$PAPERBOAT_RUNTIME_DIR`, else `$XDG_RUNTIME_DIR/paperboat`, else `<tmp>/paperboat-<uid>`; on Windows `<PAPERBOAT_HOME>/run`) holds `control.sock` and `sessions/<app>-<port>.log`.

## The daemon

Read from `src/daemon/main.cpp` and `src/lib/manager.cpp`.

- **Started on demand.** `ControlClient` starts `paperboatd` when nothing answers on the socket. It exits after ten minutes with nothing running (`--idle-exit`). A warm station-mode instance is kept for five minutes after its last use (`--idle-timeout`, or `$PAPERBOAT_IDLE_TIMEOUT` in seconds).
- **One version serves.** The CLI asks `hello` on connect. A `paperboatd` of another version (an upgrade leaves the old one running) is stopped with `shutdown {if_idle}` and started again as the CLI's own; while a lease runs in it, it serves on and the CLI says so in one line. `paperboatd` also watches its own binary: once an upgrade replaces it, it exits as soon as no lease runs and no request is under way, so an app that connects without the CLI starts the new one too.
- **No orphans.** Every instance carries `paperboat.daemon=<boot id>:<pid>`. A forked cleaner child, joined by a pipe, removes them when the daemon ends in any way; a new daemon reaps instances whose daemon is gone; a client that disconnects releases its leases. Each is tested against Podman.
- **Warm means running.** Station-mode instances are reused by key (runtime, mode, backend, project, policy, read-only, user scope); session and exec instances are never shared. A warm instance that ends is removed at the next tick, never handed out.
- **SELinux.** The daemon's own folders (lease, deps, work) are relabelled `:Z`; a user's project or source folder is never relabelled, so mounting one turns labelling off for that container (`label=disable`).
- **Children inherit nothing odd.** `ProcessRunner` clears the signal mask and ignored signals before `exec`: the daemon blocks `SIGINT` for its signal thread, and a runtime must still be interruptible.
- **The runtime library is mounted, not baked.** A runtime's `lib/` (Julia `PaperboatRuntime.jl`, Python `paperboat_runtime`, OpenModelica's `serve.pl`) is copied by the daemon to `<state>/lib/<runtime>` and mounted read-only at `/opt/pb`, so a library fix needs no new image.

What a lease may do (isolation, read-only and writable projects, the user volume) is [docs/control.md](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md).

## Runtime images

`images/Containerfile` builds every runtime image (the upstream base pinned by digest, the library baked in, OCI labels), listed in `images/images.toml`. The reusable workflow `.github/workflows/runtime-image.yml` builds, scans (Trivy), attests (SBOM, SLSA provenance), signs (cosign, keyless) and pushes from `main` only. A fixable critical issue in a base fails the build: the fix is a newer pinned base, in `images.toml` and the runtime's `runtime.toml` alike; an issue that can't reach the image is ignored in `images/trivy/ignore.rego` with its reason.

A manifest's `image.signer` is checked once, in CI, when its digest is pinned (`scripts/check_runtime_signers.py`); a user's machine never runs cosign, and pulls by digest.

The build image `wasm-build` has its own recipe, `images/wasm-build.Containerfile`: wasi-sdk, CMake, Ninja and Simplicial's WebAssembly SDK at a pinned commit. `runtimes/wasm-build/` is an exec-only runtime whose `lib/build-module.sh` builds a station's `station.wasm`. `paperboat module build` runs it in an exec lease that sees only a read-only copy of the station's sources and a work folder, and refuses with the fix (install Podman) when no container backend can run it.

## App sessions

Read from the apps and sessions section of `src/cli/main.cpp`; app servers are native processes, and only runtimes go through `paperboatd`.

- `app open <app> [<folder>]` starts the app's server detached, in its own process group, as `<launch> <folder> --port <port>`. The port is the app's home port from its `app.toml` ([Configuration files](config.md)), or, when that is taken, the first free one in the shared range 30500–30599.
- Its environment carries `PAPERBOAT_FROM=<app>`, `PAPERBOAT_USES` (the kinds it uses) and `PAPERBOAT_SESSION=<tag>`, new for each start ([APIs and protocols](api.md)).
- The session is recorded in `<runtime dir>/sessions/<app>-<port>.json` with its tag, and its log beside it. A session whose process is gone is dropped when sessions are listed.
- `session stop` (and `app stop`, `session restart`) ends the server's process group and every process of the user's started with its tag, so also what the server started in a session of its own. Those are found by their environment (`/proc/<pid>/environ`; `KERN_PROCARGS2` on macOS), and held by a pidfd on Linux, so a process that took a pid since is never signalled. Windows ends the server's process tree (`taskkill /T`).
  - On macOS (27 and later), the kernel hides the environment of Apple's own binaries (`/bin/sh`, `/usr/bin/python3`, `/bin/sleep`), so the tag can't be read from them. A platform binary that a session starts in a process group of its own (`setsid`) is not found by its tag, and `session stop` doesn't end it. One in the server's process group is still ended with the group. A program that isn't Apple's (node, a station, Julia) is found as on Linux (paperboat#541).
- What must outlive a session never carries the tag: the Launcher and the browser that the CLI starts, a session started from a session (it gets its own), `paperboatd`, and what an app server opens for the user (a folder in the file manager).

## Installing apps

`app install` unpacks a GitHub release's archive for this machine, `<app>-<version>-<os>-<cpu>.tar.gz` (os `linux` or `darwin`, cpu `x86_64` or `arm64`; the plain `<app>-<version>.tar.gz` is Linux x86_64's, and a release with none for this machine is refused before any download), to `<home>/apps/<app>`, or links a checkout (`--from`); `<home>/apps/<app>.toml` records which. On Linux it also writes the app's desktop entry, `~/.local/share/applications/paperboat-<app>.desktop` (`Exec=paperboat app open <app> --start`, the app's own icon, `StartupWMClass=paperboat-<app>`), which `app uninstall` removes.

Erasing the `paperboat-cli` package runs `app uninstall --all` and `daemon stop` for each user (`cmake/rpm-cli-preun.sh`; not on an upgrade); projects, hubs and settings stay. After an install or an upgrade, `cmake/cli-posttrans.sh` stops each user's idle `paperboatd` that runs the replaced binary, and starts nothing.

## Paperboat windows

Read from `open_url` in `src/cli/main.cpp` and `apps/launcher/electron/`.

- An opened app's page goes to a Paperboat window. A running Launcher is asked on its socket (`<userData>/launcher.sock`, or `$PAPERBOAT_LAUNCHER_SOCKET`; JSON lines `{"op": "open", "args": {"url", "title"}}`), so no second Chromium starts. Otherwise the CLI runs the Launcher with `--open <url> --title <label>`: `$PAPERBOAT_LAUNCHER`, `paperboat-launcher` on `PATH`, the installed one, or a checkout's `apps/launcher`. Without one it opens the browser and says so; `PAPERBOAT_LAUNCHER=browser` forces that.
- The Launcher runs one instance: a second start's `--open` opens that window in the first, and its `--page <page> [--runtime <name>]` takes the Launcher's window there. `paperboat launcher --page runtimes --runtime <name>` is how every app's **Manage runtimes…** gets there.
- The Launcher's page reaches the CLI only through the main process (`preload.ts`). An app's page gets `window.paperboatShell` (`app-preload.ts`: the system's file dialogs and `reveal`), never the CLI. Every window gets `window.paperboatWindow` (`window-preload.ts`: minimize, maximize, close, zoom), as none has a system title bar.
- On Linux the Launcher's window is the `paperboat-launcher` app, and an app's window is `paperboat-<app>` when its desktop entry exists, so the desktop shows each app with its own icon.
- An app's last window closing stops its session; a page that is busy or unsaved (`beforeunload`) is asked first.

## The terminal UI

`paperboat` with no command on a terminal runs `node share/paperboat/cli/main.js` (a checkout's `apps/cli/dist/main.js`; `$PAPERBOAT_TUI` overrides it, `$PAPERBOAT_NO_TUI` turns it off) with `PAPERBOAT_BIN` set; without Node it prints the help. Lists are drawn from `--json`; every other command shows the CLI's own words. History is `<home>/history`, searched with {kbd}`Ctrl R`. `/packages` is the Launcher's Packages page as a full-screen view. `npm run build -w @paperboat/cli` bundles it into one file for the packages.

## Toolkits and Julia's registry

`toolkit info <name>` reads a toolkit's repository through GitHub's API (`$PAPERBOAT_GITHUB_API` in the tests): its version, licence, blocks, README and newest release. It is cached an hour in `<home>/cache/toolkits/<name>.json` (`--refresh`); offline, the last copy is marked stale.

`package search julia <name>` and `package info julia <package>` read Julia's General registry the same way, cached a day in `<home>/cache/registries/julia/`.

A GitHub token (`$GITHUB_TOKEN`, `$GH_TOKEN`, or `gh auth token`) is passed to curl in a 0600 file, never on its command line, and sent only to `https://api.github.com` or the API that `$PAPERBOAT_GITHUB_TOKEN_API` names.

## Updating Paperboat

`paperboat update --install [--yes]`: `src/cli/update.cpp` decides, with no network or process of its own (`tests/update_test.cpp`), and `src/cli/main.cpp` runs it. Only an installed CLI updates; a build from source updates its checkout.

1. It reads how Paperboat is installed (`rpm -q`, `dpkg-query`, `pkgutil`, the Launcher's app on macOS): the package kind, the machine, and which of cli, devel and launcher are there.
2. It asks (`--yes` is the answer; without a terminal it refuses), then downloads the release's package of each to `<home>/cache/updates/<version>/`.
3. It checks each file's SHA-256 against GitHub's asset digest, else the release's `SHA256SUMS`; with neither, it refuses.
4. Behind one password prompt, root copies each file into a folder of its own, checks it again there, and installs only the copies (`pkexec` around `dnf` or `apt-get`; on macOS `osascript` around `installer`, and the dmg's app copied over the Launcher's). A dismissed prompt is `cancelled: true`, with nothing changed.

`--json` returns `installed`, `files` and `daemon`. `$PAPERBOAT_UPDATE_SYSTEM` and `$PAPERBOAT_UPDATE_RUNNER` are the tests' stand-ins. The Launcher's side is `apps/launcher/src/Updates.tsx`: it checks, offers **Update to \<version\>** by the channel's rule (`apps/launcher/src/channel.ts`, the same as the app cards' and as the CLI's `src/cli/channel.hpp`), then **Restart**, which stops an older `paperboatd` and relaunches after naming what that ends ([Install, channels and known limitations](../user/install.md)).

## Packaging and releases

Read from `CMakeLists.txt` (`install`, CPack) and `.github/workflows/package.yml`.

- `cd build && cpack -G RPM` (or `DEB`, or `productbuild` on macOS) makes `paperboat-cli` (the CLI, the daemon, `paperboat-station`, the runtimes, the registries and the terminal UI) and `paperboat-devel` (headers, library, `find_package(paperboat)`); the CLI requires devel. macOS gets one `.pkg` with both.
- A pre-release is the package release: `0.2.0-0.beta.1` sorts before the final's `0.2.0-1`.
- The Launcher's packages (electron-builder, `apps/launcher/electron-builder.cjs`) require `paperboat-cli` of the same version: rpm and deb for x86\_64 into `/opt/paperboat-launcher/`, linked as `/usr/bin/paperboat-launcher`, and a dmg for Apple silicon.
- CI builds them all, and a release also carries `SHA256SUMS`. A `v*` tag's release is published only after the user journeys (`journeys/`, `.github/workflows/journeys.yml`) pass on its packages with the newest apps. A fork's tag runs the whole gate and publishes nothing: that is how a change to the gate is tried.
