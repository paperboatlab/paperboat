# Manage files

The panel **Files** at the left shows the folder or hub as a tree. You make, rename, move and delete files there without leaving the app, and you can take back every step. Julix, Malachite and Articula have it. In Simplicial the same tree is in a card, where you open and delete files and bring new ones in. To rename or move one, [[guides/organise/switch-app|switch to another app]].

![The tree of files in Julix with the menu of one file, and a notification that says where a file went.](../../shots/paperboat-files-tree-light.webp)

*Right-click a row for what you can do with it. The notification takes the last step back.*

## Look at files

A click opens a file to look at it. The next file you click takes its place, so that ten files don't leave ten tabs. A double click keeps the file open. {kbd}`Ctrl Shift E` shows the panel and puts the keyboard into it: {kbd}`↑` and {kbd}`↓` go through the rows, {kbd}`→` and {kbd}`←` open and close a folder, and {kbd}`Enter` opens the file.

## Make a file or a folder

The two keys at the top of the panel make a new file, of the kind the app works with, and a new folder. For a file inside a folder, right-click the folder and choose **New script here**, or what the app calls it.

## Add files from your computer

Drag files or folders from your file manager onto a folder in **Files**, and the app copies them there; your originals stay where they are. A closed folder opens while you hold them over it. The row of a file stands for its folder, and the space below the last row for the top.

A file that is there already stays as it is, and the new one gets the next free name: `level.csv` becomes `level 2.csv`. A message says what was added, such as *2 files added to data*, and offers **Undo**. {kbd}`Ctrl Z` takes it back too, while the keyboard is in **Files**.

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
