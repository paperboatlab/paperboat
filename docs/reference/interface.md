# Interface

What the windows of Simplicial, Articula, Julix and Malachite have in common: the bar at the top, the page an app starts on, the files, the trash, the search, and the way from one app to another. What an app has of its own is in its guide.

On a Mac, press {kbd}`⌘` where this page says {kbd}`Ctrl`, and {kbd}`Option` for {kbd}`Alt`. The one exception is {kbd}`` Ctrl ` ``, which shows the Console.

## The bar

![The bar of Julix: its name, the menus, the hub Furuta Lab, and the keys for runtimes, notifications, the Board and the panels.](../shots/paperboat-interface-bar-light.webp)

*The bar of Julix (1) in a browser tab, with the hub Furuta Lab open.*

| Part | What it does |
| --- | --- |
| **Menus** (2) | **File**, **Edit**, **View**, a menu of the app's own, and **Help**. An item that you can't use now is grey and says why |
| **Folder or hub**, the mark (3) | For a folder, a menu: **Open folder…**, **Open recent**, **Connect to a hub…**, **Reveal in file manager** and **Close folder**. For a hub, the window [[reference/launcher#hubs\|Hubs]] |
| **Folder or hub**, the name | Shows the files, as {kbd}`Ctrl Shift E` does |
| **Runtimes** (4) | In Julix, Malachite and Articula: what runs for this window, with keys to interrupt or restart it |
| **Notifications** (5) | What happened, the newest first, with the keys each message had. A red dot means that something failed |
| The app's own keys (6) | **Board** in Julix, **New note** in Malachite, **Check** in Articula, the three views in Simplicial |
| **Panels** (7) | Shows and hides the panels of the app |
| **Window keys** | Minimise, maximise and close. A browser tab has none |

In a shared hub, the bar also has a disc for each person who is in it. A click lists them with the file that each has open, and says since when somebody is disconnected. A guest in a browser finds **Sign out** in the window of the hub, behind the mark (3).

An empty part of the bar moves the window when you drag it, and a double-click there maximises it.

![A list of the panels of Julix, each with a small picture, its name and its key.](../shots/paperboat-interface-panels-light.webp)

*Click a panel in the list to show or hide it.*

{kbd}`Ctrl Shift F` is the *focus mode*: it hides all panels, so that only your work is left, and brings them back.

In a narrow window the keys lose their words, and the menus fold into one **Menu** key. {kbd}`F10`, or {kbd}`Alt` alone, opens it. From there, {kbd}`←` {kbd}`→` go from menu to menu and {kbd}`↓` into one.

## Start

What the window shows while nothing is open.

![The Start page of Julix: what you can open at the left, recent folders, hubs and scripts at the right.](../shots/paperboat-open-work-start-light.webp)

*Every app opens on this page.*

| At the left | What you get |
| --- | --- |
| **Open folder…** {kbd}`Ctrl Shift O` | A folder with everything in it |
| **Open file…** {kbd}`Ctrl O` | A file, and the folder or hub it lies in |
| **New script**, **New note**, **New model**, **New flow** {kbd}`Ctrl N` | An empty file, by the app |
| **Connect to a hub…** | One of your hubs. In Malachite it is **Open a hub…**, beside **New hub…** |

At the right are the folders and hubs you had open in any app, and the files you had open in this one, the newest first. One that can't be opened says why.

In Julix you can also drop a folder or a script on the page, and in Articula a `.mo` file.

Task: [[guides/organise/open-work|Open your work]].

## Files

The folder or hub as a tree, at the left of the window. {kbd}`Ctrl B` shows and hides the panel. In Simplicial, {kbd}`Ctrl Shift E` shows the same tree in a card over the diagram. There you can open files, make a package of them and move them to the trash, but not make, rename or move any. Files and folders that you drag from your computer onto a folder of the tree are [[guides/organise/files#add-files-from-your-computer|copied there]].

| At the top of the panel | What it has |
| --- | --- |
| New file | **New script**, **New note** or **New class…** |
| New folder | In Articula, **New package…** |
| **⋮** | **Collapse all**, **Undo**, **Redo** and [**Trash**](#trash), and what the app adds |

![The tree of files in Julix with the menu of one file, and a notification that says where a file went.](../shots/paperboat-files-tree-light.webp)

*Right-click a row for what you can do with it. The notification takes the last step back.*

| In the menu of a row | What it does |
| --- | --- |
| **Open** | Also {kbd}`Enter`, or a click |
| **Open in …** | For another app's file, that app |
| **Rename…** | {kbd}`F2` |
| **Copy path** | Its whole path, for a terminal |
| **Make a package from these…** | For the files you chose. [[guides/packages/make\|Make a package]] |
| **Move to trash** | {kbd}`Del` |

The app adds its own, such as **Run** in Julix or **Check all** in Articula. On a folder there are **New … here** items instead. In an example, which can't be changed, only **Open** and **Copy path** are left.

| Key in the tree | What it does |
| --- | --- |
| {kbd}`↑` {kbd}`↓` | Go to the row above or below. With {kbd}`Shift`, choose them too |
| {kbd}`→` {kbd}`←` | Open a folder, close it. In a closed one, {kbd}`←` goes to the folder around it |
| {kbd}`Space`, {kbd}`Ctrl` click | Choose the row too, or let it go |
| {kbd}`Ctrl A`, {kbd}`Esc` | Choose all, choose none |
| {kbd}`Ctrl Z`, {kbd}`Ctrl Shift Z` | Take back the last step, do it again, up to 50 steps |

Undo knows new files, renames, moves, copies and what went to the trash. It looks at the disk first. If something is in the way, it says what and changes nothing.

Task: [[guides/organise/files|Manage files]].

## Trash

What was deleted in **Files**, the newest first, each with the folder it was in, the time, and the app that deleted it. It opens from the menu **⋮** of **Files**.

| Key | What it does |
| --- | --- |
| **Restore** | Puts it back where it was, or beside a newer file of that name as *name (restored)* |
| **Delete forever** | Deletes this one, after a question |
| **Empty trash…** | Deletes all, after a question |

![The Trash dialog with two files, where each was, and the keys Restore and Delete forever.](../shots/paperboat-trash-dialog-light.webp)

*Each row says where the file was, when it went and which app moved it.*

A folder keeps what you delete for 30 days, for each app in a trash of its own: `.simplicial/trash`, `.julix/trash` or `.articula/trash`. A hub has one trash for all apps, `.paperboat/trash`, and keeps it as long as its setting **Keep in Trash** says.

Task: [[guides/organise/trash|Get back what you deleted]].

## Search

{kbd}`Ctrl K` opens one search for everything the app can do: its commands, the files, the examples, and in Simplicial the blocks. You type what you want in your own words. *remove* also finds **Delete**, and a typo is forgiven.

| Part | What it does |
| --- | --- |
| The headings | What kind of thing the rows below are. {kbd}`Tab` shows only those under the heading of the chosen row, and once more shows all |
| The line below the list | What the chosen row does, or why it can't be used now |
| The line at the foot | What {kbd}`Enter` does with it: *run*, *open*, *add*, *install and open* |

Before you type, the list offers **First steps**, and later what you used **Lately**.

## Switch app

{kbd}`Alt A` lists the other apps that run on this folder or hub, and the last files opened in it. An app comes to this window. A file opens in the app it belongs to.

A click on another app's file in **Files** shows it here first, with **Open in …** above it. A setting makes the click go straight to the other app: [[reference/settings#other-apps|Other apps]]. {kbd}`Alt ←` leads back.

![The Switch app dialog with three running apps and the last files opened.](../shots/paperboat-switch-app-list-light.webp)

*Choose a running app, or a file, which opens in the app it belongs to.*

Task: [[guides/organise/switch-app|Switch to another app]].

## Preview tabs

A file that you only look at opens in a preview tab, with its name in italics. There is one such tab, and the next file you look at takes its place. Julix, Malachite and Articula have them. Simplicial has no tabs for files.

![Two tabs, the second in italic.](../shots/paperboat-interface-preview-tab-light.webp)

*The tab in italic is the preview. The next file you click takes its place.*

The tab becomes an ordinary one when you change the file, run it, double-click it, or choose **Keep open** or **Pin** in the tab's menu. Nothing unsaved can get lost, because a preview tab never holds a change.

The menu of a tab also has **Close**, **Close others**, **Close to the right**, **Close saved**, **Close all** and **Reveal in Files**. A pinned tab stays first in the row, and only its own **Close** closes it.

{menu}`Settings > Editor > Preview tabs` turns them off, and every file gets a tab of its own.

## What each app adds

| App | Its interface |
| --- | --- |
| Julix | [The script, the REPL, the Workspace, figures and the Board](pb:julix/reference/interface) |
| Malachite | [The note, the rail, links and the graph](pb:malachite/reference/interface) |
| Articula | [The diagram, the plots and the variables](pb:articula/reference/interface) |
| Simplicial | [The station, the flow and the Board](pb:simplicial/reference/interface) |

## See also

- **Topics:** [[guides/organise/index|Organise your work]]
- **Reference:** [[reference/shortcuts|Keyboard shortcuts]], [[reference/settings|Settings]], [[reference/launcher|The Launcher]]
