# Go back to an earlier version

Use this when a file, or the whole hub, should be as it was before.

## Before you start

Versions are recorded by Malachite. A change made while it did not have the hub open goes into the next version Malachite records.

## Steps

1. Open the Hubs window (the hub pill) and choose the hub.
2. Open the **History** tab.
3. To restore one file or folder, type its path in **Only this file or folder…**.
4. Press **Restore…** on a version and confirm.

## What you see when it worked

The files are as they were. The version you left stays in the history, so you can come back to it.

> [!note] Screenshot placeholder: paperboat-hubs-history
> **Shows:** the Hubs window on the History tab of a local hub.
> **State:** a hub with three saved versions; the field Only this file or folder holds a script path.
> **Label:** 1 the History tab; 2 Only this file or folder; 3 a version row; 4 Restore.
> **Crop:** the Hubs window. Light and dark.

## Variations

- **In a terminal.** `paperboat hub history <hub> [<path>]`, then `paperboat hub restore <hub> <version> [<path>]`.
- **In Malachite.** Its History shows a file's earlier versions beside the note ([Malachite](pb:malachite/guides/organise/restore-a-version)).

## If it doesn't work

An empty list means Malachite has not yet recorded a version. The newest version has no **Restore…**: it is what you have now. Versions older than the hub keeps are gone ([Change a hub's settings](settings.md)).

## See also

- [Get back what you deleted](../organise/trash.md)
