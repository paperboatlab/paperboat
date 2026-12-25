# Commands for results files

Look into the results of runs, change them, and turn them into other formats. [[guides/terminal/check-results|Work with results files]] goes through an example.

## pbr inspect

Shows what a results file holds and what made it.

```sh
paperboat pbr inspect <file.pbr>
```

```text
$ paperboat pbr inspect runs/speed.pbr
runs/speed.pbr: Paperboat results (results 1.0, container 1.0), complete, …
created: 2026-12-24T20:58:52Z by simplicial …
source: speed.psf (current)

PART                                    TYPE              ROLE        BYTES  HASH
events.csv                              text/csv          events      42     ok
parameters.csv                          text/csv          parameters  959    ok
sources/speed.psf                       text/plain        source      1877   ok
tables/main.csv                         text/csv          table       14096  ok
…
```

The word after **source** is *current*, *stale* when the file has changed since the run, or *missing*. For a file that was changed, the edits are listed at the end.

## pbr check

Compares every part of the file with its checksum, and the file with its specification.

```sh
paperboat pbr check <file.pbr>
```

```text
$ paperboat pbr check runs/speed.pbr
runs/speed.pbr: ok
```

It ends with exit code 1 if something is wrong.

## pbr find

Lists the results files in a folder, the newest first. Without a folder it takes the one you are in.

```sh
paperboat pbr find [<folder>] [options]
```

| Option | What it does |
| --- | --- |
| `--deep` | Looks in the folders below, too |
| `--app <app>` | Only files that this app wrote |
| `--source <path>` | Only files that were made from this flow or script |
| `--state <state>` | `complete`, `writing` for a run that goes on, or `stopped` for one that broke off |
| `--since <time>`, `--until <time>` | Only files made in this time, such as `2026-12-24T00:00:00Z` |
| `--edited` | Only files whose data was changed |
| `--kind <kind>` | Only this kind of `.pbr` file. At present all are `results` |

```text
$ paperboat pbr find runs
FILE            STATE     CREATED               APP         TITLE
runs/bench.pbr  complete  2026-12-24T20:58:53Z  paperboat   0.5 V on the bench
runs/speed.pbr  complete  2026-12-24T20:58:52Z  simplicial
```

A run that another computer writes into a shared folder has a dash under **STATE**, because nobody can tell from here whether it goes on.

## pbr export

Writes signals into a file for another program.

```sh
paperboat pbr export <file.pbr> [options]
```

| Option | What it does |
| --- | --- |
| `--out <file>` | The file to write. Its ending chooses the format: `.csv`, `.mat` for MATLAB, or `.pbr`. Without it, CSV goes to the terminal |
| `--as csv\|mat\|pbr` | Chooses the format instead |
| `--signals <names>` | Only these signals, with commas between them |
| `--from`, `--to` | Only this part of the time, in the unit of the file |

```text
$ paperboat pbr export runs/speed.pbr --signals scope-1.b --from 1 --to 3 --out runs/step.csv
runs/step.csv: 4579 bytes
```

## pbr convert

Makes a results file from a CSV file, or from a `.mat` file of OpenModelica or Dymola.

```sh
paperboat pbr convert <file> [--out <file.pbr>] [--init <_init.xml>] [--title <text>]
```

```text
$ paperboat pbr convert data/step.csv --out runs/bench.pbr --title "0.5 V on the bench"
runs/bench.pbr: made of data/step.csv
```

The first column of a CSV file is the time. A unit in brackets at the end of a heading becomes the unit of that signal, as in `level (cm)` or `level [cm]`. Leave a space before a square bracket, because `x[1]` is a name.

The results file gets the same name as its source, with the ending `.pbr`, and lies beside it, unless `--out` says otherwise. `--title` gives it another title than that name. `--init` names the `_init.xml` file that OpenModelica writes beside its results. It has the units and tells parameters from signals.

## pbr edit

Changes a results file, and leaves a mark in it that says what was changed, when and by whom: your user name and the name of your computer. The mark goes with the file.

```sh
paperboat pbr edit <file.pbr> --title <text>
paperboat pbr edit <file.pbr> --description <text>
paperboat pbr edit <file.pbr> --ops <file.json>
paperboat pbr edit <file.pbr> --undo [<edit>]
```

| Option | What it does |
| --- | --- |
| `--title`, `--description` | Changes the title or the description |
| `--ops <file.json>` | Changes the data, by a list of steps in a file |
| `--undo` | Takes back the last change, or the one with this number |
| `--note <text>`, `--summary <text>` | Goes into the mark |

```text
$ paperboat pbr edit runs/speed.pbr --title "First controller, kp = ki = 0.1"
runs/speed.pbr: edit 1 (meta) Changed title
```

The steps for `--ops` are described in the [specification](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/api.md).

## pbr kinds

Lists the kinds of `.pbr` file that Paperboat knows, and the app that opens each.

```sh
paperboat pbr kinds
```

```text
KIND     VERSION  EXTENSION  LABEL              OPENS
results  1.1      .pbr       Paperboat results  origin
```

*origin* is the app that wrote the file.

## See also

- **Topics:** [[guides/terminal/check-results|Work with results files]]
- **Concepts:** [[concepts/results|Results files]]
- **For developers:** [[develop/results|Results in Python and C++]]
- **Reference:** [[reference/commands|All commands]]
