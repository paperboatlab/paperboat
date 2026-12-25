# Work with hubs

Keep the files of a project together with their history, and share them.

A hub is an ordinary folder that Paperboat knows by name. It holds whatever the project needs: notes, scripts, models, flows, measurements. Two things set it apart from other folders. Every app can open it, so the script you save in Julix is there in Malachite and Simplicial. And it keeps its history: while Malachite has the hub open, it records versions of the files, and you can bring back one file or everything as it was.

Make one hub for each project or course. Nothing is locked in: the files stay plain files, and you can copy, back up or open them with any program. Hubs come with [Malachite](pb:malachite/index), so install it first.

> [!note] Picture: paperboat-hubs-overview
> **Shows:** the Hubs window with the overview of a hub.
> **State:** two local hubs in the list, **Furuta Lab** and **Tank Lab**, Furuta Lab chosen and in use; its Overview tab with the folder, the chart of file types and the recent changes; at least five versions, made by Mei.
> **Crop:** the Hubs window.
> **Alt:** The Hubs window with two hubs at the left and the overview of Furuta Lab at the right.
> **Caption:** The overview of a hub: where it is, what it holds and what changed last.

## Topics

### Make and open a hub

```toctree hidden
[[guides/hubs/create]]
[[guides/hubs/open]]
```

- [[guides/hubs/create|Make a hub]]: start with an empty one, or turn a folder you have into one
- [[guides/hubs/open|Open and close a hub]]: work in a hub with all your apps, or in one window only

### Look after a hub

```toctree hidden
[[guides/hubs/history]]
[[guides/hubs/settings]]
[[guides/hubs/organise]]
```

- [[guides/hubs/history|Go back to an earlier version]]: bring back one file, a folder or the whole hub as it was
- [[guides/hubs/settings|Change a hub's settings]]: set the author, how long deleted files are kept, and what the history leaves out
- [[guides/hubs/organise|Rename, move or remove a hub]]: change its name or its place without breaking anything in it, and use it on several computers

### Work together

```toctree hidden
[[guides/hubs/share]]
[[guides/hubs/connect-remote]]
```

- [[guides/hubs/share|Share a hub]]: let other people work in it from their browser
- [[guides/hubs/connect-remote|Connect to a remote hub]]: work in a hub that somebody else shares, as if its files were here

## Commands

| Command | Description |
| --- | --- |
| [[reference/commands/hubs#hub-new\|paperboat hub new]] | Make a hub |
| [[reference/commands/hubs#hub-list\|paperboat hub list]] | List the hubs you have |
| [[reference/commands/hubs#hub-history\|paperboat hub history]] | List the versions of a hub or of one file |
| [[reference/commands/hubs#hub-restore\|paperboat hub restore]] | Go back to a version |
| [[reference/commands/hubs#share\|paperboat share]] | Share a hub |

## Related information

- [[concepts/hubs|Hubs]]: what a hub is, and how its history works
- [[tutorials/hub-with-history|Make a hub and go back in its history]]: a tutorial
- [[reference/formats|File formats]]: the files Paperboat keeps in a hub
