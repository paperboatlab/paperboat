# Packages and indexes

A **package** is the one thing you install: a folder or repository with a `paperboat-package.toml`. It lists **app packages**, each of a **kind** that one app or runtime takes: a Simplicial toolkit, a Julia package, a Modelica library, examples, even an app. An **index** is a list of packages with their versions.

## Why it works this way

One installer serves every app. A new app brings its own kinds, so Paperboat does not need to know them. Every source is pinned to a commit or a checksum, so an install gives the same bytes later.

## What it means in practice

- A package is installed for you, in every folder. There is no install for one folder only.
- A folder's own Julia `Project.toml` is Julia's, and comes first in that folder.
- A part whose app is missing waits, and installs when the app does.
- An app can bring packages with it, at the versions it needs. They change with the app.
- An install that would change the version of a package you have is refused with the reason.
- The index of paperboatlab is signed. A package from a folder or file is shown as *unverified*.

## See also

- [Add packages](../guides/packages/index.md)
- [Writing a package](../develop/packages.md)
