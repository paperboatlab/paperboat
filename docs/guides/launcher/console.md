# Run a command in the Console

Everything the Launcher does is a `paperboat` command, and a few things are a command only. The **Console** page shows what Paperboat does on your computer as it happens, and runs commands without a terminal. You leave out the word `paperboat`.

![The Console with commands from a terminal and from the Console itself, each with its time and who ran it, and completions for one being typed.](../../shots/paperboat-console-output-light.webp)

*Each command says when it ran and who ran it.*

## See what Paperboat does

A click in the Launcher, something an app does and a command in a terminal all appear here, each with its time, who started it (**you** for what you typed here, **terminal**, or the app's name), the command itself, what it printed, and ✓ or ✗ for how it ended. A download says how far it is where its size is known.

What you can't see here:

- commands that only look at something, such as `app list`, unless you type them here;
- what a script or a station prints, which shows only in the Console where it was typed;
- values that a command was given and that could be private. The line shows `…` in their place, and your home folder as `~`.

The page keeps the last 500 lines, and nothing is written to disk. When you have scrolled up, it stays where you are and says **More below**.

## Type a command

Open **Console** and type, for example, `app list`. While you type, a list shows the commands that begin like that, and the rest of the first one stands in grey after the cursor.

| Key | What it does |
| --- | --- |
| {kbd}`Tab` | Takes the choice of the list. For an app, a session or a runtime the list has the real names |
| {kbd}`↓` {kbd}`↑` | Move in the list. On an empty line {kbd}`↑` brings back earlier commands |
| {kbd}`Enter` | Runs the command, as **Run** does |
| {kbd}`Ctrl C` | Ends a station or a flow that you started here with `run`. If text is selected, it copies that |
| {kbd}`Esc` | Empties the line |

What the command prints appears above the line. `help` lists every command, `help app install` explains one, and `clear` empties the page. What you started here ends when you close the Launcher, except a station that `run` started and an `update --install`.

If a hub is in use, the commands about packages work in that hub, as the rest of the Launcher does. While that hub's folder is missing, a command that would add or remove an app package is refused. In a remote hub only commands that read something run, and the page shows only those.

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
