# Work with results files

A results file, `.pbr`, holds the signals of a run together with what made them: the flow, its parameters, the log. Simplicial and Julix write one when you save a run. In a terminal you can look into it, check it, turn it into CSV, and find the one you need among many.

The example is the run of the motor in [[workflows/model-to-flow|Run a model from Articula in a flow]]:

```sh
paperboat run speed.psf --results runs/speed.pbr
```

## See what is in it

```text
$ paperboat pbr inspect runs/speed.pbr
runs/speed.pbr: Paperboat results (results 1.0, container 1.0), complete, zip, 19453 bytes
created: 2026-12-24T20:58:52Z by simplicial …
source: speed.psf (current)

PART                                    TYPE              ROLE        BYTES  HASH
events.csv                              text/csv          events      42     ok
log.csv                                 text/csv          log         263    ok
parameters.csv                          text/csv          parameters  959    ok
sources/arm-motor/modelica/ArmMotor.mo  text/plain        source      452    ok
sources/speed.psf                       text/plain        source      1877   ok
tables/main.csv                         text/csv          table       14096  ok
…
```

The file has a copy of everything that led to the run, down to the Modelica text of the motor. *current* means that `speed.psf` on your disk is still the flow that made these results. After a change it says *stale*.

## Get the numbers out

```text
$ paperboat pbr export runs/speed.pbr --out runs/speed.csv
runs/speed.csv: 14100 bytes
```

The first lines of the CSV file:

```text
t (s),scope-1.a,scope-1.b
0,0,0
0.01,0,0
```

Each column is one input of the flow's Scope. `scope-1.a` is the speed that was asked for and `scope-1.b` the speed of the arm:

![[speed.csv]]

Name a file that ends in `.mat` to get one for MATLAB. To take less than everything, name the signals and the time:

```sh
paperboat pbr export runs/speed.pbr --signals scope-1.b --from 1 --to 3 --out runs/step.csv
```

## Make one from other data

`pbr convert` turns a CSV file into a results file, so that Julix and Simplicial can use a measurement like a run. The first column is the time. Write the unit of a signal in brackets behind its name, `level (cm)` or `level [cm]`, and the results file has it too.

```text
$ paperboat pbr convert data/step.csv --out runs/bench.pbr --title "0.5 V on the bench"
runs/bench.pbr: made of data/step.csv
```

It reads the `.mat` files of OpenModelica and Dymola as well.

## Find one among many

```text
$ paperboat pbr find runs
FILE            STATE     CREATED               APP         TITLE
runs/bench.pbr  complete  2026-12-24T20:58:53Z  paperboat   0.5 V on the bench
runs/speed.pbr  complete  2026-12-24T20:58:52Z  simplicial
```

A run that isn't finished says *writing* while it goes on, and *stopped* when it broke off.

Without a folder the command looks in the one you are in, and with `--deep` in the folders below as well. `--app simplicial` and `--since 2026-12-01T00:00:00Z` shorten the list.

## Give it a title

```text
$ paperboat pbr edit runs/speed.pbr --title "First controller, kp = ki = 0.1"
runs/speed.pbr: edit 1 (meta) Changed title
```

Every change leaves a mark in the file, with the time, your user name and the name of your computer, so that a reader can see that somebody touched it. `pbr inspect` lists the marks. `paperboat pbr edit runs/speed.pbr --undo` takes the last change back.

The marks go with the file: whoever gets it can read both names. When a guest changes a file in a [[guides/hubs/share|shared hub]], the mark has the name that they gave at sign-in, and the name of the computer that shares the hub.

## Check that it is intact

`paperboat pbr check` compares every part with its checksum. For a good file it says *ok*. For one that was damaged on the way it names the part and ends with exit code 1:

```text
$ paperboat pbr check runs/broken.pbr
error invalid: manifest.toml: its bytes don't match the zip's CRC or size
runs/broken.pbr: not ok
```

## See also

- **Topics:** [Save results](pb:julix/guides/share/save-results), [Record and play back signals](pb:simplicial/guides/see-results/record-and-play-signals)
- **Concepts:** [[concepts/results|Results files]]
- **Reference:** [[reference/formats|File formats]]
