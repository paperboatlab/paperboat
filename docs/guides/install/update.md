# Update Paperboat and the apps

The Launcher looks for newer versions ten seconds after it opens and every six hours after that. A Launcher that stays open also looks when you come back to its window, though no more often than every ten minutes. It shows what it finds and installs nothing until you press a key. Paperboat and each app are updated on their own, in any order.

## See whether something is new

The version button, in the bar of the **Apps** page, turns yellow when a newer Paperboat is out. Rest the pointer on it to read which version you have and which one is out. A click looks again.

On an app's card, the version line shows both versions, such as `0.9.3 → 0.10.0`, and the card has an **Update** key. [[release-notes|What is different]] in a version is on its release page: choose {menu}`More > Release notes` on the card, or **Release notes** on the notification about Paperboat.

## Versions that need a newer Paperboat

What the Launcher offers is the newest version that runs with your Paperboat, and on a Mac one that has files for the Mac. When a newer one needs a newer Paperboat, the card says so under its details, for example *Julix 1.2.0 needs Paperboat 0.21.0: update Paperboat first*. It has the key **Update Paperboat** as well when the Paperboat that is out is new enough. A version that doesn't fit isn't offered. An app that isn't installed, and of which no version fits, has **Install** off. Packages follow the same rule.

On the channels **Beta** and **Dev** an installed app updates from its own releases, which don't say which Paperboat they need.

## Update an app

1. Stop the app if it runs, with **Stop** on its card. An app can't be replaced while it works.
2. Press **Update** on its card. Until it is done, the card says what is going on, such as *downloading*.

The packages that belong to the app are updated with it, and a package of yours that has a newer version waiting for this app gets that too. Your projects stay as they are.

A package that you installed stays too. Where a part of one doesn't work with the new version yet, the Launcher asks before it updates, and names the part: it is switched off until the package has a version that fits, and everything else stays. `paperboat app update` asks the same in a terminal.

An update that is cut short, because the Launcher was closed, the command was killed or the computer went off, is finished for you: by the next `paperboat package` command, `paperboat app list` or `paperboat app open`, and by the Launcher as it starts. What the update had taken out goes back in. That can take some minutes where a toolkit is built on your computer, and meanwhile another change to your packages is refused. Opening an app says first what it is finishing, such as *Finishing Simplicial's update*.

## Update Paperboat

1. Press the version button. A notification names the version that is out.
2. Press **Update to …** on it. The notification follows the download and checks each file against the checksum of the release.
3. Give your password when the system asks. Paperboat is installed for the whole computer, so the system's installer needs it.
4. Press **Restart** when the notification says that the new version is installed.

The Launcher that is open is still the old version until it restarts. If something is running, the restart would end it, so a dialog lists what that is and waits for you:

![A dialog that lists what a restart ends, with the keys Cancel, When none run and Restart now.](../../shots/paperboat-update-restart-dialog-light.webp)

*The dialog lists what the restart ends, so you can save first.*

**When none run** restarts by itself once no app, no runtime and no station runs any more. **Cancel** changes nothing: go on working, and press the version button when you are ready. The word *restart* stays on it until then.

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
| *Julix 1.2.0 needs Paperboat 0.21.0: update Paperboat first* | The newer version of the app needs a newer Paperboat. You keep the one you have, or get the newest that fits. Update Paperboat, then the app. |
| *The paperboat command is older than the Launcher* | On a Mac the two are installed separately, and only one was replaced. Press **Update the CLI** on the notification. |
| **Update to main** opens a page on GitHub | You are on the dev channel, which has no packages of Paperboat. [[guides/install/channel\|Change the channel]] to **Beta** or **Release**. |

## See also

- **Topics:** [[guides/install/channel|Change the update channel]], [[guides/launcher/manage-apps|Manage apps]]
- **Concepts:** [[concepts/channels|Versions and channels]]
- **Reference:** [[reference/launcher#restart-for-an-update|Restart for an update]], [[release-notes|Release notes]]
