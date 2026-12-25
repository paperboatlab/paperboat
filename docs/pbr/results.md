# The results kind, version 1.1

One results file for every app: a run from Simplicial, an Articula simulation and a Julia or Python
script all write it; Julix opens it as variables, Malachite shows it in a note, and every app plots it
with the kit's `ResultsPlot`. It is the `results` kind of the [Paperboat container](container.md),
`.pbr`, a zip of plain text; unzipped, the same files in a folder are a valid results file too.
Approved by the owner on 2026-12-09 (paperboat#500). Everything the container says (the two forms,
paths, encodings, the manifest's common sections, the CSV dialect, the number spelling, what is kept
on rewrite, the stale rule) holds; this page is only what the results kind adds.

**1.1** (owner, 2026-12-14; paperboat#597) adds what a standalone or recorded time series needs: a
signal's optional `start_date` and `labels`, and `events.csv`'s optional `signal` column for per-signal
events. Nothing 1.0 means is changed: a 1.0 file is a valid 1.1 file, and a writer writes the **lowest**
`kind_version` that has everything the file uses (`"1.0"` when no signal has `start_date` or `labels`
and `events.csv` has no `signal` column, `"1.1"` when any of them is used).

## On disk

```
runs/motor-step.pbr          a Paperboat container, kind "results"
├── manifest.toml            the manifest, the first entry, stored
├── tables/
│   ├── main.csv             one table per time base: t, then its signals
│   ├── ctrl.csv             a second rate (a discrete controller at 1 ms)
│   └── modes.csv            discrete changes: a row only when a value changes
├── events.csv               t, kind, name, value, note (and optional signal in 1.1)
├── parameters.csv           kind, name, value, type, unit, path, description
├── log.csv                  wall, t, level, source, text (container.md 4.5)
└── sources/                 copies of what made the run, plain text (container.md 4.1)
    ├── flows/motor-control.psf
    └── stations/motor-msd/  the station's own text files, from its .pst
        ├── station.toml
        └── main.cpp
```

The part roles: `table` (a table under `tables/`, or wherever its `[[results.table]]` says), `events`
(`events.csv`), `parameters` (`parameters.csv`), and the container's `source`, `log`, `extension` and (1.1)
`undo`. The kind's rules as data, for the service, every library and the kit, are in
[kinds/results.toml](kinds/results.toml).
Every part is text: **a results file never carries a binary part**; a binary file that made the run
(the station's module, an FMU) is a `[[source]]` listed by its hash and size, not copied.

## What manifest.toml holds for results

The container's common sections (`kind = "results"`, `kind_version = "1.0"` or `"1.1"`, the lowest
that has everything the file uses), then the `[results]` section, its keys in this order:

```toml
[results]
model = "MotorMSD"                      # optional: the class or system simulated
guaranteed = true                       # the run is covered by the bit-identity guarantee; default false
reference = true                        # optional: a reference result others are compared to
tolerance = { rtol = 1e-9, atol = 1e-12 }  # with reference: how close a run must be

[results.run]
id = "r-20261209-1442-7f3a"
status = "finished"                     # running | finished | stopped | failed
started = 2026-12-09T14:42:07Z
finished = 2026-12-09T14:42:09Z
start = 0.0                             # sim time, in the time base's unit
stop = 5.0

[results.solver]                        # as the app names them, the defaults written out; unknown keys are kept and shown
name = "rk45"
rtol = 0.000001
atol = 1e-8
dt = 0.001
max_step = 0.01

[[results.table]]
id = "main"
part = "tables/main.csv"
kind = "variable"                       # variable (the solver's steps) | fixed | changes (a discrete signal's)
unit = "s"                              # optional: the t column's unit, s by default
dt = 0.001                              # fixed only: a hint, the t column is still written, exactly
rows = 5012                             # the rows below the header; absent while writing

[[results.signal]]
id = "motor.w"                          # the column's header in its table; unique in the file
table = "main"
name = "Motor speed"                    # what a legend says
unit = "rad/s"                          # SI or Modelica's unit string
display_unit = "rpm"                    # optional
path = "motor.inertia.w"                # where it is in the model
description = "The rotor's speed"       # optional
type = "f64"                            # f64 | i64 | bool | text; default f64
interpolation = "linear"                # linear | hold | none; default linear
shape = [3]                             # optional: a vector or a matrix (below)
labels = ["x", "v", "a"]                # optional (1.1): element names of a vector or matrix, row-major
start_date = 2026-12-14T09:00:00Z       # optional (1.1): RFC 3339 UTC time that t counts from
tolerance = { atol = 1e-9 }             # optional, with reference

[[results.view]]                        # optional, any number: the first is what a viewer shows first
name = "Speed and command"
mode = "time"                           # time | xy | fft
signals = ["motor.w", "ctrl.u"]
x = [0.8, 1.6]                          # absent: the whole run
y = { "rad/s" = [0.0, 60.0] }           # optional: a range per axis, keyed by the axis' unit
cursors = [1.0, 1.2]
display_units = { "motor.w" = "rpm" }
hidden = ["ctrl.u"]                     # in the view's signals but not drawn
```

- In a canonical manifest (container.md 2.7) `[results]`'s own keys come first, then `[results.run]`,
  `[results.solver]`, every `[[results.table]]`, every `[[results.signal]]`, every `[[results.view]]`;
  `tolerance`, `display_units`, `y` and the like are inline. A `[results]` with no key of its own gets
  no `[results]` line.
- `[results]` is required, with at least one table and one signal in a complete file. The primary
  source, the one that decides stale (container.md 2.3), is the first `[[source]]` whose `role` is
  `flow`, `model`, `script` or `cell`.
- `guaranteed`: no input outside the module (no Julia callback inputs), so two apps that compute the
  run give byte-identical tables and equal hashes.
- `[results.solver]` holds every setting under the name the app gives it; a reader shows the keys it
  doesn't know as they are.

## The tables

The CSV dialect, the headers, the number spelling and missing values are the container's
(container.md 3). For results:

- **A time base per table.** Each table's first column is `t`, exactly as the solver stepped: a
  variable-step run writes its steps (`variable`), a multirate flow writes each rate's own table
  (`fixed`, with its `dt`), a discrete signal that changes rarely gets a `changes` table (a row only
  when a value changes). The columns after `t` are its signals', in the order of its
  `[[results.signal]]` entries.
- **Vectors and matrices.** A signal with `shape` has one column per element, its id and the
  element's 1-based index in brackets: `pos[1]`, `pos[2]`, `pos[3]` for `shape = [3]`; a matrix
  row-major, `R[1,1]`, `R[1,2]`, `R[2,1]`, `R[2,2]` for `[2, 2]` (quoted in the header: it holds a
  comma). A signal's id holds no bracket. In 1.1, a signal with `shape` MAY also carry `labels`: an
  array of non-empty element names in the same row-major order, one per element (its length equals the
  product of `shape`). The CSV column headers stay `id[1]`, `id[1,2]`, … so 1.0 readers read the
  signal unchanged; when `labels` is absent, elements are named by their column ids.
- **Calendar start (1.1).** A signal MAY carry `start_date`: an RFC 3339 UTC date-time
  (container.md 2.7) that the signal's `t` counts from (in its table's time unit, seconds by default).
  When absent, times are relative only.
