# Commands for hubs

Make, find, move and share hubs, and go back in their history. A hub is named by its name in quotes, such as `"Furuta Lab"`, by its folder, or by its `id`. If two hubs have the same name, use the folder.

## hub list

Lists the hubs on this computer. `paperboat hubs` does the same.

```sh
paperboat hub list
```

```text
HUB          WHERE                                      STATE
Furuta Lab   Local · ~/Documents/paperboat/Furuta Lab   on this computer
```

**STATE** also says when a folder can't be found, and when a cloud folder left conflict copies.

## hub new

Makes a hub.

```sh
paperboat hub new <name> [--in <folder>]
```

```text
$ paperboat hub new "Tank study"
made Tank study in ~/Documents/paperboat/Tank study · paperboat app open malachite …
```

With `--in`, that folder itself becomes the hub, and the files in it stay. What the apps had in their own trash for this folder goes into the hub's trash. Your home folder can't be a hub, and neither can a whole disk.

## hub add

Puts a hub on the list that is on this computer already, for example one that you copied from another.

```sh
paperboat hub add <folder>
```

```text
$ paperboat hub add ~/copied/tank-course
added Tank course (~/copied/tank-course)
$ paperboat hub add ~/plain
paperboat: ~/plain is not a hub · paperboat hub new <name> --in ~/plain makes it one
```

## hub show

Shows what is in a hub.

```sh
paperboat hub show <hub> [--limit <n>]
```

```text
$ paperboat hub show "Furuta Lab"
Furuta Lab   Local · ~/Documents/paperboat/Furuta Lab
holds       1 notes · 2 runs · 4 models · 10 files · 1.1 MiB
made        2026-12-23 by Mei · hub format 3
trust       yours: its own packages install when it opens
```

For a hub that you have from somebody else, the line **trust** ends with the command that trusts it.

`--limit` says how many of the latest changes to list.

## hub history

Lists the versions of a hub, or of one file or folder in it.

```sh
paperboat hub history <hub> [<path>]
```

```text
$ paperboat hub history "Tank study" levels.md
VERSION        WHEN               WHO   WHAT
1736df4f0ff9   2026-12-23 22:42   Mei   Restored from 2026-12-23 22:41
e2c047d91a7f   2026-12-23 22:42   Mei   Edited
c67c4acaef68   2026-12-23 22:41   Mei   Added
```

## hub restore

Brings a hub, a folder or a file back to an earlier version. What you had before stays in the history.

```sh
paperboat hub restore <hub> <version> [<path>]
```

```text
$ paperboat hub restore "Tank study" c67c4acaef68 levels.md
restored levels.md from c67c4acaef68; the version before is kept
```

A sealed note stays as it is, and the answer names it.

## hub config

Shows the settings of a hub, or changes one.

```sh
paperboat hub config <hub> [<key> [<value>]]
```

```text
$ paperboat hub config "Furuta Lab"
KEY      VALUE
author   Mei
keep     always
ignore   .paperboat/out/ out/ *.tmp
$ paperboat hub config "Furuta Lab" keep 1y
keep   always → 1y
```

| Key | What it is |
| --- | --- |
| `author` | The name written on new notes, runs and versions |
| `keep` | How long the hub's trash keeps files: `90d`, `1y` or `always` |
| `ignore` | What gets no versions, as patterns with spaces between them |

With a key and no value, the command prints that one setting.

## hub rename

Changes the name that the apps show. The folder keeps its name.

```sh
paperboat hub rename <hub> <name>
```

```text
$ paperboat hub rename "Tank study" "Tank course"
Tank study → Tank course (the folder keeps its name)
```

## hub move

Moves the folder of a hub. If you moved it yourself, tells Paperboat where it is now.

```sh
paperboat hub move <hub> <folder>
```

`<folder>` is the hub's own folder at the new place, not the one around it. For a move it mustn't be there yet, or must be empty.

```text
$ paperboat hub move "Tank course" ~/teaching/tank-course
moved Tank course: ~/Documents/paperboat/Tank study → ~/teaching/tank-course
```

Close the hub in the apps first. The lists of recent folders follow the move, and so does your trust in the hub.

If you moved the folder yourself, name the hub and the folder where it is now. Its own packages then ask before they install, until you trust the hub again:

```text
$ paperboat hub move "Tank course" ~/lectures/tank-course
Tank course is at ~/lectures/tank-course now
It isn't trusted in its new folder yet · paperboat hub trust h_… trusts it
```

## hub remove

Takes a hub off the list. Its files stay.

```sh
paperboat hub remove <hub> [--dry-run] [--yes]
```

If the hub brought packages that nothing else needs, you are asked whether they should go too. `--yes` answers yes, and `--dry-run` only says which they are.

```text
$ paperboat hub remove "Tank course"
Tank course is off the list; its files stay in ~/teaching/tank-course
```

## hub trust, hub untrust

A hub that came from somebody else asks before it installs packages of its own. `hub trust` lets it do so without asking. Web pages in the hub, such as a plot saved as HTML, may then also read the hub's files. `hub untrust` takes both back. Your own hubs are trusted from the start.

```sh
paperboat hub trust <hub>
paperboat hub untrust <hub>
```

```text
$ paperboat hub trust "Tank course"
trusted Tank course (~/copied/tank-course): its own packages install when it opens, …
$ paperboat hub untrust "Tank course"
Tank course (~/copied/tank-course) isn't trusted now: its own packages ask before …
```

In Malachite's window the same is the switch **Trust this hub**: [Manage a hub's packages](pb:malachite/guides/organise/manage-hub-packages).

## hub site

Writes a hub as a website, a folder of pages that any web server can show. Malachite brings this command, and its guide has all options: [Site export](pb:malachite/reference/site-export).

```sh
paperboat hub site <hub> <folder>
```

## share

Shares a hub: others open it in their browsers, with one code for all apps.

```sh
paperboat share <hub folder> [--run-code]
```

| Option | What it does |
| --- | --- |
| `--run-code` | Lets the others run Julia and Modelica on your computer, with your rights. Use it only with people you trust |

It goes on until you press {kbd}`Ctrl C`. A hub can be shared only once at a time. [[guides/hubs/share|Share a hub]] shows how others reach it, and what they may do.

## See also

- **Topics:** [[guides/hubs/index|Work with hubs]]
- **Concepts:** [[concepts/hubs|Hubs]]
- **Reference:** [[reference/formats#hub-toml|The file hub.toml]], [[reference/commands|All commands]]
