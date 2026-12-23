# Interface

What every Paperboat app's window has in common: the bar, the Start page, the files, the trash, going from one app to another, and preview tabs. Each section says what is the same in Julix, Malachite, Articula and Simplicial, and links the app's own page for the rest.

> [!note]
> **On a Mac**, press {kbd}`⌘` where a key here says {kbd}`Ctrl`, and {kbd}`Option` where it says {kbd}`Alt`. One key keeps Control: {kbd}`` Ctrl ` ``, which shows the Console.

## The bar

The bar is the top of the window. From left to right it has:

- **The app**: its mark and its name.
- **The menus**: **File**, **Edit** and **View**, the app's own menu (**Kernel** in Julix, **Note** in Malachite, **Model** in Articula, **Run** in Simplicial), and **Help**. An item you can't use now stays in its menu, greyed, and says why.
- **The well**: the folder or the hub you work in. It shows only while one is open.
- **The app's keys**, such as **Board** in Julix, **New note** in Malachite, **Check** in Articula and the view modes in Simplicial.
- **The notifications**, and **the panels key**.
- **The window's keys**, in a Paperboat window: minimize, maximize and close. On a Mac the system's own are at the left instead; in a browser tab there are none.

In a Paperboat window the bar is also the title bar: drag an empty part of it to move the window, double-click one to maximize it.

**The menus from the keyboard.** {kbd}`←` {kbd}`→` go from one menu to the next, {kbd}`↓` or {kbd}`Enter` opens one, {kbd}`↑` {kbd}`↓` choose in it and {kbd}`Esc` closes it.

**The well.** Its picture at the left shows the files ({kbd}`Ctrl Shift E`); its name opens a menu:

- in a folder: **Open folder…** ({kbd}`Ctrl Shift O`), the folders and hubs you opened lately, **Connect to a hub…** (when you have hubs) and **Close folder**;
- in a hub: your other hubs, to switch to one, **New hub…** and **Close hub**; outside Malachite, also **Open in Malachite** and **Use a local folder instead…**. Simplicial doesn't make hubs: its **New hub…** says to make one in Malachite. A hub whose folder can't be found is greyed. See [Hubs](../concepts/hubs.md).

In a Paperboat window the menu also has **Reveal in file manager**. While a folder opens, the well says so.

**The notifications.** The bell lists what the app told you, newest first, with the actions each one had; **Clear** empties the list. A dot on the bell says there is one you haven't seen, and a red dot that something failed.

**The panels key.** It shows a small picture of each panel with its name and its keys. Click one to show or hide that panel; the list stays open, so you can arrange several. A panel's own head also has a key that hides it. In Malachite the panels key is on the Notes page only.

**The runtimes key**, in Julix, Malachite and Articula: how many sessions run, or `!` when one failed. It lists them, with the keys to interrupt, restart, stop or start one where the app has them.

**In a narrow window** the keys shrink to their pictures, and the menus fold into one **Menu** key, which {kbd}`Alt` alone or {kbd}`F10` opens. Point at a key to read its name.

The rest is the app's: [Julix](pb:julix/reference/interface#the-bar), [Malachite](pb:malachite/getting-started), [Articula](pb:articula/reference/interface#the-window), [Simplicial](pb:simplicial/reference/interface).

> [!note] Picture: paperboat-interface-bar
> **Shows:** the bar of an app with its parts numbered.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make open in Julix, after a run, one session.
> **Labels:** 1 the app, 2 its menus, 3 the folder or hub, 4 the app's own keys, 5 the runtimes, 6 the notifications, 7 the panels, 8 the window's keys.
> **Crop:** the bar over its whole width.
> **Alt:** The bar of Julix.
> **Caption:** The bar of an app's window.

> [!note] Picture: paperboat-interface-panels
> **Shows:** the list of the panels key.
> **State:** as above; the panels key pressed.
> **Crop:** the right end of the bar with the open list.
> **Alt:** A list of the panels of Julix, each with a small picture, its name and its key.
> **Caption:** Click a panel in the list to show or hide it.

## Start

What the window shows with no folder or hub open: what you can open at the left, what you opened lately at the right.

At the left:

- **Open folder…** ({kbd}`Ctrl Shift O`) and **Open file…** ({kbd}`Ctrl O`). In a Paperboat window they open the system's dialogs; in a browser tab you type the path.
- **New script**, **New note**, **New model** or **New flow** ({kbd}`Ctrl N`), by the app.
- **Connect to a hub…**, when you have hubs.

At the right, the folders, the hubs and the files you opened, newest first. The folders and hubs are those you opened in any app; the files are this app's own. An entry that can't be opened says why on its row.

A file you open from here brings what holds it: its hub when it is in one, else its folder. {menu}`File > Close folder` (or **Close hub**) brings you back to Start.

What differs:

- **Malachite works in hubs**, so its Start has **Open a hub…** and **New hub…**, and lists hubs and notes. A plain folder you open there can be made a hub: your files stay as they are. See [Start in Malachite](pb:malachite/getting-started).
- **Dropping on the page** works in Julix, for a folder or a script ([Start in Julix](pb:julix/reference/interface#start)), and in Articula, for a `.mo` file.

## Files

The files of the folder or the hub, as a tree, in a panel at the left of Julix, Malachite and Articula. {kbd}`Ctrl B` hides and shows it; {kbd}`Ctrl Shift E` shows it and puts the keyboard in it. Simplicial has a card instead (below).

**The head** has the number of files and these keys:

- **New script** in Julix, **New note** in Malachite, **New class…** in Articula;
- **New folder** in Julix and Malachite, **New package…** in Articula;
- **⋯**, the menu that holds the rest: **Collapse all**, which closes every folder, and what the app adds. In Julix and Articula that is **Undo**, **Redo** and **Trash (n)…**; in Malachite, **All files**, the **Order** of the files and **Trash**;
- the key that hides the panel.

**Opening.** A click on a folder opens or closes it. A click on a file opens it in a [preview tab](#preview-tabs), and a double click keeps it open. A file that belongs to another app shows as a preview, or opens in its app ([Switch app](#switch-app)). The folders you leave open are open again next time.

**With the keyboard**, while the tree has the focus:

| Key | What it does |
| --- | --- |
| {kbd}`↑` {kbd}`↓` | The row above, the row below |
| {kbd}`→` | Opens the folder |
| {kbd}`←` | Closes the folder, then goes up to the one that holds it |
| {kbd}`Backspace` | Goes up to the folder that holds the row; it never deletes |
| {kbd}`Enter` | Opens the file |
| {kbd}`F2` | Renames |
| {kbd}`Del` | Moves to the trash |
| {kbd}`Ctrl Z`, {kbd}`Ctrl Shift Z` | Undoes the last step on the files, does it again |

**The row's menu** (right click) has what you can do with that file or folder: in all three panels **Open**, **Rename…**, **Copy path** and, last, **Move to trash**. **Make a package from these…** makes a Paperboat package of files an app can put in one. The app adds its own, such as **Run** in Julix, **Copy link** in Malachite and **Check all** in Articula.

**Moving.** Drag a row onto a folder to move it there. In Julix and Malachite, a folder that holds more than 100 files asks first.

**Choosing several**, in Julix, Articula and Simplicial, for **Make a package from these…**: {kbd}`Ctrl` click or {kbd}`Space` adds a file or takes it away, {kbd}`Shift` click takes all the files up to it; {kbd}`Shift ↑`, {kbd}`Shift ↓` and {kbd}`Ctrl A` do the same from the keyboard, and {kbd}`Esc` lets them go.

**Undo.** What you do to the files can be taken back, up to the last 50 steps, with {kbd}`Ctrl Z` in the tree or **Undo** in the notification that follows each step. In Julix and Malachite the steps are new, rename, move and to the trash, Julix's **Duplicate** and, in Malachite, setting a folder's icon; in Articula, renaming or moving a class, and to the trash. Undo looks at the disk first: when something is in the way it says what, and changes nothing. In the editor, {kbd}`Ctrl Z` is the editor's own undo. Opening another folder or hub starts the steps afresh.

**In an example**, which is read-only, the tree opens files and copies paths, and changes nothing.

**In Simplicial**, {kbd}`Ctrl Shift E` (or the well's picture) opens the files in a card over the canvas, and choosing a file or {kbd}`Esc` closes it. There you open files and make a package from several; **⋯** has **Collapse all**. You create, rename, move and delete files in another app or in your file manager.

Each app's own: [Julix](pb:julix/reference/interface#files), [Malachite](pb:malachite/getting-started), [Articula](pb:articula/reference/interface#files), [Simplicial](pb:simplicial/reference/interface#open-from-the-hub).

> [!note] Picture: paperboat-interface-files
> **Shows:** the Files panel with its parts numbered.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make open in Julix; `arm-motor` unfolded, `design.jl` open and chosen.
> **Labels:** 1 the keys that make a file or a folder, 2 the menu with undo and the trash, 3 a folder, 4 the open file.
> **Crop:** the Files panel.
> **Alt:** The Files panel with a head and a tree of folders and files.
> **Caption:** The Files panel.

## Trash

Where **Move to trash** puts a file or a folder, so that you can have it back. Nothing is asked when you move something there, because undo or the trash brings it back.

Open it from {menu}`Files > ⋯ > Trash (n)…`. It lists what is in it, newest first, with where each thing was, when it went and which app moved it.

- **Restore** puts it back where it was, and makes its folder again if that is gone. If another file has the name now, it comes back as *name (restored)*.
- **Delete forever** removes one thing, and **Empty trash…** everything. Both ask first: there is no way back from them.

How long things stay depends on what is open:

- **In a folder**, each app has its own trash and keeps things 30 days: Julix in `.julix/trash/`, Articula in `.articula/trash/`.
- **In a hub**, the apps share one trash, `.paperboat/trash/`, so Malachite shows what you moved there from Julix. It keeps things as long as the hub is set to: 90 days, a year, or until you empty it ([the hub's settings](pb:malachite/reference/hub-settings)).

What is older goes when the folder or the hub opens. An example has no trash.

Malachite shows the trash in the Files panel itself, where **Back to the hub** returns to the files ([the trash in Malachite](pb:malachite/reference/interface#trash-panel)); Julix and Articula open a dialog ([the trash in Julix](pb:julix/reference/interface#trash)). Simplicial moves nothing to the trash and has no list of it.

## Switch app

{menu}`View > Switch app…` ({kbd}`Alt A`, also in the command search) takes you from one app to another in the same folder or hub. It needs one open. It lists:

- **Running**: the other apps that run on this folder or hub, each with its last file;
- **Recent**: the last files opened here, in any app.

Choose an app to go to it, or a file to open it in the app it belongs to.

**Another app's file.** A click on a file that belongs to another app shows it in a preview, with **Open in** that app above it. Some apps allow edits in a text preview; others are read-only. When the app cannot open it, the preview says why. A `.pbr` file opens in the app that wrote it.

Three settings in {menu}`Settings > General` change this, for every app at once ([Settings](settings.md#other-apps)):

- **When you click another app's file**: **Preview first** or **Straight to the app**;
- **Where the other app opens**: **In this window** (the window turns into the other app) or **In a new window**;
- **Keep the previous app running**: minutes the app you left keeps running.

After a window has turned into another app, {kbd}`Alt ←` or the mouse's back button returns to the app you came from. What you have not saved is settled before the window changes.

## Preview tabs

A preview tab shows a file you only look at. Its name is in italic, and there is one at a time: the next file you look at takes its place, so looking through ten files doesn't leave ten tabs. Julix, Malachite and Articula have them; Simplicial has no file tabs.

A file opens in the preview tab when you click it in [Files](#files), choose it in the command search or follow a link to it. It becomes an ordinary tab when you:

- change it, or run it;
- double-click its tab, or the file in the tree;
- choose **Keep open** or **Pin** in the tab's menu (right click).

A file you make or open with {menu}`File > Open file…` is kept from the start. A preview tab never holds a change you haven't saved, so nothing is lost when another file takes its place.

The tab's menu also closes tabs (**Close**, **Close others**, **Close to the right**, **Close saved**, **Close all**) and shows the file in the tree (**Reveal in Files**). A pinned tab stays first in the row, and only its own **Close** closes it.

To open every file in a tab of its own, turn off {menu}`Settings > Editor > Preview tabs`; it applies to the three apps. Julix and Malachite keep at most 12 tabs, and close the leftmost one that is saved and not pinned to make room; Articula has no limit.

Each app's own: [Julix](pb:julix/reference/interface#script), [Malachite](pb:malachite/reference/interface#note), [Articula](pb:articula/reference/interface#files).

> [!note] Picture: paperboat-interface-preview-tab
> **Shows:** a preview tab beside an ordinary one.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make open in Julix; `design.jl` open and kept, `ArmMotor.mo` or another script clicked once, so that its tab is in italic.
> **Crop:** the row of tabs with the first lines of the file.
> **Alt:** Two tabs, the second in italic.
> **Caption:** The tab in italic is the preview. The next file you click takes its place.

## See also

- [Organise your work](../guides/organise/index.md)
- [Shortcuts](shortcuts.md)
- [Settings](settings.md)