- **Interpolation.** `linear` between samples; `hold` keeps a value until the next (a discrete signal,
  drawn as stairs); `none` is samples only. A `changes` table's signals are `hold`.
- **Events** at the same `t` write two rows, the left limit then the right (as OpenModelica does).
- **Missing** (an empty cell) is written only where a writer has no sample: a signal that starts late.
- **NaN** is canonical, no sign or payload: a guaranteed run computed by Simplicial and by Julix gives
  byte-identical tables, and equal hashes in the manifest.
- `i64` as digits, `bool` as `0` and `1`, `text` as a cell.

### events.csv

`t,kind,name,value,note` (or `t,kind,name,value,note,signal` in 1.1 when any event belongs to a
signal): one row per event, in time order, for the viewer's markers. `t` a double; `kind` one of
`crossing` (a zero crossing), `when` (a `when` clause or a sampled clock), `mode` (a mode switch),
`stop` (the run's end or a stop block), or a later kind a reader shows by its name; `name` what fired
(`ball.hit`); `value` text, optional (the new mode); `note` text, optional; `signal` (1.1) optional,
the `id` of the `[[results.signal]]` the event belongs to, or empty (missing) for a run-wide event.
When no event belongs to a specific signal, a writer omits the `signal` column so a plain 1.0 file
stays 1.0.

### parameters.csv

`kind,name,value,type,unit,path,description`: every parameter, initial state, flow variable, station
prop and setting the run used, with the value it ran with, not only those changed. `kind` is
`parameter`, `initial` (a state's value at `start`), `variable` (a flow's variable), `prop` (a
station's prop) or `setting`; `value` is spelt as its `type` says (`f64`, `i64`, `bool`, `text`,
container.md 3.3); `unit`, `path` and `description` are optional. The `type` column, beside the
design's six, is *settled in paperboat#510*: without it a text value `1` and the number 1 would read
the same.

### log.csv

As the container's (container.md 4.5): what the run said, its messages, warnings and errors, in order.

## What made the run

As the container's places (container.md 4): the flow's `.psf`, the model's own `.mo` files, the
script, and the station's text files taken out of its `.pst` under `sources/`; every parameter in
`parameters.csv`; every solver setting in `[results.solver]`; every seed in `[[seed]]`; the toolkits,
the station module, the Julia packages, OpenModelica and its libraries, Python and its packages in
`[[component]]`; the versions and the machine in `[origin]` and `[environment]`; the views in
`[[results.view]]`; the user's title and description. The station's module is listed by its hash and
never copied (owner, 2026-12-09).

## Writing and reading

- **While it runs:** the container's writing rule (container.md 1.6): `state = "writing"` and
  `status = "running"`, rows appended and flushed, then the manifest rewritten, zipped and renamed in
  one step. A crash leaves the folder, a valid results file, which the apps show as stopped where it
  stopped (its last whole row).
- **Large runs:** the format keeps every row it is given, no thinning. A reader reads row by row,
  never the whole file at once; a viewer thins for the screen, never the data.
- **Newer files:** a `kind_version` minor may add a key, a part, a column, a signal `type` or a table
  `kind`. An older reader reads a table of a kind it doesn't know as any table (its `t` is still a time
  base), skips a signal whose `type` it doesn't know, and keeps every column no signal names; it
  counts them all in its "not shown" line.

