# Configuration files

Every file Paperboat reads is TOML. This page lists each one: where it lives, who reads it, and its keys. Edit the ones under `<PAPERBOAT_HOME>` by hand only where this page says it is safe; the registries ship with the platform and are changed by pull request.

> [!note]
> The keys below are read from the files and the code at this commit; each section names its source. Check them again before the release.

## Your settings: `<PAPERBOAT_HOME>/config.toml`

Read and written by `paperboat` (`src/cli/main.cpp`).

| Key | Value |
| --- | --- |
| `channel` | `"release"` (the default, also when the file is missing or unreadable), `"beta"` or `"dev"`; `paperboat channel <channel>` writes it |

> [!note]
> Unconfirmed: where the Launcher keeps **Automatic updates**, the theme and the interface scale (not in this file).

## An installed app: `<PAPERBOAT_HOME>/apps/<app>.toml`

Written by `app install`; don't edit it. `version`: the installed version; `from`: the checkout an `app install <app> --from <folder>` links (then `apps/<app>` is a link to it).

## An app's own manifest: `app.toml`

At the top of an app's folder: its release, or a checkout (pb#261). In a package index, an app's package has it beside the version's entry, at `packages/<app>/<version>/app.toml` (with `paperboat-package.toml` there too when the entry is in that folder), so the app is known before it is installed ([Packages](packages.md), "Apps from the index"). It says what the app is, as its `apps.toml` entry does: an installed app's own `app.toml` wins over that entry, and an app that has one needs no entry. `app install <app> --from <folder>` reads it, and refuses the folder when a field is wrong or when the app it names isn't `<app>`. `paperboat app check [<folder>]` checks it and says every problem (`--json`: `{folder, name, ok, problems}`; exit 1 on a problem): what an app's CI runs.

```toml
name        = "malachite"
label       = "Malachite"
description = "The hub of your work: notes, cells and every app's files"
launch      = "bin/malachite"
port        = 30474
icon        = "icon.png"
runtimes    = ["julia@1.11", "python@3.12"]
commands    = ["hub"]
hosts       = ["template"]
opens       = ["md"]
views       = ["pbr"]
uses        = ["julia-package", "python-package"]

[packages]
julixplot = "0.4.1"
```

