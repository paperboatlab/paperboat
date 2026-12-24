# The package file

A Paperboat package is a folder or repository with a `paperboat-package.toml`. The file names the package and lists its add-ons, each for the app or runtime that takes its kind: a Simplicial toolkit, a Julia package, a Modelica library.

## The package manifest

`paperboat-package.toml` sits at the root of the package's folder or repository. Two worked examples are in `tests/data/packages/`. `optimization` adds a Julia package and a Simplicial toolkit; `patio` is an app, a runtime, a Modelica library and a paid edition.

```toml
paperboat-package = 1                 # the format version

[package]
name        = "optimization"          # a-z, 0-9 and -, unique in an index
version     = "0.2.0"                 # a published version never changes
label       = "Optimization"
description = "Solver blocks for Simplicial and JulixOptim for Julia"
license     = "GPL-3.0-only"          # SPDX
publisher   = "paperboatlab"
repo        = "https://github.com/paperboatlab/paperboat-package-optimization"
icon        = "icon.svg"              # optional: a .svg or .png inside the package
paperboat   = ">=0.3.0"               # the Paperboat it needs

[dependencies]                        # other packages, by range
# control = "^0.3.0"

[[addon]]
kind     = "toolkit"                  # whichever installed app or runtime declares it installs it
name     = "optimization"
source   = { git = "https://github.com/paperboatlab/simplicial-toolkit-optimization.git", tag = "v0.1.1", commit = "4fb48b07af4a0797471ce548675a433bfa3111fd" }
provides = ["lp", "nlp", "qp"]        # block types, modules, libraries: what files can ask for
host     = ">=0.1.0"                  # the range of the declaring app's or runtime's version
```

- **`[package]`**: `name` and `version` are required, and the rest are optional. `version` is strictly a version (`1.2.3`, `1.2.3-beta.1`), because it names folders.
  - `alias` (from Paperboat 0.16.0): other words people use for it, four to eight: `alias = ["solver", "minimise"]`. `package search` matches them, and `package search` and `package list` give them in `--json`. Plain text, at most 8 words of 24 characters: what is past that doesn't count, and `package check` warns about it. A package that must still install in an older Paperboat leaves it out: up to 0.15.0 the key is refused.
