# Get back what you deleted

A file that you delete in **Files** goes to a trash inside the folder or hub. You can have it back a second later or weeks later.

## Right after

Press **Undo** on the notification, or {kbd}`Ctrl Z` in the tree. That takes back the last step, whatever it was.

## Later

At the top of **Files**, open the menu **⋮** and choose **Trash (n)…**. The number says how many things are in it.

> [!note] Picture: paperboat-trash-dialog
> **Shows:** the Trash dialog of an app.
> **State:** Julix on the hub **Furuta Lab** with the files that the examples in [[workflows/index|Work across apps]] make; two files moved to the trash, `old-fit.jl` from the top folder and `noise.csv` from `data`.
> **Place:** here. Also in reference/interface.md, section *Trash*, with the same caption.
> **Crop:** the dialog.
> **Alt:** The Trash dialog with two files, where each was, and the keys Restore and Delete forever.
> **Caption:** Each row says where the file was, when it went and which app moved it.

Press **Restore**, and the file is back where it was. If its folder is gone, the folder is made again. If another file has taken the name, the restored one comes back beside it, with *(restored)* in its name.

In Malachite the item is called **Trash**. It opens in the panel itself, and **Files** at its top leads back to the files.

## How long it stays

| Where you deleted it | How long |
| --- | --- |
| In a hub | As long as the hub keeps its versions: always, unless you chose a year or 90 days in the hub's **Settings** |
| In a plain folder | 30 days |

A hub has one trash for all apps, so Malachite shows what you deleted in Julix. In a plain folder each app has its own.

What is too old goes when an app opens the folder. To delete something now, press the cross on its row, **Delete forever**, or **Empty trash…** for everything. Both ask first, because this can't be taken back.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| The file isn't in the trash | It was deleted in the file manager or a terminal, which have a trash of their own. In a hub, [[guides/hubs/history\|an earlier version]] can still bring it back. |
| The file is there, but with the wrong contents | The trash holds deleted files only. For an older state of a file, see [[guides/hubs/history\|Go back to an earlier version]]. |
| Simplicial has no trash | Files are deleted in another app there. A station that you deleted in the Launcher is in the trash of its hub: open the hub in Malachite. |

## See also

- **Topics:** [[guides/organise/files|Manage files]], [[guides/hubs/history|Go back to an earlier version]]
- **Reference:** [[reference/interface#trash|The Trash dialog]]