## Edits (container 1.1)

The container's edit mark (container.md 2.8, 5.7) is what keeps a results file honest when its data is edited.
This kind adds what the mark means for tables, signals and parameters. Edits alone keep `kind_version` as it
was (`"1.0"` when the file uses no 1.1 results key): edits add no key to `[results]`; a results file with
marks is `version = "1.1"` in the container.

**Which edits are data.** Parts whose role is `table`, `events` or `parameters` are data (`data_roles` in
[kinds/results.toml](kinds/results.toml)); so are a signal added or removed and a signal's `unit` changed. A
`name`, `display_unit` or `description` of a signal, the title, the description, `[[results.view]]` and
`[extensions.*]` are `meta`; an extra part (`note`, `attachment`) added or removed is `parts`. One call that
changes both data and something quieter is one `data` mark. `guaranteed` stays a fact about the run, so a viewer
says "computed by a guaranteed run, edited since"; `[[source]]`, `[origin]` and `[results.run]` are never changed
by an edit.

**The operations** an edit is made of (the API's `POST edit` takes them, [api.md](api.md); a library alone does
the same). A table is named by its id, a column by its header (`motor.w`, `pos[2]`), a row by its 0-based index
below the header, or a time range `from` to `to` (inclusive), which selects every row in it:

| Op | Changes | Words in `summary` |
| --- | --- | --- |
| `set` (`table`, `column`, rows or `from`/`to`, `values` one for each row, or `value`) | cells | `Set 3 values of motor.w` |
| `clear` (`table`, `column`, rows or `from`/`to`) | cells to missing | `Cleared 2 values of motor.w` |
| `delete_rows` (`table`, rows or `from`/`to`) | rows removed; the table's `rows` | `Deleted 4 rows of main` |
| `add_signal` (`table`, `signal`: its `[[results.signal]]` entry, `values` one for each row) | a column (a vector's or matrix's element columns, in order) at the end, and its entry | `Added signal motor.i2` |
| `remove_signal` (`signal`) | its column or columns, and its entry | `Removed signal motor.i2` |
| `set_signal` (`signal`, any of `name`, `unit`, `display_unit`, `description`) | the entry | `Changed name, unit of motor.w` (the keys in the order `name`, `unit`, `display_unit`, `description`) |
| `set_parameter` (`name`, `value`) | the `value` cell of that row of `parameters.csv` | `Set parameter J` |
| `put_part` (`path`, `type`, `role`, `text`), `remove_part` (`path`) | an extra part; `role` one of the kind's `extra_roles` | `Added part notes/spike.md`, `Replaced part …`, `Removed part …` |

