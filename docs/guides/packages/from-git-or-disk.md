# Install a package from Git or disk

Use this for a package that is not in an index. It is shown as *unverified*.

## Steps

1. Open **Packages**.
2. Press **Install from Git or disk…**.
3. Type the path of a folder or a `.pbpkg` file, or a Git URL such as `https://…/x.git@v1.0.0`. **Choose a folder…** picks a folder.
4. Press **Install**.

## What you see when it worked

The package is on **Installed** with its source.

## Variations

- **In a terminal.** `paperboat package install --from <folder>|<file.pbpkg>|<git url>[@<tag>]`.

## If it doesn't work

The folder or repository needs a `paperboat-package.toml` ([Writing a package](../../develop/packages.md)).

> [!warning] Install only what you trust
> A package's parts are installed by the app or runtime that takes their kind, and code in them runs when you use it.

## See also

- [Make a package](make.md)
