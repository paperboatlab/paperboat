# Use the command line

The command `paperboat` does in a terminal what the Launcher does in its window. It is handy when your hands are on the keyboard anyway, on a computer that you reach over SSH, and in a script.

## Type a command

A command has two words, a thing and what to do with it: `app open`, `hub list`, `package install`. Then come names, and options that begin with `--`.

```text
$ paperboat app open julix ~/pendulum
started julix-30473 on /home/mei/pendulum · http://127.0.0.1:30473/
$ paperboat session list
SESSION      APP    URL                      UP  FOLDER
julix-30473  julix  http://127.0.0.1:30473/  1m  /home/mei/pendulum
$ paperboat session stop julix-30473
stopped julix-30473
```

These cover most days:

| To | Type |
| --- | --- |
| Open an app on a folder | `paperboat app open julix ~/pendulum` |
| See which apps are open | `paperboat session list` |
| See what is computing, and for whom | `paperboat runtime ps` |
| Install a package | `paperboat package install control` |
| Make a hub | `paperboat hub new "Furuta Lab"` |
| Go back in a hub's history | `paperboat hub history "Furuta Lab"` |
| Look for a newer Paperboat | `paperboat update` |

`paperboat` alone starts a prompt that completes the commands for you: [[guides/terminal/terminal-ui|Use the terminal interface]].

## Get help

`paperboat help` lists every command, and `paperboat help` with a command explains that one:

```text
$ paperboat help app install
paperboat app install <app>[@<version>] | <app> --from <folder>
  Install an app and the runtimes it uses
```

What stands in `< >` is for you to fill in, and what stands in `[ ]` can be left out. A bar means *or*.

A misspelled command does nothing and tells you what would work:

```text
$ paperboat hub nw Tanks
paperboat: no command 'hub nw Tanks' · hub has list, show, new, add, rename, …
$ paperboat hub list --jsn
paperboat: hub list doesn't take --jsn, so nothing was done; the nearest it takes is --json
```

## Use it in a script

This script runs every flow in a folder without a window, and writes its signals to a CSV file:

```sh
#!/bin/sh
set -e
mkdir -p runs
for flow in *.psf; do
  name=${flow%.psf}
  paperboat run "$flow" --results "runs/$name.pbr"
  paperboat pbr export "runs/$name.pbr" --out "runs/$name.csv"
done
```

In the folder of [[workflows/model-to-flow|the motor example]] it ends with:

```text
results: /home/mei/Documents/paperboat/Furuta Lab/runs/speed.pbr
runs/speed.csv: 14100 bytes
```

Behind `run`, `--var gain=3` gives a variable of the flow another value for this run. [Run a flow from the terminal](pb:simplicial/guides/run/run-from-the-command-line) tries several values one after the other.

The line `set -e` stops the script at the first command that fails. A script can tell from the exit code:

| Exit code | What it means |
| --- | --- |
| 0 | Done |
| 1 | It tried and failed, or a check found something wrong |
| 2 | It was refused before it did anything, such as a misspelled command |

To read an answer in a script, add `--json`:

```text
$ paperboat hub list --json
[
  {
    "id": "h_my0oqxwg53b78606",
    "name": "Furuta Lab",
    "path": "/home/mei/Documents/paperboat/Furuta Lab",
    "place": "local",
    …
  }
]
```

A refusal comes as JSON too, with its text under `error` and often a name for it under `msg`. [[reference/messages/cli|Messages of the command line]] lists those names.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *paperboat: command not found* | Paperboat isn't installed, or the terminal was open before you installed it. Open a new one. |
| *… is running; try again when it is done* | One command changes packages at a time, also when the other one runs in the Launcher. |
| A command waits | It may be asking the network, and says so after five seconds. {kbd}`Ctrl C` stops it. |

## See also

- **Topics:** [[guides/launcher/console|Run a command in the Console]], [[guides/terminal/check-results|Work with results files]]
- **Reference:** [[reference/commands|Commands]], [[reference/messages/cli|Messages of the command line]]
