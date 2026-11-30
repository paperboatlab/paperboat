# paperboat-control/0

The API of `paperboatd`. One JSON object per line over a Unix socket
(`$PAPERBOAT_RUNTIME_DIR`, else `$XDG_RUNTIME_DIR/paperboat`, else `<tmp>/paperboat-<uid>`, then
`/control.sock`; mode 0600).

```text
request   {"id": 1, "op": "acquire", "args": {...}}
response  {"id": 1, "ok": true, "result": {...}}   |   {"id": 1, "ok": false, "error": "message"}
event     {"event": "runtime.started", ...}         (after "subscribe"; pull progress always)
```

A lease belongs to the connection that acquired it: closing the connection releases it.

## Operations

| op | args | result |
| --- | --- | --- |
| `hello` | – | `protocol`, `version`, `daemon` (`<boot id>:<pid>`), `pid`, `backends` |
| `backends` | – | `[{name, available, detail, rootless, selinux, listed}]` (`listed`: false while its `ps` fails) |
| `runtimes.list` | – | `{runtimes: [manifest + backends.<name>.{usable, ready}], errors, backends}` |
| `pull` | `runtime`, `backend?` | `{runtime, backend, image}`; `pull.progress` events meanwhile |
| `acquire` | `runtime`, `mode` (`station`\|`session`\|`exec`), `command?` (exec), `project?`, `readonly?`, `work?`, `policy?`, `backend?`, `owner?`, `allow_unpinned?`, `allow_unverified?` | a lease |
| `release` | `lease`, `stop?` | `{}`; with `stop`, a station runtime ends now instead of staying warm (when no one else holds it) |
| `ps` | – | `[lease]` |
| `stats` | `lease` | `{lease, stats: {cpu_percent, memory_bytes, pids}}` (−1 = unavailable) |
| `interrupt` | `lease` | `{delivered}`: SIGINT to the runtime process (podman/docker `kill`, or `kill(2)` natively) |
| `logs` | `lease`, `tail?` | `{text}`; an ended lease keeps its last output |
| `volumes` | – | `[{runtime, project, path, exists}]`: the package volumes (`<runtime>-<major.minor>`) and the project each is for |
| `prune` | `dry_run?` | `{removed: [{path, project}], dry_run}` |
| `subscribe` | – | `{}`; this connection now receives every event |
| `shutdown` | – | `{}`; the daemon stops every instance and exits |

A **lease**: `id`, `runtime`, `mode`, `owner`, `backend`, `state` (`starting`, `running`, `idle`,
`exited`, `failed`), `error`, `instance`, `project`, `readonly`, `work`, `deps`, `ipc` (the host folder mounted at
the manifest's `mounts.ipc`, `<control socket>.ipc/<lease>`, the daemon's own: short enough for a socket however long
`PAPERBOAT_HOME` is; the runtime listens there on `runtime.sock`), `digest`, `verified`
(`signature`, `unsigned`, `skipped`, `native`), `isolation` (the flags in effect), `policy`, `weakened`,
`holders`, `uptime_s`, `idle_s`. `digest`, `isolation` and the runtime id are what a run record keeps.

A **policy** (only ever weakens the defaults): `network`, `devices` (`["/dev/video0"]`), `gpu`,
`ipc_host`, `writable_project`.

### Read-only projects (examples, pb#85)

`"readonly": true` asks for a project the runtime can read and run but never write: what an app asks
for when the folder it was opened on is an example (`PAPERBOAT_EXAMPLE`, [apps.md](apps.md)). The
daemon enforces it on every backend, and passes over a backend that can't:

| backend | how |
| --- | --- |
| podman, docker | the project is mounted `:ro` (as by default) and `--workdir` is the work folder |
| native, Linux | Landlock (Linux 5.19+): the project and everything under it can't be written; the rest of the file system is as it was, except that no new entry can be made directly in a folder above the project (a new file in `$HOME` itself). When the temporary folder holds the project, `TMPDIR` is the work folder |
| native, macOS | `sandbox-exec` with a profile that denies writes under the project |
| native, elsewhere | refused: `no backend can run …: native: cannot keep a read-only project read-only here (…); podman or docker can` |

