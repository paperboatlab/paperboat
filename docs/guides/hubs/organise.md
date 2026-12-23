# Rename, move or remove a hub

Paperboat knows a hub by the id in its settings, not by its place, so you can do all three safely.

> [!note] Picture: paperboat-hub-remove-dialog
> **Shows:** the question before a hub leaves the list.
> **State:** the hub **Furuta Lab**, which has the package `lab-tools` in its `packages/` folder, installed; Remove from the list pressed.
> **Crop:** the dialog.
> **Alt:** The dialog Take Furuta Lab off the list?, which names the package that goes with it.
> **Caption:** The folder and its files stay. Only packages that came with this hub are offered for removal.

## Steps

1. Open the Hubs window and choose the hub.
2. Open the **Settings** tab.
3. Press **Rename**, **Move…** or **Remove from the list**.

## What you see when it worked

The list shows the new name or place. A removed hub is gone from the list; its folder and files are untouched.

## Variations

- **You moved the folder yourself.** Press **Find folder…** on the hub, or run `paperboat hub move <hub> <folder>`.
- **In a terminal.** `paperboat hub rename <hub> <name>`, `paperboat hub move <hub> <folder>`, `paperboat hub remove <hub>`.
- **Keep it on several computers.** Put the folder in a place another program syncs. Paperboat does not sync. A sync client's conflict copies are listed by `paperboat hub show <hub>`: keep what you want and trash the other.

## If it doesn't work

**Can't find the folder**: press **Find folder…**, or check that the drive or sync folder is there.

## See also

- [Hubs](../../concepts/hubs.md)
