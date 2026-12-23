# Writing an app

What an app needs so that Paperboat installs, starts and opens it like the others. The full contract is [docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md).

## The steps

1. Put an `app.toml` at the top of the repository and of each release: the name and label, `launch`, a free home port, the runtimes it pulls, an `icon`; `uses`, the kinds it acts on when they change; and `packages`, the packages that come with it ([Configuration files](config.md), [Writing a package](packages.md)).
2. Check it, in its CI too: `paperboat app check` says every problem. Until the app is in a package index, keep its entry in `apps.toml` beside it, for a `paperboat` that does not read `app.toml`.
3. Write a server started as `<launch> [<folder>] --port <port>`, in the folder, ready when it listens on `127.0.0.1:<port>`.
4. Publish releases with one archive for each system it runs on, `<name>-<version>-<os>-<cpu>.tar.gz` (`linux-x86_64`, `darwin-arm64`; the plain `<name>-<version>.tar.gz` is Linux x86_64), each with one top folder. While developing, `paperboat app install <name> --from <folder>` links your checkout.
5. Optionally, listen for `packages.changed` from `paperboatd` and refresh what you use.
6. Optionally, add a `commands.toml` with `cli`: its words join `paperboat`'s, the Launcher's and the terminal's.
7. Publish it as a package in an index, with the app's archive as its `app` add-on and its `app.toml` beside the entry, so `app list` and `app install` know it before it is installed.
8. Write its docs as a hub in `docs/` ([Writing docs](writing-docs.md)). Its page on the website needs `pages/<name>.toml` in [paperboatlab.github.io](https://github.com/paperboatlab/paperboatlab.github.io).

## What the other apps share

The interface package `@paperboatlab/ui`, the shell (`window.paperboatShell`), Help and examples are optional, and make an app behave like the rest.

## See also

- [Architecture](architecture.md)
- [APIs and protocols](api.md)
