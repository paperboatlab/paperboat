# Package indexes

An index is the list Paperboat finds packages in by name: a folder, or a git repository.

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

A version's entry is `<version>.toml`, or `<version>/paperboat-package.toml`; Paperboat reads both. A version has one entry: when both are there, the folder's is skipped and said.

Every entry is checked when the index is read:

- its file is named after its name and version (its folder, for `paperboat-package.toml`);
- it reads as a manifest;
- no source is a `path`, because an entry has no folder of its own: sources are `git`, `url`, `registry` or `store`;
- it is no bigger than 1 MiB;
- it is not a link, and neither is its package's folder (links are never followed).

An entry that fails is skipped and said, and the rest of the index is kept. An app's `<version>/app.toml` is in a folder of its own: it is "Apps from the index", below. Past 64 MiB, the rest of an index isn't read. An `index.toml` or `packages/` that is a link refuses the whole index. So does an index that can't be read, which is skipped and said, never hiding the others. `index list` counts packages without reading every entry.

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
- `cache/indexes/<name>.lock`: the copy. A read holds it shared for as long as it uses the copy (an install, for its whole length). A fetch takes it alone only to swap in its new copy (a remove and a rename), so a read never sees a copy half swapped. A fetch never waits long for a read: when another command reads the copy for more than 10 seconds, or the same command still does, it keeps the copy there and says so ("in use by another command: using the copy from …"), and an `index update` exits 1.

### Apps from the index

An app is a package (P9, pb#261): every app in an index is paperboatlab's, and the index is the referee for their ports, `opens` and command words. Its package, named after the app, has the app as an `app` add-on (the release's archive, a `url` source) and its examples (the same archive with a `subdir`). Beside the entry, `<version>/app.toml` is the app's `app.toml` as its release has it, so the app is known before it is installed. In a signed index it is signed as the entry is; one that isn't, or doesn't match, is left out and said, and the app isn't read from the index. It is checked as `app check` checks one, its paths for their form only (there is no folder yet), and its `name` must be the package's app add-on's.

- `app list` refreshes the indexes as `package install` does, then lists each index's apps (the newest version of each app's package that isn't a pre-release), with `apps.toml`'s and those installed. An app's `available` is its package's newest version in its index. Offline, the cached copy serves; with no index read at all, `app list` says so on stderr and lists the apps installed and `apps.toml`'s.
- `app install <app>[@<range>]` installs the package that holds it, by name, as `package install` does: the app (a copy, never a link), its runtimes, its examples and the packages that come with it. An installed app is refused: `app update` it.
- `app update <app>` is `package update` of its package; `app uninstall <app>` is `package remove` of it, with everything the package brought.
- The hint for a word no command has (`app install <app>` adds it) and the file types each app opens read the index's `app.toml` too, before the app is installed.
- `app list --json` adds, for each app: `package` (its package's name, or null), `source` (where it came from: `index`, `file` for a `.pbpkg`, `folder`, `checkout` for `app install --from`, `release` for an app from its GitHub release, installed from `apps.toml`; an app not installed is `index` or `apps.toml`), `index` (the index's name) and `signed` (its index has a key), and `icon`, the installed app's icon file (its `app.toml`'s `icon`, else its `icon.png`), or null. It also carries `views`, the file types the app opens without owning them (`["pbr"]`; an empty list when it has none), beside `opens`.
- An app from a `.pbpkg` (`package install --from <file>`), or from a repository fetched for the install, is copied into `<PAPERBOAT_HOME>/apps/<app>`, as one from an archive is: the folder it was unpacked or fetched into goes when the install ends. `app list` says "from a file · unverified". One from a package's folder (`package install --from <folder>`) is linked, as `app install --from` links a checkout, and says "your checkout".
- `package doctor` says when an installed app's folder isn't there (a checkout moved or deleted): put it back, install it again, or `app uninstall` it.

An app installed from its GitHub release (its folder and `<PAPERBOAT_HOME>/apps/<app>.toml`, no record), is adopted by its package:

- on the first `package install`, `update` or `remove`, and on `package doctor --fix`, an app an index has at the version installed is recorded and its package installed at that version, by name. The app is already there, so the package adopts it ("adopted app demoapp 1.0.0 into package demoapp (index lab): nothing was downloaded"); its examples, from the same archive, are taken from the app's own folder, handed to that install only and never put in the archive cache (which holds only checked downloads). A link out of them is refused. Nothing is downloaded or installed again. From then on it is the package's: `app uninstall` removes the package;
- `package doctor` without `--fix` says which apps it would adopt;
- an app at a version its index hasn't is recorded and said ("app demoapp 0.9.0 is in no index at that version (package demoapp has 1.0.0): paperboat app update demoapp"). `app update` installs its package in its place (the app as it was comes back if that fails). An update to have is news, not a problem: `package doctor` says it with a `·` (`--json`: `notes`) and still ends 0;
- an app from a checkout (`app install --from`) stays yours, as it was, and so does one no index has;
- `package doctor` says when an index package's app has an `app.toml` that isn't the one its index has for that version ("app demoapp's app.toml isn't the one index lab has for demoapp 1.0.0"): remove the package and install it again. An app from a release before `app.toml` has none, which is not said: no install of that version could give it one.

