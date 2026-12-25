# Write a station

A *station* is a program that a flow in Simplicial works with: a simulated motor, a robot, a camera. It brings blocks and objects of its own, written in C++, Python or Julia. [Simplicial's guide](pb:simplicial/guides/stations/index) shows how to write one. This page is about Paperboat's part: the commands from the empty folder to a file you can send, and what the code of a C++ station becomes.

## From a folder to a file

```text
$ paperboat new pump --cpp
[ok] created C++ station "pump" in /home/mei/pump
…
$ paperboat check pump
station "pump" (0.1.0, cpp, solver: rk4):
  [ok] manifest: format 0, descriptor.toml, cpp (0.07s)
  [ok] catalog: 110 blocks, 0 station objects, solver rk4 (0.00s)
  [ok] smoke: protocol smoke test passed on port 18765 (6.15s)
  [ok] golden: expected.json matched (0.83s)
[ok] station verification passed (all steps)
$ paperboat pack pump
==> Packing station pump…
[ok] package created: pump-0.1.0.pst (8 files, 5431.7 KB)
```

| Command | What it does |
| --- | --- |
| `paperboat new <name>` | Makes a station that runs at once, with `--cpp`, `--python` or `--julia` |
| `paperboat check <station>` | Reads its files, starts it and compares a run with `expected.json`. `--fast` only reads |
| `paperboat run <station>` | Starts it and prints its address. {kbd}`Ctrl C` stops it |
| `paperboat build <station>` | Compiles a C++ station with the CMake of this computer. Rarely needed |
| `paperboat pack <station>` | Packs it into one `.pst` file |

`<station>` is its folder, or the name of a station that you opened from a `.pst` file. Of several versions the newest is taken, and a line says so: *tank 0.2.0; 0.1.0 is here too*.

These commands belong to Simplicial and are there once it is installed. While `run` runs, Simplicial lists the station under **Choose a station**. A package that a Python or Julia station imports is [[guides/packages/runtime-package|added for that language]], for example with `paperboat addon add python-package numpy`.

The folder has these files:

| File | What is in it |
| --- | --- |
| `station.toml` | Its name, its language, its port, and the settings of a run |
| `descriptor.toml` | The blocks it offers, and the flow it opens with |
| `main.cpp` and `domain`, `station.py` or `station.jl` | The code |
| `expected.json` | The values that a run must end with |

[Station files](pb:simplicial/reference/station-files) has every key.

A Julia station can be split into several files: `include("model.jl")` in `station.jl` reads the file beside it. A path that leads out of the station's folder is refused. If the code stops with an error, `paperboat run` prints the file and the line in it, such as `model.jl:2`.

## The module of a C++ station

The code of a C++ station is compiled to WebAssembly, into one file `station.wasm`. It is the same file for Linux and the Mac, and it computes the same numbers on each, to the last digit. Whoever gets the station needs no compiler. `check`, `run` and `pack` build the module when it is missing or older than the code. By itself, it is built like this:

```text
$ paperboat module build pump
building pump's module in the build image…
/home/mei/pump/build-wasm/station.wasm
sha256 dad7f8f0bb4c4570… · ABI 3 · paperboat-runtime-wasm-build:0.13.0-dev-r1
```

The build image is a container with the compiler, CMake and Simplicial's library. It has no network, and sees two folders: a copy of the code, and the place for the result. The code is `main.cpp` and everything in `domain`. A `.c` file there is compiled as C, for example one that Articula wrote. A link that leads out of the station's folder is refused.

Beside the module is `station.wasm.json`. It has the version of the module's interface (its ABI), the image that built it, and a checksum of the code, by which `pack` sees whether the module still belongs to the code. A module of an older ABI is built again.

With `--json`, the command prints `module`, `sha256`, `abi`, `build_image`, `build_digest`, `sources`, `toolkits` and `web_parts`.

### Toolkits in a module

The image has three toolkits: `control`, `optimization` and `opencv`. A station names the ones it needs in `station.toml`:

```toml
[station]
toolkits = ["control"]
```

The build links them, with those they need in turn, and defines `PAPERBOAT_HAS_CONTROL` and so on, so that the code can ask what is there. The instruments that a toolkit has for the Board are put into Paperboat's folder at the same time. `paperboat module toolkits pump` lists what a module gets.

A station that needs another toolkit has no module. Simplicial builds it with CMake on your computer instead and runs it there.

## What runs a module

The program `paperboat-station` runs it. Simplicial starts it for you. By hand, it prints the messages of a run, which is useful in a test:

```text
$ paperboat-station --module pump/build-wasm/station.wasm \
    --descriptor pump/descriptor.toml --run --duration 1
…
{"node":"result","t":1.0,"type":"signal","v":6.0}
{"integrated":"none","run":"run-1","status":"done","type":"run.finished"}
```

- **What the code can reach:** the station's folder, to read, and the folder `output` in it, to write. It has no network and no environment variables, and may use 1 GiB of memory.
- **What is kept:** the code is translated for your processor once, and kept in `cache/modules` in Paperboat's folder. `paperboat runtime prune` removes what hasn't been used for 30 days.
- **What it tells the page:** only what the installed Simplicial understands. It reads that from the message format in the app's folder, which `paperboat` names in the variable `PAPERBOAT_APP_DIR`.

The [specification](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md) has the details of the image, the cache and `paperboat-station`.

## Give it to others

Send the `.pst` file, or put the station into a [[develop/packages|package]] as an [[develop/examples|example]]. Then it is in the Launcher under **Examples** and **Stations** for everybody who installs the package.

## See also

- **Topics:** [[guides/launcher/stations|Manage stations]], [[guides/terminal/build-module|Build a station module]], [Pack a station](pb:simplicial/guides/share/pack-a-station)
- **Reference:** [Station files](pb:simplicial/reference/station-files), [[reference/commands/runtimes#module-build|module build]]
- **For developers:** [[develop/toolkits|Write a toolkit]], [Station modules](pb:simplicial/technical/station-modules)
