# Change the update channel

The update channel decides which versions Paperboat offers you. It holds for Paperboat and for all its apps together.

| Channel | What it offers |
| --- | --- |
| **Release** | Finished versions. You start here. |
| **Beta** | The next version early, or the newest release when that is the newer one. |
| **Dev** | A build of each app from its newest source, made every night. Paperboat itself has no such build: the Launcher shows its newest change on GitHub instead. |

Changing the channel only changes what is offered. Nothing is installed or removed.

> [!note] Picture: paperboat-channel-settings
> **Shows:** the Launcher page of the Settings, with the update channel.
> **State:** Settings opened with Ctrl , on the page Launcher; Automatic updates on Check and ask; Update channel on Release.
> **Crop:** the Settings dialog.
> **Alt:** The Settings dialog on its Launcher page: Automatic updates, Update channel and Version.
> **Caption:** The update channel applies to Paperboat and to every app.

## Switch in the Launcher

1. Press {kbd}`Ctrl ,` for the settings and open the page **Launcher**.
2. Under **Updates**, set **Update channel** to **Release**, **Beta** or **Dev**.

The version button in the bar shows the channel in front of the version, and looks for a newer version at once. An app that has a newer version on this channel gets an **Update** key on its card.

A click on the channel's name in the version button opens this setting too.

## Switch in a terminal

`paperboat channel` prints the channel, and a name after it sets another one:

```text
$ paperboat channel
release
$ paperboat channel beta
beta
$ paperboat update
Paperboat 0.15.1: nothing newer on beta.
```

## Go back to finished versions

Set the channel to **Release** again. You keep the beta you have until a newer release is out, because an update never goes to an older version. If you want the older release now, install it by its number, for example with `paperboat app install julix@0.10.0`.

## See also

- **Topics:** [[guides/install/update|Update Paperboat and the apps]]
- **Concepts:** [[concepts/channels|Versions and channels]]
- **Reference:** [[reference/settings|Settings]]
