# Hubs

A hub is a folder that the apps share: your notes, scripts, models and flows for one project. What makes it a hub is a `.paperboat` folder inside, with the hub's settings, history and trash. Everything else is plain files, in the folders you like, that any program can open.

## Why it works this way

A project's files then find each other. A note can link a script or a model and show what it gives, every app opens the same folder, and history and trash are kept once for all of them.

## What it means in practice

- Make one hub for each project.
- Malachite records the history. While it has the hub open it saves a version when you press {kbd}`Ctrl S` or switch to another note, once the files have been still for two minutes, and when it closes the hub. The other apps record no versions: what they changed goes into Malachite's next one.
- The bar of each app names its hub. Each app keeps its own choice.
- Hubs come with Malachite. Julix, Articula and Simplicial connect to a hub only when Malachite is installed; without it they work in plain folders. Malachite works in hubs only.
- Paperboat knows a hub by the `id` in its settings, not by its place, so you can move or rename the folder.
- The apps hide `.paperboat` from their file trees. Change its settings in the apps, not in the files.
- Paperboat does not sync a hub. To have it on several computers, keep it in a folder another program syncs.

## See also

- [Work with hubs](../guides/hubs/index.md)
- [hub.toml](../reference/formats.md#hub-toml)
