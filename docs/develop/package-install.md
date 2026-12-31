# How packages are installed

What Paperboat does between `package install` and the moment a package works: the plan, the installation as one step, the record it keeps, and how it repairs itself. Read this when you write a package or an app that takes parts of packages, or when you want to know why something was refused. *Parts* are the app packages of a package, its `[[addon]]` tables.

## The plan

Before anything changes, every part gets a state. `package install --dry-run` shows them, and with `--json` also the plan of every package that would come along.

| State | What it means |
| --- | --- |
| `install` | It goes to the app or runtime that takes its kind |
| `adopt` | You had added it by itself. It isn't installed again, and stays yours when the package goes |
| `share` | Another package brought it. It goes with the last package that needs it |
| `replace` | With `--replace`: the package's version takes the place of one that you added |
| `pending` | Nothing takes its kind yet, its app or language is at a version the part's `host` doesn't take, or its language isn't here. It waits, and is installed when an app comes, or is updated, that takes it |
| `skipped` | Its runtime can't install packages for you |
| `conflict` | You have it at another version than the package pins, or two apps claim its kind |
| `no-build` | No build of it is for this computer: it is left out |
| `unsupported` | A source from a language's registry for a kind that belongs to an app |
| `unlicensed` | A paid part |

With `conflict`, `unsupported` or `unlicensed`, the package is refused, unless the part is `optional`. With `no-build` it is refused only when no other part of it is for this computer. It is also refused if this Paperboat is outside its `paperboat` range, if a toolkit has to be built here and CMake or a compiler is missing, or if you have the package already.

A part that you had added and that an app builds, such as a toolkit, is built from the package at its next update.

A conflict names the way out, for example:

```text
modelica-standard-library needs Modelica 4.0.0+maint.om, and you have 4.1.0+maint.om
(added by you): paperboat addon remove modelica-library Modelica, then paperboat package …
```

### When an app is older than the package asks

A part whose app is older than its `host` waits until the app is updated. Where nothing of the package would work without that, or you named a version that asks for it, `package install` offers to update the app with it, one yes for both: the dry run says the step, and `package search --json` has it for the Launcher as `app_update`. With nobody to ask, the package is installed and says `paperboat app update <app>`. Where that app version needs a newer Paperboat, `paperboat update --install` is named first, and no install runs it for you.

### What it needs

The packages in `[dependencies]` that you don't have, or have too old, come from the indexes, with what they need themselves. They are planned with the package, and installed or updated with it, also with `--from` and by `package update`. The plan says both versions of an update. Either all of it is in at the end, or everything is as it was. It is refused, and nothing is fetched, if

- no index has one of them, or an index can't be read,
- you have one that the package doesn't take and that can't be updated here: it is newer than the range (Paperboat never steps back), it didn't come from an index, or it came with an app and updates with that,
- a package you have takes only the old version of one that would be updated,
- the package comes from a hub (`--hub`). Opening a hub doesn't install anything from an index, so the message names the command that does.

## The installation

Installing is one step for the outside. Dependencies come first, then the parts in their order. If one fails, everything that this command installed is removed again, an app that was replaced comes back, and nothing is recorded.

Every source is checked before an app sees it:

