# Change a hub's settings

Change how long a hub keeps history, its author and what it leaves out of the history.

## Steps

1. Open the Hubs window and choose the hub.
2. Open the **Settings** tab.
3. Set **Author**, **Keep** (90 days, 1 year or always) or **Ignore**.

## What you see when it worked

The **Overview** tab shows the new values.

## Variations

- **In a terminal.** `paperboat hub config <hub>` shows every setting; `paperboat hub config <hub> keep 1y` sets one. The keys are `author`, `keep`, `ignore` and `inherit_user`.
- **In Malachite.** {menu}`Settings > Hub`.

## If it doesn't work

Change the settings with these controls, not by editing `hub.toml` while apps run.

## See also

- [Hub files](../../reference/formats.md#hub-toml)
