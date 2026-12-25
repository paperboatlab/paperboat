---
help: ["launcher.panel.rail#the-window", "launcher.dialog.about#about-paperboat", "launcher.page.apps#apps", "launcher.dialog.logs#an-app-s-logs", "launcher.dialog.unsaved#closing-an-app-with-unsaved-changes", "launcher.page.stations#stations", "launcher.dialog.rename-station#rename-a-station", "launcher.dialog.uninstall-station#uninstall-a-station", "launcher.page.packages#packages", "launcher.dialog.install-from#install-from-git-or-disk", "launcher.dialog.make-package#make-a-package", "launcher.page.runtimes#runtimes", "launcher.dialog.hubs#hubs", "launcher.dialog.new-hub#new-hub", "launcher.dialog.connect-remote#connect-to-remote-hub", "launcher.dialog.rename-hub#rename-a-hub", "launcher.dialog.remove-hub#take-a-hub-off-the-list", "launcher.dialog.restore-version#restore-a-hub-s-version", "launcher.page.console#console", "launcher.dialog.restart#restart-for-an-update"]
---

# The Launcher

The Launcher is Paperboat's own window: it installs and opens the apps, and shows what is running on this computer. This page walks through it page by page: what each shows and what you can do there.

> [!note]
> Screenshot needed: `paperboat-launcher-apps-light.webp` (and `-dark`): the whole window on Apps, one app running, the rail labelled.

## The window

Read from `apps/launcher/src/App.tsx`:

