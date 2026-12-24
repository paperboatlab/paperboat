# Open your work

Every app works in a folder. You open the folder of a project, and the app shows all its files, keeps what belongs to it in one place, and finds data by short names such as `data/step.csv`. A [[concepts/hubs|hub]] opens the same way: it is a folder with a history.

> [!note] Picture: paperboat-open-work-start
> **Shows:** the Start page of an app.
> **State:** Julix with no folder open; recent entries: the hub **Furuta Lab**, the folder `pendulum` and two scripts.
> **Place:** here. Also in reference/interface.md, section *Start*, with the same caption.
> **Crop:** the whole window.
> **Alt:** The Start page of Julix: what you can open at the left, recent folders, hubs and scripts at the right.
> **Caption:** Every app opens on this page.

## Open a folder or a file

The Start page shows as long as nothing is open. The same commands are in the **File** menu.

| To open | Choose | What you get |
| --- | --- | --- |
| A project | **Open folder…**, {kbd}`Ctrl Shift O` | The folder with everything in it, in the panel **Files** |
| One file | **Open file…**, {kbd}`Ctrl O` | The file, and the folder or hub it lies in |
| A hub | **Connect to a hub…** | The list of your hubs, to choose one. [[guides/hubs/open\|Open a hub]] has the details |
| Something new | **New script**, **New note**, **New model** or **New flow**, {kbd}`Ctrl N` | An empty file of the app's own kind |

Malachite works in hubs only. A plain folder that you open there can become one, and its files stay as they are.

## Come back to it

The right half of the Start page lists what you had open, the newest first. The folders and hubs come from all apps: what you opened in Julix this morning is one click away in Articula. The files are those of the app itself. While you work, the same list is under {menu}`File > Open recent`.

When a folder has moved or its disk isn't there, its row says so.

## Change to another folder

The bar at the top has the name of the folder or hub. A click on the name shows its files. The mark to the left of it opens a menu, with **Open folder…**, **Open recent** and **Connect to a hub…**. For a hub, the mark opens the window with all your hubs.

{menu}`File > Close folder`, or **Close hub**, brings back the Start page. If a file has unsaved changes, the app asks first: **Save**, **Don't save** or **Cancel**.

## Open an app on a folder from a terminal

```sh
paperboat app open julix ~/pendulum
```

This starts Julix on the folder, or shows its window if that is running already. Without a folder it is the one you are in.

On Linux, a double-click on a results file (`.pbr`) in your file manager opens it in Paperboat.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| The app asks for a path instead of showing a dialog | You use it in a browser tab, which can't show the computer's folders. Type the path, such as `~/pendulum`. |
| *… is not a folder* in the terminal | `app open` takes a folder. Open the file from the app's window. |

## See also

- **Topics:** [[guides/organise/files|Manage files]], [[guides/hubs/open|Open and close a hub]], [[guides/packages/examples|Open an example]]
- **Reference:** [[reference/interface#start|The Start page]], [[reference/formats|File formats]]