It needs a `project` and can't go with `policy.writable_project` (both refused with an error). Writes
go to the lease's work folder, the runtime's working directory on every backend, so `open("out.csv",
"w")` works and lands in the lease's `work`. A write into the project fails, and the Julia, Python and omc
runtimes add to the error: `(the project <path> is read-only: it is an example; copy it to change it, or
write under the working directory, <work>)`. omc adds it to each line of its reply that names the project
and says it couldn't write there, inside that line's string. A station-mode instance on a read-only project is never
the one on the same folder without it (the key includes `readonly`). The lease's `isolation` says
`native: environment cleaned, project read-only (Landlock)` (or `sandbox-exec`) natively, and the
runtime gets `PAPERBOAT_READONLY=1`.

## Events

`lease.acquired` (`reused`), `lease.released`, `runtime.pulling`, `runtime.pulled`,
`runtime.pull_failed`, `runtime.started`, `runtime.stopped` (`reason`: released, idle, exited: a
warm instance that ended, daemon stopping), `runtime.exited` (`exit_code`, `state`, `error`), `runtime.failed` (a start that failed),
`runtime.reaped`, `runtime.verified`, `runtime.unverified` (`reason`), `policy.weakened` (`what`), `backend.unlisted`
(`backend`: its `ps` failed, timed out or answered something unreadable, so its leases are left as they were, a warm one
is not reused, and nothing is reaped; once, when that starts) and `backend.listed` (`backend`: it lists again). Meanwhile
`ps` marks its leases `unlisted: true` and `backends` (and `status`) its `listed: false`. After 3 such listings in a
row, `backend.unavailable` (`backend`, `reason`): `backends` says `available: false` with the reason, and new leases go
to the next backend in order (often `native`, with no container around it; pass `backend` to an acquire that must
not) or fail saying why, until a listing works again. `runtime.interrupted` (`lease`, `cell`: the request it
ran, "" for none named, `delivered`) and `runtime.reinterrupted` (`lease`, `cell`): one sent again to a request still
running (runtime.md).

## Runtime manifests

`runtime.toml` (or `<name>.runtime.toml`) in a catalog folder: the shipped `share/paperboat/runtimes`,
`$PAPERBOAT_HOME/runtimes`, `$PAPERBOAT_RUNTIMES_PATH`, and `paperboatd --runtimes DIR`. One with
`enabled = false` is skipped: it stays in the tree, but nothing offers or starts it.

```toml
name     = "julia"                 # lowercase, digits, '-'
version  = "1.11.9"
protocol = "paperboat-runtime/0"
modes    = ["station", "session", "exec"]

[image]
ref    = "ghcr.io/paperboatlab/paperboat-runtime-julia:1.11.6-r1"
digest = "sha256:…"                # the multi-arch index; what runs
arch   = ["amd64", "arm64"]
signer = "^https://github.com/paperboatlab/paperboat/"   # optional: cosign keyless identity (regexp)
issuer = "https://token.actions.githubusercontent.com"   # the default

[entry]                            # argv per mode; exec takes the caller's command
station = ["julia", "--startup-file=no", "--threads=2", "{lib}/serve.jl", "{ipc}/runtime.sock", "station"]

[mounts]                           # defaults shown
project = "/work/project"
deps    = "/work/deps"
shared_deps = "/work/shared-deps"  # a read-only lease of a [deps] shared runtime: the shared volume, read-only
work    = "/work/out"
ipc     = "/run/pb"

[env]
JULIA_DEPOT_PATH = "/work/deps:/work/shared-deps:"  # natively, a lease without the second loses that entry

[deps]                             # optional: one package volume for every project (a Julia depot), not one each;
shared = true                      # a read-only lease gets its own first, the shared one read-only at mounts.shared_deps

[limits]
memory = "4g"
cpus   = 2
pids   = 512

[capabilities]
transports    = ["shm", "uds", "stdio"]
granularities = ["step", "segment", "subgraph", "block"]

[native]                           # the native backend's recipe
requires = "julia"
entry.station = ["julia", "--startup-file=no", "--threads=2", "{lib}/serve.jl", "{ipc}/runtime.sock", "station"]

[healthcheck]
hello_timeout = "60s"
```

Placeholders in `entry`: `{ipc}`, `{project}`, `{deps}`, `{work}`, `{lib}` (container paths; host
paths for native), `{lease}` (the instance name), `{runtime}` (native: the manifest's folder).
`<manifest folder>/lib/`, when present, is the runtime library: copied by the daemon and mounted
read-only at `mounts.lib` (default `/opt/pb`). The runtime gets `PAPERBOAT_IPC`, `PAPERBOAT_MODE`,
`PAPERBOAT_DEPS` (the project's package volume, or the runtime's shared one; a read-only lease's own), with a project `PAPERBOAT_PROJECT`, and with a
read-only one `PAPERBOAT_READONLY=1`.
