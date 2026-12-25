# Make and pack a package

How a package comes into being: from files that you have, or written by hand. How it is checked, tried and packed into one file, and what is different when it lives in a hub. [[tutorials/own-package|Make a package of your own]] goes through the simplest case.

## From your files

```text
$ paperboat package make lab-tools ArmMotor.mo design.jl --to ~/made
made /home/mei/made/lab-tools: julia-package (1 file), modelica-library (1 file)
```

Every file goes to the kind that takes its ending. The runtimes and the apps say which endings those are, and `paperboat addon kinds --json` lists them under `make`. The longest ending wins, so `ros.runtime.toml` becomes a runtime even if an app takes `.toml`. The files of one kind become one part, in a folder with the name of the kind.

The files are copied, and the version is 0.1.0. Everything is checked first, so a refusal leaves nothing behind. It is refused when

- no installed app or runtime takes a file, or two kinds take it,
- two files for one kind have the same name,
- you name a folder instead of its files,
- `--needs` names a package that you don't have and that no index has,
- the folder of the package is there already.

`--dry-run --json` writes nothing and lists each file with the kind that takes it, or `null`. For that you may name a folder: it stands for all files in and below it, except hidden ones. The dialog **Make a package…** works with this answer.

### What your files need

`--needs` fills the table `[dependencies]`, so that whoever installs the package gets those packages too:

```text
$ paperboat package make lab-mixers mixer.pss --needs optimization --to ~/made
made /home/mei/made/lab-mixers: subsystem-library (1 file)
  needs package optimization ^0.3.0
```

It takes names with commas between them, each with a range if you want one: `--needs "control, optimization@^0.2.0"`. Without a range it is `^` and the version that you have, or else the newest in the indexes.

An app that reads from a file what it needs gives the JSON list of [[develop/package-versions#what-a-file-needs-package-check|package check]] instead, as Simplicial does for subsystems and Articula for models. Paperboat finds the package that brings each part. A part that is in no package doesn't stop it: the answer says so, and so does a comment in the package file. With `--json` they are in `dependencies` and `unpackaged`. For a guest of a shared hub, the app adds `--guest <hub folder>`. Then the answer names only packages that the guest may know of.

### What a Julia file becomes

A Julia package whose name is that of your package with capitals: `lab-tools` gives `LabTools`. It includes your files and exports the functions they define at the top level.

- Every `using` in the files becomes a dependency. The package must be installed, or the part is refused and names it.
- The files are included in the order of their names. If one uses a type from another, it has to come later: call them `1-types.jl` and `2-fit.jl`.
- The package keeps its identity (its UUID) from version to version.

### What a Modelica file becomes

A library with the same kind of name. A single model is wrapped in a `package.mo`, and several stand beside each other in it, in the order of their names. A line `within …;` at the top of a file, which says where the model lived before, is left out. A file that is already `package LabTools` is taken as it is.

### A folder that is a package already

A part whose source is a folder, a `subdir` of a repository or an archive may be a finished package of its language. Then it is taken whole:

| Language | It is a package if it has | Its name must be |
| --- | --- | --- |
| Julia | A `Project.toml` | The name of the part |
| Modelica | A `package.mo` | The name of the part |

A name that the language can't use, such as `3d-tools`, is refused. An install that fails half way leaves the version you had.

## By hand

```text
$ paperboat package new my-blocks --to ~/new
made /home/mei/new/my-blocks/paperboat-package.toml
```

The file has the name, the version and an example of a part to fill in. [[develop/packages|The package file]] describes every key.

Try the package from its folder, and check it:

```text
$ paperboat package install --from ~/new/my-blocks
$ paperboat package check ~/new/my-blocks
warning: …/paperboat-package.toml: package.description: missing: one sentence that says …
warning: …/paperboat-package.toml: package.alias: missing: four to eight other words …
/home/mei/new/my-blocks/paperboat-package.toml: my-blocks is a good paperboat-package.toml
```

`package check` reads the file of the package and those of the apps and runtimes in its folder. It names

- everything that an install would refuse,
- keys that Paperboat doesn't know, which are often typos,
- a `path` that isn't there.

These are problems, and the exit code is 1. A *warning* doesn't fail the check. It is about what makes the package hard to find: no `description`, no `alias`, blocks of a toolkit [[develop/packages#blocks|without words]], a word that is too long to count, or one that is the name of something else. `--json` gives `{folder, name, ok, problems, warnings}`.

After a change, raise the version and run `paperboat package update`: a package that came from a folder is updated from there.

## Into one file

```text
$ paperboat package pack ~/made/lab-tools --to ~/made
packed lab-tools 0.1.0 → /home/mei/made/lab-tools-0.1.0.pbpkg
```

A `.pbpkg` file is the folder as a compressed archive, without `.git`, other `.pbpkg` files and files that a program is still writing. Before it is written, the package file must be readable, every `path` must be there, and no link may lead out of the folder. Pack a version once. A change is a new version.

Whoever installs the file is protected from what a broken or hostile one could do. It is refused if it holds

- a path that is absolute or has `..`, or the same path twice,
- anything but files, folders and links, such as a device,
- more than 50,000 files, or more than 2 GiB,
- more than 1000 times its own size, once it is over 64 MiB.

The variables `PAPERBOAT_UNPACK_MAX_MEMBERS` and `PAPERBOAT_UNPACK_LIMIT` change the number of files and the size in bytes. Everything is counted before anything is unpacked.

## A package that lives in a hub

`--hub` makes the package inside a hub, so that it travels with the project:

```sh
paperboat package make pump-tools pump.jl --hub ~/hubs/pump-study
paperboat package install --from ~/hubs/pump-study/packages/pump-tools --hub ~/hubs/pump-study
```

The first line writes the package to `packages/pump-tools` in the hub and adds it to `[packages]` in `.paperboat/hub.toml`. The second installs it for you, like any other package, and remembers the hub.

If somebody deleted the package's folder, the first line makes it again. It refuses if anything in the folder differs from what it would write, so that nothing of yours is lost. `package remove` takes out what is installed and changes nothing in the hub.

- **It stays installed** when the hub closes. `package list` says which hub it is from.
- **Updates come with the hub.** When a colleague's change arrives in the folder, `package check <hub>` says that a newer version is there, and `package update` installs it.
- **Yours wins.** If you have a package of that name from elsewhere, the hub's isn't installed. The check marks it with `clash`, and you decide which one to keep.
- **The hub must own it.** With `--hub`, only a folder below `packages` of that hub is accepted.

Whether a hub may install its packages without asking is decided by you, for each hub: `paperboat hub trust`. The decision is kept with the place of the folder and the hub's `id` together, because a hub that somebody sends you can carry any `id`. `paperboat hub move` takes it along. A folder that you moved by hand has to be trusted again.

If `hub.toml` has its `[packages]` in a form that can't be extended, such as `packages = { … }` on one line, nothing is made, and the message names the line to change.

## See also

- **Examples:** [[tutorials/own-package|Make a package of your own]]
- **Reference:** [[develop/packages|The package file]], [[develop/package-install|How packages are installed]], [[develop/package-index|Package indexes]]
- **Commands:** [[reference/commands/packages#package-make|package make]], [[reference/commands/packages#package-pack|package pack]], [[reference/commands/packages#package-check|package check]]
