# Writing an app for the platform

What an app needs to install, start and open like the others: its `app.toml`, a release archive, a server that takes `--port`, optional commands, and docs the site builds. This page will walk through adding one.

## The steps

From `config`'s `app.toml` section and `docs/apps.md`:

1. An `app.toml` at the top of its repository, and so of its release ([Configuration files](config.md)): its name and label, its `launch`, the next free home port, the runtimes it pulls, an `icon`; `uses`, the add-on kinds it acts on when they change, and `packages`, the packages that come with it ([Packages](packages.md)). Its CI runs `paperboat app check`, which says every problem. Until the app is in the package index, keep its entry in `apps.toml` beside it, for a `paperboat` that doesn't read `app.toml`. In the index (P9), the app is a package named after it: its release's archive as its `app` add-on, its examples from the same archive, and its `app.toml` beside the entry (`packages/<app>/<version>/app.toml`), so `app list` and `app install` know it before it is installed ([Packages](packages.md), "Apps from the index").
2. A release carrying `<name>-<version>-<os>-<cpu>.tar.gz` for each machine it runs on (`linux-x86_64`, `darwin-arm64`, …; the plain `<name>-<version>.tar.gz` is Linux x86_64's), each with one top folder; during development, `paperboat app install <name> --from <folder>` links a checkout (no `apps.toml` entry needed once it has an `app.toml`).
3. A server: `<launch> [<folder>] --port <port>`, run in the folder, ready when it listens on `127.0.0.1:<port>` ([docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md)).
4. Optionally, a refresh on `packages.changed`: the server subscribes to `paperboatd` and acts on an event whose kinds meet `PAPERBOAT_USES` (the *Package changes* section of [docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md#package-changes-pb258)).
5. Optionally a `commands.toml` with `cli`: its words join `paperboat`'s, the Launcher's and the TUI's.
6. Its manual in its repository's `docs/` (`index.rst`): the site builds it at `/apps/<name>/` and its `help.json` ([Writing the docs](docs.md)). The site's app page needs `pages/<name>.toml` in paperboatlab.github.io.

> [!note]
> TODO: the page: `@paperboatlab/ui`, the shell (`window.paperboatShell`), Help, examples.
