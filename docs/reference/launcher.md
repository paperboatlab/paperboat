---
help: ["launcher.panel.rail#the-window", "launcher.dialog.about#about-paperboat", "launcher.page.apps#apps", "launcher.dialog.logs#an-app-s-logs", "launcher.dialog.unsaved#closing-an-app-with-unsaved-changes", "launcher.page.stations#stations", "launcher.dialog.rename-station#rename-a-station", "launcher.dialog.uninstall-station#uninstall-a-station", "launcher.page.packages#packages", "launcher.dialog.install-from#install-from-git-or-disk", "launcher.dialog.make-package#make-a-package", "launcher.page.runtimes#runtimes", "launcher.dialog.hubs#hubs", "launcher.dialog.new-hub#new-hub", "launcher.dialog.connect-remote#connect-to-remote-hub", "launcher.dialog.rename-hub#rename-a-hub", "launcher.dialog.remove-hub#take-a-hub-off-the-list", "launcher.dialog.restore-version#restore-a-hub-s-version", "launcher.page.console#console", "launcher.dialog.restart#restart-for-an-update"]
---

# The Launcher

The parts of the Launcher's window, page by page. How to do things with them is in [[guides/launcher/index|Use the Launcher]], [[guides/hubs/index|Work with hubs]] and [[guides/packages/index|Add packages]].

## The window

![The Launcher with the cards of Malachite, Julix, Articula and Simplicial, each with an Install key.](../shots/paperboat-getting-started-launcher-light.webp)

*The Launcher on its Apps page, before the first app is installed.*

The rail at the left has the pages at its head (1), and at its foot the keys for the whole Launcher (7):

