# Package behaviour

What happens when packages change. The commands are in [Commands](commands.md#packages).

## Where a package goes

A package is yours: installed once, for every folder and app on this computer. There is no install for one folder only. A folder's own Julia `Project.toml` is Julia's and still comes first in that folder. A hub can carry packages of its own; install them with `paperboat package install --from <folder> --hub <hub folder>`, and `paperboat package check <hub folder>` says what a hub needs, what you have and where an install would come from.

## One change at a time

While one command changes packages (install, update, remove, `addon add` or `remove`, `package doctor --fix`, `app install`, `update` or `uninstall`), another that would change them is refused at once with exit code 2:

```
paperboat: paperboat package update qa-crayons is running; try again when it is done
```

Nothing changed: run it again later. Commands that only read (`list`, `status`, `check`, `doctor` without `--fix`, `--dry-run`, the Packages page) never wait. The lock goes with the process that holds it, so there is no stale lock to clear. A stuck command can be stopped with {kbd}`Ctrl C`; the next package command puts a cut-short update right.

## Reading the indexes

A git index is copied to this computer and fetched again when the copy is an hour old, or with `paperboat index update`. A read never waits for a fetch, and says when it uses the copy:

| Line | Meaning |
| --- | --- |
| `index <name>: offline: using the cache from <time>` | The fetch failed. The network is not tried again for 10 minutes |
| `index <name> is being fetched by another command: using the copy from <time>` | Another command is fetching it |
| `index <name> is in use by another command: using the copy from <time>` | A command has been reading the copy for more than 10 seconds, so it is kept |

Only a command with no copy at all waits for a fetch. `paperboat index update` exits 1 when it could not fetch or swap in the new copy.

## Open apps pick up a change

| App | Effect |
| --- | --- |
| Julix, Malachite | A new Julia package loads with `using`, a new Python package (Malachite) at the next `import`. An update or removal takes effect after a session restart, which the notification offers |
| Articula | A new or updated Modelica library loads into the open session and shows in the Library. A removed one stays until Articula restarts |
| Simplicial | A running station keeps its blocks; the notification offers **Restart station** or **Later** |

A change also shows in the Launcher's bell and in the terminal interface, wherever it was made. A refusal says why, that nothing changed, and where it started; **Details** shows everything.

## App updates and toolkits

`paperboat app update` also installs again, for the new version of the app, the app packages of the kinds it hosts (Simplicial's toolkits), and says so for each. One it cannot install again is said with why. `paperboat package doctor` reports an app package installed for another version of its app, and `--fix` installs it again. An app package with no record of the app version it went in for is not reported: when a toolkit does not load, remove its package and install it again.

## Packages added to one folder

A package added to a single folder stays there and keeps working there. `paperboat package doctor` lists each one; `paperboat package doctor --fix` (**Repair**) installs each for you and drops the folder's record, removing nothing from the folder. One that conflicts stays, and doctor says why; `paperboat addon remove <kind> <name> --project <folder>` lets it go.

## Adding a runtime package

A check runs before anything is added; a package that would change the version of one you have is refused. A name the runtime's registry does not have, but that a package in the indexes brings, names that package (JulixPlot by name is `paperboat package install julixplot`). A check that is stopped before it ends changes nothing. A kind with nothing to check, such as a toolkit, refuses `--dry-run`.

## See also

- [Packages and indexes](../concepts/packages.md)
- [Repair packages](../guides/packages/repair.md)
