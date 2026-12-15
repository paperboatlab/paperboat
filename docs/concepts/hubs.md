# Hubs

A hub is a folder that Malachite, Julix, Articula and Simplicial share: your notes, scripts, models and flows for one project, in one place. What makes it a hub is a folder named `.malachite` inside, where Paperboat keeps the hub's settings, its history and its trash. Everything else stays as you put it: plain files, in the folders you like, that any other program can open.

Make one hub for each project. The files of a project then find each other: a note can link a script or a model and show what it gives, and every app opens the same folder.

## What it adds to a folder

- **One place for every app.** The bar of each app names the hub, and its menu switches to another ([The bar](../reference/interface.md#the-bar)). Each app keeps its own choice: switching in one leaves the others where they are.
- **Notes.** Malachite's notes link, show and run the files of the hub ([Notes](pb:malachite/notes)).
- **History.** Malachite keeps versions of the hub's files, so you can look at an earlier one and bring it back ([History](pb:malachite/history)).
- **One trash.** What you move to the trash in Julix or Articula is in the same list as Malachite's ([Trash](../reference/interface.md#trash)).
- **Packages.** A package you make from your files can live in the hub and travel with it ([A hub's packages](pb:malachite/hubs#a-hub-s-packages)).

Julix, Articula and Simplicial don't need a hub: they open any folder. Malachite works in hubs only.

## Making one and opening it

Hubs come with Malachite: without it the other apps don't offer them. Make one in Malachite with **New hub…**, on its Start page, in the bar's menu while a hub is open, or in the list that {menu}`File > Open a hub…` opens. Or open a folder you already have there and make it a hub; your files stay where they are. The Launcher makes them too ([Hubs in the Launcher](../user/launcher.md#hubs)), and so does `paperboat hub new` in a terminal.

In Julix, Articula and Simplicial, {menu}`File > Connect to a hub…` lists the hubs on this computer. Opening a file that is inside a hub opens its hub.

Paperboat knows a hub by the `id` in its settings and not by its place, so you can rename or move the folder. If the apps can't find it afterwards, `paperboat hub move` with the hub's name and its folder says where it is now ([The hubs on this machine](pb:malachite/hubs#the-hubs-on-this-machine)).

## The .malachite folder

The apps hide `.malachite` from their file trees. It holds the hub's settings (`hub.toml`: its name, its author, how long its trash keeps things, and what it leaves out of the history), its `history/` and its `trash/`. Change the settings in Malachite, in {menu}`Settings > Hub`, and not in the file ([The hub's settings](pb:malachite/hubs#the-hub-s-settings)).

Paperboat doesn't sync a hub. To have one on several computers, keep it in a folder that another program syncs ([Cloud hubs](pb:malachite/hubs#cloud-hubs)).
