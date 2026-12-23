# Run a command in the Console

Use the Console when you want a `paperboat` command and no terminal.

> [!note] Picture: paperboat-console-output
> **Shows:** the Console after two commands.
> **State:** no hub in use; `app list` and `runtime ps` run in the Console while Julix is open, then `package ` typed and Tab pressed, so that the completions show.
> **Place:** here. Also in reference/launcher.md, section *Console*, with the same caption.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Console with the output of two commands and completions for a third.
> **Caption:** Commands are typed without the word `paperboat`.

## Steps

1. Open **Console** in the rail.
2. Type a command without the word `paperboat`, for example `app list`.
3. Press **Run**.

## What you see when it worked

The command and its output appear above the line.

## Variations

- {kbd}`Tab` completes a word. {kbd}`↑` and {kbd}`↓` go through earlier commands.
- Press {kbd}`Ctrl K` and choose a command. One that needs a value is put on the Console's line for you to finish.

## If it doesn't work

With a remote hub in use, only commands that read run.

## See also

- [Commands](../../reference/commands.md)
- [Use the command line](../terminal/command-line.md)
