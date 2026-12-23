# Build a station module

A C++ station runs as a WebAssembly module, `station.wasm`. Use this to build it yourself.

## Before you start

You need podman or docker. No compiler or CMake is needed on your computer: the module is built in Paperboat's build image, which is pulled the first time.

## Steps

1. Run `paperboat module toolkits <station folder>` to see which toolkits it links.
2. Run `paperboat module build <station folder>`.

## What you see when it worked

It prints the module's path, then its SHA-256, ABI and build image. The module is in the station's `build-wasm/`.

## Variations

- `--to <folder>` writes it elsewhere. `--json` prints JSON.
- **Toolkits.** A station that names control, optimization or opencv gets it linked into the module from the build image, with the toolkits it needs; you install nothing. A name Paperboat does not know is refused, listing those it does.
- **Files.** In a module, a block reads files from the station's folder, by relative name, and saves into its `output/`. Nothing outside the station is read, and the build takes `main.cpp` and `domain/` from the station's folder alone.
- **Cache.** The first run of a module compiles it (up to a second) and keeps the result in `~/.local/share/paperboat/cache/modules/`. `paperboat runtime prune` removes modules unused for 30 days (`--dry-run` lists them).
- Simplicial's pack and Articula's export to a `.pst` build the module for you.

## If it doesn't work

- No podman or docker, or `PAPERBOAT_BACKENDS` naming no container backend: it refuses and says to install podman.
- A toolkit the build image does not have, such as a third party's: it refuses and names it. Simplicial then runs the station natively.
- A link in `main.cpp` or `domain/` that leads out of the station's folder: it refuses and names the file. Put the file itself in the folder, or point the link at one inside it.

## See also

- [Stations for developers](../../develop/stations.md)
- [Manage stations](../launcher/stations.md)
