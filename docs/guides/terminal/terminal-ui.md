# Use the terminal interface

Use the terminal interface to work by keyboard with the same commands, with completion and a status line.

> [!note] Picture: paperboat-terminal-ui-packages
> **Shows:** the full-screen Packages view.
> **State:** a terminal of 100 columns; `/packages` run, the tab Installed, `julixplot` chosen.
> **Crop:** the terminal window.
> **Alt:** The Packages view in a terminal, with tabs, a list and the detail of one package.
> **Caption:** The line at the foot shows the keys that work on the chosen package.

## Before you start

It needs Node.js 22.18 or newer on your `PATH`. With no `node` there, `paperboat` prints its commands instead.

## Steps

1. Run `paperboat` with no arguments.
2. Type `/` and a command, for example `/app list`. It completes the words.
3. Type `/packages` for the full-screen Packages view.
4. Type `/quit` to leave.

## What you see when it worked

A transcript of what ran. While `paperboatd` runs, a package change made elsewhere prints a line in it.

## Variations

The Packages view has the tabs **Installed**, **Available**, **Updates**, **Waiting** and **Developer**. The line at the foot shows the keys the chosen package takes:

| Key | What it does |
| --- | --- |
| {kbd}`↑` {kbd}`↓` | Choose |
| {kbd}`Tab`, {kbd}`Shift Tab` | Next tab, previous tab |
| {kbd}`/` | Go to **Available** and search the indexes; {kbd}`Enter` ends, {kbd}`Esc` clears |
| {kbd}`i` | Install |
| {kbd}`u`, {kbd}`r` | Update (when there is one), remove. Not for a package that comes with an app |
| {kbd}`o` | Open its first example, installing the package first if needed |
| {kbd}`c` | Copy an installed package's first example into the current folder |
| {kbd}`f` | Repair (Developer) |
| {kbd}`d` | Show a refusal in full |
| {kbd}`?` | Show these keys |
| {kbd}`Esc` | Back to the prompt |

At the prompt, {kbd}`?` lists the keys for editing the line.

`/clear` clears the transcript.

## If it doesn't work

If `paperboat` prints its help instead, check `node --version`. Opening the terminal interface does not start `paperboatd`; a command that needs it does.

## See also

- [Use the command line](command-line.md)
