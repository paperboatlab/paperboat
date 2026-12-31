# Commands for Paperboat itself

Keep Paperboat up to date, change its settings, and see its parts.

## about

Shows the versions of Paperboat, its service, the apps and the toolkits. Add it to a question or a report.

```sh
paperboat about
```

```text
paperboat 0.18.0 (release)
paperboatd not running (it starts when needed)
apps: malachite 0.19.1 julix 0.13.0 articula 0.13.0 simplicial 0.16.0
toolkits: none installed
```

## update

Looks for a newer Paperboat on your channel. It updates Paperboat with the Launcher. The apps have `paperboat app update`.

```sh
paperboat update [--check | --install [--yes]]
```

| Option | What it does |
| --- | --- |
| None, or `--check` | Says whether there is a newer version, and changes nothing |
| `--install` | Downloads it, checks it and installs it. Linux asks for your password |
| `--yes` | Doesn't ask first |

```text
$ paperboat update
Paperboat 0.18.0: nothing newer on release.
```

If GitHub can't be reached, it says when it tries again, and ends with exit code 1.

## channel

Shows the [[concepts/channels|channel]] that updates come from, or changes it.

```sh
paperboat channel [release | beta | dev]
```

```text
$ paperboat channel beta
beta
```

## settings

Prints the settings that you changed, or changes some. They hold for all apps.

```sh
paperboat settings
paperboat settings set '<json>'
```

```text
$ paperboat settings set '{"keepMinutes": 30}'
{
  "keepMinutes": 30,
  "rev": 4,
  "version": 1
}
```

`null` as the value puts a setting back. [[reference/settings|Settings]] lists the names.

## launcher

Opens the Launcher, if you like on a certain page.

```sh
paperboat launcher [--page <page>] [--runtime <runtime>] [--hubs] [--update]
```

| Option | What it does |
| --- | --- |
| `--page <page>` | `apps`, `stations`, `packages`, `runtimes` or `console` |
| `--runtime <runtime>` | On the page **Runtimes**, chooses this one |
| `--hubs` | Opens the window **Hubs** |
| `--update` | Looks for a newer Paperboat, and offers it with the key that installs it |

## daemon

Shows or stops `paperboatd`, the service that runs Julia, Python and OpenModelica. It starts by itself when something needs it, and ends when nothing has run for ten minutes.

```sh
paperboat daemon status
paperboat daemon stop [--if-idle]
```

```text
$ paperboat daemon status
paperboatd 0.18.0 (pid 1221051) on /run/user/1000/paperboat/control.sock
$ paperboat daemon stop --if-idle
paperboatd 0.18.0 keeps running: 4 runtimes run in it
```

`stop` ends every computation. With `--if-idle` it stops only if nothing computes.

## list

Lists everything that a search in Paperboat can find: apps and what they can do, packages and what they bring, runtimes and examples. It reads what is on your computer and never asks the network.

```sh
paperboat list [--guest <hub folder>]
```

```text
NAME          KIND     STATE              DESCRIPTION
Julix         app      installed          Julia workbench: scripts, a console, …
Julia         runtime  installed          Julia code in scripts, notes and stations.
02 Cart-Pole  example  installed          Station object in code: PID balances …
control       package  (install control)  Control blocks: filters, nonlinear and …
kalman        block    (install control)
…
```

With `--json`, each entry has an `id` that never changes, a `label`, a `description`, and whether it is `installed`. With `--guest`, it leaves out what a guest of that [[guides/hubs/share|shared hub]] isn't told of, such as your own packages.

## help

Lists every command, or explains one.

```sh
paperboat help [<command>]
```

```text
$ paperboat help app stop
paperboat app stop <app>
  Stop a running app
```

## See also

- **Topics:** [[guides/install/update|Update Paperboat and the apps]], [[guides/terminal/command-line|Use the command line]]
- **Concepts:** [[concepts/platform|The platform]]
- **Reference:** [[reference/commands|All commands]]
