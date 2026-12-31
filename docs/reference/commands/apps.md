# Commands for apps and sessions

Install, open, update and remove apps, and look after what is running. A *session* is one app that runs on one folder.

## app list

Lists the apps, with their version and where they came from. `paperboat apps` does the same.

```sh
paperboat app list
```

```text
APP         STATE      VERSION          FROM
malachite   installed  0.15.5 → 0.15.6  github.com/paperboatlab/malachite
julix       running    0.10.1           github.com/paperboatlab/julix
articula    installed  0.10.1           github.com/paperboatlab/articula
simplicial  installed  0.14.1           github.com/paperboatlab/simplicial
```

An arrow points to a newer version on your [[concepts/channels|channel]]. **FROM** can also be an index, or a folder on your computer.

## app open

Opens an app on a folder. It starts the app if it isn't running there, and shows its window.

```sh
paperboat app open <app> [<folder>] [--start] [--no-open]
```

| Option | What it does |
| --- | --- |
| `<folder>` | The folder or hub to work in. Without it, the folder you are in |
| `--start` | Opens the window that the app has already, or else its Start page |
| `--no-open` | Starts the app and prints its address, but opens no window |

```text
$ paperboat app open julix ~/pendulum --no-open
started julix-30473 on /home/mei/pendulum · http://127.0.0.1:30473/
```

## app install

Installs an app and downloads the runtimes it needs.

```sh
paperboat app install <app>[@<version>]
paperboat app install <app> --from <folder>
```

| Option | What it does |
| --- | --- |
| `@<version>` | Installs this version instead of the newest that runs with your Paperboat |
| `--from <folder>` | Links a folder with the app in it, for example your own copy of its source |

```text
$ paperboat app install malachite
pulling julia@1.11…
pulling python@3.12…
installed malachite 0.19.1 · paperboat app open malachite
```

## app update

Installs the newest version of an app on your channel that runs with your Paperboat. `app list` says under its table which newer versions need a newer Paperboat.

```sh
paperboat app update <app>
```

For Simplicial, it also builds your toolkits again for the new version. An update never removes a package: a part that doesn't work with the new version is switched off until the package has a version that fits. In a terminal the command names such a part and asks before it goes on. An app that you linked with `--from` is updated in its own folder, with Git.

## app uninstall

Removes an app. Your projects stay.

```sh
paperboat app uninstall <app> | --all
```

```text
$ paperboat app uninstall julix
removed julix; your projects stay
```

Packages that came with the app, such as `julixplot` with Julix, go too; one that you installed yourself stays. `--all` removes every app.

## app stop

Ends every session of an app.

```sh
paperboat app stop <app>
```

```text
$ paperboat app stop julix
stopped julix
```

The command doesn't ask about unsaved changes. An app has up to 15 seconds to finish a file that it is writing, and after 3 seconds the command says what it waits for. **Stop** in the Launcher [[guides/launcher/sessions#use-the-keys-of-a-row|closes the windows first]], with their questions.

## app check

Checks the folder of an app that you write: its `app.toml` and its commands. [[develop/writing-an-app|Write an app]] describes both.

```sh
paperboat app check [<folder>]
```

```text
$ paperboat app check ~/pendulum
paperboat: /home/mei/pendulum has no app.toml
```

Without a folder it checks the one you are in.

## session list

Lists what is running, with its address and its folder: the sessions, and the stations. `paperboat sessions` does the same.

```sh
paperboat session list
```

```text
SESSION        APP                       URL                      UP   FOLDER
julix-30473    julix                     http://127.0.0.1:30473/  23s  /home/mei/pendulum
station-51302  station 02-cart-pole-cpp  ws://127.0.0.1:51302     12s  /home/mei/cart/02-cart-pole-cpp
```

The stations that an app started stand under its session, and those that were started in a terminal at the end. A station that you started with **Run** in the Launcher is a session, with `run` and its name in place of an address. It can be stopped but not restarted. `--json` gives the sessions only.

## session stations

Lists the stations that are running or starting, each with the session it is in. The session is empty for a station that was started in a terminal.

```sh
paperboat session stations
```

```text
STATION        NAME              STATE    SESSION  FOLDER
station-51302  02-cart-pole-cpp  running           /home/mei/cart/02-cart-pole-cpp
```

## session logs

Shows what a session writes, and goes on showing it until you press {kbd}`Ctrl C`.

```sh
paperboat session logs <session> [--tail <lines>]
```

`--tail` says how many of the earlier lines to begin with.

## session restart

Ends a session and starts it again on the same folder.

```sh
paperboat session restart <session>
```

```text
$ paperboat session restart julix-30473
restarted julix-30473 · http://127.0.0.1:30473/
```

## session stop

Ends a session with everything that it started, or all sessions with `--all`. It waits and asks as [`app stop`](#app-stop) does.

```sh
paperboat session stop <session> | --all
```

```text
$ paperboat session stop --all
stopped julix-30473
```

In place of a session you can name a station, as [`session list`](#session-list) shows it, such as `station-51302`. It ends alone, and the session that started it goes on. `--all` leaves the stations that were started in a terminal.

## See also

- **Topics:** [[guides/launcher/manage-apps|Manage apps]], [[guides/launcher/sessions|See and stop what runs]], [[guides/install/add-an-app|Install an app]]
- **Concepts:** [[concepts/sessions|Sessions]]
- **Reference:** [[reference/commands|All commands]]
