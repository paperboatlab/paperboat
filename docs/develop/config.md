# Configuration files

What Paperboat knows about apps, runtimes and indexes stands in files in the [TOML](https://toml.io) format. This page lists them with every key, for somebody who writes an app or a runtime, or who wants to look into an installation.

| File | Where it is | What it says |
| --- | --- | --- |
| [`config.toml`](#your-files) | `<PAPERBOAT_HOME>` | Your channel |
| [`indexes.toml`](#your-files) | `<PAPERBOAT_HOME>` | The package indexes that you added |
| [`apps/<app>.toml`](#your-files) | `<PAPERBOAT_HOME>` | The version of an installed app |
| [`app.toml`](#an-app-app-toml) | The top of an app's folder | What an app is and what it opens |
| [`commands.toml`](#the-commands-of-an-app-commands-toml) | Beside `app.toml` | The commands that an app adds |
| [`addons.toml`](#what-an-app-installs-addons-toml) | Beside `app.toml` | The kinds of app packages that an app installs |
| [`runtime.toml`](#a-runtime-runtime-toml) | `runtimes/<name>` | A language, and how it runs in a container |
| [`apps.toml`, `kinds.toml`, `indexes.toml`](#the-lists-that-come-with-paperboat) | `share/paperboat` | What Paperboat knows from the start |

`<PAPERBOAT_HOME>` is `~/.local/share/paperboat`, unless the variable `PAPERBOAT_HOME` names another folder.

Files of a hub and your settings are in [[reference/formats|File formats]], a package's in [[develop/packages|The package file]] and an example's in [[develop/examples|Write an example]]. A station's and a toolkit's are in [Simplicial's guide](pb:simplicial/reference/station-files).

## Your files

Paperboat writes these three files itself. Change them with the command, not by hand.

- **`config.toml`** has one key, `channel`: `release`, `beta` or `dev`. Without the file it is `release`. `paperboat channel` writes it.
- **`indexes.toml`** has an `[[index]]` for each index of yours, with `name`, `source` (a folder or a git repository) and, for a signed one, `key`. `paperboat index add` and `index remove` write it.
- **`apps/<app>.toml`** has the `version` of an installed app, or `from`, the folder of yours that it is linked to. `paperboat app install` and `app update` write it.

## An app: `app.toml`

This file says what an app is. It stands at the top of the app's folder and of each release:

```toml
name        = "readings"
label       = "Readings"
description = "Lists the measurements in a folder."
alias       = ["csv", "measurements", "tables", "data"]
launch      = "bin/readings"
port        = 30475
needs       = ["node"]
commands    = ["readings"]
opens       = ["csv"]
views       = ["pbr"]

[types.csv]
label = "Table of measurements"
```

`paperboat app check` holds it against the rules of this page and names every problem. In the tests of an app, its exit code 1 stops a release with a mistake:

```sh
paperboat app check readings
```

```text
/home/mei/readings/app.toml: lable is unknown (a typo, or a newer format?)
/home/mei/readings/app.toml: label is missing
/home/mei/readings/app.toml: launch 'bin/reading' isn't in the folder
/home/mei/readings/app.toml: port must be a port number, 1024 to 65535 (…)
```

An app must have these four:

| Key | What it says |
| --- | --- |
| `name` | What you type in a command: lower case letters, digits and `-`, a letter first |
| `label` | The name that windows show |
| `launch` | The program that is the app's server, as a path inside the folder |
| `port` | The port of its first window |

The apps of Paperboat Lab have the ports 30471 to 30499. For a second folder, an app gets the first free port from 30500 to 30599.

The other keys are for the apps that need them:

| Key | What it says |
| --- | --- |
| `description`, `alias` | [Words for the search](#words-for-the-search) |
| `icon` | A `.png` or `.svg` inside the folder |
| `runtimes` | The runtimes that are downloaded with the app: `["julia@1.11"]` |
| `needs` | Programs that the server runs from the computer itself: `["node"]` |
| `opens` | The file types that belong to the app, without the dot |
| `views` | File types that it opens although they aren't its own: `["pbr"]` |
| `[types.<ext>]` | How a type in `opens` looks: `label`, `icon` and `new` |
| `[[actions]]` | What it can do with a file: the next section |
| `uses` | The kinds of app packages that it uses: `["julia-package"]` |
| `packages` | Packages that come with it: `{ julixplot = "0.2.4", julixbase = "0.4.1" }` |
| `commands` | The first word of each command in its `commands.toml` |
| `hosts` | The kinds in its `addons.toml` |

- **File types:** A type in `opens` belongs to one app only, and the other apps open such a file in this one. Every app has `pbr`, the [[develop/results|results files]], in `views`. A type is never in both. In `[types.<ext>]`, `icon` is the name of a picture in the interface library, and `new` the words for a new file.
- **Programs of the computer:** Paperboat knows `node`, which means Node.js 22.18 or newer. If it is missing, `app install` says so and `app open` refuses, both with the command that installs it.
- **Packages:** A package that comes with the app has [[develop/package-versions|one exact version]]. For the kinds in `uses`, the app [[develop/api#events|hears of changes]].
- **Commands and kinds:** `hosts` lists exactly the kinds of `addons.toml`. An app can add a command to a word of Paperboat's own only for a kind it hosts: Simplicial has `toolkit install` beside Paperboat's `toolkit list`.

There is no key for the version or for the version of Paperboat that the app needs. Both belong to the [[develop/packages|package]] that the app is published in.

When two apps open the same type or add the same word, the second one isn't installed. The message names both.

## What an app can do: `[[actions]]`

An action is one thing that an app does with a file, its own or another app's. Other apps can offer it in their menus and in their search:

```toml
[[actions]]
id          = "show"
label       = "Show measurements"
description = "Opens the list of measurements in this folder."
alias       = ["open", "list", "tables", "csv"]
types       = ["csv"]
```

| Key | What it says |
| --- | --- |
| `id` | Its name in the app. Elsewhere this one is `readings.show` |
| `label` | What menus call it |
| `description`, `alias` | [Words for the search](#words-for-the-search) |
| `types` | The file types it is for, of any app, or a place |
| `on` | What must be picked in the app for it: `["block", "face", "file.mo"]` |
| `run` | `page`, the usual value, or `cli` |
| `cli` | The command for `run = "cli"`: `"readings {file}"` |
| `icon`, `key` | A picture's name from the interface library, and the app's shortcut for it |
| `where` | Where it is offered: `menu`, `search`, `card`, `notch`. Without it, everywhere |
| `primary` | `true` for what a double-click does. One action for each type |

- **Places:** In `types`, `@hub` stands for the folder of a window and `@station` for a running station. With `on`, `types` may be left out.
- **What runs:** With `page`, the app's page opens with the file. With `cli`, a command of the app runs, written without the word `paperboat`. `{file}`, `{hub}` and `{port}` are filled in.

`paperboat app list --json` has the actions of all apps, installed or in an index. Paperboat only lists them and runs none. An action that this version of Paperboat can't read is left out of the list, and the app works all the same.

## The commands of an app: `commands.toml`

An app can add commands to `paperboat`. They then stand in the help, in the search of the Launcher and in the terminal interface like the others:

```toml
cli = "bin/readings-list"

[[command]]
id    = "readings"
name  = "readings"
args  = "<folder>"
desc  = "Lists the measurements in a folder"
group = "Readings"
```

`cli` is the program that runs them. It gets every word as you typed it, here `bin/readings-list readings runs`:

```sh
paperboat readings runs
```

```text
step-1.csv
step-2.csv
```

| Key | What it says |
| --- | --- |
| `id` | A name for programs, such as `app.install` |
| `name` | The words after `paperboat` |
| `args` | What follows them, as the help shows it: `<needed>`, `[optional]`, `a\|b` for a choice |
| `flags` | A line of help for each option that needs one |
| `also` | Options that it takes although `args` doesn't show them |
| `desc` | One line on what it does |
| `group` | The heading it stands under |
| `alias` | Other words for the same command |
| `tui` | `true` for a command of the terminal interface only |

Paperboat's own commands are in a file of the same form, [`src/cli/commands.toml`](https://github.com/paperboatlab/paperboat/blob/main/src/cli/commands.toml).

## What an app installs: `addons.toml`

An app that installs parts of packages itself, as Simplicial does with toolkits, names their kinds here. This is Simplicial's entry:

```toml
[[handles]]
kind    = "toolkit"
label   = "Simplicial toolkits"
scope   = "user"
install = ["toolkit", "install", "{name}", "--path", "{dir}"]
remove  = ["toolkit", "uninstall", "{name}"]
list    = ["toolkit", "list", "--json"]
builds  = ["cmake", "c++"]
after   = "Restart the station to load its blocks"
```

| Key | What it says |
| --- | --- |
| `kind` | The kind, as an `[[addon]]` of a package names it |
| `label` | What windows call it |
| `scope` | `user`, the only value: installed once, for all folders |
| `install`, `remove`, `list` | What the app's `cli` is started with |
| `make` | File endings that become this kind in a made package: `[".pss"]` |
| `builds` | What `install` may need to build it: `cmake`, `c++` |
| `after` | What a person has to do for it to take effect |

`{name}` is the part, and `{dir}` the folder with its files. The preview of an installation names what is missing of `builds`. `list` prints a JSON list of what is installed: `name`, and if known `version`, `installed` and `builtin`. [[develop/package-install|How packages are installed]] tells when each command runs.

## A runtime: `runtime.toml`

A runtime is a language in a container, and this file says how it is started. This is the beginning of Julia's, a little shortened:

```toml
name     = "julia"
label    = "Julia"
version  = "1.11.9"
protocol = "paperboat-runtime/0"
modes    = ["session", "station", "exec"]

[image]
ref    = "docker.io/library/julia:1.11.9-bookworm"
digest = "sha256:d291bad1d6ceb1c41571d50c3f382b9fa3588473d8564ef817675958f2dbb753"
arch   = ["amd64", "arm64"]

[entry]
session = ["julia", "--startup-file=no", "{lib}/serve.jl", "{ipc}/runtime.sock", "session"]
station = …

[env]
HOME = "/tmp"

[limits]
memory = "4g"
cpus   = 2
pids   = 512
```

`paperboatd` reads the files `runtime.toml` and `<name>.runtime.toml` in the folders `runtimes` of Paperboat and of `<PAPERBOAT_HOME>`, and in those that the variable `PAPERBOAT_RUNTIMES_PATH` names. If two have the same name and version, the later one counts.

| Key | What it says |
| --- | --- |
| `name`, `version` | What you ask for: `julia@1.11` finds the newest 1.11 |
| `label` | The name of the language, as people write it |
| `description`, `alias` | [Words for the search](#words-for-the-search) |
| `protocol` | `paperboat-runtime/0`, [[develop/api#a-runtime-paperboat-runtime-0\|the protocol]] that its library speaks |
| `modes` | At least one of `session`, `station` and `exec` |
| `enabled` | `false` keeps the file without offering the runtime |

The other keys say how it runs. `image.ref` is the key `ref` in the table `[image]`. A runtime needs `[image]`, or `[native]` to run without a container:

| Key | What it says |
| --- | --- |
| `image.ref`, `image.digest` | The image, and its exact content as a checksum |
| `image.arch` | The processors it is made for |
| `image.signer`, `image.issuer` | Who signed it |
| `image.cannot.rootless_docker` | What to say if it can't run in Docker without root |
| `entry.session`, `entry.station` | The command that starts it, for each mode |
| `env.<name>` | An environment variable, as text |
| `limits.memory`, `limits.cpus` | What it may use |
| `limits.pids` | How many processes it may have. Without it, 512 |
| `mounts.<name>` | Where a folder of the computer is in the container |
| `mounts.only` | The folders it gets, if not all |
| `deps.shared` | `true`: one folder of packages for all projects |
| `deps.per_system` | Folders in it that differ between a Mac and its containers |
| `precompile.run` | The command that prepares its library, before the first session |
| `capabilities.transports`, `.granularities` | How a station may exchange values with it |
| `healthcheck.hello_timeout` | How long its start may take. Without it, 30 seconds |
| `cancel.keep` | Programs that go on when a piece of code is cancelled |
| `native.requires` | The program that must be on the computer |
| `native.entry.<mode>` | The command that starts it there |
| `native.host_env` | Variables of `[env]` that keep the computer's own value |
| `native.cannot.<system>` | What to say on `macos`, `linux` or `windows` if it can't run |
| `toolkits.<name>` | A toolkit in the image: `version`, `sources`, `needs` |
| `packages` | How it installs packages: the next section |

In a command, `{lib}` is the folder of its library and `{ipc}` that of the socket. The names under `mounts` are `project`, `deps`, `shared_deps`, `user`, `source`, `work`, `ipc` and `lib`. The signature is checked when a digest is written into the file, not on your computer.

What its library must answer, and which folders it sees, is in the [specification](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md).

### Packages of a runtime: `[packages]`

With this table, `paperboat addon add` can install packages of the language. It holds a piece of a script for each task. From Julia's, cut where it is long:

```toml
[packages]
kind       = "julia-package"
run        = ["julia", "--startup-file=no", "-e", "{script}"]
user_start = '''import Pkg; Pkg.activate("paperboat"; shared=true, io=devnull); '''
add        = '''… Pkg.add(Pkg.PackageSpec(name="{name}")); '''
remove     = '''Pkg.offline(true); Pkg.rm("{name}"); '''
list       = '''for p in values(Pkg.dependencies()); … println("PKG ", p.name, " ", …) … end'''
```

Paperboat puts `user_start`, the piece for the task and `list` together, fills in `{name}` and `{version}`, and runs `run` with the result as `{script}`. `list` prints a line `PKG <name> <version>` for each package.

| Key | What it says |
| --- | --- |
| `kind` | The kind of app packages that it installs |
| `run` | The program that runs the script |
| `user_start` | What comes first: it opens the place for packages that all folders share |
| `add`, `remove`, `list` | The three tasks that every runtime must have |
| `add_version`, `remove_version` | The same for a certain version |
| `add_url`, `add_url_rev` | For a git repository, and for one at a commit |
| `add_path`, `make` | For a folder, `PAPERBOAT_SOURCE`, and the file endings that become packages |
| `user_check`, `user_check_end` | Before and after the tasks of a trial that changes nothing |
| `user_change`, `user_change_end` | Before and after an `add` or `remove` for all folders, so that a stopped one changes nothing. Julia's work on a copy, which takes the place of the old one at the end |
| `writes_project` | `true`: adding changes files of the project, such as `Project.toml` |
| `start`, `user_<task>` | What differs between a project's own packages and the shared ones |
| `registry`, `source`, `search` | The registry's name, its address, and how it is searched |
| `shelf` | Packages to start from, each with `name` and `note` |
| `note` | A sentence after each installation |

A runtime without `user_start` can't install packages, and one without `add_url` refuses repositories. The trial runs before every installation. Its lines `CONFLICT <why>` are what the person reads. A line `HALF <name>` from any script names a package that a stopped change left half in. `package doctor` reports it, and the next change takes it out.

The address and the commit of a repository are checked before a script is made from them, so that neither can bring code into it: only `https`, `git` and `ssh` addresses and `file:///` with a path, in plain characters.

## Words for the search

Apps, their actions, runtimes and packages have the same two keys, so that people find them with their own words:

```toml
description = "Julia code in scripts, notes and stations."
alias       = ["jl", "julialang", "kernel", "repl"]
```

`description` is one sentence, of which 80 characters are shown. `alias` has four to eight other words, each of 24 characters at most. Nothing is refused for being too long. `paperboat app check` and `paperboat package check` warn about what doesn't count.

## The lists that come with Paperboat

These files are in `share/paperboat` beside the program. The variable `PAPERBOAT_DATA_DIR` names another folder, for tests or for a private list.

- **`apps.toml`** has an `[[apps]]` for each app of Paperboat Lab, with the keys of `app.toml` and `repo`, the repository on GitHub with its releases. Once an app is installed, its own `app.toml` counts.
- **`indexes.toml`** has an `[[index]]` for the index of Paperboat Lab, with the `key` it is signed with.
- **`kinds.toml`** has a `[[handles]]` for each kind that Paperboat installs itself: `app`, `runtime`, `example` and `tool`. Its key `via` says how.

A change to them is a pull request to [the repository](https://github.com/paperboatlab/paperboat).

## Keys that Paperboat doesn't know

An older Paperboat may read a file with keys from a newer one. It passes over a key that it doesn't know, and `app check` and `package check` name it. A key that decides something is different: what runs, what it may reach, who signed it or where it comes from. If Paperboat doesn't know such a key, or finds a slip in one, such as `mouts` for `mounts`, it refuses the file. No limit gets lost without a word.

## See also

- **Concepts:** [[concepts/platform|The platform]], [[concepts/packages|Packages and indexes]]
- **Reference:** [[reference/formats|File formats]], [[develop/packages|The package file]], [[develop/api|APIs and protocols]]
- **For developers:** [[develop/writing-an-app|Write an app]], [[develop/package-install|How packages are installed]]
