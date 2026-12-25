# Manage files

The panel **Files** at the left shows the folder or hub as a tree. You make, rename, move and delete files there without leaving the app, and you can take back every step. Julix, Malachite and Articula have it. In Simplicial the same tree is in a card, where you open files and delete them. To rename or move one, [[guides/organise/switch-app|switch to another app]].

> [!note] Picture: paperboat-files-tree
> **Shows:** the Files panel after a file was moved, with the notification that can undo it.
> **State:** the hub **Furuta Lab** with the files that the examples in [[workflows/index|Work across apps]] make, open in Julix; the folder `data` open; the file `gains.toml` just dragged into `data`; the menu of the row `design.jl` open.
> **Place:** here. Also in reference/interface.md, section *Files*, with the same caption.
> **Crop:** the Files panel with the menu, and the notification.
> **Alt:** The tree of files in Julix with the menu of one file, and a notification that says where a file went.
> **Caption:** Right-click a row for what you can do with it. The notification takes the last step back.

## Look at files

A click opens a file to look at it. The next file you click takes its place, so that ten files don't leave ten tabs. A double click keeps the file open. {kbd}`Ctrl Shift E` shows the panel and puts the keyboard into it: {kbd}`↑` and {kbd}`↓` go through the rows, {kbd}`→` and {kbd}`←` open and close a folder, and {kbd}`Enter` opens the file.

## Make a file or a folder

The two keys at the top of the panel make a new file, of the kind the app works with, and a new folder. For a file inside a folder, right-click the folder and choose **New script here**, or what the app calls it.

## Rename, move and delete

| To | Do this |
| --- | --- |
| Rename | Press {kbd}`F2` on the row, or right-click it and choose **Rename…** |
| Move | Drag the row onto a folder |
| Copy its path | Right-click and choose **Copy path** |
| Delete | Press {kbd}`Del`, or choose **Move to trash** in the row's menu |

Nothing asks whether you are sure, because nothing is lost. Drag `gains.toml` onto the folder `data`, and a notification says what happened: *Moved gains.toml to data/*. Press **Undo** on it, and the file is back.

{kbd}`Ctrl Z` does the same while the keyboard is in the tree, for the last 50 steps, one after the other. {kbd}`Ctrl Shift Z` does a step again. In the editor, {kbd}`Ctrl Z` belongs to your text.

What you deleted longer ago is in the trash: [[guides/organise/trash|Get back what you deleted]].

## Work on several files at once

Hold {kbd}`Ctrl` and click to choose files one by one, or {kbd}`Shift` to take all files up to the one you click. Then drag them together, or right-click one of them: the menu speaks of all of them, such as **Move 2 items to trash**. **Make a package from these…** turns them into a [[guides/packages/make|package]].

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| Undo says that something is in the way | A new file has the old name. Rename it, then press {kbd}`Ctrl Z` again. |
| The menu has only **Open** and **Copy path** | You are in an example, which can't be changed. **Copy to a folder…** makes a copy that can. |
| A model in Articula doesn't move by dragging | In Articula the tree shows Modelica classes. They move into a package, and a plain folder isn't one. |

## See also

- **Topics:** [[guides/organise/trash|Get back what you deleted]], [[guides/hubs/history|Go back to an earlier version]], [[guides/organise/switch-app|Switch to another app]]
- **Reference:** [[reference/interface#files|The Files panel]], [[reference/shortcuts|Keyboard shortcuts]]
