# Change a hub's settings

Change how long a hub keeps history, its author and what it leaves out of the history.

> [!note] Picture: paperboat-hub-settings-tab
> **Shows:** the Settings tab of a hub.
> **State:** the hub **Furuta Lab**: Author Mei, Keep versions on 1 year, `*.log` and `build/` in Leave out.
> **Crop:** the Hubs window.
> **Alt:** The Settings tab with Author, Keep versions and Leave out, and the keys Rename, Move and Remove from the list.
> **Caption:** The settings belong to the hub, so they travel with its folder.

## Steps

1. Open the Hubs window and choose the hub.
2. Open the **Settings** tab.
3. Set **Author**, **Keep versions** (**90 days**, **1 year** or **Always**) or **Leave out**.

## What you see when it worked

A choice applies at once; a typed value applies when you press {kbd}`Enter` or leave the field.

## Variations

- **In a terminal.** `paperboat hub config <hub>` shows every setting; `paperboat hub config <hub> keep 1y` sets one. The keys are `author`, `keep` and `ignore`.
- **In Malachite.** {menu}`Settings > Hub`.

## If it doesn't work

Change the settings with these controls, not by editing `hub.toml` while apps run.

## See also

- [Hub files](../../reference/formats.md#hub-toml)
