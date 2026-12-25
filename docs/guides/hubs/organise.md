# Rename, move or remove a hub

Paperboat knows a hub by a number in its settings and not by its name or place. That is why you can rename it, move it or take it off the list without breaking anything in it.

Open the Hubs window with the button in the middle of the Launcher's bar, choose the hub and open the tab **Settings**.

## Rename a hub

Press **Rename**, type the name and press **Rename** again. All apps show the new name. The folder keeps the one it has, so shortcuts and scripts that name the folder go on working.

## Move a hub to another folder

Press **Move…** and choose the folder the hub should go into. Paperboat moves the hub's folder with everything in it and opens it there. The lists of recently opened files follow. If you moved the folder yourself, the hub says *Can't find the folder*: press **Find folder…** and choose the new place. Packages of its own then ask once more before they install, because you trusted the hub in its old folder.

```text
$ paperboat hub move "Tank course" ~/teaching/tank-course
moved Tank course: ~/tank-course → ~/teaching/tank-course
```

## Use a hub on several computers

Keep the hub in a folder that a program such as Nextcloud, Syncthing or Dropbox copies between your computers, and add it on each of them with **Add a hub folder…**. Paperboat doesn't copy anything itself. The history travels in the folder too: each computer writes its versions to a file of its own in `.paperboat/history`, and Malachite puts them together.

Work on one computer at a time and let the program finish copying before you change. If two computers changed the same file, most of these programs keep both and mark one as a conflict. `paperboat hub show` lists such copies, so that you can keep what you want and delete the other:

```text
$ paperboat hub show "Tank study"
Tank study   Local · ~/Sync/Tank study
holds       2 notes · 0 runs · 0 models · 2 files · 352 B
made        2026-12-23 by Mei · hub format 3
trust       yours: its own packages install when it opens
conflict    levels (conflicted copy 2026-12-23).md: a sync client's copy; …
```

## Remove a hub

**Remove from the list** makes Paperboat forget the hub. The folder and its files stay where they are, and opening the hub again puts it back on the list. To delete the files too, delete the folder afterwards in your file manager.

> [!note] Picture: paperboat-hub-remove-dialog
> **Shows:** the question before a hub leaves the list.
> **State:** the hub **Furuta Lab**, which has the package `lab-tools` in its `packages/` folder, installed; Remove from the list pressed.
> **Crop:** the dialog.
> **Alt:** The dialog Take Furuta Lab off the list?, which names the package that goes with it.
> **Caption:** A package that only this hub brought goes with it. Packages that something else uses stay.

Some hubs bring [[concepts/packages|packages]] of their own, such as a station that only this project needs. The dialog names those that nothing else uses: they are uninstalled with the hub. In a terminal, `paperboat hub remove <hub> --dry-run` shows them without doing anything.

## See also

- **Topics:** [[guides/hubs/settings|Change a hub's settings]], [[guides/hubs/share|Share a hub]]
- **Concepts:** [[concepts/hubs|Hubs]]
