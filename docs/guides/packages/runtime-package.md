# Add a Julia, Python or Modelica package

Use this when your code needs a library.

> [!note] Picture: paperboat-runtime-package-search
> **Shows:** the search for a Julia package.
> **State:** the Runtimes page, Julia chosen, the tab Packages; `ControlSystems` typed in Search Julia packages, the result ControlSystemsBase opened so that its versions show.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Packages tab of Julia with a search and a card to add ControlSystemsBase.
> **Caption:** Choose a version, or keep the newest.

> [!note] Picture: paperboat-runtime-package-offer
> **Shows:** the offer to install a Paperboat package that brings the Julia package.
> **State:** `JulixPlot` searched and Add pressed, while the package `julixplot` isn't installed.
> **Crop:** the dialog.
> **Alt:** A dialog that offers the package julixplot and lists what it brings.
> **Caption:** When a Paperboat package has what you ask for, the Launcher offers it with everything it brings.

## Steps

1. Open **Runtimes** in the Launcher.
2. Choose the runtime: **Julia**, **Python** or **OpenModelica**.
3. Open **Packages**.
4. Search for the package, or type its name, and press **Add**. When a card opens to choose a version, press **Add <name>** on it.

## What you see when it worked

The package is listed. A running Julix or Malachite session takes up a new package with no restart. After an update or a removal, restart the session.

## Variations

- **In a terminal.** `paperboat addon add julia-package <name>`, `python-package` or `modelica-library` likewise. `paperboat package add <runtime> <name>` also works.
- **A version.** Add `@<version>` to the name.
- **A Julia package from Git.** `paperboat addon add julia-package <git url>@<tag>`. It is pinned to the commit that the tag names, so a tag that moves later does not change what you have. `@<commit>` pins a commit.
- **Check first.** Add `--dry-run` for a Julia or Python package: it checks the package against what you have and adds nothing.

## If it doesn't work

- The package is refused: it would change the version of a package you have. Nothing changed. The message names the conflict.
- **A check that stopped before it finished** changes nothing. Run it again.
- Python packages are installed for you on this computer only: another computer needs them added again.

## See also

- [Runtimes and containers](../../concepts/runtimes.md)
- [Update and remove packages](update-remove.md)
