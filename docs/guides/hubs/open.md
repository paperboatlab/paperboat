# Open and close a hub

When you open a hub, an app works in the hub's folder: Files lists what is in it, and what you save goes there. The Launcher and each app window have a hub of their own, so two windows can work in two hubs side by side.

> [!note] Picture: paperboat-open-hub-over-app
> **Shows:** the Hubs window over the window of an app.
> **State:** Julix on its Start page in a window of the Launcher, **Connect to a hub…** pressed; two hubs in the list, Furuta Lab and Tank Lab, Furuta Lab chosen.
> **Crop:** the whole window.
> **Alt:** The Hubs window over Julix, with the hub Furuta Lab chosen and the key Use this hub.
> **Caption:** The same Hubs window opens in the Launcher and in every app.

## Open a hub for all apps

1. In the Launcher, click the button in the middle of the bar. It shows the hub in use, or *connect*.
2. In the Hubs window, choose a hub at the left and press **Use this hub**.

**Open** on an app's card now opens the app in this hub. Rest the pointer on the button in the bar to change to a hub you used lately without opening the window.

## Open a hub in one app

Choose {menu}`File > Connect to a hub…` in the app. In Malachite it is {menu}`File > Open a hub…`. The same Hubs window opens over the app; a double click on a hub opens it. This changes only the window you are in.

The bar of the app shows the hub's name. When you open a single file that lies in a hub, the app opens the whole hub with it.

In a terminal, name the app and the hub's folder:

```sh
paperboat app open julix ~/Documents/paperboat/"Furuta Lab"
```

## Close a hub

Choose {menu}`File > Close hub`. The app goes back to its Start page. In the Launcher, open the Hubs window and press **Close hub**; the **Apps** page then opens each app on its Start page.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Can't find the folder* | The folder was moved, renamed or deleted, or its drive isn't connected. Press **Find folder…** and choose where it is now, or **Remove from the list** |
| *isn't a hub* | The folder is there, but its `.paperboat` folder is gone. **Remove from the list**, then [[guides/hubs/create#turn-a-folder-into-a-hub\|make it a hub again]] |

## See also

- **Topics:** [[guides/organise/open-work|Open your work]], [[guides/organise/switch-app|Turn a window into another app]], [[guides/hubs/connect-remote|Connect to a remote hub]]
- **Reference:** [[reference/launcher#hubs|The Hubs window]]
