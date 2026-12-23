# Use the terminal interface

Use the terminal interface to work by keyboard with the same commands, with completion and a status line.

## Before you start

It needs Node.js 22.18 or newer. Without it, `paperboat` prints its commands instead.

## Steps

1. Run `paperboat` with no arguments.
2. Type `/` and a command, for example `/app list`. It completes the words.
3. Type `/packages` for the full-screen Packages view.
4. Type `/quit` to leave.

## What you see when it worked

A transcript of what ran. While `paperboatd` runs, a package change made elsewhere prints a line in it.

## Variations

The Packages view has the tabs of the Launcher's page. Its keys:

| Key | What it does |
| --- | --- |
| {kbd}`↑` {kbd}`↓` | Choose |
| {kbd}`Tab`, {kbd}`Shift Tab` | Next tab, previous tab |
| {kbd}`/` | Search the indexes; {kbd}`Enter` ends, {kbd}`Esc` clears |
| {kbd}`i` | Install |
| {kbd}`u`, {kbd}`r` | Update, remove |
| {kbd}`o` | Open its first example |
| {kbd}`c` | Copy its first example into the current folder |
| {kbd}`f` | Repair (Developer) |
| {kbd}`d` | Show a refusal in full |
| {kbd}`?` | Show these keys |
| {kbd}`Esc` | Back to the prompt |

`/clear` clears the transcript.

## If it doesn't work

It draws no icons, and it never starts `paperboatd` by itself.

## See also

- [Use the command line](command-line.md)
