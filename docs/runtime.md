# paperboat-runtime/0

Between an app (the client) and a runtime process (Julia, Python, …) started by `paperboatd`. The
runtime **listens** on `$PAPERBOAT_IPC/runtime.sock` (in a container `/run/pb/runtime.sock`; on the
host, the lease's `ipc` folder); the client connects once the lease is running, retrying until the
manifest's `hello_timeout`. A runtime serves any number of connections, one after another or at once
(a warm station runtime is shared by its lease's holders).

**The exec transport** (paperboat#1). An engine in a VM (podman machine, Colima or Docker Desktop on a Mac) can't
share a socket through a mounted folder. There the container's `/run/pb` is a tmpfs of its own (mode 0700, the
runtime's user), the runtime listens in it as anywhere, and `paperboatd` listens at the lease's
`<ipc>/runtime.sock` on the host once the runtime's socket is there. Each client that connects gets one
`podman exec -i <container> perl -e <relay> /run/pb/runtime.sock` (`docker exec` on docker) with its connection
as stdin and stdout: a few lines of core Perl, which every pinned image has, copy the bytes both ways. The
container keeps `--network=none`; there is no port and no token, and who can `exec` is who can use the
engine's socket, the user. A client sees no difference but the cost: tens of milliseconds more to connect and
under a millisecond more a round trip. The daemon sets `PAPERBOAT_TRANSPORTS=uds`, so `hello` lists `uds` alone:
no shared memory crosses the VM. It is on for podman and docker on a Mac, and anywhere with
`PAPERBOAT_RUNTIME_TRANSPORT=exec` (`mount` turns it off).

**On a Mac** (paperboat#1; owner, 2026-12-15) sessions, stations and what installs their packages run in their
containers as on Linux: podman first, then docker, then natively.

- **podman's machine.** A stopped one is started before the lease (`podman machine start`, about 10 s), with the
  event `engine.starting`; if it can't start, `engine.start_failed` says why and the order goes on. paperboatd
  records that it started it in its state (`machine.json`, written before the start and completed after it, with
  the Mac's boot id and the VM's, `/proc/sys/kernel/random/boot_id`), and stops it when it exits idle, after it
  refuses new leases, only if both boot ids are still the ones it recorded (the machine wasn't started again, by the
  user or after a crash) and nothing else runs or is being built there (`podman ps -a --external`, the rootful store
  too, another paperboatd's containers included). In doubt (a boot id or a list that can't be read) it is left
  running. A record that isn't whole is removed. With no machine yet, it makes none: `engine.machine_missing` offers
  it (936 MB to download, 11 GB of disk), and `paperboat runtime machine init` makes it; sessions meanwhile pass
  podman over at once ("podman's machine is being made"). The engines are probed again before a lease: a machine
  stopped after use is started again, and Colima started as a lease advised is used by the next one.
- **Docker Desktop and Colima** are never started. A lease that runs natively because one is stopped says so in its
  `why_native` ("Colima isn't running: run `colima start`", "Docker Desktop isn't running: open Docker Desktop").
  Docker Desktop is expected to work like Colima, not tested.
- **Natively** only when no engine can run, with the reason in `why_native` ("no podman or docker is installed:
  install podman (podman.io)").
- **Python's venv** is built for one system (`[deps] per_system = ["venv"]`): a container's is kept beside its volume,
  in `<state>/deps-linux/<runtime>/<volume>/venv`, never in it (a session writes its volume), and mounted at
  `/work/deps/venv` and `/work/user/venv` over the Mac's own `venv`, which stays. One that isn't a real folder is
  refused. `runtime prune` removes it with its volume. Nothing is moved or copied. A
  session whose container lacks packages the Mac's venv has gets `packages.native_only` once, naming them and the
  command that adds them; nothing is installed.
- **The folder check.** A folder the VM doesn't share mounts empty, with no error. So the container's command starts
  with a check of each folder of the user's it mounts (the project, a source folder), chosen just before the start:
  the first entry the folder gives must be there (`test -e` or `-L`: a broken link counts; a name that isn't UTF-8 is
  passed over), its name an argument, never shell text. Only an empty folder that can be written gets a probe
  (`.paperboat-probe-<lease>`), removed once the check has run or the start failed, and by the reap if paperboatd
  died meanwhile (from `probes.txt` in the lease's folder under the state, a regular file only); an empty read-only
  one, or one paperboatd can't list, isn't checked. A failed check exits 86, and the lease fails naming the folder:
  move it under the home folder, which every engine shares, or share it (Colima's `mounts:` beside the home folder;
  `podman machine rm`, which removes the machine and its images, then `podman machine init` with the default shares
  and the folder; Docker Desktop's File sharing). An entry that went meanwhile is said as such. podman's machine
  refuses such a folder when the container is made (`statfs …: no such file or directory`): the same sentence says so.
- **Files a runtime can write** (its ipc folder, its package volume) are read by paperboatd only when they are regular
  files, and written as a new file renamed into place, never through a link or into a fifo left there.
- **Emulation** is said: an image that isn't for the engine's CPU sets the lease's `emulated` ("amd64 on arm64") and
  `runtime.emulated` once. Every pinned image has an arm64 build.

Two modes, one library per language:

- **session**: a live namespace (Malachite notebooks, Julix). Shared by every connection to the
  process, so a client that reconnects finds its variables. Never pooled, never shared between leases.
- **station**: domain objects (Simplicial blocks). Each connection has its own objects.

**OpenModelica** (`omc`) speaks the protocol in session mode only; its exec mode runs its package scripts.
`runtimes/omc/lib/serve.pl` starts omc's own interactive server (ZeroMQ, TCP on the container's loopback, so the container keeps `--network=none`) and serves the
socket like any runtime. `eval`'s `code` is one omc expression (`loadModel(Modelica)`, `simulate(M)`);
the result's `text/plain` is omc's reply as it wrote it (`true`, `"…"`, `{…}`). omc answers one call at a
time, so requests from every connection run in arrival order; it can't stop a call, so `interrupt` ends
the session. Its working directory is `/`: `cd("/work/out")` before a build. Modelica libraries are its
packages: `paperboat addon add modelica-library Modelica` (or `package add omc Modelica`, pb#257) puts a library
once into omc's user volume, and every session loads it with `loadModel`: `OPENMODELICALIBRARY` lists the
folder's own package volume (where libraries added per folder before 2026-12-06 still are), then the user's
(`/work/user`, read-only). Natively omc keeps its own path (`[native] host_env`); on a Mac,
where OpenModelica has no official build, its `[native] cannot` says so instead of what to install. Natively, omc's
`~/.openmodelica/libraries` already serves every folder. An add
records the version that is new in the list, and `addon remove` takes out only that one, so other versions there
(OMEdit's) stay; an add that put nothing new in removes nothing. A package's library from a repository's subfolder or an
archive (P9, pb#261) is a folder with its own `package.mo`: `add_path` copies it whole into the user volume as
`<Name> <version>`, and `loadModel(<Name>)` takes it in every folder's session.

**The build image** (`wasm-build`, pb#300) speaks no protocol: it has exec mode only, and one job, building a C++
station's module, `station.wasm`, the same bytes on every machine. Its image
(`ghcr.io/paperboatlab/paperboat-runtime-wasm-build`, `images/wasm-build.Containerfile`) holds wasi-sdk 34, CMake,
Ninja and the engine's WebAssembly SDK (simplicial's run core, its `scripts/build_wasm_sdk.sh`, at the commit
`images/images.toml` pins), every download checked by sha256; it has no native recipe. The SDK and compiler-rt's
WebAssembly builtins (built from LLVM at wasi-sdk 34's own commit, since the arm64 and x86_64 tarballs ship
differently compiled ones) are built once and copied into the amd64 and arm64 images; CI's `wasm-build-parity` job
builds simplicial's test station in both and fails unless the two `station.wasm` are the same bytes, and no image is
published until it passes. An exec lease runs the image's own `sh /opt/pb/build-module.sh` (the one built and parity-tested: the manifest's
`[mounts] only = ["project", "work"]` mounts no `lib`, nor any package volume or `ipc`) with the station's sources as its
read-only project and the folder to write as its `work`, the only two host folders it sees: it builds offline (`--network=none`) in the container's `/tmp` and writes only `station.wasm` and
`station.wasm.json` (the ABI, `build_image`: the image's name and version, and the sources' hash) to `/work/out`,
printing the module's sha256. `paperboat module build` is the client: it copies `main.cpp` and `domain/` (what the sources'
hash reads, never `build-wasm/`) to a folder of its own under `<home>/tmp`, never FUSE, so podman's `--userns=keep-id`
always applies and the build runs as the user, never as root; the lease reads that copy and writes beside it, and the CLI copies the two files to `<station>/build-wasm/` (a read-only project's work folder
can't be inside it). The CLI adds `build_digest` to `station.wasm.json`, the digest of the image the lease ran
(pinned), and `module toolkits --json` gives the digest a build uses now (`build_digest`): Simplicial builds a module
another image built again, so an upgrade's image (its SDK, its toolkits' web parts) reaches every module (Simplicial's
QA B2). Its manifest pins the published image by digest, which fixes its content, and names its signer (cosign keyless: `runtime-image.yml` on `main`). The signature is checked once, in CI, when the digest is pinned (`runtime-signers`, `scripts/check_runtime_signers.py`); a lease pulls by digest and a user's machine never needs cosign. CI's `wasm-build-pinned` job builds the test station (at the commit the pinned image's `io.paperboat.engine` label names) with that digest on amd64 and arm64 and requires the same bytes, and builds Simplicial main's test station with it too, so a pin older than what main's stations use (a `domain/*.c` file, simplicial#347) fails there.

**What this guarantees** (W3's "done when"): a station builds to the same `station.wasm`, the same sha256, on
Linux, macOS and Windows, with no compiler or CMake on the host. The image is Linux, amd64 or arm64: on macOS and
Windows podman (or docker) runs it in its Linux machine, the arm64 image on Apple silicon and the amd64 one on an
Intel Mac or a Windows PC, so every host runs one of the two images CI checks against each other
(`wasm-build-parity` before an image is published, `wasm-build-pinned` for the digest pinned). The host only runs
`paperboat` and podman or docker: `container_test`'s "module build: the pinned build image…" builds the test station
(`tests/data/module-station`, with its `domain/feedthrough.c` compiled as C) through `paperboat module build` with a `PATH` that holds podman and nothing to
compile with, twice, to the same bytes. Simplicial's `pack` and Articula's export build a C++ station's module with
`paperboat module build`; with no podman or docker it refuses, saying to install podman.

**Optional toolkits** (pb#392). The image carries control, optimization and opencv as WebAssembly static libraries,
with OSQP, NLopt and OpenCV's core, imgproc and imgcodecs, under `$PAPERBOAT_SDK/toolkits/<name>` (simplicial's
`build_wasm_deps.sh` and `build_wasm_toolkits.sh`, at the commits `images.toml`'s `toolkits` pins). The manifest's
`[toolkits]` lists what the pinned image carries: `<name> = { version, sources, needs }`, `sources` being the hash of
what builds the toolkit. `module build` reads the toolkits a station names (`station.toml`'s `toolkits`,
`toolkit_requirements.toml`'s `toolkits` and `required`, the descriptor's `import` and a block's `use =
"<toolkit>/…"`), keeps those the image carries, closes them over `needs`, and passes them by name
(`STATION_TOOLKITS`) to `build-module.sh`; `station.wasm.json`'s `toolkits` must say the same, or the build fails.
The module's sources hash gains a line `toolkit/<name> <version> <sources>` per toolkit, which
`paperboat module toolkits --json` gives Simplicial (`toolkits`, and `missing`: toolkits the registry knows and the
image doesn't carry, which leave the station without a module, started natively).

**Their web parts** (paperboat#452). Each toolkit's web part, the Board faces and panels its blocks bring, is bundled
beside its library at the image's build, `$PAPERBOAT_SDK/toolkits/<name>/web-dist/` (simplicial's
`bundle_web_part.sh`, the bundle `simplicial toolkit install` makes, with the image's pinned esbuild binary, no Node).
`build-module.sh` copies the web parts of the toolkits it links to `<out>/web-parts/<name>/`, and `module build` puts
each in the paperboat home as `web-parts/<name>@<version>/` (`index.js`, and `index.css` when it has styles), in place
of an earlier one of that version; `--json` lists them (`web_parts`). The module's folder holds none. Simplicial's page
server lists and serves them as it does an installed toolkit's (an installed one first, else the newest version), so a
station whose module links a toolkit shows the toolkit's own faces without the toolkit installed.

## Control plane

Frames on the socket: `[u32 little-endian length][UTF-8 JSON]`. Each side may send at any time.

```text
runtime → client, first:  {"type":"hello","protocol":"paperboat-runtime/0","mode":"session",
                           "runtime":{"name":"julia","version":"1.11.9"},"pid":7,
                           "transports":["shm","uds"],"ops":[...]}
                          (transports: those $PAPERBOAT_TRANSPORTS names when it is set, e.g. "uds")
request                   {"id":1,"op":"eval","args":{...}}
reply                     {"id":1,"ok":true,"result":...}
                          {"id":1,"ok":false,"error":{"type":"UndefVarError","message":"...","traceback":"..."}}
notification              {"type":"stream","id":1,"name":"stdout","text":"..."}
                          {"type":"display","id":1,"data":{"text/plain":"...","image/png":"<base64>"}}
                          {"type":"log","level":"warn","text":"..."}
```

Requests on one connection run in order. To stop a running cell, a client asks the daemon:
`interrupt {lease}` on paperboat-control/0 sends SIGINT to the runtime process, which works however busy
the runtime is (Julia services its sockets only between steps of the code it runs, so a message could
wait behind a busy cell; IJulia and Jupyter interrupt the same way). The `interrupt` op here is the
best-effort fallback for a client without the daemon. Either way the interrupt lands at the code's
next safepoint: Python between bytecodes (and in blocking calls), Julia when the code allocates, yields
or does I/O (Julia throws it in whatever task runs, so while a cell waits the runtime's I/O task that
gets it passes it on to the cell's; reading a request or writing a reply, the runtime defers it to its
next wait, and one that comes before the cell starts stops it as it starts). Julia drops an interrupt
that comes while it infers the code's types, so a runtime may name the request it runs: the number in
`<ipc>/cell` (written whole, removed as soon as the request's code ends). While the same number is there,
the daemon sends SIGINT again a second after the last one, for up to 30 s. Every SIGINT the daemon sends,
the first one too, goes with `<ipc>/interrupting`: `sending N` (written whole before the daemon reads `cell`),
then `sent N` once the signal is (the kill can take up to its 20 s timeout), N counting its signals. A request
writes its number to `cell` before it reads `interrupting`. If it finds an N it has not seen, it waits while
that says `sending` (up to 25 s by its own clock: the daemon's may be another machine's, as under podman
machine), then drops the signal, so an interrupt never stops the next request. On the exec transport the files are in the
container's own `/run/pb`: the daemon does the same steps there, in one `exec` (`sending N`, `cell` read, SIGINT to
the container's init, which passes it on to the runtime, `sent N`). Stopping a queue of requests
(Run All) is a client's: it interrupts each, or doesn't send the rest. An interrupt that comes before the runtime has read the
request, with no cell running, is dropped: a client interrupts a cell once it runs.
A Julia loop that does none of these cannot be interrupted (a Julia limitation, true of
its own REPL too); a client that sees no reply soon after an interrupt restarts the session (release
the lease, acquire a new one).

### Every mode

| op | args | result |
| --- | --- | --- |
| `ping` | – | `{}` |
| `interrupt` | – | `{"interrupted": bool}`; prefer the daemon's `interrupt` (above) |
| `shutdown` | – | `{}`, then the process exits |

### Session

| op | args | result |
| --- | --- | --- |
| `eval` | `code`, `cell?` (a label for tracebacks), `debug?`, `breakpoints?` (Julia; see Debugging) | `{"data": {mime: text}}` or `{"data": null}` (no value / `nothing` / `None`); output arrives as `stream` and `display` notifications |
| `complete` | `code`, `pos` (the cursor: bytes of UTF-8 before it) | `{"matches": [...], "start": n, "end": n}`; Julia also `"kinds"` and `"details"`, one of each per match: `function`, `type`, `module`, `constant`, `variable`, `keyword` or `""`, and a line about it (its docstring's first sentence, else its type; the first 300 matches) or `""` |
| `lint` | `code` | `{"problems": [{"from", "to", "severity", "message"}]}`: byte offsets; `severity` `error`, `warning` or `info`. From the language's own parser (Julia: JuliaSyntax; Python: `compile`, with its `SyntaxWarning`s). It only parses, so it answers at once, even while a cell runs; offered in both modes |
| `variables` | – | `[{"name", "type", "summary", "size"?}]`: `summary` is the value's first 120 characters as `repr` with `:limit` would print them (only those are printed); Julia lists at most the first 5000 by name |
| `reset` | – | `{}`: a fresh namespace |
| `debug` | `command`, … (Julia; see Debugging) | answered at once, never queued behind the eval it steers |

A session's namespace has `include` and `eval` (Julia: a relative `include` resolves against the including
file, else the working folder). An error's `traceback` has the user's frames only, none of the runtime's;
an interrupted eval fails at once with `InterruptException` (Julia) or `KeyboardInterrupt` (Python), message
`interrupted` and no traceback. Before each eval Python puts the package venvs on `sys.path`: the folder's own
(`$PAPERBOAT_DEPS/venv`) first, then the user's (`$PAPERBOAT_USER_VENV`, `/work/user/venv`, pb#158). So a
`package add` during a session needs no restart.

`data` always has `text/plain`; it adds `text/html`, `image/png` (base64) or `image/svg+xml` when the
value can show itself that way (Julia `showable`; Python `_repr_html_`, `_repr_png_`, `_repr_svg_`).
Python figures aren't shown yet (pb#158): when an eval's value is a matplotlib or plotly object, a cell
draws a new pyplot figure, or `display` gets one, the runtime writes a note to `stderr` saying so.

**Figures:** a value that shows itself as `application/vnd.paperboat.figure+json` (JulixPlot's `Figure`)
is sent as that and `text/plain` only, with no images: the app draws the scene itself and exports images
on demand. The JSON is `{"scene": {...}, "buffers": "<base64>"}`; the scene's large arrays are
`{"buf": true, "dtype": "f32" | "u32" | "u8", "offset", "length"}` into the decoded buffers.

A session's **project** is active (as `julia --project`), so a folder's own Project.toml (its Julia environment,
Julia's and not Paperboat's) loads with `using`, first. `paperboat package search julia <name>` and `package info
julia <package>` read Julia's General registry (cached a day under `$PAPERBOAT_HOME/cache/registries/julia`).

**Julia's package volume is shared** by every project (`[deps] shared` in its runtime.toml), as `~/.julia` is:
a package one folder installed and precompiled, the next folder that wants the same version finds, so only a
folder's first packages of their kind take time. Each project's environment (its Project.toml and Manifest.toml)
stays in its folder. An example (a read-only
folder) reads the shared volume and never writes it: what it adds goes to a volume of its own, first on its
`JULIA_DEPOT_PATH`. A read-only session of Python or OpenModelica does the same with a volume `<hash>-ro`, and reads
what its folder has installed at `/work/shared-deps`: Python looks in the session's venv, then the folder's, then the
user's, and OpenModelica's library path has the same order. A runtime of your own with a volume per folder finds the
folder's packages in a read-only session only if it looks in `/work/shared-deps` too. `paperboat runtime prune` removes the volumes each folder had before Julia's were shared, and
never the shared one: to reclaim what no project uses any more, run `import Pkg; Pkg.gc()` in a Julia session.

**Packages for every folder** (pb#257; the only packages Paperboat installs since 2026-12-06):
`paperboat addon add julia-package <name>` adds it
to `@paperboat`, a stacked environment in the shared depot (`environments/paperboat`), once. Julia's
`JULIA_LOAD_PATH` is `@:@paperboat:@v#.#:@stdlib`, so a session in any folder loads it with `using`, after the
project's own environment, which wins in its folder. Each add is first resolved (not precompiled) on a scratch copy of `@paperboat`; a conflict is refused
with Pkg's words and `@paperboat` is left as it was. An example reads it from the shared volume like the rest.
A package's Julia package from a repository's subfolder or an archive (P9, pb#261) is a folder with its own
`Project.toml` and `src/`: `add_path` copies it whole into the depot (`paperboat-made/<Name>`, its uuid kept) and
`Pkg.develop`s it into `@paperboat`, as it does a made package.

**The user volume** (pb#257) holds what is installed once for every folder. A lease acquired with
`scope = "user"` (exec, no project) has it as its deps volume, writable, for the package scripts.
- **A runtime with a volume per project (omc, Python):** the user volume is a `user` folder of its own beside the projects'
  ones. Every lease of the runtime mounts it read-only at `/work/user` (natively, the same folder, read-only in a
  read-only lease's sandbox), so only the package scripts write it.
- **A `[deps] shared` runtime (Julia):** the user volume is the shared volume itself, and every project lease that
  isn't read-only mounts that read-write. So any folder's code can change what every folder has
  (`@paperboat` too), as it could already change the shared depot's packages; only an example's (read-only) lease
  can't. Natively, a `/work/user` entry in such a runtime's `[env]` path list is dropped.
- `runtime prune` never removes it.

**Julia's runtime is precompiled** in the package volume (`compiled/` of the first depot), with a
workload that serves a session (eval, display, figures, complete, variables, lint), so a session starts
with nothing of the runtime's own to compile. The first session of a project, or the first after
paperboat updates the runtime, runs it from source and builds that image in the background, at the
lowest priority (one per volume, under Julia's pidfile lock); every session after it loads the image.

**Debugging** (Julia; Python answers `debug` with `UnknownOp`): `eval` with `debug: true` runs the cell's
top-level statements one by one, instrumented (hooks before each statement and around each function, so
code runs at full speed between stops), in a `top-level` frame. `breakpoints` is `[{"line", "enabled"?,
"condition"?}]` for the cell's label; a condition is Julia code, read in the frame. While the eval waits,
the runtime sends `{"type": "debug", "id", "event": "stopped", "reason": "breakpoint" | "step" | "pause",
"file", "line", "frames": [{"id", "name", "line"}] (innermost first), "locals": [{"name", "type",
"summary"}]}` (the `top-level` frame's locals are the session's variables), and `{"type": "debug", "id",
"event": "resumed"}` when it goes on. The `debug` op's `command`:

| command | args | result |
| --- | --- | --- |
| `continue`, `over`, `into`, `out` | – | `{"running": bool}`: go on, or step (over a call, into it, out of the frame) |
| `pause`, `stop` | – | `{"running": bool}`: stop at the next statement; end the run (its `eval` answers `{"data": null, "stopped": true}`) |
| `breakpoints` | `file`, `breakpoints` | `{}`: replaces the file's, also while it runs |
| `locals` | `frame` | `{"locals": [...]}` of a frame while paused |
| `eval` | `frame`, `code` | `{"type", "summary"}`: the code read in the frame's locals, while paused |

A busy loop checks for `pause` and `stop` every 256 statements. Functions a debug eval defines keep their
hooks, which cost a branch when no debug eval runs; a later plain eval of the same code removes them.

### Station

| op | args | result |
| --- | --- | --- |
| `load` | `path` (a file, relative to the project) | `{"types": [{"name", "definition"}]}`: every type it registered |
| `new` | `type`, `params` (object) | `{"instance": n}` |
| `call` | `instance`, `method`, `args` (array) | the method's return value |
| `drop` | `instance` | `{}` |
| `shm` | `path` (a file in the lease's ipc folder, made by the client), `capacity` (doubles per slot) | `{}`: the fast path is open |
| `bind` | `instance`, `method` | `{"handle": n}` |

A station file registers its types: Julia `PaperboatRuntime.register("gain", Gain; definition=...)`,
Python `paperboat_runtime.register("gain", Gain, definition=...)`. `new` calls the constructor with the
params as keywords; `call` calls `method(instance, args...)` (Julia) or `instance.method(*args)`
(Python). A Python station file imports the station's other modules: its folder is on `sys.path`.

While it answers a request, station code writes a line for the client with Julia
`PaperboatRuntime.log(text; level = "info")` or Python `paperboat_runtime.log(text, level="info")`:
a `{"type": "log", "level", "text"}` notification on that request's connection, before its reply
(Simplicial shows it in its Console). Outside a request (the fast path, a thread of its own) the line
goes to the runtime's stderr, as `print` always does (`paperboat runtime logs`).

## Data plane: shared memory

For hot loops (a block's `step`, a model's `derivatives`), a bound method is called through a mapped
file instead of the socket. The client creates `<ipc>/<name>.shm` of `2 × slot` bytes,
`slot = 64 + 8 × capacity` rounded up to 64, sends `shm`, then `bind`.

```text
request slot (offset 0)        reply slot (offset slot)
  0  u32 seq                     0  u32 seq   (= the request's)
  4  u32 handle                  4  u32 status (0 ok, 1 error: the message follows as a
  8  u32 n                                      {"type":"fast_error","handle","message"} frame)
 64  f64[n] inputs               8  u32 n
                                64  f64[n] outputs
```

The client writes the inputs, then `seq` (release); the runtime waits for `seq` to change from what
it was when `shm` came (0 in a new file; a call may follow `shm`'s reply at once) (a short
spin, then `FUTEX_WAIT` on the shared word), calls the method with a `Vector{Float64}` / `list[float]`
and answers in the reply slot the same way. `seq = 0xFFFFFFFF` closes the channel. Little-endian,
x86-64 and arm64. Measured: ~7 µs a call across a container with futex wake, ~1 µs spinning.

## The precompile cache: station modules

A C++ station runs as a WebAssembly module (`station.wasm`, built by `paperboat module build`, pb#300) in
Wasmtime. (Paperboat 0.4.0 builds modules and pins the station engine below; the station host that runs them, W4,
pb#301, `paperboat-station`, is from Paperboat 0.5.0, and Simplicial 0.3.0's Start runs a C++ station there.)
Compiling a module to machine code takes up to a second (the whole toolkit is 9.3 MB); loading code compiled
before takes milliseconds. So each machine keeps what it compiled, in one cache that Paperboat's station host
(`paperboat::module_host`, `include/paperboat/module_cache_wasmtime.hpp`) and JulixBase's Wasmtime (`wasmtime_jll`)
both read and write:

```text
<PAPERBOAT_HOME>/cache/modules/<wasmtime version>/<cpu>/<sha256>.cwasm
```

- `<PAPERBOAT_HOME>`: `$PAPERBOAT_HOME`, else `$XDG_DATA_HOME/paperboat`, else `~/.local/share/paperboat`
  (Windows `%LOCALAPPDATA%\paperboat`).
- `<wasmtime version>`: the embedding's Wasmtime, as it names itself (`48.0.11`): another version's code never loads.
- `<cpu>`: `<arch>-<16 hex>`. `arch` is `x86_64` or `aarch64`. The hex is the first 16 of the SHA-256 of what the
  CPU offers, as text: on Linux the `flags` (x86) or `Features` (arm64) line of the first processor in
  `/proc/cpuinfo`; on macOS and Windows the CPU's name (`machdep.cpu.brand_string`, `ProcessorNameString`: Julia's
  `Sys.cpu_info()[1].model`). Its words are sorted, each kept once and joined with one space:
  `fpu sse2 avx2` → `x86_64-bf17f8520e471888`. In Julia:
  `bytes2hex(sha256(join(sort(unique(split(text))), " ")))[1:16]`.
- `<sha256>`: the module's bytes, lowercase hex: a rebuilt module is a new file.
- `.cwasm`: a header, then what Wasmtime's `Module::serialize` writes (`wasmtime_module_serialize`, with the station
  engine's config, below), the payload.

**The station engine** (pb#301): every station module runs in one Wasmtime config, everywhere, and every writer of
the cache compiles with it (`paperboat::module_cache::station_engine()`). It differs from Wasmtime 48's default
only in what could give other bits on another CPU, and in exceptions:

| Setting | Value | C API (`wasmtime_config_…_set`) | Julia (`wasmtime_jll`) |
| --- | --- | --- | --- |
| relaxed SIMD | off | `wasm_relaxed_simd` false, `wasm_relaxed_simd_deterministic` true | the same calls through `ccall` |
| threads, shared memory | off | `wasm_threads` false, `shared_memory` false | |
| SIMD | on | `wasm_simd` true | |
| Cranelift's NaN canonicalisation | off (the default) | `cranelift_nan_canonicalization` false | |
| exceptions | on (a module throws C++ exceptions, in the new encoding) | `wasm_exceptions` true | |

A module using relaxed SIMD or threads doesn't compile. A NaN keeps the bits the CPU gave it: a host makes every NaN
it reads canonical (`paperboat/system.h`'s NaN rule), which is why canonicalisation can stay off (it costs 3–5× on
float code). An engine with another config can't load this one's `.cwasm` (Wasmtime refuses it) and recompiles over
it. Each instance's store is held to **1 GiB of linear memory** and one instance (`module_cache::limit()`,
`wasmtime_store_limiter`): past it `memory.grow` fails, as it does in a module out of memory, and the station's run
fails; paperboat-station says so in the run (below).

**The header ties the file to its name.** Wasmtime checks a `.cwasm` only against its own version, config and CPU,
never against the module it was compiled from, and its `deserialize` is unsafe on bytes it didn't write: a `.cwasm`
of module A under B's name (a file copied or renamed, a copied home) would run A's code as B, and a torn or corrupt
file would go to `deserialize` as it is. So every `.cwasm` starts with these ASCII lines, each ending in `\n`, the last one empty:

```text
paperboat-cwasm 1
wasmtime <wasmtime version>
cpu <cpu>
module <sha256 of the module>
payload <sha256 of the payload>
bytes <the payload's size in bytes, decimal>

```

The payload follows the empty line. A reader computes the key from the module's bytes, then checks the header byte
for byte against the one it would write for that key and the payload that follows: the size first (a torn file stops
there), then the payload's sha256 (a flipped bit). Only then does it hand the payload to `Module::deserialize`
(`wasmtime_module_deserialize`); any mismatch is treated as a refused file: compiled again and replaced. In Julia,
for the payload `p`: `"paperboat-cwasm 1\nwasmtime $v\ncpu $cpu\nmodule $m\npayload $(bytes2hex(sha256(p)))\nbytes $(length(p))\n\n"`.
Both hashes are checked: the module's is computed for the key anyway, and the payload's costs about 5 ms a MB
(SHA-256 at about 200 MB/s, `src/pbr/sha256.cpp` at `-O2`: 48 ms for 9.3 MB), against the second a compile takes; the
header fields alone would stop the wrong-name case but not a corrupt payload.

**The cache trusts its writers.** The header stops a file under another module's name, a torn or flipped file, and
another Wasmtime's or CPU's. It cannot stop a writer that puts a valid header around the wrong code (a writer's bug
that compiles A and keys it as B, or a file made by hand): every field comes from the key or from the payload, and
only a compile ties the code to its module, so no check of the file can tell. The writers are the user's own programs
(Paperboat's station host, JulixBase), running as the user, who could as well change the station's own files: the
cache is as trusted as they are, and no more. So a reader loads a `.cwasm` only when it and every folder from
`cache/modules` down to it are owned by the user, are not symlinks, and are writable by no one else (on Linux and
macOS; on Windows `%LOCALAPPDATA%` is the user's own). Anything else is a miss: the module is compiled, and the store
makes the folders `0700` again, or fails and the module runs uncached. (`module_host_test` pins the limit down: a
valid header around another module's code loads.)

The `<cpu>` part keeps a `.cwasm` for each machine when two share a home, so they don't recompile over each other.
Wasmtime still checks each payload against its own version, config and CPU when it loads it; when it refuses one, the
host compiles the module again and replaces the file. Rules for every writer:

- Write the header and payload to a new temp file in the same folder (`.<name>.cwasm.tmp-<random>`, opened with
  `O_CREAT | O_EXCL`, mode `0600`), `fsync` it, then rename it over the `.cwasm`. Never write a `.cwasm` in place: a
  reader would see half of it, and a crash before the `fsync` could leave a torn file under the final name.
- Folders `0700`, files `0600`. What is in them runs as machine code, so the cache is its user's alone: a reader
  refuses a `.cwasm` that isn't (above).
- Key a `.cwasm` by the bytes it was compiled from, in the same step: the header can't catch a writer that doesn't.
- Mark a `.cwasm` used when it loads by setting its modification time to now. A cache that can't be written still
  runs: the module is compiled each time instead.

`paperboat runtime prune` removes `.cwasm` files unused for 30 days, whatever their Wasmtime version (JulixBase's
may differ from Paperboat's), along with temp files a writer left a day ago and the folders this leaves empty.
`--json` lists them in `modules: [{path, bytes}]`. Deleting `cache/modules` (or any file in it) is always safe: a
missing `.cwasm` is a miss, and the module is compiled again the next time it loads. A host that keeps one module loaded for more than 30 days loses only
the cache file: its code is in its own memory, copied there by `deserialize`, and the next host to load the module
compiles it again.

## The station host: paperboat-station

`paperboat-station` (pb#301) serves a station's Station page and runs it headless from its module, as the station's
own program does from its native build: Simplicial starts it for a station with a module.

```text
paperboat-station --module <station.wasm> --descriptor <descriptor.toml> [--port N] [--run] [--duration S] [--psf <flow file>] [--var name=value] [--catalog]
```

- **The station's own command line.** After `--module` and `--descriptor`, the options and `PAPERBOAT_RUN`
  (station.toml's `[run]`) are a station program's, read by Simplicial's `core::main`, and so is `station.restart`.
- **Every number from the module.** The host links Simplicial's SDK for the protocol only (`core::Session`, `serve`):
  each answer that computes (the scene, the variables' values, analyses, a flow file's start, a run) is a call of
  station ABI 2 (`paperboat/system.h`, `pb_page_*`) into the module, which gives a run's messages, samples and polls
  back through `paperboat_host.emit`, `.records` and `.poll`. The host writes samples as the protocol's `signal`
  messages, and gives the run the keys held down, changed variables and speed at each poll.
- **Its instances.** Each connection's page has two instances of the module, each in a store of its own held to the
  station's limits: one for the page's calls (the socket's thread), one for its runs (the run's thread). The module is
  compiled once through the precompile cache with the station engine (above).
- **What WASI gives a module, exactly** (preview 1, Wasmtime's): the clocks (`clock_time_get`, `clock_res_get`, and
  `poll_oneoff` on a clock, which is how a paced run sleeps), `random_get` (the host's random bytes; Wasmtime's WASI
  always has it), and stderr, which goes to the host's stderr. Nothing else: no preopened folders (so no files), no
  environment variables, no arguments, no stdin or stdout, no sockets.
- **NaNs leave canonical.** Every number a run records (a number, each component of a vector) reaches the session as
  the canonical quiet NaN (`0x7ff8000000000000`) when it is a NaN, whatever bits the module's arithmetic gave it, so
  two CPUs record the same bits. JSON writes a NaN as `null` anyway.
- **A sample's names last the run.** A `core::Sample` holds no string of its own (simplicial#410): its node and port
  are views of names the host keeps for the whole run, and its components a pointer to its run's, so a Records sink
  may read a sample it kept until the run ends. A sink copies what it keeps past that. Its `series` numbers its
  (node, port) from 0, the same for the whole run.
- **No epoch interruption.** A run stops at its next `paperboat_host.poll` (every step, and while it waits to keep real
  time). A module that never returns to a poll (a block that loops forever) can't be stopped from the page: only ending
  `paperboat-station` stops it. The host sets no fuel or epoch deadline, so nothing slows a module down to check.
- **When a station can't run, the run says why.** A run that outgrows the 1 GiB fails with *the station ran out of
  memory: a station may use 1 GiB*; a module that traps fails with what stopped it, and the next run starts in a fresh
  instance. A module the station engine refuses (relaxed SIMD, threads), one for station ABI 1 (*build it again:
  paperboat module build*), or a station that doesn't open still gets a page: every run fails with the reason. The
  reason is the run's error log and `run.finished`'s `error`, which the Station page shows where a failed run shows.
- **Built against Simplicial's SDK at a pin.** `scripts/station_host_sdk.sh` builds Simplicial's native SDK, static,
  at `SIMPLICIAL_COMMIT`, which holds Simplicial's latest release or a release of Paperboat fails
  (`scripts/check_station_pin.sh`); `-DPAPERBOAT_SIMPLICIAL_SDK=<it>` with `-DPAPERBOAT_WASMTIME` builds the host
  (`paperboat-station`) and its tests (`paperboat_station_host_tests`: Simplicial's test station live and headless,
  `tests/station-host/hungry` past its memory, `tests/station-host/nan`'s payload NaNs canonical in the Records sink,
  a sample's names read after the call that gave them, a refused module, an ABI 1 module). CI runs them on Linux and
  macOS, and on Linux under ASan too.
- **Shipped beside `paperboat`.** The cli package (deb, rpm, the macOS pkg) installs `paperboat-station` in the same
  `bin` as `paperboat` and `paperboatd`, and what it links in with their licences under
  `share/licenses/paperboat-station`: Wasmtime (Apache-2.0 WITH LLVM-exception) and Simplicial's SDK (GPL-3.0-only) with
  SUNDIALS, Boost.Math, pocketfft and IXWebSocket. It needs nothing but the C and C++ runtimes.
