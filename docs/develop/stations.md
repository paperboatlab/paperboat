# Writing a station

A station is a Simplicial project: a program (C++, Python or Julia) that serves blocks and station objects, and a descriptor that sets them up. Writing one is described in [Simplicial's guide](pb:simplicial/index); this page is what Paperboat adds.

## The commands

From Simplicial's `commands.toml` (once Simplicial is installed): `paperboat new <name> --cpp|--python|--julia` (a station that passes check), `build <station>` (C++), `deps install <station>` (Python, Julia), `check <station> [--fast]` (manifest, catalog, smoke and golden), `run <station>` (build if needed, start, open in Simplicial), `pack <station>` (a portable `.pst`), `station list` and `station uninstall`.

## The station's module

A C++ station's numbers are computed in its module, `station.wasm`: its own C++ with the engine's run core, compiled once to WebAssembly so every machine runs the same bytes. `paperboat module build <station> [--to <folder>]` builds it from the station's sources as they are (`main.cpp` and `domain/`) in Paperboat's build image, the `wasm-build` runtime (wasi-sdk, CMake, Ninja and the engine's WebAssembly SDK, pulled on first use): an exec lease with no network, as your user, that sees two host folders only: a copy of those sources, read-only, and the folder it writes the module to. The copy is in Paperboat's own folder, so a station in a cloud (FUSE) folder builds the same way. A link in `main.cpp` or `domain/` that leads out of the station's folder is refused (`paperboat.msg.source-leads-out`). `station.wasm` and `station.wasm.json` (its ABI, the build image and its sources' hash, which `pack` checks) land in `<station>/build-wasm/`, or `--to`. `--json` prints `module`, `sha256`, `abi`, `build_image` and `sources`. It needs podman or docker, and no compiler or CMake on the host: without a container backend it can use (none installed, or `PAPERBOAT_BACKENDS` naming none) it refuses and says to install podman. Simplicial's `pack` builds a C++ station's missing or stale module through it, and refuses without podman or docker rather than pack one without a module; Articula's export to a `.pst` calls it too. The build image is pinned by digest in `runtimes/wasm-build/runtime.toml`, and its modules export station ABI 2. Its SDK has `paperboat_add_toolkit_plugin`, so a toolkit's release builds its WebAssembly host plugin, `<name>.plugin.wasm`, in it (simplicial#412; the parity gate builds simplicial's test plugin on both and compares). It carries the optional toolkits control 0.3.0 (which needs optimization 0.1.1) and opencv 0.2.2, each with its web part. `module build` puts the web part in the Paperboat home for Simplicial's page and links a toolkit when the station names it: it defines `PAPERBOAT_HAS_<TOOLKIT>` for each toolkit it links, the ones a named toolkit needs included, and refuses a toolkit name Paperboat does not know, naming the ones it knows.

A station's `domain/*.c` files are compiled as C. A station's module is compiled to machine code once per computer and kept in the precompile cache, `<PAPERBOAT_HOME>/cache/modules/` ([docs/runtime.md](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md), *The precompile cache*). `paperboat-station --module <station.wasm> --descriptor <descriptor.toml>` serves a station's Station page from its module (`--run` runs it headless), and Simplicial's `run` and `open` start a C++ station there. The module sees its own station folder read-only and its `output/` read-write, and nothing else.

The host is built on Simplicial's SDK (`scripts/station_host_sdk.sh` pins the version), so its messages are that Simplicial's. A schema may refuse a key it does not know. So the host sends only what the app's own schema accepts. `paperboat` sets `$PAPERBOAT_APP_DIR` to the app's folder when it runs an app's command (`paperboat check` is Simplicial's) or session, and the host reads, from that folder's `share/paperboat/protocol/schema/paperboat-0.schema.json` (a release) or `protocol/schema/…` (a checkout), the properties of each definition that takes no others, and gives them to Simplicial's `core::set_schema_keys`. With no app named, or no schema there, every message is sent whole.

## `station.toml` and `descriptor.toml`

From `simplicial/engine/tests`'s stations: `station.toml`'s `[station]` has `format` (0), `name`, `version`, `engine` (`">=0.1"`), `language` (`cpp`, `python`, `julia`), `run` (the program), `port` and `descriptor`; `[run]` has `duration`; `[test]` has `golden`. The descriptor: `domain`, `import` (the toolkit packages, e.g. `["base", "board"]`), `[station]` (`view`) and `[graph]` (`nodes`, `edges`).

## See also

- [Manage stations](../guides/launcher/stations.md)
- [Build a station module](../guides/terminal/build-module.md)
- [Toolkits](toolkits.md)
