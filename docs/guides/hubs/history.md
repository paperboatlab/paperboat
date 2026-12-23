# Go back to an earlier version

Use this when a file, or the whole hub, should be as it was before.

> [!note] Picture: paperboat-history-tab
> **Shows:** the History tab of a hub, narrowed to one file.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make, with at least four versions; the History tab, `arm-motor/design.jl` in the field Only this file or folder…, which leaves three versions.
> **Labels:** 1 the field that narrows the list, 2 a version, 3 Restore.
> **Crop:** the Hubs window.
> **Alt:** The versions of one script, each with its time, its author and a Restore key.
> **Caption:** Three versions of one script. The newest is what you have now, so it has no Restore.

## Before you start

Versions are recorded by Malachite. A change made while it did not have the hub open goes into the next version Malachite records.

## Steps

1. Open the Hubs window (the hub pill) and choose the hub.
2. Open the **History** tab.
3. To restore one file or folder, type its path in **Only this file or folder…**.
4. Press **Restore…** on a version and confirm.

## What you see when it worked

The files are as they were. The version you left stays in the history, so you can come back to it.

## Variations

- **In a terminal.** `paperboat hub history <hub> [<path>]`, then `paperboat hub restore <hub> <version> [<path>]`.
- **In Malachite.** Its History shows a file's earlier versions beside the note ([Malachite](pb:malachite/guides/organise/restore-a-version)).

## If it doesn't work

An empty list means Malachite has not yet recorded a version. The newest version has no **Restore…**: it is what you have now. Versions older than the hub keeps are gone ([Change a hub's settings](settings.md)).

## See also

- [Get back what you deleted](../organise/trash.md)
