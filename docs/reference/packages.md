# Packages

The rules that packages follow when they are installed, changed and removed. How to do these things is in [[guides/packages/index|Add packages]], and the commands are in [[reference/commands|Commands]].

## Where a package goes

| Part of a package | Where it works |
| --- | --- |
| Everything | On this computer, for you, in every folder and hub |
| A Julia package | Also there in a folder with a `Project.toml` of its own. The versions of that file come first |
| A package that a hub brings | For you, like the others, once you install it. `paperboat package check <hub folder>` says what the hub needs and what you have |
| A tool | In `~/.local/share/paperboat/tools/<name>`, read-only, for the app that runs its programs. Nothing is added to your `PATH` |
| A part whose app or language you don't have | Nowhere yet. It waits, and goes in with the app |

## When an install is refused

Before anything changes, Paperboat checks that the new package fits those you have. It is refused when

- it would change the version of a package that you have, or needs one that doesn't fit,
- a part of it has the name of one that you have from another package,
- something in it isn't what its checksum or commit says,
- its app is a version that it doesn't support,
- it needs a newer Paperboat than yours,
- a tool in it has the name of one that you have from another source,
- a toolkit in it is built on your computer, and CMake or a compiler is missing.

The message names what disagrees. Nothing was changed.

## Which version is installed

An install and an update take the newest version that runs with your Paperboat. A newer one that needs a newer Paperboat is named and not offered. A version that you name yourself is installed only if it fits.

While a hub is in use, an install from the Launcher, or with `--hub` in a terminal, also adds the package to the list in the hub's `hub.toml`.

## One change at a time

While one command changes packages, another that would do so too is refused at once, with exit code 2:

```text
paperboat: paperboat package update lab-tools is running; try again when it is done
```

This holds between windows and terminals as well. Commands that only read, such as `package list`, are never refused, and neither is the **Packages** page. When you stop a command with {kbd}`Ctrl C`, nothing is left half done: the next command that changes packages puts things right.

## Packages that something else brings

Adding a single Julia or Python package with `paperboat addon add` can reveal that a Paperboat package contains it. Then you are asked:

| Answer | Option in a script | What happens |
| --- | --- | --- |
| Install the whole package | `--yes` | You also get its toolkits, libraries and examples |
| Add only this | `--only` | You get the one you named |

In a script without either option, only the one you named is added, and a line says which package has it.

## The copy of an index

An index is copied to your computer, so that lists and searches are quick and work without a network. The copy is read again after an hour, or at once with `paperboat index update`. A command says when it uses a copy that may be old:

| Line | What it means |
| --- | --- |
| *offline: using the cache from …* | The index couldn't be reached. Paperboat tries again after ten minutes |
| *is being fetched by another command: using the copy from …* | Another command is reading it again just now |
| *is in use by another command: using the copy from …* | The copy can't be replaced at the moment |

A server that says nothing doesn't hold you up for long. A command waits four seconds for a sign of life when it has a copy, and ten when it has none.

## What open apps do

| App | A package was added | A package was updated or removed |
| --- | --- | --- |
| Julix, Malachite | `using` or `import` finds it at once | The session keeps the old one until it is restarted. The notification offers that |
| Articula | It shows in the Library | A new version is loaded at once. A removed one stays until Articula restarts |
| Simplicial | Its blocks are there when a station starts | A running station keeps its blocks. The notification offers **Restart station** |

The Launcher and every open app tell you about a change, wherever it was made.

## When an app is updated

Toolkits are built for one version of Simplicial. `paperboat app update simplicial` therefore builds them again for the new version, and says so for each. If one can't be built, the app is updated all the same, and the message says why. `paperboat package doctor --fix` tries again later.

Packages that come with an app, such as `julixplot` with Julix, change with the app and only with it.

## See also

- **Topics:** [[guides/packages/install|Install a Paperboat package]], [[guides/packages/update-remove|Update and remove packages]], [[guides/packages/repair|Repair packages]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **For developers:** [[develop/packages|The package file]], [[develop/package-versions|Versions and dependencies]]