| Key | Meaning, and what `app check` holds it to |
| --- | --- |
| `name` | what you type, as in `apps.toml`: lower case letters, digits and `-`, a letter first |
| `label`, `description` | how the Launcher and the TUI show it, and one line; `label` is required |
| `launch` | the app server, a path inside the folder (never `..`, an absolute path or a link out of it) that is there |
| `port` | its home port: a number, 1024 to 65535 (paperboatlab's apps take 30471 to 30499, one each, the index checks); a further folder, or the port taken, takes the first free one in 30500-30599 |
| `icon` | optional: a `.png` or `.svg` inside the folder, the app's own icon (the desktop entry's) |
| `runtimes` | pulled at install, each `<runtime>@<version>` |
| `needs` | optional: the programs its server runs from this computer rather than from a runtime. Paperboat knows `node` (Node.js 22.18 or newer). While one is missing or older, `app install` installs the app but says so, and `app open` refuses; both name the command that installs it here (`sudo dnf install nodejs`, `sudo apt install nodejs`, `brew install node`, else its download page) |
| `commands` | the first words it adds; every first word its `commands.toml` adds is listed. A word of paperboat's own only when it is a kind the app hosts: Simplicial adds `toolkit install` to paperboat's `toolkit list` and `toolkit info` |
| `hosts` | optional: the add-on kinds it hosts. Given, it is exactly the kinds its `addons.toml` declares (`[[handles]]`), never one paperboat installs itself (`app`, `runtime`, `example`); in the index, a kind is one app's. An app without it hosts its kinds as before 0.6.0, but adds to no word of paperboat's own |
| `opens`, `views`, `uses`, `packages` | as in `apps.toml`, below |
| `alias` | optional: other words people use for the app, for the search: `alias = ["notebook"]`. Plain text, at most 8 words of 24 characters: `app check` warns about what doesn't count |
| `[types.<ext>]` | optional: how a type it opens looks. `label` ("Modelica model"), and optional `icon` (a kit icon's name) and `new` (what New file… calls it) |
| `[[actions]]` | optional: what it can do with a file or a place, below |

It has no `version` and no `repo`: the version is its package's, and so is where it comes from. `app check` names a key it doesn't know (a typo, or a newer format); an install passes over it, unless it decides what may run or be reached ([Packages](packages.md)). An app is refused at install when it opens a type or adds a first word that an installed app already does, the clash named: one app opens a type, and one adds a word.

### What an app can do: `[[actions]]`

Each says one thing the app does with a file, its own or another app's, so that other apps can offer it. `app list --json` lists them, of installed apps and of the apps in the indexes, each with its full `name` (`demo.check`), beside the app's `types` and `alias`. Paperboat only lists them: it runs none, and what they say is plain text.

```toml
[[actions]]
id    = "check"
label = "Check model"
types = ["mo"]
run   = "cli"
cli   = "demo check {file}"
```

| Key | What it is |
| --- | --- |
| `id` | lower case letters, digits and `-`; one of its kind in the app |
| `label` | what menus call it |
| `description`, `alias` | optional: one sentence that says what it does, at most 80 characters, and other words for it, as the app's own. A search finds it by them |
| `types` | the file types it is for (any app's), or a place: `@hub` (the hub or folder a window works in), `@station` (a running station). Left out only with `on` |
| `on` | optional: what has to be picked for it in the app: `on = ["block", "face", "file.mo"]`. The search starts with it while that is picked |
| `run` | `page`, also when it is left out: the app's page opens on the file; `cli`: a command of the app |
| `cli` | with `run = "cli"`: the words after `paperboat`, with `{file}`, `{hub}` and `{port}` filled in. The first is one of the app's `commands` |
| `icon`, `key` | optional: a kit icon's name, and the app's own shortcut for it |
| `where` | optional: where it is offered: `menu`, `search`, `card`, `notch`. Everywhere when it is left out |
| `primary` | optional: `true` on what a double click does. One for each type, over all the apps of an index |

`app check` names everything that is wrong with them, and warns about what a search would find badly ([Packages](packages.md)). An action this Paperboat can't read is left out of the list, and the app installs and opens all the same: a newer Paperboat may read it.

## The app registry: `apps.toml`

This repository's `apps.toml`, installed beside the binary (`share/paperboat`; `$PAPERBOAT_DATA_DIR` first, for tests or a private registry). One `[[apps]]` per app; the docs site reads it too, so an app listed here gets a site at `/apps/<name>/`. An installed app's own `app.toml` (above) wins over its entry here.

| Key | Meaning |
| --- | --- |
| `name` | what you type: `app install malachite` |
| `label` | how the Launcher and the TUI show it |
| `repo` | its GitHub repository; a release carries `<name>-<version>-<os>-<cpu>.tar.gz` for each machine it is built for (one top folder; the plain `<name>-<version>.tar.gz` is Linux x86_64's) |
| `description` | one line |
| `runtimes` | pulled at install, e.g. `["julia@1.11", "python@3.12"]` |
| `launch` | the app server, run as `<launch> <folder> --port <port>`; ready when it listens on `127.0.0.1:<port>` |
| `needs` | the programs its launch runs from this computer, as in `app.toml`: Julix and Malachite `["node"]` |
| `port` | its home port, one per app (30470-30499); further folders take 30500-30599 |
| `commands` | words it adds: before it is installed, `paperboat <word>` says to install it |
| `hosts` | the add-on kinds it hosts, as in `app.toml`: `["toolkit", "subsystem-library"]` |
| `opens` | the file types it owns, extensions without the dot: `["md"]` |
| `views` | the file types it opens but doesn't own, in the same form (from Paperboat 0.7.0): every app has `["pbr"]`, the results file, which opens in the app that wrote it ([Results files in Python](results.md)). A type is in `opens` or in `views`, never both: `app check` and `app list` refuse it |
| `uses` | the add-on kinds it uses: `["julia-package"]`. `packages.changed` for one of them reaches it ([Packages](packages.md)). The kinds its `addons.toml` declares count already |
| `packages` | the packages that come with it, each at an exact version: `packages = { julixplot = "0.4.1" }` ([Packages](packages.md), "Packages that come with an app") |

## The command registry: `commands.toml`

`src/cli/commands.toml` (the platform's, embedded at build time) and `<PAPERBOAT_HOME>/apps/<app>/commands.toml` (each installed app's). One `[[command]]` each: `id`, `name` (the words after `paperboat`), `args`, `desc`, `group`, `alias`, `tui`. An app's file adds `cli` at the top: the program its commands run, with every word as typed (`paperboat run pendulum` → `bin/simplicial run pendulum`). The Launcher's Ctrl K and the TUI's menu are this list ([Command search (Ctrl K)](../user/commands.md)).

## The toolkit registry: `toolkits.toml`

The toolkits are packages in paperboatlab's index now (pb#256, [Packages](packages.md)): `paperboat toolkit list` lists each package with a `toolkit` add-on, its newest version's description, repo, needs and blocks and every version's pin, and `toolkits.toml`'s entries for the rest (`base`). Simplicial's `toolkit install` and Toolkits window read `paperboat toolkit list --json`.

For one release `toolkits.toml` is still shipped, made from the index (`scripts/toolkits_from_index.py`), for the Simplicial builds that read it. The docs site (one site per toolkit at `/toolkits/<name>/`) reads it too; the Launcher's Packages page, which took the Toolkits page's place, reads the index (`package search`). Installed, it is `share/paperboat/toolkits.toml`. Simplicial reads it directly at `$PAPERBOAT_DATA_DIR` or when its `paperboat` is older. Otherwise it looks beside the `paperboat` it was started by (`$PAPERBOAT_BIN`), then on `PATH`, then in a `paperboat` checkout next to its own. One `[[toolkits]]` each:

- `name`, `repo` (a suggestion only: any repository or folder installs), `description`
- `kind`: `base` (built into Simplicial, every station has it) or `optional`
- `needs`: the toolkits it builds against, installed first
- `blocks`: the block types it adds to Simplicial's built-ins, so a flow missing one names the toolkit to install. `scripts/check_toolkits.py` (CI) keeps it to what the toolkit's repository ships.
- `[toolkits.commits]`: each release tag's commit (`"v0.3.0" = "<sha>"`). Simplicial offers and installs only a pinned tag from `repo`, and refuses a clone whose `HEAD` isn't that commit, so a moved tag never builds into the engine. `scripts/check_toolkits.py` checks each pin against the tag.

## The platform's add-on kinds: `kinds.toml`

The add-on kinds Paperboat itself installs for packages ([Packages](packages.md)): `app`, `runtime` and `example`. Installed beside `apps.toml`. One `[[handles]]` each, with these keys:

- `kind` and `label`;
- `scope`: `user`;
- `make`: the file name endings `package make` turns into this kind's add-ons (`.runtime.toml`);
- `via`: how the platform installs it. `app` links a folder, as `app install --from` does. `runtime` copies a `runtime.toml` into `<PAPERBOAT_HOME>/runtimes/<name>/`. `example` copies an example folder, read-only, into `<PAPERBOAT_HOME>/examples/<package>/<example>/`.

Every other kind is declared by whoever installs it: a runtime's `[packages] kind`, or an installed app's `<PAPERBOAT_HOME>/apps/<app>/addons.toml`. An app's `[[handles]]` adds `install`, `remove`, `list`, `after` and `make` ([Packages](packages.md)).

## The indexes: `indexes.toml`

The indexes packages are found in out of the box ([Packages](packages.md)). It is installed beside `apps.toml`, and `<PAPERBOAT_HOME>/indexes.toml` adds yours (`paperboat index add`). Each `[[index]]` has a `name`, a `source` (a folder, or a git repository) and, for a signed index, the `key` its `SHA256SUMS.sig` must be made with (`ssh-ed25519 AAAA…`; [Packages](packages.md)).

## A runtime: `runtimes/<name>/runtime.toml`

Read by `paperboatd` (`src/lib/manifest.cpp`; any `runtime.toml` or `*.runtime.toml` in the catalog). From the Julia one:

- top: `name`, `label` (as people write it, "OpenModelica"), `description` and `alias` (below), `version`, `protocol` (`paperboat-runtime/0`), `modes` (`session`, `station`, `exec`), `enabled` (`false` keeps a runtime in the tree without offering it: the catalog skips it, so `runtime list`, apps and the Launcher don't see it; default `true`)
- `[image]`: `ref`, `digest` (pinned), `arch`
- `[entry]`: the command per mode, with `{lib}` and `{ipc}` filled in
- `[env]`, `[limits]` (`memory`, `cpus`, `pids`), `[capabilities]` (`transports`, `granularities`), `[healthcheck]` (`hello_timeout`)
- `[native]`: `requires` (the program on the host) and `entry.<mode>`, to run without a container; `host_env`, the `[env]` variables left to the host there (beside `HOME`, `USER` and `PATH`), because they name the container's folders (omc's `OPENMODELICALIBRARY`). Each must be a variable of `[env]`; one the native backend scrubs (`JULIA_LOAD_PATH`, `LD_PRELOAD` and the like) stays scrubbed, so it is unset natively, not the host's
- `[packages]`: how `paperboat package` adds, removes and lists a project's packages; a runtime without it has none. `kind` is the add-on kind it installs for Paperboat packages (`julia-package`; [Packages](packages.md)). `run` (the command, `{script}` filled in) runs `start` + the op's part (`add`, `add_version` when a version is given, `add_url` for a URL, which only a runtime with it accepts, `add_url_rev` for a URL at a commit, `{version}` (a package's `git` source of this kind, which installs only where the runtime has it, pb#260; Julia: `Pkg.add(url=…, rev=…)`), `remove`, `remove_version`) + `list`, with `{name}` and `{version}` filled in as they are. For `add_url` and `add_url_rev` the URL and the commit are checked first: an `https`, `git` or `ssh` URL (or `user@host:path`, or `file:///` and an absolute path for a local repository) of letters, digits and `. _ ~ % + / - : @`, and a commit or tag of letters, digits and `. _ + / -`; anything else (a quote, a backslash, `$`, a parenthesis, a space) is refused before a script is made, so neither can leave the script's string. `list` prints `PKG <name> <version>` lines. `writes_project` makes the project writable for add and remove (Julia's Project.toml). `user_start` gives the runtime a **user scope** (pb#257): what is added goes in once for every folder (a runtime without one can't install its packages: user scope only, 2026-12-06), through a lease that has the runtime's user volume writable as its deps (Julia: `Pkg.activate("paperboat"; shared=true)`, the stacked `@paperboat` environment). The script is then `user_start` + the op's part + `list`, each part's `user_` form (`user_add`, `user_remove`, `user_list`, …) where one is given; a `user_` part without `user_start` is refused. `user_check` switches a user-scope script to a scratch copy: the check before every add for every folder is `user_start` + `user_check` + each add's part + `user_check_end` (the two go together: one opens what the other closes, so one alone is refused), and fails, changing nothing, on a conflict (`CONFLICT <why>` lines are what the CLI says). A part may gather instead of change: Python's `user_check` sets a flag that its `user_add` reads, so the adds are only collected, and its `user_check_end` asks pip to resolve them as a dry run. `user_change` and `user_change_end` (from 0.17.0, together too) go around the op's part of an add or remove for every folder, so that one killed half way changes nothing: Julia's makes a copy of `@paperboat`, where Pkg works, and swaps it in at the end. A `HALF <name>` line says a package that a killed change of an older Paperboat left half in: `package doctor` says it, and the next change, or `package doctor --fix`, takes it out. `make` (`[".jl"]`) names the file endings `paperboat package make` turns into the runtime's kind (paperboat#259); a runtime with it needs `add_path` (or `user_add_path`), which installs such an add-on from a folder: the CLI gives the user-scope lease the folder read-only (`mounts.source`, `PAPERBOAT_SOURCE`) and fills in `{name}` and the package's `{version}`. What the Launcher shows: `registry` (its name), `source`, `shelf` (`{name, note}` to start from), `search` (`julia-general`: the CLI searches General), and `note`, said after each add.

### What a search finds it by

```toml
description = "Rust code in notes and stations."
alias = ["rs", "cargo"]
```

`description` says in one sentence what it is for; `alias` lists other words people use for it, four to eight. `runtime list --json` has both. They are plain text: shown, never run. At most 80 characters of the sentence are shown, and at most 8 words of 24 characters count. Nothing is refused for being longer, or for holding a line break: `package check` warns about it.

> [!note]
> TODO: every key with its type and default, from `manifest.cpp`.

## Simplicial's files

A station's `station.toml` (`[station]`: `format`, `name`, `version`, `engine`, `language`, `run`, `port`, `descriptor`; `[run]`, `[test]`), its `descriptor.toml` (`domain`, `import`, `[station]`, `[graph]`) and a toolkit package's `toolkit.toml`: see [Writing a station](stations.md) and [Custom toolkits](toolkits.md).
