# The package file

A folder or a repository becomes a Paperboat package with one file, `paperboat-package.toml`. It names the package and lists its *app packages*, the parts that go to the apps: a toolkit for Simplicial, a package for Julia, a library for Articula. This page describes every key.

Your own scripts and models need none of this by hand: [[guides/packages/make|Make a package]] writes the file for you.

## The package manifest

A small package with one part inside its own folder:

```toml
paperboat-package = 1

[package]
name    = "lab-tools"
version = "0.1.0"
license = "MIT"

[[addon]]
kind   = "julia-package"
name   = "LabTools"
source = { path = "julia-package" }
```

A larger one, for a toolkit in a repository of its own. It is the package `control`, with every key you may add:

```toml
paperboat-package = 1                 # the version of this format

[package]
name        = "control"
version     = "0.3.0"
label       = "Control"
description = "Control blocks: filters, lqr, observers and kalman, and per-step mpc"
alias       = ["regulator", "state feedback"]
license     = "GPL-3.0-only"
publisher   = "paperboatlab"
repo        = "https://github.com/paperboatlab/simplicial-toolkit-control"
icon        = "icon.svg"
paperboat   = ">=0.9.0"

[dependencies]
optimization = "^0.2.0"

[[addon]]
kind     = "toolkit"
name     = "control"
provides = ["biquad", "kalman", "lqr", "mpc"]
host     = ">=0.3.0"

[addon.source]
git    = "https://github.com/paperboatlab/simplicial-toolkit-control.git"
tag    = "v0.3.0"
commit = "2683bf8346f6ea38716ce2775d3378432722e779"

[[addon.blocks]]
type        = "kalman"
label       = "Kalman filter"
description = "Estimates the state from a noisy measurement."
alias       = ["observer", "estimator"]
```