| Source | What is checked |
| --- | --- |
| Repository | It is fetched without submodules and without asking for a password. The tag must still point to the pinned commit |
| Archive | It is downloaded once, over `https` only, and must have its SHA-256. It must hold one folder at its top |
| Folder, `.pbpkg` | It is read where it is, or unpacked after the [[develop/package-build#into-one-file\|checks of its contents]] |
| All | No link may lead out of the source. Otherwise a package could carry off your files |

Archives are kept in `cache/sources`, so an app and its examples from one archive are one download.

If the installation is cut off, by a power failure for example, it is taken back as a whole. Before its first change it writes down what it is about to do, in `packages/installing/<name>.toml`, and the note goes when it is done. The next command that changes packages finds a note that was left, takes out what was in and says so. A command that only reads shows what you had before, and `package doctor --fix` takes it back at once.

## The packages of a language

Julia, Python and Modelica packages are installed once for each version of the language, and every session sees them:

| Language | Where they go | How a session finds them |
| --- | --- | --- |
| Julia | The environment `@paperboat` in the shared depot | It is on the load path, after the folder's own `Project.toml` |
| Python | A virtual environment beside the runtime | On `sys.path`, after an environment of the folder |
| Modelica | OpenModelica's library folder | On `OPENMODELICALIBRARY`, after the project's own |

A part for a language goes in only where the language is: an installed app lists its runtime in `runtimes`, a package's part of that language is in already, or running it would fetch nothing (its image is here, or its program is on your `PATH`). Else the part waits, so nobody gets a language that nothing they use would run. It goes in with the app that uses the language. `paperboat addon add` fetches the language, because there you ask for the package yourself.

The language's own tool resolves them on a copy first, and Julia installs them in a copy too, which takes the place of the old environment at the end. If something doesn't fit, the package is refused with the words of that tool, and what you have isn't touched. All parts of a package for one language are tried together. `addon add … --dry-run` runs this check alone. A check that is stopped changes nothing and says that it didn't finish.

Python packages are added with everything you have as a constraint, so an addition never moves another package.

**From a repository.** Julia can take a package from Git. Paperboat asks the repository which commit the tag names and hands Julia the commit, because a tag can move:

```sh
paperboat addon add julia-package https://github.com/paperboatlab/JulixPlot.jl@v0.2.4
```

A commit in place of the tag works too. Without either, it is the state of the main branch now.

**By a name that only a package has.** If the language's registry doesn't know a name, but a Paperboat package brings it, the error names that package: *JulixPlot comes in the package julixplot*.

## The record

`packages/installed.toml` in Paperboat's folder lists every package and every part. Only the commands write it. `paperboat package status --json` gives you its contents.

| Field of a part | What it is |
| --- | --- |
| `kind`, `name` | As in the package file |
| `owners` | The packages that need it. A part without one is *loose* |
| `yours` | You added it yourself |
| `by` | Who installed it |
| `source`, `commit`, `version` | Where it came from, exactly |
| `there_before` | It was on the disk already, so removing it here leaves it there |
| `host_version` | The version of the app it was installed for |
| `host` | The versions of the app or runtime that a waiting part works with; for an example, those of its app that it opens with |
| `failed` | Why a waiting part couldn't be installed |

A copy of every installed package is kept in `packages/src`, so that an update can be undone without a network.

## Removing

Removing a package takes its name off its parts. A part goes from the disk only when no package needs it any more and you hadn't added it yourself. A package that another one needs can't be removed. A part that is gone already counts as removed. Where a runtime's files stand out of its reach, as after its environment moved, the record stays and the message names the folder to delete.

## Updating

`package update` looks for a newer version where the package came from:

| It came from | The newer version is |
| --- | --- |
| An index | The newest there |
| A Git repository | The highest tag such as `v1.2.3` |
| A folder | What is in the folder now |
| A `.pbpkg` file | None. The message has the two commands: remove the package, and install the new file |

Versions such as `1.2.0-beta.1` count with `--pre` only. The new version must fit the packages that need this one, and its plan must have no problem. Otherwise everything stays.

An update first writes down what it is about to do, in `packages/updating`. Then it removes the old version and installs the new one. If that fails, the old version comes back from its copy. If the update is cut off, the next package command completes it, or puts the old version back as a whole, and so does the next `app list` (the Launcher asks it as it starts) or `app open`. It says nothing unless it couldn't.

## When an app is updated

A part is built for the app version it went in for, so `app update` installs those parts again, with their packages. It never takes a package away: a part waits if its `host` doesn't take the new version, or if it fails to go in again. The package, its other parts and its examples stay.

What an app's update still has to do, and the packages it has taken out to put back, are written down in `packages/unfinished`. An update that is cut off (a closed window, a killed command, a power cut) is finished from there, the same way and as silently as above. A release is unpacked beside the app and swapped in, so the old one is whole until the new one is.

Where a part's `host` ends before the new version, `app update` names it before it changes anything, and on a terminal it asks. `app list --json` has the same sentence in `leaves`, which the Launcher asks with. A waiting part goes in with a version of the package or of the app that fits it, and `package doctor --fix` tries a failed one again.

## One change at a time

Every command that changes packages holds one lock from its beginning to its end. Another such command is refused with exit code 2 and names the first:

```text
paperboat: paperboat package update lab-tools is running; try again when it is done
```

Installing, updating and removing apps count too, because they change packages. Commands that only read never wait and are never refused. The lock ends with the process that holds it, so a crash leaves none behind.

## Checking: `package doctor`

It compares the record with what is there. The app that takes a kind says what it has, and so does each runtime for its packages. Examples, runtimes and apps are looked for in Paperboat's folder:

| What it finds | What `--fix` does |
| --- | --- |
| A part that a package brought is gone | Puts it back from the copy that Paperboat keeps of the package |
| A Julia, Python or Modelica package is gone | Installs the recorded version again, from git the recorded commit, from a folder that folder. No other version: where that one can't be had, the record stays and doctor says what else to run |
| A runtime that doesn't answer within 60 seconds, or isn't downloaded | Nothing. It says that the runtime's packages weren't checked |
| A loose part is gone | Forgets it |
| A part that is there, but not recorded | Records it as loose |
| A part that waits although something takes its kind | Tries to install it again |
| A part that was built for another version of its app | Builds it again |
| An installation that was cut off | Takes it back |
| A Julia package that a stopped change left half in | Takes it out |
| A part that you added while an app brings the same one | Nothing. It names the command that puts the app's in the place of yours |
| A package without a part that it needs, or recorded twice | Nothing. Remove the package and install it again |
| An app from its release that an index has as a package | Records it as that package |
| Two apps that claim one kind, or an `addons.toml` with a mistake | Nothing. It names them |

It never deletes a part. The exit code is 1 while something is left. A record that never noted a version isn't judged. What Julia or Python have installed inside a project of your own isn't checked: that belongs to the project.

## Telling the apps

After a change, the command tells `paperboatd`, and that tells the Launcher and every open app:

| Event | When | What it carries |
| --- | --- | --- |
| `packages.changed` | The record changed | The parts that came and went, with their kinds |
| `packages.failed` | A change was refused or undone | The package, and why |
| `list.changed` | `paperboat list` has other rows | Nothing |

`from` says where the change was started: `terminal`, `launcher`, or the name of an app. If `paperboatd` isn't running, nothing is sent, because nobody listens. An app reads the state when it starts. The fields are in the [specification](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md#packages-pb258), and [[develop/writing-an-app|Write an app]] says what an app should do with them.

## See also

- **Topics:** [[guides/packages/index|Add packages]], [[guides/packages/repair|Repair packages]]
- **Reference:** [[develop/packages|The package file]], [[develop/package-versions|Versions and dependencies]], [[reference/packages|Packages]]
- **Commands:** [[reference/commands/packages|Commands for packages]]
