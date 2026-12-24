# Make a hub and go back in its history

You make a hub, write a note about a measurement, spoil it, and bring the good version back. It takes about ten minutes.

> [!note] Picture: paperboat-hub-with-history-result
> **Shows:** the history of the note after the last step.
> **State:** the hub `Tank study` after the steps of this page, in use; the Hubs window on its tab History with `levels.md` typed into the filter; three versions, the newest one *Restored from …*.
> **Place:** here, at the top. Also in tutorials/index.md, table *Tutorials*, column 1.
> **Crop:** 16:10, the Hubs window over the Launcher.
> **Alt:** The History tab with three versions of a note, the newest one restored from the first.
> **Caption:** The end of this page: the note is as it was, and the version in between is still there.

## Before you start

You need the Launcher and [[guides/install/add-an-app|Malachite]]. A *hub* is a folder that all Paperboat apps share, and Malachite is the app that records its versions.

## 1. Make the hub

1. In the Launcher, press **connect** in the middle of the bar at the top. The window **Hubs** opens.
2. Press the first of the three keys above the list, **New hub…**.
3. Type `Tank study` and press **Create**.
4. Press **Use this hub**, and close the window with {kbd}`Esc`.

The bar now says `Tank study · local`, and every app that you open from here works in this hub. It is an ordinary folder, `~/Documents/paperboat/Tank study`.

## 2. Write a note

1. On the page **Apps**, press **Open** on the card of Malachite.
2. Press {kbd}`Ctrl N`, type `levels` and press {kbd}`Enter`. The note opens with its title.
3. Press {kbd}`Enter` for a new line, and type:

   ```text
   The tank drains through a valve. Its time constant is 3 minutes.
   ```

4. Press {kbd}`Ctrl S`.

Saving in Malachite does two things: it writes the file, and it records a version of the hub.

## 3. Spoil it

Change the `3` to an `8` and press {kbd}`Ctrl S` again. Suppose that this was a mistake, and that you notice it a day later.

## 4. Go back

1. In the Launcher, press `Tank study` in the bar. The window **Hubs** shows the hub.
2. Open the tab **History**. It lists every version of the whole hub, the newest on top.
3. Type `levels.md` into **Only this file or folder…**. Two rows are left, **Edited** and **Added**.
4. Press **Restore…** on the row **Added**, and then **Restore**.

Look at the note in Malachite: it says 3 minutes again.

The list has a third row now, *Restored from* and the time of the version you chose. The version with the 8 is still below it, so even this step can be taken back.

## 5. See it in a terminal

The same history, if you prefer to type:

```text
$ paperboat hub history "Tank study" levels.md
VERSION        WHEN               WHO   WHAT
1736df4f0ff9   2026-12-23 22:42   Mei   Restored from 2026-12-23 22:41
e2c047d91a7f   2026-12-23 22:42   Mei   Edited
c67c4acaef68   2026-12-23 22:41   Mei   Added
```

`paperboat hub restore "Tank study" e2c047d91a7f levels.md` would bring back the version with the 8.

## See also

- **Topics:** [[guides/hubs/history|Go back to an earlier version]], [[guides/hubs/settings|Change a hub's settings]], [[guides/hubs/share|Share a hub]]
- **Concepts:** [[concepts/hubs|Hubs]]
- **Examples:** [[workflows/keep-the-trail|Keep the trail in a note]], [Tutorials for Malachite](pb:malachite/tutorials/index)
