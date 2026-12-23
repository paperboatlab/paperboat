# Make a package

Use this to reuse your own scripts, models or blocks, or to share them.

> [!note] Picture: paperboat-make-dialog
> **Shows:** the dialog Make a package.
> **State:** the hub **Furuta Lab** chosen; `arm-motor/design.jl` and `arm-motor/ArmMotor.mo` chosen, a `.csv` greyed; the name `lab-tools`; Install it for me now on.
> **Labels:** 1 where the files are, 2 the files, 3 the name, 4 the licence, 5 what it becomes.
> **Place:** here. Also in reference/launcher.md, section *Make a package*, with the same caption.
> **Crop:** the dialog.
> **Alt:** The dialog with a list of files, a name, a licence and the list It becomes.
> **Caption:** It becomes says what the files turn into: a Julia package and a Modelica library.

## Steps

1. Open **Packages** and press **Make a package…**.
2. Choose a hub or a folder, then the files. Files that nothing takes are greyed.
3. Type a name, check the licence and choose where the package goes.
4. Read **It becomes**, which lists the parts it will have.
5. Leave **Install it for me now** on, or turn it off to make the package without installing it, then press **Make package**.

## What you see when it worked

The package folder is made. With install on, a notification offers **Save as .pbpkg**, one file to share.

## Variations

- **The same dialog in every app.** **Make a package from these…** in an app's **Files** opens it with those files chosen.
- **What it starts with.** Version 0.1.0. The licence is CC-BY-4.0 for notes, models and subsystems, MIT for code, and both for a mix; you can change it. A name is up to 64 lower-case letters, digits and hyphens. The last folder you chose is remembered.
- **In a terminal.** `paperboat package make <name> <file>… [--to <folder> | --hub <hub folder>] [--license <spdx>]`. Add `--dry-run` to write nothing.
- **Share it.** `paperboat package pack <folder>` writes a `.pbpkg`.
- **In the hub.** A package in a hub's `packages/` folder travels with the hub.

Julia `.jl` files become a Julia package and Modelica `.mo` files a Modelica library, named after the package (`my-tools` becomes `MyTools`). Making a package copies your files and never moves them.

## If it doesn't work

The name is already installed: you are warned, not refused. A licence must be an SPDX identifier such as `MIT`.

## See also

- [Writing a package](../../develop/packages.md)
