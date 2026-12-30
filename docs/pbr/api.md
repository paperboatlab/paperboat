# The pbr API, `paperboat-pbr/0`

The one entry point every Paperboat app, today's and future ones, reaches `.pbr` files through: a service in
paperboatd that owns every `.pbr` on disk. It reads, writes, edits, compares, converts, finds and watches them,
and every library and the kit's client is held to the same fixtures ([conformance/api/](conformance/README.md)).
Approved by the owner on 2026-12-14 (paperboat#500, milestone 1.0.0; this spec is stage 12, paperboat#585). The
file formats are [container.md](container.md) (1.1) and the kinds' specs ([results.md](results.md)); each kind's
rules as data are the [kinds registry](kinds/). MUST and SHOULD are used as in the container's spec.

- **One service owns every `.pbr`.** No app reads or writes one on its own (owner). It speaks HTTP/1.1 on a Unix
  socket beside the control socket, never a TCP port.
- **A page reaches it only through its own app server**, by the kit's relay: same origin, the folder or hub pinned
  by the server. A runtime in a container reaches it by a socket in its lease's folder, limited to the lease's
  project and rights. The CLI reaches it as `paperboat pbr …`, or works alone through the library when
  paperboatd isn't running.
- **The libraries call the service when paperboatd runs and work alone otherwise** (C++, Julia, Python, and the
  kit's TypeScript for Node tools). Both ways write the same bytes, held to the same fixtures.
- **Every change leaves a mark** in the file (container.md 2.8): the service is the one place an app can't skip it.
- **It works the same on the 1.0.0 server install:** a browser on another computer reaches it only through the
  signed-in front and an app server's relay; exports are downloads, imports are uploads.

## 1. Transport

| | |
| --- | --- |
| Socket | `<runtime dir>/pbr.sock`, mode 0600, beside paperboatd's control socket. A lease's own socket is `<ipc>/pbr.sock`, named in `PAPERBOAT_PBR` (`/run/pb/pbr.sock` inside a container) |
| Protocol | HTTP/1.1, keep-alive, chunked answers; every route is under `/pbr/0/`. A change of the protocol that breaks a caller is `paperboat-pbr/1` on `/pbr/1/` |
| Bodies | JSON (`application/json`, UTF-8) unless a route says CSV, columns frames (2) or raw bytes |
| Streaming | Every data route streams (a 300 MB file keeps the service's memory flat). `part` answers `Range`. Server-Sent Events for `events` |
| Hash trailer | `part` and `export` send a `Paperboat-Hash: sha256:…` trailer, the hash of the bytes sent, checked as they streamed |
| Writes | A `POST`, `PUT`, `PATCH` or `DELETE` MUST carry `Paperboat-Pbr: 0`, so a form or a link from another site can't trigger one; its body is JSON, CSV or columns, and an import's the file's own bytes |
| Downloads | Go out as `Content-Disposition: attachment` with `X-Content-Type-Options: nosniff` |

paperboatd starts the service (a helper process it starts, watches and stops with itself), lists it in
`paperboat-control/0`'s `hello` (`features` has `pbr`, and `pbr: { socket, version }`), and counts an open pbr
connection or an unfinished write as a client for its idle exit.

A lease with a project has a socket of its own from before its runtime starts until it ends; it stays the same one when
the service is started again. There is none, and no `PAPERBOAT_PBR`, without a project, for a container in a VM (a Mac,
Windows), and where the lease has less than the user's rights and the system can't hold the service to them (6): the
runtime's library then works alone, with the runtime's own rights. A socket that answers 503 is the same to a library.

### 1.1 Who reaches it, and with what root

| Caller | Path to the service | Root it may use |
| --- | --- | --- |
| A page (any app, any computer) | the app server's `/__paperboat/pbr/…`, relayed to `pbr.sock` by `pbrRelay` (Node, the kit) or `paperboat::pbr::Relay` (C++) | the folder or hub the server has open, read-only when it is an example; never another |
| An app server (Simplicial's engine, Articula's server) | `pbr.sock` with `paperboat::pbr::Client`, a run with `paperboat::pbr::ServiceWriter`, which has the library's writer's calls | the roots it registers, and its own run spool |
| A Julia or Python session (container or native) | `PAPERBOAT_PBR`, the lease's socket | the lease's project with the lease's rights (`readonly`, `writable_project`, `readonly_paths`), and its `work` folder |
| The CLI, `paperboat pbr …` | `pbr.sock` when paperboatd runs; else the library alone | the current folder |
| A browser on another computer | the server install's front (HTTPS, sign-in) → the app server's relay → `pbr.sock` | as a page |

### 1.2 Roots, paths and rights

Every file is a `path` inside a **root**. The `path` is relative, `/` between names, and follows container.md 1.2;
it is opened beneath its root, never through a link, never a hidden name (but the service's own
`.<name>.writing/`).

- A trusted caller registers a root once: `POST roots` `{ "dir": "/home/me/hub", "write": true, "readonly_paths":
  [".paperboat"] }` answers `{ "root": "r1" }`; `GET roots` lists them, `DELETE roots/{id}` drops one. It then
  passes `root=r1` to each route. A relay fixes the root for every request that comes through it, ignores `root` and
  refuses `roots` (403).
- A lease's socket has two roots, `project` (the one meant when a request names none) and `work`, and its `hello` lists
  them: `"roots": [{ "root": "project", "dir": "/work/project", "write": true, "readonly_paths": [".paperboat"] }, …]`,
  each `dir` as the runtime has it. Any other `root`, `roots` and a `spool` are 403 there. A write is its lease's: no
  other caller feeds or finishes it, and one that is unfinished when the lease ends is left as a stopped one. A lease
  has 32 connections and 64 unfinished writes at once, 64 MiB in one body (an import of a larger file names it with
  `from`) and 128 MiB in all that are being answered (413 `limit`). `X-Paperboat-Person-Name` is not heard on it.
- Two roots are the service's own: `spool:<app>` (each app's kept runs, `<home>/cache/pbr/spool/<app>/`, never
  synced) and, on the server install, `upload:<session>` (files from the browser's computer, until imported).
- A root without `write`, an example's root and a read-only lease are read-only (403 on every write);
  `readonly_paths` are never written; a lease's socket gives exactly the lease's rights.

### 1.3 Values

- A double is a JSON number; a non-finite one is the string `"NaN"`, `"Inf"` or `"-Inf"`. An `i64` is a JSON
  number when it is within ±2^53, else a string of its digits. A `bool` is `true` or `false`; text is a string;
  a missing cell is `null`. A time is RFC 3339 with `Z`.
- **A list of ids** in a query (`columns=`, `signals=`) has commas between them, each id percent-encoded by itself,
  at least its `%` as `%25` and its `,` as `%2C`, so an id with neither is written as it is. The list is then a query
  value like any other, encoded again on the wire. The service splits it at the commas and decodes each id after that;
  a `%` without two hex digits is 422 `invalid`. `x(1,2)`, `a,b` and `50%` are asked for as `x(1%2C2),a%2Cb,50%25`.
- A manifest as JSON (`manifest`) turns each TOML date and time into its RFC 3339 string and keeps every key,
  the unknown ones too; the exact text is `as=toml`.
- **CSV** answers are the parts' own canonical text (container.md 3), `Content-Type: text/csv`.
- **Columns frames** (`Content-Type: application/vnd.paperboat.columns`) carry doubles bit for bit. A frame is
  one JSON line, then the column data:

  ```
  {"columns":[{"id":"t","type":"f64"},{"id":"x","type":"f64","missing":true}],"rows":3}\n
  t: 3 × 8 bytes, little-endian IEEE 754        x: 3 × 8 bytes        x's mask: ceil(3/8) bytes
  ```

  Each column follows in the order the header lists: `f64` and `i64` as 8 little-endian bytes a row, `bool` as one
  byte (0 or 1). A column with `"missing": true` has, after its values, a mask of `ceil(rows / 8)` bytes, bit
  `i % 8` of byte `i / 8` set when row `i` is missing (its value slot holds zero bytes). A `text` column is never in
  a frame (ask for CSV). The JSON line is compact, keys in the order shown. A long answer is a sequence of frames
  of at most 65 536 rows and about `frame_bytes` (8 MiB) of values, whichever is fewer rows, so a table of thousands
  of columns is as light to serve as a thin one and a reader draws before the end; a frame of 0 rows ends none, the end
  is the end of the body. `thin` adds `"for": "<column id>"` to each frame's header.

### 1.4 Errors

`{ "error": { "code": "…", "message": "…", "part": "tables/main.csv" } }` (`part` when one is to blame), the
libraries' reason codes and the status that fits:

| `code` | Status | Means |
| --- | --- | --- |
| `path` | 400 | a path or name that breaks container.md 1.2, or outside the root |
| `refused` | 403 | read-only root or `readonly_paths`; a file or a folder that is read-only on the disk (`<path>: this folder is read-only`); a route the caller's socket may not use; a missing `Paperboat-Pbr` |
| `missing` | 404 | no such file, part, table, signal, edit, write or root |
| `conflict` | 409 | the file is being written; an undo that is not allowed (container.md 2.8) |
| `exists` | 409 | a file is there, and the request says not to write over one (`subset`'s `over: false`) |
| `hash` | 412 | `If-Match` doesn't name the manifest's hash: the file changed since it was read; a part whose hash doesn't match is `hash` with 422 |
| `limit` | 413 | over a limit (`GET limits`) |
| `version` | 422 | a newer container major; a kind route on a file of an unknown kind or a newer kind major (the message names the app that wrote it) |
| `invalid` | 422 | a body that doesn't fit the route; an op that can't apply (a row that isn't there); a file a reader must refuse (container.md 1.2, 1.5) |
| `io` | 500 | what the disk said, of the path that was asked for: `<path>: the disk is full` |

## 2. The routes

Every route is under `/pbr/0/`. `path` is a file's path; `root` is only for the user's own socket. A file may be in
either form (container.md 1.1); both read the same, and a `writing` folder reads up to its last whole line. An
unknown kind or a newer kind major opens as a container only: every route of 2.1 works, a kind's route (`results/…`)
answers 422 `version`.

### 2.1 Open and inspect

| Route | Answers |
| --- | --- |
| `GET hello` | `{ protocol: "paperboat-pbr/0", version, container: { reads: "1.1", writes: "1.1" }, kinds: [{ kind, kind_version, label, served }], features, limits }`: `served` is true for the kinds with routes (results only in 1.0). `features` names what an earlier service may not serve, `difference` (`results/difference`), `export` and `import` (`dir=` and `name=` among them), `runs` (what 2.3 says of kept runs but their number): a client offers none of these where the name, or the key, is missing |
| `GET head?path=` | `{ path, form: "zip"\|"folder", kind, label, icon, title, state?: "complete"\|"writing"\|"stopped", created, version, kind_version, origin: { app, app_version, saved }, opens, edited, edits: { marks, data }, etag, bytes }`; reads only the first zip entry. `state` is missing when another computer writes the file and nobody here can tell whether it still does (container.md 1.6); `opens` is the app it opens in (the kind's `opens`), `edits.data` counts the `data` and `subset` marks, `edited` is container.md 2.8's rule |
| `POST heads` | `{ paths: […] }` → `{ heads: [head or { path, error }] }`, for Files' listings and the Launcher |
| `GET manifest?path=&as=` | the manifest as JSON, or with `as=toml` its exact text. `ETag: "sha256:…"` is the hash of `manifest.toml`'s bytes, which edits take as `If-Match` |
| `GET parts?path=` | `{ parts: [{ path, type, role, bytes, sha256, listed, hash }] }` for every part but the manifest; `hash` is `ok`, `wrong` or `unchecked` (not listed, or a `writing` file) |
| `GET check?path=` | the full check against the spec and the kind's schema: `{ ok, problems: [{ level: "error"\|"warning"\|"note", code, part?, message }] }`. `code` is a reason code (1.4) or `schema`, `not-listed`, `unknown` (a note: made by a newer…, counted), `edited` (a note: the file has data marks); `ok` is no error. The same as `paperboat pbr check` |
| `GET state?path=` | `{ state?, stale: "current"\|"stale"\|"missing"\|"none", source: { path, role }, edited, newer: { fields } }`: `stale` is container.md 2.3's rule, computed where the source is (`none`: no primary source); `newer.fields` the count of the "made by a newer…" line. `state` is as `head` has it, and missing where it is there |

### 2.2 Get data (results)

| Route | Answers |
| --- | --- |
| `GET part?path=&part=` | a part's bytes as in the folder form, streamed, with `Range` (one range; several get the whole part), its hash checked as it streams (`Paperboat-Hash` trailer) |
| `GET results/signals?path=` | `{ tables: [{ id, kind, unit, rows, first, last }], signals: [{ id, name, unit, display_unit, path, description, type, shape, columns, interpolation, table }] }`: `first` and `last` are the table's first and last `t` (`null` for no rows), `columns` the signal's column ids (element columns of a vector or matrix, in order) |
| `GET results/rows?path=&table=&columns=&from=&to=&rows=&as=` | the exact rows of a table, `t` always first, then `columns` (a list of ids, 1.3; default all): `from`/`to` an inclusive time range, or `rows=a-b` the rows `a` up to `b` (0-based); `as=columns` (default) or `csv` |
| `GET results/thin?path=&table=&columns=&from=&to=&buckets=` | for the screen: the range (default the whole table) is cut into `buckets` (at most 8 192) equal intervals of `t`, each `from + k·w ≤ t < from + (k+1)·w`, the last one closed. For each column, each bucket's first, lowest, highest and last non-missing sample, in row order, none twice, as columns frames with `t` and the column (`"for"`); the data itself is never thinned. Where cells are missing between two of these samples, one with no value (the frame's mask) stands between them, at the `t` of the first missing cell, so a line drawn of them breaks there, also when the gap is shorter than a bucket. `buckets` is required; `from` and `to` are the table's first and last `t` when not given. A NaN can be a bucket's first or last sample, never its lowest or highest; a text column is not thinned; a column with nothing in the range answers one frame of 0 rows |
| `GET results/at?path=&t=&columns=&side=` | `{ t, values: { <column id>: value } }`: each column's value at `t` (`columns` a list of ids, 1.3) by its signal's interpolation (`linear`, `hold`; `none` only on a sample); `null` outside the table's `t`; at an event's two rows `side=left` or `right` (default) |
| `GET results/records?path=&part=&offset=&limit=` | `{ part, rows: [object], next }` for `events.csv`, `parameters.csv` or `log.csv`: each row an object by column (`t` a number, the rest as the file's cells, missing `null`); `next` the offset of the next page or `null` |
| `GET sources?path=` | `{ sources: [{ path, role, sha256, bytes, copied, state: "current"\|"stale"\|"missing" }] }`: each `[[source]]`, `copied` the path of its copy or `null` (read it with `part`) |

Views, the title, the solver and the run come with `manifest`.

### 2.3 Create and write

| Route | Does |
| --- | --- |
| `POST write` | starts a file: `{ kind, manifest, path \| name + dir, auto, spool, keep, group }`. `manifest` is what the caller gives (container.md and the kind's spec: no `format`, `kind`, versions, `state`, `[[part]]`); `name` makes the kit's naming rule, `<name> YYYY-MM-DD HH-MM.pbr` in local time, ` (2)` after the stem when taken (owner's answer, 2026-12-14), under `runs/` unless `dir` says; `auto` sets `origin.saved = "auto"`, and a caller saving on the user's behalf gives `origin.saved = "user"` in `manifest` (the service adds no `saved` of its own); `spool: "<app>"` writes to that app's kept runs instead of a root (`root` is then not given). Answers `{ id, path, root }`; the file is the folder form `.<name>.writing/` (container.md 1.6) |
| `PUT write/{id}/part?part=&type=&role=` | a whole part, its bytes the body, with secrets removed (4.2) |
| `POST write/{id}/append?part=` | whole lines appended to a text part, with secrets removed (4.2) |
| `POST write/{id}/source?from=&role=` | the service copies a file from the root itself: its hash, size, media type and the kind's `copy_limit`; a page never uploads a source |
| `POST write/{id}/source?path=&copied=&role=` | the same of a source that is not in the root, as a kept run's never is: the body is its bytes, `path` what the file calls it, `copied` where its copy goes (`sources/<path>` when not said) |
| `POST write/{id}/results/table` | `{ table: { id, kind, unit, dt }, signals: [the `[[results.signal]]` entries], columns }` (`columns`: `t`, then the signals' columns in the order the table is to have them, when it isn't the signals'); then `POST write/{id}/results/rows?table=` with columns frames or CSV rows (no header), appended and flushed. The service spells every number: one speller for every live writer. `results/table` takes `manifest` too, what the run knows by then that it did not at its start (its seeds, a file it read), as `finish` does, so that a run that stops has it |
| `POST write/{id}/results/events`, `POST write/{id}/results/parameters`, `POST write/{id}/results/log` | `{ rows: [object] }`, as `records` gives them; the log is kept as container.md 4.5 says, with secrets removed (4.2) |
| `POST write/{id}/finish` | `{ manifest }` the last changes (the run's status and times, views, title); then every hash, the canonical manifest, the zip, one rename; then the retention rule. Answers the head |
| `DELETE write/{id}` | stops without a file. A write nobody feeds for 10 minutes, or whose writer died, is left as the spec's crashed folder: readable, shown `stopped`. The 10 minutes count from the last request on `write/{id}`, an empty batch included (`{"rows":[]}`, or no CSV rows), and `POST write/{id}` alone, which changes nothing: a writer whose run makes nothing through a long step sends it in time; the time the computer sleeps does not count. A session's write, by its lease's socket (1.1), has no such limit: it is left so when the lease ends |

A write and its id belong to the root it was started in.

- `POST write` requires `manifest.origin.app`. In a `name`, what a path may not hold becomes `-`. A file already at
  `path` stays as it is until `finish` replaces it; a path being written, or holding a stopped write, answers 409.
- The service writes the manifest, `tables/`, `events.csv`, `parameters.csv`, `log.csv`, `edits/` and
  `signatures/` itself: `part` and `append` refuse them, and a binary part (422). What `part` puts under `sources/`
  is a source, checked for keys as one; `append` refuses it.
- `source` answers `{ path, sha256, bytes, copied }`, `results/table` `{ table, columns }` (the columns `rows`
  takes, in order) and `results/rows` `{ table, rows }`, the rows written so far. A batch of rows is written whole or
  not at all; a columns frame holds every column of its table.
- In `finish`'s `manifest`, tables are merged key by key, a `[[source]]` entry joins the one of its `path` (not one
  with another `sha256`: a file read twice and changed between is two sources), in the order given, and everything else
  is replaced. Its `results.table` and `results.signal`, when given, are every one that was declared,
  in the order the file is to have them and with their last keys (a unit, a name), and may name more that got no
  rows; a table's `kind` and a signal's `table`, `type` and `shape` stay as they were declared (422 `invalid`).

**The file for each run and the last 20.** After an `auto` file finishes, the service deletes the oldest `auto`
files of the same app and primary source in that folder past the kind's `retention` (20 for results, owner's answer).
A file with `saved = "user"`, or no `saved`, is never deleted; the one just finished is not either. Nor is a file
that carries an edit mark ([container.md](container.md) 2.8), a quiet one too: a person who gave a run a title, saved
a view in it or corrected a value has put work in it. It is passed over and is not counted among the 20. The spool's
kept runs, below, go by their number alone.

**Kept runs:** each app's last runs live in its spool, the root `spool:<app>` (`<app>` of `a-z 0-9 - _`), the folder
`<home>/cache/pbr/spool/<app>/`. A write there takes `keep`, how many runs the app keeps (1 to 1000), and a run has a
name, no `dir`. Starting a run and finishing one delete all but the newest `keep`, a stopped run among them, one being
written never. A finished run stays in the folder form, so it is there at once, however large. Every route takes
`root=spool:<app>`; *Save results…* is a `subset` from the spool into a root (2.4), with
`source: { spool: "<app>", run: "<its path>" }`.

- **Groups.** `group`, any text an app gives (a model's name), counts its runs by themselves: `keep` is then of that
  group, whose runs are in a folder of their own in the spool, named by a hash of the text. The answer's `path` has it.
- **`DELETE runs?path=`** removes one run, `?group=` a group's (an empty one: those of no group), and neither all of the
  app's; it answers `{ removed: [paths] }`. One being written stays (409 `conflict` when it is the one named). No route
  deletes a file of a folder, which is a person's.
- **A run in use stays.** A program of this user holds a kept run with a shared `flock` on its folder, `.<name>.writing/`
  from its start or `<name>` after, for as long as it shows it. The number of runs passes a held one over and does not
  count it; it goes when it is let go and the next run comes. `DELETE runs` asks nobody.
- **A share's runs are its own:** the server of a shared hub has a spool of another name, `<app>-<the share's name>`, so
  its guests reach none of the host's. A guest has a run's name from the app: the relay lets them read that run and save
  it, and neither lists the runs, nor changes or removes one (`Relay::Options::runs_by_name`). `paperboat share` removes
  them when it ends.

### 2.4 Edit

Every route here changes a saved file and leaves a mark (container.md 2.8, 5.7). `PATCH`, `edit`, `subset`'s
target and `undo` take `If-Match: "<etag>"`, the manifest's hash as `manifest` gave it: a file changed since it was
read answers 412 `hash`, one being written 409 `conflict`. The caller names itself in every body:
`app` (required) and `app_version`; the service adds `at`, `via` and `by` (the computer's user and host name,
`user@host`; for a guest of a shared hub, below, the guest's name at this host) and, later, `account`. Every answer
carries the new `ETag`.

In a shared hub the guest, not the host, is the person. A server that relays a guest's request sends the name the guest
signed in with as `X-Paperboat-Person-Name`, percent-encoded UTF-8, only for a request it knows came through the share
gateway, and never one the page sent. The service marks `by` as `name@host`, the name without control and hidden
characters and 60 characters at most; a header with nothing usable is as none.

A key that a body or an op does not take answers 422 `invalid`: a mistyped one would otherwise change nothing,
silently. Changes to one file made through the service are made one after another, each to what the last one left.
A file a stopped write left answers 409 `conflict` too. A file that its owner made read-only is not changed, nor
written over by any route: 403 `refused`. A `PATCH` or an `edit` that changes nothing answers
`{ edit: 0, mark: null }`. `subset` writes over a file at `to.path` as a save does, never over its source; with
`to.over: false` only where nothing is, else 409 `exists` and the file there as it was, so a page can ask before it
replaces one. A `to.name` is made a file name as a write's is.

| Route | Does |
| --- | --- |
| `PATCH file?path=` | `{ app, app_version, title, description, views, extensions: { <app>: {…} }, note }`: any of them; `views` and an `extensions` entry replace what was, an empty title or description removes it. A `meta` mark; a change that changes nothing writes nothing. Answers `{ edit: n, mark }` |
| `POST edit?path=` | data edits in one step: `{ app, app_version, note, summary, ops }`; the ops are in results.md ("Edits"): `set`, `clear`, `delete_rows`, `add_signal`, `remove_signal`, `set_signal`, `set_parameter`, `put_part`, `remove_part`. All or none: one rewrite, every part and key it doesn't touch kept byte for byte (container.md 5.1), one mark, the file replaced in one rename. Answers `{ edit: n, mark }`; 422 `invalid` for an op that can't apply, and nothing is written |
| `POST subset` | `{ app, app_version, note, source: { path } \| { spool, run }, to: { path, over } \| { name, dir }, signals, range: [from, to], parameters, drop_parameters, saved }`: a new file from some signals, a time range, with or without the parameters, or without those of some kinds (`drop_parameters`, a list); the source file or a kept run, results.md ("Edits") says how. Its mark is `subset`, naming the source; `[origin]` is the source's, with `saved` set when the request gives it (`"user"` for *Save results…*). Answers the new file's head. For *Save results…* and Export › Results |
| `POST undo?path=&edit=` | puts back what edit `edit` replaced (container.md 2.8); without `edit`, the newest edit in force that is not an undo. It is a mark itself (`undo`), so `undo` of that mark is a redo. 409 `conflict` when it is not allowed or a part no longer has the hash `after` says. Answers `{ edit: n, mark }` |
| `GET edits?path=` | `{ edits: [mark + { n, in_force, undoable }] }`, newest first, `spans` as given |

A transform (scale, filter, a formula) is not an op: the caller computes the values and sends `set` or
`add_signal`, so the mark says exactly what changed. A mark as JSON is the `[[edit]]` entry with each key as is.

### 2.5 Convert and export

| Route | Does |
| --- | --- |
| `GET export?path=&as=&signals=&from=&to=` | `csv` (the plotted signals on one time base, `name (unit)` headers, the canonical spelling), `mat` (MATLAB v7) or `pbr` (a subset), streamed as a download named by the kit's rule; `signals` is a list of ids (1.3). `POST export` with `{ …, target: { path } \| { name, dir } }` writes it into the root instead |
| `POST import?as=&target=&from=&init=`, or `name=&dir=` for `target` | `csv` (first column time; units given or none) or `mat` (OpenModelica's and Dymola's `dsres`, with `init=` the path of omc's `_init.xml`); the body uploaded, or `from=` a file in the root; writes a `.pbr` at `target`, or under a free name made as `POST write` makes it from `name` (`dir` is `runs` unless said), never over a file, and answers its head |

Pictures (PNG, SVG, Copy picture) stay the kit's: drawn in the page from what the plot shows.

### 2.6 Compare

| Route | Does |
| --- | --- |
| `GET compare?a=&b=` | `{ tables: [{ id, identical }], signals: [{ id, in: "both"\|"a"\|"b", same_unit, max_diff, at, first_diff }], reference }`: `identical` is true when both files' table hashes are equal (and never of an edited table, unless an undo put it back, container.md 5.7); per signal in both, the largest absolute difference and the `t` of it, and the first `t` they differ (`null` when equal); `reference` is `null`, or with a reference result (`[results] reference = true`) `{ pass, signals: [{ id, pass }] }` by its tolerance, for `paperboat check` and QA |
| `GET results/difference?a=&b=&signal=&from=&to=&buckets=` | the difference trace: `b` on `a`'s `t` by `b`'s interpolation, thinned as `thin`; where it has no value at a row of `a` (`a` or `b` has none there), a gap, given as `thin` gives one |

The overlay itself is the plot's: one `thin` per file.

### 2.7 Find and watch

| Route | Does |
| --- | --- |
| `GET find?dir=&kind=&source=&app=&since=&until=&state=&edited=&deep=` | `{ files: [head] }` of the `.pbr` files in a folder, newest first, from the root's index (built on the first call, kept by events); `since`, `until` times, `source` a source path, `state` a head's state (a head without one matches no `state=`), `edited` true or false, `deep` true to go into folders |
| `GET events?dir=&path=` | Server-Sent Events for a folder or one file (section 4); the same events reach native servers on `paperboat-control/0`'s `subscribe` |

`find` without `dir` lists the root's own folder. `source` matches any `[[source]]` of a file; `since` and `until` take
their own time in; files made at the same time come by path. A hidden folder and a link are not looked into, a file
being written or left stopped is listed under its name, and one that cannot be read is left out. A head is read again
when its file has changed, so what is copied in or removed from outside is seen at the next call.

### 2.8 Kinds and limits

`GET kinds` answers `{ kinds: [registry entry] }` and `GET kinds/{kind}` one entry: the kind's registry file as JSON
(section 5). `GET limits` answers the limits (section 6).

### 2.9 The command line

`paperboat pbr <command>` asks the same routes, through paperboatd's service when it runs and else in its own process;
`--json` prints a route's answer.

| Command | Routes |
| --- | --- |
| `pbr inspect <file>`, `pbr check <file>`, `pbr kinds` | `head`, `parts`, `state`, `edits`; `check`; `kinds` |
| `pbr edit <file> --title <text> --description <text>` | `PATCH file` |
| `pbr edit <file> --ops <ops.json> [--summary <text>]` | `POST edit`; the file (or `-`, the input) holds the `ops` array |
| `pbr edit <file> --undo [<edit>]` | `POST undo` |
| `pbr find [<folder>] [--deep] [--kind] [--app] [--source] [--state] [--since] [--until] [--edited]` | `GET find`; a file whose state nobody here can tell shows `-`, and no `--state` lists it |
| `pbr export <file> [--as csv\|mat\|pbr] [--signals <ids>] [--from <t>] [--to <t>] [--out <file>]` | `GET export`; `<ids>` with commas between them, one inside brackets or parentheses being the id's own; `--as` by `--out`'s name, else `csv`, which without `--out` goes to the output |
| `pbr convert <file.csv\|file.mat> [--out <file.pbr>] [--init <_init.xml>] [--title <text>]` | `POST import`; by default beside its source, never over a file |

Every change takes `--note`, and its mark names `paperboat` as the app. A file under `.paperboat/` is not changed.

## 3. The edit mark in the API

The ops, the words of a `summary`, what a subset keeps and the undo records are in [results.md](results.md)
("Edits"); the mark, who can undo what and what an edit keeps are container.md 2.8. The API adds:

- The service writes `via = "paperboatd <version>"` and `by = "<user>@<host>"`; a library alone writes its own name
  and version in `via` (`"JulixBase 0.6.0"`), the same `by`. Both ways write the same bytes
  (`conformance/write/edit-*`, `undo`, `subset` run through the service and alone).
- `at` is the service's clock, in whole seconds, UTC.
- Meta marks of one app and person in a row merge (container.md 2.8): `PATCH` twice answers the same `edit` number.

## 4. Events for watching

Over `GET events` (Server-Sent Events, through the relay: `event: <name>` and one `data:` line of JSON) and on
`paperboat-control/0` after `subscribe`, each with `root`, `path` and `kind`:

| Event | When |
| --- | --- |
| `pbr.writing` | a write started (a run's file appears as running) |
| `pbr.grew` | rows appended: each table's `rows` and last `t`; at most four a second per file |
| `pbr.finished` | a write finished; `pbr.stopped` when it was left as a crashed folder |
| `pbr.edited` | a mark was written: `mark` and its `n` |
| `pbr.removed` | a file deleted, with `reason` (`retention`, `user`); `pbr.renamed`, with `from` |
| `pbr.stale`, `pbr.current` | the primary source of a watched file changed, or came back |

Files written through the service raise them at once. Files changed from outside (copied in, a Git pull, a script
alone) are caught by watching the folders someone watches, so the index and the events stay right.

`GET events` takes `dir`, a folder whose own `.pbr` files are watched (none deeper), or `path`, one file, there or not
yet. The stream begins with a comment line, after which every change is told, and a quiet one has a comment every ten
seconds. `pbr.grew` adds `tables`: `[{ id, rows, t }]`, `rows` all of each table so far and `t` the last row's;
`pbr.edited` adds `n` and `mark`, `pbr.removed` `reason`. A file that appears whole, or is written again with no new
mark, raises `pbr.finished`; one written and finished at once raises that alone. A writer other than the service is
never told as stopped, as nothing says that it is.

`paperboat-control/0`'s subscribers get the events of the files the service writes (writes, edits, subsets and what
retention deletes), of every root, each as `{ "event": "pbr.finished", "root", "path", "kind", … }`. For a file that
came through a lease's socket (1.1) `lease` names the lease, and `root` is its `project` or `work`. A change that
another program makes is told there only for a file the service wrote in the last ten minutes.

## 5. The kinds registry

One TOML file per kind, `docs/pbr/kinds/<kind>.toml`, installed to `share/paperboat/pbr/kinds/`; an app or a
package adds a kind with its own file, found from its manifest (the modularity rule). Each library keeps a
copy, pinned like the fixtures; the tables in code (C++ `find_kind`, Julia `register_kind!`, Python `register`,
the kit's `resultsLayout.ts`) are checked against it in CI. [kinds/kind.schema.json](kinds/kind.schema.json) is the
schema of a file, and CI checks every file against it.

| Key | Holds |
| --- | --- |
| `kind`, `kind_version` | the kind and its newest spec, `"major.minor"` |
| `label`, `extension`, `icon` | what Files and the Launcher call it, the file name's ending, an icon of the hub's `files/rebrand/icons.toml` |
| `opens`, `viewer` | the app a double-click opens (`origin`: `origin.app`, else the first app that views pbr in `apps.toml`) and the kit's viewer |
| `primary_roles`, `roles` | the `[[source]]` roles that decide stale; the kind's part roles beside the container's |
| `data_roles`, `extra_roles` | the roles an edit marks as data; the roles `put_part` and `remove_part` may use |
| `inline` | the kind's sections written inline in the canonical manifest |
| `binary`, `copy_limit` | whether a part may be binary; the most a writer copies in, in bytes |
| `retention` | how many `auto` files are kept for each app and primary source in a folder |
| `schema` | the kind's schema, relative to the file: a path and a `#` pointer |
| `[layout]` | each section's keys in the canonical manifest's order (container.md 2.7), only sections under the kind's own name |

The registry lists `results`, the only kind with routes in 1.0; the station (`.pst`, a binary module allowed) and the
spec's later kinds are added as they are specified, and every other kind goes through the API as a container only.

## 6. Access and safety

- **No network listener.** Unix sockets only. Nothing from another computer reaches the service except through the
  server install's front and an app server's relay, each signed in first.
- **One user each.** paperboatd is per user, so is its service; a signed-in user's requests reach only their own
  service and roots.
- **Limits** (`GET limits`, settings): `manifest_bytes` 16 777 216; `entries` 100 000; `path_bytes` 255; a part
  inflates to no more than its listed size and an unlisted one to no more than `inflate_ratio` (1 000) times its
  packed size; `upload_bytes` of an upload, and of a MAT file or an `_init.xml` named with `from=`, which are read whole
  (a CSV named so is read in blocks, whatever its size); `json_bytes` 8 388 608 of a request's JSON (a table's signals, `results/table`,
  may be twice `manifest_bytes`); `buckets` 8 192;
  `frame_rows` 65 536; `frame_bytes` 8 388 608 of a columns frame's values (a frame holds fewer rows when a row is
  wide); `row_bytes` 16 777 216 of one CSV row, each cell counted as at least 48 bytes (a longer row answers `limit`,
  naming the part: a hostile part can't make the service hold one line of any length); `records` 10 000, the most rows
  of one page of `results/records`; `cache_bytes` of the column cache. The service also runs with a cap on its address
  space (8 GiB), a backstop under these.
- **Never inside** (container.md 5.6): every write, the service's and a library's alone, removes what looks like a key,
  token or password from every text it is given and copies no source that holds one, and the log says so.
- **Hardened parsing:** the zip, manifest and CSV readers are fuzzed in CI; the service runs apart from the runtime
  manager (a helper process paperboatd starts, watches and stops).
- **A second wall** (Linux, Landlock, 5.19+), behind each route's own checks. The service reads and writes in the
  user's home, the runtime dir, Paperboat's home (its cache and the spools), `/mnt`, `/media`, `/run/media`, `/srv`,
  `/tmp` and `$TMPDIR`, and the folders of the hubs in `hubs.toml` when it starts; the system's folders it needs to run
  it only reads. It can't be confined to each root: roots are added at run time (`POST roots`), and Landlock only
  narrows a process once it is set, never adds a folder later. So a root outside these is refused by its name (403
  `refused`, "… may not write there") when it is asked for, and a hub added there later is reached after the service
  starts again. A kernel without it runs the service unconfined, with a line in its log. What answers a lease's socket is
  held to that lease's own folders, opened before its runtime starts, and to a folder of its own for its downloads, gone
  when the lease ends; nothing of the system's, and nothing another lease or an app downloads. A lease that is a
  container, or read-only, has no socket on a kernel without it, and none has one whose folder's name is not UTF-8.
- **Large files** (the service's own business): never the whole file in memory. The first `thin`, `at` or `rows` as
  columns frames of a table past 4 MiB in a saved zip, or in a finished file in the folder form (a kept run is one),
  makes its column cache, `cache/pbr/columns/<the part's sha256>/` in Paperboat's home, never in the hub: each numeric
  column's raw values and the lowest and highest of each block of them, in a few files however wide the table is. Keyed
  by the part's hash, checked as it is made, so an edit or a new file never reads a stale one, and a folder's table
  changed since is read itself. A file still being written has none. It takes about 8 bytes a row for `t` and for each
  `f64` or `i64` column, 1 for a `bool` one, and a bit a row for each column. It goes within seconds of the deletion or
  replacement of the last file it was made from or read for, or when the service next starts; anything there can be
  removed at any time. Calls that come for one table while its cache is made wait for it. What a service that stopped
  half-way left there is removed when the next one starts. Past `cache_bytes` (4 GiB) the least lately used go; one
  table's cache that is larger than that by itself stays until another is made.
- **Signatures later:** `signatures/` stays reserved (container.md 5.5); the API answers none.

## 7. Conformance

[conformance/api/](conformance/README.md): each case a root, steps of one request and its expected answer, the
files the root holds taken from the other fixtures. The service, each library alone, and the kit's client against
a fake service built from the same cases all pass them; the write cases run through the service and alone and must
give the same bytes (`file` in a response names the fixture file a body must equal byte for byte).

## Settled in paperboat#585

What the approved design and the owner's answers left open:

- The edit mark: container.md 2.8 (the keys; `by` as `user@host`, `account` for later; every change a mark, only
  data shows as Edited; undo, with no size limit: the values kept, or a table whole once, by the first edit that
  replaces more than half of it, and values only after that).
- The routes' answers and parameters (sections 2.1 to 2.8), columns frames' layout (1.3) and the error codes (1.4).
- A lease's socket and roots (1.1, 1.2), the kind registry's keys (5) and `origin.saved` (container.md 2.2).
- `POST undo` without `edit` undoes the newest edit in force that isn't an undo (2.4).
- Open questions 1, 2, 6, 7 and 8 of the plan were settled by the PM as recommended: a helper process, pages
  through the app server's relay, only the kit draws pictures, `paperboat pbr …` works alone, results only in 1.0.

## Settled in paperboat#587

- The HTTP library is cpp-httplib (MIT, header-only), pinned by its release and hash like toml++; the service is
  `paperboat-pbr`, beside paperboatd, which starts it on `pbr.sock`, starts it again when it dies and stops it with
  itself; the two share a socket pair on which the service counts its open connections for paperboatd's idle exit.
- `results/at` follows each signal's interpolation: a `hold` signal between samples is its value at the earlier one
  (the `results` case had a linear value for one; corrected, and a linear step added).
- Landlock: the folders of section 6, not each root.
- The readers are fuzzed in CI (section 6): `tests/fuzz`, the zip, the manifest and the CSV dialect under libFuzzer
  with ASan and UBSan, seeded with the fixtures. It found undefined behaviour in toml++ 3.4.0 on a manifest anyone may
  write; toml++ is 3.5.1, which reads TOML 1.1, so a manifest's 1.1 forms are refused after the parse (container.md 2).

## Settled in paperboat#589

- A file's value between its rows is what its signal's interpolation says, and it has none outside its first and last.
- `compare` looks at every `t` either file has a row at, so `max_diff` is the largest difference between the two
  traces; at an event a file's first row there is held against the other's before it, and its last against the other's
  after it. A `t` where only one file has a value differs, by no number.
- Against a reference a run is judged at the reference's own rows, `|x - r| <= atol + rtol |r|`, each key a signal's
  `tolerance`, else the file's, else 0; a signal the run has not is not met. When both are references, `a` is the one.
- The difference trace is `b` less `a`, in two rows where `a` has two or `b` jumps.
- Two files whose `t` columns are in different units are refused.
- A CSV to import may have short or long rows and blank lines; a column with anything but numbers in it is text. A
  name's brackets become parentheses, an id holding none, and a name met again is `name_2`.
- A CSV export is in the tables' own time unit, which every table exported must share.
- A MAT export holds each column with its own table's times; a missing cell is NaN and a text signal is left out. Text
  past ASCII is written as UTF-8, which SciPy reads. CI reads the file back with SciPy.
- Import › MAT: each variable over time a signal, each constant a parameter; `x[1]`, `x[2]`, … that are a whole block
  are one signal of that shape (a CSV's too). With `_init.xml`, its variability decides: parameters and constants to
  `parameters.csv` (Strings too), discrete variables to a `changes` table, the `start` of a fixed one beside the
  parameters as `initial`, and `modelName` as `[results] model`.
- `as=pbr` is a subset, so its `signals` are whole signals and a range has both ends; `csv` and `mat` take a signal's
  id or an element's. `POST export` of a `pbr` is `POST subset`; of a `csv` or `mat`, `{ path, as, signals, from, to,
  target }` answers `{ path, bytes, sha256 }`. An import also takes `title`, `app` and `units` (JSON, by column).
