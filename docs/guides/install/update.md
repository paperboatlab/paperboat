# Update Paperboat and the apps

Do this to get the newest version on your channel.

> [!note] Picture: paperboat-update-offer
> **Shows:** the notification that offers a newer Paperboat, below the yellow version button.
> **State:** Paperboat one version behind on the release channel; the version button pressed, so that the notification has the key Update to X and Release notes.
> **Crop:** the top right of the window: the end of the bar and the notification.
> **Alt:** The yellow version button, and a notification with the keys Update and Release notes.
> **Caption:** The button turned yellow. Pressing it checked again and made the offer.

> [!note] Picture: paperboat-update-restart-dialog
> **Shows:** the dialog Restart for Paperboat X.
> **State:** an update installed a moment ago while Julix runs a Julia session on the folder `pendulum`, so that the dialog lists one runtime and one window.
> **Crop:** the dialog.
> **Alt:** A dialog that lists what a restart ends, with the keys Restart now, When none run and Cancel.
> **Caption:** The dialog lists what the restart ends, so you can save first.

## Steps

1. Open the Launcher on **Apps**.
2. Press **Check for updates** in the bar.
3. If there is one, press **Update to X**.
4. Enter your password when the system's installer asks.
5. In **Restart for Paperboat X**, press **Restart now**, or **When none run**.
6. For each app whose card has **Update to X**, press it.

## What you see when it worked

**About** shows the new versions.

## Variations

- **In a terminal.** `paperboat update` says if there is a newer version. `paperboat update --install` downloads the packages, checks each against the release's SHA-256 and installs them. `paperboat app update <app>` updates one app.
- **Ask automatically.** In {menu}`Settings > Launcher`, set **Automatic updates** to **Check and ask**. The Launcher then checks at start and every six hours, and asks before it installs. Nothing installs on its own.
- **Restart later.** **When none run** waits until the last running app and runtime have ended. **Cancel** keeps the old Launcher open.
- **Dev channel.** Paperboat has no packaged build of its main branch. The key names the newest commit and opens it on GitHub; build it from a checkout ([Building](../../develop/building.md)).

## The daemon after an update

The running `paperboatd` of the old version is restarted for you when nothing runs in it: by the update, by the package's install script, by the next `paperboat` command or by the daemon once its runtimes end. While a runtime runs in it, it keeps serving the old version and `paperboat` says so in one line on each command (`paperboat daemon status` and `paperboat about` too). `paperboat daemon stop` restarts it and ends its runtimes.

`paperboat update --install` also checks each file against GitHub's digest or `SHA256SUMS`, asks first (`--yes` answers), and asks for your password once. It updates an installed Paperboat only; a build from source updates its checkout. A dismissed password prompt cancels with nothing changed.

## If it doesn't work

- The CLI is older than the Launcher: a notification offers **Update the CLI**.
- A command says `paperboatd` still runs the version before: something runs in it. Stop your sessions, or run `paperboat daemon stop`, which ends them.

## See also

- [Change the update channel](channel.md)
- [Versions and channels](../../concepts/channels.md)
