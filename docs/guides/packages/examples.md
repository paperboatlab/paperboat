# Open an example

Examples come with apps and packages. Use one to see how something works.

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
