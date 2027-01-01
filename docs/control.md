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
| `hello` | – | `protocol`, `version`, `daemon` (`<boot id>:<pid>`), `pid`, `backends`, `features` (what this paperboatd keeps that an older one ignores: `readonly_paths`, `holds` ([What runs](#what-runs)), and `pbr` while its pbr service runs, then with `pbr`: `{socket, version}`, the `paperboat-pbr/0` service of [pbr/api.md](pbr/api.md)) |
| `backends` | – | `[{name, available, installed, detail, rootless, selinux, listed, vm, arch, reason, machine?}]` (`installed` and not `available`: its program is here, its daemon or machine isn't running; `listed`: false while its `ps` fails; `vm`: what it runs in, `podman machine`, `Colima` or `Docker Desktop`, `""` on the host itself; `arch`: its CPU; `reason`: why it can't run now, word for word, `""` when it can; `machine`: `{name, started_by_paperboatd, stops_when_idle}`, the machine this paperboatd, or an earlier one, started) |
| `runtimes.list` | – | `{runtimes: [manifest + backends.<name>.{usable, ready, sessions, version?}], errors, backends}` (`sessions`: whether it runs the runtime's sessions here, true everywhere since paperboat#1; `version`: what runs there when it isn't the manifest's, natively the host's interpreter's, as `<requires> --version` says it) |
| `pull` | `runtime`, `backend?` | `{runtime, backend, image}`; `pull.progress` events meanwhile |
| `machine.init` | – | `{engine, machine, made}`: makes podman's machine on a Mac when it has none (`podman machine init`, a 936 MB download), `made: false` when there is one; `machine.progress` events (`stream`, `line`) meanwhile. `paperboat runtime machine init` |
| `acquire` | `runtime`, `mode` (`station`\|`session`\|`exec`), `command?` (exec), `project?`, `readonly?`, `readonly_paths?`, `scope?`, `source?`, `work?`, `policy?`, `backend?`, `owner?`, `allow_unpinned?` | a lease |
| | `scope: "user"` (exec only, no project): the runtime's **user volume** as its deps, writable: what installs a package once for every folder (pb#257). Every lease of the runtime reads that volume at `mounts.user`. For a `[deps] shared` runtime the shared volume is the user volume: every non-read-only project lease has it read-write already, so any folder can write it | |
| | `readonly_paths` (with a project): names directly in it that the runtime can't write even in a writable project, such as an app's own folder there (Malachite's `.paperboat`). See [Who writes the project](#who-writes-the-project) | |
| | `source` (a user-scope lease only): a host folder, mounted read-only at `mounts.source` with `PAPERBOAT_SOURCE`: what the runtime's `add_path` installs a made package from (paperboat#259). It must exist; any other lease with one is refused | |
| `release` | `lease`, `stop?` | `{}`; with `stop`, a station runtime ends now instead of staying warm (when no one else holds it) |
| `ps` | – | `[lease]` |
| `stats` | `lease` | `{lease, stats: {cpu_percent, memory_bytes, pids}}` (−1 = unavailable) |
| `interrupt` | `lease` | `{delivered}`: SIGINT to the runtime process (podman/docker `kill`, or `kill(2)` natively; on the exec transport, from an `exec` in the container) |
| `runtime.cancel` | `lease` | only a holder of the lease may call it: ends what a run started in the lease's work folder and keeps the session |
| `logs` | `lease`, `tail?` | `{text}`; an ended lease keeps its last output |
| `volumes` | – | `[{runtime, project, path, exists}]`: the package volumes (`<runtime>-<major.minor>`) and the project each is for |
| `prune` | `dry_run?` | `{removed: [{path, project}], dry_run}` |
| `subscribe` | `console?` | `{}`; this connection now receives every event. With `console: true` it receives the Console's lines instead, and only those: the ones kept first, before this answer ([Console](#console)) |
| `console.say` | `run`, `from`, `kind`, `text`, `key?`, `of?`, `change?` | **not answered**; one line of a command's, kept and sent on as `console.line` ([Console](#console)) |
| `packages.status` | – | what `installed.toml` records for you: `paperboat package status --json`, run beside the daemon (below) |
| `packages.changed` | `kinds`, `added`, `removed`, `packages`, `from`, `hub?` | `{}`; the CLI's report of a transaction, sent on to every subscriber as the event of the same name |
| `packages.failed` | `package`, `why`, `command`, `from` | `{}`; the same for a refused or rolled-back one |
| `list.changed` | – | `{}`; the CLI's word that `paperboat list` has other rows now, sent on to every subscriber as the event of the same name |
| `licence.token` | `entitlement` | `{token: null}`: stubbed until paid packages are switched on (pb#262) |
| `session.hold` | `id`, `app`, `project`, `example`, `port`, `url`, `log`, `started`, `tag`, `for_window`, `windows`, `seen`, `run?` | `{}`; an app server says it runs ([What runs](#what-runs)) |
| `session.windows` | `windows` | `{}`; how many windows are on the server of this connection now |
| `session.expect` | `id` | `{ending}`: a window is coming, so the time without one starts again; `ending`: too late, its processes are being ended |
| `session.list` | – | `[session]`: what `session.hold` said, with `pid`, `windows` and `ending` |
| `station.hold` | `port`, `name`, `dir`, `package`, `sha256`, `state`, `stage`, `error`, `missing`, `port_taken`, `tag`, `own?`, `start_pid?`, `claim?` | `{}`; a station, or one that is starting, says it runs; again to change it. `claim`: who launched the start `start_pid` says so for it, and it is nothing once that start has said its own. A station keeps its entry while it runs: another process's start on its port that isn't up, or has failed, is listed beside it |
| `station.drop` | `port` | `{}` |
| `station.list` | – | `[station]`: what `station.hold` said, with `pid` |
| `shutdown` | `if_idle?` | `{}`; the daemon stops every instance and exits. With `if_idle`, refused (it keeps running) while a lease is `starting` or `running` or an `acquire` is under way; once it goes, every `acquire` is refused (the same when an upgrade replaced its binary and it exits on its own) |

When no backend can run the runtime, `acquire` and `pull` are refused with `msg` `paperboat.msg.no-backend`: one sentence
of what is missing and what to start or install, the same for every app ("julia 1.11.9 can't run here, as docker is
installed but not running and there is no podman or julia: start docker, or install podman (podman.io) or julia
1.11.9"). Each backend's own reason is in paperboatd's log.

On macOS the order is Linux's (paperboat#1; owner, 2026-12-15): sessions, stations and their `exec` leases go to
podman, then docker, then natively, the containers reached through the exec transport (runtime.md). Before a lease or a
pull, a stopped podman machine first in the order is started (`engine.starting`, then `engine.started` or
`engine.start_failed`); one with no machine yet is offered (`engine.machine_missing`, `machine.init`). Docker Desktop and
Colima are never started: the refusal says how to start them ("open Docker Desktop", "run `colima start`"), and a lease
that runs natively says why in `why_native`. A `backend` in the request, or the order `PAPERBOAT_BACKENDS` gives, is
obeyed as it is. The refusal still names what the manifest's `[native] cannot` says for that system (for omc on a Mac:
that OpenModelica has no Mac release to install, and what to do instead).

A **lease**: `id`, `runtime`, `mode`, `owner`, `backend`, `state` (`starting`, `running`, `building`
(a precompile image being built), `idle`, `exited`, `failed`), `error`, `instance`, `project`, `readonly`, `readonly_paths` (those kept read-only), `work`, `deps`, `user` (the host folder of the
runtime's user volume, which the lease reads at the manifest's `mounts.user`: where a file the runtime names under it
is on the host; `""` for a `[deps] shared` runtime, whose `deps` is it), `ipc` (the host folder mounted at
the manifest's `mounts.ipc`, `<control socket>.ipc/<lease>`, the daemon's own: short enough for a socket however long
`PAPERBOAT_HOME` is. Where a lease's socket wouldn't fit `sun_path` there (macOS, whose `$TMPDIR` alone is 49
characters), it is `/tmp/paperboat-<uid>/<hash of the socket>.ipc/<lease>`, a folder of the user's own (pb#561). The runtime
listens there on `runtime.sock`; a client reads the folder from the lease, never from the socket's path. On the exec
transport (a Mac's engines, `PAPERBOAT_RUNTIME_TRANSPORT=exec`; docs/runtime.md) the folder isn't mounted: the container
has its own `mounts.ipc`, and `runtime.sock` here is the daemon's, which relays each connection through `exec`), `digest`, `verified`
(what fixes the image: `digest`, the pinned sha256 it was pulled by; `unpinned`, allowed by the request; `native`), `isolation` (the flags in effect), `policy`, `weakened`,
`holders`, `why_native` (natively although an engine came first: why that engine couldn't, as a user can act on it;
`""` otherwise), `emulated` (`"amd64 on arm64"` when the image isn't for the engine's CPU), `checked` (the user's
folders the container checked are shared with its VM, runtime.md), `uptime_s`, `idle_s`. `digest`, `isolation` and the
runtime id are what a run record keeps. A lease whose container exits 86 failed that check: its `error` names the
folder and how to share it.

A **policy** (only ever weakens the defaults): `network`, `devices` (`["/dev/video0"]`), `gpu`,
`ipc_host`, `writable_project`.

### Who writes the project

The project is the folder the user opened. Whether a lease's runtime may write it depends on what the
lease asks for. The rest of the sandbox stays the same in every row: no network unless the policy
says so, a read-only root, and the package folders as [runtime.md](runtime.md) says.

| the lease asks for | podman, docker | native |
| --- | --- | --- |
| nothing (the default) | read-only (`:ro`) | the user's own folder: the runtime is the user's own process, with no sandbox |
| `policy.writable_project` | read-write (`:rw`); the lease's `weakened` says `writable project` | the same, read-write |
| `"readonly": true` (an example) | read-only, and refused with `writable_project` | read-only (Landlock, `sandbox-exec`) or refused |

A file the runtime writes in the project belongs to the user, never to root or to another id. Podman
runs with `--userns=keep-id`, or under its own rootless mapping for a project on FUSE, where container
root is the user. Rootful docker runs as `--user <uid>:<gid>`. Rootless docker runs as container root (`--user 0:0`, named so an image's own `USER` can't change it),
which is the user on the host: there, `--user` would be one of the user's subordinate ids. On macOS,
the podman machine keeps the user's id, and Docker Desktop's shared folders write as the user. The
native backend runs as the user.

`readonly_paths` keeps names in a writable project read-only: an app's own folder there, which the
runtime must not change. Each is a name directly in the project (`.paperboat`, not `notes/out`): the
runtime could rename a deeper one's parent, mount and all, and make a new one where it was. One that
leaves the project or goes deeper (`../x`, `/etc`, `notes/out`), has a `:` or `,`, or is a symbolic
link (a mount would follow it) is refused; one that isn't
there yet is passed over (the lease leaves it out). paperboatd checks each; it doesn't trust the app.

| backend | how |
| --- | --- |
| podman, docker | each mounted `:ro` over the `:rw` project: a write, a new file, a removal or a rename in it fails, and the folder itself can't be removed or renamed (it is a mount point). A read-only project holds them already |
| native | not kept: the runtime is the user's own process, with no sandbox. The lease's `readonly_paths` is empty and its `isolation` says `native: environment cleaned, no sandbox (readonly_paths not kept)` |

The lease's `readonly_paths` lists those kept. `readonly_paths` is new in paperboat 0.6.0; an older
paperboatd ignores the field and keeps nothing. An app that must know asks first: `hello`'s `features`
has `readonly_paths` from 0.6.0 on. It reads the lease too, which leaves out what the backend didn't keep.

Which apps ask for what. A Julix session and Articula's omc ask for `writable_project` on a folder the
user opened, so a script's `save("figure.svg", fig)` or CSV lands beside it (the owner, 2026-12-08).
A Malachite cell's session asks for it on a hub the user opened, with `readonly_paths: [".paperboat"]`:
a cell writes beside its note, never into the hub's id, settings, history bundles or kept outputs.
Both ask for `"readonly": true` on an example. A Simplicial station asks for neither on a folder: the
station reads its project and writes nothing there. It asks for `"readonly": true` on an example.
`paperboat package` asks for `writable_project` for a runtime whose `[packages] writes_project` is set,
for example Julia's `Project.toml`.

### Read-only projects (examples, pb#85)

`"readonly": true` asks for a project the runtime can read and run but never write: what an app asks
for when the folder it was opened on is an example (`PAPERBOAT_EXAMPLE`, [apps.md](apps.md)). The
daemon enforces it on every backend, and passes over a backend that can't:

| backend | how |
| --- | --- |
| podman, docker | the project is mounted `:ro` (as by default) and `--workdir` is the work folder |
| native, Linux | Landlock (Linux 5.19+): the project and everything under it can't be written; the rest of the file system is as it was, except that no new entry can be made directly in a folder above the project (a new file in `$HOME` itself). When the temporary folder holds the project, `TMPDIR` is the work folder |
| native, macOS | `sandbox-exec` with a profile that denies writes under the project |
| native, elsewhere | refused, unless podman or docker can (`paperboat.msg.no-backend`: "… can't keep a read-only folder read-only here …") |

It needs a `project` and can't go with `policy.writable_project` (both refused with an error). Writes
go to the lease's work folder, the runtime's working directory on every backend, so `open("out.csv",
"w")` works and lands in the lease's `work`. A write into the project fails, and the Julia, Python and omc
runtimes add to the error: `(the project <path> is read-only: it is an example; copy it to change it, or
write under the working directory, <work>)`. omc adds it to each line of its reply that names the project
and says it couldn't write there, inside that line's string. A station-mode instance on a read-only project is never
the one on the same folder without it (the key includes `readonly`). The lease's `isolation` says
`native: environment cleaned, project read-only (Landlock)` (or `sandbox-exec`) natively, and the
runtime gets `PAPERBOAT_READONLY=1`.

## What runs

Every app server and station holds its entry in `paperboatd`'s list by a connection of its own, for as long as it runs:
the entry goes when the process does, however it ends, and nothing is written to disk. A server does it with
`paperboat::session` (`include/paperboat/session/session.hpp`). It takes its **tag**, `PAPERBOAT_SESSION`, from what
started it, or makes one, and marks what it starts with it and with `PAPERBOAT_OWNED=<runtime dir>`. It dials again
when the connection goes, and says all of it again.

`paperboatd` alone decides when a session ends:

- **Its last window closes.** A server says how many windows are on it (`session.windows`). One opened for a window
  (`for_window`: `paperboat app open`) ends 20 seconds after the last one has gone, and one whose window never came, 5
  minutes after it started. One a person started stays; its holder is told `session.idle`. Time the computer slept does
  not count. A server counts a window that turned into another app among its windows for the settings' `keepMinutes`,
  and past them while something still runs there, so that coming back finds it.
- **Its server dies** (killed, a crash, out of memory): everything started with its tag ends.
- **`paperboatd` was gone** when a server died: 10 seconds after it starts, it ends what is marked `PAPERBOAT_OWNED`
  with a tag nobody holds. What a person started in a terminal has no such mark.

Ending is SIGTERM to the server (its process group, when it leads one) and to everything with its tag, and SIGKILL to
what still lives 10 seconds later.

## Updating an app that is open

`app update <app>`, `app install <app>` and `package install <name>` take `--reopen` (`--example <id>`: the example to
open afterwards). Every file is downloaded and checked first; then the app's windows close as their × closes them, its
sessions end, the command does its work, and each window opens again at its address, whether the new version went in or
not. With `--dry-run --json`, `ends` lists what would end and not come back.

Run inside an app's session, the command can't end that session and go on, so it hands itself to the Launcher. It asks on
the Launcher's socket (`launcher.sock`, the request lines of paperboat-control/0, beside `open`):

- `job` `{args}`: run `paperboat <args>` as one of the Launcher's jobs, outside every session, its window showing it.
- `close` `{app}`: close each window on a server of `app`, as its × does. The answer is `{closed, windows}`: the addresses
  of the windows that closed, and `closed` false when one was kept open, at which the command stops and opens the others
  again.

What closed is written in `<home>/reopen` until the windows are back. A command that is killed leaves it, and the next
`app open` (or the Launcher's `app list`) takes back or finishes what it was putting in and opens them.

## Events

`running.changed` (no fields): the list of [what runs](#what-runs) has other entries; ask for it again. A holder also
gets `session.idle` and `daemon.stopping` (`paperboatd` was asked to stop: don't start another, wait for one).

`lease.acquired` (`reused`), `lease.released`, `runtime.pulling`, `runtime.pulled`,
`precompile.started`, `precompile.done`, `precompile.failed`, `precompile.skipped` (`runtime`, `backend`, and
`lease`, `seconds` or `reason`): `paperboatd` building a runtime's precompiled image,
`runtime.pull_failed` (`error`: the engine's last line; a lease whose pull failed fails, never runs natively instead),
`runtime.started` (with `why_native` and `emulated`), `runtime.emulated` (`emulated`, `message`, once per runtime),
`packages.native_only` (`runtime`, `project`, `packages`, `message`: what the host's venv has and the container's lacks,
once), `engine.starting`, `engine.started`, `engine.start_failed` (`engine`, `machine`, `error`),
`engine.machine_missing` (`engine`, `download`, `disk`, `command`), `engine.machine_made`, `runtime.stopped` (`reason`: released, idle, exited: a
warm instance that ended, daemon stopping), `runtime.exited` (`exit_code`, `state`, `error`), `runtime.failed` (a start that failed),
`runtime.reaped`, `policy.weakened` (`what`), `backend.unlisted`
(`backend`: its `ps` failed, timed out or answered something unreadable, so its leases are left as they were, a warm one
is not reused, and nothing is reaped; once, when that starts) and `backend.listed` (`backend`: it lists again). Meanwhile
`ps` marks its leases `unlisted: true` and `backends` (and `status`) its `listed: false`. After 3 such listings in a
row, `backend.unavailable` (`backend`, `reason`): `backends` says `available: false` with the reason, and new leases go
to the next backend in order (often `native`, with no container around it; pass `backend` to an acquire that must
not) or fail saying why, until a listing works again. `runtime.interrupted` (`lease`, `cell`: the request it
ran, "" for none named, `delivered`) and `runtime.reinterrupted` (`lease`, `cell`): one sent again to a request still
running (runtime.md). `packages.changed`, `packages.failed` and `list.changed`: above and below.

### Packages (pb#258)

The daemon tells, it never installs: installing stays in the CLI, which reports each transaction
to a running daemon (never starting one) and the daemon passes it on to every subscriber, whoever
started it (the Launcher, an app, a terminal).

- **`packages.changed`** (`kinds`, `added`, `removed`, `packages`, `from`, `hub?`), after a command changed the
  record: `added` and `removed` are the add-ons (`{kind, name, version, owners}`; an update is the old
  version removed and the new one added), `kinds` every kind among them, `packages` each package
  installed, updated or removed (`{name, version, was}`: `was` is `""` for a new one, `version` is
  `""` for one removed). `hub`, after `package install --hub`: `{name, listed, state?, range?, was?,
  why?}`, what that hub's `[packages]` got (`state` `added`, `changed`, `listed` already or `own`
  folder), or with `listed` false why its hub.toml wasn't written. An app acts on the kinds it uses.
- **`packages.failed`** (`package`, `why`, `command`, `from`), when an install, update or remove was
  refused (the resolve check, a dependency, one already installed) or rolled back: nothing changed, and
  `why` is the CLI's words. Neither event carries what signs in: where a link had a user, a password, a query or a
  fragment, where a key or token stood, or a value after `password`, `token` and their like, the CLI puts `…`.
- **`list.changed`** (no fields), after a command that left `paperboat list` with other rows than those last told: an app or a
  package installed, updated or removed, an index added, removed or fetched with something new in it. A client that
  shows the rows asks for them again. An index fetched again that is the same says nothing.
- `from` is where it started: `terminal`, or what the program that ran the CLI set in
  `PAPERBOAT_FROM` (the Launcher sets `launcher`, the terminal UI `tui:<its pid>`, which clients read as a terminal; `app open` starts an app's server with its name, which the bell shows by its label).

`packages.status` is `{packages, loose, waiting, kinds}`: each package (`name`, `version`, `source`,
`commit`, `installed`, `dependencies`, `addons`; `pinned_by`, `{app, label, version}` of the app it comes
with or `null`, `yours`, and `used_by`, the installed apps that use its kinds; `label`, `description`, `license`,
`publisher` from its manifest, and `icon`, the path of its own icon in its kept copy or `null`), the loose add-ons, the add-ons waiting for their kind,
and every declared kind (`kind`, `by`, `label`, `version`). Each add-on is `paperboat addon list`'s
object plus `goes_to` (`{by, label}`: who takes its kind, by the declarer's label; `null` when none
does), and for an example `app`, the app it opens in (its `example.toml`'s). With no daemon running no app is listening, so nothing is lost: a client reads
`packages.status` when it connects.

## Console

What Paperboat does on this computer, whoever started it, for the Launcher's Console: the CLI says each command's words,
what it prints and how it ends to a paperboatd that runs (never starting one), and the daemon keeps the last of it in
memory and passes it on to who asked with `subscribe {console: true}` (`paperboat runtime events --console`). A
subscriber that didn't ask gets none of it, and nothing is written to disk. A daemon from before doesn't keep it: the
command goes on as without one.

**`console.line`** (`seq`, `at`, `run`, `from`, `kind`, `text`, `of?`, `change?`):

- `run` names one run of a command; `from` who started it, as in the events above; `at` is when the daemon got the line
  (milliseconds since 1970).
- `kind` is `cmd` (the command as typed, `app install lab`, first of its run), `out` (a line it printed), `progress`
  (one that changes: a download, with how far it is where the size is known), and at the end `ok` or `failed`. `text` is one line, 1,000 bytes at most: of `failed`,
  why; empty where the command said nothing, and where it went without a word (Ctrl C).
- A line with a `seq` the reader has takes that line's place. So a progress line stays one line.
- `of`: what the run was started with in `PAPERBOAT_RUN`, so who started it knows its own.
- `change`, on the last line of a command that changed packages or was refused: the fields of `packages.changed` or
  `packages.failed`, each of their texts 1,000 bytes at most, one of several lines with its lines.

The daemon keeps the last 500 lines, 512 KB of them at most. A command says at most 500 lines at once and then 100 a
second; what is left out is counted in a line of its own, and the newest 20 of it are said after all. It never waits for
the daemon: what the socket can't take is left out, but for 50 ms at its end.

**What is never said.** Which commands are shown and which of their arguments is in the registry, `src/cli/commands.toml`:
`console` is `no` (the command only looks: lists and states, which the windows ask for all the time), `run` (its words and
how it ended) or `output` (also what it prints), and `told` names the arguments that may be shown (`"1"`, `"2"`… by place,
`"*"` every place, a flag's name for its value). Every other argument reads `…`, and one of four characters or more does
in every line the command prints too. A test fails on a command without the two. And of every line: who signs in to a link and what follows its `?`
or `#`, keys and tokens by their form, the value after a word like `password` or `token`, and the home folder, which
reads `~`. The environment is never said. An app's own command, what a script of yours prints and an app's log are not
shown.

**What is typed in the Console** ends with the Launcher at the latest, also one that crashes, and when its window goes:
the command and what it started, but for what has a session of its own (an app's server, `paperboatd`). A station's `run`
goes on, a session of its own in Active sessions, and so does `update --install`, whose package manager isn't cut off.
`session logs` from the Launcher shows the last lines and ends.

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
signer = "^https://github.com/paperboatlab/paperboat/"   # optional: cosign keyless identity (regexp), checked in CI only
issuer = "https://token.actions.githubusercontent.com"   # the default

[entry]                            # argv per mode; exec takes the caller's command
station = ["julia", "--startup-file=no", "--threads=2", "{lib}/serve.jl", "{ipc}/runtime.sock", "station"]

[mounts]                           # defaults shown
project = "/work/project"
deps    = "/work/deps"
shared_deps = "/work/shared-deps"  # a read-only lease, read-only: the shared volume of a [deps] shared runtime, else
                                   # the folder's volume
user    = "/work/user"             # the runtime's user volume, read-only (a scope "user" lease has it as deps too); none
                                   # in a [deps] shared runtime, whose shared volume is the user volume (natively: dropped)
source  = "/work/source"           # a user-scope lease's source folder, read-only: a made package's files (paperboat#259)
work    = "/work/out"
ipc     = "/run/pb"
# only = ["project", "work"]       # optional: the host folders a lease gets, and no other (no package volumes, ipc or
                                   # lib); a station or session needs ipc. The build image's (pb#300); every one by default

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

**The build image** (`runtimes/wasm-build`, pb#300) is an exec-only runtime with `[mounts] only = ["project",
"work"]` and no native recipe. `paperboat module build <station> [--to <folder>] [--json]` is its client: one
`acquire` with `mode: "exec"`, `command: ["sh", "/opt/pb/build-module.sh"]`, a copy of the station's `main.cpp` and
`domain/` as a `readonly` `project` and a `work` folder of its own, then `station.wasm` and `station.wasm.json` copied
to `<station>/build-wasm/`, and the linked toolkits' web parts to the paperboat home's `web-parts/<name>@<version>/`
(paperboat#452). When no backend can run it (no podman or docker running) the CLI refuses, saying what to start or
install (`paperboat.msg.no-container-why`). Simplicial's `pack` and Articula's export call it; `docs/runtime.md` has the image and
what it guarantees.

Placeholders in `entry`: `{ipc}`, `{project}`, `{deps}`, `{work}`, `{lib}` (container paths; host
paths for native), `{lease}` (the instance name), `{runtime}` (native: the manifest's folder).
`<manifest folder>/lib/`, when present, is the runtime library: copied by the daemon and mounted
read-only at `mounts.lib` (default `/opt/pb`). The runtime gets `PAPERBOAT_IPC`, `PAPERBOAT_MODE`,
`PAPERBOAT_DEPS` (the project's package volume, or the runtime's shared one; a read-only lease's own), with a project `PAPERBOAT_PROJECT`, with a
source folder `PAPERBOAT_SOURCE` (natively the host folder), and with a read-only one `PAPERBOAT_READONLY=1`. With a
project it also gets `PAPERBOAT_PBR`, the lease's own socket to the pbr service, `pbr.sock` in its ipc folder, where the
lease has one ([pbr/api.md](pbr/api.md), 1).
