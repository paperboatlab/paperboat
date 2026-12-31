# Commands for packages

Find, install, make and repair packages. A *package* brings one or more *app packages*, such as a toolkit for Simplicial or a package for Julia. An *index* is a list of packages.

## package list

Lists the packages you have.

```sh
paperboat package list [<runtime>]
```

```text
PACKAGE     VERSION  APP PACKAGES  FROM
julixbase   0.4.1    1             index:paperboatlab julixbase@0.4.1
julixplot   0.2.4    2             index:paperboatlab julixplot@0.2.4
step-tools  0.1.0    1             /home/mei/made/step-tools
```

With the name of a runtime, such as `paperboat package list julia`, it lists what that language can use.

Where a part of a package is one that you added yourself, a line under the table says that yours is the one that loads, and names the command that removes it.

## package search

Searches the indexes: names, descriptions, and what is in the packages. Without a word it lists every package.

```sh
paperboat package search [<text>]
paperboat package search julia <name> [--refresh]
```

```text
$ paperboat package search kalman
PACKAGE  VERSION  INDEX         DESCRIPTION
control  0.3.0    paperboatlab  Control blocks: filters, nonlinear and …
```

The second form searches Julia's own list of packages, the *General* registry. Paperboat keeps a copy of that list for a day; `--refresh` fetches it again.

## package info

Shows what is in a package before you install it.

```sh
paperboat package info --from <folder>
paperboat package info julia <name> [--refresh]
```

```text
$ paperboat package info --from ~/made/lab-tools
lab-tools 0.1.0
licence (none)
app packages:
  julia-package     LabTools          julia-package
  modelica-library  LabTools          modelica-library
```

The second form describes a package of Julia's General registry. That is kept for a day too, unless you add `--refresh`.

## package install

Installs a package, with the packages it needs. Each part goes to the app or language it is for.

```sh
paperboat package install <name>[@<range>] [options]
paperboat package install --from <folder, .pbpkg file or Git address> [options]
```

| Option | What it does |
| --- | --- |
| `@<range>` | A version, such as `@0.3.0`, or a range, such as `"control@>=0.2.0 <0.4.0"`. Every version in it has three numbers |
| `--from` | Installs from a folder, a file or a repository. After the address, `@v1.0.0` names a tag |
| `--dry-run` | Says what would happen, and changes nothing |
| `--index <index>` | Takes the package from this index, if several have it |
| `--pre` | Also takes versions that are still being tested |
| `--replace` | Puts the package's version in the place of a part that you added by hand |
| `--hub <hub folder>` | Also lists the package in the hub's `hub.toml`, under `[packages]`, as `^<version>`; one that is installed already is only listed. With `--from`, installs a package from the hub's own folder `packages` |
| `--accept-rewrite` | Installs a version whose contents have changed since you last had it. Ask its author first why |

```text
$ paperboat package install modelica-standard-library --dry-run
modelica-standard-library 4.0.0: the plan (a dry run: nothing is installed)
  modelica-library  Modelica  install       → omc 1.27.1 runtime
```

What the package needs and you don't have, or have too old, comes from the indexes, and is installed or updated first. This holds with `--from` as well, but not with `--from` and `--hub` together: there the message names the command that installs it.

Without a range in `@<range>`, the newest version that runs with your Paperboat and that your apps take is installed; a line says what a newer one waits for. Where an app has to be updated for anything of the package to work, or for the version that you name, the command asks in a terminal whether to update it with the install. In a script nothing is asked: the package is installed and waits, and a line names the command that updates the app.

A package that can't be installed on your computer changes nothing. The message says what is missing, and for a missing program the command that installs it. If the install is cut short, the next command that changes packages takes out what was in.

## package update

Installs the newer version of the packages you name, or of all: the newest that runs with your Paperboat and that your apps take. What a new version needs comes with it, as at an install.

```sh
paperboat package update [<package>…] [--pre] [--dry-run]
```

```text
$ paperboat package update step-tools
…
updated step-tools 0.1.0 → 0.2.0
```

Each is looked for where it came from: an index, a repository or a folder. A package from a `.pbpkg` file isn't updated: the message has the two commands that put a newer file in its place. Packages that come with an app follow the app. For a package that has left its index, the line says since when and what to install instead.

