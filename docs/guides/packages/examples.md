# Open an example

Examples come with apps and packages. Use one to see how something works.

> [!note] Picture: paperboat-examples-search
> **Shows:** the command search of an app, listing examples.
> **State:** Julix on its Start page; Ctrl K pressed and `example` typed; `paperboat-examples` installed, so that its examples are listed.
> **Crop:** the search dialog with a margin of the dimmed window.
> **Alt:** The command search of Julix with a list of examples.
> **Caption:** Examples of every app are listed. One of another app opens there.

> [!note] Picture: paperboat-examples-copy
> **Shows:** an example open in its app, with the line that offers a copy.
> **State:** the example 02 Notebook open in Julix, not run.
> **Crop:** the top of the window: the bar, the line at the top and the first lines of the script.
> **Alt:** Julix with an example, and a line above it that says it is read-only, with the key Copy to a folder….
> **Caption:** An example is read-only until you copy it.

## Steps

1. In an app, press {kbd}`Ctrl K`.
2. Type `example` and choose **Open example: <name>**.
3. To change it, press **Copy to a folder…** on the line at the top and choose a folder.

## What you see when it worked

The example opens read-only, in its app. The copy opens as an ordinary folder that is yours.

## Variations

- **From the Launcher.** A package's detail on **Packages** has **Open** (read-only) and **Install and open**.
- **One you don't have.** The list has a group **Examples in packages to install**; choosing one installs its package first.
- **In a terminal.** `paperboat example list`, `paperboat example search <text>`, `paperboat example open <example>`, `paperboat example copy <example> --to <folder>`.
- **Check them.** `paperboat example check <example>` runs it headless and compares the results with its golden files.

## If it doesn't work

An example that needs a missing app or package says so: install it first.

## See also

- [Install a package](install.md)