| Part | Keys | What it does |
| --- | --- | --- |
| **Apps**, **Stations**, **Packages**, **Runtimes**, **Console** | {kbd}`Alt 1` to {kbd}`Alt 5` | The pages below. **Stations** is there when Simplicial is installed or a hub is in use |
| **Commands** | {kbd}`Ctrl K` | Finds commands, settings, examples, packages and pages by your own words. [[reference/commands#in-the-launcher\|What it finds]] |
| **Settings** | {kbd}`Ctrl ,` | [[reference/settings\|Settings]] |
| **Help** | {kbd}`F1` | This documentation, in your browser. On a page or in a dialog, {kbd}`F1` opens what it says about it |
| **About** | | [Versions and credits](#about-paperboat) |
| **Widen the rail** | {kbd}`Ctrl \` | Shows the names beside the pictures |

On a Mac, press {kbd}`⌘` for {kbd}`Ctrl` and {kbd}`Option` for {kbd}`Alt`.

The bar at the top:

| Part | What it does |
| --- | --- |
| **connect** (2), or the name of a hub | Opens the window [Hubs](#hubs). Rest the pointer on it for the hubs you used lately |
| The channel and the version (3), on **Apps** | The channel opens its setting. The version checks for updates, and is yellow when a newer one is out |
| **Running runtimes** (4) | Lists what is computing now, with a number while something is |
| **Notifications**, beside it | What happened, the newest first, with the keys each message had. **Learn more** opens its entry in [[reference/messages/index\|Messages]] |

The middle shows the page that you chose in the rail. On **Apps** that is a card for each app (5), with the key that installs it (6).

## About Paperboat

The versions of the Launcher, of the command `paperboat` and of the service `paperboatd`, with **Copy version info** for a report, **Check for updates**, and the licences of what Paperboat is built on.

## Apps

A card for each app, and below them the sessions that run.

![The Apps page with four cards in different states and the sessions below them.](../shots/paperboat-launcher-apps-light.webp)

*Four apps in four states.*

| On a card | What it says or does |
| --- | --- |
| The tag at the top right (1) | *running*, *available*, *in the index*, *no release yet* or *no build* (for your kind of computer). During an install or an update it names the step, such as *downloading omc@1.27*. Point at it to read the whole line |
| **From** (2) | Where the app came from: its repository, an index, a folder, or your own checkout |
| **Version** (3) | Yours, and an arrow to the newer one if there is one |
| **Runtimes** | The languages it uses, and whether they are downloaded |
| **Open** (4) | Starts the app, on the hub in use if there is one |
| **Stop** | Ends its sessions |
| **Install**, **Update** | Installs the app, or its newer version |
| **More** (5) | **Release notes**, **Install from a folder…**, **Uninstall** |

An app that you linked from your own checkout is updated with Git, so its card has no **Update**.

**Active sessions** (6) has a row for each session: the app and how long it runs, its folder and its address. **Open** shows its window. The three keys beside it restart it, show its logs and stop it. **Stop all** (7) ends every session. A station that you started with **Run** has a row too, with the keys for its logs and to stop it.

Tasks: [[guides/launcher/manage-apps|Manage apps]], [[guides/launcher/sessions|See and stop what runs]].

## An app's logs

The last 200 lines that a session wrote. **Refresh** reads them again.

## Closing an app with unsaved changes

When you close the window of Julix, Malachite or Articula while a change isn't saved, the Launcher asks first. The question is headed *… is still working*, with the name of the app.

| Key | What it does |
| --- | --- |
| **Keep open** | Goes back to the app |
| **Close anyway** | Closes the window. What isn't saved is lost |

The question also comes when you quit the Launcher.

Julix and Malachite save what you type by themselves, so for them the question comes only when a change isn't saved yet, or can't be saved, as in a read-only file. Articula saves when you press {kbd}`Ctrl S`.

Simplicial closes without a question. It keeps your changes, and asks *Restore your last session?* when you open the folder again.

## Stations

The programs that Simplicial's diagrams run in, in groups at the left. Without a hub these are **Built-in**, **Installed**, **Examples** and **Packages**. With one they are **Built-in**, **Examples & packages** and **In this hub**.

![The Stations page with its groups at the left and the page of the Cart-Pole station at the right.](../shots/paperboat-launcher-stations-light.webp)

*The groups (1), and for the chosen station what you can do (2), what it is (3) and where it is (4).*

| Key | What it does |
| --- | --- |
| **Check** | Reads its files, runs it and compares the end with `expected.json` |
| **Build** | Compiles a C++ station with the CMake of this computer. Rarely needed |
| **Pack…** | Writes the station into one `.pst` file |
| **Run**, **Stop** | Starts it by itself, at the address under **Location**, and ends it again |
| **Open in Simplicial** | Opens it with its diagram |
| **Reveal folder** | Shows its files in your file manager |
| **Rename…**, **Move to trash…** | For a `.pst` in the hub |
| **Uninstall…** | For a station you installed |

The stations of a remote hub can only be opened.

Task: [[guides/launcher/stations|Manage stations]].

## Rename a station

Gives a `.pst` of the hub another name, or another folder in the hub: you type the new path.

## Uninstall a station

Removes the folder of a station that you installed, after a question. A `.pst` in a hub isn't uninstalled but moved to the trash of the hub, where Simplicial or Malachite can restore it.

## Packages

What you have installed and what you can get. The tabs (1) decide what the list shows (3). A click on a package opens its page beside the list. The plus (2) adds a package that isn't in an index, or makes one. Only one change runs at a time, but you can look around meanwhile.

![The Packages page with its tabs, the list and the page of a package.](../shots/paperboat-launcher-packages-light.webp)

*Three packages are installed: one from the index, and two that came with Julix.*

| Tab | What it lists |
| --- | --- |
| **Installed** | Your packages, grouped by how they came: **Installed by you**, **From your hubs**, **Comes with your apps** |
| **Available** | Every package in your indexes, with a search |
| **Updates** | Packages with a newer version, and **Update all** |
| **Waiting** | Parts of packages that wait for an app you don't have. The tab is there only while something waits |
| **Developer** | **Doctor**, which checks and repairs, the app packages that you added one by one, and the kinds your apps take |

| On a package's page | What it says or does |
| --- | --- |
| **Install**, **Update to …**, **Remove** (4) | Changes it. A package that comes with an app has none of them |
| **App packages** (5) | Its parts, and what each is for |
| **Examples** (6) | **Open** shows one, read-only |
| **Package** | What it needs, its source, licence and publisher, whether it is signed, and which apps use it |

The line at the foot names the index and how many packages it has. Without a network it says how old the copy on your computer is. **Update index** (7) reads it again. The packages of a remote hub are shown, but can't be changed.

Tasks: [[guides/packages/install|Install a Paperboat package]], [[guides/packages/update-remove|Update and remove packages]], [[guides/packages/repair|Repair packages]].

## Install from Git or disk

Behind the plus at the end of the tabs, as **Install from…**. It takes a folder, a `.pbpkg` file, or the address of a Git repository such as `https://…/lab-tools.git@v1.0.0`.

Task: [[guides/packages/from-git-or-disk|Install a package from Git or disk]].

## Make a package

Behind the same plus. You give the package a name (1), choose its files (2) from a hub or a folder, and see under **It becomes** (3) what they turn into. Below are the licence (4) and the place where the package goes (5). **Install it for me now** installs it too.

Task: [[guides/packages/make|Make a package]].

![The dialog with a name, a list of files, the table It becomes, a licence and a place.](../shots/paperboat-make-dialog-light.webp)

*_It becomes_ says what the files turn into: a Julia package and a Modelica library.*

## Runtimes

The runtimes at the left (1), each with its version and *ready* or *not downloaded*. `omc` is OpenModelica, and `wasm-build` is the compiler for C++ stations. Below them, **Where runtimes run** (5) says whether Podman and Docker were found. The tabs (2) show the runtime you chose.

![The Runtimes page with the list of runtimes and the image of Julia.](../shots/paperboat-launcher-runtimes-light.webp)

*What Paperboat knows about the image it runs Julia in.*

| Tab | What it has |
| --- | --- |
| **Running** | Every running instance: who uses it, its state, processor and memory. **Interrupt** stops a computation, **Logs** shows its output |
| **Packages** | The packages of the language, with a switch between **Installed** and **Add packages** |
| **Image** | The exact image, its signature and limits (3), and under **Sandbox** (4) what code in it can reach. **Remove unused** clears packages kept for folders that are gone |
| **Events** | What happened since the window was opened |

**Download** fetches a runtime before an app needs it, and **Download again** repairs one.

Tasks: [[guides/launcher/runtimes|Manage runtimes]], [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]].

## Hubs

The hubs you know (2), those on this computer above those on others, and at the right the one you chose, on three tabs (3). The window opens from the middle of the bar, and in an app from the mark beside the name of its folder.

![The Hubs window with local and remote hubs, and the overview of Furuta Lab.](../shots/paperboat-launcher-hubs-light.webp)

*Furuta Lab is the hub in use. The third hub is on another computer.*

| Part | What it does |
| --- | --- |
| **New hub…**, **Add a hub folder…**, **Connect to remote hub…** (1) | The three keys above the list |
| **Use this hub** | Every app you open from the Launcher works in it. In an app's window, that window goes to the hub. A double-click on the row does the same |
| **Close hub** (4) | Works without a hub again |
| **Overview** | Where the hub is, its size, how many notes, models and runs it has, and what changed last |
| **History** | Its versions. **Only this file or folder…** shortens the list, and **Restore…** brings one back |
| **Settings** | Its name and author, **Move…**, how long its trash keeps deleted files, what gets no versions, and **Remove from the list** |
| **Commands** (5) | Shows the command behind each key, for the terminal |

Tasks: [[guides/hubs/create|Make a hub]], [[guides/hubs/open|Open and close a hub]], [[guides/hubs/history|Go back to an earlier version]], [[guides/hubs/settings|Change a hub's settings]].

## New hub

Asks for a name, and where you are the host of a hub on a server, on which computer. On this computer the hub goes into `~/Documents/paperboat`, on a server into `~/Hubs`.

## Connect to remote hub

Takes the address of a hub that somebody shares, and then what that hub asks for: its developer code, which is hidden as you type it, and your name. Each remote hub has a sign-in of its own, which your other hubs don't see.

Task: [[guides/hubs/connect-remote|Connect to a remote hub]].

## Rename a hub

Changes the name that the apps show. The folder keeps its name.

## Take a hub off the list

Paperboat forgets the hub, and its folder stays where it is. **Forget…** does the same with a remote hub.

## Restore a hub's version

Brings the hub back to that version, or only the file or folder you named above the list. What you had before stays in the history.

## Console

A line that takes every `paperboat` command, without the word `paperboat`. What it prints appears above.

| Key | What it does |
| --- | --- |
| {kbd}`Tab` | Completes the command, or the name of an app, a session or a runtime |
| {kbd}`↑` {kbd}`↓` | Go through earlier commands |
| {kbd}`Enter`, or **Run** | Runs it |
| {kbd}`Ctrl C` | Ends the station or flow that you started here with `run`. If text is selected, it copies that |
| {kbd}`Esc` | Empties the line |

![The Console with the output of two commands and completions for a third.](../shots/paperboat-console-output-light.webp)

*Commands are typed without the word `paperboat`.*

In a remote hub, only commands that read something run.

Task: [[guides/launcher/console|Run a command in the Console]].

## Restart for an update

Asks when to restart for a new version of Paperboat that is installed already. It lists what the restart ends. **Restart now** does it at once, **When none run** waits until nothing computes, and **Cancel** leaves everything as it is.

Task: [[guides/install/update|Update Paperboat and the apps]].

![A dialog that lists what a restart ends, with the keys Restart now, When none run and Cancel.](../shots/paperboat-update-restart-dialog-light.webp)

*The dialog lists what the restart ends, so you can save first.*

## From a terminal

| Command | What it opens |
| --- | --- |
| `paperboat launcher` | The Launcher |
| `paperboat launcher --page runtimes --runtime julia` | A page: `apps`, `stations`, `packages`, `runtimes` or `console`, and there a runtime |
| `paperboat launcher --hubs` | The window **Hubs** |

On Linux, a double-click on a results file (`.pbr`) opens it too, in the app that wrote it.

## See also

- **Topics:** [[guides/launcher/index|Use the Launcher]], [[guides/install/index|Install and update]]
- **Reference:** [[reference/interface|Interface]] of the apps, [[reference/shortcuts|Keyboard shortcuts]], [[reference/settings|Settings]]