- The **rail** down the left holds the pages, in this order: **Apps**, **Stations** (once Simplicial is installed), **Packages**, **Runtimes** and **Console**. {kbd}`Alt 1` … {kbd}`Alt 5` go to them in that order; {kbd}`Ctrl \` collapses or expands the rail.
- The rail's foot: **Commands** ({kbd}`Ctrl K`, [Command search (Ctrl K)](commands.md)), **Settings** ({kbd}`Ctrl ,`, [Settings](settings.md)) and **About**.
- `paperboat launcher --page <page>` opens the Launcher on a page; when it is already open, the open window goes there. `--page toolkits`, the page Packages took the place of, opens Packages.
- **Screenshot and annotate…** ({kbd}`Alt S`, or {kbd}`Ctrl K`) takes a screenshot of the window, with no browser prompt, to mark up and copy; the Launcher has no folder, so it can't save one ([Take and annotate a screenshot](screenshots.md); from Paperboat 0.6.0).
- Handed a results file (`paperboat-launcher runs/motor-step.pbr`, or **Open with** Paperboat in your file manager, also while the Launcher runs), it opens the file in the app that wrote it, on the file's folder (from Paperboat 0.7.0, [Results files in Python](../technical/results.md)). A script's results open in Julix; when the app that wrote it isn't installed, in the first installed app that shows results files. With none installed, a notification says *No app to open \<file\> in*, and one that couldn't start says *\<app\> couldn't open \<file\>* (each has **Learn more**, [Messages of the Launcher](messages-launcher.md)).
- The **bell** in the bar keeps what happened: an app started, an install that failed, and every package change paperboatd hears of, wherever it was made (see Packages).
- **F1** opens the docs of what has the focus: a page, a dialog or the rail, else this manual. A notification of a message the Launcher or the CLI says by id has **Learn more**, which opens that message's entry in [Messages of the Launcher](messages-launcher.md) or [Messages of the command line](messages-cli.md). Both open the docs of the version that runs (from Paperboat 0.6.0).

### About Paperboat

**About** (the rail's foot, or {kbd}`Ctrl K` › **About Paperboat**): the versions of the Launcher, the CLI and `paperboatd` (*not running* when it isn't), the repository, the credits, and **Check for updates** ([Updating](install.md#updating)).

## Apps

The apps as cards, and the sessions running now. **Open** starts an app if needed and shows its page in a window of its own.

An app is a package ([Packages](../technical/packages.md)): the cards are the apps of your indexes, those you have installed and those of the built-in list (`paperboat app list`). Each card says where its app came from:

- **its index**, *signed* when the index has a key: every app in an index is paperboatlab's. The card shows its **Package**; click it to open the package on the Packages page. Beside it, what the package brings: the packages the app pins (*brings julixplot*), else its add-ons when it has more than the app and its examples (*7 add-ons*), else its examples (*10 examples*). **Install** installs that package, and **Update to** a newer version when its index has one.
- **your checkout** (Install from a folder…, `paperboat app install <app> --from <folder>`): yours, with no package; its Version is *your checkout*. It updates with your git, not the index, so it has no Update.
- **from a file** or **from a folder**, *unverified*: a `.pbpkg` or a folder you installed by hand, the file's name beside its package. An app from another publisher comes only this way.
- **its repository's address**, such as *github.com/paperboatlab/julix*: an app no index has yet, from Paperboat's own list (`apps.toml`), installed or not, or one installed before 0.6.0 that no index has adopted. The address is a link that opens the repository in your browser.

The page's head counts the apps, those installed and those in an index you haven't installed, and says when your indexes were last read (*paperboatlab read 2 h ago*).

An app has its own mark. An app Paperboat has no mark for shows its own icon (`icon` in its `app.toml`), and an app with none the Paperboat mark.

> [!note]
> TODO: installing, updating and removing an app from its card; what a session row shows.

### An app's logs

**Logs** on a running session's row shows the last 200 lines its server wrote (*No output yet.* when there are none); **Refresh** reads them again. The same as `paperboat session logs <session>`, which follows them.

### Closing an app with unsaved changes

When an app says which files aren't saved, closing its window asks **Save changes?** and names them. **Save** saves them and closes the window, **Don't save** closes it without saving, and **Cancel** keeps it open. When a save fails, the window stays open and says why.

## Stations

The station projects Simplicial can run (built-in and installed), each with its keys: run, check, build, pack.

> [!note]
> Screenshot needed: `paperboat-launcher-stations-light.webp`.

### Rename a station

**Rename…** on a `.pst` station of the hub in use (a local hub; a remote hub's are read-only) asks for the file's new path in the hub, such as `stations/pump.pst`, and renames or moves it there. A path without `.pst` gets it.

### Uninstall a station

**Uninstall…** on a station asks first: its folder is removed from your stations (`paperboat station uninstall <station>`).

## Packages

Every package you have and every package the indexes offer, of every kind: toolkits for Simplicial, Julia and Python packages, Modelica libraries, examples, runtimes ([Packages](../technical/packages.md)). The page reads `paperboat package status` and `paperboat package search`; what it does are the CLI's lines, so the same change from a terminal does the same thing. Every package is yours, in every folder: there is no install for one folder only ([Add a package](tasks.md#add-a-package)). Its five tabs, each with its count, fit the list column whole:

- **Installed**: In groups: **Your apps**, the packages that bring an app, with the app's mark and **Open on the Apps page**; **Installed by you**; **From your hubs**, a hub's own packages, marked with the hub's name, *unverified* and *updates with the hub* (their source is the hub's folder, `hub:Pump study packages/pumpkit`); and **Comes with your apps**, the packages an app brings at the version it needs. One that comes with an app is marked *with* the app, says so in its detail, and has no Remove or Update: it updates when the app updates and goes when the app goes.
- **Available**: Every package of the indexes, with a search over names, descriptions, what the add-ons provide and the examples. **Install** installs the newest version that fits with what you have, its dependencies first.
- **Updates**: The installed packages their index has a newer version of; **Update all** in the bar updates them (not the ones that come with an app).
- **Waiting**: Add-ons that wait for an app or runtime that takes their kind; they go there when it is installed. One whose install failed then (a toolkit whose entry has no prebuilt plugin needs CMake and a C++ compiler to build it) keeps waiting; **Doctor** says why, and **Repair** tries it again once what it lacked is there.
- **Developer**: **Doctor** checks that what is recorded is where it should be (`paperboat package doctor`); **Repair** puts it back (`--fix`), including an app's packages that are missing and the packages a folder had from before, which it installs for you ([Packages a folder had from before](tasks.md#packages-a-folder-had-from-before)). Below it, loose add-ons and every kind with who declares it.

A package's detail shows its icon (the package's own, else the generic one), its licence, where each add-on goes, its examples (each with the icon of the app it opens in, once its index entry names the app), its dependencies, which installed apps use it and where it came from.

While a change runs, a notification says so; when paperboatd hears how it ended it says what changed, for example *control 0.3.1 installed · 1 add-on · from the Launcher*. A change from a terminal or from an app shows the same way. One that was refused says why in the resolver's own words, that nothing changed and where it started (*robotics-lab can't be installed · RigidBodyDynamics needs StaticArrays 2; you have 1.9 (from control) · nothing was changed · from the terminal*); when the command said more than that, **Details** shows all of it. The open apps that use the kind pick the change up themselves ([When a package changes while an app is open](tasks.md#when-a-package-changes-while-an-app-is-open)).

One change runs at a time. A change asked for while another runs (in the Launcher, a terminal or an app) is refused at once, nothing changed, with the one that runs: *paperboat package update qa-crayons is running; try again when it is done* ([When another command is changing packages](tasks.md#when-another-command-is-changing-packages)). Browsing the page never waits for a change or for an index being fetched: it shows the copy of the index it has.

> [!note]
> Screenshot needed: `paperboat-launcher-packages-light.webp` (and `-dark`).

### Install from Git or disk

**Install from Git or disk…** in the bar takes a package's folder (**Choose a folder…**), a `.pbpkg` file or a Git URL (`https://…/x.git@v1.0.0`), and installs it: `paperboat package install --from <it>`.

