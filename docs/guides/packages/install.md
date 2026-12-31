# Install a Paperboat package

A Paperboat package adds something to your apps: blocks for Simplicial, a Modelica library, a Julia package with its examples, or several of these together. You find packages in an index, a published list that Paperboat reads. The index of Paperboat Lab is there from the start.

![The Available tab with a search for control and the page of the control package.](../../shots/paperboat-install-packages-available-light.webp)

*The page of a package says what it brings and what it needs before you install it.*

## Install from the index

The numbers are those in the picture.

1. Open **Packages** in the Launcher, then the tab **Available**, and type a word into *Search packages and examples…*, for example `control`.
2. Choose a package. Its page opens at the right.
3. See what it brings. **App packages** lists the parts and the app each part is for. **Needs** names other packages, which are installed with it, or updated where yours is too old.
4. Press **Install**. All of it goes in, or everything stays as it was.

{kbd}`Ctrl K` is a shorter way. Type the package, or something in it, such as the block `kalman`: what you don't have stands under **Not installed**, and {kbd}`Enter` asks before it installs the package.

A package can ask for a newer app than you have. You get the newest version of it that your apps take, and its page says what a newer one waits for. Where nothing of it would work without the app's update, the key is **Install and update** with the app's name, and it does both.

A package may also have parts for an app that you don't have. It installs without a question about them, and they go in when you install the app. Paperboat doesn't download Julia or OpenModelica for a package when no app of yours uses the language.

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

Where an app has to be updated, for anything of the package to work or for the version that you name, the command asks, in one question, whether to update the app with it. With `y` it does both. With no, the package is installed and waits for the app.

## Install while a hub is open

While a [[concepts/hubs|hub]] is in use, what you install in the Launcher is installed for you as always, and listed in the hub as well: its `hub.toml` gets the package and the versions that will do, so that whoever has the hub sees what it needs. In a terminal, `--hub` with the hub's folder does the same, and the command ends with a line such as *Pendulum lists it now: control = "^0.3.0"*. `paperboat package check` with the hub's folder says which of the listed packages a computer lacks.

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
| A part of a package does nothing | Its app isn't installed or is too old for it, or its language isn't here. The package's page shows the part as *waiting*. It goes in when you install or update the app |
| *… is running; try again when it is done* | One command changes packages at a time. Wait for the other |
| Something you added by hand is in the way | The message says so. In a terminal, `--replace` puts the package's version in its place |

## See also

- **Topics:** [[guides/packages/from-git-or-disk|Install a package from Git or disk]], [[guides/packages/examples|Open an example]], [[guides/packages/index-add|Add an index]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **Reference:** [[reference/launcher#packages|The Packages page]]
