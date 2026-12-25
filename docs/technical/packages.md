# Packages

A Paperboat package is the one thing you install: a folder or repository with a `paperboat-package.toml` that lists add-ons, each for whichever app or runtime handles its kind (a Simplicial toolkit, a Julia package, a Modelica library, …). The design is pb#252. This page grows with each phase, and describes only what has shipped.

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

[[addon.blocks]]                      # optional: a block of `provides` in words, for the search
type        = "qp"
label       = "Quadratic program"
description = "Solves a quadratic program at each step"
alias       = ["optimiser", "mpc"]
```

- **`[package]`**: `name` and `version` are required, and the rest are optional. `version` is strictly a version (`1.2.3`, `1.2.3-beta.1`), because it names folders.
  - `alias` (from Paperboat 0.16.0): other words people use for it, four to eight: `alias = ["solver", "minimise"]`. `package search` matches them, and `package search` and `package list` give them in `--json`. Plain text, at most 8 words of 24 characters: what is past that doesn't count, and `package check` warns about it. A package that must still install in an older Paperboat leaves it out: up to 0.15.0 the key is refused.

- **`[dependencies]`**: Other packages, each with a range read by the version rule below. A package with no add-ons and only dependencies is a bundle.
- **`[[addon]]`**: `kind`, `name` and `source` are required.

  - `kind` is matched against the kinds installed apps and runtimes declare, so a new app brings new kinds without a change to Paperboat.

  - `provides`: what the add-on provides (block types, modules, libraries).

  - `blocks` (from Paperboat 0.16.0): the words of single blocks, each an `[[addon.blocks]]` table with the block's `type` as in `provides`, and its `label`, `description` and `alias`, with the limits of the add-on's own. `package search` matches them, and the search of every app has them (`paperboat list`, below). A block without them is found by its type. Words for a block that `provides` doesn't list, or a second table for one, don't count, and `package check` warns about them. A package that must still install in an older Paperboat leaves them out: up to 0.15.0 the key is refused.

  - `host`: a version range over the app or runtime that declares the kind.

  - `optional = true`: the add-on may fail without failing the package.

  - `description`: what it is, in one line (at most 500 characters). `package search` matches it, and an index shows it before the package is installed (an example's, pb#296).

  - `alias`: other words for the add-on, as for the package.

  - `app`: the app it opens in, for an add-on that is opened in one (an example). It is said before install; installed, an example's own `example.toml` decides.

  - `plugin = { url, sha256 }` (from Paperboat 0.6.0, pb#483): a prebuilt plugin the app installs with the add-on, an https file and its SHA-256 (64 lowercase hex). It is one file, the same on every platform: a toolkit's `<name>.plugin.wasm`, so Simplicial builds nothing and needs no compiler ([simplicial#412](https://github.com/paperboatlab/simplicial/issues/412)). `package install` (and a waiting add-on, when its app comes) fetches it into `<PAPERBOAT_HOME>/cache/plugins/<sha256>/` (or finds it there) and checks it. Bytes that aren't the pinned ones are never kept, and the app isn't run. The app's `install` gets the checked file in `PAPERBOAT_ADDON_PLUGIN` (below); how Simplicial installs and runs it is in its [technical manual](https://paperboatlab.org/apps/simplicial/technical_manual.html), *The toolkit plugin ABI*. An index's `scripts/check_index.py` fetches each one and refuses one that its URL no longer serves.

    A Paperboat older than 0.6.0 doesn't know the key and can't read an entry that has it. In an index such an entry is `packages/<name>/<version>/paperboat-package.toml`, a folder that Paperboat never reads (see "Indexes", below), so it sees only the package's other versions and says nothing. The optimization package 0.2.3 is such an entry: Paperboat 0.5.0 installs 0.2.0 (the toolkit at v0.2.2), which Simplicial builds from source (CMake and a C++ compiler).

  - An add-on is unique by kind and name within a package.
- **`source`**: Always pinned, in exactly one of five forms:

  - `{ git, commit, tag? }`: a full 40-character commit (a tag can move). The repository is `https://`, `git://`, `ssh://` or `user@host:path`. It is never a local path (`file://`) and never a transport helper (`ext::`). Each part is spelled out: the user and the host start with a letter or a digit, a host has only letters, digits, `.` and `-`, a port only digits, and an `user@host:path` path doesn't start with `-`. So nothing ssh or git could read as an option gets through;
  - `{ url, sha256, platforms? }`: an https archive and its SHA-256, built for the machines `platforms` names (below);
  - `{ path }`: inside the package, relative, never `..`;
  - `{ registry, version }`: the ecosystem's own registry (General, PyPI, the OpenModelica index) at one version in that registry's own scheme (`2024.2`, `1.0rc1`, `4.0.0+maint.om`). A pin has a digit and only letters, digits and `. _ + ! -`, so `latest` and ranges are refused;
  - `{ store, artifact, platforms? }`: a paid artifact (see below).

  **Platforms** (pb#415). An archive holds binaries for some machines only, so a `url` source names them: `platforms = ["linux-x86_64"]`, from `linux-x86_64`, `linux-arm64`, `darwin-arm64` and `darwin-x86_64`, or `["any"]` (alone) for an archive the same on every machine (examples, data, a WebAssembly toolkit). `aarch64` is read as `arm64` (`linux-aarch64` is `linux-arm64`); Paperboat always writes `arm64`. A `url` source that names none is `linux-x86_64`'s only, as every archive before was. A `store` source names its platforms the same way. A `git`, `path` or `registry` source has no `platforms`: it is built or resolved on the machine (a toolkit that needs a compiler says why when the machine has none). An add-on built for several machines lists one source per build, each with its `platforms`, no machine in two of them: `source = [{ url = "…/simplicial-0.3.0-linux-x86_64.tar.gz", sha256 = "…", platforms = ["linux-x86_64"] }, { url = "…/simplicial-0.3.0-darwin-arm64.tar.gz", sha256 = "…", platforms = ["darwin-arm64"] }]`. A list holds `url` or `store` sources only. The add-on installs from the build for this machine; with none, it is `no-build` (below), and nothing is downloaded. `package install --dry-run --json` gives every build under the add-on's `sources`, and `built_here = false` when none is this machine's. An entry that uses `platforms` or a list says `paperboat = ">=0.9.0"` (the first release that reads them): an older Paperboat refuses the key.

  A `git` or `url` source may add `subdir`: that folder of the repository or archive is the add-on, not its top (pb#260). It is relative, with no `..` or `.` part, no `\`, not absolute and not starting with `~`, and the folder must be there, inside the repository even through links, or nothing is installed. One repository can so serve a toolkit and its examples at one pinned commit: `source = { git = "…", tag = "v0.2.0", commit = "…", subdir = "examples/opt-01-beam-sizing" }`. The add-on is recorded as `<git>@<tag>#<subdir>`. On a `url` source, `subdir` is read and checked the same way, inside the archive's one top folder, and the add-on is recorded as `<url>#<subdir>` (below, "Archive sources").

**The icon.** `icon` names a `.svg` or `.png` file inside the package (relative, never `..`, no URL). The Launcher's Packages page shows it from the installed package's kept copy, when it is a plain file of 64 KB or less; otherwise, and for a package that isn't installed, it shows the generic `package` icon (pb#258).

**Paid fields.** `package.entitlement` (`publisher/product`, one or a list), `package.editions`, an add-on's `edition` and `store` sources are read and checked now. They do nothing until paid packages are switched on (pb#262). A gated add-on (a store source or an edition) needs `package.entitlement`. Paperboat and every app are free to use. paperboatlab sells paid packages and services; only paperboatlab sells packages, and anyone else publishes free packages only (the open-core charter, `CHARTER.md`).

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

  The app's `cli` (from its `commands.toml`) runs the `install`, `remove` and `list` words, with `{name}` and `{dir}` filled in. `{dir}` is always a folder: Paperboat fetches a git source itself. `list` prints a JSON array of `{name, version?, installed?, builtin?}`. When the add-on comes with a package, `install` runs with `PAPERBOAT_ADDON_VERSION` set to the version it has there (its source's `version`, a version tag, else the package's), and that version is recorded with it, so `package check` compares it. An app keeps it as the version it installed (a toolkit from a folder was "local"). A loose `paperboat addon add` has none. An add-on with a `plugin` installs with `PAPERBOAT_ADDON_PLUGIN` set to the checked file in the cache (from Paperboat 0.6.0). `addons.toml` has no word for it, so an app that doesn't read it installs as before; Simplicial reads it from 0.4.0 (`toolkit install --plugin`).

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

## Adding one add-on: `paperboat addon`

The low-level way, for developers and tinkerers. It adds one add-on of any declared kind, with no package, index or account:

```text
paperboat addon kinds                                     # the kinds, who takes each, and the scope
paperboat addon add toolkit ~/src/my-toolkit              # a folder, given to the handler as it is
paperboat addon add toolkit https://github.com/me/tk.git@v0.2.0 --name tk
paperboat addon add julia-package Plots                   # a runtime's kind: for you, in every folder
paperboat addon add runtime ~/ros2/runtime.toml           # a runtime manifest, into the catalog
paperboat addon list [<kind>] [--loose]
paperboat addon remove toolkit tk
```

`<source>` can be any of these:

- a folder;
- a git URL, with `@<tag>` for a tag (for a runtime's kind, `@<commit>` too: below);
- a file (a `runtime.toml`);
- for a runtime's kind, a name with an optional `@<version>`.

The name comes from the folder or repository unless `--name` gives it.

Paperboat clones a git source itself:

- one commit deep, with no submodules and no credential prompt;
- with git's `ext` transport off, and `file://` only when you typed it;
- into `<PAPERBOAT_HOME>/cache/addons/`.

A checkout or a folder with a link that points outside it (`key -> ~/.ssh/id_ed25519`, or `../../x`) is refused before any handler sees it, because a handler copying the checkout would carry what the link points at. Links that stay inside are fine. The checkout is handed to the handler and removed once it has installed, or when anything fails, a timed-out clone included. The commit is recorded. Adding the same `url@tag` again says so when the tag has moved since.

- **The installed add-ons: `<PAPERBOAT_HOME>/packages/installed.toml`**: The one record of what packages and loose add-ons installed, and where. Each `[[addon]]` has these fields:

  - `kind` and `name`;
  - `owner`: `loose`, or the package it came with;
  - `by`: who installed it;
  - `source`;
  - `commit`, for a git source;
  - `version`, for a runtime's kind: the version the add put in (new in the runtime's list, the asked one if there are two), which `addon remove` takes out (and no other);
  - `there_before`, for a runtime's kind whose add put in nothing new: the version that was already there, which `addon remove` leaves;

  An add of a name you have a record of replaces that record. The same version again stays the one Paperboat put in (never `there_before`). Another version: the one the old record had put in is removed from the disk, as `addon remove` would take it, when it is still there beside the new one (omc keeps a folder per version; Pkg and pip have replaced it already), so an upgrade leaves nothing that no record names. That is so whether the new version is put in or was already on disk (a dependency brought it, pb#343): the record then says it was `there_before`, and the old one goes all the same. A version that was there before stays. - `project`, for a project's add-on (none: the user scope, every folder); - `added`.

  `paperboat addon` and `paperboat package` write it; don't edit it by hand. `addon remove` refuses an add-on that came with a package, and points to `package remove`.

## Checking the record: `paperboat package doctor`

`package doctor` compares `installed.toml` with what each kind's handler says is installed: an app's `list`, the runtime folders in `<PAPERBOAT_HOME>/runtimes`, and the installed apps. It reports, one line each, with the command that fixes it:

- an add-on recorded but not installed. One that a package brought (a toolkit taken out in its app since): `--fix` puts it back from the package's kept source, and its record stays as it was, also when it can't go in now. `package install` of that package says the same instead of "is installed";
- an add-on installed but not recorded (one `simplicial toolkit install` put there directly, or a runtime folder copied by hand);
- a record whose kind nothing takes any more (not one waiting for its kind: that one is meant to wait, and installs when its kind comes, pb#322);
- an add-on that still waits though an app or runtime takes its kind now: its install failed when the kind came (a toolkit whose plugin couldn't build on a computer without CMake), with why, kept on its record as `failed` (pb#444). Installing the package again is not the way (it is installed): `--fix` tries it again, once what it lacked is there;
- an add-on of an app's kind installed for another version of that app than the one installed now ("toolkit optimization went in for Simplicial 0.3.0, and Simplicial is 0.4.1 now: it may not load it"). Each such add-on's record keeps `host_version`, the app's version it went in for (from Paperboat 0.6.0). `app update` installs them again for the new version itself, with their package, from its kept source (as an update puts a package back) and says so; doctor says one it couldn't, and `--fix` tries again (QA of 0.6.0, NB4). An add-on installed by Paperboat 0.5.0 or older has no `host_version`, so neither sees it as stale: after an `app update`, a toolkit installed under 0.5.0 stays built for the old Simplicial, and doctor says nothing ([paperboat#537](https://github.com/paperboatlab/paperboat/issues/537)); remove its package and install it again;
- a kind two apps declare;
- an `addons.toml` it had to skip;
- a package recorded twice ("qa-crayons has 2 records (0.2.0, 0.1.0)"): remove it, then install it again.
- a package missing an add-on it asks for (read from its kept manifest, as an install plans it, so a paid, optional or skipped one isn't expected): "qa-crayons 0.2.0 asks for julia-package Crayons, which isn't recorded as its". When that add-on is loose at another version, it says so instead: "julia-package Crayons 4.1.1 is loose, but qa-crayons 0.2.0 asks for it at 4.1.0". Either way: remove the package, then install it again.
- an app installed before 0.6.0 that its index package would adopt, one at a version no index has, and an index package's app whose `app.toml` isn't its index's (see "Apps from the index", below).

`--fix` adopts what is installed but not recorded (as `loose`), drops loose records with nothing behind them, installs the add-ons still waiting for a kind that is taken now, installs again the add-ons installed for another version of their app, and puts back what a package brought that is gone. It never deletes an add-on. It never drops a record a package brought, nor one whose app's `addons.toml` it had to skip: those kinds are unknown for now, not gone. It exits 1 while something is left to fix, so a script can check it. A runtime's kind isn't checked: each project's own files (Julia's `Project.toml`), and the user scope's environment, say what they have.

## Telling the apps: `packages.changed` and `packages.failed`

Installing stays in the CLI. After each command that can change what is installed (`package install|update|remove`, `package doctor --fix`, `addon add|remove`, `app install|update|uninstall`, whose waiting add-ons install), the CLI compares the record before and after and tells a running `paperboatd`:

- `packages.changed` with the add-ons added and removed, their kinds, and the packages installed, updated or removed, when the record changed;
- `packages.failed` with the package and why, when an install, update or remove was refused or rolled back, so the record is as it was.

After any command that leaves `paperboat list` (below) with other rows than those last told, it also tells `list.changed`: an app installed from its release or a folder, or an index with something new in it, changes no package but changes what a search can find.

The daemon passes each on to every subscriber, so the Launcher's bell and the apps hear of a change started anywhere, a terminal included. An app's server learns the kinds it uses from `PAPERBOAT_USES` and is `from` itself through `PAPERBOAT_FROM`, both set by `app open` ([docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md#package-changes-pb258), with what each app does on a change; what a user sees: [When a package changes while an app is open](../user/tasks.md#when-a-package-changes-while-an-app-is-open)). The daemon doesn't watch `installed.toml`: a refusal changes no file, and only the CLI knows which kinds changed. A `--dry-run` says nothing, and with no daemon running none is started: no app is listening then, and the Launcher reads `packages.status` (`paperboat package status --json`) when it connects. A hand edit shows on the next read, and `package doctor` covers it. The fields are in `docs/control.md`; `from` is `PAPERBOAT_FROM` (the Launcher sets `launcher`, the terminal UI `tui:<pid>`), else `terminal`.

`paperboat package status [--json]` is the whole record in one read: each package with its add-ons, each add-on with where it goes (`goes_to`: the declarer and its label) and, for an example, the app it opens in (`app`, from its `example.toml`), the loose add-ons, the ones waiting for their kind, and the kinds. It changes nothing.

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

## The old words

`paperboat package add|remove <runtime> <name>` still works, says its new form (`paperboat addon add|remove <kind> <name>`), and records what it adds, for you, as below. A runtime given with its version (`julia@1.11`) keeps the old behaviour. `package list`, `package search` and `package info julia` are unchanged. Simplicial's own `toolkit install` keeps working too; `package doctor --fix` records what it installed.

## Every folder: the user scope

A runtime's kind (`julia-package`, `modelica-library`, `python-package`) installs **once for every folder** (pb#257; Python's since pb#158), as a toolkit does. `addon kinds` shows its scope as `user`.

**User scope only** (the owner, 2026-12-06): a package is installed for you, in every folder, or not at all. `--project` is gone from `package install`, `update`, `add`, `remove` and `list` and from `addon add`, `remove` and `list`: given, it fails with the same command without it to type instead, quoted to paste as it is (`instead` in `--json`). `package folders` is gone. A folder's own Julia `Project.toml` is Julia's, not Paperboat's, and still comes first in that folder.

- **What a folder had from before** stays on disk and keeps working: its package volume is still on its sessions' path, first. `package doctor` lists each add-on recorded in a folder, and `package doctor --fix` installs it for you from where it came (a git URL again, never the same name from General; through the check below, so one that conflicts stays as it was and is said) and drops the folder's record. A package's add-on stays the package's. Nothing in the folder is removed.
- **Letting one go** that can't be installed for you: `paperboat addon remove <kind> <name> --project <dir>` (the only command that still takes `--project`, and only for a record from before) removes it from that folder and drops its record; a folder that is gone just loses the record (`runtime prune` removes its volume). A package's add-on goes with `package remove <package>`. Doctor's hint names the command.
- **A runtime with no user scope** (someone else's `runtime.toml` without `user_start`): its kind can't be installed. `addon kinds` shows its scope as `none`; `addon add` refuses it, and a package's add-on of that kind is `skipped`.
- **Where it goes:** each runtime has a user volume under paperboatd's state. The package scripts write it, in a lease of their own (`scope = "user"`). For omc every other lease reads it and never writes it. For Julia it is the shared depot, which every folder's (not read-only) session already has writable, so a folder's own code could change `@paperboat` too, as it could change the depot's packages before; an example's session can't.
- **Julia:** the stacked environment `@paperboat` in the shared depot, with `JULIA_LOAD_PATH = "@:@paperboat:@v#.#:@stdlib"` (`@v#.#` is empty in the image; natively it keeps the host user's `~/.julia/environments/v1.11`, Revise and the like).
- **Python** (pb#158): a venv in Python's user volume (`/work/user/venv`, `PAPERBOAT_USER_VENV`), made inside the image so wheels match its libc. Every Python session puts it on `sys.path` after the folder's own venv. An add installs with what the user has pinned as pip constraints, so it never moves a package the user already has. `package list python` lists everything the venv has, dependencies too, so a package added again that was already there (as another's dependency) is recorded as there before, and its remove leaves it.
- **Checked first:** before anything goes in, the adds run on a scratch copy of what every folder has (for Julia, `Pkg` resolves them on a copy of `@paperboat`, without precompiling: the real add precompiles, and reuses what the check downloaded). For Python, pip resolves the adds with the user's top-level packages asked for again and everything the user has pinned, as a dry run (in a scratch venv when the user has none yet); pip's error and what caused it are the reason given. A dependency that conflicts refuses the add with the resolver's words, and nothing is changed. `package install` checks all of a package's add-ons of one runtime together, before any of its add-ons goes in. Julia's scratch copy sits beside `@paperboat`, so a made package's relative Manifest path resolves there too (#402), and each check first removes what a killed check left behind (#410). A check that ends without its verdict (killed, say) is not a conflict: the CLI says it *stopped before it finished*, with its exit code and signal, and changes nothing (exit 1). `addon add <runtime's kind> … --dry-run` (and `package add … --dry-run`) is this check alone: it adds nothing and writes no record; another kind has nothing to check and refuses `--dry-run` (exit 2) (#411, #413).
- **A folder's own Julia environment wins in its folder:** a session's project comes first on the load path, so a `Project.toml` that pins another version of a package you have uses its own.
- **Modelica (omc):** the user volume's `.openmodelica/libraries`, on `OPENMODELICALIBRARY` after the project's, read-only in sessions. Natively omc's own `~/.openmodelica/libraries` is already the user's.
- **Records:** `installed.toml` records an add-on with no `project` (one with a `project` is from before, see above). `paperboat package list julia` lists your packages.
- **Packages:** `package install` sends a package's add-ons of such a kind to the user scope (`install … , for every folder` in the plan), and `package remove` takes them out again.

```text
paperboat addon add julia-package Example                 # in every folder's sessions: using Example
paperboat package list julia                              # what every folder has
paperboat addon remove julia-package Example
```

**From a git repository, at a tag** (from Paperboat 0.5.0, pb#432). A runtime's package can come from a repository instead of its registry, where the runtime fetches one (its `add_url`; Julia's `Pkg.add(url=…)`), with the same `<git url>@<tag>` as any add-on. The runtime fetches the repository itself, so Paperboat first asks the repository which commit the tag is (`git ls-remote`, with the same protocols as its own fetch; an annotated tag gives its commit) and hands the runtime the URL and that commit (its `add_url_rev`; Julia's `Pkg.add(url=…, rev=<commit>)`), never the tag, which can move. `@<commit>` (all 40 hex digits) pins that commit as it is; with neither, it is the default branch as it is now. The record keeps `source = <url>@<tag>` and the `commit`; adding the same `url@tag` again says when the tag has moved since, and pins where it is now. A tag the repository hasn't adds and records nothing. The add-on is named as the runtime lists it (`JulixPlot.jl` is the Julia package `JulixPlot`), or `--name` names it.

```text
paperboat addon add julia-package https://github.com/paperboatlab/JulixPlot.jl@v0.2.0
paperboat package add julia https://github.com/paperboatlab/JulixPlot.jl@v0.2.0   # the old words, the same
paperboat addon remove julia-package JulixPlot
```

**By name, from a package.** A name the runtime's registry hasn't (JulixPlot isn't in Julia's General) can still be a package's add-on in the indexes. `addon add julia-package JulixPlot` then fails with the registry's words and the package to install: `JulixPlot comes in the package julixplot: paperboat package install julixplot`. JulixPlot is the free package `julixplot` in paperboat-index, which installs it at its pinned tag and commit for every folder, with its example.

## Installing a package

```text
paperboat package install --from ./optimization [--dry-run]
paperboat package install --from https://github.com/me/my-package.git@v1.0.0
paperboat package list
paperboat package remove optimization
```

`--from` takes a folder, a `.pbpkg` file (see below), or a git repository, with `@<tag>` for a tag. Paperboat clones a repository as it clones an add-on's, refuses one that links outside itself, records its commit, and removes the checkout once the add-ons are in.

Each add-on gets one state in the plan (`--dry-run` shows the plan and installs nothing):

- **`install`**: It goes to the app or runtime that declares its kind.
- **`adopt`**: You already added it with `paperboat addon add`. It isn't installed again, and it becomes the package's too. It stays yours: removing the package leaves it installed, loose again.
- **`share`**: Another package already brought it. It isn't installed again, and both packages own it. It is removed with the last package that needs it.

  A `registry` source is that version only: an add-on you have at another version (added by you, or another package's), or at a version Paperboat didn't record (the runtime's list gave none), is neither adopted nor shared, but a `conflict` (pb#321), and the install is refused before anything changes: "qa-conflict needs six 1.16.0, and you have 1.17.0 (added by you): paperboat addon remove python-package six, then paperboat package install qa-conflict". Held by other packages, it names each to remove, one after the other. The package's own record is never in the way: `package update` of a version that moves its own pin (humanize 4.11.0 to 4.12.3) replaces it, unless you or another package hold it too.

  `--replace` takes the way out in one install when the add-on in the way is yours alone, at a version Paperboat recorded (state `replace`): the package's version takes its place, and the record becomes the package's. Removing the package later removes it. If the install fails anyway, yours is put back at the version you had, loose as it was. The refusal names it: "…; or paperboat package install modelica-standard-library --replace, which puts 4.0.0+maint.om in its place". This is how an MSL that Articula 0.3.0 added itself (Modelica 4.1.0, loose) makes way for the index's `modelica-standard-library`. Held by another package, it stays a conflict.
- **`pending`**: No installed app or runtime takes its kind. It is recorded as waiting, with its own source, and installs when an app or runtime that takes the kind is installed (`app install`, or `addon add runtime`). Two packages waiting for the same add-on share one waiting record, so it installs once and both own it. It then becomes the package's like the others. One that fails keeps waiting and says why; it never fails the app's install. Its record keeps why (`failed`, in `addon list --json` too), `package doctor` says it, and `package doctor --fix` tries it again; `package install` of its package says so instead of "is installed" (pb#444).

  An app's install of an add-on that fails takes out what it wrote, through the app's own `remove`, so the app doesn't list a half-installed one (a toolkit's sources with no plugin). One recorded before the install stays as it was. A runtime's kind installs for every folder when the runtime has a user scope; one that hasn't keeps waiting.
- **`skipped`**: A runtime's kind with no user scope can't be installed, so it is left out. A runtime's kind from `git` is the repository at its pinned commit, which the runtime fetches itself (its `add_url_rev`; Julia's `Pkg.add(url=…, rev=<commit>)`, pb#260): never a checkout, and never the tag, which can move. It is left out where the runtime has no `add_url_rev`. A folder installs through the runtime's `add_path` when the runtime takes files (`make`): one from a `path` (a made package's, `package make`, #379), and a `git` source's `subdir` or an archive's folder, which Paperboat fetches (P9, pb#261; below, "A package's own folder"). For a runtime that takes none they are left out.
- **`incompatible`**: The declaring app's or runtime's version is outside the add-on's `host` range.
- **`conflict`**: Two installed things declare the kind, or a `registry` add-on is pinned at another version than the one you have (above).
- **`unlicensed`**: A paid add-on. Paid packages aren't switched on yet (pb#262).
- **`unsupported`**: A registry source for an app's kind.
- **`no-build`**: No source of the add-on is built for this machine (pb#415): "app simplicial: no build for darwin-arm64; it is built for linux-x86_64". The install is refused before anything is downloaded, the builds there named; an optional add-on is left out instead.

Installing is one transaction:

- Every `install` add-on goes through `paperboat addon add`, with the same handlers and checks. `path` sources come from inside the package. `git` sources are cloned at their tag and must still be at the pinned commit, or the tag has moved and nothing is installed. `url` sources come from the archive's folder in the cache (below). `registry` sources go to the runtime's `[packages]` scripts as `name@version`.
- When one add-on fails, the ones installed before it are removed again, last first, and the error says what was rolled back. An app the package put in place goes too, and the app that was there before (a release, or the link to your checkout) comes back as it was. Nothing is recorded.
- An install that is ended half way (killed, a power cut; from 0.17.0) is taken back whole. It is written down before its first change, in `packages/installing/<name>.toml` (what it installs, the add-on it is at, what it replaced, the apps it put in place), and the note goes when it is over. The next command that changes packages takes back what an install with a note left had put in, once it has the packages' lock, and says so; what can't be taken back (a folder in use, or without rights) is said with its path and tried again by the one after, and holds up nothing else. A command that only reads changes nothing: it shows the record as it was before that install and says on one line that it was cut short, and `package doctor --fix` takes it back at once. An app update from a GitHub release isn't noted: a killed one leaves the version that is in place.
- When all are in, each becomes the package's, and so do the adopted and shared ones. `installed.toml` keeps `owners` (every package that needs it), `owner` (the first of them, or `loose`) and `yours` (you added it before a package did). Pending add-ons are recorded with why they wait. The package itself is recorded as a `[[package]]`: name, version, source, commit and dependencies.

### Archive sources

An add-on whose source is `{ url, sha256, subdir? }` (P9, pb#261) installs from an https archive, a `.tar.gz`:

- it is downloaded once into `<PAPERBOAT_HOME>/cache/sources/<sha256>`. Every add-on that names the same archive (an app and its examples, say) takes it from there, and so does a later install, so nothing is downloaded twice. Only `https` is followed, redirects too;
- its SHA-256 must be the one the package gives, before anything is unpacked. One that differs says `doesn't match the SHA-256 its package gives`, and nothing is installed or kept;
- it is unpacked with the same checks as a `.pbpkg` (below, "Making a package"): no member absolute or with `..`, no fifo, device or hard link, its size capped, and no link that points out of it;
- it must hold one top folder. The add-on is that folder, or its `subdir`;
- what passed these checks is stamped `<sha256>.ok` beside its folder, and only a stamped folder is taken from the cache. A folder there without its stamp (a command stopped halfway) is removed and the archive downloaded and checked again.

Then the kind's own install runs from that folder, as for a `git` source. An app from an archive is a copy in `<PAPERBOAT_HOME>/apps/<app>`, never a link into the cache. The app that was there before waits beside it until the package is installed, and comes back if the package fails, with its own pinned packages: those the new app brought go with it. An add-on from an archive that waits for its kind keeps the `url` and `sha256`, and takes the archive from the cache (or downloads it again) when its kind arrives. A runtime's kind from an archive is a folder its runtime's `add_path` installs (below, "A package's own folder").

An install that is killed part-way (a power cut, `kill -9`) is taken back by the next command that changes packages (below).

Before anything is installed:

- every package in `[dependencies]` must be there, at a version in its range. One you don't have comes from the indexes first, with what it needs itself, found and planned as for an install by name (below); a line says which, each with its version, before anything is fetched. They and the package go in as one: if one fails, all of them are taken out again. One that no index has, or an index that can't be read, is refused with its name, and nothing changes. One you have at another version is never moved. With `--hub` nothing is fetched, as opening a hub installs no index package: the refusal names the command that does;
- the plan must have no problems (this Paperboat outside `package.paperboat`, or a required add-on incompatible, in conflict or unsupported);
- the package must not already be installed. Remove it first; `package update` comes later.

`package remove <package>` takes the package off each add-on's owners, last first:

- an add-on another package still needs stays;
- one you had added yourself stays, loose again;
- a waiting one only loses its record;
- any other add-on is removed through its handler.

Then it drops the package's record. It refuses while another installed package needs it. `addon remove` refuses an add-on that came with a package and points here.

## Indexes: finding packages by name

```text
paperboat index list
paperboat index add lab ~/lab-index                      # a folder
paperboat index add course https://git.example.org/course-index.git
paperboat index update [<name>]
paperboat index remove lab
paperboat package search control
paperboat package provides toolkit kalman
```

An index is a folder, or a git repository, laid out like this:

```text
index.toml                                         paperboat-index = 1, name, description
packages/<name>/<version>.toml                     that version's paperboat-package.toml
packages/<name>/<version>/paperboat-package.toml   or there: an entry an older paperboat can't read
packages/<name>/<version>/app.toml                 an app's package: the app's app.toml (P9)
```

A version's entry is `<version>.toml`, unless a Paperboat older than 0.6.0 can't read it (it uses a key that came later, such as `plugin`): then it is `<version>/paperboat-package.toml`. An older `paperboat` reads every `packages/<name>/*.toml` and warns on every command about one it can't read; it never reads a version's folder, so it doesn't see that entry and says nothing (QA of 0.6.0, NB3). This one reads both. A version has one entry: when both are there, the folder's is skipped and said.

Every entry is checked when the index is read:

- its file is named after its name and version (its folder, for `paperboat-package.toml`);
- it reads as a manifest;
- no source is a `path`, because an entry has no folder of its own: sources are `git`, `url`, `registry` or `store`;
- it is no bigger than 1 MiB;
- it is not a link, and neither is its package's folder (links are never followed).

An entry that fails is skipped and said, and the rest of the index is kept. An app's `<version>/app.toml` is in a folder of its own so that an older `paperboat`, which reads every `packages/<name>/*.toml` as an entry, never sees it (0.5.0 warned about a `<version>.app.toml` on every command): it is "Apps from the index", below. Past 64 MiB, the rest of an index isn't read. An `index.toml` or `packages/` that is a link refuses the whole index. So does an index that can't be read, which is skipped and said, never hiding the others. `index list` counts packages without reading every entry.

Two lists are read together:

- the platform's, `indexes.toml` beside `apps.toml`;
- yours, `<PAPERBOAT_HOME>/indexes.toml` (`index add` and `index remove`).

paperboatlab's own index is the platform's one entry: the repository [paperboatlab/paperboat-index](https://github.com/paperboatlab/paperboat-index) (its README has the format and how to publish a version; its CI checks every pull request and signs `main`). A folder is read where it is. A git repository is cloned into `<PAPERBOAT_HOME>/cache/indexes/<name>` and fetched again when the copy is an hour old, or by `index update`. When the fetch fails (offline), the last copy is used and said, with the time it was fetched ("offline: using the cache from …"), and the network isn't tried again for 10 minutes. An `index update` that couldn't fetch exits 1.

How long a command waits for the network is in one place, `paperboat/network.hpp`, for every `git`, `curl` and `gh` it runs (paperboat#981):

| | the first answer, and any silence after it | all of it |
| --- | --- | --- |
| a copy is here | 4 seconds | 15 seconds |
| nothing is here to show | 10 seconds | 30 seconds |
| `index add`, `index update` | 10 seconds | 10 minutes |
| an install or an update of a package or an app | | 10 minutes (its tags: 2, an update of Paperboat itself: 30) |

Once a host has said nothing to a command, the next one it asks has 2 seconds, so several silent hosts are one wait. A wait of more than 5 seconds is said ("waiting for github.com, 10 minutes at most"). With no copy, an index whose host said nothing isn't asked again for a minute (`cache/indexes/<name>.silent`), except by `index update`. Ctrl C ends the program that waits and takes its folder away.

Two locks keep fetches and reads apart, so no read waits on a fetch:

- `cache/indexes/<name>.fetch.lock`: one fetch of an index at a time. A fetch holds it while it clones into a folder of its own, so two fetches never clone over each other or call the index offline (pb#365). Reads never take it: a read whose copy is due while another command fetches uses the copy it has ("being fetched by another command: using the copy from …"). Only a read with no copy yet waits for that fetch, for as long as it would fetch itself, and then fetches only if it still needs to; an `index update` waits for it and then fetches again (pb#369).
- `cache/indexes/<name>.lock`: the copy. A read holds it shared for as long as it uses the copy (an install, for its whole length). A fetch takes it alone only to swap in its new copy (a remove and a rename), so a read never sees a copy half swapped (pb#367). A fetch never waits long for a read: when another command reads the copy for more than 10 seconds, or the same command still does, it keeps the copy there and says so ("in use by another command: using the copy from …"), and an `index update` exits 1.

### Apps from the index

An app is a package (P9, pb#261): every app in an index is paperboatlab's, and the index is the referee for their ports, `opens` and command words. Its package, named after the app, has the app as an `app` add-on (the release's archive, a `url` source) and its examples (the same archive with a `subdir`). Beside the entry, `<version>/app.toml` is the app's `app.toml` as its release has it, so the app is known before it is installed. In a signed index it is signed as the entry is; one that isn't, or doesn't match, is left out and said, and the app isn't read from the index. It is checked as `app check` checks one, its paths for their form only (there is no folder yet), and its `name` must be the package's app add-on's.

- `app list` refreshes the indexes as `package install` does, then lists each index's apps (the newest version of each app's package that isn't a pre-release), with `apps.toml`'s and those installed. An app's `available` is its package's newest version in its index. Offline, the cached copy serves; with no index read at all, `app list` says so on stderr and lists the apps installed and `apps.toml`'s.
- `app install <app>[@<range>]` installs the package that holds it, by name, as `package install` does: the app (a copy, never a link), its runtimes, its examples and the packages that come with it. An installed app is refused: `app update` it.
- `app update <app>` is `package update` of its package; `app uninstall <app>` is `package remove` of it, with everything the package brought.
- The hint for a word no command has (`app install <app>` adds it) and the file types each app opens read the index's `app.toml` too, before the app is installed.
- `app list --json` adds, for each app: `package` (its package's name, or null), `source` (where it came from: `index`, `file` for a `.pbpkg`, `folder`, `checkout` for `app install --from`, `release` for an app from its GitHub release, installed from `apps.toml` or before 0.6.0; an app not installed is `index` or `apps.toml`), `index` (the index's name) and `signed` (its index has a key), and `icon`, the installed app's icon file (its `app.toml`'s `icon`, else its `icon.png`), or null. From 0.7.0 it also carries `views`, the file types the app opens without owning them (`["pbr"]`; an empty list when it has none), beside `opens`.
- An app from a `.pbpkg` (`package install --from <file>`), or from a repository fetched for the install, is copied into `<PAPERBOAT_HOME>/apps/<app>`, as one from an archive is: the folder it was unpacked or fetched into goes when the install ends. `app list` says "from a file · unverified". One from a package's folder (`package install --from <folder>`) is linked, as `app install --from` links a checkout, and says "your checkout".
- `package doctor` says when an installed app's folder isn't there (a checkout moved or deleted): put it back, install it again, or `app uninstall` it.

An app installed before 0.6.0, from its GitHub release (its folder and `<PAPERBOAT_HOME>/apps/<app>.toml`, no record), is adopted by its package, as toolkits were in P2 (P9 PR 6):

- on the first `package install`, `update` or `remove`, and on `package doctor --fix`, an app an index has at the version installed is recorded and its package installed at that version, by name. The app is already there, so the package adopts it ("adopted app demoapp 1.0.0 into package demoapp (index lab): nothing was downloaded"); its examples, from the same archive, are taken from the app's own folder, handed to that install only and never put in the archive cache (which holds only checked downloads). A link out of them is refused. Nothing is downloaded or installed again. From then on it is the package's: `app uninstall` removes the package;
- `package doctor` without `--fix` says which apps it would adopt;
- an app at a version its index hasn't is recorded and said ("app demoapp 0.9.0 is in no index at that version (package demoapp has 1.0.0): paperboat app update demoapp"). `app update` installs its package in its place (the app as it was comes back if that fails). An update to have is news, not a problem: `package doctor` says it with a `·` (`--json`: `notes`) and still ends 0;
- an app from a checkout (`app install --from`) stays yours, as it was, and so does one no index has;
- `package doctor` says when an index package's app has an `app.toml` that isn't the one its index has for that version ("app demoapp's app.toml isn't the one index lab has for demoapp 1.0.0"): remove the package and install it again. An app from a release before `app.toml` has none, which is not said: no install of that version could give it one.

An app no index has still installs from `apps.toml` and its GitHub release, as before. `apps.toml` is made from the index in 0.6.0, for older `paperboat`, and stays in 0.7.0.

`package install <name>[@<range>]` installs from the indexes:

- the newest version in the range (the version rule) from the index the package belongs to: the first in the list that lists its name (the platform's indexes first, then yours, in order). A later index that lists the same name never takes it over, however new its versions (dependency confusion), and dependencies are found the same way. `--index <name>` takes the package from another index on purpose. Search marks a later index's listing as shadowed, and install says so;
- pre-releases only with `--pre`, or a range that names one;
- the whole plan first: every dependency that isn't installed yet, and theirs, each once (a diamond is one node), chosen before anything is installed. An installed dependency, or one already in the plan, must fit every range that asks for it, or nothing is installed;
- then each in order, dependencies first. If one fails, every package this command installed is removed again. With `--dry-run` it shows the plan of the package named and writes nothing (#380). With `--json` that is one JSON document, and each dependency it would install has its own plan in it, under its row in `dependencies` (`"plan"`: its version, add-ons and problems, and its own dependencies' the same way); an installed one has none (#387).

The package is recorded as from its index (`index:<index> <name>@<version>`) and stays bound to it: `package update` looks there, and only there, for a newer version.

The entry each version was installed from is remembered (`<PAPERBOAT_HOME>/packages/index-seen.toml`, its SHA-256). An index that rewrites a version after it was installed (a force-push that changes its pins) never silently changes what is installed:

- the installed one keeps its pins;
- `package update` and `package doctor` say so;
- installing that version again is refused unless `--accept-rewrite` is given.

Every optional toolkit in `toolkits.toml` is a free package. `scripts/index_from_toolkits.py <toolkits.toml> <folder>` writes one entry per pinned release tag: a `toolkit` add-on at that commit, its `blocks` as `provides` and its `needs` as dependencies. `base` is built into Simplicial and is not a package.

The index is the source from now on. For one release `toolkits.toml` is still shipped for the Simplicial builds that read it, made from the index by `scripts/toolkits_from_index.py <index>` (CI fails when they differ); then it goes. That CI step reads paperboat-index's live `main`, so a toolkit release published there fails paperboat's CI until `toolkits.toml` is regenerated.

An index's CI runs `scripts/check_index.py <index> [--base <rev>] [--paperboat <CLI>]`: every pinned git source must still be what its tag points at, and with `--base` (a pull request's base) an entry that already existed there must be unchanged: a published version is never rewritten, a new version is added. An entry may move, byte for byte, from `<version>.toml` to `<version>/paperboat-package.toml`; a version with both is refused. With `--platform <indexes.toml>` (a paperboat release's), a declared `[signing]` key must be the one that release records. Every example add-on must say its `description` and `app`, and its pinned commit (or archive) must have an `example.toml` (in its `subdir`, else at its top) whose `app` is that app (pb#296).

With `--paperboat`, each entry, and each runtime add-on's `runtime.toml`, passes that CLI's `package check` too: an install passes over a key it doesn't know, so a mistyped one is found before it is published.

For apps (P9, pb#261) it checks, of every package with an `app` add-on:

- the package is named after its app, and the app add-on is its release's archive (`url` and `sha256`), or one per platform (a list, pb#415), each checked as below;
- the archive downloads, matches its `sha256`, and holds one folder `<app>-<version>`, the package's version;
- the `app.toml` in that folder is byte for byte `packages/<app>/<version>/app.toml`, which must be there (a `<version>.app.toml` beside the entry is refused: 0.5.0 would warn about it on every command);
- the app's folder in its archive passes `paperboat app check`, run by the `paperboat` given with `--paperboat` (the one the index's CI builds): the same rules, not a copy, so an `app.toml` that Paperboat would refuse (a `needs` it doesn't know, an unknown key, `hosts` without an `addons.toml`) is refused before it is published, rather than hiding the app from every user with a warning on each command (QA of 0.6.0, NB2). Without `--paperboat` an app's package fails, saying so;
- of each app's newest version: its home `port` is in 30471–30499 and no other app's, and each file type it `opens` and each command word it adds is no other app's. The index is the referee for its apps (the owner, 2026-12-08).

A `runtime` add-on's `runtime.toml` (from its archive or repository, in its `subdir`) must pin its image by `digest` and name its `signer`, and `scripts/check_runtime_signers.py` (cosign) must find the digest signed by it. A runtime add-on installs from a folder with its `runtime.toml` as from the file.

`apps.toml` is made from the index for 0.6.0 the same way, for older `paperboat` and as the fallback when no index is cached: `scripts/apps_from_index.py <index>` writes each index app's entry from its `app.toml` (without `icon`) and its package's `repo`, and keeps the others as written. CI fails when they differ. It stays in 0.7.0.

An older `paperboat` reads such an index: `scripts/old_client_index.sh 0.5.0 [<index>]` runs that release's own client over `tests/data/index-apps` (an app's package, its `<version>/app.toml`, `paperboat = ">=0.6.0"`, and an entry with a `plugin` in `<version>/paperboat-package.toml`) and over paperboat-index, in paperboat's CI and in the index's own. It must list every package and say nothing about the index: its own reader reads every entry it sees, and any warning fails the check, since every user of that release would see it on every command.

`package search <text>` lists the newest version of every package whose name, label, description, other words (`alias`), add-on names, descriptions and other words, `provides`, or the words of its blocks have the text; with no text, every package. `--json` gives each its label, licence, publisher, dependencies, add-ons (kind, name, `provides`, `description`, `app`) and whether its index is signed: what the Launcher's Available tab lists. `package provides <kind> <symbol>` lists the packages with an add-on of that kind providing it (the block `kalman`, the module `JulixOptim`), the newest version that does. `package search julia <name>` is still Julia's General registry.

**The list.** `paperboat list --json` is what a search can find of all manifests, as one array: the apps and what they can do (their `[[actions]]` for the search), the packages and what they bring, the runtimes and the examples, installed or not. It reads what is installed and the copies of the indexes and of the examples that are here, however old, and never asks the network; `app list` and `package search` are what fetches an index again. Each thing is there once: an app or a runtime stands for the package it comes in, and a package that brings one thing is one row. What has no build for this computer has no row. Each row is short, plain text (the limits of `alias` and `description` above):

| Field | |
| --- | --- |
| `id` | never changes: `app:solid`, `solid.extrude`, `runtime:julia`, `package:kit`; a thing of a package is `<kind>:<package>/<name>` (`toolkit:kit/arm`, `block:kit/kalman`, `example:kit/hello`) |
| `kind` | `app`, `action`, `runtime`, `package`, `block` (what a toolkit `provides`), or the add-on's kind |
| `label`, `description`, `alias` | what the manifest says (a block's are in its `[[addon.blocks]]`); the name when it has no label |
| `on` | what has to be picked for it, when something has to be |
| `installed` | whether it is here; an add-on that waits for its app isn't |
| `app`, `package` | the app it is of or opens in, and the package that brings it |
| `from` | `paperboat` (it ships with Paperboat, or comes from Paperboat's own index), `hub` (a hub's own package; `hub` is the hub's folder) or `yours` |

`paperboat list --json --guest <hub folder>` gives the rows that somebody may be told of who works in that shared hub: what ships with Paperboat or is in Paperboat's own index, and what the hub's own packages bring. Everything else is of the person who shares the hub, and is left out: packages from a folder, a file, a repository, another index or another hub. A package of Paperboat's index that isn't installed is left out too when it would bring something the host has of their own by the same kind and name. The rows have no `from` and no `hub`. The share and the apps ask for this list and don't decide it again; an empty folder is for a share of no hub.

**Signed indexes.** A signed index has two more files:

- `SHA256SUMS`: one `<sha256>  <path>` line for `index.toml` and every entry;
- `SHA256SUMS.sig`: `ssh-keygen -Y sign -n paperboat-index` over it with an Ed25519 key (`scripts/sign_index.py <index> <private key>`; paperboatlab's index is signed by its CI).

Paperboat checks it with `ssh-keygen -Y verify` against the key recorded for the index:

- paperboatlab's index: in the platform's `indexes.toml`, which ships with Paperboat;
- yours: `index add <name> <source> --key "ssh-ed25519 AAAA…"`. Or, the first time it is added, the key the index declares in its `index.toml` (`[signing] key`), trusted from then on.

What is checked:

- A signature that doesn't verify, or an `index.toml` that doesn't match it, refuses the whole index.
- An entry that isn't listed, or doesn't match its line, is skipped and said.
- An index that declares `[signing]` but has no key recorded here is refused, never read unchecked.
- A key given for an index that isn't signed is refused.
- A key, wherever it comes from (`--key`, `[signing] key`, `indexes.toml`), must be exactly one `ssh-ed25519` key. A `.pub` comment after it, on the same line, is allowed and dropped, and the key is recorded and used bare. Anything else refuses the index, a second key after a newline say. `check_index.py --platform` reads it the same way.
- `index.toml`'s `serial` (`sign_index.py` raises it at every signing, to at least the time) must not be lower than the highest this Paperboat has seen for the index (`<PAPERBOAT_HOME>/index-serials.toml`): an older signed snapshot, replayed to take a version back or bring a removed package back, is refused. A signed index without a serial is refused. The record is written under its own lock (`index-serials.toml.lock`) and only goes up; a read whose serial can't be recorded still reads the index and says so (pb#367). `index remove` forgets it.

**Turning signing on for paperboatlab's index** goes in this order, or every Paperboat without the key refuses the platform's index:

1. The public key goes in the platform's `indexes.toml` (`key = "ssh-ed25519 AAAA…"`), and a Paperboat release ships it (0.2.8). paperboat-index's `main` must already be signed by then (its CI signs every push once `INDEX_SIGNING_KEY` is set): a Paperboat with the key refuses an index with no signature.
2. Only then does paperboat-index's `index.toml` declare it (`[signing] key`) and its CI sign with `INDEX_SIGNING_KEY`. Its CI refuses `[signing]` while the latest paperboat release doesn't carry that key.

An unsigned index is trusted as its git repository and the pinned sources (a commit, a SHA-256) in every entry.

## Updating a package

```text
paperboat package update [<package>…] [--pre] [--dry-run]   # every package when none is named
```

Each package updates from where it came:

- a folder: its manifest as it is now;
- an index: its newest version there (pre-releases only with `--pre`);
- a git repository: its highest version tag (`v1.2.3` or `1.2.3`); a pre-release (`1.2.0-beta.1`) only with `--pre`;
- a `.pbpkg`: it doesn't update; for a new file, `package remove` it, then `package install --from` the file (the message gives both).

A package whose newer version is no higher is left as it is ("is the newest"). Before anything is removed, the newer version must fit every installed package that needs this one (their `[dependencies]` range), and its plan must have no problems; otherwise it stays as it is.

`--dry-run` shows the plan and changes nothing. A package's add-ons recorded in a folder from before user scope only stay in it: the newer version installs them into that folder. An update refuses when they are in more than one folder; `package doctor --fix` installs them for you first.

The update is written down (`<PAPERBOAT_HOME>/packages/updating/<name>.toml`) before anything is removed. Then the old version goes (as `package remove` would take it, keeping what other packages need and what you added yourself) and the new one is installed. If that fails, the old version is put back from its kept source, with its record as it was, and the error says so.

If an update is cut short (killed, a power cut), the next `package` command finds it and puts it right. The journal says which step it stopped in (removing the old version, or installing the new one). An update holds a lock for its whole life (an `flock` on `updating/<name>.lock`, which goes when its process does), so an update still running is never taken for one cut short: another package command meanwhile (`package list`, an install from the Launcher) leaves it be, and doctor doesn't report it (pb#342). Only an update whose lock no process holds is put right. An app's pin moving a package writes the same journal and holds the same lock.

**One writer at a time.** Every command that changes packages or add-ons holds one packages write lock for its whole life: an `flock` on `<PAPERBOAT_HOME>/packages/write.lock`, taken before it reads the record and let go after its report. That is anything that writes `installed.toml` or puts a cut-short update right: `package install` (by name or `--from`), `package update`, `package remove`, `addon add`, `addon remove`, `package doctor --fix`, and `app install`, `app update` and `app uninstall` (an app's pins and the kinds it declares). A command that only reads takes none: `package list`, `package check`, `package status`, `addon list`, `package doctor` without `--fix`, and a `--dry-run`. `package list` puts a cut-short update right only when the lock is free; otherwise it leaves it for the next command.

While another process holds it, a changing command is refused before it reads or changes anything, with exit 2, in the holder's own words. The holder writes its command in the lock file while it holds it and clears it as it lets go. The Launcher's toast says the same words (pb#351, pb#352):

```text
paperboat: paperboat package update qa-crayons is running; try again when it is done
```

So nothing runs beside an update. A remove, which the update would undo without a word, can't. Nor can an `addon add` of the package's own add-on during the update's installing step, when neither the package nor the add-on is in `installed.toml`. A per-package lock let that through (NEW-3), leaving the package without its add-on, or the add undone. A refusal names what holds the lock, a plain remove included. A lock file no process holds blocks nothing: its holder died, and the `flock` went with it. `installed.toml` is written only under the lock; a write without it is refused as this build's own mistake.

- If the new version is already in, the update is finished.

- Otherwise the old version is put back whole:

  - a removal it was in the middle of is finished;
  - every add-on the cut-short update had made loose is taken out again: one of the new version that was half in, or one of the old version that was half removed (its installer killed part-way);
  - the old version is installed from its kept source, so every add-on it has is installed afresh, never taken back as it was left.

The journal is only removed once every add-on of the old version is the package's again. Until then, each `package` command tries again, and `package doctor` reports it.

`package install` keeps a copy of each installed version's source, without `.git`, in `<PAPERBOAT_HOME>/packages/src/<name>/<version>/`, and of each git add-on's checkout in `<version>-addons/`, one per pinned commit (a folder can change a pin without a new version, and a copy at another commit is never reused). That is what an update puts back, from disk and never the network, so it works offline, even after an add-on's tag has moved or the folder it came from has changed. `package remove` deletes it. A registry add-on (a runtime's, such as a Julia package) is still added through its runtime's registry.

An add-on that stays (one another package needs, or one you added yourself) keeps the version it has. Only the package's own add-ons are installed again.

## Making a package: `package new` and `package pack`

```text
paperboat package new mytools [--to ~/src]          # ~/src/mytools/paperboat-package.toml to start from
paperboat package install --from ~/src/mytools       # try it
paperboat package pack ~/src/mytools [--to ~/out]   # ~/out/mytools-0.1.0.pbpkg, one file to share
paperboat package install --from mytools-0.1.0.pbpkg
```

`package make` makes a package from your own files (a user package):

```text
paperboat package make mytools a.kit b.kit tiny.runtime.toml [--needs control] [--to ~/src] [--license MIT]
```

Each file goes to the kind whose installer takes files ending that way. An app says so with `make = [".kit"]` in its `addons.toml`, and the platform's `kinds.toml` gives `runtime` `.runtime.toml`, so Paperboat itself knows no file types. The longest matching ending wins: `tiny.runtime.toml` goes to `runtime` even when an app takes every `.toml`. The files of one kind become one add-on, a folder named after the kind (`mytools/demo-kit/a.kit`). A runtime manifest is an add-on of its own, named after its runtime.

`addon kinds --json` gives each kind's endings as `make`, so an app's *Make a package…* can list the files that something takes before it asks `make --dry-run` what they become.

`--needs` writes `[dependencies]`: the packages that whoever installs this one needs too. It takes them by name, with a comma between several (`--needs "control, optimization@^0.2.0"`; without a range it is `^` and the version you have, else the index's newest), or as the JSON list that `package check --needs` takes, which is what an app reads from a file (`[{"kind": "toolkit", "name": "control", "range": "^0.3.1"}]`). Paperboat itself reads no file. Each need becomes the package that brings it: the one you have it from, else the index's. Its range is the need's where the add-on and its package have one version, else `^` and the package's. A range in the list that Paperboat can't read counts as none. What no package has (an add-on you added by itself) doesn't stop it: `make` says so, and so does a comment in the manifest. `--json` has both, with `--dry-run` too: `dependencies`, and `unpackaged` (each `kind`, `name` and `why`). An app that makes one for a guest of a shared hub adds `--guest <hub folder>`: only packages that `paperboat list --guest` tells of are named then, and a need that only the host's own packages meet is in no package.

`make` copies the files and never moves them. It writes the manifest at `0.1.0` (`--json` says the `version` it wrote, with `name`, `folder`, `files` and `hub`), with `--license` if given (an SPDX identifier or expression, such as `MIT` or `Apache-2.0 OR MIT`; anything else is refused, as it is written into the manifest). Everything is checked before anything is written, so a refusal leaves no half-made folder. It refuses:

- a file no installed app or runtime takes;
- a file two kinds take with the same ending;
- two files of one name for one kind;
- a folder (name its files);
- a package folder that is already there.

An installer that needs its files laid out differently (a Julia package's `src/`) does that when it installs the add-on.

The runtimes take files too (paperboat#259), each by `make` in its `runtime.toml [packages]`: Julia `.jl` into a `julia-package`, omc `.mo` into a `modelica-library`. Such an add-on is a module its language imports, so it is named after the package with each part between `-` or `_` capitalised (`my-tools` becomes `MyTools`: `using MyTools`, `loadModel(MyTools)`; `mytools` becomes `Mytools`). Installing it runs the runtime's `add_path` in a user-scope lease that has the add-on's folder read-only as its source (`/work/source`, `PAPERBOAT_SOURCE`):

- **Julia** makes a package in the depot (`paperboat-made/MyTools`): a `Project.toml` at the package's version, and `src/MyTools.jl`, which includes your files and exports their top-level functions. Its uuid is fresh the first time and kept on every later install. Each `using` in the files is a dependency, found where it is installed (`@paperboat`, the standard library); one that isn't installed is refused, naming it. Then `Pkg.develop` adds it to `@paperboat`, so every folder has it. The Manifest records it relative to `@paperboat` (`../../paperboat-made/MyTools`), so an example's read-only lease, which sees the shared depot at another path, loads it too. The files are included in their names' order, so a file that uses a type or a function from another must come after it (`a.jl` can't use what `b.jl` defines; rename them, `1-types.jl`, `2-fit.jl`).
- **omc** writes `MyTools <version>` in the user's libraries: one model is wrapped in a `package.mo` (a file that is already `package MyTools` goes as it is), and several go each `within MyTools` beside an empty `package.mo`, in their names' order (`package.order`). Any version there before goes.

Either way the new version is written beside the old one and takes its place only once it is whole, so an install that fails part way (a full disk) leaves the version you had.

**A package's own folder** goes through `add_path` too (P9, pb#261): a runtime's add-on from `git` with a `subdir`, or from an archive (`url`), is that folder, which Paperboat fetches and checks as for any kind (the pinned commit; the archive's SHA-256) and hands to the runtime. A whole repository at its commit still goes by `add_url_rev`. The folder is taken as it is:

- **Julia:** a folder with its own `Project.toml` is copied whole into `paperboat-made/<Name>`, with its uuid and files, and `Pkg.develop` adds it. Its `Project.toml` must name the add-on (`its Project.toml names Other, not PatioROS` otherwise). Its dependencies resolve as for any `Pkg.develop`.
- **omc:** a folder with its own `package.mo` (which must be `package <Name>`) is copied whole as `<Name> <version>`: its files, its folders and its `package.order`.

A folder without one is a made package's, as above.

A name the language can't take (one that starts with a digit, `3d-tools`) is refused in the runtime's words, and nothing is installed.

`--hub <hub folder>` makes it in the hub instead: in `packages/<name>/` there, and adds `<name> = { path = "packages/<name>" }` to the hub's `.paperboat/hub.toml [packages]`. The rest of that file is left as it was. A name the hub already lists is refused. `package remove` of a package made this way takes its line out again, and leaves its folder: `make --hub` writes over such a folder only when the hub doesn't list it and it holds nothing but what would be written, byte for byte. `--dry-run --json` writes nothing and says what `make` would do: each file with the kind that takes it (`kind`, `label`, `by`; `null` when nothing does, rather than a refusal), the add-ons, the folder, and `installed`: the installed package of that name, the row `package list --json` gives for it, or `null`. Make a package's dialog shows that before anything is made, and says when the name is one you have installed already (from where). With `--dry-run` a folder may stand for its files: every file in it and under it, by name, leaving out hidden ones (`.git`, `.paperboat`); that is how the Launcher lists a folder or a hub you choose. Making itself still names its files.

### A package that lives in a hub

A hub's own packages are installed for you, like any package (there is one scope), and recorded as from that hub (pb#259):

```text
paperboat package install --from ~/hubs/pump-study/packages/mytools --hub ~/hubs/pump-study
```

- **The record:** the package keeps the hub's `id`, name and folder. `package status` gives `hub: {id, name, path}` and `package list` says `from hub Pump study`. It stays installed when the hub closes.
- **Updates:** a new version in the hub (a sync brought it) is an `update`, as for any folder: `package check <hub>` says `old` with `update: true`, and `package update mytools` installs it. The package stays recorded from its hub.
- **A clash:** a package of that name you have from elsewhere is never replaced. `package check <hub>` says the row is `missing` and marks it `clash: true`, and `install --hub` refuses, naming where yours came from. Removing yours first is the user's choice.
- **The folder must be the hub's:** a folder that isn't in the hub's `packages/` is refused.
- **`make --hub` writes nothing it can't finish:** the hub.toml with the new entry is read back before anything is written. A `[packages]` written inline or by dotted keys (`packages = { … }`, `packages.x = …`) can't take an entry under a header, so it is refused, naming the line to change, and no package folder is made.
- **`package doctor`** lists what came from hubs (`from_hubs`). If a hub's folder isn't there any more, it says so as a problem; the package keeps working as installed.

Which hubs install their packages without asking (yours, or ones you trust) is Malachite's to decide: hubs are Malachite's (`paperboat hub`), and Paperboat only installs. The recorded `id` is the hub's own claim, from its `hub.toml`: a hub someone sends you can say any id. Trust is kept in your settings and keyed on the hub's folder (its canonical path, the record's `hub_path`) together with its id, never on the id alone.

`package new` writes a manifest at version `0.1.0`, with a commented `[[addon]]` to fill in. It never writes over a folder that is already there.

`package pack` checks the package before it writes anything:

- the manifest reads;
- every `path` source is in the folder;
- no link leaves the folder.

It then writes `<name>-<version>.pbpkg`, a gzip tarball of the folder without `.git`, without any `.pbpkg` in it and without a file that is still being written (`.<name>.writing`, beside the file it becomes). The archive is written outside the folder first, so `package pack` with its defaults works from inside the package's folder. A version is packed once, so a change is a new version (`package.version`).

`package install --from <file>.pbpkg` checks the archive before anything is unpacked. Names and kinds come from tar's own listing. The size is counted, never read: every member's bytes are streamed out of the archive and counted as they pass, without being kept, and the count stops at the limit. Nothing in the archive (an owner's or a group's name, say) can make it smaller than it is. It refuses:

- a member that is absolute or contains `..`;
- a member listed twice, however its path is spelled (`tk//x` and `tk/./x` are both `tk/x`);
- more than 50,000 members (`PAPERBOAT_UNPACK_MAX_MEMBERS` sets another number);
- a fifo, a device or a hard link (a package has only files, folders and links);
- more than 2 GiB unpacked (`PAPERBOAT_UNPACK_LIMIT` sets a lower limit);
- past 64 MiB, more than 1000 times its compressed size.

It then unpacks into `<PAPERBOAT_HOME>/cache/packages/`, makes everything there readable and writable by you (a folder stored as `0644` couldn't be entered or removed otherwise), refuses links out, and installs as it would from the folder. A copy that can't be removed afterwards is named on stderr. A file tar can't read says `isn't a package archive`, with tar's own words.

## A package you make: `package check <package folder>`

It reads the package's manifest, and the manifests of the apps and runtimes in its folder, and names every problem: what an install refuses, each key Paperboat doesn't know, and a `path` source that isn't there. An index's entry or a `runtime.toml` can be given too. `--json` answers `{folder, name, ok, problems, warnings}`, as `app check` does; the exit code is 1 when there is a problem.

Its warnings are about the search, and so are those of `app check`. They never make the check fail:

- a sentence that is missing (`description`), or other words that are (`alias`): of the package, of each thing in it when there is more than one, and of the runtimes, apps and actions in its folder;
- a toolkit's blocks that have no words in `[[addon.blocks]]`, in one line, and what is missing of those that have some;
- a word that doesn't count, because it is too long or isn't text;
- a word that is the name of something else: another row of the same manifest, or an app, an action, a runtime or a package that this Paperboat knows. Who types it looks for that.

## What a file needs: `package check`

A file keeps its own way of saying what it needs: a `.pss` its `toolkits`, a `.mo` its `uses()` annotation. The app that opens it reads it and asks one question of Paperboat, so Paperboat knows no file types (pb#259):

```text
paperboat package check --needs '[{"kind":"toolkit","name":"control","range":"^0.3.1"}]' --json
paperboat package check ~/hubs/pump-study --json      # a hub: its .paperboat/hub.toml [packages]
```

A need is `{kind, name, range}`. `name` is an add-on's name or a symbol one provides (a block, a library), and `range` is read by the version rule below. `have` is optional: a version the app has itself (omc's own `Modelica`). Each need gets one row:

| `state` | Means |
| --- | --- |
| `ok` | You have a version in range |
| `missing` | You don't have it (a free package has it, at no version in range: nothing is offered) |
| `old` | You have an older version |
| `newer` | You have a version past the range (10.1.0 for `10.0.0`, 1.0.0 for `^0.2.0`): nothing is offered, never an install that goes back. A newer major (before 1.0, a newer minor: SemVer lets a 0.x minor break) is said "a newer major version: it may not open as made"; within a compatible version, "newer than the 10.0.0 it was made with", with no warning |
| `unknown` | No index you have has a package with it |
| `unlicensed` | Only a paid package has it (nothing is offered before licences); a free one that has it at no version in range is `missing` |
| `unreadable` | Its `range` isn't one Paperboat reads (`^0.1`, `~>1`): `why` says so ("'^0.1' isn't a range Paperboat reads"), and the other needs are checked all the same |

`have` is the version you have, and `from` is where it came from: the package, `loose`, or `""` (the app's own). A package's add-on is compared at the version it was installed at; one recorded before versions were (an app's kind, in an older `installed.toml`) is taken at the version its package's kept manifest gives it, as an install records it now, else at its package's version. Only a loose add-on with no version (a checkout) fits any range. `install` is `{package, version, update, index}`, the newest version of the package that has it in range. `update` is true when you already have that package; `index` is the name of the index it comes from, for an app to say ("optimization ^0.2 · from paperboat-index"). It is `null` whenever no version is known to fit: an install is offered only when one is (simplicial#237's rule). A library or a block is offered by its package's name: the Modelica library `Buildings` as the package `buildings`.

An install is offered only when it would happen (pb#344). It is `null`, and `why` says why, when:

- you have that package at that version already (its add-on waits for an app that takes its kind: "ctl 0.3.0 is installed: its toolkit waits for an app that takes toolkit");
- you have that package at a newer version, so the one that has it is older (no command steps back: "cr 0.2.0 is installed, newer than the 0.1.0 that has it: no step back is offered");
- its plan is refused, as `package install` would refuse it (another version pinned: "pins-two needs Foo 2.0.0, and you have 1.0.0 (added by you): …").

From a terminal, the row's line ends with that reason.

A hub lists the packages it needs in `.paperboat/hub.toml`:

```toml
[packages]
optimization = "^0.2.0"                       # from an index
mytools = { path = "packages/mytools" }       # one that lives in the hub
```

Each is a need of kind `package`. One that lives in the hub is wanted at exactly the version its manifest there says, and its row has `path`, the folder (absolute), installed or not, and so does its `install`; it has no `index`. It is yours only when you installed it from that folder: a package of the same name from another source is said in `have` and `from`, but the row is `missing` and offers the hub's (`update` false: the source is part of a package's identity). The hub's own at a newer version than the hub says is `newer`. A path that leaves the hub, or a folder with no `.paperboat/hub.toml`, is refused.

## The version rule

Every version range in Paperboat is read by one rule: package dependencies, add-on `host` ranges, and the toolkits a `.pss` file needs (Simplicial's toolkit check, simplicial#237, which the rule started from). The CLI (`paperboat/version.hpp`) and the Launcher and TUI (`@paperboat/client`'s `fits`) implement it the same way. `tests/data/fits.json` holds the cases both must pass, so a new case goes there.

| Range | Fits |
| --- | --- |
| `^1.2.3` | 1.2.3 or newer with the same major. `^0.3.1` takes 0.9.0: 0.x is not locked to its minor, unlike npm's caret |
| `>=1.2.3` | 1.2.3 or newer, any major |
| `<=1.2.3` | 1.2.3 or older |
| `<1.2.3` | older than 1.2.3 |
| `1.2.3` | exactly 1.2.3 (`=1.2.3` too) |
| `*` | any version |
| `>=0.2.0 <0.5.0` | every part fits; spaces or commas separate them (`>=0.2.0, <0.5.0`) |
| (none) | any version |

- A version in a range is three numbers, each up to nine digits, with an optional leading `v` and an optional `-` or `+` suffix (`1.0.0-beta.2`, `1.0.0+build.7`). The suffix is read and ignored. Only spaces and tabs separate the parts. A newline, a no-break space, a sign (`-1.0.0`) or any other text makes the range one the rule can't read.
- A version being tested is read by its first three numbers. A leading `v` (a tag) and anything after the numbers (`0.1.0-beta.19`) are ignored.
- A version that isn't one (`dev`, a checkout, no version at all) fits every range.
- A range the rule can't read (`latest`, `~1.2.3`, `1.0.0abc`, an empty part) fits nothing, so an install that asks for one fails and says why rather than guessing.
