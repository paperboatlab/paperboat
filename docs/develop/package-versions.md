# Versions and dependencies

How Paperboat reads a version range, and how an app asks whether you have what a file needs.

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

## What a file needs: `package check`

A file keeps its own way of saying what it needs: a `.pss` its `toolkits`, a `.mo` its `uses()` annotation. The app that opens it reads it and asks one question of Paperboat, so Paperboat knows no file types:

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

An install is offered only when it would happen. It is `null`, and `why` says why, when:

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

## See also

- [[develop/index|Develop for Paperboat]]
