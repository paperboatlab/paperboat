# Install and update

Put Paperboat on your computer, add the apps you want, and keep both up to date.

Paperboat comes in two layers. The first is Paperboat itself: the command `paperboat`, the service that runs behind it, and the Launcher, the window you install everything else from. You download it once from the website. The second is the apps, Simplicial, Malachite, Julix and Articula. Each is installed, updated and removed on its own, with one key in the Launcher or one command in a terminal.

Nothing installs without you. The Launcher looks for newer versions and shows when there is one, and you decide when to take it. Which versions it offers is up to your [[concepts/channels|update channel]]: finished releases, betas, or the newest development builds.

> [!note] Picture: paperboat-install-updates
> **Shows:** the Apps page while there is something to update: the yellow version button, and a card with an Update key.
> **State:** two apps installed, Julix one version behind, so that its card has Update to X; Paperboat itself one version behind, so that the version button is yellow; the pointer rests on the version button and its tooltip shows.
> **Crop:** the top right of the window: the bar's end and the first row of cards.
> **Alt:** The Launcher's version button in yellow with its tooltip, and an app card with an Update key.
> **Caption:** A newer Paperboat and a newer Julix are out. Both wait until you press the key.

## Topics

### Install

```toctree hidden
[[guides/install/linux]]
[[guides/install/macos]]
[[guides/install/check-a-download]]
[[guides/install/add-an-app]]
```

- [[guides/install/linux|Install on Linux]]: download three packages for Fedora, Ubuntu or Debian, and install them
- [[guides/install/macos|Install on a Mac]]: set up the command line and the Launcher on a Mac with Apple silicon
- [[guides/install/check-a-download|Check a download]]: make sure that a file arrived whole, and that Paperboat's own release workflow built it
- [[guides/install/add-an-app|Install an app]]: add Simplicial, Articula, Julix or Malachite, with the runtimes it computes with

### Update and remove

```toctree hidden
[[guides/install/update]]
[[guides/install/channel]]
[[guides/install/uninstall]]
```

- [[guides/install/update|Update Paperboat and the apps]]: see what is new, and install it when it suits you
- [[guides/install/channel|Change the update channel]]: choose between finished releases, betas and the newest development builds
- [[guides/install/uninstall|Uninstall Paperboat or an app]]: remove one app, or everything Paperboat installed; your projects stay

## Commands

| Command | Description |
| --- | --- |
| [[reference/commands/apps#app-install\|paperboat app install]] | Install an app |
| [[reference/commands/apps#app-update\|paperboat app update]] | Update an app |
| [[reference/commands/paperboat#update\|paperboat update]] | Look for a newer Paperboat, and install it |
| [[reference/commands/paperboat#channel\|paperboat channel]] | Show or change the update channel |
| [[reference/commands/paperboat#about\|paperboat about]] | Show which versions are installed |

## Related information

- [[reference/requirements|System requirements]]: the systems Paperboat runs on, and the programs it uses
- [[concepts/channels|Versions and channels]]: how Paperboat decides what to offer
- [[release-notes|Release notes]]
