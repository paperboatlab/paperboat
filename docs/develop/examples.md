# Write an example

An example shows what a package can do, ready to run. It is a folder with a file `example.toml`. The apps list it in their search, open it read-only, and copy it for whoever wants to change it. A check inside runs it without a window and tells you when a later change breaks it.

This page gives an example to the toolkit of [[develop/toolkits|Write a toolkit]]. A shaft turns, its encoder counts, and the block Encoder makes an angle of the counts.

## The folder

```text
labblocks/
  paperboat-package.toml
  engine/toolkit/labblocks/
  examples/01-shaft-angle/
    example.toml
    station.toml
    descriptor.toml
    station.py
    expected.json
```

`example.toml` says what the example is and how it is checked:

```toml
kind        = "simplicial"
app         = "simplicial"
name        = "01 Shaft angle"
description = "The counts of an encoder become the angle of its shaft"

[[check]]
run    = ["{simplicial}/bin/simplicial", "host", ".", "--run"]
output = "simplicial"
golden = "expected.json"
```

The rest of the folder belongs to the app:

| App | What the folder holds |
| --- | --- |
| Simplicial | A [[develop/stations\|station]] and, in its `descriptor.toml`, the flow it opens with |
| Julix | Scripts, such as `main.jl`, and the project files that name their packages |
| Articula | A model, `.mo` |
| Malachite | A hub |

Here, `paperboat new shaft-angle --python` made the station. Its one block is the shaft, with an encoder that counts 4096 steps in a turn:

```python
class Shaft:
    def __init__(self, speed=0.25):
        self.speed = speed  # turns per second

    def step(self, ctx, inputs):
        return {"counts": math.floor(4096 * self.speed * ctx["t"])}
```

In the flow, Shaft leads to Encoder, and Encoder to a Graph and to a Display with the id `angle`. A run lasts 5 seconds. The shaft makes 1.25 turns in that time, so the Display must end at 7.854 rad.

## Check it

A check compares a run with a file of known values, the *golden file*. For Simplicial, start it by hand: name the signals that count, and how far each may be off. The value can be anything for now:

```json
{ "status": "done", "signals": { "angle": [0, 0.001] } }
```

`--update` runs the example and fills in the values. Without a golden file it writes one with every signal, and you take out those that don't count. From then on, `check` compares with them:

```text
$ paperboat example check examples/01-shaft-angle --update
ok      /home/mei/labblocks/examples/01-shaft-angle (golden updated)
1 ok
$ cat examples/01-shaft-angle/expected.json
{
  "status": "done",
  "signals": {
    "angle": [7.853982, 0.001]
  }
}
$ paperboat example check examples/01-shaft-angle
ok      /home/mei/labblocks/examples/01-shaft-angle
1 ok
```

If somebody later changes the speed of the shaft to 0.3, the check says what is different, and ends with 1:

```text
$ paperboat example check examples/01-shaft-angle
FAIL    /home/mei/labblocks/examples/01-shaft-angle
        angle = 9.42478, expected 7.85398 ± 0.001
1 FAIL
```

When the new value is right, run `--update` again, read what changed in the golden file, and commit it together with the change that caused it.

## Put it into the package

An example is a part of the package like any other:

```toml
[[addon]]
kind   = "example"
name   = "01-shaft-angle"
source = { path = "examples/01-shaft-angle" }
```

Raise the version and update the package. The example is in Simplicial's search now, and in the list:

```text
$ paperboat package update labblocks
…
updated labblocks 0.1.1 → 0.1.2
$ paperboat example search encoder
EXAMPLE                   APP         NAME            DESCRIPTION
labblocks/01-shaft-angle  simplicial  01 Shaft angle  The counts of an encoder become …
$ paperboat example check --package labblocks
ok      labblocks/01-shaft-angle
1 ok
```

An installed example can't be changed. Its check runs in a copy that is removed afterwards, and `--update` works only in your own folder.

If an [[develop/package-index|index]] lists the package, the search also finds the example for people who don't have the package, and offers to install it.

## Check a script

An example for Julix has a script that writes its results into a file, and the check reads that file. Julix itself can't run without a window, so the computer that checks needs a `julia`. This is the check of the example that comes with JulixPlot:

```toml
[[check]]
requires = ["julia"]
build    = [["julia", "--project=.", "-e", "import Pkg; Pkg.instantiate()"]]
timeout  = 1800
run      = ["julia", "--project=.", "main.jl"]
output   = "toml"
file     = "out/results.toml"
golden   = "golden.json"
atol     = 1e-8
```

For such a check, the first `--update` writes the whole golden file.

## Every key of `example.toml`

| Key | What it says |
| --- | --- |
| `kind` | What it is: `simplicial`, `julix`, `modelica`, `malachite` or `hub` |
| `app` | The app that opens it. A hub opens in Malachite |
| `name` | The name that people see. A number in front gives the order |
| `description` | What it shows, in one line |
| `pending` | Optional: why it isn't ready. It is then left out of the lists and never run |

The first four are always needed. Each `[[check]]` has:

| Key | What it says |
| --- | --- |
| `run` | The command that runs the example. It must end with 0 |
| `output` | How its results are read: the next table |
| `golden` | The file with the known values |
| `file` | The file that the run writes |
| `vars` | Which results count. Without it, all |
| `atol`, `rtol` | How far a number may be off, absolute or as a part of the larger one |
| `tol` | Another absolute tolerance for single results: `tol = { x = 1e-3 }` |
| `build` | Commands to run before, one after the other |
| `requires` | Programs that must be there. Without them, the check is skipped |
| `dir` | The folder in which the commands run. Without it, the example's |
| `timeout` | Seconds for each command. Without it, 600 |
| `name` | What the check is called, if there are several |
| `pending` | Why this check can't run yet |

| `output` | What is compared |
| --- | --- |
| `simplicial` | What a run of Simplicial prints: its status, the last value of each signal, its log |
| `csv` | Columns of a CSV file with a header, such as OpenModelica writes |
| `json`, `toml` | Entries of a file, or of what the command prints if there is no `file` |
| `exit` | Nothing. The check passes when every command ends with 0 |

- **Tolerances of Simplicial's signals** stand in the golden file, as above. `atol` and `rtol` are for the other three.
- **`logs`** in a golden file for Simplicial lists pieces of text that the log must contain.
- **Paths** in `dir`, `file` and `golden` lead to something inside the example. Others are refused.

### Words in a command

A command is a list of words and runs without a shell. A name in braces is filled in:

| Word | What it stands for |
| --- | --- |
| `{simplicial}`, `{julix}`, … | The folder of the installed app, or of a checkout that `$SIMPLICIAL_DIR` names |
| `{example}`, `{dir}` | The folder of the example, and the one the check runs in |
| `{repo}` | The folder that holds the group of examples |

If the app isn't there, or has no such file, the check is skipped and says why.

## Check many at once

```sh
paperboat example check examples                 # every example in a folder
paperboat example check julix/01-numerics        # an installed one, by its name in the list
paperboat example check --package labblocks      # all of a package
```

Each check prints `ok`, `FAIL`, `skip` or `pending`, and only `FAIL` makes the command end with 1. With `--strict` a skipped check fails too, which is right for a server where all the tools are installed. `--json` prints the result of every check for a program, and `--list` only what there is.

## See also

- **Topics:** [[guides/packages/examples|Open an example]]
- **Examples:** [[tutorials/index|Tutorials and examples]]
- **Reference:** [[reference/commands/examples|Commands for examples]], [[develop/packages|The package file]]
- **For developers:** [[develop/toolkits|Write a toolkit]], [[develop/stations|Write a station]]
