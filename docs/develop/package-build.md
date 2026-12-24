# Make and pack a package

Start a package by hand or from your files, pack it into one file, and keep one inside a hub.

## Making a package: `package new` and `package pack`

```text
paperboat package new mytools [--to ~/src]          # ~/src/mytools/paperboat-package.toml to start from
paperboat package install --from ~/src/mytools       # try it
paperboat package pack ~/src/mytools [--to ~/out]   # ~/out/mytools-0.1.0.pbpkg, one file to share
paperboat package install --from mytools-0.1.0.pbpkg
```

`package make` makes a package from your own files (a user package):

```text
paperboat package make mytools a.kit b.kit tiny.runtime.toml [--to ~/src] [--license MIT]
```

Each file goes to the kind whose installer takes files ending that way. An app says so with `make = [".kit"]` in its `addons.toml`, and the platform's `kinds.toml` gives `runtime` `.runtime.toml`, so Paperboat itself knows no file types. The longest matching ending wins: `tiny.runtime.toml` goes to `runtime` even when an app takes every `.toml`. The files of one kind become one add-on, a folder named after the kind (`mytools/demo-kit/a.kit`). A runtime manifest is an add-on of its own, named after its runtime.

`addon kinds --json` gives each kind's endings as `make`, so an app's *Make a package…* can list the files that something takes before it asks `make --dry-run` what they become.

`make` copies the files and never moves them. It writes the manifest at `0.1.0` (`--json` says the `version` it wrote, with `name`, `folder`, `files` and `hub`), with `--license` if given (an SPDX identifier or expression, such as `MIT` or `Apache-2.0 OR MIT`; anything else is refused, as it is written into the manifest). Everything is checked before anything is written, so a refusal leaves no half-made folder. It refuses:

- a file no installed app or runtime takes;
- a file two kinds take with the same ending;
- two files of one name for one kind;
- a folder (name its files);
- a package folder that is already there.

An installer that needs its files laid out differently (a Julia package's `src/`) does that when it installs the add-on.

The runtimes take files too, each by `make` in its `runtime.toml [packages]`: Julia `.jl` into a `julia-package`, omc `.mo` into a `modelica-library`. Such an add-on is a module its language imports, so it is named after the package with each part between `-` or `_` capitalised (`my-tools` becomes `MyTools`: `using MyTools`, `loadModel(MyTools)`; `mytools` becomes `Mytools`). Installing it runs the runtime's `add_path` in a user-scope lease that has the add-on's folder read-only as its source (`/work/source`, `PAPERBOAT_SOURCE`):

- **Julia** makes a package in the depot (`paperboat-made/MyTools`): a `Project.toml` at the package's version, and `src/MyTools.jl`, which includes your files and exports their top-level functions. Its uuid is fresh the first time and kept on every later install. Each `using` in the files is a dependency, found where it is installed (`@paperboat`, the standard library); one that isn't installed is refused, naming it. Then `Pkg.develop` adds it to `@paperboat`, so every folder has it. The Manifest records it relative to `@paperboat` (`../../paperboat-made/MyTools`), so an example's read-only lease, which sees the shared depot at another path, loads it too. The files are included in their names' order, so a file that uses a type or a function from another must come after it (`a.jl` can't use what `b.jl` defines; rename them, `1-types.jl`, `2-fit.jl`).
- **omc** writes `MyTools <version>` in the user's libraries: one model is wrapped in a `package.mo` (a file that is already `package MyTools` goes as it is), and several go each `within MyTools` beside an empty `package.mo`, in their names' order (`package.order`). Any version there before goes.

Either way the new version is written beside the old one and takes its place only once it is whole, so an install that fails part way (a full disk) leaves the version you had.

**A package's own folder** goes through `add_path` too (P9, pb#261): a runtime's add-on from `git` with a `subdir`, or from an archive (`url`), is that folder, which Paperboat fetches and checks as for any kind (the pinned commit; the archive's SHA-256) and hands to the runtime. A whole repository at its commit still goes by `add_url_rev`. The folder is taken as it is:

- **Julia:** a folder with its own `Project.toml` is copied whole into `paperboat-made/<Name>`, with its uuid and files, and `Pkg.develop` adds it. Its `Project.toml` must name the add-on (`its Project.toml names Other, not PatioROS` otherwise). Its dependencies resolve as for any `Pkg.develop`.
- **omc:** a folder with its own `package.mo` (which must be `package <Name>`) is copied whole as `<Name> <version>`: its files, its folders and its `package.order`.

A folder without one is a made package's, as above.

A name the language can't take (one that starts with a digit, `3d-tools`) is refused in the runtime's words, and nothing is installed.

`--hub <hub folder>` makes it in the hub instead: in `packages/<name>/` there, and adds `<name> = { path = "packages/<name>" }` to the hub's `.paperboat/hub.toml [packages]`. The rest of that file is left as it was. A name the hub already lists is refused. `--dry-run --json` writes nothing and says what `make` would do: each file with the kind that takes it (`kind`, `label`, `by`; `null` when nothing does, rather than a refusal), the add-ons, the folder, and `installed`: the installed package of that name, the row `package list --json` gives for it, or `null`. Make a package's dialog shows that before anything is made, and says when the name is one you have installed already (from where). With `--dry-run` a folder may stand for its files: every file in it and under it, by name, leaving out hidden ones (`.git`, `.paperboat`); that is how the Launcher lists a folder or a hub you choose. Making itself still names its files.

### A package that lives in a hub

A hub's own packages are installed for you, like any package (there is one scope), and recorded as from that hub:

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

It then writes `<name>-<version>.pbpkg`, a gzip tarball of the folder without `.git` and without any `.pbpkg` in it. The archive is written outside the folder first, so `package pack` with its defaults works from inside the package's folder. A version is packed once, so a change is a new version (`package.version`).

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
- a word that doesn't count, because it is too long or isn't text;
- a word that is the name of something else: another row of the same manifest, or an app, an action, a runtime or a package that this Paperboat knows. Who types it looks for that.

## See also

- [[develop/index|Develop for Paperboat]]
