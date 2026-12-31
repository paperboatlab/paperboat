# Architecture

A map of this repository for a new contributor: what each folder holds, how a command travels from
a front end to a runtime, and where to make the common changes. How each part behaves in detail is
in the [guide's pages for developers](https://paperboatlab.org/docs/paperboat/next/develop/) ([docs/develop/](docs/develop/index.md));
the protocols are specified in [docs/control.md](docs/control.md), [docs/runtime.md](docs/runtime.md)
and [docs/apps.md](docs/apps.md); the `.pbr` container and its kinds in [docs/pbr/](docs/pbr/container.md).

## The parts

- **`paperboat`**, the command line (C++, `src/cli`). Every user action is one of its commands,
  and it is the only front end with logic.
- **The Launcher** (Electron and React, `apps/launcher`) and **the terminal UI** (Ink,
  `apps/cli`): two views of one TypeScript client (`packages/client`) that runs `paperboat --json`.
- **`paperboatd`**, the per-user daemon (C++, `src/daemon` over the library in `src/lib`). It owns
  every runtime instance and is the only process that talks to podman or docker.
- **The runtimes** (`runtimes/`): Julia, Python and OpenModelica, each described by a
  `runtime.toml` and run from a pinned container image (`images/`) or natively.
- **`paperboat-station`** (C++, `src/station`): the host that runs a Simplicial station compiled to
  WebAssembly.
- **The apps** (Simplicial, Articula, Julix, Malachite) live in their own repositories. Each is a
  server that `paperboat app open` starts; its page opens in a Launcher window.

```mermaid
flowchart LR
  L[Launcher] & T[terminal UI] --> C[packages/client]
  C -- "paperboat … --json" --> CLI[paperboat CLI]
  CLI & App[app servers] -- "paperboat-control/0" --> D
  subgraph D[paperboatd]
    M[Manager: leases, warm pool, reap] --> B{{Backend}}
    Cat[(Catalog: runtime.toml)] --> M
  end
  B --> P[podman] & K[docker] & N[native]
  App -- "paperboat-runtime/0" --> R[runtime instance]
  CLI -- "app open" --> App
```

## Words used in the code

| Word | Meaning |
| --- | --- |
| runtime | a language runtime Paperboat runs (julia, python, omc), defined by `runtimes/<name>/runtime.toml` |
| instance | one running copy of a runtime: a container, or a native process |
| lease | a client's hold on an instance (`acquire`, `release`); a client that disconnects loses its leases |
| mode | how an instance is used: `station` (kept warm and shared), `session` (one client's), `exec` (one command) |
| backend | where instances run: podman, docker or native |
| session | an app server that `paperboat app open` started, recorded in the runtime folder |
| Paperboat window | a Launcher window that shows an app server's page |
| package | a Paperboat package: a `paperboat-package.toml` listing add-ons. Not an npm workspace under `packages/`, and not a runtime's own pip or Pkg package |
| add-on | one item of a package, handled by whatever declares its kind |
| kind | the type of an add-on (`app`, `runtime`, `example`, a Simplicial `toolkit`, …); see `kinds.toml` |
| index | a folder or git repository of package manifests, where packages are found by name (`indexes.toml`) |
| pin | a package version that an app brings with it |
| toolkit | a library of Simplicial blocks, in its own repository (a package of the package index) |
| station | a Simplicial project that serves blocks; `paperboat module build` compiles it, `paperboat-station` runs it |
| hub | a Malachite project; the `hub` commands come from Malachite |
| home | `<PAPERBOAT_HOME>`, the user's data folder ([docs/develop/architecture.md](docs/develop/architecture.md)) |

## Folders

| Folder | What it holds | Tests |
| --- | --- | --- |
| `include/paperboat/` | the library's public headers (installed by `paperboat-devel`) | `tests/*_test.cpp` |
| `src/lib/` | the library: manifests, catalog, backends, the lease manager, packages, indexes | `tests/*_test.cpp` |
| `src/files/` | `paperboat::files` (header in `include/paperboat/files/`): files opened beneath a folder and never through a link, and put in place whole, in C++, as the kit's `write-server.js` does for the servers in Node; `src/pbr/` opens its files with it, and Simplicial and Articula build it at a paperboat commit | `tests/files_test.cpp` |
| `src/local/` | `paperboat::local` (header in `include/paperboat/local/`): whose a connection within this computer is, for a server in C++ that answers its own user's programs, as the kit's `app-server.js` asks it for the servers in Node; an app builds it at a paperboat commit | `tests/local_test.cpp` |
| `src/pbr/` | `paperboat::pbr` (headers in `include/paperboat/pbr/`): the `.pbr` container and its results kind in C++, its kinds from `docs/pbr/kinds/`, and the client of the pbr service, the writer of a run through it and the relay an app's server gives its page (`client.hpp`, `service_writer.hpp`, `relay.hpp`); Simplicial builds it at a paperboat commit | `tests/pbr_test.cpp`, `tests/pbr_relay_test.cpp`, `tests/pbr_writer_test.cpp` |
| `src/session/` | `paperboat::session` (header in `include/paperboat/session/`): the entry an app server or a station holds in paperboatd's list of what runs, for a server in C++; an app builds it at a paperboat commit | `tests/holds_test.cpp` |
| `src/shares/` | `paperboat::shares` (header in `include/paperboat/shares/`): the running `paperboat share` of a hub, found by its socket, and a request passed on to it, its event stream and its WebSocket, for a server in C++, as paperboat-collab's `share.ts` does for the servers in Node; an app builds it at a paperboat commit | `tests/shares_test.cpp` |
| `src/trash/` | `paperboat::trash` (header in `include/paperboat/trash/`): the trash every app writes, for the apps whose server is C++, as the kit's `trash-server.js` has it for the others; Simplicial builds it at a paperboat commit | `tests/trash_test.cpp` |
| `src/daemon/` | `paperboatd`: the socket server, the cleaner child, signals, idle exit, and `holds.cpp`, the list of what runs, which ends it | `tests/manager_test.cpp`, `tests/container_test.cpp`, `tests/holds_test.cpp` |
| `src/cli/` | `paperboat`: `commands.toml` (the command registry), `main.cpp` (every command), `update.cpp` (self-update decisions), `channel.cpp` (what each update channel offers) | `tests/cli_test.cpp`, `tests/update_test.cpp`, `tests/channel_test.cpp` |
| `src/station/` | `paperboat-station` | `tests/station_host_test.cpp` |
| `packages/client/` | `@paperboat/client`: the front ends' state and actions, over the CLI | `packages/client/test/` |
| `apps/cli/` | `@paperboat/cli`, the terminal UI. Not an app: `apps/` holds the front ends | `apps/cli/test/` |
| `apps/launcher/` | `@paperboat/launcher`: `electron/` (main process, preloads), `src/` (the pages) | `apps/launcher/test/`, `apps/launcher/e2e/` |
| `runtimes/` | one folder per runtime: `runtime.toml` and `lib/`, the library mounted into its instances; Python's also holds `paperboat`, the `.pbr` library (`paperboat.pbr`, `paperboat.results`) a session imports | `tests/runtime_test.cpp`, `tests/python/` |
| `images/` | the runtime images' `Containerfile`s and `images.toml` (built by CI) | CI's image scan |
| `tests/` | the C++ tests (Catch2), and `data/` with fixtures; `python/`, the Python library's tests, over `pbr/`, its copy of the pbr fixtures at the commit in `pbr/PIN` | `python3 -m unittest discover -s tests/python` (CI's `pbr`) |
| `journeys/` | Playwright journeys against the release packages and the newest apps | [journeys/README.md](journeys/README.md) |
| `scripts/` | build, test and CI scripts; CI calls the same ones | [scripts/README.md](scripts/README.md) |
| `cmake/` | the installed CMake config and the package scripts (rpm and deb) | |
| `docs/` | the guide, a Malachite hub read in Malachite reader (`.paperboat/`; help ids in each page's front matter, messages from `export/*/messages.json`), and the protocol specs, which the hub leaves out (`ignore` in `.paperboat/hub.toml`): they are read on GitHub; `docs/pbr/` the `.pbr` container's and its kinds' specs, the pbr API's (`api.md`, `paperboat-pbr/0`), the kinds registry (`kinds/`), the manifest's schema and the conformance fixtures (files, edits and API cases) every library and the service are held to | `malachite hub site docs <out> --check` and `scripts/docs-offline.ts` (CI's `docs`); `scripts/pbr-fixtures.py check` (CI's `pbr`) |
| `apps.toml`, `kinds.toml`, `indexes.toml` | the registries shipped with the platform ([docs/develop/config.md](docs/develop/config.md)) | `tests/cli_test.cpp` |

## The main modules

The library, one header each in `include/paperboat/` and its source in `src/lib/`:

| Header | Owns |
| --- | --- |
| `manifest.hpp` | `Manifest`, one `runtime.toml`: parsing, version matching, `{placeholder}` expansion |
| `catalog.hpp` | `Catalog`: every manifest in the catalog folders; `resolve("julia@1.11")` |
| `manager.hpp` | `Manager`, `Lease`, `AcquireRequest`: acquire and release, the warm pool, `tick`, `reap`, `prune` |
| `backend.hpp` | `Backend` and its two implementations (`backend_oci.cpp` for podman and docker, `backend_native.cpp`); `isolation_flags` |
| `exec_relay.hpp` | `ExecRelay`: the exec transport, a lease's socket on the host relayed through `podman exec` or `docker exec` to the runtime's in the container (a VM's engine, paperboat#1) |
| `backend.hpp` (VM engines) | `Machine` and `Backend::machine`, `start_machine`, `stop_machine`, `init_machine`: podman's machine on a Mac; `Availability::vm` and `arch`; `LaunchSpec::overlays` (venv-linux) and `checks` (the folder check, exit `kFolderNotShared`) |
| `policy.hpp` | `Policy`, the only way to weaken isolation |
| `sandbox.hpp` | `ReadOnlyProject`: a read-only project on the native backend (Landlock on Linux, `sandbox-exec` on macOS) |
| `control.hpp` | `ControlClient`: the client side of `paperboat-control/0`; starts the daemon on demand |
| `runtime.hpp` | `RuntimeClient`: the app side of `paperboat-runtime/0`, with the shared-memory fast path |
| `package.hpp` | `PackageManifest`, one `paperboat-package.toml` |
| `index.hpp` | `Index`: a package index, checked; `newest(name, range)` |
| `version.hpp` | `fits`, the version rule (the same as the client's `version.ts`; both pass `tests/data/fits.json`) |
| `fetch.hpp` | `fetch_git`: a git source at a pinned commit |
| `paths.hpp` | the home, the runtime folder and the control socket |
| `process.hpp` | `ProcessRunner`: child processes, with a clean signal state |
| `module_cache.hpp`, `module_cache_wasmtime.hpp` | the station precompile cache (built only with Wasmtime) |
| `sha256.hpp` | SHA-256 |

`src/lib/posix.hpp` holds the calls that differ between Linux and macOS.

The CLI, `src/cli/main.cpp`, is one file in sections (`// ── apps and sessions ──`,
`// ── installing packages ──`, …). `main` parses the words, finds the longest matching command in
the registry and calls its handler from `handlers()`, near the end of the file. Commands that can
change what is installed run through `with_report`, which tells a running `paperboatd` what changed.

The daemon, `src/daemon/main.cpp`: `handle()` maps each `paperboat-control/0` op to the `Manager`.

The client, `packages/client/src`: `transport.ts` runs the CLI, `client.ts` holds the state and runs
commands as jobs, `packages.ts` the package types and events, `completion.ts` completion,
`react.ts` the hooks, `browser.ts` the entry for a page whose transport is a bridge. It names no
command: the list comes from `paperboat help --json`.

The Launcher: `electron/main.ts` is the main process and the page's only door to the CLI
(`preload.ts`); `app-preload.ts` and `window-preload.ts` are what an app's page and every window may
call. `src/App.tsx` holds the pages (`Apps.tsx`, `Packages.tsx`, `Runtimes.tsx`, `Console.tsx`,
`Stations.tsx`, `Hubs.tsx`), `messages.ts` its own messages, `docs.ts` its help ids.

## How a command flows

1. The Launcher (or the terminal UI) runs a command line through `@paperboat/client`, which runs
   `paperboat <words> --json`.
2. `paperboat` finds the command in `commands.toml` and runs its handler. A command an installed
   app adds is passed to that app's own program.
3. A command that needs a runtime asks `paperboatd` over `paperboat-control/0`
   (`$XDG_RUNTIME_DIR/paperboat/control.sock`), starting it first if it isn't running.
4. `paperboatd` resolves the runtime's manifest in the catalog, picks a backend, and acquires a
   lease on an instance: a warm one, or a new one (pulling its pinned image the first time).
5. The answer goes back as JSON; the client refreshes its state, and the page redraws.

An app goes the other way round: `paperboat app open` starts its server and records a session; the
server asks `paperboatd` for leases itself, and talks to its runtimes over `paperboat-runtime/0`.

## Rules the code keeps

1. **A runtime is data.** The daemon has no code per runtime; a `runtime.toml` adds one.
2. **Containers first, native as the fallback.** Backends are tried in the order podman, docker,
   native, unless the request or `PAPERBOAT_BACKENDS` says otherwise. A Mac behaves as Linux does (owner,
   2026-12-15, paperboat#1): its sessions and stations reach their containers through the exec transport. There
   paperboatd starts a stopped podman machine itself (and stops it when it exits idle, if it started it), offers
   to make one, never starts Docker Desktop or Colima, and runs natively only when no engine can, saying why.
   Whether stations use containers there is decided in one place, `ManagerOptions::stations_in_containers`.
3. **Pinned or refused.** A container runs its image by digest; an unpinned manifest runs only when
   the request allows it. Images are scanned and their signatures checked in CI, never on a user's machine.
4. **Strictest by default.** No network, a read-only root, no capabilities, the project read-only.
   Only a `Policy` weakens that, and each weakening is an event ([docs/control.md](docs/control.md)).
5. **No orphans.** Every instance is labelled with its daemon; a cleaner child removes them when the
   daemon ends in any way, and a new daemon reaps those whose daemon is gone.
6. **Clients only speak the protocols.** No client talks to podman or docker; the CLI's `--json` is
   the daemon's objects; an app reaches a runtime only through `paperboat-runtime/0`.
7. **Data never crosses stdio.** A runtime listens on a socket in its lease's folder, and hot calls
   use shared memory there. On the exec transport (an engine in a VM: a Mac's) the runtime's socket is in the
   container's own tmpfs; the daemon listens in the lease's folder in its place and relays each connection through
   one `exec`, with no network, and the runtime offers no shared memory (`PAPERBOAT_TRANSPORTS=uds`).
8. **The platform names no app.** What an app adds (commands, kinds, ports) comes from its
   `app.toml` and the registries.
9. **The daemon never installs.** The CLI installs and tells the daemon, which passes the news on.
10. **No test runs with your own folders,** run directly or not. A test that starts something imports
    `scripts/own-folders.mts` (`apps/launcher/test/ownFolders.test.ts` fails for one that doesn't) or
    `tests/python/own_folders.py`; a C++ test program builds `tests/own_folders.cpp` or refuses outside a sandbox
    (`sandbox_guard.cpp`). `journeys/` runs releases in folders of its own and refuses yours (`journeys/owned.ts`).

## Where to change things

| To … | Change |
| --- | --- |
| add a command | an entry in `src/cli/commands.toml`; a handler function in `src/cli/main.cpp` and its line in `handlers()`; a new valued flag in `kValued`; a test in `tests/cli_test.cpp`; the command's page in `docs/reference/commands/` |
| add a runtime | `runtimes/<name>/runtime.toml` and its `lib/`; its image in `images/images.toml` ([docs/runtime.md](docs/runtime.md)) |
| change how instances start or are isolated | `src/lib/backend_oci.cpp` (`isolation_flags`), `backend_native.cpp`, `sandbox.cpp` |
| change leases, the warm pool or reaping | `src/lib/manager.cpp` (`tests/manager_test.cpp`, `tests/container_test.cpp`) |
| add a daemon op | `handle()` in `src/daemon/main.cpp`, `ControlClient` if the CLI calls it, and [docs/control.md](docs/control.md) |
| change package installs | the `installing packages` and `loose add-ons` sections of `src/cli/main.cpp` ([docs/develop/package-install.md](docs/develop/package-install.md)) |
| add an add-on kind the platform handles | `kinds.toml` and its handler in `src/cli/main.cpp` |
| add an app to the registry | `apps.toml` ([docs/develop/writing-an-app.md](docs/develop/writing-an-app.md)) |
| change a Launcher page | `apps/launcher/src/<Page>.tsx`; new text in `messages.ts`, a new help id in `docs.ts`, then `npm run docs:export -w @paperboat/launcher` |
| change what the front ends know | `packages/client/src/client.ts` (and `test/cli.test.ts`, which runs against the real CLI) |
| change self-update | `src/cli/update.cpp` decides (`tests/update_test.cpp`); the `update --install` section of `main.cpp` runs it |
| change what a channel offers | `src/cli/channel.cpp` (`tests/channel_test.cpp`) for `update --check`, `app list` and `app update`; the Launcher's same rule is `apps/launcher/src/channel.ts` (`apps/launcher/test/channel.test.ts`), for Check for updates and the app cards |
| change packaging | `CMakeLists.txt` (`install`, CPack), `cmake/`, `apps/launcher/electron-builder.cjs`, `.github/workflows/package.yml`, `macos-packages.yml` |
| bump the version | `project(paperboat VERSION …)` in `CMakeLists.txt`, `apps/cli/package.json`, `apps/launcher/package.json` and `package-lock.json` together; `scripts/check_version.py` checks they agree |

## Read next

- [docs/develop/architecture.md](docs/develop/architecture.md): how the parts work, in more detail
  (sessions, windows, the daemon's lifetime, updates, packaging).
- [docs/develop/config.md](docs/develop/config.md): every file Paperboat reads.
- [docs/building.md](docs/building.md): what to install and every repository's checks.
- [scripts/README.md](scripts/README.md): what CI runs.
