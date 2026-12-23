---
help: ["launcher.dialog.search#in-the-launcher"]
---

# Commands

Every `paperboat` command, by group. In a terminal, run `paperboat <command>`; the Launcher's Console takes the same words without `paperboat`, and {kbd}`Ctrl K` in the Launcher lists them. `paperboat help <command>` shows one in detail. `--json` asks for JSON.

An installed app can add commands of its own, such as Simplicial's `station` commands; see that app's guide. In the terminal interface, type `/` and the same words.

## Apps

| Command | What it does |
| --- | --- |
| `app list` | The apps: installed, running and available. Also `apps`. |
| `app open <app> [<folder>] [--start] [--no-open]` | Start an app if needed and open its window. |
| `app install <app>[@<version>] \| <app> --from <folder>` | Install an app and the runtimes it uses. |
| `app update <app>` | Update an app on your channel. |
| `app uninstall <app> \| --all` | Remove an app; your projects stay. |
| `app check [<folder>]` | Check an app's folder: its app.toml and its commands. |
| `app stop <app>` | Stop a running app. |

## Examples

| Command | What it does |
| --- | --- |
| `example list [--app <app>] [--package <package>] [--index] [--refresh]` | The examples, each with the app it opens in. Also `examples`. |
| `example search <text> [--app <app>] [--index]` | The examples whose id, name, description, app or package has every word of the text (--index: packages you don't have too). |
| `example check <example\|folder>… [--list] [--update] [--strict] [--package <package>]` | Run examples headless and compare their results with their golden files (the `[[check]]` tables of `example.toml`). |
| `example open <example> [--to <folder>] [--no-open]` | Open an example where it is, in its app (--to: where its Copy goes). |
| `example copy <example> --to <folder> [--open]` | Copy an example into a folder of yours (and open the copy). |

## Sessions

| Command | What it does |
| --- | --- |
| `session list` | Apps and stations running now. Also `sessions`. |
| `session logs <session>` | Follow a session's output. |
| `session restart <session>` | Restart a session. |
| `session stop <session>\|--all` | Stop one session, or all of them. |

## Toolkits

| Command | What it does |
| --- | --- |
| `toolkit list` | Built-in and optional toolkits. Also `toolkits`. |
| `toolkit info <toolkit> [--refresh]` | A toolkit's version, licence, blocks and README, from its repository. |

## Runtimes

| Command | What it does |
| --- | --- |
| `runtime list` | Runtimes, where they can run, and how many are running. Also `runtimes`. |
| `runtime pull <runtime>` | Fetch a runtime's pinned image. |
| `runtime machine init` | Make podman's machine, which runs the containers on a Mac (a 936 MB download). |
| `runtime ps [--hub <hub folder>]` | Running instances: kernels and stations. |
| `runtime stats <instance>` | CPU, memory and processes of an instance. |
| `runtime logs <instance>` | An instance's last 200 lines. |
| `runtime interrupt <kernel>` | Interrupt a kernel's running cell. |
| `runtime prune [--dry-run]` | Remove package volumes of deleted projects, and station modules unused for 30 days. |
| `runtime events` | Follow runtime events as they happen. |
| `module build <folder> [--to <folder>] [--json]` | Build a C++ station's module, station.wasm, in Paperboat's build image. |
| `module toolkits <folder> [--json]` | The optional toolkits a C++ station's module links from the build image, and those it lacks. |

## Packages

| Command | What it does |
| --- | --- |
| `package list [<runtime>] [--hub <hub folder>]` | The Paperboat packages installed, or a runtime's packages (yours, or a hub's). |
| `package add <runtime> <package>[@<version>]\|<git url>[@<tag>\|@<commit>] [--hub <hub folder>] [--dry-run] [--yes \| --only]` | Add a runtime package for you, in every folder (Julia: or a git URL, at a tag's commit); the new form is addon add. |
| `package remove <package> \| <runtime> <package> [--hub <hub folder>]` | Remove a Paperboat package and its app packages (or a runtime package: addon remove). |
| `package search [<text>] \| julia <name> [--refresh]` | Search the Paperboat indexes, every package without a word (or Julia's General registry). |
| `package info --from <folder> \| julia <package> [--refresh]` | A Paperboat package's app packages, or a package in Julia's General registry. |
| `package install <name>[@<range>] \| --from <folder>\|<file.pbpkg>\|<git url>[@<tag>] [--hub <hub folder>] [--dry-run] [--index <index>] [--pre] [--accept-rewrite] [--replace]` | Install a Paperboat package: each app package where its kind goes. |
| `package update [<package>…] [--hub <hub folder>] [--pre] [--dry-run]` | Update packages to the newer version where each came from. |
| `package new <name> [--to <folder>]` | Start a Paperboat package: a folder with its manifest. |
| `package make <name> <file>… [--to <folder> \| --hub <hub folder>] [--license <spdx>] [--dry-run]` | Make a package from your own files: each to the kind that takes it. |
| `package pack [<folder>] [--to <folder>]` | Check a package and write it as one .pbpkg file to share. |
| `package check --needs <json> \| <hub folder>` | What a file or a hub needs: what you have, and the install known to fit. |
| `package provides <kind> <symbol>` | Which packages provide a block, a module or a library. |
| `package offer <kind> <name>[@<version>] [--hub <hub folder>]` | Which packages contain one app package, and what each brings. |
| `index list` | The indexes packages are found in. Also `indexes`. |
| `index add <name> <folder>\|<git url> [--key <ssh-ed25519 public key>]` | Add an index: a folder or a git repository of packages. |
| `index remove <name>` | Remove an index you added. |
| `index update [<name>]` | Fetch the indexes again. |
| `package doctor [--hub <hub folder>] [--fix]` | Check that every app package is where its record says; --fix makes them agree, and installs for you what a folder had from before. |
| `package status [--hub <hub folder>]` | What is installed for you (or a hub): each package with its app packages and where each goes, the loose and the waiting app packages, and the kinds. |
| `package hub-policy <hub> [--inherit-user true\|false]` | Show or set whether a hub inherits user-scope packages and runtime dependencies. |
| `addon kinds` | The app package kinds installed apps and runtimes take, and where each goes. |
| `addon add <kind> <folder>\|<git url>[@<tag>\|@<commit>]\|<file>\|<name>[@<version>] [--name <name>] [--dry-run] [--yes \| --only]` | Add one app package, with no package: a toolkit, a runtime package, a library. |
| `addon list [<kind>] [--loose]` | The app packages your packages and you added. Also `addons`. |
| `addon remove <kind> <name>` | Remove an app package you added. |

## Hubs

| Command | What it does |
| --- | --- |
| `hub list` | The hubs this machine knows. Also `hubs`. |
| `hub show <hub> [--limit <n>]` | Read-only overview of a hub: file category counts, recent modifications, and metadata. |
| `hub new <name> [--in <folder>]` | Create a new hub folder and register it. |
| `hub add <folder>` | Register an existing hub folder. |
| `hub rename <hub> <name>` | Rename a hub (the folder keeps its name). |
| `hub config <hub> [<key> [<value>]]` | Show or change a hub setting (author, keep, ignore, inherit_user). |
| `hub move <hub> <folder>` | Move a hub folder, or point a missing hub at its new folder. |
| `hub history <hub> [<path>]` | Versions saved for a hub or one file in it. |
| `hub restore <hub> <version> [<path>]` | Restore a hub or file from a saved version. |
| `hub remove <hub>` | Take a hub off the list; its files stay on disk. |

## Paperboat

| Command | What it does |
| --- | --- |
| `pbr inspect <file.pbr>` | What a .pbr file is: its kind, state, source, parts and edit marks. |
| `pbr check <file.pbr>` | Check a .pbr file against its spec: its paths, every hash, its tables. |
| `pbr kinds` | The .pbr kinds Paperboat knows, from the kinds registry. |
| `update [--check \| --install [--yes]]` | Paperboat's newest release on your channel; --install downloads, checks and installs it. |
| `channel [release\|beta\|dev]` | Show or set the update channel. |
| `settings [set [<json>]]` | Every app's settings (settings.json); set merges the ones given. |
| `daemon status\|stop [--if-idle]` | The runtime daemon (paperboatd). |
| `launcher [--page apps\|stations\|packages\|runtimes\|console] [--runtime <runtime>] [--hubs]` | Open the Launcher, on a page and a runtime, or open the Hub Manager. |
| `about` | Versions of Paperboat, the daemon, apps and toolkits. |
| `share <hub folder> [--run-code]` | Serve a shared hub on loopback with one sign-in for its apps. `--run-code`: Guests may run code: Julia and Modelica, any code on this computer, as your user. |
| `help [<command>]` | Every command, or one in detail. |

## Notes on commands

- Words that no command has are refused with the words that can follow, for example `no command 'package folders'`.
- `app list` says where each app came from: its index (signed or not), your checkout, a file or folder (unverified), else its repository's address.
- `app open --start` (what the desktop entry runs) opens the window the app already has, else its Start page; a folder given with it wins.
- `app update` also installs again, for the new version, the app packages of the app's kinds ([Package behaviour](packages.md#app-updates-and-toolkits)).
- `example list` lists your packages' examples (`<package>/<example>`) and paperboat-examples'; `--index` adds those of packages you do not have, each with the package to install. `example open` of one of those offers to install it (with `--json` it says the command).
- `package search` matches names, descriptions and the names and descriptions of app packages.
- `package add` with `<git url>@<tag>` pins the commit the tag names; `--dry-run` checks and adds nothing.
- `addon kinds --json` gives each kind's `make`: the file endings `package make` turns into it.
- `hub list --json` marks a hub that cannot be used with `missing: true`; `notHub: true` or `problem` say why, else its folder is gone.
- `hub restore` keeps the current version too.

## Commands Simplicial adds

Installed, Simplicial adds these groups.

| Command | What it does |
| --- | --- |
| `station list [--source all\|toolkit\|installed\|built-in]` | Station projects you can run |
| `run <station> [--port <n>] [--no-build] [--clean] [--time <s>] [--var <k>=<v>]` | Build if needed, start, and open in Simplicial |
| `run <flow.psf> [--results <file.pbr>] [--verbose]` | Run a flow once without a window; `--results` writes its results |
| `build <station> [--clean]` | Compile a C++ station |
| `deps install <station>` | Where a Python or Julia station's packages go |
| `check <station> [--fast]` | Verify a station: manifest, catalog, smoke and golden |
| `pack <station>` | Write a portable `.pst` |
| `new <name> --cpp\|--python\|--julia` | Create a station that passes check |
| `open <file.pst\|file.psf\|folder> [--run]` | Open a station package, project or folder; `--run` runs a flow once |
| `station uninstall <station>` | Remove an installed station |
| `toolkit blocks <toolkit> [--kind flow\|station\|board\|analysis]` | The blocks a toolkit adds |
| `toolkit install <toolkit>[@<version>]\|<git url>\|<folder>` | Build and install a toolkit as a plugin |
| `toolkit update <toolkit>\|--all` | Update one toolkit or all |
| `toolkit uninstall <toolkit>` | Remove a toolkit and its blocks |
| `library list [--json]` | The subsystems packages put on the library shelf |
| `library install <package> --path <folder>` | Put a folder's `.pss` files on the shelf |
| `library uninstall <package>` | Take a package's subsystems off the shelf |

## Terminal interface only

| Command | What it does |
| --- | --- |
| `/clear` | Clear the transcript. |
| `/packages` | The packages you have, the index, updates, waiting app packages and the Developer tab. |
| `/quit` | Leave. |

## In the Launcher

{kbd}`Ctrl K` in the Launcher finds **Go to** each page, **Hubs (connect or manage)**, **Documentation**, **About Paperboat**, the screenshot commands and every command above that is not terminal only. A command that needs nothing runs at once. One that takes a value, such as `<app>` or `<folder>`, is put on the Console's line for you to finish. The scopes above the list narrow it, and {kbd}`Tab` steps through them.

Each app's {kbd}`Ctrl K` lists the commands of its menus, **Open example: <name>**, and more; see its guide.

## See also

- [Use the command line](../guides/terminal/command-line.md)
- [Shortcuts](shortcuts.md)
- [Messages of the command line](messages/cli.md)
