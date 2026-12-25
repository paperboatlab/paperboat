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
| {kbd}`Ctrl C` | Ends a station or a flow that you started here with `run`. If text is selected, it copies that |
| {kbd}`Esc` | Empties the line |

What the command prints appears above the line. `help` lists every command, `help app install` explains one, and `clear` empties the page.

If a hub is in use, the commands about packages work in that hub, as the rest of the Launcher does. In a remote hub only commands that read something run.

## Find a command by your own words

You don't have to know what a command is called. Press {kbd}`Ctrl K` anywhere in the Launcher and type what you want:

| You type | The search finds |
| --- | --- |
| `memory` | `runtime stats` |
| `old versions` | `hub history` |
| `print screen` | **Screenshot the window to the clipboard** |
| `nightly` | The setting **Update channel** |
| `kalman` | The package `control`, which has a block of this name |

It forgives a typo too. The sentence below the list says what the chosen row does, and the line at the foot what {kbd}`Enter` does with it: **run**, or **fill in** for a command that needs a name or a folder. That one goes to the Console's line, where you type the rest.

Before you type anything, the list offers a few first steps and what you used lately. [[reference/commands#in-the-launcher|In the Launcher]] says what else the search finds, among it your apps, their examples and the pages of this guide.

## See also

- **Topics:** [[guides/terminal/command-line|Use the command line]]
- **Reference:** [[reference/commands|Commands]], [[reference/launcher#console|The Console page]]