`--dry-run` says what would change, and changes nothing. `--pre` also takes versions that are still being tested.

## package remove

Removes a package, with everything it brought.

```sh
paperboat package remove <package>
```

A package that others need is removed only after them. If it lives in a hub, its folder and its line in the hub stay. A part that is gone already counts as removed.

## package status

Says in one line how many packages you have.

```sh
paperboat package status [--hub <hub folder>]
```

```text
2 packages, 1 loose app package · 9 kinds
```

*Loose* are the app packages that you added one by one, without a package.

`--json` gives the whole list behind these numbers, and the app packages that wait for an app. With `--hub`, it also has the name, the number and the folder of that hub.

## package doctor

Compares the list of what is installed with what is there: toolkits, libraries of subsystems, templates, examples, runtimes, apps, and the Julia, Python and Modelica packages that Paperboat added.

```sh
paperboat package doctor [--fix]
```

```text
$ paperboat package doctor
Nothing to fix: every app package is where its record says.
```

`--fix` puts back what is gone, at the version that was there, and takes out what an install left that was cut short. A runtime that can't be asked is named as not checked. [[guides/packages/repair|Repair packages]] shows it with an example.

A package that has left its index is named with what to install instead, or, once that is installed, with the command that removes the old one.

## package check

Looks at what somebody needs or has made, in three ways:

| You give | It says |
| --- | --- |
| A folder with a package that you make | What is wrong with its `paperboat-package.toml` |
| The folder of a hub | Which packages the hub needs, and which of them you have |
| `--needs <json>` | The same for a list. The apps use it when they open a file |

```text
$ paperboat package check ~/servo-parts
/home/mei/servo-parts/paperboat-package.toml: servo-parts is a good paperboat-package.toml
```

It ends with exit code 1 if there is a problem. A line that begins with *warning:* names something that makes the package hard to find, such as a missing description. The package is good all the same.

## package make

Makes a package from files of yours. The files are copied.

```sh
paperboat package make <name> <file>… [--needs <package>[@<range>],…]
                       [--to <folder> | --hub <hub folder>]
                       [--license <licence>] [--dry-run]
```

```text
$ paperboat package make lab-tools ArmMotor.mo design.jl --to ~/made
made /home/mei/made/lab-tools: julia-package (1 file), modelica-library (1 file)
```

The package gets a folder of its own, made in the folder that `--to` names or else in the one you are in. `--hub` makes it inside a hub, in its folder `packages`. The licence is a short name such as `MIT` or `CC-BY-4.0`. `--dry-run` says what each file becomes, and writes nothing.

`--needs` names the packages that yours needs, with a comma between several. They are installed together with yours. Without a range, it takes the version that you have, or else the newest in the indexes:

```text
$ paperboat package make lab-mixers mixer.pss --needs optimization --to ~/made
made /home/mei/made/lab-mixers: subsystem-library (1 file)
  needs package optimization ^0.3.0
```

## package new

Starts an empty package, for those who write its parts by hand.

```sh
paperboat package new <name> [--to <folder>]
```

```text
$ paperboat package new my-blocks --to ~/new
made /home/mei/new/my-blocks/paperboat-package.toml
```

Without `--to` its folder is made in the one you are in.

## package pack

Checks a package and writes it into one file to send.

```sh
paperboat package pack [<folder>] [--to <folder>]
```

```text
$ paperboat package pack ~/made/lab-tools --to ~/made
packed lab-tools 0.1.0 → /home/mei/made/lab-tools-0.1.0.pbpkg
```

Both folders are the one you are in, unless you name them. Files that a program is still writing aren't packed.

## package provides

Says which package has a certain block, module or library.

```sh
paperboat package provides <kind> <name>
```

```text
$ paperboat package provides toolkit kalman
control 0.3.0 (paperboatlab): toolkit control provides kalman
```

## package offer

Says which packages you could install to get a certain app package, and what else each of them brings. For one that can't be installed on your computer as it is, a line below the list says why.

```sh
paperboat package offer <kind> <name>[@<version>]
```

