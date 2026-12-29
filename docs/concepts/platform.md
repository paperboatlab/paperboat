# The platform

Paperboat is what the four apps have in common. It installs them, starts whatever computes, and keeps what they share. You meet it as a window, the Launcher, and as a command, `paperboat`.

## Its parts

![[diagrams/platform-1.diagram.svg]]

*The Launcher and the terminal give the same commands. The apps ask a background service for everything that computes.*

| Part | What it does |
| --- | --- |
| **Apps** | Simplicial, Articula, Julix and Malachite, each a program with a window of its own |
| **Launcher** | Installs and opens the apps, and shows what is running |
| **`paperboat`** | The same from a terminal. The Launcher runs this command for everything it does |
| **`paperboatd`** | A service in the background that starts and ends what computes |
| **Runtimes** | Julia, Python and OpenModelica, each in a container |
| **Packages** | Toolkits, libraries and examples that you add |

## What happens when you run a script

You press **Open** on the card of Julix. The Launcher runs `paperboat app open julix`, which starts Julix on your folder and shows its window. That is a [[concepts/sessions|session]].

You press {kbd}`F5`. Julix has no Julia of its own. It asks `paperboatd`, which starts a container with Julia in it. The container sees your folder and the packages you installed. Your script runs there, and what it prints and draws goes back to the window.

You close the window. The session ends, and its Julia with it. When nothing has run for ten minutes, `paperboatd` ends too. Nothing of Paperboat stays in memory, and nothing starts with your computer.

## Why it is built like this

Every app needs files, settings, packages and a place where code can run. Paperboat does these once. That is why the theme you choose in Julix is the theme of Malachite, and why a Julia package that you add for a script is there for a note as well.

The apps are still programs of their own. You install the ones you need, and each is updated by itself. When one fails, the others go on.

## Where things are

| What | Where |
| --- | --- |
| Your projects | Wherever you put them. Paperboat works on them in place |
| Apps, packages and settings | In `~/.local/share/paperboat` |
| The containers' images | In Podman's or Docker's own store |

Removing an app, or Paperboat itself, leaves your projects alone.

## See also

- **Concepts:** [[concepts/sessions|Sessions]], [[concepts/runtimes|Runtimes and containers]], [[concepts/packages|Packages and indexes]]
- **Topics:** [[guides/launcher/index|Use the Launcher]], [[guides/terminal/command-line|Use the command line]]
- **For developers:** [[develop/architecture|How Paperboat fits together]]
