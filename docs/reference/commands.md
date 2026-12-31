---
help: ["launcher.dialog.search#in-the-launcher"]
---

# Commands

Every command of `paperboat`, with what it does. A click on one leads to its options and an example with real output.

## How a command is written

```sh
paperboat <thing> <action> [<name>] [--option]
```

In this reference, `< >` marks what you fill in and `[ ]` what you can leave out. A bar means *or*, and `…` that you can name several.

| Everywhere | What it does |
| --- | --- |
| `--json` | Prints the answer as JSON, for a script |
| Exit code 0, 1 or 2 | Done; tried and failed; refused before anything was done |
| {kbd}`Ctrl C` | Stops the command |

The Console of the Launcher takes the same commands without the word `paperboat`, and the terminal interface takes them after a `/`.

## Apps and sessions

| Command | What it does |
| --- | --- |
| [[reference/commands/apps#app-list\|app list]] | Lists the apps, with their versions |
| [[reference/commands/apps#app-open\|app open]] | Opens an app on a folder |
| [[reference/commands/apps#app-install\|app install]] | Installs an app |
| [[reference/commands/apps#app-update\|app update]] | Installs the newest version of an app |
| [[reference/commands/apps#app-uninstall\|app uninstall]] | Removes an app |
| [[reference/commands/apps#app-stop\|app stop]] | Ends every session of an app |
| [[reference/commands/apps#app-check\|app check]] | Checks an app that you write |
| [[reference/commands/apps#session-list\|session list]] | Lists what is running |
| [[reference/commands/apps#session-stations\|session stations]] | Lists the stations that run |
| [[reference/commands/apps#session-logs\|session logs]] | Shows what a session writes |
| [[reference/commands/apps#session-restart\|session restart]] | Starts a session again |
| [[reference/commands/apps#session-stop\|session stop]] | Ends a session or a station, or all sessions |

## Examples

| Command | What it does |
| --- | --- |
| [[reference/commands/examples#example-list\|example list]] | Lists the examples |
| [[reference/commands/examples#example-search\|example search]] | Finds examples by words |
| [[reference/commands/examples#example-open\|example open]] | Opens an example in its app |
| [[reference/commands/examples#example-copy\|example copy]] | Copies an example into a folder of yours |
| [[reference/commands/examples#example-check\|example check]] | Runs examples and compares their results |

## Packages

| Command | What it does |
| --- | --- |
| [[reference/commands/packages#package-list\|package list]] | Lists your packages |
| [[reference/commands/packages#package-search\|package search]] | Searches the indexes |
| [[reference/commands/packages#package-info\|package info]] | Shows what is in a package |
| [[reference/commands/packages#package-install\|package install]] | Installs a package |
| [[reference/commands/packages#package-update\|package update]] | Updates packages |
| [[reference/commands/packages#package-remove\|package remove]] | Removes a package |
| [[reference/commands/packages#package-status\|package status]] | Says how many packages you have |
| [[reference/commands/packages#package-doctor\|package doctor]] | Checks the installed packages, and repairs them |
| [[reference/commands/packages#package-check\|package check]] | Says what a hub needs, or what is wrong with a package you make |
| [[reference/commands/packages#package-make\|package make]] | Makes a package from your files |
| [[reference/commands/packages#package-new\|package new]] | Starts an empty package |
| [[reference/commands/packages#package-pack\|package pack]] | Writes a package into one file |
| [[reference/commands/packages#package-provides\|package provides]] | Says which package has a block, a module or a library |
| [[reference/commands/packages#package-offer\|package offer]] | Says which packages bring an app package |
| [[reference/commands/packages#addon-add\|addon add]] | Adds a single app package |
| [[reference/commands/packages#addon-list\|addon list]] | Lists all app packages |
| [[reference/commands/packages#addon-remove\|addon remove]] | Removes an app package you added |
| [[reference/commands/packages#addon-kinds\|addon kinds]] | Lists the kinds of app packages |
| [[reference/commands/packages#index-list\|index list]] | Lists the indexes |
| [[reference/commands/packages#index-add\|index add]] | Adds an index |
| [[reference/commands/packages#index-remove\|index remove]] | Takes an index off the list |
| [[reference/commands/packages#index-update\|index update]] | Reads the indexes again |
| [[reference/commands/packages#toolkit-list\|toolkit list]] | Lists Simplicial's toolkits |
| [[reference/commands/packages#toolkit-info\|toolkit info]] | Describes a toolkit |

## Runtimes and modules

| Command | What it does |
| --- | --- |
| [[reference/commands/runtimes#runtime-list\|runtime list]] | Lists the runtimes and what runs them |
| [[reference/commands/runtimes#runtime-pull\|runtime pull]] | Downloads a runtime |
| [[reference/commands/runtimes#runtime-machine-init\|runtime machine init]] | Makes Podman's machine on a Mac |
| [[reference/commands/runtimes#runtime-ps\|runtime ps]] | Lists what is computing |
| [[reference/commands/runtimes#runtime-stats\|runtime stats]] | Shows processor and memory of an instance |
| [[reference/commands/runtimes#runtime-interrupt\|runtime interrupt]] | Stops a computation |
| [[reference/commands/runtimes#runtime-logs\|runtime logs]] | Shows what an instance wrote |
| [[reference/commands/runtimes#runtime-events\|runtime events]] | Shows what happens to runtimes, live |
| [[reference/commands/runtimes#runtime-prune\|runtime prune]] | Removes what nothing uses any more |
| [[reference/commands/runtimes#module-build\|module build]] | Builds the program of a C++ station |
| [[reference/commands/runtimes#module-toolkits\|module toolkits]] | Lists the toolkits of a station's module |

## Hubs

| Command | What it does |
| --- | --- |
| [[reference/commands/hubs#hub-list\|hub list]] | Lists the hubs |
| [[reference/commands/hubs#hub-new\|hub new]] | Makes a hub |
| [[reference/commands/hubs#hub-add\|hub add]] | Puts a hub that is here already on the list |
| [[reference/commands/hubs#hub-show\|hub show]] | Shows what is in a hub |
| [[reference/commands/hubs#hub-history\|hub history]] | Lists the versions of a hub or a file |
| [[reference/commands/hubs#hub-restore\|hub restore]] | Brings back a version |
| [[reference/commands/hubs#hub-config\|hub config]] | Shows or changes the settings of a hub |
| [[reference/commands/hubs#hub-rename\|hub rename]] | Changes the name of a hub |
| [[reference/commands/hubs#hub-move\|hub move]] | Moves a hub |
| [[reference/commands/hubs#hub-remove\|hub remove]] | Takes a hub off the list |
| [[reference/commands/hubs#hub-trust-hub-untrust\|hub trust, hub untrust]] | Lets a hub install its packages without asking |
| [[reference/commands/hubs#hub-site\|hub site]] | Writes a hub as a website |
| [[reference/commands/hubs#share\|share]] | Shares a hub with others |

## Results files

| Command | What it does |
| --- | --- |
| [[reference/commands/results#pbr-inspect\|pbr inspect]] | Shows what a results file holds |
| [[reference/commands/results#pbr-check\|pbr check]] | Checks that it is intact |
| [[reference/commands/results#pbr-find\|pbr find]] | Lists the results files in a folder |
| [[reference/commands/results#pbr-export\|pbr export]] | Writes signals as CSV or for MATLAB |
| [[reference/commands/results#pbr-convert\|pbr convert]] | Makes a results file from other data |
| [[reference/commands/results#pbr-edit\|pbr edit]] | Changes a results file, with a mark |
| [[reference/commands/results#pbr-kinds\|pbr kinds]] | Lists the kinds of `.pbr` file |

## Paperboat itself

| Command | What it does |
| --- | --- |
| [[reference/commands/paperboat#about\|about]] | Shows all versions |
| [[reference/commands/paperboat#update\|update]] | Looks for a newer Paperboat, and installs it |
| [[reference/commands/paperboat#channel\|channel]] | Shows or changes the update channel |
| [[reference/commands/paperboat#settings\|settings]] | Shows or changes the settings of all apps |
| [[reference/commands/paperboat#launcher\|launcher]] | Opens the Launcher |
| [[reference/commands/paperboat#daemon\|daemon]] | Shows or stops the background service |
| [[reference/commands/paperboat#list\|list]] | Lists everything that can be found |
| [[reference/commands/paperboat#help\|help]] | Lists the commands, or explains one |

## Commands that Simplicial adds

With Simplicial installed, `paperboat` can also run and build stations and flows. [Simplicial's guide](pb:simplicial/reference/commands) has the options.

| Command | What it does |
| --- | --- |
| `run` | Runs a station, or a flow without a window |
| `open` | Opens a flow, a station file or a folder in Simplicial |
| `new`, `build`, `check`, `pack` | Make, compile, test and pack a station |
| `station list` | Lists the stations you can run |
| `deps install` | Says how to add the packages that a station needs |
| `toolkit install`, `update`, `uninstall`, `blocks` | Manage toolkits one by one, list the blocks of one |
| `library list`, `install`, `uninstall` | Manage libraries of subsystems |

## In the terminal interface only

| Command | What it does |
| --- | --- |
| `/packages` | Opens the full-screen view of your packages |
| `/clear` | Clears what is above the prompt |
| `/quit` | Leaves |

[[guides/terminal/terminal-ui|Use the terminal interface]] shows both views.

## In the Launcher

{kbd}`Ctrl K` finds these commands by your own words: `memory` leads to `runtime stats`, and `old versions` to `hub history`. It finds more than commands:

| What it finds | What {kbd}`Enter` does |
| --- | --- |
| A command | Runs it. One that needs a name goes to the line of the Console, where you type the rest |
| A page of the Launcher, **Hubs (connect or manage)**, **Settings**, **Documentation**, **About Paperboat** | Opens it |
| A single setting, such as **Theme** | Opens the settings at it |
| An app | Opens it, or shows it on the **Apps** page if you don't have it |
| An example | Opens it in its app |
| A package you don't have, or a block, library or example in one | Asks before it installs the package. These rows are under **Not installed** |
| A page of this guide | Opens it in your browser |

{kbd}`Tab` shows only the rows under the heading of the chosen one, and all of them again when you press it once more. Before you type, the list has a few first steps and what you used lately. When a hub on another computer is in use, the search finds the apps that are shared there, and installs nothing.

## See also

- **Topics:** [[guides/terminal/command-line|Use the command line]], [[guides/launcher/console|Run a command in the Console]]
- **Reference:** [[reference/messages/cli|Messages of the command line]]