An app no index has still installs from `apps.toml` and its GitHub release, as before. `apps.toml` is made from the index.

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

An index's CI runs `scripts/check_index.py <index> [--base <rev>] [--paperboat <CLI>]`: every pinned git source must still be what its tag points at, and with `--base` (a pull request's base) an entry that already existed there must be unchanged: a published version is never rewritten, a new version is added. An entry may move, byte for byte, from `<version>.toml` to `<version>/paperboat-package.toml`; a version with both is refused. With `--platform <indexes.toml>` (a paperboat release's), a declared `[signing]` key must be the one that release records. Every example add-on must say its `description` and `app`, and its pinned commit (or archive) must have an `example.toml` (in its `subdir`, else at its top) whose `app` is that app.

With `--paperboat`, each entry, and each runtime add-on's `runtime.toml`, passes that CLI's `package check` too: an install passes over a key it doesn't know, so a mistyped one is found before it is published.

For apps (P9, pb#261) it checks, of every package with an `app` add-on:

- the package is named after its app, and the app add-on is its release's archive (`url` and `sha256`), or one per platform (a list, pb#415), each checked as below;
- the archive downloads, matches its `sha256`, and holds one folder `<app>-<version>`, the package's version;
- the `app.toml` in that folder is byte for byte `packages/<app>/<version>/app.toml`, which must be there (a `<version>.app.toml` beside the entry is refused: 0.5.0 would warn about it on every command);
- the app's folder in its archive passes `paperboat app check`, run by the `paperboat` given with `--paperboat` (the one the index's CI builds): the same rules, not a copy, so an `app.toml` that Paperboat would refuse (a `needs` it doesn't know, an unknown key, `hosts` without an `addons.toml`) is refused before it is published, rather than hiding the app from every user with a warning on each command. Without `--paperboat` an app's package fails, saying so;
- of each app's newest version: its home `port` is in 30471–30499 and no other app's, and each file type it `opens` and each command word it adds is no other app's. The index is the referee for its apps (the owner, 2026-12-08).

A `runtime` add-on's `runtime.toml` (from its archive or repository, in its `subdir`) must pin its image by `digest` and name its `signer`, and `scripts/check_runtime_signers.py` (cosign) must find the digest signed by it. A runtime add-on installs from a folder with its `runtime.toml` as from the file.

`apps.toml` is made from the index the same way, for older `paperboat` and as the fallback when no index is cached: `scripts/apps_from_index.py <index>` writes each index app's entry from its `app.toml` (without `icon`) and its package's `repo`, and keeps the others as written. CI fails when they differ.


`package search <text>` lists the newest version of every package whose name, label, description, other words (`alias`), add-on names, descriptions and other words, or `provides` has the text; with no text, every package. `--json` gives each its label, licence, publisher, dependencies, add-ons (kind, name, `provides`, `description`, `app`) and whether its index is signed: what the Launcher's Available tab lists. `package provides <kind> <symbol>` lists the packages with an add-on of that kind providing it (the block `kalman`, the module `JulixOptim`), the newest version that does. `package search julia <name>` is still Julia's General registry.

**The list.** `paperboat list --json` is what a search can find of all manifests, as one array: the apps and what they can do (their `[[actions]]` for the search), the packages and what they bring, the runtimes and the examples, installed or not. It reads what is installed and the copies of the indexes and of the examples that are here, however old, and never asks the network; `app list` and `package search` are what fetches an index again. Each thing is there once: an app or a runtime stands for the package it comes in, and a package that brings one thing is one row. What has no build for this computer has no row. Each row is short, plain text (the limits of `alias` and `description` above):

| Field | |
| --- | --- |
| `id` | never changes: `app:solid`, `solid.extrude`, `runtime:julia`, `package:kit`; a thing of a package is `<kind>:<package>/<name>` (`toolkit:kit/arm`, `block:kit/kalman`, `example:kit/hello`) |
| `kind` | `app`, `action`, `runtime`, `package`, `block` (what a toolkit `provides`), or the add-on's kind |
| `label`, `description`, `alias` | what the manifest says; the name when it has no label |
| `on` | what has to be picked for it, when something has to be |
| `installed` | whether it is here; an add-on that waits for its app isn't |
| `app`, `package` | the app it is of or opens in, and the package that brings it |
| `from` | `paperboat` (it ships with Paperboat, or comes from Paperboat's own index), `hub` (a hub's own package; `hub` is the hub's folder) or `yours` |

## See also

- [[develop/index|Develop for Paperboat]]
