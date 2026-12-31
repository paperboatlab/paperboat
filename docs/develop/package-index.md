# Package indexes

An index is a folder or a Git repository that lists packages with their versions. Paperboat finds packages by name in it. This page is for those who keep one: a group with packages of its own, or somebody who publishes to the index of Paperboat Lab, [paperboat-index](https://github.com/paperboatlab/paperboat-index).

## Its files

```text
index.toml                                          paperboat-index = 1, name, description
packages/<name>/<version>.toml                      the package file of that version
packages/<name>/<version>/paperboat-package.toml    or here, in a folder of its own
packages/<name>/<version>/app.toml                  for an app: its app.toml
packages-2/…                                        read in the same way
left.toml                                           the packages that have left
```

To publish a version, copy its [[develop/packages|package file]] to its place. The packages themselves aren't in the index, only where they are. So every source in an entry is a repository, an archive or a registry, never a `path`.

An entry is left out, with a warning, if

- its name doesn't match the name and the version in it,
- it can't be read as a package file, or is larger than 1 MiB,
- it or its folder is a link,
- the same version has a second entry.

The rest of the index stays usable. An `index.toml` that is a link refuses the index as a whole. Paperboat stops reading after 64 MiB.

In the index of Paperboat Lab, the entries of apps are in `packages-2`. An older Paperboat reads only `packages`, and so doesn't stumble over newer keys in them.

## The number of an entry

`paperboat-package`, the first line of an entry, follows its `paperboat` range:

| `paperboat` asks for | The line |
| --- | --- |
| 0.20.0 or later, such as `>=0.20.0` | `paperboat-package = 2` |
| Less, or nothing | `paperboat-package = 1` |

A Paperboat before 0.20.0 passes over an entry with a 2 and takes the newest version with a 1. So it isn't offered a version that it can't install. `scripts/index_entry.py` writes the number for an app's release by itself.

## A package that leaves

When one package takes the place of another, delete all the entries of the old one and say so in `left.toml`, a line for each:

```toml
step-tools = { date = 2026-12-31, instead = "step-kit" }
```

Whoever has `step-tools` installed keeps it, and is told to [[guides/packages/update-remove#a-package-that-has-left-its-index|install `step-kit`]]. A line counts only when the index has no entry of the old name and has the package in `instead`. The old name stays taken. In a [[develop/package-signing|signed index]], sign again: the file is read only where the signature covers it.

## Use one

```text
$ paperboat index add lab ~/lab-index
added index lab
$ paperboat index list
INDEX         FROM                                             PACKAGES
paperboatlab  https://github.com/paperboatlab/paperboat-index  7         the platform's
lab           /home/mei/lab-index                              1         yours
```

A folder is read where it is. A repository is copied into `cache/indexes/<name>` in Paperboat's folder and fetched again after an hour, or with `paperboat index update`. Your indexes are listed in `indexes.toml` in that folder, and those that come with Paperboat in a file of the same name beside its other files.

### When the network is slow or gone

A command uses the copy it has and says from when it is. After a fetch that failed, it tries again ten minutes later. How long a command waits for a host:

| Situation | For the first answer | In all |
| --- | --- | --- |
| A copy is here | 4 seconds | 15 seconds |
| No copy is here | 10 seconds | 30 seconds |
| `index add`, `index update` | 10 seconds | 10 minutes |
| Installing or updating a package or an app | | 10 minutes |
| Updating Paperboat | | 30 minutes |

A host that has said nothing once gets two seconds the next time, so that several silent hosts cost the time of one. {kbd}`Ctrl C` ends the wait and removes what was begun.

Only one command fetches an index at a time, and commands that read go on with the copy meanwhile. A new copy takes the place of the old one in a single step.

## Which package a name means

1. **The first index that has the name owns it.** Paperboat's own come first, then yours in the order you added them. A later index with the same name never takes over, even with a newer version. The search marks its entry as shadowed. This keeps somebody from slipping in a package under a known name. `package install --index <index>` takes one from another index on purpose.
2. **The newest version in the range that fits this Paperboat is taken**, by its `paperboat` range, when installing and when updating. A newer one that needs a newer Paperboat isn't tried: `app list`, `package install`, `package update` and the Launcher say *Julix 1.2.0 needs Paperboat 0.21.0: update Paperboat first*. Versions with a suffix such as `-beta.1` count only with `--pre`, or if the range names one.
3. **Of those, the newest that the apps here take.** A version with a part whose `host` needs a newer app than the one installed is passed over for an older one that fits, and `package install`, `package update` and the Launcher say what the newer one needs: *arduino 0.5.0 needs Simplicial 0.9.0: paperboat app update simplicial gets it*. That command takes the newer version of the package along with the app. A part for an app that isn't installed counts for nothing, and neither does an optional part. If no version fits, the newest is the one planned.
4. **What it needs is found the same way.** The whole plan is made before anything is installed. If one package fits not every range that asks for it, nothing is installed. If one fails later, everything this command has installed is removed again. A package you have that takes only the old version of one the plan updates is updated too, where its newest takes the new one. Where it doesn't, nothing changes, and one sentence names it.

An installed package stays bound to its index. `package update` looks only there.

### A published version doesn't change

Paperboat remembers the checksum of each entry it installed from. If the entry is different later, the installed package stays as it is, `package update` and `package doctor` say so, and the changed version is refused unless you pass `--accept-rewrite`.

## Apps in an index

An app is a package with an `app` part, and has its `app.toml` beside the entry. Paperboat therefore knows the app before it is installed: its name and icon, the types of files it opens, and the commands it adds.

- The package has the name of the app. The part is the archive of its release, with one source for each system.
- `app install`, `app update` and `app uninstall` are `package install`, `update` and `remove` of that package, with its runtimes, its examples and the [[develop/packages#packages-that-come-with-an-app|packages that come with it]].
- An app that was installed from its release on GitHub is taken over by its package once an index has it, without a new download. `package doctor` says which ones that concerns.
- If the `app.toml` in the index isn't the one in the archive, `package doctor` says so.

An app that no index has is known from `apps.toml`, which comes with Paperboat and is made from the index by `scripts/apps_from_index.py`.

`app list --json` says for each app where it came from: `source` is `index`, `file`, `folder`, `checkout` or `release`, and `signed` whether its index is.

## What a search finds

`package search` looks for the text in names, labels, descriptions, the other words under `alias`, in what the parts provide and in the [[develop/packages#blocks|words of single blocks]]. `package provides toolkit kalman` names the package that has the block `kalman`.

`paperboat list --json` gives everything in one array, for the search of an app. It reads only what is on the computer:

| Field | What it is |
| --- | --- |
| `id` | A name that never changes, such as `app:julix` or `block:control/kalman` |
| `kind` | `app`, `action`, `runtime`, `package`, `block`, or the kind of a part |
| `label`, `alias` | Its name and the other words for it, from the package file |
| `description` | Its sentence in the package file |
| `on` | What must be chosen for it, for an [[develop/config#what-an-app-can-do-actions\|action of an app]] |
| `installed` | Whether it is here |
| `app`, `package` | The app it opens in, and the package that brings it |
| `from` | `paperboat`, `hub` or `yours` |

The `id` of a part is `<kind>:<package>/<name>`. A package with a single part is one row. What has no build for this computer isn't in the list. When the list changes, `paperboatd` tells the open apps with `list.changed`.

With `--guest <hub folder>`, the list has only what a guest of that shared hub may be told of: what comes with Paperboat or from its own index, and what the hub's own packages bring. Packages from a folder, a file, another index or another hub belong to the person who shares, and are left out. The rows then have no `from`. An empty folder stands for a share without a hub.

## Check an index

`scripts/check_index.py` in Paperboat's repository is what the index of Paperboat Lab runs on every change:

```sh
scripts/check_index.py <index> [--base <revision>] [--platform <indexes.toml>]
                               [--paperboat <command>]
```

| Option | What it checks in addition |
| --- | --- |
| `--base <revision>` | No version that was there has changed. Moving an entry into a folder of its own is allowed. Each entry added since names the Simplicial of each of its toolkits (`host`) and the versions of each of its `[dependencies]` |
| `--platform <indexes.toml>` | The key in `index.toml` is the one that the released Paperboat knows |
| `--paperboat <command>` | Each entry and each app passes `package check` and `app check` of that Paperboat |

It always checks that

- an entry's `paperboat-package` number [[develop/package-index#the-number-of-an-entry|follows its range]],
- every pinned commit is still what its tag points to, and every archive and plugin has its checksum,
- an example names its app and says what it is,
- the image of a runtime is pinned by its digest and signed by the signer it names,
- an app's package has the app's name, its archive has one folder `<app>-<version>`, and the `app.toml` in there is the one in the index,
- of the newest versions, no two apps have the same port (30471 to 30499), open the same type of file, add the same command, or take the same kind.

## See also

- **Topics:** [[guides/packages/index-add|Add an index]]
- **Reference:** [[develop/package-signing|Sign an index]], [[develop/packages|The package file]], [[develop/package-install|How packages are installed]]
- **Commands:** [[reference/commands/packages#index-add|index add]], [[reference/commands/paperboat#list|list]]
