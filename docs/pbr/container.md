# The Paperboat container (`.pbr`), version 1.1

The container every Paperboat file that holds more than one thing is written in: a zip of plain-text
parts, with one manifest, `manifest.toml`, that says what kind of file it is, who made it and from
what, and lists every part with its media type and hash. The same parts in a folder are the same
file. Approved by the owner on 2026-12-09 (paperboat#500, milestone 1.0.0); its first kind is
[results](results.md). The fixtures every library is held to are in [conformance/](conformance/README.md),
the manifest's JSON Schema is [manifest.schema.json](manifest.schema.json), each kind's rules in the
[kinds registry](kinds/), and every app reaches a `.pbr` through [the pbr API](api.md).

**1.1** (owner, 2026-12-14; paperboat#585) adds the **edit mark**: a saved file's data can be edited, and
every change leaves a mark in the file (2.8, 5.7): the `[[edit]]` array, `[origin]`'s `saved` (2.2) and the
`edits/` parts that keep what an edit replaced. Nothing 1.0 means is changed: a 1.0 file is a valid 1.1 file.

- **Kinds:** results first; station, visual, output, screenshot, hub and any later kind move
  onto the container in their own plans. Each kind has its own section in the manifest and its own
  short spec of its parts; the container's rules hold for all.
- **Plain text first:** a part is text unless its kind allows binary parts, and then each binary part
  is named and described in the manifest. Results never carry binary parts.
- **Exact numbers, one spelling** for every writer in every language, so equal runs give equal bytes
  and equal hashes.
- **As much as possible inside:** copies of the sources, the parameters and initial states, the seeds,
  every toolkit, package and runtime with its version and hash, the machine, the log, the saved views,
  the title and the description.
- **One library per language** (TypeScript in the kit, C++ in Simplicial's engine, Julia in
  JulixBase, Python in paperboat), each held byte for byte to the conformance fixtures.

MUST and SHOULD are used in their usual sense (RFC 2119), and only where a reader or a writer could
otherwise go wrong. Where this page settles something the approved design left open, it says so
(*settled in paperboat#510*); the list is at the end.

## 1. The container

### 1.1 Two forms, one file

A container is either:

- **the zip form:** a single file, a zip archive (PKWARE APPNOTE 6.3), or
- **the folder form:** a folder holding the same parts at the same paths.

The two forms MUST read the same. A reader takes both; a writer writes the zip form unless it is
writing while a run goes on (1.6). The folder form is what a person unzips to read by hand, diff, or
open a table in a spreadsheet.

### 1.2 Parts, paths and names

- A part is a file in the container. Its path is relative to the container's root, with `/` between
  names.
- A path MUST be UTF-8 in Unicode NFC, at most 255 bytes, and MUST NOT be absolute, contain `..`, `.`
  or empty names, a backslash, a colon, a control character, or any of `< > " | ? *`. No name may be
  one Windows reserves (`CON`, `PRN`, `AUX`, `NUL`, `COM1`…`COM9`, `LPT1`…`LPT9`, in any case, with
  or without an extension), or end with a space or a dot.
- Two paths MUST NOT differ only by letter case, so a container unpacks the same on every system.
  *Settled in paperboat#510:* two paths clash when they are equal after Unicode's default lower-case
  mapping (JavaScript's `toLowerCase`, Python's `str.lower`, Julia's `lowercase`).
- No symbolic links, no hard links, no duplicate names, no encrypted entries. Directory entries in the
  zip are allowed and mean nothing.
- A reader MUST refuse a container that breaks a rule of this section, and say which path broke it.
- `manifest.toml` at the root is the manifest. Every other part MUST be listed in it (2.5); a part in
  the zip that the manifest doesn't list is kept by a rewrite but not trusted (the reader says so).
- These top-level names are kept by the container for every kind: `manifest.toml`, `sources/` (copies
  of what made the file, 4.1), `log.csv` (4.5), `extensions/<app>/` (an app's own parts, 5.2),
  `edits/` (what the edit marks replaced, 2.8), `signatures/` (later, 5.5). A kind names its other parts.

### 1.3 Encoding, line ends and text

- A text part MUST be UTF-8 without a byte order mark, with `\n` line ends, and SHOULD end with a
  newline. A reader takes `\r\n` too and treats it as `\n`.
- A part is text when its media type is `text/*`, `application/toml`, `application/json`,
  `application/x-ndjson`, `image/svg+xml`, or any `+json` or `+xml` type. Any other media type is
  binary.

### 1.4 Binary parts

- A part MAY be binary only where its kind's spec says so. The kinds planned to: a station's module
  (`application/wasm`), a visual's meshes and textures, an output's pictures, a screenshot's images,
  and a hub's own files (pictures, PDFs).
- A binary part MUST be listed in the manifest with its media type, its size and its hash, like every
  part, and its kind's section says what it is for. A reader that doesn't know a binary part keeps it
  and shows it as a named file, never interprets it.
- **Results never carry binary parts** (the owner's plain-text rule). Where a binary file made a
  result (a station's module, an FMU), the result lists it by its hash in `[[source]]`, not copied.

### 1.5 The zip

- Every entry MUST be stored (method 0) or deflated (method 8). No other method, no encryption, no
  multi-disk archives, so every zip tool on every system reads it. A reader refuses any other method.
- `manifest.toml` MUST be the first entry and stored, so a reader can find the kind by reading the
  file's first bytes. A zip whose first entry is not `manifest.toml` is not a container.
- A writer SHOULD store parts that don't shrink (the binary ones) and deflate the rest; it SHOULD date
  every entry 1980-01-01 00:00 so the same parts make the same zip, and set the UTF-8 flag (bit 11)
  on every entry. Entries after the manifest are in path order (*settled in paperboat#510*: order by
  the paths' UTF-8 bytes).
- Zip64 MUST be used when a part, the archive or the entry count passes the classic limits; every
  reader MUST take Zip64. Data descriptors (flag bit 3) are allowed on read.
- No limit on the container's size. The manifest MUST be at most 16 MiB (a results file
  names each signal there: about 100 000 with units and descriptions). Each kind sets its own limits
  on what it copies in (4.1).

### 1.6 Writing while it runs

- A writer that writes for a long time (a run) writes the folder form in a hidden folder beside the
  target, `.<name>.writing/`, the manifest first with `state = "writing"`, then appends to its parts
  and flushes them.
- At the end it rewrites the manifest (`state = "complete"`, the hashes, the sizes), zips the folder to
  `.<name>.zipping`, and renames that to `<name>` in one step; then it removes the folder.
- A writer that writes a saved file again (a rewrite, a subset) uses a hidden folder of its own,
  `.<name>.rewriting-<id>/`, and leaves the file as it was until the last step: a rename, or for a folder form
  a swap of the two folders where the system has one. A write that stops leaves the file untouched and blocks no
  later write.
- Such a writer MAY put a part it doesn't change from the old zip into the new one as its entry is: the compressed
  bytes, the CRC and the sizes, not inflated, so who reads it finds damage in it as before. It MUST refuse an entry
  whose local header says another name or method than the central directory, or encryption.
- A crash leaves the folder, itself a valid container with `state = "writing"`. A reader opens it,
  reads every text part up to its last whole line (one that ends in `\n`), and shows it as stopped
  there. A hash or a size missing or wrong in a `writing` container is not an error. In a `complete`
  container a last line without a newline is a whole line.
- In the folder of a run, `.<name>.writing/`, its writer MAY keep a file `.writer`: the computer's host
  name (no newline), under an exclusive `flock` that the writer holds for as long as it writes. It is
  no part of the container: the manifest never lists it, the writer takes it out before the folder
  becomes the file, and a reader skips it. By it, who looks for runs tells one still being written
  (the lock is held) from one that stopped (nobody holds it, and the name is this computer's). Another
  computer's lock can't be asked from here, so a mark with its name, held by nobody here, says
  neither. A writer without such a lock (Windows, a disk that has none) keeps no mark, and its run is
  taken to have stopped unless who asks is writing it itself.

## 2. The manifest, manifest.toml

TOML 1.0, UTF-8. The keys below in this order; a section a file doesn't need is left out.

```toml
format = "paperboat"                    # always: this is a Paperboat container
kind = "results"                        # what it is
version = "1.1"                         # the container's spec, major.minor (the lowest that has what the file uses, 2.1)
kind_version = "1.0"                    # the kind's own spec, major.minor
state = "complete"                      # writing | complete
created = 2026-12-09T14:42:09Z
title = "Motor step, pole-placed gain"  # the user's words, optional
description = "The closed loop with the gain from the pole placement."

[origin]                                # who made it
app = "simplicial"                      # simplicial | articula | julix | malachite | paperboat | script | …
app_version = "0.4.1"
engine_version = "0.4.1"                # the engine or solver behind it, when it has one
paperboat_version = "0.9.2"
saved = "user"                          # user | auto: who decided to keep it (2.2, container 1.1)

[environment]                           # the machine it was made on
os = "linux"
os_version = "Fedora 45"
arch = "x86_64"
cpu = "AMD Ryzen 7 7840U"
cores = 16

[[source]]                              # what made it, each file by its hash (2.3, 4.1)
path = "flows/motor-control.psf"
role = "flow"
sha256 = "sha256:9c1e04…"
bytes = 7724
copied = "sources/flows/motor-control.psf"

[[component]]                           # every toolkit, package, runtime and library it used (2.4)
kind = "toolkit"
name = "control"
version = "0.4.1"
sha256 = "sha256:5d02…"

[[seed]]                                # each random source's seed (4.3)
path = "noise.seed"
value = 4021938117

[[part]]                                # every part but the manifest (2.5)
path = "tables/main.csv"
type = "text/csv"
bytes = 412800
sha256 = "3f0b9e…"
role = "table"

[[edit]]                                # every change since the file was saved, oldest first (2.8, container 1.1)
at = 2026-12-14T15:20:41Z
app = "articula"
by = "cyyth@selkie"
what = "data"
summary = "Set 3 values of motor.w"
# …

[results]                               # the kind's own section, named after the kind
…

[extensions.simplicial]                 # an app's own keys: other apps keep and ignore them
board = "flows/motor-control.psf#board"
```

Required: `format`, `kind`, `version`, `kind_version`, `state`, `created`. Everything else as each
section says; [manifest.schema.json](manifest.schema.json) holds the same rules for a tool to check.

### 2.1 format, kind and the versions

- `format` MUST be `"paperboat"`. A zip whose first entry is not a manifest with this key is not a
  container.
- `kind` names the kind: a lower-case word (`[a-z][a-z0-9-]*`). A kind's spec is a page of this
  folder (`docs/pbr/<kind>.md`).
- `version` is the container's, `kind_version` the kind's, each `"major.minor"`. A writer writes the
  **lowest** container version that has everything the file uses: `"1.0"` for a file with no `[[edit]]`,
  no `saved` and no `edits/` part, `"1.1"` for one with any of them, so a file that needs nothing new is
  read by every 1.0 reader without a word (*settled in paperboat#585*).

| Bump | Means | An older reader |
| --- | --- | --- |
| Container minor (1.0 → 1.1) | Something added that an older reader can skip: a manifest key, a top-level name, a media type allowed | Reads it; keeps and ignores what it doesn't know, and says so in one muted line ("made by a newer Simplicial: 2 fields not shown") |
| Container major (1.x → 2.0) | Something an older reader would misread: a compression method, a required key, a number's spelling | Refuses it, naming the version it needs |
| Kind minor | A key, a part, a column, a type or a table kind added to the kind | Reads what it knows, keeps the rest |
| Kind major | The kind's parts mean something else | Opens it as a container only: the title, the origin, the sources, the parts; offers to open it in the app that wrote it; doesn't interpret it |

A minor only adds: nothing is renamed, removed or given another meaning within a major. A reader that
doesn't know the kind at all opens it as a container only, as for a newer kind major.

### 2.2 origin and environment

`[origin]`: the app (required) and its version, the engine or solver behind it, Paperboat's version, and
(1.1) `saved`: `"user"` when a person chose to keep this file (Save results…, a file they exported or
copied), `"auto"` when the app saved it by itself, a file for each run. A kind's retention rule deletes only
`auto` files; a file with no `saved` is never deleted (*settled in paperboat#585*). Nor is one that carries an
edit mark (2.8), a quiet one too: a person has put work in it. It is passed over, and is not among the files the
rule counts.
`[environment]`: the OS and its version, the architecture, the CPU's name and its core count. A script
that writes a container names itself as `app = "script"` and its language in `engine_version`
(`"julia 1.11.2"`).

### 2.3 Sources and the stale rule

Each `[[source]]` is a file that made the container: a flow, a model, a script, a station, a note's
cell, data it read. `path` is relative to the hub or folder the container lives in; `sha256` is of the
file's bytes as they were used; `bytes` their count; `copied` points to the copy inside (4.1), absent
when not copied. `role` is the kind's word for it (`flow`, `station`, `model`, `script`, `cell`,
`data`). A file taken out of a package (a station's `main.cpp` out of its `.pst`) has the package's
path, `/`, and its path inside the package: `stations/motor-msd.pst/main.cpp` (*settled in
paperboat#510*).

**The stale rule:** a reader that can see the source (the file at `path` from the container's hub or
folder) computes its hash. Equal: current. Different: the container is **stale**, said wherever it is
shown ("stale: flows/motor-control.psf changed since"), as a run card's cache is. Missing: "its source
is not here", not stale. Only the first `[[source]]` whose `role` the kind calls primary decides
stale; the others are kept for the record.

### 2.4 component

Each toolkit, package, runtime and library the file came from: `kind` (`toolkit`, `package`,
`runtime`, `library`, `module`), `name`, `version`, and `sha256` when it has one (a station module's,
a toolkit's, a Julia package's tree hash as `git-tree-sha1:…`).

### 2.5 part

Every part but the manifest is listed once: `path`, `type` (its media type), `bytes`, `sha256` (of its
bytes in the folder form, before zipping), `role` (the kind's word). A kind may add keys to a part (a
table's `columns`, a picture's `theme`). In a `writing` container `bytes` and `sha256` may be left
out. The container's own roles: `source` (a copy under `sources/`), `log` (`log.csv`), `extension`
(a part under `extensions/<app>/`), and (1.1) `undo` (a part under `edits/`, 2.8).

### 2.6 Hashes

`sha256` values are lower-case hex, written bare (`"3f0b…"`) in `[[part]]` and with their algorithm
elsewhere (`"sha256:9c1e…"`), so another algorithm can join in a minor. Equal hashes of a part from
two writers mean the same bytes: for results, a bit-identical run.

### 2.7 The manifest is canonical

Two writers given the same file write the same bytes. Each library has its own small writer for this,
not a general TOML library. The rules (*settled in paperboat#510*, from "keys in this spec's order,
one key a line, basic strings, canonical numbers, RFC 3339 dates, `[[part]]` in path order"):

- **Order.** Within a table, its `key = value` lines first, then its sub-tables and arrays of tables.
  Keys this spec or the kind's spec names come in the order they give them (the top level as in the
  example above; a kind's section as its spec lists it); keys neither names follow, in the order they
  were read or given. At the top level the unknown tables come after the kind's section and before
  `[extensions.*]`. `[[part]]` is in path order (the paths' UTF-8 bytes), and `[[edit]]` follows it, oldest first.
- **Tables.** A table or an array of tables at the top level, or directly inside a top-level table
  (`[results.run]`, `[[results.signal]]`, `[extensions.simplicial]`), is written with its header;
  everything deeper is written inline, on its key's line (`tolerance = { atol = 1e-9 }` in a
  signal, `display_units = { "motor.w" = "rpm" }` in a view). A table whose values are all written
  with their own headers gets no header line of its own (no bare `[extensions]`); an empty table
  keeps its header, so it reads back as a table (*settled in paperboat-ui#305*).
- **Lines.** One key a line, `key = value` with one space on each side of `=`; a blank line before
  every header and nowhere else; the file ends with one `\n`; no comments.
- **Keys** are bare when they are only `A-Za-z0-9_-`, else a basic string (`"motor.w"`).
- **Strings** are basic strings on one line, `"…"`, every character as itself except `"` (`\"`), `\`
  (`\\`), and the control characters U+0000 to U+001F and U+007F: `\b`, `\t`, `\n`, `\f`, `\r` for
  those that have one, else `\uXXXX` in upper-case hex. A multi-line description is one line with
  `\n` in it.
- **Numbers.** An integer as its digits, with `-` when negative. A double in the canonical spelling
  (3.3) with `.0` added when that spelling has neither `.` nor `e` (`0.0`, `-0.0`, `5.0`,
  `100000000000000000000.0`, but `1e-7`, `1e+21`); `nan`, `inf` and `-inf` for NaN and the infinities.
  A key the spec gives as a double (`start`, `dt`, a range) is always written as a double.
- **Booleans** `true` and `false`; **dates and times** as RFC 3339 with `Z`, as given
  (`2026-12-09T14:42:09Z`). *Settled in paperboat-ui#305:* in UTC, whole seconds without a fraction,
  else milliseconds as three digits (`2026-12-09T14:42:08.250Z`); a finer fraction is not kept. A
  local date or time (no offset) as it was read. The same for a `time` cell (3.3).
- **Arrays** inline on one line, `[a, b]` with `, ` between items, `[]` when empty; **inline tables**
  `{ k = v, k2 = v2 }` with a space inside each brace, `{}` when empty.

A reader takes any valid TOML 1.0: only a writer is held to this. A manifest with one of TOML 1.1's own forms (a
line break or a trailing comma in an inline table, a time without seconds, the `\e` and `\x` escapes) is not TOML
1.0, and a reader refuses it: `not-container` (*settled in paperboat#587*).

### 2.8 edit: the edit mark (1.1)

A saved file's data can be edited, and **every change leaves a mark** in the file (owner, 2026-12-14): what
changed, when, by which app and which person. A mark is one `[[edit]]` entry, after `[[part]]` and before the
kind's section, **oldest first, never removed**. A file with no change has none.

```toml
[[edit]]
at = 2026-12-14T15:20:41Z
app = "articula"
app_version = "0.9.0"
via = "paperboatd 0.9.0"              # who wrote the file: the service, or a library alone
by = "cyyth@selkie"                   # the person: the computer's user and host name
what = "data"                         # data | meta | parts | subset | undo
summary = "Set 3 values of motor.w"
note = "Sensor spike removed"         # the user's words, optional
parts = ["tables/main.csv"]           # the parts it changed
before = ["sha256:3f0b…"]             # each one's hash before, in the order of parts
after = ["sha256:7a1c…"]              # and after
spans = [{ table = "main", from = 2.1, to = 2.102 }]
undo = "edits/1.ndjson"               # what the edit replaced, so it can be undone
```

The keys, in this order (a writer keeps unknown keys, 5.1):

| Key | Holds |
| --- | --- |
| `at` | when, RFC 3339 in UTC (2.7). Required |
| `app`, `app_version` | the app that asked for the change (`app` required), as `[origin]` names apps |
| `via` | who wrote the file: the service (`"paperboatd 0.9.0"`) or a library alone (`"JulixBase 0.6.0"`). Required |
| `by` | the person: **`user@host`**, the computer's user name and host name (*owner's answer, 2026-12-14*). Required; `"unknown"` when a writer can't tell. A file sent on carries the name on purpose |
| `account` | the account's name, once 1.0.0's live multiplayer has accounts; a writer that has none leaves it out. Today nothing writes it; every reader keeps it and shows it before `by` |
| `what` | `data`, `meta`, `parts`, `subset` or `undo` (below). Required |
| `summary` | one line in the writer's words ("Set 3 values of motor.w"); the kind's spec gives the words a writer without any of its own uses. Required |
| `note` | the user's own words, optional |
| `undoes` | `what = "undo"` only: the number of the mark this one puts back |
| `from` | `what = "subset"` only: `{ path = "runs/motor-step.pbr", manifest = "sha256:…" }`, the file it was made from and the hash of that file's `manifest.toml` |
| `parts`, `before`, `after` | the parts the edit changed and their hashes (`sha256:` and 64 hex digits) before and after, three arrays of one length in one order. A part the edit added has `""` before, one it removed has `""` after. Absent when the edit changed no part (a `meta` mark, a `subset`, a unit changed) |
| `spans` | the time ranges a data edit changed, one `{ table = <id>, from = <double>, to = <double> }` for each table (the kind's spec says how they are found); a viewer shades them |
| `undo` | the path of the part that holds what the edit replaced (2.8's last paragraphs); absent when there is nothing to put back |

**What `what` means, and what shows.** A mark's number is its position in the array, from 1.

- `data`: a change to a part whose role the kind calls data, a signal added or removed, a unit changed. `subset`:
  the file was made from part of another file. `undo`: the change of another mark was put back. These three are
  full marks; `meta` (the title, the description, the saved views, an app's extension) and `parts` (an extra part
  added or removed) are quieter marks. A reader shows **every** mark, quiet ones less loudly.
- A file shows as **Edited** when a `data` or `subset` mark is *in force* (below). A reader that meets a `what` it
  doesn't know treats it as `data`. Quiet marks never make a file Edited, so renaming a plot doesn't make a result
  look tampered with, and a file whose every data edit was undone is not Edited either.
- Meta marks in a row from the same `app` and the same `by` **merge** into one mark, so the manifest stays well
  under its limit: the earlier mark's `at`, `app_version` and `via` take the later edit's, its `summary` names
  every key changed, and its undo part keeps the oldest values (below).

**Undo.** Every mark but a `subset` and one without `undo` can be undone, and an undo is itself a mark
(`what = "undo"`), so it keeps what it replaced too and can be undone (a redo). A mark is *in force* unless a later
mark in force names it in `undoes`. A mark can be undone when it is in force and every mark after it that is in force is an undo; an undo
can be undone when no mark after it is in force. A writer refuses (`conflict`) anything else, and anything whose
parts no longer have the hash `after` says. Nothing is ever deleted: the marks and the `edits/` parts stay, so
the run's own data can always be rebuilt by undoing every edit, newest first.

**What an edit keeps: `edits/`** (owner, 2026-12-14: no size limit). An edit keeps the values it replaced, in
`edits/<n>.ndjson` (`<n>` its number), `role = "undo"`, one JSON object a line, in the order they are applied to
undo. Each object starts with `do`, the kind's spec lists the ones it has; the container's own:

| Object | Does |
| --- | --- |
| `{"do":"restore","part":P,"from":F}` | replaces the part `P` with the kept copy `F` (an `edits/<n>/…` part: the part as it was before the edit) |
| `{"do":"put","part":P,"from":F,"type":T,"role":R}` | puts back a part the edit removed or replaced, with the type and role it had, from the kept copy `F` |
| `{"do":"remove","part":P}` | removes a part the edit added |
| `{"do":"manifest","from":F}` | puts back the manifest keys the edit changed, from the kept fragment `F` |

**A table is kept whole once** (owner, 2026-12-14). The first edit that replaces **more than half of a table**
keeps that table whole instead of the replaced values (a `restore` of `edits/<n>/<the part's path>`, the table
as it was before the edit); how the kind counts is in its spec. After that no edit stores a second whole copy of
that part, however much it replaces: a later edit keeps only the values it replaced, and so does every undo (an
undo of a `restore` keeps the cells that differ). A file has at most one `restore` of any part. So a table's
undo data is at most one copy of the table plus the values each later edit replaced, and the run's own data
can always be rebuilt by undoing every edit, newest first.

Undo never needs an edit's *new* values, so none are stored: to go back past an edit, a writer puts back the
values that edit replaced, newest edit first; no replaying forward from the kept original. Storing the new
values would cost as many cells as storing the replaced ones, and the replay would depend on the whole chain
of edits before the copy was kept, where the replaced values make each undo local. A manifest
fragment, `edits/<n>/manifest.toml`, is a TOML file in the manifest's canonical form (2.7): `absent = […]` first,
the dotted paths of keys the edit added (`"title"`, `"results.view"`), then each key or section it changed or
removed, with the value it had, a section a whole array at a time. Putting a fragment back removes every
`absent` key and sets the others. The JSON is compact (no spaces after `:` or `,`), keys in the order the
tables above and the kind's spec show them, each line ending `\n`; a double or any other cell is written as the
kind's spec says. An `edits/` part is a part like any: listed in `[[part]]` with its hash.

## 3. Text tables

Any kind may hold tables. They follow one dialect.

### 3.1 The CSV dialect

- RFC 4180, with: `,` between cells; `\n` line ends (a reader takes `\r\n`); UTF-8 without a byte
  order mark; every row the header's number of cells; every row, the last too, ends with `\n`.
- A cell is quoted with `"` only when it holds a `,`, a `"`, a `\r` or a `\n`, starts or ends with a
  space, or is the empty string (3.4); a `"` inside is doubled.
- **One header row** of column ids, then the rows. Nothing above the header and nothing after the
  last row, so a spreadsheet and every CSV reader open it as it is.

### 3.2 Headers, units and time bases

- The header holds ids only, never units: `t,motor.w,motor.i`. What a column is (its name, unit, type,
  path) is in the manifest, in the kind's section or in the part's `columns`
  (`columns = [{ id = "motor.w", unit = "rad/s", type = "f64" }]`).
- Units are SI or Modelica unit strings (`rad/s`, `N.m`, `1`); a display unit may be given beside one.
- **A time base:** a table whose first column is `t` is a time base, in seconds unless its manifest
  entry gives another `unit`. Its rows are in time order; equal `t` in two rows is allowed (an
  event's left and right limits, in that order).

### 3.3 Numbers, written exactly

- **A double is written in its shortest round-trip form,** spelt as ECMAScript's
  `Number.prototype.toString` spells it: `0.1`, `0.000001`, `1e-7`, `12345.678`,
  `100000000000000000000`, `1e+21`, `5e-324`.
- Plus: **`-0`** for negative zero (JavaScript writes `0`: the writer checks the sign), **`NaN`** for
  every NaN (no sign, no payload), **`Inf`** and **`-Inf`**.
- A reader parses with correct rounding (round half to even; past the largest double it gives `Inf`,
  below the smallest subnormal `0` or `-0`) and also takes `nan`, `inf`, `infinity` in any case with a
  `+` or `-` before them (a sign on NaN means nothing), a leading `+`, `E` for `e`, leading zeros, and
  `.5` and `5.`. It refuses spaces, hex floats, underscores, digits other than ASCII's, a NaN payload,
  and an empty cell where a value is required. The grammar (*settled in paperboat#510*):
  `[+-]?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?`, or `[+-]?(nan|inf|infinity)` in any case.
- Each language reaches the same spelling: JavaScript natively (plus `-0`); C++ from `std::to_chars`'
  shortest digits; Julia from `Base.Ryu`'s (never `repr`, which writes `1.0e-7`); Python from
  `repr`'s; each then laid out as JavaScript lays them out. With the shortest digits `d₁…dₖ` and `n`
  such that the value is `0.d₁…dₖ × 10ⁿ`: `k ≤ n ≤ 21` gives the digits and `n − k` zeros;
  `0 < n ≤ 21` puts the point after `n` digits; `−6 < n ≤ 0` gives `0.`, `−n` zeros and the digits;
  else `d₁`, then `.d₂…dₖ` when `k > 1`, then `e`, the sign (`+` or `-`) and `|n − 1|`.
- Other types: `i64` as digits with an optional `-`; `bool` as `0` and `1` (a spreadsheet plots them);
  `text` as a cell; `time` as RFC 3339 with `Z`.

### 3.4 Missing values

- An empty unquoted cell is **missing**: no value at that row. `NaN` is a value, not missing.
- In a `text` column, `""` (an empty quoted cell) is the empty string and an empty unquoted cell is
  missing.
- A kind says where a writer may write missing. A reader reads missing wherever it is.

## 4. As much as possible inside

The owner's rule: a container carries what it takes to read it years later and to make it again.
Each kind fills what applies to it; the places are the same for all.

| What | Where | Notes |
| --- | --- | --- |
| Copies of the sources | `sources/<path>`, named by `[[source]].copied` | 4.1 |
| Parameters and initial states | the kind's part (results: `parameters.csv`) | 4.2 |
| Seeds | `[[seed]]` | 4.3 |
| Toolkits, packages, runtimes, libraries | `[[component]]` | 2.4 |
| App, engine and Paperboat versions; OS and CPU | `[origin]`, `[environment]` | 2.2 |
| The log and warnings | `log.csv` | 4.5 |
| Saved views | the kind's section (results: `[[results.view]]`) | 4.6 |
| Title and description | top-level `title`, `description` | the user's words |

### 4.1 Copies of the sources

- A writer copies every **plain-text** source into `sources/`, at the source's own path, up to
  **8 MiB in all** before zipping, by default: the limit is a setting a writer may raise (or lower).
  Past that, or for a binary source (a station's `station.wasm`, an FMU, a picture), the source is
  listed with its hash and size and `copied` left out. A source is plain text when it is valid UTF-8
  with no NUL byte (*settled in paperboat-ui#305*).
- A library (the Modelica Standard Library, a Julia package, a toolkit) is never copied: it is a
  `[[component]]`.
- A station's sources are its plain-text files from its `.pst` (`station.toml`, `descriptor.toml`,
  `main.cpp`, `domain/`, its Modelica), copied under `sources/<station path, less .pst>/`
  (`sources/stations/motor-msd/main.cpp`); the module is listed by its hash.
- A kind may set a lower default for its own files.
- A copy's media type, in its `[[part]]`, is by its extension: `.csv` `text/csv`, `.toml`
  `application/toml`, `.json` `application/json`, `.ndjson` `application/x-ndjson`, `.svg`
  `image/svg+xml`, any other `text/plain` (*settled in paperboat#511*).

### 4.2 Parameters and initial states

Every parameter the run used, every state's value at the start, every variable of a flow, every prop
of a station, each with its unit and where it is in the model. A kind holds them in a table (results:
`parameters.csv`).

### 4.3 Seeds

`[[seed]]`: each random source (`path`) and the seed it used (`value`), a drawn one too. A writer
whose random source draws its own seed (Simplicial's Random Number block with seed 0) MUST record the
seed it drew. `value` is an integer; a seed past TOML's 64-bit signed range is written as a string of
its decimal digits (`"18446744073709551615"`, *settled in paperboat#510*).

### 4.4 Versions and hashes

Every toolkit, package and runtime with its version and hash in `[[component]]`; the app, engine and
Paperboat versions in `[origin]`.

### 4.5 The log

`log.csv` with the columns `wall` (`time`), `t` (the run's time, a double, missing when none), `level`
(`info`, `warning`, `error`), `source` (a block, a model, a cell) and `text`. At most the first 10 000
lines and the last 1 000; a line between them (`level` `info`, `source` `log`) says how many were left
out. *Settled in paperboat-ui#305:* that line's `wall` is the first left-out line's, its `t` missing,
its `text` `<n> lines left out`.

### 4.6 Views

A view is what a viewer shows first: its name, mode, what it shows, its ranges and cursors. The kind
defines its keys; the first view is the default.

## 5. Rules for readers and writers

### 5.1 Unknown parts and keys are kept

A reader keeps every key, section, part, column and `extensions` entry it doesn't know. A writer that
rewrites a container (a title edited, a view saved, a subset exported) MUST copy what it doesn't know
as it was: the same key text, the same part bytes. Only what it changed, and the hashes and sizes of
parts it changed, differ. Since every writer writes the manifest canonically (2.7), the unknown keys
of a file a writer wrote come out as the same text. An export of a subset drops only what the subset
leaves out (for results: the tables and signals not shown) and keeps the rest.

### 5.2 Extensions

An app's own data goes in `[extensions.<app>]` in the manifest, or under `extensions/<app>/` among the
parts (listed in `[[part]]` like any, `role = "extension"`). Other apps keep it and ignore it; an
extension is never counted as unknown.

### 5.3 Newer versions

As the table in 2.1: a newer minor is read and its unknowns kept; a newer container major is refused,
naming the version needed; a newer kind major, or a kind the reader doesn't know, opens as a container
only.

### 5.4 Checking

A reader checks each part's hash when it reads it and says which part doesn't match; it still shows
what it can. A hash in a `writing` container is not checked.

### 5.5 Signatures, later

Not in 1.0. A later minor can add `signatures/`, each a detached signature of `manifest.toml` (which
holds every part's hash, so it covers them all), naming its key and its algorithm. Until then, nothing
in a container proves who made it.

### 5.6 Never inside

No key, token, password or credential, ever, in any part or key; no environment variable's value
unless the kind names it. A writer goes through every text it is given: the log's, the settings (`parameters.csv`),
the events, the cells of a text column, the manifest's, and each text part its app adds (`extensions/<app>/`). It
puts `[removed]` in place of each

- private key block (over as many log lines, or lines of a part, as it runs);
- token it knows by its prefix (GitHub, GitLab, OpenAI, Anthropic, AWS, Google, Slack, Stripe, Hugging Face, npm,
  PyPI, a JSON web token);
- password in a URL, and bearer token;
- value after `password=`, `passwd=`, `secret=`, `token=`, `api_key=` or `apikey=` (the last four from 8 characters);
- text whose name ends in one of those words, all of it: a parameter's value by its `name` or by a part of its `path`
  between dots (`mail_password.value`), an event's by the event's name, a cell by its column's id, a string of the
  manifest or of a JSON text by its key. A key `value` has the name that the `name`, `key` or `id` beside it says, else
  its table's own.

A text that is a JSON table or list (nested at most 200 deep) is gone through string by string, and keys by the rules
for a text; a string that held a secret is written again with `"`, `\` and the characters below U+0020 escaped (`\b`,
`\f`, `\n`, `\r`, `\t`, else `\u00xx`) and every other as itself, and the rest stays as it was spelt. A JSON text in a
string of one is one too, seven times over. Any other part is gone through line by line, so what is appended to one
is whole lines. An edit does the same with the texts it is given; an undo puts back what was there.

A text removed for its name, or found by its name in a JSON source, is followed for the rest of that file when it has
at least 8 characters, a letter (a to z) and a digit among them: in what the writer of a run is given after that, it is
`[removed]` wherever it stands, also inside a longer text, the longest one where two begin at a place. It is followed
into settings' values and descriptions, events' values and notes, the log's texts, text cells, the manifest's titles,
descriptions, notes, summaries and values (wherever in the manifest, whatever its order), and a part's strings and
lines. It is never taken out of what names things: ids, names, paths, units, types, hashes, times and the keys of a JSON
text; in a JSON text nor out of a string under `app`, `created`, `format`, `from`, `hash`, `id`, `ids`, `kind`, `name`,
`part`, `path`, `sha256`, `table`, `to`, `type`, `unit`, `version` or `wall`. A source that holds one is not copied.
What has no digit, or no letter, is not followed, so a password of letters only stays where it stands in a computed text.

An app that fills a setting from a variable whose name says it is a secret removes it there, whatever its value looks
like.

The log's last line then says how many (`level` `info`, `source` `log`, `text` `<n> secrets removed`,
`wall` the first such log line's, else `created`): those of the manifest as it is at the end, and those of a text column
as often as its cell, or what is written for it, changes.

A source that holds one is listed with its hash and not copied, and a line `<path> not copied: it holds what looks like
a secret` says so. In a program (`.c`, `.cc`, `.cpp`, `.h`, `.hpp`, `.jl`, `.js`, `.lua`, `.m`, `.mjs`, `.mo`, `.py`,
`.r`, `.rs`, `.ts`) only a value that is written out counts: one in quotes, a number, or one in a text that is in quotes
on its line. `password = input()`, `login(user, password=pw)`, `"password=" + pw` and one that begins with `$`, `{` or
`%` (`"password=$pw"`) are none.

(An edit mark's `by`, `user@host`, is the person's name on purpose: owner, 2026-12-14.)

### 5.7 Leaving a mark (1.1)

- A writer that changes a saved container (data, the title, the description, the views, an app's extension,
  an extra part) MUST add its mark (2.8) in the same rewrite, as one write and one rename (1.6), and write
  `version = "1.1"`. A writer that makes a file, or finishes a `writing` container, adds none: a file's making is
  in its `[origin]` and `[[source]]`. A rewrite that changes nothing adds none.
- **A subset** is a new file (a new `created`), made from part of another: it keeps every mark of the source,
  adds one with `what = "subset"` naming the source in `from`, and drops the `edits/` parts and the marks'
  `undo` keys, since what they replaced was in rows it no longer has (5.1's "drops only what the subset
  leaves out"). It keeps `[origin]`, `[[source]]` and the rest.
- What stays true: `[[source]]`, `[origin]` and the kind's record of the run keep what made the run. The part
  hashes change with the data, so a reader never says *bit-identical* of an edited part, unless an undo put it
  back (the part's hash is then the one in the mark's `before`).
- **An older reader** (container 1.0) keeps `[[edit]]` and the `edits/` parts as unknown, and says "made by a
  newer ...: 1 field not shown" (2.1). A library that rewrites such a file keeps them (5.1) and, not knowing
  1.1, adds no mark of its own: only apps that read through the service or a 1.1 library are held to this.

## 6. Kinds and extensions

Every new kind is `.pbr` unless its row says otherwise (owner, 2026-12-09): Paperboat's Files and the
Launcher read `kind` from the manifest to pick the icon and the app, and a reader knows every
container by its manifest whatever its extension, so a renamed file still opens.

| Kind | Extension | Spec |
| --- | --- | --- |
| results | `.pbr` | [results.md](results.md), 1.0 (its rules as data: [kinds/results.toml](kinds/results.toml)) |
| station | `.pst` (kept: already released) | later: the inside moves onto the container, the old `PACKAGE.json` written beside the manifest for one release |
| screenshot, hub, and any later kind | `.pbr` | later |
| visual | none for now (it lives inside its `.pst`) | later |
| output | none: a run card's output is the folder form in `.paperboat/out/` | later |

There is no report kind (owner, 2026-12-09): a report is a Malachite note that embeds `.pbr` files, and the report
someone reads is that note exported as HTML.

`.pbpkg` is not a container: it stays the released `tar.zst` package format.

## 7. Conformance

One fixture set, [conformance/](conformance/README.md), that every library (the kit's TypeScript, the
engine's C++, JulixBase's Julia, paperboat's Python) MUST pass byte for byte. Each case is a folder
(the folder form) and the same as a zip made by `scripts/pbr-fixtures.py`; expected values are written
as their IEEE 754 bits in hex, so no fixture depends on a language's own spelling. Each repository
keeps a copy with the paperboat commit it came from (`PIN`), and its CI fails when the copy differs
from the fixtures at that commit.

## Settled in paperboat#510

What the approved design left open, settled with the simplest answer that keeps its rules:

- The canonical manifest's exact form (2.7): key order, which tables get headers, blank lines,
  string escapes, `.0` on whole doubles.
- Case clashes are found by Unicode's default lower-case mapping (1.2).
- Zip entries after the manifest are in path order; every entry has the UTF-8 flag (1.5).
- A number's grammar on read, and rounding past the range to `Inf` and `0` (3.3).
- Every CSV row ends with `\n`; the empty string is the one other quoted case (3.1). A reader reads
  missing wherever it is (3.4).
- A last line without `\n` is cut in a `writing` container and whole in a `complete` one (1.6).
- A file taken out of a package is a source at `<package>/<inner path>` (2.3, 4.1).
- A seed past TOML's integer range is a string of digits (4.3).
- A kind the reader doesn't know opens as a container only, as a newer kind major does (2.1).
- The fixtures' layout (`read/`, `write/`) and their expected values' form ([conformance/README.md](conformance/README.md)).

Settled in paperboat#585 (the edit mark, owner's answers of 2026-12-14 in 2.8):

- A writer writes the lowest container version that has what the file uses (2.1).
- `origin.saved` is `user` or `auto`; a file without it is never deleted by retention (2.2).
- The mark's keys and their order, what the three loud and two quiet `what`s are, which marks show a file as
  Edited, and that meta marks in a row merge (2.8).
- Undo: which marks can be undone (in force), that an undo is a mark, and that nothing is deleted (2.8).
- What an edit keeps: `edits/<n>.ndjson`, the container's four objects, the manifest fragment, and the whole
  table kept once per table, by the first edit that replaces more than half of it; later edits and undos keep
  only replaced values (2.8; settled again in paperboat#593).
- A subset keeps the source's marks, drops `edits/` and their `undo` keys (5.7).

Settled in paperboat#511, by the Python library:

- A copied source's media type by its extension (4.1).

Settled in simplicial#464, by the C++ library:

- A C++ writer with no app of its own is a script whose `engine_version` names its compiler, `"c++ gcc 14.2.0"`
  (2.2).
- A reader without Unicode's tables (the engine's C++) checks that a path is UTF-8 but not that it is in NFC, and
  finds a case clash in ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic only (1.2). Every other rule of 1.2 it
  keeps.

Settled in paperboat-ui#305, by the TypeScript library (it takes the media type rule above too):

- A date and time's fraction of a second: none when zero, else milliseconds as three digits (2.7).
- An empty table keeps its header (2.7).
- A source is plain text when it is valid UTF-8 with no NUL byte (4.1).
- The log's line between its first and last lines: the first left-out line's `wall`, no `t`,
  `<n> lines left out` (4.5).

Settled in JulixBase.jl#22, by the Julia library:

- `[environment]` names the OS as paperboat's Python library does: `os` is `linux`, `darwin` or `windows` (Python's
  `platform.system()` in lower case), `os_version` the kernel's release (on Windows, its version) (2.2).