An op's values are the table's own: a number as the column's type says (container.md 3.3), `null` for missing; an
edit never changes a `t` column and never makes a table's rows out of time order. An op that selects no row,
names a row twice, or puts or removes a part the edit already changed can't apply; a `set_signal` with an empty
value removes the key. Only the keys that differ once every op is made are named. An edit that leaves everything as it
was leaves no mark. One of only quiet changes is
`parts` when it adds, replaces or removes an extra part, else `meta`; a `meta` edit with a `summary` of its own is
a mark of its own. A `summary` the caller doesn't
give is the words above, `1 value` for one and `n values` for more, the ops' words joined with `; `. A `meta` mark's
is `Changed ` and what it changed, joined with `, `: `title`, `description`, `views`, `<app> extension`, `name of
motor.w` (a merged mark names each once, in the order first changed). A subset's is `Subset of <path>: <signal
ids, joined with ", ">`, then `; t <from> to <to>` when it has a range, then `; no parameters` when it left
`parameters.csv` out, or `; fewer parameters` when it dropped only some of its rows. An undo's is `Undid edit <n>`.

**The marks' spans** (`spans`): for each table an edit changed, from the smallest to the largest `t` among the rows
it changed, replaced, deleted or put back (read from the rows as they were for a deleted row, else as they are
after). An edit that adds or removes a signal changes every row of its table. A table with no rows has none.

**What an edit keeps.** A replaced or removed extra part is kept in `edits/<n>/<its path>` and put back by a
`put`. The undo records (container.md 2.8) in `edits/<n>.ndjson`, written in the reverse order
of the ops they put back; a table kept whole has its one `restore` after the others, and the `manifest` record
comes last. The records of this kind, every `part` a table's or `parameters.csv`'s path, cells as the column's text
(a double spelt as container.md 3.3), `null` for a missing cell, `""` for an empty text. A list of rows (`rows`
of `cells`, `at`, `rows` of `delete`) writes a run of three or more consecutive rows as `[first,last]` and
shorter runs as plain numbers, so `[0,[3,9],12]`; `was` and `rows` hold one entry for each row of the list
expanded, in order:

| Record | Puts back |
| --- | --- |
| `{"do":"cells","part":P,"column":C,"rows":[i,…],"was":[cell,…]}` | those cells of column `C`, rows ascending |
| `{"do":"rows","part":P,"at":[i,…],"rows":[[cell,…],…]}` | rows deleted: row `r` is inserted so it has index `at[r]`, `at` ascending; each row is every column's cell in the header's order |
| `{"do":"delete","part":P,"rows":[i,…]}` | removes rows an undo put back (the redo of `rows`) |
| `{"do":"column","part":P,"column":C,"at":k,"was":[cell,…]}` | a removed column, at header position `k` (`t` is 0), every row's cell |
| `{"do":"drop","part":P,"column":C}` | removes an added column |

and the container's `restore`, `put`, `remove` and `manifest`. The fragment a data edit keeps is `results.table`
when a table's `rows` changed and `results.signal` when an entry was added, removed or changed, each whole;
a meta edit's is the keys it changed (`title`, `description`, `results.view`, `extensions.<app>`). **More than
half, once:** the first edit that replaces more than half of the cells of a table (rows before the edit times its
columns other than `t`; each cell counted once) keeps that table whole in `edits/<n>/<its path>`, one `restore` in
place of that table's other records (`write/edit-whole`), when the edit leaves the table's rows and columns as
they were (no `delete_rows`, `add_signal` or `remove_signal` on it) and no earlier record already restores that
part. Any other edit of the table, however much it replaces, keeps only the replaced values (`write/edit-data`,
`write/edit-twice`: a second large edit of a table already kept whole). An undo keeps values only: undoing a
`restore` puts the kept copy back and keeps, as `cells` records, the cells that differ from it, so the redo is
small when the edits since changed little (`write/undo-whole`). At most one `restore` of a part in a file.

**A subset** (a new file from a file: some signals, a time range, with the parameters or without) that leaves
nothing out is a copy, with no mark of its own. One that does is made like this:
every table with a kept signal is kept with `t` and the kept signals' columns in their order, and its rows with
`from <= t <= to` (all rows without a range); a table with none is left out with its part; `rows` is the new count.
`events.csv` keeps its rows in the range (and when it has a `signal` column, leaves out per-signal events whose
`signal` is not among the kept signals; run-wide events with no `signal` stay), `parameters.csv` stays unless the
subset says without, all of it or the rows of some kinds, and `log.csv`,
`sources/`, `[[source]]`, `[[component]]`, `[[seed]]` and the rest stay as they are (a `[results.run]`
the file has gets the range as its `start` and `stop`; a file without one gets none). A view keeps the kept signals
in `signals`, `hidden` and `display_units`, and goes if none is left. The mark is `what = "subset"`, `spans` the
range for each table kept (none without a range), the source's marks are kept without their `undo` (container.md 5.7),
and `created` is the subset's own time (`write/subset`).

**Reading an edited file.** A viewer shows the **Edited** chip (container.md 2.8) and lists the marks, newest first,
by `by`, `app`, `at`, `summary` and `note`; with Undo where the mark may be undone and the file written. It shades
the data marks' `spans`. A table whose hash is not the one in its first mark's `before` is never *bit-identical* to
another run. `paperboat pbr check` gives an edited file a note, not an error.

## Settled in paperboat#510

- `parameters.csv` has a `type` column.
- `[[results.table]]` has an optional `unit` for its `t`; `rows` is absent while writing.
- `[[results.signal]]` has an optional `description`; `type` defaults to `f64`, `interpolation` to
  `linear`.
- The element columns of a vector or matrix (`pos[1]`, `R[1,2]`), 1-based.
- The event kinds' words (`crossing`, `when`, `mode`, `stop`); `events.csv`'s `value` is text.
- The primary source's roles; `[results]` with no key of its own has no line.
- A reader of 1.0 reads a table of an unknown kind and skips a signal of an unknown type.
- A view's `y` is a range per axis, keyed by the axis' unit (one axis per unit, the Scope's rule).

## Settled in paperboat#585

- Results stays 1.0; what the edit mark means for tables, signals and parameters is the section "Edits".
- The operations, their words in `summary`, which are data (a signal's `unit`) and which are `meta`
  (its `name`, `display_unit` and `description`).
- The undo records `cells`, `rows`, `delete`, `column` and `drop`, how the "more than half" rule counts and that
  it keeps a table whole once (paperboat#593), and the compact row lists.
- A subset's rows (`from <= t <= to`), tables, parameters and views.

## Settled in paperboat#597

- Results 1.1 adds `[[results.signal]]`'s `labels` and `start_date`, and `events.csv`'s optional `signal`
  column. A writer writes the lowest `kind_version` that has everything the file uses (`"1.0"` without them,
  `"1.1"` with any of them).
- In a canonical manifest, `labels` and `start_date` follow `shape` and precede `tolerance`.
- `labels` requires `shape`, holds one non-empty string per element in row-major order, and leaves CSV column
  headers unchanged (`id[1]`, `id[1,2]`, …).
- `start_date` is an RFC 3339 UTC timestamp (container.md 2.7).
- `events.csv` adds `signal` as a 6th column (`t,kind,name,value,note,signal`) only when at least one event
  belongs to a signal; run-wide events leave the cell empty; a subset drops per-signal events of dropped
  signals.
