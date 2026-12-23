# Manage apps

Use the **Apps** page when you want to open, update or remove an app.

> [!note] Picture: paperboat-manage-apps-more
> **Shows:** the card of an installed app with its More menu open.
> **State:** Julix installed and running; the More key of its card pressed, so that the menu shows Release notes, Install from a folder… and Uninstall Julix (your projects stay).
> **Crop:** the card with its menu.
> **Alt:** The card of Julix, marked running, with the More menu open.
> **Caption:** What you need less often is in the More menu of a card.

## Steps

1. Press {kbd}`Alt 1` for **Apps**.
2. On the app's card, press **Open**. To open it on a hub, use that hub first ([Open a hub](../hubs/open.md)).
3. When a card has **Update to X**, press it to update.
4. To remove an app, open **More** and choose **Uninstall <App> (your projects stay)**.

## What you see when it worked

The app opens in a window of its own and its card says *running*. A notification tells you when an install or update ends.

## Variations

- **In a terminal.** `paperboat app list`, `paperboat app open <app> [<folder>]`, `paperboat app update <app>`, `paperboat app uninstall <app>`.
- **A results file.** On Linux, choose Paperboat Launcher under your file manager's **Open with** for a `.pbr` file, or run `paperboat-launcher <file.pbr>`: the app that wrote it opens it.

## If it doesn't work

- **Open** is off: a remote hub is in use, so install, stop and update are off. Choose **Disconnect (use this machine)** in the Hubs window.
- The app says Node.js is missing: install Node.js 22.18 or newer.

## See also

- [Install an app](../install/add-an-app.md)
- [See and stop what runs](sessions.md)