- **`[dependencies]`**: Other packages, each with a range read by the version rule below. A package with no add-ons and only dependencies is a bundle.
- **`[[addon]]`**: `kind`, `name` and `source` are required.

  - `kind` is matched against the kinds installed apps and runtimes declare, so a new app brings new kinds without a change to Paperboat.

  - `provides`: what the add-on provides (block types, modules, libraries).

  - `host`: a version range over the app or runtime that declares the kind.

  - `optional = true`: the add-on may fail without failing the package.

  - `description`: what it is, in one line (at most 500 characters). `package search` matches it, and an index shows it before the package is installed (an example's, pb#296).

  - `alias`: other words for the add-on, as for the package.

  - `app`: the app it opens in, for an add-on that is opened in one (an example). It is said before install; installed, an example's own `example.toml` decides.

  - `plugin = { url, sha256 }`: a prebuilt plugin the app installs with the add-on, an https file and its SHA-256 (64 lowercase hex). It is one file, the same on every platform: a toolkit's `<name>.plugin.wasm`, so Simplicial builds nothing and needs no compiler ([simplicial#412](https://github.com/paperboatlab/simplicial/issues/412)). `package install` (and a waiting add-on, when its app comes) fetches it into `<PAPERBOAT_HOME>/cache/plugins/<sha256>/` (or finds it there) and checks it. Bytes that aren't the pinned ones are never kept, and the app isn't run. The app's `install` gets the checked file in `PAPERBOAT_ADDON_PLUGIN` (below); how Simplicial installs and runs it is in its technical notes, [The plugin ABI](pb:simplicial/technical/toolkit-plugins#the-plugin-abi). An index's `scripts/check_index.py` fetches each one and refuses one that its URL no longer serves.

  - An add-on is unique by kind and name within a package.
- **`source`**: Always pinned, in exactly one of five forms:

  - `{ git, commit, tag? }`: a full 40-character commit (a tag can move). The repository is `https://`, `git://`, `ssh://` or `user@host:path`. It is never a local path (`file://`) and never a transport helper (`ext::`). Each part is spelled out: the user and the host start with a letter or a digit, a host has only letters, digits, `.` and `-`, a port only digits, and an `user@host:path` path doesn't start with `-`. So nothing ssh or git could read as an option gets through;
  - `{ url, sha256, platforms? }`: an https archive and its SHA-256, built for the machines `platforms` names (below);
  - `{ path }`: inside the package, relative, never `..`;
  - `{ registry, version }`: the ecosystem's own registry (General, PyPI, the OpenModelica index) at one version in that registry's own scheme (`2024.2`, `1.0rc1`, `4.0.0+maint.om`). A pin has a digit and only letters, digits and `. _ + ! -`, so `latest` and ranges are refused;
  - `{ store, artifact, platforms? }`: a paid artifact (see below).

  **Platforms**. An archive holds binaries for some machines only, so a `url` source names them: `platforms = ["linux-x86_64"]`, from `linux-x86_64`, `linux-arm64`, `darwin-arm64` and `darwin-x86_64`, or `["any"]` (alone) for an archive the same on every machine (examples, data, a WebAssembly toolkit). `aarch64` is read as `arm64` (`linux-aarch64` is `linux-arm64`); Paperboat always writes `arm64`. A `url` source that names none is `linux-x86_64`'s only, as every archive before was. A `store` source names its platforms the same way. A `git`, `path` or `registry` source has no `platforms`: it is built or resolved on the machine (a toolkit that needs a compiler says why when the machine has none). An add-on built for several machines lists one source per build, each with its `platforms`, no machine in two of them: `source = [{ url = "…/simplicial-0.3.0-linux-x86_64.tar.gz", sha256 = "…", platforms = ["linux-x86_64"] }, { url = "…/simplicial-0.3.0-darwin-arm64.tar.gz", sha256 = "…", platforms = ["darwin-arm64"] }]`. A list holds `url` or `store` sources only. The add-on installs from the build for this machine; with none, it is `no-build` (below), and nothing is downloaded. `package install --dry-run --json` gives every build under the add-on's `sources`, and `built_here = false` when none is this machine's. An entry that uses `platforms` or a list says `paperboat = ">=0.9.0"`: an older Paperboat refuses the key.

  A `git` or `url` source may add `subdir`: that folder of the repository or archive is the add-on, not its top. It is relative, with no `..` or `.` part, no `\`, not absolute and not starting with `~`, and the folder must be there, inside the repository even through links, or nothing is installed. One repository can so serve a toolkit and its examples at one pinned commit: `source = { git = "…", tag = "v0.2.0", commit = "…", subdir = "examples/opt-01-beam-sizing" }`. The add-on is recorded as `<git>@<tag>#<subdir>`. On a `url` source, `subdir` is read and checked the same way, inside the archive's one top folder, and the add-on is recorded as `<url>#<subdir>` (below, "Archive sources").

**The icon.** `icon` names a `.svg` or `.png` file inside the package (relative, never `..`, no URL). The Launcher's Packages page shows it from the installed package's kept copy, when it is a plain file of 64 KB or less; otherwise, and for a package that isn't installed, it shows the generic `package` icon.

**Paid fields.** `package.entitlement` (`publisher/product`, one or a list), `package.editions`, an add-on's `edition` and `store` sources are read and checked now. They have no effect: paid packages are not available. A gated add-on (a store source or an edition) needs `package.entitlement`. Paperboat and every app are free to use. paperboatlab sells paid packages and services; only paperboatlab sells packages, and anyone else publishes free packages only (the open-core charter, `CHARTER.md`).

**What is refused.** Paperboat refuses an unpinned source, a path that leaves the package, a range the version rule can't read, a package that depends on itself, and an add-on listed twice. The error names the key (`addon[1].source.commit: missing`). For a TOML syntax error, it names the line and column. There is no key for scripts: installing an add-on runs only the installer of the app or runtime that declares its kind.

**A key it doesn't know.** Opening or installing passes over it, so a manifest written for a newer Paperboat works in an older one (from 0.15.1; before, every unknown key was refused). `package check <package folder>` names it, because it can also be a typo. Two things are still refused:

- a key that decides what may run or be reached, who signed it, where it comes from or what it needs (`permissions`, `network`, `mounts`, `signer`, `repo`, `paperboat`; the list is `decides()` in `src/lib/manifest.cpp`), or one a letter away from such a key (`mouts`): passing over it would drop a limit without a word;
- any unknown key inside `source` and `plugin`.

A new key that limits something gets one of those words, or its package says which Paperboat it needs (`paperboat = ">=0.16.0"`), which an older one refuses by name. An `app.toml` and a `runtime.toml` are read the same way.

## Kinds: who installs what

An add-on's `kind` goes to the one installed app or runtime that declares it. Nothing in Paperboat names a kind or an app, so a new app brings new kinds by shipping its own declaration:

- the platform's `kinds.toml`: `app`, `runtime` and `example` ([Configuration files](config.md));

- a runtime's `[packages] kind`: `julia-package` (julia), `python-package` (python), `modelica-library` (omc);

- an installed app's `<PAPERBOAT_HOME>/apps/<app>/addons.toml`:

  ```toml
  [[handles]]
  kind    = "toolkit"
  label   = "Simplicial toolkits"
  scope   = "user"                     # user: installed for you, in every folder (the only scope)
  install = ["toolkit", "install", "{name}", "--path", "{dir}"]
  remove  = ["toolkit", "uninstall", "{name}"]
  list    = ["toolkit", "list", "--json"]
  after   = "Restart the station to load its blocks"
  ```

  The app's `cli` (from its `commands.toml`) runs the `install`, `remove` and `list` words, with `{name}` and `{dir}` filled in. `{dir}` is always a folder: Paperboat fetches a git source itself. `list` prints a JSON array of `{name, version?, installed?, builtin?}`. When the add-on comes with a package, `install` runs with `PAPERBOAT_ADDON_VERSION` set to the version it has there (its source's `version`, a version tag, else the package's), and that version is recorded with it, so `package check` compares it. An app keeps it as the version it installed (a toolkit from a folder was "local"). A loose `paperboat addon add` has none. An add-on with a `plugin` installs with `PAPERBOAT_ADDON_PLUGIN` set to the checked file in the cache. `addons.toml` has no word for it, so an app that doesn't read it installs as before (Simplicial reads it: `toolkit install --plugin`).

  An `addons.toml` of the wrong shape (no `kind`, a kind with other characters than letters, digits, `.`, `_` and `-`, or `handles` not a list of tables) is skipped whole, with a warning. An app counts only while it is installed (its `<PAPERBOAT_HOME>/apps/<app>.toml` marker), and a runtime by its newest manifest.

## Examples in packages: the `example` kind

A package can hold its own examples beside its other add-ons. Each is one `[[addon]]` of kind `example` whose source is an ordinary example folder, with an `example.toml` (`kind`, `app`, `name`, `description` and its `[[check]]` s, as paperboat-examples' are):

```toml
[[addon]]
kind   = "example"
name   = "lqr-cart"
source = { path = "examples/lqr-cart" }
```

The platform installs it (`via = "example"` in `kinds.toml`), so nothing names an app: the app it opens in is its own `example.toml`'s `app`. An example whose app isn't installed is still installed: it is only files.

- **Its id is** `<package>/<example>`: `optimization/lqr-cart`. The plan, the record in `installed.toml` and `addon remove` all name it so, so two packages can each have an example of one name. `paperboat addon add example <folder>` adds a loose one as `local/<folder's name>`.
- **It goes to** `<PAPERBOAT_HOME>/examples/<package>/<example>/`, copied without what a build or a run leaves (`build/`, `.venv/`, `__pycache__/`, `.git`), inside the package's install transaction. The folder is read-only on disk: an example opens read-only, and `example copy` makes your own.
- `package update` installs the new version's folder whole, so a file the new version dropped is gone, and `package remove` deletes it (with its package's folder once that is empty). Copies you made are never touched.
- `package doctor` reports a recorded example whose folder is gone, and one that is there but not recorded.

Once its package is installed, `example list` and `example search` list an example with the rest, `--package <name>` lists one package's, and every app's {kbd}`Ctrl K` has it as **Open example: …** (the apps read `example list --app <app>`). `--json` gives each entry `source` (`package`, `local` or `examples`), `package`, `version` and `root` (`<PAPERBOAT_HOME>/examples`, so the folder is `<root>/<package>/<example>` as for paperboat-examples' `<root>/<group>/<example>`). While paperboat-examples still has groups, they are listed too; a package example with the same id wins.

`example open <package>/<example>` opens it in place, read-only, as every example. For a package you don't have, whose newest version in an index has that example, it offers to install the package: in a terminal it asks, installs it and opens the example. With `--json` or no terminal it fails (exit 2), and `--json` gives `{"error", "install": {"package", "version", "command"}}` for an app to offer.

A package tests its examples with `paperboat example check --package <name>` ([Examples and their checks](examples.md)).

**Before install.** An index entry lists a package's add-ons, so its examples are known before it is installed. `package search <text>` also matches every add-on's name and `description` (and gives both, with `app`, in `--json`). `example search <text> --index` adds the examples of the packages you don't have, from the newest version in the index that owns each name: `source` `index`, with `package`, `version`, `index` and `install` (the command); in a table, `(install <package> <version>)`. `example list --index` lists them after the rest, every one at once: an app's {kbd}`Ctrl K` reads `example list --app <app> --index --json` and offers to install the package when one is opened.

## Packages that come with an app

An app can bring packages with it: they are the app's, not your choice. Its `app.toml` (or, for an app without one, its `apps.toml` entry) pins each at an exact version, `packages = { julixplot = "0.4.1" }`:

- `app install` and `app update` install them from the indexes at that version, through the resolve check, and record each with `by = "app:<app>"` in `installed.toml`. A release that changes a pin moves the package to the new version; one it no longer pins goes.
- A move is `package update`'s: the pinned version must be in an index before anything is removed, the move is written down (one cut short is put right by the next package command), and if the pinned version can't install, the version you had comes back from its kept source, never from an index, still the app's (or yours).
- A pin that can't install is said on stderr and never fails the app: `package doctor` reports it.
- `package remove` and `package update` refuse one ("julixplot comes with Julix: it goes when Julix goes"), and `package update` with no name skips them.
- `app uninstall` removes them, unless another package needs one.
- A package you had installed yourself before an app pinned it stays yours too (`yours = true`): the app's version wins, and removing the app keeps it. One you installed from a folder, a repository or a `.pbpkg` is never moved: it stays at its version ("julixplot 1.0.0 is yours, from \<folder\>: it stays as it is"), and `package doctor` doesn't count it against the pin.
- `package doctor` reports one that is missing or at another version ("julixplot 0.4.1 comes with Julix, but isn't installed"); `--fix` installs the pinned version.

`package status` gives each package `pinned_by` (`{app, label, version}` or `null`), `yours` and `used_by`: the installed apps that use one of its kinds, by their `uses` (below) or the kinds they declare.

**The kinds an app uses.** `uses = ["julia-package"]` in its `app.toml` (or `apps.toml` entry) lists the kinds an app acts on when they change, besides the ones it declares itself. A runtime's kind needs listing: Julix declares no kind, since the `julia` runtime takes `julia-package`. A client passes an app the `packages.changed` events whose `kinds` meet its `uses`. `app list --json` shows `uses` and `packages`.

## See also

- [[develop/index|Develop for Paperboat]]
