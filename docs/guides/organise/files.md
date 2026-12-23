# Manage files

> [!note] Picture: paperboat-files-tree
> **Shows:** the Files panel after a file was moved, with the notification that can undo it.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make in Julix; the file `step.csv` just dragged into `arm-motor`; the menu of the row `design.jl` open.
> **Place:** here. Also in reference/interface.md, section *Files*, with the same caption.
> **Crop:** the Files panel with the menu, and the notification.
> **Alt:** The tree of files in Julix with the menu of one file: Open, Rename, Copy path and Move to trash.
> **Caption:** Right-click a row for what you can do with it.

## Steps

1. Press {kbd}`Ctrl Shift E` to show Files and put the keyboard there.
2. Use **New folder** or the new-file key in the head.
3. Press {kbd}`F2` to rename the row.
4. Drag a row onto a folder to move it.
5. Press {kbd}`Del` to move it to the trash.

## What you see when it worked

The tree shows the change, and a notification offers **Undo**.

## Variations

- **Undo.** {kbd}`Ctrl Z` in the tree undoes the last file step, up to 50 steps; {kbd}`Ctrl Shift Z` redoes it.
- **Choose several** with {kbd}`Ctrl` click, {kbd}`Shift` click, {kbd}`Space` or {kbd}`Ctrl A`, then choose **Make a package from these…**.
- **The row's menu** (right click) has **Open**, **Rename…**, **Copy path** and **Move to trash**.
- **Simplicial** shows files in a card over the canvas; create, rename and delete them in another app or your file manager.

## If it doesn't work

- In an example, which is read-only, the tree only opens files and copies paths.
- Undo checks the disk first. If something is in the way, it says what and changes nothing.

## See also

- [The window: Files](../../reference/interface.md#files)
