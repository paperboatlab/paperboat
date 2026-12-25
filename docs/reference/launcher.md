---
help: ["launcher.panel.rail#the-window", "launcher.dialog.about#about-paperboat", "launcher.page.apps#apps", "launcher.dialog.logs#an-app-s-logs", "launcher.dialog.unsaved#closing-an-app-with-unsaved-changes", "launcher.page.stations#stations", "launcher.dialog.rename-station#rename-a-station", "launcher.dialog.uninstall-station#uninstall-a-station", "launcher.page.packages#packages", "launcher.dialog.install-from#install-from-git-or-disk", "launcher.dialog.make-package#make-a-package", "launcher.page.runtimes#runtimes", "launcher.dialog.hubs#hubs", "launcher.dialog.new-hub#new-hub", "launcher.dialog.connect-remote#connect-to-remote-hub", "launcher.dialog.rename-hub#rename-a-hub", "launcher.dialog.remove-hub#take-a-hub-off-the-list", "launcher.dialog.restore-version#restore-a-hub-s-version", "launcher.page.console#console", "launcher.dialog.restart#restart-for-an-update"]
---

# The Launcher

The parts of the Launcher's window, page by page. How to do things with them is in [[guides/launcher/index|Use the Launcher]], [[guides/hubs/index|Work with hubs]] and [[guides/packages/index|Add packages]].

## The window

The bar at the top:

| Part | What it does |
| --- | --- |
| **connect**, or the name of a hub | Opens the window [Hubs](#hubs). Rest the pointer on it for the hubs you used lately |
| The channel and the version, on **Apps** | The channel opens its setting. The version checks for updates, and is yellow when a newer one is out |
| **Running runtimes** | Lists what is computing now, with a number while something is |
| **Notifications** | What happened, the newest first, with the keys each message had. **Learn more** opens its entry in [[reference/messages/index\|Messages]] |

The rail at the left:

| Part | Keys | What it does |
| --- | --- | --- |
| **Apps**, **Stations**, **Packages**, **Runtimes**, **Console** | {kbd}`Alt 1` to {kbd}`Alt 5` | The pages below. **Stations** is there when Simplicial is installed or a hub is in use |
| **Commands** | {kbd}`Ctrl K` | Finds commands, settings, examples, packages and pages by your own words. [[reference/commands#in-the-launcher\|What it finds]] |
| **Settings** | {kbd}`Ctrl ,` | [[reference/settings\|Settings]] |
| **Help** | {kbd}`F1` | This documentation, in your browser. On a page or in a dialog, {kbd}`F1` opens what it says about it |
| **About** | | [Versions and credits](#about-paperboat) |
| **Widen the rail** | {kbd}`Ctrl \` | Shows the names beside the pictures |

On a Mac, press {kbd}`⌘` for {kbd}`Ctrl` and {kbd}`Option` for {kbd}`Alt`.

## About Paperboat

The versions of the Launcher, of the command `paperboat` and of the service `paperboatd`, with **Copy version info** for a report, **Check for updates**, and the licences of what Paperboat is built on.

## Apps

A card for each app, and below them the sessions that run.

> [!note] Picture: paperboat-launcher-apps
> **Shows:** the Apps page with a running app, one to update and one to install.
> **State:** Simplicial running, Julix one version behind, Articula not installed, Malachite installed; two sessions.
> **Labels:** 1 the state of an app, 2 where it comes from, 3 its version, 4 its keys, 5 More, 6 the sessions, 7 Stop all.
> **Crop:** the whole window.
> **Alt:** The Apps page with four cards in different states and the sessions below them.
> **Caption:** Four apps in four states.

| On a card | What it says or does |
| --- | --- |
| The tag at the top right | *running*, *available*, *in the index*, *no release yet* or *no build* (for your kind of computer) |
| **From** | Where the app came from: its repository, an index, a folder, or your own checkout |
| **Version** | Yours, and an arrow to the newer one if there is one |
| **Runtimes** | The languages it uses, and whether they are downloaded |
| **Open** | Starts the app, on the hub in use if there is one |
| **Stop** | Ends its sessions |
| **Install**, **Update** | Installs the app, or its newer version |
| **More** | **Release notes**, **Install from a folder…**, **Uninstall** |

An app that you linked from your own checkout is updated with Git, so its card has no **Update**.

**Active sessions** has a row for each session: the app and how long it runs, its folder and its address. **Open** shows its window. The three round keys restart it, show its logs and stop it. **Stop all** ends every session. A station that you started with **Run** has a row too, with the keys for its logs and to stop it.

Tasks: [[guides/launcher/manage-apps|Manage apps]], [[guides/launcher/sessions|See and stop what runs]].

## An app's logs

The last 200 lines that a session wrote. **Refresh** reads them again.

## Closing an app with unsaved changes

When you close the window of an app and files in it aren't saved, a question names them: *Save changes to controller.jl?* For several files it says how many there are, and lists them.

| Key | What it does |
| --- | --- |
| **Save** | Saves them and closes the window. If a file can't be saved, the window stays open and the question says why |
| **Don't save** | Closes the window. Your changes are lost |
| **Cancel** | Keeps the window open |

The question also comes when you quit the Launcher. An app that doesn't tell the Launcher the names of its files is asked about in other words: *… is still working*. **Close anyway** then loses what isn't saved, and **Keep open** goes back to the app.

## Stations

The programs that Simplicial's diagrams run in, in groups at the left. Without a hub these are **Built-in**, **Installed**, **Examples** and **Packages**. With one they are **Built-in**, **Examples & packages** and **In this hub**.

> [!note] Picture: paperboat-launcher-stations
> **Shows:** the Stations page with a station chosen.
> **State:** no hub in use; the example station 02 Cart-Pole (C++) chosen under **Examples**.
> **Labels:** 1 the groups, 2 the keys of the station, 3 About, 4 Location.
> **Place:** here. Also in guides/launcher/stations.md, below the first paragraph, with the same caption.
> **Crop:** the whole window.
> **Alt:** The Stations page with its groups at the left and the page of the Cart-Pole station at the right.
> **Caption:** The groups (1), and for the chosen station what you can do (2), what it is (3) and where it is (4).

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

What you have installed and what you can get. Only one change runs at a time, but you can look around meanwhile.

> [!note] Picture: paperboat-launcher-packages
> **Shows:** the Packages page on Installed.
> **State:** Julix installed, which brings `julixplot`; `optimization` installed by hand and chosen, so that its app packages and examples show.
> **Labels:** 1 the tabs, 2 the plus that adds a package, 3 the packages, 4 the keys of the chosen one, 5 its app packages, 6 its examples, 7 the state of the index.
> **Crop:** the whole window.
> **Alt:** The Packages page with its tabs, the list and the page of a package.
> **Caption:** The plus (2) adds a package that isn't in an index, or makes one.

| Tab | What it lists |
| --- | --- |
| **Installed** | Your packages, grouped by how they came: **Installed by you**, **From your hubs**, **Comes with your apps** |
| **Available** | Every package in your indexes, with a search |
| **Updates** | Packages with a newer version, and **Update all** |
| **Waiting** | Parts of packages that wait for an app you don't have. The tab is there only while something waits |
| **Developer** | **Doctor**, which checks and repairs, the app packages that you added one by one, and the kinds your apps take |

| On a package's page | What it says or does |
| --- | --- |
| **Install**, **Update to …**, **Remove** | Changes it. A package that comes with an app has none of them |
| **App packages** | Its parts, and what each is for |
| **Examples** | **Open** shows one, read-only |
| **Package** | What it needs, its source, licence and publisher, whether it is signed, and which apps use it |

The line at the foot names the index and when it was read. **Update index** reads it again. The packages of a remote hub are shown, but can't be changed.

Tasks: [[guides/packages/install|Install a Paperboat package]], [[guides/packages/update-remove|Update and remove packages]], [[guides/packages/repair|Repair packages]].

## Install from Git or disk

Behind the plus at the end of the tabs, as **Install from…**. It takes a folder, a `.pbpkg` file, or the address of a Git repository such as `https://…/lab-tools.git@v1.0.0`.

Task: [[guides/packages/from-git-or-disk|Install a package from Git or disk]].

## Make a package

Behind the same plus. You choose files from a hub or a folder, and see under **It becomes** what they turn into. **Install it for me now** installs the package too.

Task: [[guides/packages/make|Make a package]].

## Runtimes

The languages at the left, each with its version and *ready* or *not downloaded*. Below them, **Where runtimes run** says whether Podman and Docker were found.

> [!note] Picture: paperboat-launcher-runtimes
> **Shows:** the Runtimes page on Image.
> **State:** the Julia runtime chosen, downloaded, one session running; the tab Image.
> **Labels:** 1 the runtimes, 2 the tabs, 3 the image, 4 the sandbox, 5 where runtimes run.
> **Crop:** the whole window.
> **Alt:** The Runtimes page with the list of runtimes and the image of Julia.
> **Caption:** What Paperboat knows about the image it runs Julia in.

| Tab | What it has |
| --- | --- |
| **Running** | Every running instance: who uses it, its state, processor and memory. **Interrupt** stops a computation, **Logs** shows its output |
| **Packages** | The packages of the language, with a switch between **Installed** and **Add packages** |
| **Image** | The exact image, its signature and limits, and under **Sandbox** what code in it can reach. **Remove unused** clears packages kept for folders that are gone |
| **Events** | What happened since the window was opened |

**Download** fetches a runtime before an app needs it, and **Download again** repairs one.

Tasks: [[guides/launcher/runtimes|Manage runtimes]], [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]].

## Hubs

The hubs you know, those on this computer above those on others. It opens from the middle of the bar, and in an app from the mark beside the name of its folder.

> [!note] Picture: paperboat-launcher-hubs
> **Shows:** the Hubs window with its parts numbered.
> **State:** the hub **Furuta Lab** with the files that the examples in [[workflows/index|Work across apps]] make, in use, on the tab Overview; a second hub **Tank Lab**; one remote hub `Furuta Lab (lab server)`.
> **Labels:** 1 the keys that make or add a hub, 2 the hubs, 3 the tabs, 4 Use this hub or Close hub, 5 Commands.
> **Crop:** the Hubs window.
> **Alt:** The Hubs window with local and remote hubs, and the overview of Furuta Lab.
> **Caption:** The Hubs window.

| Part | What it does |
| --- | --- |
| **New hub…**, **Add a hub folder…**, **Connect to remote hub…** | The three round keys above the list |
| **Use this hub** | Every app you open from the Launcher works in it. In an app's window, that window goes to the hub. A double-click on the row does the same |
| **Close hub** | Works without a hub again |
| **Overview** | Where the hub is, its size, how many notes, models and runs it has, and what changed last |
| **History** | Its versions. **Only this file or folder…** shortens the list, and **Restore…** brings one back |
| **Settings** | Its name and author, **Move…**, how long its trash keeps deleted files, what gets no versions, and **Remove from the list** |
| **Commands** | Shows the command behind each key, for the terminal |

Tasks: [[guides/hubs/create|Make a hub]], [[guides/hubs/open|Open and close a hub]], [[guides/hubs/history|Go back to an earlier version]], [[guides/hubs/settings|Change a hub's settings]].

## New hub

Asks for a name. The hub goes into `~/Documents/paperboat`.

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

In a remote hub, only commands that read something run.

Task: [[guides/launcher/console|Run a command in the Console]].

## Restart for an update

Asks when to restart for a new version of Paperboat that is installed already. It lists what the restart ends. **Restart now** does it at once, **When none run** waits until nothing computes, and **Cancel** leaves everything as it is.

Task: [[guides/install/update|Update Paperboat and the apps]].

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
