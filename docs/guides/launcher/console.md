# Run a command in the Console

Everything the Launcher does is a `paperboat` command, and a few things are a command only. The **Console** page runs them without a terminal. You leave out the word `paperboat`.

> [!note] Picture: paperboat-console-output
> **Shows:** the Console after two commands.
> **State:** no hub in use; `app list` and `runtime ps` run in the Console while Julix is open, then `package ` typed and Tab pressed, so that the completions show.
> **Place:** here. Also in reference/launcher.md, section *Console*, with the same caption.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Console with the output of two commands and completions for a third.
> **Caption:** Commands are typed without the word `paperboat`.

## Type a command

Open **Console** and type, for example, `app list`. While you type, a list shows the commands that begin like that, and the rest of the first one stands in grey after the cursor.

| Key | What it does |
| --- | --- |
| {kbd}`Tab` | Takes the choice of the list. For an app, a session or a runtime the list has the real names |
| {kbd}`↓` {kbd}`↑` | Move in the list. On an empty line {kbd}`↑` brings back earlier commands |
| {kbd}`Enter` | Runs the command, as **Run** does |
| {kbd}`Esc` | Empties the line |

What the command prints appears above the line. `help` lists every command, `help app install` explains one, and `clear` empties the page.

If a hub is in use, the commands about packages work in that hub, as the rest of the Launcher does. In a remote hub only commands that read something run.

## Start from the command search

Press {kbd}`Ctrl K` anywhere in the Launcher and type a few letters of what you want, such as `history`. A command that needs nothing more runs at once. One that needs a name or a folder is put on the Console's line, and you type the rest.

## See also

- **Topics:** [[guides/terminal/command-line|Use the command line]]
- **Reference:** [[reference/commands|Commands]], [[reference/launcher#console|The Console page]]
