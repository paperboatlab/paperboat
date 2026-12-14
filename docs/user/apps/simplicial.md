# Simplicial

Simplicial is visual flow, station and block-diagram simulation: set a station up, wire its blocks on the Flow and watch it run. Its manual: [Simplicial's docs](https://paperboatlab.org/apps/simplicial/) (Getting started, User Manual, Stations, Technical Manual, Flow files, Tutorials). This page is the outline of its user-manual chapters: the window, the command search, the settings and the common tasks.

> [!note]
> Screenshot needed: `simplicial-window-light.webp` (and `-dark`): the whole window, its areas labelled.

## The window

Three pages: **Setup** (the station's scene, its objects and settings), **Flow** (the node graph of blocks and wires, with the block library: Add block, or `/` for quick add) and **Run** (the run dock, the replay bar, the Scope, the Board). The **Variables** card and the Console.

> [!note]
> TODO: each area in turn: what it shows and what you can do in it.

## Command search (Ctrl K)

The shared File menu and **Open example: \<name\>** ([Command search (Ctrl K)](../commands.md)), then Simplicial's own commands.

> [!note]
> TODO: Simplicial's commands, by menu, from `simplicial/web/src/menus.ts` (the User Manual's *Keyboard shortcuts* has the ones used most). Screenshot needed: `simplicial-command-palette-light.webp`.

## Settings

General and Shortcuts as in every app ([Settings](../settings.md)), then: **Simplicial** (Station, Runs, Canvas) and **Hub** while it works in a hub (from the User Manual's *Settings*).

> [!note]
> Screenshot needed: `simplicial-settings-light.webp`.

## Common tasks

Choose a station; add and wire blocks; bind a setting to a variable; run, pace and replay a run; install a toolkit ({menu}`Run > Toolkits…`, or the Launcher's Packages page; [When a package changes while an app is open](../tasks.md#when-a-package-changes-while-an-app-is-open)).

> [!note]
> TODO: each task step by step.
