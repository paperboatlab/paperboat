# Update Paperboat and the apps

The Launcher looks for newer versions ten seconds after it opens and every six hours after that. It shows what it finds and installs nothing until you press a key. Paperboat and each app are updated on their own, in any order.

## See whether something is new

The version button, in the bar of the **Apps** page, turns yellow when a newer Paperboat is out. Rest the pointer on it to read which version you have and which one is out. A click looks again.

On an app's card, the version line shows both versions, such as `0.9.3 → 0.10.0`, and the card has an **Update** key. [[release-notes|What is different]] in a version is on its release page: choose {menu}`More > Release notes` on the card, or **Release notes** on the notification about Paperboat.

## Update an app

1. Stop the app if it runs, with **Stop** on its card. An app can't be replaced while it works.
2. Press **Update** on its card.

The packages that belong to the app are updated with it. Your projects stay as they are.

## Update Paperboat

1. Press the version button. A notification says *Paperboat 0.14.0 is out*.
2. Press **Update to 0.14.0** on it. The notification follows the download and checks each file against the checksum of the release.
3. Give your password when the system asks. Paperboat is installed for the whole computer, so the system's installer needs it.
4. Press **Restart** when the notification says that the new version is installed.

The Launcher that is open is still the old version until it restarts. If something is running, the restart would end it, so a dialog lists what that is and waits for you:

> [!note] Picture: paperboat-update-restart-dialog
> **Shows:** the dialog Restart for Paperboat X.
> **State:** an update installed a moment ago while Julix runs a Julia session on the folder `pendulum`, so that the dialog lists one runtime and one window.
> **Place:** here. Also in reference/launcher.md, section *Restart for an update*, with the same caption.
> **Crop:** the dialog.
> **Alt:** A dialog that lists what a restart ends, with the keys Restart now, When none run and Cancel.
> **Caption:** The dialog lists what the restart ends, so you can save first.

**When none run** restarts by itself after the last app and the last runtime have ended. **Cancel** changes nothing: go on working, and press the version button when you are ready. The word *restart* stays on it until then.

## Be asked when something is new

Press {kbd}`Ctrl ,`, open the page **Launcher** and set **Automatic updates** to **Check and ask**. The Launcher then offers each new version of Paperboat in a notification, once. With **Off** only the version button changes its colour.

## Update in a terminal

`paperboat update` says whether there is a newer version. With `--install` it downloads the packages, checks them and installs them, after you have agreed:

```sh
paperboat update
paperboat update --install
paperboat app update julix
```

The last line updates one app. If you installed Paperboat with dnf or apt, you can also download the new packages yourself and install them in the same way as the first time.

## Finish an update while something runs

`paperboatd`, the service that runs Julia, Python and OpenModelica, is replaced as soon as nothing runs in it. Until then the old one goes on, and every `paperboat` command says so in one line. Nothing is wrong: finish your work, or end everything it runs with `paperboat daemon stop`. The next command starts the new one.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Could not check for updates* | GitHub didn't answer, or has answered this address too often in the last hour. The message says when Paperboat asks again. |
| *Paperboat was not updated* | The password prompt was closed. Nothing changed. The download is kept, so a second try is quick. |
| *julix is running; paperboat app stop julix first* | The app still runs. Stop it, then update it. |
| *The paperboat command is older than the Launcher* | On a Mac the two are installed separately, and only one was replaced. Press **Update the CLI** on the notification. |
| **Update to main** opens a page on GitHub | You are on the dev channel, which has no packages of Paperboat. [[guides/install/channel\|Change the channel]] to **Beta** or **Release**. |

## See also

- **Topics:** [[guides/install/channel|Change the update channel]], [[guides/launcher/manage-apps|Open, update and remove apps]]
- **Concepts:** [[concepts/channels|Versions and channels]]
- **Reference:** [[reference/launcher#restart-for-an-update|Restart for an update]], [[release-notes|Release notes]]
