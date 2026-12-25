# Install a Paperboat package

A Paperboat package adds something to your apps: blocks for Simplicial, a Modelica library, a Julia package with its examples, or several of these together. You find packages in an index, a published list that Paperboat reads. The index of Paperboat Lab is there from the start.

> [!note] Picture: paperboat-install-packages-available
> **Shows:** the Available tab with one package chosen.
> **State:** `control` typed in the search; the package `control` chosen and not installed.
> **Labels:** 1 the search, 2 the packages found, 3 what the package brings, 4 Install.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Available tab with a search for control and the page of the control package.
> **Caption:** The page of a package says what it brings and what it needs before you install it.

## Install from the index

1. Open **Packages** in the Launcher, then the tab **Available**.
2. Type a word into *Search packages and examples…*, for example `control`, and choose a package.
3. Read its page. **App packages** lists the parts and the app each part is for. **Needs** names other packages, which are installed with it.
4. Press **Install**.

{kbd}`Ctrl K` is a shorter way. Type the package, or something in it, such as the block `kalman`: what you don't have stands under **Not installed**, and {kbd}`Enter` asks before it installs the package.

A notification says when it is done. The package is then under **Installed**, and apps that are open can use it. Its examples are on its page: **Open** shows one.

## Install in a terminal

```text
$ paperboat package search modelica
PACKAGE                    VERSION  INDEX         DESCRIPTION
modelica-standard-library  4.0.0    paperboatlab  The Modelica Standard Library 4.0.0, from …
$ paperboat package install modelica-standard-library
adding Modelica@4.0.0+maint.om for every folder (omc, network allowed for this step)…
PACKAGE           VERSION
Complex           4.0.0+maint.om
Modelica          4.0.0+maint.om
ModelicaServices  4.0.0+maint.om
installed modelica-standard-library 4.0.0
  modelica-library Modelica
```

To see first what an install would do, add `--dry-run`:

```text
$ paperboat package install control --dry-run
optimization 0.3.0: the plan (a dry run: nothing is installed)
  toolkit           optimization                          install       → Simplicial toolkits
  julia-package     JulixOptim                            install       → julia 1.11.9 runtime
  example           optimization/opt-01-beam-sizing       install       → Paperboat examples
  …
control 0.3.0: the plan (a dry run: nothing is installed)
  toolkit           control           install       → Simplicial toolkits, built on this computer …
needs package optimization *
```

`paperboat package install control@0.3.0` takes a certain version, and `--pre` also takes versions that are still being tested.

## Install blocks for Simplicial

Blocks come in *toolkits*. Some toolkits are ready to use, such as `optimization`. Others, such as `control`, are built on your computer while they are installed, and that needs CMake and a C++ compiler:

| System | Command |
| --- | --- |
| Fedora | `sudo dnf install cmake gcc-c++` |
| Ubuntu, Debian | `sudo apt install cmake g++` |
| macOS | `xcode-select --install`, and CMake from [cmake.org](https://cmake.org/download/) |

When one of them is missing, nothing is installed, and the message has the command for your system:

```text
$ paperboat package install control
paperboat: control 0.3.0 can't be installed; nothing was changed:
  toolkit control is built on this computer, and CMake isn't here: sudo dnf install cmake
```

[Simplicial's guide](pb:simplicial/guides/run/install-toolkits) shows how to use the blocks afterwards.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *… can't be installed* or *… was not installed*, with a reason | Nothing was changed. Read the reason, and press **Details**, when the message has it, for the rest. Repair the cause and install again |
| Some parts are on a tab **Waiting** | They are for an app you don't have. They are installed when you install the app |
| *… is running; try again when it is done* | One command changes packages at a time. Wait for the other |
| Something you added by hand is in the way | The message says so. In a terminal, `--replace` puts the package's version in its place |

## See also

- **Topics:** [[guides/packages/from-git-or-disk|Install a package from Git or disk]], [[guides/packages/examples|Open an example]], [[guides/packages/index-add|Add an index]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **Reference:** [[reference/launcher#packages|The Packages page]]
