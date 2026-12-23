# Install an app

Do this to add Simplicial, Malachite, Julix or Articula.

> [!note] Picture: paperboat-add-an-app-card
> **Shows:** the card of an app that isn't installed yet.
> **State:** Articula not installed, the other apps installed; the pointer on the Install key of its card.
> **Crop:** the card of Articula with a small margin.
> **Alt:** The card of Articula with the rows From, Package and Runtimes, and an Install key.
> **Caption:** The card says where the app comes from, which version you get and which runtimes it uses.

## Steps

1. Open the Launcher and press {kbd}`Alt 1` for **Apps**.
2. On the app's card, press **Install**.

## What you see when it worked

A notification says the app is installed, and its card has an **Open** key. The runtimes the app uses are installed with it.

## Variations

- **In a terminal.** `paperboat app install <app>`, for example `paperboat app install julix`. `<app>@<version>` installs one version.
- **From a checkout.** To run your own copy of an app's source, choose **Install from a folder…** in the card's **More** menu, or run `paperboat app install <app> --from <folder>`. It updates with your git, not with Paperboat.
- **From a file.** A `.pbpkg` or a folder installs through [Install from Git or disk](../packages/from-git-or-disk.md). The card says *unverified*.

## If it doesn't work

- The card says **no release yet** or **no build**: there is no version to install for your system on your channel. See [Change the update channel](channel.md).
- The app installs but says Node.js is missing: install Node.js 22.18 or newer. Julix and Malachite need it.

## See also

- [Manage apps](../launcher/manage-apps.md)
- [The apps](../../apps/index.md)
