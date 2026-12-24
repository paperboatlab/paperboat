# How packages are installed

What Paperboat does when a package or a single add-on is installed, updated, checked or removed, and what it records.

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

  A `registry` source is that version only: an add-on you have at another version (added by you, or another package's), or at a version Paperboat didn't record (the runtime's list gave none), is neither adopted nor shared, but a `conflict`, and the install is refused before anything changes: "qa-conflict needs six 1.16.0, and you have 1.17.0 (added by you): paperboat addon remove python-package six, then paperboat package install qa-conflict". Held by other packages, it names each to remove, one after the other. The package's own record is never in the way: `package update` of a version that moves its own pin (humanize 4.11.0 to 4.12.3) replaces it, unless you or another package hold it too.

  `--replace` takes the way out in one install when the add-on in the way is yours alone, at a version Paperboat recorded (state `replace`): the package's version takes its place, and the record becomes the package's. Removing the package later removes it. If the install fails anyway, yours is put back at the version you had, loose as it was. The refusal names it: "…; or paperboat package install modelica-standard-library --replace, which puts 4.0.0+maint.om in its place". This is how an MSL that Articula 0.3.0 added itself (Modelica 4.1.0, loose) makes way for the index's `modelica-standard-library`. Held by another package, it stays a conflict.
- **`pending`**: No installed app or runtime takes its kind. It is recorded as waiting, with its own source, and installs when an app or runtime that takes the kind is installed (`app install`, or `addon add runtime`). Two packages waiting for the same add-on share one waiting record, so it installs once and both own it. It then becomes the package's like the others. One that fails keeps waiting and says why; it never fails the app's install. Its record keeps why (`failed`, in `addon list --json` too), `package doctor` says it, and `package doctor --fix` tries it again; `package install` of its package says so instead of "is installed".

  An app's install of an add-on that fails takes out what it wrote, through the app's own `remove`, so the app doesn't list a half-installed one (a toolkit's sources with no plugin). One recorded before the install stays as it was. A runtime's kind installs for every folder when the runtime has a user scope; one that hasn't keeps waiting.
- **`skipped`**: A runtime's kind with no user scope can't be installed, so it is left out. A runtime's kind from `git` is the repository at its pinned commit, which the runtime fetches itself (its `add_url_rev`; Julia's `Pkg.add(url=…, rev=<commit>)`, pb#260): never a checkout, and never the tag, which can move. It is left out where the runtime has no `add_url_rev`. A folder installs through the runtime's `add_path` when the runtime takes files (`make`): one from a `path` (a made package's, `package make`, #379), and a `git` source's `subdir` or an archive's folder, which Paperboat fetches (P9, pb#261; below, "A package's own folder"). For a runtime that takes none they are left out.
- **`incompatible`**: The declaring app's or runtime's version is outside the add-on's `host` range.
- **`conflict`**: Two installed things declare the kind, or a `registry` add-on is pinned at another version than the one you have (above).
- **`unlicensed`**: A paid add-on. Paid packages are not available.
- **`unsupported`**: A registry source for an app's kind.
- **`no-build`**: No source of the add-on is built for this machine: "app simplicial: no build for darwin-arm64; it is built for linux-x86_64". The install is refused before anything is downloaded, the builds there named; an optional add-on is left out instead.

Installing is one transaction:

- Every `install` add-on goes through `paperboat addon add`, with the same handlers and checks. `path` sources come from inside the package. `git` sources are cloned at their tag and must still be at the pinned commit, or the tag has moved and nothing is installed. `url` sources come from the archive's folder in the cache (below). `registry` sources go to the runtime's `[packages]` scripts as `name@version`.
- When one add-on fails, the ones installed before it are removed again, last first, and the error says what was rolled back. An app the package put in place goes too, and the app that was there before (a release, or the link to your checkout) comes back as it was. Nothing is recorded.
- When all are in, each becomes the package's, and so do the adopted and shared ones. `installed.toml` keeps `owners` (every package that needs it), `owner` (the first of them, or `loose`) and `yours` (you added it before a package did). Pending add-ons are recorded with why they wait. The package itself is recorded as a `[[package]]`: name, version, source, commit and dependencies.

### Archive sources

An add-on whose source is `{ url, sha256, subdir? }` (P9, pb#261) installs from an https archive, a `.tar.gz`:

- it is downloaded once into `<PAPERBOAT_HOME>/cache/sources/<sha256>`. Every add-on that names the same archive (an app and its examples, say) takes it from there, and so does a later install, so nothing is downloaded twice. Only `https` is followed, redirects too;
- its SHA-256 must be the one the package gives, before anything is unpacked. One that differs says `doesn't match the SHA-256 its package gives`, and nothing is installed or kept;
- it is unpacked with the same checks as a `.pbpkg` (below, "Making a package"): no member absolute or with `..`, no fifo, device or hard link, its size capped, and no link that points out of it;
- it must hold one top folder. The add-on is that folder, or its `subdir`;
- what passed these checks is stamped `<sha256>.ok` beside its folder, and only a stamped folder is taken from the cache. A folder there without its stamp (a command stopped halfway) is removed and the archive downloaded and checked again.

Then the kind's own install runs from that folder, as for a `git` source. An app from an archive is a copy in `<PAPERBOAT_HOME>/apps/<app>`, never a link into the cache. The app that was there before waits beside it until the package is installed, and comes back if the package fails, with its own pinned packages: those the new app brought go with it. An add-on from an archive that waits for its kind keeps the `url` and `sha256`, and takes the archive from the cache (or downloads it again) when its kind arrives. A runtime's kind from an archive is a folder its runtime's `add_path` installs (below, "A package's own folder").

An install is not crash-atomic. If it is killed part-way (a power cut, `kill -9`), the add-ons it had already installed stay, recorded as loose, and the package isn't recorded. Installing the package again adopts them. `paperboat package doctor` lists them in the meantime.

Before anything is installed:

- every package in `[dependencies]` must already be installed, at a version in its range;
- the plan must have no problems (this Paperboat outside `package.paperboat`, or a required add-on incompatible, in conflict or unsupported);
- the package must not already be installed. Remove it first; `package update` comes later.

`package remove <package>` takes the package off each add-on's owners, last first:

- an add-on another package still needs stays;
- one you had added yourself stays, loose again;
- a waiting one only loses its record;
- any other add-on is removed through its handler.

Then it drops the package's record. It refuses while another installed package needs it. `addon remove` refuses an add-on that came with a package and points here.

## Updating a package

```text
paperboat package update [<package>…] [--pre] [--dry-run]   # every package when none is named
```

Each package updates from where it came:

- a folder: its manifest as it is now;
- an index: its newest version there (pre-releases only with `--pre`);
- a git repository: its highest version tag (`v1.2.3` or `1.2.3`); a pre-release (`1.2.0-beta.1`) only with `--pre`;
- a `.pbpkg`: it doesn't update; install the new file.

A package whose newer version is no higher is left as it is ("is the newest"). Before anything is removed, the newer version must fit every installed package that needs this one (their `[dependencies]` range), and its plan must have no problems; otherwise it stays as it is.

`--dry-run` shows the plan and changes nothing.

The update is written down (`<PAPERBOAT_HOME>/packages/updating/<name>.toml`) before anything is removed. Then the old version goes (as `package remove` would take it, keeping what other packages need and what you added yourself) and the new one is installed. If that fails, the old version is put back from its kept source, with its record as it was, and the error says so.

If an update is cut short (killed, a power cut), the next `package` command finds it and puts it right. The journal says which step it stopped in (removing the old version, or installing the new one). An update holds a lock for its whole life (an `flock` on `updating/<name>.lock`, which goes when its process does), so an update still running is never taken for one cut short: another package command meanwhile (`package list`, an install from the Launcher) leaves it be, and doctor doesn't report it. Only an update whose lock no process holds is put right. An app's pin moving a package writes the same journal and holds the same lock.

**One writer at a time.** Every command that changes packages or add-ons holds one packages write lock for its whole life: an `flock` on `<PAPERBOAT_HOME>/packages/write.lock`, taken before it reads the record and let go after its report. That is anything that writes `installed.toml` or puts a cut-short update right: `package install` (by name or `--from`), `package update`, `package remove`, `addon add`, `addon remove`, `package doctor --fix`, and `app install`, `app update` and `app uninstall` (an app's pins and the kinds it declares). A command that only reads takes none: `package list`, `package check`, `package status`, `addon list`, `package doctor` without `--fix`, and a `--dry-run`. `package list` puts a cut-short update right only when the lock is free; otherwise it leaves it for the next command.

While another process holds it, a changing command is refused before it reads or changes anything, with exit 2, in the holder's own words. The holder writes its command in the lock file while it holds it and clears it as it lets go. The Launcher's toast says the same words:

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

## Every folder: the user scope

A runtime's kind (`julia-package`, `modelica-library`, `python-package`) installs **once for every folder** (pb#257; Python's since pb#158), as a toolkit does. `addon kinds` shows its scope as `user`.

**User scope only:** a package is installed for you, in every folder, or not at all. A folder's own Julia `Project.toml` is Julia's, not Paperboat's, and still comes first in that folder.

- **A runtime with no user scope** (someone else's `runtime.toml` without `user_start`): its kind can't be installed. `addon kinds` shows its scope as `none`; `addon add` refuses it, and a package's add-on of that kind is `skipped`.
- **Where it goes:** each runtime has a user volume under paperboatd's state. The package scripts write it, in a lease of their own (`scope = "user"`). For omc every other lease reads it and never writes it. For Julia it is the shared depot, which every folder's (not read-only) session already has writable, so a folder's own code could change `@paperboat` too, as it could change the depot's packages before; an example's session can't.
- **Julia:** the stacked environment `@paperboat` in the shared depot, with `JULIA_LOAD_PATH = "@:@paperboat:@v#.#:@stdlib"` (`@v#.#` is empty in the image; natively it keeps the host user's `~/.julia/environments/v1.11`, Revise and the like).
- **Python**: a venv in Python's user volume (`/work/user/venv`, `PAPERBOAT_USER_VENV`), made inside the image so wheels match its libc. Every Python session puts it on `sys.path` after the folder's own venv. An add installs with what the user has pinned as pip constraints, so it never moves a package the user already has. `package list python` lists everything the venv has, dependencies too, so a package added again that was already there (as another's dependency) is recorded as there before, and its remove leaves it.
- **Checked first:** before anything goes in, the adds run on a scratch copy of what every folder has (for Julia, `Pkg` resolves them on a copy of `@paperboat`, without precompiling: the real add precompiles, and reuses what the check downloaded). For Python, pip resolves the adds with the user's top-level packages asked for again and everything the user has pinned, as a dry run (in a scratch venv when the user has none yet); pip's error and what caused it are the reason given. A dependency that conflicts refuses the add with the resolver's words, and nothing is changed. `package install` checks all of a package's add-ons of one runtime together, before any of its add-ons goes in. Julia's scratch copy sits beside `@paperboat`, so a made package's relative Manifest path resolves there too (#402), and each check first removes what a killed check left behind (#410). A check that ends without its verdict (killed, say) is not a conflict: the CLI says it *stopped before it finished*, with its exit code and signal, and changes nothing (exit 1). `addon add <runtime's kind> … --dry-run` (and `package add … --dry-run`) is this check alone: it adds nothing and writes no record; another kind has nothing to check and refuses `--dry-run` (exit 2) (#411, #413).
- **A folder's own Julia environment wins in its folder:** a session's project comes first on the load path, so a `Project.toml` that pins another version of a package you have uses its own.
- **Modelica (omc):** the user volume's `.openmodelica/libraries`, on `OPENMODELICALIBRARY` after the project's, read-only in sessions. Natively omc's own `~/.openmodelica/libraries` is already the user's.
- **Records:** `installed.toml` records each add-on. `paperboat package list julia` lists your packages.
- **Packages:** `package install` sends a package's add-ons of such a kind to the user scope (`install … , for every folder` in the plan), and `package remove` takes them out again.

```text
paperboat addon add julia-package Example                 # in every folder's sessions: using Example
paperboat package list julia                              # what every folder has
paperboat addon remove julia-package Example
```

**From a git repository, at a tag**. A runtime's package can come from a repository instead of its registry, where the runtime fetches one (its `add_url`; Julia's `Pkg.add(url=…)`), with the same `<git url>@<tag>` as any add-on. The runtime fetches the repository itself, so Paperboat first asks the repository which commit the tag is (`git ls-remote`, with the same protocols as its own fetch; an annotated tag gives its commit) and hands the runtime the URL and that commit (its `add_url_rev`; Julia's `Pkg.add(url=…, rev=<commit>)`), never the tag, which can move. `@<commit>` (all 40 hex digits) pins that commit as it is; with neither, it is the default branch as it is now. The record keeps `source = <url>@<tag>` and the `commit`; adding the same `url@tag` again says when the tag has moved since, and pins where it is now. A tag the repository hasn't adds and records nothing. The add-on is named as the runtime lists it (`JulixPlot.jl` is the Julia package `JulixPlot`), or `--name` names it.

```text
paperboat addon add julia-package https://github.com/paperboatlab/JulixPlot.jl@v0.2.0
paperboat package add julia https://github.com/paperboatlab/JulixPlot.jl@v0.2.0   # the old words, the same
paperboat addon remove julia-package JulixPlot
```

**By name, from a package.** A name the runtime's registry hasn't (JulixPlot isn't in Julia's General) can still be a package's add-on in the indexes. `addon add julia-package JulixPlot` then fails with the registry's words and the package to install: `JulixPlot comes in the package julixplot: paperboat package install julixplot`. JulixPlot is the free package `julixplot` in paperboat-index, which installs it at its pinned tag and commit for every folder, with its example.

## Checking the record: `paperboat package doctor`

`package doctor` compares `installed.toml` with what each kind's handler says is installed: an app's `list`, the runtime folders in `<PAPERBOAT_HOME>/runtimes`, and the installed apps. It reports, one line each, with the command that fixes it:

- an add-on recorded but not installed;
- an add-on installed but not recorded (one `simplicial toolkit install` put there directly, or a runtime folder copied by hand);
- a record whose kind nothing takes any more (not one waiting for its kind: that one is meant to wait, and installs when its kind comes, pb#322);
- an add-on that still waits though an app or runtime takes its kind now: its install failed when the kind came (a toolkit whose plugin couldn't build on a computer without CMake), with why, kept on its record as `failed`. Installing the package again is not the way (it is installed): `--fix` tries it again, once what it lacked is there;
- an add-on of an app's kind installed for another version of that app than the one installed now ("toolkit optimization went in for Simplicial 0.3.0, and Simplicial is 0.4.1 now: it may not load it"). Each such add-on's record keeps `host_version`, the app's version it went in for. `app update` installs them again for the new version itself, with their package, from its kept source (as an update puts a package back) and says so; doctor says one it couldn't, and `--fix` tries again. An add-on with no `host_version` in its record is not seen as stale: remove its package and install it again;
- a kind two apps declare;
- an `addons.toml` it had to skip;
- a package recorded twice ("qa-crayons has 2 records (0.2.0, 0.1.0)"): remove it, then install it again.
- a package missing an add-on it asks for (read from its kept manifest, as an install plans it, so a paid, optional or skipped one isn't expected): "qa-crayons 0.2.0 asks for julia-package Crayons, which isn't recorded as its". When that add-on is loose at another version, it says so instead: "julia-package Crayons 4.1.1 is loose, but qa-crayons 0.2.0 asks for it at 4.1.0". Either way: remove the package, then install it again.
- an app installed from its GitHub release that its index package would adopt, one at a version no index has, and an index package's app whose `app.toml` isn't its index's (see "Apps from the index", below).

`--fix` adopts what is installed but not recorded (as `loose`), drops loose records with nothing behind them, installs the add-ons still waiting for a kind that is taken now, and installs again the add-ons installed for another version of their app. It never deletes an add-on. It never drops a record a package brought (it says to install the package again), nor one whose app's `addons.toml` it had to skip: those kinds are unknown for now, not gone. It exits 1 while something is left to fix, so a script can check it. A runtime's kind isn't checked: each project's own files (Julia's `Project.toml`), and the user scope's environment, say what they have.

## Telling the apps: `packages.changed` and `packages.failed`

Installing stays in the CLI. After each command that can change what is installed (`package install|update|remove`, `package doctor --fix`, `addon add|remove`, `app install|update|uninstall`, whose waiting add-ons install), the CLI compares the record before and after and tells a running `paperboatd`:

After any command that leaves `paperboat list` (below) with other rows than those last told, it also tells `list.changed`: an app installed from its release or a folder, or an index with something new in it, changes no package but changes what a search can find.

- `packages.changed` with the add-ons added and removed, their kinds, and the packages installed, updated or removed, when the record changed;
- `packages.failed` with the package and why, when an install, update or remove was refused or rolled back, so the record is as it was.

The daemon passes each on to every subscriber, so the Launcher's bell and the apps hear of a change started anywhere, a terminal included. An app's server learns the kinds it uses from `PAPERBOAT_USES` and is `from` itself through `PAPERBOAT_FROM`, both set by `app open` ([docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md#package-changes-pb258), with what each app does on a change; what a user sees: [When a package changes while an app is open](../guides/packages/update-remove.md)). The daemon doesn't watch `installed.toml`: a refusal changes no file, and only the CLI knows which kinds changed. A `--dry-run` says nothing, and with no daemon running none is started: no app is listening then, and the Launcher reads `packages.status` (`paperboat package status --json`) when it connects. A hand edit shows on the next read, and `package doctor` covers it. The fields are in `docs/control.md`; `from` is `PAPERBOAT_FROM` (the Launcher sets `launcher`, the terminal UI `tui:<pid>`), else `terminal`.

`paperboat package status [--json]` is the whole record in one read: each package with its add-ons, each add-on with where it goes (`goes_to`: the declarer and its label) and, for an example, the app it opens in (`app`, from its `example.toml`), the loose add-ons, the ones waiting for their kind, and the kinds. It changes nothing.

## The old words

`paperboat package add|remove <runtime> <name>` still works, says its new form (`paperboat addon add|remove <kind> <name>`), and records what it adds, for you, as below. A runtime given with its version (`julia@1.11`) keeps the old behaviour. `package list`, `package search` and `package info julia` are unchanged. Simplicial's own `toolkit install` keeps working too; `package doctor --fix` records what it installed.

## See also

- [[develop/index|Develop for Paperboat]]
