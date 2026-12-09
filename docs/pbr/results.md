# The results kind, version 1.0

One results file for every app: a run from Simplicial, an Articula simulation and a Julia or Python
script all write it; Julix opens it as variables, Malachite shows it in a note, and every app plots it
with the kit's `ResultsPlot`. It is the `results` kind of the [Paperboat container](container.md),
`.pbr`, a zip of plain text; unzipped, the same files in a folder are a valid results file too.
Approved by the owner on 2026-12-09 (paperboat#500). Everything the container says (the two forms,
paths, encodings, the manifest's common sections, the CSV dialect, the number spelling, what is kept
on rewrite, the stale rule) holds; this page is only what the results kind adds.

## On disk

```
runs/motor-step.pbr          a Paperboat container, kind "results"
├── manifest.toml            the manifest, the first entry, stored
├── tables/
│   ├── main.csv             one table per time base: t, then its signals
│   ├── ctrl.csv             a second rate (a discrete controller at 1 ms)
│   └── modes.csv            discrete changes: a row only when a value changes
├── events.csv               t, kind, name, value, note
├── parameters.csv           kind, name, value, type, unit, path, description
├── log.csv                  wall, t, level, source, text (container.md 4.5)
└── sources/                 copies of what made the run, plain text (container.md 4.1)
    ├── flows/motor-control.psf
    └── stations/motor-msd/  the station's own text files, from its .pst
        ├── station.toml
        └── main.cpp
```

The part roles: `table` (a table under `tables/`, or wherever its `[[results.table]]` says), `events`
(`events.csv`), `parameters` (`parameters.csv`), and the container's `source`, `log` and `extension`.
Every part is text: **a results file never carries a binary part**; a binary file that made the run
(the station's module, an FMU) is a `[[source]]` listed by its hash and size, not copied.

## What manifest.toml holds for results

The container's common sections (`kind = "results"`, `kind_version = "1.0"`), then the `[results]`
section, its keys in this order:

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
  comma). A signal's id holds no bracket.
- **Interpolation.** `linear` between samples; `hold` keeps a value until the next (a discrete signal,
  drawn as stairs); `none` is samples only. A `changes` table's signals are `hold`.
- **Events** at the same `t` write two rows, the left limit then the right (as OpenModelica does).
- **Missing** (an empty cell) is written only where a writer has no sample: a signal that starts late.
- **NaN** is canonical, no sign or payload: a guaranteed run computed by Simplicial and by Julix gives
  byte-identical tables, and equal hashes in the manifest.
- `i64` as digits, `bool` as `0` and `1`, `text` as a cell.

### events.csv

`t,kind,name,value,note`: one row per event, in time order, for the viewer's markers. `t` a double;
`kind` one of `crossing` (a zero crossing), `when` (a `when` clause or a sampled clock), `mode` (a
mode switch), `stop` (the run's end or a stop block), or a later kind a reader shows by its name;
`name` what fired (`ball.hit`); `value` text, optional (the new mode); `note` text, optional.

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
  `kind`. A 1.0 reader reads a table of a kind it doesn't know as any table (its `t` is still a time
  base), skips a signal whose `type` it doesn't know, and keeps every column no signal names; it
  counts them all in its "not shown" line.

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
