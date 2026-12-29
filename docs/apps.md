# App servers

What `paperboat` tells an app's server when it starts one (`app open`, `example open`, `session
restart`), and what the server can ask of it back. The server is a native process, its own process
group, with its output in `<runtime dir>/sessions/<app>-<port>.log`.

```text
<launch> [<folder>] --port <port>        cwd: the folder (none: $HOME, the Start page)
```

## Examples (pb#85)

An example is opened where it is: an installed package's in `<home>/examples/<package>/<example>`
(pb#296), a paperboat-examples checkout, `$PAPERBOAT_EXAMPLES_DIR`, or GitHub's copy in
`<home>/cache/examples`. Its server is told so explicitly; it doesn't need to work it
out from where the folder is.

| what | where |
| --- | --- |
| `PAPERBOAT_EXAMPLE=<id>` | the server's environment, when `example open <id>` started it (`hubs/lab`, `julix/02-plots`), or `app open` on that example's folder (another app's morph into this one on the example). Never set otherwise: a server started for a plain folder or a copy (`example copy --open`) has none, even when paperboat itself was run with one |
| `"example": "<id>"` | the session's record (`session list --json`, `app open --json`); `""` for a plain folder |
| `?example=<id>&name=<name>[&to=<folder>][&cache=1]` | the page's URL, for the kit's `ExampleBanner` |
| `root` | every entry of `example list --json` (and `example open --json`): the folder the examples are in, so a server can tell whether a folder is an example's without knowing the rules for finding them. Every example is `<root>/<group>/<example>` with the id `<group>/<example>`; for a package's, `root` is `<home>/examples` and the group is the package |
| `source`, `package`, `version` | every entry of `example list --json`: `package` (an installed package's: its name and version), `local` (one added with `addon add example`) or `examples` (paperboat-examples'; `package` and `version` null) |

`app open` on an example's own folder (`<root>/<group>/<example>` with its `example.toml`, under one of
the places above; nothing is fetched to tell) opens it as that example, as `example open` does but
without the page's query: the server knows from `PAPERBOAT_EXAMPLE`. So an app's morph into another app
on an example (`app open <app> <the example's folder> --no-open`) keeps it an example, read-only with
its banner (QA of Morph mode, X3). A session is reused only when it was opened as the same example, or
both as none; `session restart` keeps `PAPERBOAT_EXAMPLE`.

A server that has `PAPERBOAT_EXAMPLE` asks paperboatd for its runtimes with `"readonly": true`
(`acquire`, [control.md](control.md#read-only-projects-examples-pb85)): the runtime can read and run
the example but not write into it, on every backend (podman/docker `:ro`, Landlock on Linux,
`sandbox-exec` on macOS, else refused), and its working directory is the lease's own work folder, so
outputs written by relative path land there. A write into the example fails with an error that says it
is read-only and to copy it.

## What each app should switch to

Today each app works out "this is an example" from the folder's location and protects it in its UI and
its server. With the above, each can drop the guess:

- **Simplicial** (simplicial#73): read `PAPERBOAT_EXAMPLE` in `start_session` instead of matching the
  folder against `cache/examples` and `PAPERBOAT_EXAMPLES_DIR`; show the banner and Copy from it even in
  a window opened without `?example=`; acquire stations on an example with `"readonly": true`.
- **Julix** (julix#45): read `PAPERBOAT_EXAMPLE` instead of `cache/examples`, `PAPERBOAT_EXAMPLES_DIR`
  and `example list`; acquire its session runtimes with `"readonly": true` and drop the temporary copy
  of the example for native runs (relative writes go to the lease's work folder, and absolute writes
  into the example now fail too).
- **Malachite** (malachite#73): read `PAPERBOAT_EXAMPLE` for a hub opened as an example instead of
  working it out; acquire the hub's runtimes with `"readonly": true`.
- **Articula** (articula#57): read `PAPERBOAT_EXAMPLE` for the "this is an example" state; pass
  `"readonly": true` with the omc lease so the native omc backend is held to it as well (the container
  mount is `:ro` already).

Any app: `example list --json`'s `root` replaces a copy of paperboat's rules for where examples live.

## Package changes (pb#258)

`app open` starts an app's server with two more variables:

| what | where |
| --- | --- |
| `PAPERBOAT_FROM=<app>` | the server's environment; the CLI lines it runs inherit it, so a package change it makes reaches the bell as "from <its label>" (`packages.changed`'s `from`, `docs/control.md`). An app started some other way sets it itself |
| `PAPERBOAT_USES=<kind>,<kind>` | the server's environment: the kinds it uses, its `app.toml` (or `apps.toml` entry) `uses` and the kinds it declares itself (`addons.toml`), comma-separated |

To act on a change, an app subscribes on its paperboat-control/0 connection (`subscribe`) and, on a
`packages.changed` whose `kinds` meet `PAPERBOAT_USES` (`eventForApp` in `@paperboat/client`), refreshes:

- **Julix** and **Malachite**: a new package needs no restart. The julia runtime's load path has the
  user's environment (`@paperboat`), so a new Julia package works with `using` in the running session,
  and completions are asked of the session each time; the app says which package is ready. A new
  Python package imports at the next cell: the python runtime puts the user's site-packages on the path
  before every cell, the first package you add included, and Malachite also runs
  `importlib.invalidate_caches()` on the news. An update reaches only a restarted Julia or Python session: one that
  loaded the old version keeps it, so the app says the update takes effect after a session restart and
  offers it.
- **Articula**: loads a new Modelica library into its omc session with `loadModel`, and loads an updated
  one again the same way (`loadModel` finds the new version once the old one's folder is gone), then
  reads its library tree again.
- **Simplicial**: offers to restart a running station whose toolkit changed (*Restart station* or
  *Later*); the station runs the blocks it loaded until then.

## Results files: `views` (paperboat#512)

An app's `apps.toml` entry (or its `app.toml`) says which file types it handles in two lists of bare extensions, lower
case, without the dot:

| key | what |
| --- | --- |
| `opens` | the types it owns: another app opens such a file in it (by a morph of the window, or a new window). One app each |
| `views` | the types it opens but doesn't own. Every app views `pbr`, the Paperboat container ([pbr/container.md](pbr/container.md)): a run's results, from any app or script |

A type is in one of an app's two lists, never both: `app check` and `app list` refuse `views = ["md"]` beside
`opens = ["md"]`, as they refuse a value that isn't an extension. `paperboat app list --json` carries each app's
`views` beside its `opens` (an empty list when it has none).

**Where a `.pbr` opens.** In the app that wrote it: its manifest's `origin.app`, read from the zip's first entry (the
kit's `pbrHead` and `resultsOwner`), else in the app the user is in. Every app's Files does this on a double-click and
in Open in. The Launcher, handed a `.pbr` (`paperboat-launcher runs/motor-step.pbr`, or a `file://` URL as the desktop's
Open with gives it, also to a Launcher already running), runs `paperboat app open <app> <the file's folder> --no-open`
and opens that app's window on `?open=<file name>`. The Launcher is no app, so when the app that wrote it isn't
installed (or the manifest can't be read): a script's results (`origin.app = "script"`) open in Julix, else in the
first installed app that views `pbr`, in `apps.toml`'s order; with none installed, its window says so.