Two complete packages to look at are in the repository, under [`tests/data/packages`](https://github.com/paperboatlab/paperboat/tree/main/tests/data/packages).

### package

| Key | What it is |
| --- | --- |
| `name` | Small letters, digits and `-`. It must be the only one of its name in an index. Required |
| `version` | `1.2.3` or `1.2.3-beta.1`. What you published under a version never changes. Required |
| `label` | The name that people read |
| `description` | One sentence that says what it is for |
| `alias` | Other words that people search for, four to eight. At most 8 count, with at most 24 letters each |
| `license` | A short name from the SPDX list, such as `MIT` |
| `publisher` | Who publishes it |
| `repo` | Its repository |
| `icon` | A `.svg` or `.png` in the package, 64 KB at most. The Packages page shows it for an installed package |
| `paperboat` | The versions of Paperboat that it works with, as a [[develop/package-versions#the-version-rule\|range]]. In an index, an entry that asks for 0.20.0 or later [[develop/package-index#the-number-of-an-entry\|has the number 2]] |

### dependencies

Other packages that this one needs, each with a range of versions, such as `optimization = "^0.3.0"`. They are [[develop/package-install#what-it-needs|installed together with it]]. A package that has dependencies and no parts of its own is a bundle.

### addon

One table for each part. Kind and name together are used once in a package.

| Key | What it is |
| --- | --- |
| `kind` | Who takes the part. [The kinds](#kinds-who-installs-what) are below. Required |
| `name` | The name of the part, such as the module that a script will import. Required |
| `source` | Where the part is. Required |
| `provides` | What a file can ask for: types of blocks, modules, libraries |
| `description` | One line, 500 letters at most, which the search looks through |
| `alias` | Other words, as for the package |
| `blocks` | [Words for single blocks](#blocks) of a toolkit |
| `host` | The versions of the app or runtime that the part works with; while it is at another, the part waits. For an example, [of the app it opens in](#an-example-that-wants-a-newer-app) |
| `optional` | With `true`, the package installs even if this part can't |
| `app` | For an example, the app it opens in |
| `plugin` | A toolkit that is built already, one file for all systems |

With a `plugin`, written `{ url = "…", sha256 = "…" }`, nobody needs a compiler to install the toolkit.

### blocks

A block is found by its type, such as `lqr`. People often look for another word, so a toolkit can describe its blocks, each in an `[[addon.blocks]]` table:

| Key | What it is |
| --- | --- |
| `type` | The block, as it stands in `provides` |
| `label` | Its name as the search shows it |
| `description` | One sentence on what it does |
| `alias` | Other words, as for the package |

`package search` and the search of every app look through these words. Words for a block that isn't in `provides` don't count, and `package check` says so.

### source

A source always names one exact state, in one of these forms:

| Form | For |
| --- | --- |
| `{ path = "toolkit" }` | A folder in the package |
| `{ git = "…", commit = "…", tag = "…" }` | A repository, at one commit |
| `{ url = "https://…", sha256 = "…" }` | An archive |
| `{ registry = "…", version = "…" }` | One version in the language's own registry |
| `{ store = "…", artifact = "…" }` | A [paid part](#paid-packages) |

A `git` source needs the commit with all its 40 digits. The tag is there for people, because a tag can be moved. The registries are Julia's General, PyPI and OpenModelica's index.

A `git` or `url` source can have `subdir`, a folder inside it. One repository can so hold a toolkit and its examples.

An archive with programs works on some computers only. Name them in `platforms`: `linux-x86_64`, `linux-arm64`, `darwin-arm64` (a Mac with Apple silicon) and `darwin-x86_64`, or `any` for data. An archive that names none counts as `linux-x86_64`. For several builds, give a list:

```toml
source = [
  { url = "…-linux-x86_64.tar.gz", sha256 = "…", platforms = ["linux-x86_64"] },
  { url = "…-darwin-arm64.tar.gz", sha256 = "…", platforms = ["darwin-arm64"] },
]
```

On a computer that none of them is for, the part isn't installed, and `package install --dry-run` says so beforehand. A package with `platforms` needs `paperboat = ">=0.9.0"`.

## What is refused

Opening or installing a package stops at the first of these, and the error names the key, such as `addon[1].source.commit: missing`:

- a source that isn't pinned to one state, such as a branch or `latest`,
- a path that leaves the package, also through a link,
- a repository address that `git` or `ssh` could read as an option, a local path or a helper (`ext::`),
- a range that [[develop/package-versions#the-version-rule|the version rule]] can't read,
- a package that depends on itself, or lists a part twice.

There is no key for a script that runs at the installation. A part is installed only by the app or runtime that takes its kind.

A key that Paperboat doesn't know is passed over, so that a package made for a newer version installs in an older one. `paperboat package check` names it, in case it is a typo. Two kinds of unknown key are refused all the same:

- one that sounds as if it limits something or says who made it, such as `network`, `mounts`, `permissions` or `signer`, or is a letter away from it: passing over it could drop a limit without a word;
- any unknown key in `source` and `plugin`.

Versions up to 0.15.0 refuse every key they don't know. If your package must install there, leave out `alias` and `[[addon.blocks]]`.

## Kinds: who installs what

A part goes to the one installed app or runtime that has declared its kind. Paperboat itself names no app in its code, so a new app can bring new kinds.

| Kind | Declared by | Where |
| --- | --- | --- |
| `app`, `runtime`, `example`, `tool` | Paperboat | `kinds.toml` |
| `julia-package`, `python-package`, `modelica-library` | The runtimes | `[packages] kind` in their `runtime.toml` |
| `toolkit`, `subsystem-library`, `template` | The apps | Their `addons.toml` |

An app's `addons.toml` says which of its commands installs a part:

```toml
[[handles]]
kind    = "toolkit"
label   = "Simplicial toolkits"
scope   = "user"
install = ["toolkit", "install", "{name}", "--path", "{dir}"]
remove  = ["toolkit", "uninstall", "{name}"]
list    = ["toolkit", "list", "--json"]
after   = "Restart the station to load its blocks"
make    = [".kit"]
```

| Key | What it is |
| --- | --- |
| `install`, `remove` | The words after the app's own command |
| `list` | Prints an array of `{name, version?, installed?, builtin?}` |
| `scope` | Always `user` |
| `after` | A sentence for the person who installed it |
| `make` | Endings of files that `package make` may turn into this kind |

In `install` and `remove`, `{name}` is the part and `{dir}` a folder with its files, which Paperboat has fetched and checked. While `install` runs, `PAPERBOAT_ADDON_VERSION` holds the version of the part, and `PAPERBOAT_ADDON_PLUGIN` the path of a ready-built plugin if there is one. An `addons.toml` with a mistake in its shape is left out whole, with a warning.

## Examples in packages: the `example` kind

An example is a folder with an `example.toml`, and a package lists it like any other part:

```toml
[[addon]]
kind   = "example"
name   = "lqr-cart"
source = { path = "examples/lqr-cart" }
```

- Its full name is `<package>/<example>`, here `optimization/lqr-cart`. Two packages can so have examples of the same name.
- It is copied to `examples/<package>/<example>` in Paperboat's folder, without `build`, `.venv`, `__pycache__` and `.git`, and is read-only there.
- It opens in the app that its `example.toml` names, and is installed even if you don't have that app.
- An update replaces the folder. Copies that people made are theirs and never touched.

People find it before they install the package, because an index lists the parts of each package: in the search of the app, and with `paperboat example search … --index`. Opening it then offers to install the package. In a script, `example open --json` answers with the command in `install` instead.

### An example that wants a newer app

An example can name the versions of its app that it opens with:

```toml
[package]
paperboat = ">=0.21.0"  # one before it reads an example's host as its own version

[[addon]]
kind   = "example"
name   = "motor-rig"
app    = "articula"
host   = ">=0.15.0"
source = { path = "examples/motor-rig" }
```

Only opening that example looks at it. Installing and updating the package, `package doctor` and the Launcher's pages say nothing of it, and the package's other parts work without that app. Where the app is missing or older, opening the example offers to install or update it, and then opens. In a script, `example open --json` answers with `needs_app`. Where that version of the app wants a newer Paperboat, Paperboat's update comes first: `needs_app` then has `paperboat`, the version needed.

Such a package needs `paperboat = ">=0.21.0"` and `paperboat-package = 2` in an index. `paperboat package check` and the index's check refuse it otherwise.

[[develop/examples|Write an example]] describes `example.toml` and how to test an example.

## Tools in packages: the `tool` kind

A tool is a folder of programs that an app runs, such as a compiler. A package lists it like any other part:

```toml
[[addon]]
kind = "tool"
name = "avr-gcc-15"
source = [
  { url = "…-linux-x86_64.tar.gz", sha256 = "…", platforms = ["linux-x86_64"] },
  { url = "…-darwin-arm64.tar.gz", sha256 = "…", platforms = ["darwin-arm64"] },
]
```

- It is put at `<PAPERBOAT_HOME>/tools/<name>/`, read-only, and the app runs its programs from there: here `tools/avr-gcc-15/bin/avr-gcc`. Nothing is added to `PATH`. See [[develop/config|Configuration files]] for `<PAPERBOAT_HOME>`.
- The folder holds what the source gives: the folder in the archive, or its `subdir`. The archive of each system needs the same paths inside, and is a `.tar.gz` without hard links. A link in it is relative and stays inside it.
- A name is one folder. Two packages share a tool when both bring it from the same archive (`sha256` and `subdir`) or the same commit. If not, the second one isn't installed, and the message names the package to remove. Put the version in the name if two versions must stand side by side.
- An update replaces the folder. It goes with the last package that brought it.
- Without a package, `paperboat addon add tool <folder|git url>` adds one.
- A package with a tool needs `paperboat = ">=0.19.0"`.

## Packages that come with an app

An app can bring packages of its own, each at one exact version, in its `app.toml`:

```toml
packages = { julixplot = "0.2.4", julixbase = "0.4.1" }
uses     = ["julia-package"]
```

- They are installed, updated and removed with the app. `package update` leaves them out, and `package remove` refuses them.
- When the app is updated and pins another version, the package moves to that. If the new one can't be installed, the old one stays. The app is updated in any case, and `package doctor` reports what is missing.
- If you had installed the package yourself, it stays when the app goes. One that you installed from a folder, a repository or a file keeps its version.

`uses` lists the kinds whose changes the app wants to hear about, in addition to the kinds it declares itself. Julix lists `julia-package` there, because the runtime takes that kind and not Julix. [[develop/api|APIs and protocols]] shows the event.

## Paid packages

The format has keys for paid parts: `entitlement` and `editions` for the package, `edition` for a part, and the source `store`. They are read and checked, and have no effect, because there are no paid packages. Paperboat and all its apps are free. Everybody publishes free packages, and only Paperboat Lab may sell one. The [charter](https://github.com/paperboatlab/paperboat/blob/main/CHARTER.md) says so.

## See also

- **Topics:** [[guides/packages/make|Make a package]], [[develop/package-build|Make and pack a package]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **Reference:** [[develop/package-versions|Versions and dependencies]], [[develop/config|Configuration files]], [[reference/commands/packages|Commands for packages]]
