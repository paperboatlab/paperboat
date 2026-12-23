# Change a hub's settings

A hub carries a few settings: its name, the author that is written on new notes and versions, how long deleted files are kept, and what the history leaves out. They live in the hub's folder, so they come along when you copy the hub to another computer.

Click the button in the middle of the Launcher's bar, choose the hub and open the tab **Settings**. A choice applies at once. What you type applies when you press {kbd}`Enter` or leave the field.

> [!note] Picture: paperboat-hub-settings-tab
> **Shows:** the Settings tab of a hub.
> **State:** the hub **Furuta Lab**: Author Mei, Keep versions on 1 year, `*.log` and `build/` added in Leave out.
> **Crop:** the Hubs window.
> **Alt:** The Settings tab with the name, the author, the folder, Keep versions and Leave out.
> **Caption:** The settings of the hub Furuta Lab.

| Setting | What it is |
| --- | --- |
| **Name** | What the apps show. The folder keeps its name |
| **Author** | The name on every note, run and version you make in this hub. A new hub takes the name you use on this computer |
| **Folder** | Where the hub is. **Move…** [[guides/hubs/organise\|moves it]] |
| **Keep versions** | How long the hub's trash keeps deleted files: **90 days**, **1 year** or **Always**. The versions in the history stay in any case |
| **Leave out** | Names that the history skips |

## Leave files out of the history

Results that a program can make again only fill the history. Name them under **Leave out**, separated by spaces: a name with a slash at the end is a folder, and `*` stands for any characters. In this hub neither log files nor anything in a folder `build` get versions:

```text
.paperboat/out/ out/ *.tmp *.log build/
```

A `.gitignore` file in the hub counts too. Left-out files are ordinary files otherwise: every app shows and opens them.

## Use the terminal

```text
$ paperboat hub config "Furuta Lab"
KEY      VALUE
author   Mei
keep     always
ignore   .paperboat/out/ out/ *.tmp
$ paperboat hub config "Furuta Lab" keep 1y
keep   always → 1y
```

`keep` is one of `90d`, `1y` and `always`.

## Tips

- Press **Commands** at the top of the Hubs window to see the command behind each setting.
- The settings are in the file `.paperboat/hub.toml`. Change them here or in a terminal and not in the file while apps have the hub open, because an app may write it too.

## See also

- **Topics:** [[guides/hubs/history|Go back to an earlier version]], [[guides/organise/trash|Get back what you deleted]]
- **Reference:** [[reference/formats#hub-toml|hub.toml]], [[reference/launcher#hubs|The Hubs window]]
