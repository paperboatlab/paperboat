# A hub with history

In this tutorial you make a hub, write a script in it, change the script and get the old one back. It takes about ten minutes. You need Malachite and Julix installed.

## Make the hub

1. In the Launcher, click the hub pill and press **New hub…**.
2. Name it `Tank study` and press **Use this hub**.
3. On the Julix card, press **Open**. Julix opens on the hub.

## Write and change a script

1. Press {kbd}`Ctrl N` for a new script.
2. Type `level = [1 - exp(-t / 3) for t in 0:10]` and press {kbd}`Ctrl S`.
3. Wait a moment, then change `3` to `8` and press {kbd}`Ctrl S` again.

## Get the old one back

1. In the Launcher, open the Hubs window and choose `Tank study`.
2. Open **History**.
3. Type the script's path in **Only this file or folder…**.
4. Press **Restore…** on the older version and confirm.

The script has `3` again. The version with `8` stays in the history.

## What you made

A hub in `~/Documents/paperboat` whose history lets you go back. Its **Overview** tab counts its files and shows the recent changes.

## See also

- [Hubs](../concepts/hubs.md)
- [Change a hub's settings](../guides/hubs/settings.md)
