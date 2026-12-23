---
help: ["launcher.panel.rail#the-window", "launcher.dialog.about#about-paperboat", "launcher.page.apps#apps", "launcher.dialog.logs#an-app-s-logs", "launcher.page.stations#stations", "launcher.dialog.rename-station#rename-a-station", "launcher.dialog.uninstall-station#uninstall-a-station", "launcher.page.packages#packages", "launcher.dialog.install-from#install-from-git-or-disk", "launcher.dialog.make-package#make-a-package", "launcher.dialog.details#a-refusal-s-details", "launcher.page.runtimes#runtimes", "launcher.dialog.hubs#hubs", "launcher.dialog.new-hub#new-hub", "launcher.dialog.connect-remote#connect-to-remote-hub", "launcher.dialog.rename-hub#rename-a-hub", "launcher.dialog.remove-hub#take-a-hub-off-the-list", "launcher.dialog.restore-version#restore-a-hub-s-version", "launcher.page.console#console", "launcher.dialog.restart#restart-for-an-update"]
---

# The Launcher

The Launcher is Paperboat's own window: it installs and opens the apps, sets up hubs and packages, and shows what is running on this computer. This page lists each part of it.

## The window

- **The bar**: the logo, the **hub pill** in the middle (it opens [Hubs](#hubs)) and the notifications bell. On **Apps**, also the version and channel with **Check for updates**. On **Runtimes**, how many are running.
- **The rail**: **Apps**, **Stations**, **Packages**, **Runtimes** and **Console**. **Stations** shows when a hub is in use or an installed app adds station commands. **Runtimes** shows how many are running. {kbd}`Alt 1` to {kbd}`Alt 5` go to the pages in the order shown.
- **The rail's foot**: **Commands** ({kbd}`Ctrl K`), **Settings** ({kbd}`Ctrl ,`), **Help** ({kbd}`F1`) and **About**.

{kbd}`F1` opens the documentation of the page or dialog that has the focus, else this manual.

The command search ({kbd}`Ctrl K`) has **Go to** each page, **Hubs (connect or manage)**, **Documentation**, **About Paperboat**, the screenshot commands and every `paperboat` command ([Commands](commands.md#in-the-launcher)).

`paperboat launcher --page <page>` opens the Launcher on a page: `apps`, `stations`, `packages`, `runtimes` or `console`. `--hubs` opens the Hubs window.

When you give the Launcher a `.pbr` file (**Open with**, or `paperboat-launcher <file.pbr>`), it opens the file in the app that wrote it. When that app is not installed, it opens in another installed app that shows results.

**The bell** keeps what happened: an app started, an install that failed and every package change. A notification of a message has **Learn more**, which opens its entry in [Messages](messages/index.md).

Handed a `.pbr` file, the Launcher opens it in the app that wrote it; a script's results open in Julix. With no app installed that shows results, a notification says there is no app to open it in.

> [!note] Picture: paperboat-launcher-window
> **Shows:** the whole Launcher with its parts numbered.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make in use; the four apps installed, Julix running; the rail widened so that its words show.
> **Labels:** 1 the pages, 2 the foot of the rail, 3 the hub button, 4 the version button, 5 running runtimes, 6 the bell.
> **Crop:** the whole window.
> **Alt:** The Launcher with its rail, its bar and the app cards.
> **Caption:** The Launcher on its Apps page.

## About Paperboat

The versions of the Launcher, the command line and `paperboatd` (*not running* when it isn't), the repository, the credits and **Check for updates**.

> [!note] Picture: paperboat-launcher-about
> **Shows:** About Paperboat.
> **State:** About pressed at the foot of the rail, paperboatd running.
> **Crop:** the dialog.
> **Alt:** The About dialog with the versions of the Launcher, the command line and paperboatd.
> **Caption:** The three versions are the same after an update and a restart.

## Apps

One card for each app, and the sessions that run now. The head shows the hub in use, how many apps there are and how many are installed, and when the indexes were last read.

**Card states:** installed, running (with its port), in the index, available, no release yet, no build.

An app is a package: the cards are the apps of your indexes, those installed and those of Paperboat's own list. An app has its own mark, else the icon from its `app.toml`, else Paperboat's. The package row also says what comes with it: the packages the app pins (*brings julixplot*), else its app packages or examples. An app from another publisher comes only from a file or folder. An app from your checkout updates with your git, not the index, so it has no **Update**. An address link opens the repository in a browser.

**Card rows:**

| Row | Meaning |
| --- | --- |
| From | Where the app came from: an index (signed or not), your checkout, a file or folder (*unverified*), or a GitHub address |
| Package / Version | The package and its version, with what it brings, or the app's version |
| Runtimes | The runtimes it uses |

**Card keys:** **Open**, **Stop**, **Install**, **Update to X**. The **More** menu has **Install from a folder…** (or **Link another checkout…**) and **Uninstall** (your projects stay).

With a local hub in use, **Open** opens the app on the hub's folder. With a remote hub, **Open** opens the app on the remote hub, and install, stop and update are off.

**Active sessions:** a table with Session, Folder, Address and State, and the keys **Open**, **Restart**, **Logs** and **Stop**. **Stop all** ends them. When empty it says *Nothing is running. Open an app to start it.*

> [!note] Picture: paperboat-launcher-apps
> **Shows:** the Apps page with a running app, one to update and one to install.
> **State:** Simplicial running, Julix one version behind, Articula not installed, Malachite installed; two sessions.
> **Labels:** 1 the state of an app, 2 where it comes from, 3 its version, 4 its keys, 5 More, 6 the sessions, 7 Stop all.
> **Crop:** the whole window.
> **Alt:** The Apps page with four cards in different states and the sessions below them.
> **Caption:** Four apps in four states.

## An app's logs

**Logs** on a session row opens **Logs · <id>**: the last 200 lines the session wrote, with **Refresh** and **Close**.

## Stations

The stations you can run. With a hub in use, the groups are **Built-in**, **Examples & packages** and **Hub stations (.pst)**. Without a hub: **Built-in**, **Installed**, **Examples** and **Packages**.

A station's detail has **Check**, **Build** (C++ only), **Pack…**, **Rename…**, **Delete…** (a hub's `.pst`), **Open in Simplicial** and **Run**, an About card and a Location card (file or folder, size, modified, **Reveal folder**, and **Uninstall…** for an installed station). A remote hub's stations are read-only.

> [!note] Picture: paperboat-launcher-stations
> **Shows:** the Stations page without a hub.
> **State:** no hub in use; `paperboat-examples` installed; the example station 02 Cart-Pole chosen.
> **Labels:** 1 the groups, 2 the keys of the station, 3 About, 4 Location.
> **Crop:** the whole window.
> **Alt:** The Stations page with its groups at the left and the detail of the Cart-Pole station at the right.
> **Caption:** A station of an example package.

## Rename a station

**Rename…** on a hub's `.pst` station asks for its new path in the hub.

## Uninstall a station

**Uninstall…** asks first. It removes the station's folder from your installed stations. **Delete…** on a hub station asks *Delete <path>?* and removes the file from the hub.

## Packages

The packages you have and the ones your indexes offer, of every kind. Changes are the command line's own, so a terminal does the same. One change runs at a time; browsing never waits for a change or an index. The tabs:

| Tab | What it lists |
| --- | --- |
| Installed | **Your apps**, **Installed by you**, **From your hubs** (*unverified*, *updates with the hub*) and **Comes with your apps** (marked *with* the app: no **Remove** or **Update**) |
| Available | Every package in the indexes, with search over packages and examples |
| Updates | Installed packages with a newer version |
| Waiting | App packages that wait for the app or runtime that takes their kind |
| Developer | **Doctor** (**Check again**, **Repair**), loose app packages (**Remove**) and the kinds |

**Update all** does not update packages that come with an app. A package's detail also shows its icon, licence, where each part goes and its dependencies. Behaviour of changes: [Package behaviour](packages.md).

The bar has **Install from Git or disk…**, **Make a package…** and **Update all**. The foot shows the state of the index and **Update index**.

A package's detail shows its tags, its app packages, its examples (**Open**, **Install and open**) and its facts (who pinned it, what it needs, its source, when it was installed, what uses it), with **Open on the Apps page**, **Update to X**, **Install** or **Remove**. A remote hub's packages are read-only.

> [!note] Picture: paperboat-launcher-packages
> **Shows:** the Packages page on Installed.
> **State:** the four apps, `paperboat-examples` and `julixplot` installed; `paperboat-examples` chosen.
> **Labels:** 1 the tabs, 2 the + that adds a package, 3 the packages, 4 the keys of the chosen one, 5 its examples, 6 the state of the index.
> **Crop:** the whole window.
> **Alt:** The Packages page with its tabs, the list and the detail of a package.
> **Caption:** The Packages page. The + at the end of the tabs adds a package that isn't in an index.

## Install from Git or disk

A dialog that takes a folder (**Choose a folder…**), a `.pbpkg` file or a Git URL such as `https://…/x.git@v1.0.0`.

## Make a package

A dialog that makes a package from the files of a hub or a folder, with a preview of what it becomes, **Install it for me now** and **Save as .pbpkg**.

## A refusal's details

**Details** on a change that was refused shows everything the command said. Nothing was changed.

> [!note] Picture: paperboat-launcher-refusal
> **Shows:** the details of a refused change.
> **State:** the add of a Python package refused, because it would change the version of one that is installed; Details pressed.
> **Crop:** the dialog.
> **Alt:** A dialog with the full reason of a refusal, tagged nothing was changed.
> **Caption:** The whole answer of the command.

## Runtimes

The list at the left is the runtime catalog: for each runtime, where it runs and how many run, or **Pull**. **Where runtimes run** lists the backends. When podman has no machine on a Mac, a key makes one.

| Tab | What it shows |
| --- | --- |
| Running | Each instance: held by, mode (*kernel* or station), state, CPU, memory, processes, isolation; **Interrupt the kernel**, **Logs** |
| Packages | The runtime's packages, yours: add from its registry, or remove |
| Image | Reference, digest, signature, protocol, modes, limits, backends, the isolation list, package volumes with **Remove unused** |
| Events | Started, stopped, pulled, failed and other events |

> [!note] Picture: paperboat-launcher-runtimes
> **Shows:** the Runtimes page on Image.
> **State:** the Julia runtime chosen, downloaded, one session running; the tab Image.
> **Labels:** 1 the runtimes, 2 the tabs, 3 the image, 4 the sandbox, 5 where runtimes run.
> **Crop:** the whole window.
> **Alt:** The Runtimes page with the list of runtimes and the image of Julia.
> **Caption:** What Paperboat knows about the image it runs Julia in.

## Hubs

The **Hubs** window, opened by the hub pill or by **Hubs (connect or manage)**. The list at the left has **Local hubs** and **Remote hubs**, with **New hub…**, **Add a hub folder…** and **Connect to remote hub…**. The right side has three tabs:

- **Overview**: what the hub holds, its folder with **Open in file explorer**, its history, who made it and when, a chart of file types and the recent changes.
- **History**: the versions, *saved automatically*. **Only this file or folder…** narrows them. **Restore…** is on every version but the newest.
- **Settings**: author, keep, ignore; **Rename**, **Move**, **Remove from list**. **Commands** shows the command behind each control.

The head has **Use this hub**, **Disconnect (use this machine)** and, when an app is needed, **Install** the app. Over an app's window the key is **Close hub**.

The Hubs window also opens over an app's window, from the app's hub key. **Use this hub**, a double click or {kbd}`Enter` moves that window to the chosen hub in the same app, after the app asks about unsaved work. A change to or from a remote hub opens a new window.

> [!note] Picture: paperboat-launcher-hubs
> **Shows:** the Hubs window with its parts numbered.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make, in use, on the tab Overview; a second hub **Tank Lab**; one remote hub `Furuta Lab (lab server)`.
> **Labels:** 1 the keys that make or add a hub, 2 the hubs, 3 the tabs, 4 Use this hub or Close hub, 5 Commands.
> **Crop:** the Hubs window.
> **Alt:** The Hubs window with local and remote hubs, and the overview of Furuta Lab.
> **Caption:** The Hubs window.

## New hub

Asks for a name and makes the hub in `~/Documents/paperboat`.

## Connect to remote hub

Takes the address of a shared hub, a label, and the developer code and display name if the hub asks. Each remote hub keeps its own sign-in.

## Rename a hub

The new name is what the apps show. The folder keeps its name.

## Take a hub off the list

**Remove from the list**: Paperboat forgets the hub; its folder and files stay.

A remote hub has **Forget…** instead. It removes the saved address from your computer and changes nothing on the server.

## Restore a hub's version

**Restore…** puts the hub, or only the file or folder named above the list, back as it was then. The current version stays in the history.

## Console

A command line that takes every `paperboat` command. {kbd}`Tab` completes, {kbd}`↑` and {kbd}`↓` go through the history, {kbd}`Esc` clears and **Run** runs. `clear` empties it. With a local hub in use, `package install`, `package status` and `runtime ps` act on it; your installed packages are the same everywhere. With a remote hub, only commands that read run.

## Restart for an update

After new packages are installed, **Restart for Paperboat X** lists what a restart would end: running apps and runtimes, and `paperboatd` when it still runs the version before. **Restart now** ends it, **When none run** waits, **Cancel** (the default) keeps the old Launcher open.

## See also

- [Use the Launcher](../guides/launcher/index.md)
- [Settings](settings.md)