```text
$ paperboat package offer julia-package JulixOptim
PACKAGE       VERSION  INDEX         CONTENTS
optimization  0.3.0    paperboatlab  toolkit optimization, julia-package …
$ paperboat package offer toolkit control
PACKAGE  VERSION  INDEX         CONTENTS
control  0.3.0    paperboatlab  toolkit control, needs optimization *
toolkit control is in package control 0.3.0, which can't be installed on this computer yet:
  toolkit control is built on this computer, and CMake isn't here: sudo dnf install cmake
```

## addon add

Adds a single app package, without a Paperboat package around it: a package from Julia's registry or from PyPI, a Modelica library, a toolkit from a repository.

```sh
paperboat addon add <kind> <name>[@<version>] [--dry-run] [--yes | --only]
paperboat addon add <kind> <folder, file or Git address> [--name <name>]
```

| Option | What it does |
| --- | --- |
| `--dry-run` | Checks whether it fits what you have, and adds nothing |
| `--yes` | If a Paperboat package contains it, installs that package |
| `--only` | Adds only this one in that case, without asking |
| `--name <name>` | Gives it another name than its folder or repository has |

```text
$ paperboat addon add julia-package MatrixEquations
checking MatrixEquations against your packages (julia)…
adding MatrixEquations for every folder (julia, network allowed for this step)…
```

`paperboat package add julia MatrixEquations` is an older way to write the same.

## addon list

Lists every app package, those of your packages and those you added yourself.

```sh
paperboat addon list [<kind>] [--loose]
```

```text
KIND              NAME       OWNER      BY             FROM
julia-package     JulixBase  julixbase  runtime julia  https://github.com/…@v0.4.1
julia-package     JulixPlot  julixplot  runtime julia  https://github.com/…@v0.2.4
modelica-library  Modelica   loose      runtime omc    Modelica@4.1.0
```

With a kind, such as `julia-package`, it lists only those. `--loose` lists only those that belong to no package.

## addon remove

Removes an app package that you added yourself.

```sh
paperboat addon remove <kind> <name>
```

If an app or a package brings the same one, that takes the place of yours. Here somebody had added an older version of what comes with Julix:

```text
$ paperboat addon remove julia-package JulixBase
…
JulixBase: the one you added is gone, the one that comes with Julix (0.4.1) is in its place
```

## addon kinds

Lists the kinds of app packages, and which app or language takes each.

```sh
paperboat addon kinds
```

```text
KIND               BY              WHERE IT GOES        SCOPE
app                paperboat       Paperboat apps       user
runtime            paperboat       Paperboat runtimes   user
example            paperboat       Paperboat examples   user
julia-package      runtime julia   Julia package        user
modelica-library   runtime omc     Modelica library     user
python-package     runtime python  Python package       user
template           app malachite   Malachite templates  user
toolkit            app simplicial  Simplicial toolkits  user
subsystem-library  app simplicial  Subsystems           user
```

## index list

Lists the indexes that packages are found in.

```sh
paperboat index list
```

```text
INDEX         FROM                                             PACKAGES
paperboatlab  https://github.com/paperboatlab/paperboat-index  7         the platform's
lab           /home/mei/lab-index                              1         yours
```

## index add

Adds an index: a folder or a Git repository with packages.

```sh
paperboat index add <name> <folder or Git address> [--key <public key>]
```

```text
$ paperboat index add lab ~/lab-index
added index lab
```

With `--key`, Paperboat accepts only what was signed with that key, an `ssh-ed25519` one.

## index remove

Takes an index off the list. The packages that you installed from it stay.

```sh
paperboat index remove <name>
```

## index update

Reads the indexes again now, all of them or the one you name, instead of after an hour.

```sh
paperboat index update [<name>]
```

```text
$ paperboat index update
index paperboatlab is up to date
```

## toolkit list

Lists the toolkits, Simplicial's libraries of blocks.

```sh
paperboat toolkit list
```

```text
TOOLKIT       KIND      STATE      DESCRIPTION
base          base      installed  The eight packages every station can use: …
control       optional  available  Control blocks: filters, nonlinear and …
```

## toolkit info

Shows the version, the licence and the blocks of a toolkit, read from its repository.

```sh
paperboat toolkit info <toolkit> [--refresh]
```

What it says is kept for an hour; `--refresh` reads the repository again.

## See also

- **Topics:** [[guides/packages/index|Add packages]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **Reference:** [[reference/packages|Packages]], the rules, and [[reference/commands|All commands]]