### Make a package

**Make a package…** in the bar makes one from your own files (`paperboat package make`). Choose a hub (when Malachite is installed) or a folder: its files show under their folders, each with what takes it, as the apps and runtimes you have declare (a file nothing takes is greyed: *nothing takes .csv*). Name it (a name an installed package already has is warned, not refused), check the licence and choose where: in the hub's `packages/` or in a folder of yours. **It becomes** shows the add-ons it will have. With **Install it for me now** on, it is installed as well; one notification says how it went, with **Show in Packages** and **Save as .pbpkg…** (`paperboat package pack`). Make copies the files, never moves them; a version you share later is a new version.

## Runtimes

What `paperboatd` serves: the runtimes and where they can run (the backends), the chosen runtime's instances (CPU and memory, logs, interrupt), its packages (yours, in every folder: add one from the runtime's registry, or remove one), its image and the events.

> [!note]
> Screenshot needed: `paperboat-launcher-runtimes-light.webp`.

## Hubs

The Hubs dialog, which the Hub pill at the top of the window opens (so does **Hubs (connect or manage)** in {kbd}`Ctrl K`): Malachite's hubs on this computer and the remote hubs you connected to. Make, add, rename, move, see the history of and restore a hub; **Use this hub** makes it the hub in use, the one the pill names. The Launcher sets hubs up; each app picks its own.

> [!note]
> Screenshot needed: `paperboat-launcher-hubs-light.webp`.

### New hub

**New hub** asks for a name and makes the hub in `~/Documents/paperboat`. Each app picks its own hub from its bar.

### Connect to remote hub

**Connect to remote hub…** takes the address of a shared hub (`https://host/h/<hub id>`, or `http://127.0.0.1:<port>/h/<hub id>` on this computer), a label to show it under (the hub's id when left empty) and, if the hub asks for one, a developer code and the name your collaborators see. **Connect** adds the hub to the list and connects to it. Each remote hub keeps its own cookies and sign-in.

### Rename a hub

The new name is what the apps show; the hub's folder keeps its name.

### Take a hub off the list

**Remove from the list**: Paperboat forgets the hub, and its folder and files stay. Opening it again adds it back.

### Restore a hub's version

A hub's history is saved automatically. **Restore** on a version puts the hub (or only the file or folder named above the list) back as it was then; the current version stays in the history, so you can come back to it.

## Console

Every command as a command line, with the same words and completion as the terminal ([The terminal](terminal.md)).

> [!note]
> Screenshot needed: `paperboat-launcher-console-light.webp`.

## Updates

**Check for updates** (top right) shows an update only when your channel has a newer version than yours ([the rule](install.md#update-channels) every app's card follows too), with one key, as an app's card has: **Update to \<version\>**, the only consent. On dev, Paperboat has no nightly: the key names main's newest commit and opens it on GitHub. Changing the channel in Settings updates the app cards at once, and an update offer still on screen checks again on the new channel. With **Check and ask** it checks at start and every six hours, and asks once for each version. A restart that would end running work says what first.

> [!note]
> TODO: the update toast step by step. Screenshot needed: `paperboat-launcher-update-light.webp`.

### Restart for an update

Once the new packages are installed, the Launcher asks to restart, and lists what a restart now would end: the running apps and runtimes, and `paperboatd` when it still runs the version before. **Restart now** ends them; **When none run** waits until the last of them has ended, then restarts; **Cancel** keeps the old Launcher open.
