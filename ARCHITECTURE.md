# Architecture

The design and the measurements behind it are in the RFC
(`plans/2026-11-24_15-00_container_first_platform.md` in the workspace; pb#438). This page is the map.

## 1. Overview

`paperboat` (CLI), the Launcher and every app are clients of one per-user daemon, `paperboatd`, over
`paperboat-control/0` (JSON lines on `$XDG_RUNTIME_DIR/paperboat/control.sock`). The daemon owns
every runtime instance: it reads the runtime manifests, picks a backend, starts instances under
**leases**, keeps station-mode instances warm between uses, notices instances that end on their own,
and makes sure none outlives it. No client talks to podman or docker.

One version serves: the CLI asks `hello` on connect, and a paperboatd of another version (an upgrade leaves the one
before running, with its runtime registry) is stopped with `shutdown {if_idle}` and started again as the CLI's own;
while a lease runs in it, it serves on and the CLI says so in one line. paperboatd also watches its own binary: once an
upgrade replaces it, it exits as soon as no lease runs and no request is under way, so an app that connects without
the CLI (Simplicial's station host, Articula's omc) starts the new one too.

```mermaid
flowchart LR
  CLI[paperboat CLI] & L[Launcher] & App[apps] -- paperboat-control/0 --> D
  subgraph D[paperboatd]
    M[Manager: leases, pool, tick, reap] --> B{{Backend}}
    C[(Catalog: runtime.toml)] --> M
  end
  B --> P[podman] & K[docker] & N[native]
  D -. pipe .- X[cleaner child]
```

## 2. Codemap

- `include/paperboat/manifest.hpp`, `src/lib/manifest.cpp`: `Manifest` (one runtime.toml),
  `parse_manifest`, version matching, `{placeholder}` expansion.
- `version.hpp`, `src/lib/version.cpp`: `fits`, the one version rule for packages and add-ons (pb#253), the same as
  `@paperboat/client`'s `version.ts` and Simplicial's .pss check; `tests/data/fits.json` is the table both pass.
- `package.hpp`, `src/lib/package.cpp`: `PackageManifest` (one paperboat-package.toml), `parse_package`: add-ons by kind,
  kinds opaque strings matched against what apps and runtimes declare; the paid fields read and checked, inert (pb#262).
- `catalog.hpp`: `Catalog` (every manifest in the catalog folders; `resolve("julia@1.11")`).
- `policy.hpp`: `Policy`, the only way to weaken isolation; `weakened()` lists what it gives up.
- `backend.hpp`, `src/lib/backend_oci.cpp`, `backend_native.cpp`: `Backend` and its two
  implementations; `isolation_flags` (the defaults, in one place).
- `sandbox.hpp`, `src/lib/sandbox.cpp`: `ReadOnlyProject`, the native backend's read-only project
  (pb#85): a Landlock ruleset built in the daemon and applied by the child before exec (Linux), or a
  `sandbox-exec` profile (macOS); `mechanism()` says which, or why neither.
- `manager.hpp`, `src/lib/manager.cpp`: `Manager`, `Lease`, `AcquireRequest`: acquire/release,
  the warm pool, `tick` (idle expiry, ended instances), `reap`, `volumes`, `prune`, events.
- `control.hpp`, `src/lib/control.cpp`: `ControlClient` (starts the daemon on demand).
- `module_cache.hpp`, `src/lib/module_cache.cpp`: the precompile cache's layout (pb#300; docs/runtime.md): the CPU
  key, the header each `.cwasm` starts with, atomic stores, loads only from folders the user alone owns and can write
  (the cache trusts its writers), `prune` (`runtime prune`). `module_cache_wasmtime.hpp`, `src/lib/module_cache_wasmtime.cpp`:
  `compile`, a station module through it with Wasmtime's C API, the library `paperboat::module_host`, built only with
  `-DPAPERBOAT_WASMTIME=$(scripts/wasmtime.sh)`.
- `sha256.hpp`, `src/lib/sha256.cpp`: SHA-256 (a release's files, a module's cache key).
- `process.hpp`, `src/lib/process*.cpp`: `ProcessRunner`, from the Paperboat engine (plus a clean signal state for children).
- `runtime.hpp`, `src/lib/runtime_client.cpp`: `RuntimeClient`, the app side of
  `paperboat-runtime/0` (docs/runtime.md): JSON frames over `<ipc>/runtime.sock`, `interrupt`, and the
  shared-memory fast path (`open_fast`, `bind`, `call_fast`).
- `runtimes/<name>/runtime.toml` + `runtimes/<name>/lib/`: a runtime and its library. The library
  (Julia `PaperboatRuntime.jl`, Python `paperboat_runtime`, both stdlib only; OpenModelica `serve.pl`,
  a session bridge in core Perl that speaks ZeroMQ to omc on the container's loopback) is copied by the daemon to
  `<state>/lib/<runtime>` and mounted read-only at `/opt/pb`, so the upstream image works unchanged
  and a library fix needs no image rebuild.
- `images/`: one `Containerfile` for every runtime image (upstream base pinned by digest, library baked
  in, OCI labels) and `images.toml`; `.github/workflows/runtime-image.yml` (reusable) builds, scans
  (Trivy), attests (SBOM, SLSA provenance), signs (cosign keyless) and pushes from `main` only. The build image
  (`wasm-build`, pb#300) has its own recipe, `wasm-build.Containerfile` (`images.toml`'s `file`): wasi-sdk, CMake,
  Ninja and the engine's WebAssembly SDK built from simplicial at a pinned commit (`simplicial`, passed as a build
  arg); `runtimes/wasm-build/` is an exec-only runtime with no native recipe whose `lib/build-module.sh` builds a
  station's `station.wasm`; `paperboat module build` (`module_build` in `src/cli/main.cpp`) runs it in an exec lease
  (a copy of the station's `main.cpp` and `domain/` under `<home>/tmp` read-only, a work folder of its own and no other
  host folder: the manifest's `[mounts] only`, which `Manager::acquire` honours; then `station.wasm` and `station.wasm.json` to `build-wasm/`), and
  refuses with the fix (install podman) when no container backend can run it.
- `src/station/`: `paperboat-station` (pb#301; docs/runtime.md), the station host: `main.cpp` hands Simplicial's
  `core::main` a page per connection; `module_page.cpp` is that page, every call into the station's module (station
  ABI 2) in Wasmtime through `paperboat::module_host`. Built against Simplicial's static SDK at a pinned commit
  (`scripts/station_host_sdk.sh`, `-DPAPERBOAT_SIMPLICIAL_SDK`), shipped in the cli package with the licences of
  what it links in (`share/licenses/paperboat-station`).
- `src/daemon/main.cpp`: socket server, cleaner, signals, idle exit.
- `src/cli/commands.toml`: the platform's command registry (every command's words, usage, group,
  alias), embedded into the CLI at build time; the Launcher and TUI read the same file. An installed
  app adds its own (`<home>/apps/<app>/commands.toml` plus `cli`, the program that runs them with every
  word as typed); `apps.toml` lists the words each app adds, so `paperboat run` before Simplicial is
  installed says which app to install. The platform's code names no app.
- An app's own manifest, `app.toml` at the top of its folder (P9, pb#261): what its `apps.toml` entry says, plus
  `icon`, with no version or repo. `registry_entry` takes an installed app's own `app.toml` over its entry, and an app
  with one needs no entry (`app_entries` lists both); `app_manifest_problems` is the format's checks, run by
  `app install --from` and `paperboat app check`. `refuse_clashes`: an app that opens a type or adds a first word an
  installed app already does isn't installed.
- `src/cli/main.cpp`: dispatch over the registry (longest match on names and aliases) and one handler
  per command.
- App lifecycle (in `src/cli/main.cpp`, no daemon): `app install` unpacks a GitHub release's
  `<app>-<version>.tar.gz` to `<home>/apps/<app>`, or links a checkout (`--from`); `<home>/apps/<app>.toml`
  records the version or the checkout. On Linux it also writes the app's desktop entry,
  `~/.local/share/applications/paperboat-<app>.desktop` (`Exec=paperboat app open <app> --start`, `Icon=` the app's
  own `icon.png`, `StartupWMClass=paperboat-<app>`; "(checkout)" for `--from`), and `app uninstall` removes it (`--all`: every app). Erasing the `paperboat-cli` rpm runs `app uninstall --all` and
  `daemon stop` for each user (`cmake/rpm-cli-preun.sh`, not on an upgrade); projects, hubs and settings stay. After an install or upgrade, rpm's `%posttrans` and the deb's `postinst` (`cmake/cli-posttrans.sh`) run `daemon stop --if-idle --socket <its socket>` as each user whose paperboatd runs the replaced `/usr/bin/paperboatd`: a busy one is left, and nothing is started from there. `app open <app> [<folder>]` (`--start`: the window it has, else its Start page on no folder) starts the app server detached
  (`<launch> <folder> --port <port>`, its own process group) on the app's home port from its `app.toml` or `apps.toml`
  (30470 is reserved for Paperboat, then one per app from 30471: Simplicial, Articula 30472, Julix 30473,
  Malachite 30474), or, when that is taken, the first free port in the shared overflow 30500–30599
  (constants in `start_session`), with `PAPERBOAT_FROM=<app>`, `PAPERBOAT_USES` (the kinds it uses, pb#258) and
  `PAPERBOAT_SESSION=<tag>` (new for each start) in its environment; it records a **session** in
  `<runtime dir>/sessions/<app>-<port>.json` (with its `tag`) and its log beside it; a session whose process is gone is
  dropped when listed. `session stop` (and `app stop`, `session restart`) ends the server's process group and every
  process of the user's that was started with its tag, so also what the server started in a session of its own
  (`setsid`: Simplicial's scratchpad and stations). Those are found by the environment each was started with
  (`/proc/<pid>/environ`; `KERN_PROCARGS2` on macOS), only among the user's own processes, and each is held by a pidfd on
  Linux (elsewhere looked at again before each signal), so a process that took a pid since is never signalled; Windows
  ends the server's tree instead (`taskkill /T`). What must outlive it never carries the tag: the CLI starts the
  Launcher and the browser without it, a session started from a session gets its own, paperboatd runs itself
  again without it however it was started, and an app server drops it for what it opens for the user (a folder in the
  file manager: `xdg-open`, `open`, `explorer`). App servers are native processes; only runtimes go through paperboatd.
  Opened (no `--no-open`), the app's page goes to a **Paperboat window**: a running Launcher is asked on its socket
  (`<userData>/launcher.sock`: `$PAPERBOAT_LAUNCHER_SOCKET` in what it started, else that known path, `<home>/launcher`
  with `PAPERBOAT_HOME`; JSON lines `{"op": "open", "args": {"url", "title"}}` as paperboatd's, 5 s), so no second
  Chromium has to start; a second start that dies at once (no usable sandbox) is the browser, said so; else it runs the Launcher
  with `--open <url> --title <label>` (`$PAPERBOAT_LAUNCHER`, `paperboat-launcher` on PATH, the rpm's
  `/opt/paperboat-launcher/paperboat-launcher`, or a dev checkout's `apps/launcher` with its Electron beside
  `build/`), and to the browser without one, said on stderr (`PAPERBOAT_LAUNCHER=browser` forces it).
- `packages/client/` (`@paperboat/client`, TypeScript run by Node directly): the Launcher's and the TUI's
  one client. `transport.ts` runs the CLI with `--json` (the only way in; `browser.ts` is the client
  without it, for a page whose transport is a bridge); `client.ts` holds the state
  (commands from `help --json`, apps, sessions, runtimes, instances, events, packages once asked for) and runs any
  command line as a job, then refreshes (a packages event refreshes the packages); `packages.ts` the packages types
  and events (`packageNote`: an event in words; `eventForApp`: whether an app that uses some kinds acts on it); `completion.ts` completes names, then argument values by the usage's
  `<placeholder>`; `version.ts` the version rule (`fits`, as `version.hpp`); `react.ts` the hooks. It names no command: the registry is the CLI's. `test/cli.test.ts`
  is the contract against the real binary.
- `apps/cli/` (`@paperboat/cli`, Ink): the terminal UI, a view of the client. `paperboat` with no
  command on a terminal execs `node share/paperboat/cli/main.js` (a checkout's build:
  `apps/cli/dist/main.js`; `PAPERBOAT_TUI` overrides, `PAPERBOAT_NO_TUI` turns it off) with
  `PAPERBOAT_BIN` set; without node it prints the help. Lists are drawn from `--json` (`views.ts`),
  every other command shows the CLI's own words; finished output goes to the scrollback (`<Static>`).
  History is `<home>/history` (the home from `paperboat about --json`), searched with Ctrl+R.
  `/packages` (`packages.ts`, a `tui = true` registry entry) is the Launcher's Packages page as a full-screen view;
  its keys run CLI lines. Its CLI runs with `PAPERBOAT_FROM=tui:<pid>`; while paperboatd runs it follows the events,
  and a package change from anywhere else prints one transcript line (`packageNote`).
  `npm run build -w @paperboat/cli` bundles it into one file (esbuild) for the packages.
- `apps/launcher/` (`@paperboat/launcher`, Electron): the Launcher, a view of the client. The main process
  (`electron/main.ts`) runs the CLI through `cliTransport` and is the sandboxed page's only door
  (`preload.ts`: `call`, `stream`, `openWindow` for an app server on 127.0.0.1, `pickFolder`, `reveal`). It also
  hosts the apps' **Paperboat windows** (plans/2026-11-26_11-05_one_file_workflow.md): an app's local page
  with its own door, `app-preload.ts` → `window.paperboatShell` (`pickFile`, `pickFolder`, `pickSave`,
  `reveal`: the system's dialogs, real paths; never the CLI's channels), not throttled in the background.
  Every window, the Launcher's and the apps', has no system title bar (`titleBarStyle: 'hidden'`; macOS keeps
  its lights, inside the page's bar): `window-preload.ts` → `window.paperboatWindow` (`minimize`,
  `toggleMaximize`, `close`, `onMaximized`; only the window the page is in) feeds the kit's `WindowKeys`, and
  `setZoom` (the window's zoom factor, 0.75 / 1 / 1.25) the kit's `useScale` (Settings › General › Size).
  Each window carries its app's icon (the kit's `marks/<app>/icon.png`). On Linux the Launcher's window is the
  `paperboat-launcher` app (`desktopName`; `linux/paperboat-launcher.desktop` for the packages) and an app's window
  is `paperboat-<app>` when its desktop entry exists (Chromium reads `CHROME_DESKTOP` as each window is made), so
  GNOME shows each app with its own icon in one process. An app's last window closing stops its session
  (`session stop <app>-<port>`, detached); a page that sets `beforeunload` (busy, unsaved) is asked about first.
  One instance: a second start's `--open <url> [--title <t>]` opens that app's window in the first, and its
  `--page <page> [--runtime <name>]` takes the Launcher's window there (made with that query, or focused and sent
  `launcher:goto`, the Launcher page's only, `bridge.onGoto`). `paperboat launcher [--page …] [--runtime …]` runs it
  the way `open_url` does: every app's **Manage runtimes…** is `launcher --page runtimes --runtime <its runtime>`,
  run by its server with `$PAPERBOAT_BIN`, from a Paperboat window and a browser alike (pb#69). The page
  (`src/`, React on `@paperboatlab/ui`) uses `@paperboat/client/browser` with that bridge as transport.
  Settings (General: the theme; Launcher: the update channel; Shortcuts) from the rail's foot or Ctrl+,. Pages Apps, Packages, Runtimes, Console (Stations once an app adds that group; Hubs once Malachite adds
  the Hubs group: list, Overview, History, Settings, each control one `paperboat hub …` command, pb#16); Ctrl+K lists every
  registry command. Packages (pb#258, `Packages.tsx` on the kit's `@paperboatlab/ui/packages`) is every package of
  every kind, user scope: `package status` (what is installed, waiting and declared, with each package's pin, users
  and icon) and `package search` (the indexes), each change one CLI line. The Launcher's CLI runs with
  `PAPERBOAT_FROM=launcher`; `notes.ts` turns paperboatd's `packages.changed`/`packages.failed` (`runtime events`) into
  the bell's toasts, a change the page started updating its own working toast. Runtimes › <runtime> › Packages is the one package manager for a runtime (`paperboat package
  list|add|remove`, the kit's `PackagePanel`, a starter shelf per runtime in `Runtimes.tsx`); Julix sends its users
  here (pb#50). Packages are the user's, in every folder (user scope only, 2026-12-06): one environment per
  runtime, no folder to choose. Julia's registry is General through `package search|info julia` (pb#68); the others add
  by name. `e2e/` drives it with Playwright against the real CLI.
- `src/lib/posix.hpp`: the calls that differ between Linux and macOS (cloexec sockets and pipes,
  SIGPIPE). The shm fast path stays Linux-only (futex).
- Packaging (CMakeLists `install`/CPack, `.github/workflows/package.yml`): components `cli` (with the
  TUI bundle) and `devel`; rpm and deb `paperboat-cli` Require `paperboat-devel` (the deb's prerm, as the rpm's %preun,
  `cmake/rpm-cli-preun.sh`); macOS one `.pkg` with both, its version the whole one (`paperboat-0.2.0-beta.1-Darwin.pkg`).
  A pre-release is the package release (`0.2.0-0.beta.1`, before the final's `0.2.0-1`). The Launcher's
  rpm and deb `paperboat-launcher` (electron-builder, `apps/launcher/electron-builder.cjs`; x86_64) Require `paperboat-cli`
  of the same version (the betas shipped before, `0.2.0~beta.N-1`, sort before it too), a dmg for Apple silicon (ad hoc
  signed; it finds the CLI at `/usr/local/bin` when launchd's PATH hasn't it):
  `/opt/paperboat-launcher/` (no space: the setuid sandbox) linked as `/usr/bin/paperboat-launcher` (made again in `%posttrans`, `linux/posttrans.sh`: an update's old `%postun` removes it), the desktop entry from `linux/`, the kit's
  Paperboat mark as its icon. `paperboat-launcher --version`
  prints the version and exits (the job's start check). A release also carries `SHA256SUMS`. A tag's release is published only after
  the user journeys pass on its rpms with the newest apps (paperboat-examples `journeys/`, its reusable `journeys.yml`).
- Updating Paperboat itself (pb#94): `paperboat update --install [--yes]` (`src/cli/main.cpp` runs, `src/cli/update.cpp`
  decides, with no network or process of its own: `tests/update_test.cpp`). Only the installed CLI updates (`/usr/bin`,
  `/usr/local/bin` on macOS; a build from source updates its checkout). It reads how Paperboat is installed (`rpm -q`,
  `dpkg-query`, `pkgutil`, `/Applications/paperboat-launcher.app`: the kind, the machine, which of cli, devel and launcher),
  takes the release's package of each (macOS: the pkg, and the Launcher's dmg, pb#116),
  asks (`--yes` is the answer; without a terminal it refuses), downloads to `<home>/cache/updates/<version>/` with its
  progress on stderr, checks each file's SHA-256 against GitHub's asset digest (else the release's `SHA256SUMS`; neither:
  refused), then, behind one password prompt, root copies each file into its own folder, checks its SHA-256 there again
  (the user's cache can change while the prompt is open) and installs only the copies: `pkexec /bin/sh -c …` around
  `dnf|apt-get install -y <copies>`, or `osascript … with administrator privileges` around `installer -pkg <copy> -target /`
  and, with the dmg, its app copied in place of the Launcher's (the old app kept until the new one is in; a dmg step that fails after the pkg is in says so, `installed` set, and the Launcher restarts after an update
  that replaced its app). A dismissed or refused password prompt (pkexec 126/127, osascript -128) is `cancelled: true`,
  nothing changed. `--json` returns `installed`, `files` and `daemon` (`version`, `older`, its `instances`).
  `$PAPERBOAT_UPDATE_SYSTEM` (`rpm x86_64 cli devel`) and `$PAPERBOAT_UPDATE_RUNNER` (run in front of the install command)
  are the tests' stand-ins. The Launcher's side (`apps/launcher/src/Updates.tsx`, words in `update.ts`): Check for updates
  and Settings › Launcher › Automatic updates (Off, or Check and ask: at start and every six hours, never installing on its
  own) toast `update --check --json` in words, with **Update now** and **Later** when `installable` (else Open release);
  Update now runs `update --install --yes` in the same toast, then **Restart** (pb#61): `daemon stop` when paperboatd is
  older, then `relaunch` (Electron's `app.relaunch()` + `app.quit()`), after a dialog naming what it ends (running
  instances; the apps' windows) with Restart now, When none run, Cancel. Back on the window, a CLI on disk newer than
  the Launcher (an update from the terminal) offers the same restart.
- `index.hpp`, `src/lib/index.cpp`: `Index`, `load_index`: a folder of `packages/<name>/<version>.toml` manifests and
  its `index.toml`, checked; `newest(name, range)`. The CLI reads the platform's `indexes.toml` and yours
  (`<home>/indexes.toml`), cloning a git index into `<home>/cache/indexes/` (pb#256).
- `kinds.toml`: the add-on kinds the platform installs itself (`app`, `runtime`); a runtime declares its own in
  `[packages] kind`, an installed app in `<home>/apps/<app>/addons.toml`. `package install --dry-run` (`package_plan`
  in `src/cli/main.cpp`) sends each add-on of a package to the one that declares its kind (pb#253); `paperboat addon`
  adds one loose add-on through the same handlers, fetching a git source itself (`fetch_git`), and records every
  add-on in `<home>/packages/installed.toml` (`load_state`, `save_state`; pb#254). `package doctor` checks that
  record against each handler's `list` (`installed_by`); `package add|remove <runtime>` are the old form of
  `addon add|remove <kind>` (`package_old_form`). `package install` (pb#255) sends every add-on of a package through
  `addon_add`, rolls back what it installed when one fails, and records the package (`[[package]]` in `installed.toml`)
  and its waiting add-ons, which `install_waiting` installs once `app install` (or `addon add runtime`) brings their
  kind; `package update` replaces one with its newer version, putting the old one back from the source `package install`
  keeps in `<home>/packages/src/<name>/<version>` if the new one fails; `package make` makes one from your files (each to the kind whose `make` endings match), `package new` and `package pack`
  start and pack one (a `.pbpkg` is a gzip tarball, `unpack` checking its
  member names before it extracts); `fetch.hpp` (`fetch_git`, `refuse_links_out`) is the git fetch both use, a pin checked.
  Every command that can change the record runs through `with_report` (`src/cli/main.cpp`, pb#258): it reads
  `installed.toml` before and after and tells a running paperboatd (never one started for it) `packages.changed`
  (the add-ons added and removed, their kinds, the packages) or, for a refused or rolled-back install, update or remove,
  `packages.failed` (`package`, `why`); paperboatd passes both on to every subscriber, and answers `packages.status` by
  running `paperboat package status --json` beside it (docs/control.md). The daemon never installs.
  An app's `app.toml` (or `apps.toml` entry) pins the packages that come with it (`packages = { julixplot = "0.4.1" }`, RFC §8):
  `app install|update` installs them (`sync_pins`, through `install_from_index`), `installed.toml` marks each
  `by = "app:<app>"`, `package remove|update` refuse them, `app uninstall` drops them (`drop_pins`) and `package doctor`
  reports and fixes one missing. `uses = [...]` lists the kinds an app acts on (`app list --json`).
- `apps.toml`, `toolkits.toml`: the app and toolkit registries (Malachite, Julix; the five
  `simplicial-toolkit-*` repos), installed to `share/paperboat/`; `$PAPERBOAT_DATA_DIR` is searched
  first (tests, a private registry).
  `toolkit info <name>` reads a toolkit's repository through GitHub's API (`$PAPERBOAT_GITHUB_API`, a
  `file://` folder in the tests): the manifest's version, the licence, the blocks (`src/<package>/<block>/<block>.cpp`
  and a package's `blocks.toml`; base is Simplicial's `engine/toolkit`), the README as GitHub renders it, the
  newest release on the channel. Cached an hour in `<home>/cache/toolkits/<name>.json` (`--refresh`); offline,
  the last copy marked stale, else an error. Its releases share `app list`'s cache and back-off
  (`<home>/cache/releases`). A GitHub token (`$GITHUB_TOKEN`, `$GH_TOKEN`, `gh auth token`) is passed to curl in a
  0600 file, never on its command line, and sent only to `https://api.github.com` or the API that
  `$PAPERBOAT_GITHUB_TOKEN_API` names (GitHub Enterprise). Simplicial's block library shows it, on the kit's toolkit list, head
  and cards (`@paperboatlab/ui/toolkits`).
  `package search julia <name>` and `package info julia <package>` read Julia's General registry the same way
  (`JuliaRegistries/General`): the names from its `Registry.toml`, a package's versions (`Versions.toml`, yanked
  left out) and repository (`Package.toml`), and the repository's description, stars and topics from GitHub.
  Each is kept a day in `<home>/cache/registries/julia/` (`Registry.toml`, `packages/<name>.json`; `--refresh`);
  offline, the last copy marked stale, else an error with `offline: true` (a package still adds by name). A
  detail whose GitHub ask failed is asked again next time.
  `example list [--app <app>]` lists paperboat-examples (pb#72): each `<group>/<example>/example.toml` as `{id
  (that path), app, kind, name, description, path}`; a hub (`kind = "hub"`) opens in Malachite, a `pending` one is
  left out. The examples come from `$PAPERBOAT_EXAMPLES_DIR`, a checkout beside this one (with `golden.py`), else
  GitHub's tarball of the default branch, kept a day in `<home>/cache/examples` (`--refresh`; offline, the last
  copy). `example open <id> [--to <folder>]` opens it where it is, the checkout or the cache, in its app (`app
  open`), printing the path; nothing is copied (pb#75). Its server is told by `PAPERBOAT_EXAMPLE=<id>`, and the
  session's record keeps `example`; a session on that folder is reused only when it was opened as that example
  (docs/apps.md, pb#85). `--json` gives every entry `root`, the examples' folder. The page learns it is an example from its URL:
  `?example=<id>&name=<name>`, `&to=<folder>` (where its Copy goes: the folder the user opened it from) and
  `&cache=1` when it is the cache (changes there go a day later); `--json` adds `cache` and that `url` to the
  entry. `example copy <id> --to <folder> [--open]` copies it into `<folder>/<its folder's name>` (without
  `build/`, `.venv/`, `__pycache__/`, `.git/`), never over a folder already there, prints that path, and with
  `--open` opens the copy. Every app's Ctrl+K has **Open example: <name>** for its own examples, and an example's
  window shows the kit's `ExampleBanner` from those parameters: its servers call these three commands.
  A package's examples are add-ons of kind `example` (pb#296), installed by the platform (`kinds.toml` `via =
  "example"`): each is copied without what a run leaves, read-only, into `<home>/examples/<package>/<example>/` and
  recorded by its id `<package>/<example>` (`package_from` names it so, so two packages never share one); a loose
  `addon add example` is `local/<name>`. Adding one over itself writes the new folder beside it and swaps it in;
  update removes the old version's folder and installs the new one's whole; remove deletes it; doctor checks it is there.
  `example list` reads them first (`root` `<home>/examples`, `source` package or local, `package`, `version`), then
  paperboat-examples' groups whose id no package has; `--package`, and `example search <text>` over id, name,
  description, app and package. `example open` of a package that isn't installed but is in an index offers to install it
  (a terminal asks; `--json` fails with `install: {package, version, command}`); `example copy` makes the copy writable.
  Before install, an add-on's optional `description` and `app` (in the manifest) are known from the index: `package
  search` matches add-on names and descriptions, and `example search --index` adds the examples of packages you don't
  have (`source` index, `install`). A valued flag never takes a following `--flag` as its value.
  `example check` is paperboat-examples' golden harness (`golden.py`) in the CLI: each `[[check]]` of an
  `example.toml` runs headless and its results (`simplicial` protocol lines, `csv`, `json`, `toml`, `exit`) are compared
  with its golden file; `{<app>}` in a command is `$<APP>_DIR` or the installed app. An id or `--package` runs in a
  scratch copy (installed examples are read-only), a folder in place; `--update` only for a folder. docs/technical/examples.rst.

## 3. Invariants

1. **A runtime is data.** The daemon has no code per runtime; a runtime is added by a runtime.toml
   (tested: `a runtime added by file alone runs`).
2. **Container first, native as fallback.** Backend order `podman, docker, native` unless the request
   or `PAPERBOAT_BACKENDS` says otherwise.
3. **Pulled when needed.** A runtime whose image is missing is pulled on first acquire (tested:
   `a runtime's image is pulled automatically the first time it is needed`).
4. **Pinned or refused.** A container backend runs `ref@digest`; an unpinned manifest is refused unless
   the request allows it.
5. **Strictest by default.** `--network=none`, read-only root, tmpfs `/tmp`, `--cap-drop=all`,
   `no-new-privileges`, pid/memory/cpu limits, project read-only, rootless user mapping. Only a
   `Policy` weakens it, and each weakening is an event (`policy.weakened`). A folder the user opened in
   an app (a Julix session, Articula's omc) asks for `writable_project`: what the runtime writes there is
   the user's own file, never root's or another id's, on every backend (podman keep-id; docker `--user`,
   or `--user 0:0`, container root, when docker is rootless; native as the user; docs/control.md). `readonly_paths` keeps an app's own folder in a writable project
   read-only (Malachite's `.malachite`; a name directly in the project), mounted `:ro` over it in a
   container; natively nothing keeps it, and the lease says so (paperboat 0.6.0; `hello`'s `features`). A `readonly` request (an
   example) holds the project read-only on every backend, natively too (Landlock, `sandbox-exec`), or
   is refused (docs/control.md). The runtime's user volume (pb#257) is mounted read-only (`/work/user`)
   in every lease of a runtime with a volume per project; only a `scope = "user"` exec lease, with no
   project, writes it. A `[deps] shared` runtime's user volume is its shared volume, writable by its
   project leases as before. A user-scope lease may also take a `source` folder (paperboat#259), mounted
   read-only at `/work/source` (`PAPERBOAT_SOURCE`): the made package its runtime's `add_path` installs.
6. **SELinux:** the daemon's own folders (lease, deps, work) are relabelled `:Z`; a user's project (or
   source folder) is never relabelled, so mounting one turns labelling off for that container (`label=disable`).
7. **No orphans.** Instances carry `paperboat.daemon=<boot id>:<pid>`. A forked cleaner removes them
   when the daemon ends in any way; a new daemon reaps instances whose daemon is gone; a client that
   disconnects releases its leases. Each is tested against podman.
8. **Warm means a running process.** Station-mode instances stay running for the idle timeout and are
   reused by key (runtime, mode, backend, project, policy, read-only, user scope); session and exec instances are never shared.
   A warm instance that ends (its holder sent `shutdown`, a crash) is removed at the next tick, never handed out.
9. **Clients only speak the protocols.** The CLI's `--json` output is the daemon's objects; an app
   talks to a runtime only through `paperboat-runtime/0`.
10. **Data never crosses stdio.** Podman relays a container's stdio through conmon (+30–130 µs a call);
   the runtime listens on a socket in the lease's ipc folder, and hot calls use shared memory there.
11. **Scanned before it ships.** A runtime image's base is scanned (Trivy) and a fixable CRITICAL
    issue fails the build. The fix is a newer pinned base (`images/images.toml` and the runtime's
    `runtime.toml`, same digest); an issue that can't reach the image is ignored in
    `images/trivy/ignore.rego` with its reason, never silenced in the workflow.
12. **Pinned by digest, signature checked in CI.** A container lease pulls its image by the sha256 digest
    its manifest pins, which fixes the image's content; a user's machine never runs cosign. A manifest's
    `image.signer` is checked once, in CI, when its digest is pinned (`runtime-signers`,
    `scripts/check_runtime_signers.py`), and stays in the manifest for audit. The lease's `verified` says
    what fixes the image (`digest`, `unpinned` when the request allows it, `native`) for the run record.
13. **Children inherit nothing odd.** `ProcessRunner` clears the signal mask and ignored signals before
    exec: the daemon blocks SIGINT for its signal thread, and a runtime must still be interruptible.
