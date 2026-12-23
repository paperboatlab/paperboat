# Install a Paperboat package

Use this for a toolkit, a set of libraries, examples or anything an index offers.

## Steps

1. Open **Packages** in the Launcher.
2. Open **Available**.
3. Search for the package and choose it.
4. Read what it brings, then press **Install**.

## What you see when it worked

A notification says what was installed. It is now on **Installed**.

> [!note] Screenshot placeholder: paperboat-install-packages-available
> **Shows:** the Packages page on Available with one package chosen.
> **State:** the search field holds "control"; the control toolkit is chosen and not installed.
> **Label:** 1 Available; 2 the search field; 3 the package list; 4 what it brings; 5 Install.
> **Crop:** whole window 1440x900. Light and dark.

## Variations

- **In a terminal.** `paperboat package search <text>`, then `paperboat package install <name>`. `--dry-run` shows the plan. `<name>@<range>` picks a version; `--pre` allows pre-releases.
- **Waiting.** A part whose app is not installed yet waits on **Waiting** and is installed when the app is.
- **For a hub.** A hub can carry packages of its own ([Make a package](make.md)).

## If it doesn't work

- A refusal says why and that nothing changed; **Details** shows everything.
- *… is running; try again when it is done*: one command changes packages at a time. Run it again when the other ends.
- To replace a loose add-on in the way, the refusal names `--replace`.

## See also

- [Packages and indexes](../../concepts/packages.md)
- [Repair packages](repair.md)
