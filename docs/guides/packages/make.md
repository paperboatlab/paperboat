# Make a package

When you copy the same function or model from project to project, make it a package. Your files are then installed once and work in every folder, and you can give them to others as one file. Paperboat writes everything else that a package needs.

> [!note] Picture: paperboat-make-dialog
> **Shows:** the dialog Make a package.
> **State:** the hub **Furuta Lab** chosen; `design.jl` and `ArmMotor.mo` chosen, a `.csv` greyed; the name `lab-tools`; Install it for me now on.
> **Labels:** 1 the name, 2 where the files are and which, 3 what it becomes, 4 the licence, 5 where the package goes.
> **Place:** here. Also in reference/launcher.md, section *Make a package*, with the same caption.
> **Crop:** the dialog.
> **Alt:** The dialog with a name, a list of files, the table It becomes, a licence and a place.
> **Caption:** *It becomes* says what the files turn into: a Julia package and a Modelica library.

## Make it in a window

In an app, choose the files in **Files** and take **Make a package from these…** from the menu under the right mouse button. Or start in the Launcher: on **Packages**, press the plus at the end of the tabs, choose **Make a package…**, and pick a hub or a folder in the dialog.

1. Type a **Name**: small letters, digits and hyphens, such as `lab-tools`.
2. Tick the **Files**. Those that no app can take are grey.
3. Look at **It becomes**. It names each part and the app it is for.
4. Choose a **Licence**, the terms under which others may use your work. Models and subsystems start with CC-BY-4.0, code with MIT.
5. Choose **Where** the package goes: into the hub, so that it travels with your project, or into a folder.
6. Press **Make package**.

Your files are copied; the originals stay where they are. With **Install it for me now** on, the package is installed too, and you can use it at once. The notification offers **Save as .pbpkg…**, which writes the one file you can send.

## Use what is in it

The name decides how you call the parts. A package `lab-tools` becomes the Julia package and the Modelica library `LabTools`:

| You put in | You get | You use it as |
| --- | --- | --- |
| Julia scripts, `.jl` | A Julia package that offers all functions in them | `using LabTools` |
| Modelica models, `.mo` | A Modelica library | `LabTools.ArmMotor` in Articula |
| Subsystems of Simplicial, `.pss` | A library of blocks | The shelf **Subsystems** of Simplicial's **Block library** |

## Make it in a terminal

```text
$ paperboat package make lab-tools ArmMotor.mo design.jl --to ~/made
made /home/mei/made/lab-tools: julia-package (1 file), modelica-library (1 file)
$ paperboat package install --from ~/made/lab-tools
…
installed lab-tools 0.1.0
  julia-package LabTools
  modelica-library LabTools
$ paperboat package pack ~/made/lab-tools --to ~/made
packed lab-tools 0.1.0 → /home/mei/made/lab-tools-0.1.0.pbpkg
```

`--dry-run` says what each file becomes and writes nothing. `--hub <hub folder>` makes the package in a hub. [[reference/commands/packages#package-make|package make]] has the other options.

## Say what it needs

A subsystem may use blocks of a toolkit that the others don't have, and a model a library. If you make the package in Simplicial or Articula, the app finds out which ones your files use, and writes that into the package. Whoever installs it gets them too.

In a terminal you name the packages yourself, with a comma between several:

```text
$ paperboat package make lab-mixers mixer.pss --needs optimization --to ~/made
made /home/mei/made/lab-mixers: subsystem-library (1 file)
  needs package optimization ^0.3.0
```

## Tips

- The package starts at version 0.1.0. After a change, raise the version in its `paperboat-package.toml`. `paperboat package update` then brings the new version into your own apps, and others can see which file is newer.
- Whoever gets the file installs it as in [[guides/packages/from-git-or-disk|Install a package from Git or disk]].

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| A file is grey | No installed app takes files of this kind. Data such as `.csv` can't be a part on its own |
| *… isn't a package name* | Only `a` to `z`, `0` to `9` and hyphens are allowed, at most 64 of them |
| *… needs …, which is in no package: who installs … has to add it* | You added this toolkit or library by itself. Tell the others where it is, or [[develop/packages\|put it into a package]] |
| The dialog says that the name is taken | You have a package of that name from elsewhere. You can go on, but only one of the two can be installed |

## See also

- **Examples:** [[tutorials/own-package|Make a package of your own]]
- **Topics:** [[guides/packages/update-remove|Update and remove packages]], [[guides/hubs/share|Share a hub]]
- **Reference:** [[develop/packages|The package file]]
