# How Paperboat fits together

Which program does what, and how they talk to each other. [[concepts/platform|The platform]] tells the same for people who use Paperboat. For the code itself, its folders and where to make a change, read [ARCHITECTURE.md](https://github.com/paperboatlab/paperboat/blob/main/ARCHITECTURE.md) in the repository.

## The parts

![[diagrams/architecture-1.diagram.svg]]

*Everything a person does becomes a command of `paperboat`. Everything that computes goes through `paperboatd`.*

| Part | In the repository | What it does |
| --- | --- | --- |
| `paperboat` | `src/cli` | Every command, with those that installed apps add |
| The Launcher | `apps/launcher` | A window for these commands, built with Electron |
| The terminal interface | `apps/cli` | The same in a terminal |
| The client | `packages/client` | The TypeScript library with which both run commands |
| `paperboatd` | `src/daemon` | Starts, watches and ends runtimes |
| The runtimes | `runtimes/<name>` | Julia, Python and OpenModelica |
| `paperboat-station` | `src/station` | Runs a station that is compiled to WebAssembly |
| `paperboat-pbr` | `src/pbrd` | Reads, writes and edits [[concepts/results\|results files]] for apps and sessions. `paperboatd` starts it |
| The apps | Their own repositories | A server that `paperboat app open` starts, and its page |

The commands are listed in `src/cli/commands.toml`. The Launcher has no logic of its own: whatever you press there runs one of them. The command and the service share the code in `src/lib`, and a runtime is a `runtime.toml` with a small library.

What the programs say to people is in catalogues: `src/cli/messages.toml` for the command and the service, `apps/launcher/src/messages.ts` for the Launcher. Each message has a name, which `--json` gives as `msg`, so that a window can link to its [[reference/messages/index|entry]].

## Where things live

| Folder | What is in it |
| --- | --- |
| `<PAPERBOAT_HOME>`, or `$XDG_DATA_HOME/paperboat`, or `~/.local/share/paperboat` | Settings, `apps`, `packages`, `toolkits`, `examples`, `cache` |
| `$PAPERBOAT_RUNTIME_DIR`, or `$XDG_RUNTIME_DIR/paperboat`, or a private folder in the temporary one | `control.sock`, and `sessions` with the record and the log of each session |

## The daemon

- **It starts when it is needed.** The first program that asks for a runtime starts `paperboatd`. It ends after ten minutes without anything running. A runtime for a station is kept for five minutes after its last use, in case the station starts again.
- **One version runs at a time.** When the command is newer than the service, the service is replaced, as soon as nothing computes in it. Until then it goes on, and the command says so.
- **Nothing is left behind.** Every container carries the name of the service that started it. If `paperboatd` ends in any way, a helper removes its containers, and a new `paperboatd` clears away those whose service is gone. A program that disconnects gives up what it had.
- **Sessions are never shared.** Two folders never get the same Julia. Only instances for stations are used again, by the same project with the same rights.
- **The library of a runtime isn't in its image.** It is mounted into the container, so that a repair of it needs no new image.
- **On a system with SELinux**, Paperboat labels its own folders for containers, but never yours. A container that sees a folder of yours runs without that labelling instead.

What a runtime may see and do is in the specification of [paperboat-control/0](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md).

## App sessions

The server of an app is an ordinary program on the computer. Only runtimes run in containers. It listens on `127.0.0.1`, and the servers of the four apps, like any app that uses Paperboat's library, answer only the programs of the user they run as, and on Linux those of `root`; another user's connection gets one sentence with the status 403. Not on Windows.

- `paperboat app open` starts it as `<launch> <folder> --port <port>`. The port is the app's own, or the first free one between 30500 and 30599 if that is taken.
- The session is recorded in `sessions/<app>-<port>.json`, with its log beside it.
- Its environment has `PAPERBOAT_SESSION` with a value that no other session has. `session stop` ends the server and every process that carries this value, so nothing that the app started survives. What should live on, such as the Launcher or another app's session, is started without it.

On a Mac, the system hides the environment of its own programs, such as `/bin/sh`. If an app starts one of those apart from its own processes, `session stop` can't find it.

[[develop/writing-an-app|Write an app]] has what a server must do.

## Installing apps

An app comes as an archive for each system, `<app>-<version>-<os>-<cpu>.tar.gz`, and is unpacked to `apps/<app>`. With `--from`, that is a link to your folder. On Linux, an entry in the menu of the desktop is written as well, `paperboat-<app>.desktop`.

When the system's package of Paperboat is removed, the apps of every user go with it. Projects, hubs and settings stay. After an update, an idle `paperboatd` of the old version is stopped.

## Paperboat windows

`paperboat` asks a running Launcher over its socket to open a page in a window. If none runs, it starts one for that window. Without a Launcher, the page opens in the browser. The variable `PAPERBOAT_LAUNCHER` names another Launcher, or `browser`.

| In a page there is | For |
| --- | --- |
| `window.paperboatWindow` | Every window: minimise, maximise, close, zoom. An app's page also says here which files aren't saved |
| `window.paperboatShell` | An app's page: the system's dialogs for files, and showing a file in the file manager |
| The commands of `paperboat` | The Launcher's own page only |

When the last window of an app closes, its session ends. If the page has named files that aren't saved, the Launcher [[develop/writing-an-app#do-more|asks about them]] first, and has the page save them. A page that names none can still hold its window open, as in any browser.

## The terminal interface

Without arguments in a terminal, `paperboat` starts the terminal interface with Node.js, if that is installed. `PAPERBOAT_NO_TUI` turns it off. It draws lists from the `--json` answers, and shows the words of all other commands as they are.

## What is asked on the internet

| For | Where | Kept for |
| --- | --- | --- |
| New versions of Paperboat and its apps | GitHub | An hour |
| The details of a toolkit | GitHub | An hour |
| Julia's General registry | GitHub | A day |
| Packages | [[develop/package-index\|The indexes]] | An hour |
| Where the guide of your version is, when you press **Help** | paperboatlab.org | Not kept |

If you are signed in with `gh`, or `GITHUB_TOKEN` or `GH_TOKEN` is set, that token raises the limit that GitHub has for anonymous questions. It goes to GitHub's API only, and is never written on a command line.

## Updating Paperboat

`paperboat update --install` works in four steps:

1. It finds out how Paperboat was installed: which kind of package, and which parts.
2. It downloads the new package of each part.
3. It compares each with the checksum of the release. Without one, it stops.
4. After one question for the password, an administrator's process copies the files, checks the copies again and installs those.

If you dismiss the question, nothing has changed. A Paperboat that you built yourself isn't updated this way.

## Packages and releases

`cpack` makes two packages for each system: `paperboat-cli` with the programs, runtimes and lists, and `paperboat-devel` with what a C++ program needs. On a Mac they are one `.pkg`. The Launcher has a package of its own and needs `paperboat-cli` of the same version.

CI builds all of them. A release is published only after the *journeys* have passed on its own packages: these are tests that do what a person does, with the newest apps.

The images of the runtimes are built, checked for known weaknesses and signed in CI, from `main` only. A `runtime.toml` names an image by its digest, and the signature of that digest is checked when it is written there. Your computer therefore downloads exactly what was checked.

## See also

- **Concepts:** [[concepts/platform|The platform]], [[concepts/sessions|Sessions]]
- **Reference:** [[develop/api|APIs and protocols]], [[develop/config|Configuration files]]
- **For developers:** [[develop/building|Build from source]]
