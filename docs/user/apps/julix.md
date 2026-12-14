# Julix

Julix is a Julia workbench: scripts, a console, the session's variables and the figures your code draws. Its manual: [Julix's docs](https://paperboatlab.org/apps/julix/) (Getting started, Workbench, Figures, The Julia session). This page is the outline of its user-manual chapters: the window, the command search, the settings and the common tasks.

> [!note]
> Screenshot needed: `julix-window-light.webp` (and `-dark`): the whole window, its areas labelled.

## The window

**Files**, the **Editor**, the **Console**, **Variables** and the **Figure** panel ({kbd}`Ctrl Alt F`); the debug dock ({kbd}`F5`, {kbd}`F9`, {kbd}`F10`, {kbd}`F11`).

> [!note]
> TODO: each area in turn: what it shows and what you can do in it.

## Command search (Ctrl K)

The shared File menu and **Open example: \<name\>** ([Command search (Ctrl K)](../commands.md)), then Julix's own commands.

> [!note]
> TODO: Julix's commands, by menu, from `julix/client/App.tsx` (its manual's *Workbench › Keyboard shortcuts*). Screenshot needed: `julix-command-palette-light.webp`.

## Settings

General and Shortcuts as in every app ([Settings](../settings.md)), then: see its manual's *Workbench › Settings*.

> [!note]
> Screenshot needed: `julix-settings-light.webp`.

## Common tasks

Run a script, a cell ({kbd}`Ctrl Enter`) or a line ({kbd}`Shift Enter`); debug with a breakpoint; look at a figure; add a package (yours, in every folder: [Add a package](../tasks.md#add-a-package)).

A script writes into the folder you opened: `save("figure.svg", fig)` lands beside it, also when the session runs in a container (from Paperboat 0.5.0 and Julix 0.3.0). An example stays read-only; copy it to change it. Julix 0.3.0's Figure panel has a **Save** key that saves the figure as SVG or PNG. JulixPlot is added from its repository: `paperboat package add julia https://github.com/paperboatlab/JulixPlot.jl@v0.2.0`, or by name, with its example: `paperboat package install julixplot`.

> [!note]
> TODO: each task step by step.
