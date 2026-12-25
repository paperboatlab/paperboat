# Use the terminal

Do what the Launcher does by typing, and use Paperboat in scripts.

One command, `paperboat`, does everything the Launcher does and a little more. `paperboat app open julix` opens an app, `paperboat package install` adds a package, and `paperboat runtime ps` lists what is computing. The Launcher runs the same commands behind its keys, so the two always agree.

Typed on its own, `paperboat` opens a terminal interface, a prompt that completes commands as you type and remembers them. It is handy on a computer you reach over SSH. In a script, add `--json` to get an answer that a program can read.

> [!note] Picture: paperboat-terminal-prompt
> **Shows:** the terminal interface after one command.
> **State:** a terminal of 100 columns, `paperboat` started, `/app list` run, then `/pack` typed so that the completion shows; the Julia runtime idle.
> **Crop:** the terminal window.
> **Alt:** A terminal with Paperboat's prompt, the list of apps above it and completions for "pack".
> **Caption:** The terminal interface completes a command while you type it.

## Topics

### Commands

```toctree hidden
[[guides/terminal/command-line]]
[[guides/terminal/terminal-ui]]
```

- [[guides/terminal/command-line|Use the command line]]: type a command, get help on it, and use its answer in a script
- [[guides/terminal/terminal-ui|Use the terminal interface]]: work at a prompt that completes commands, and see your packages in full screen

### Files

```toctree hidden
[[guides/terminal/check-results]]
[[guides/terminal/build-module]]
```

- [[guides/terminal/check-results|Work with results files]]: look into a `.pbr` file, turn it into CSV, and find one among many
- [[guides/terminal/build-module|Build a station module]]: compile a C++ station that you write in your own editor

## Related information

- [[reference/commands|Commands]]: every command with its options and an example
- [[reference/messages/cli|Messages of the command line]]
- [[guides/launcher/console|Run a command in the Console]]: the same commands inside the Launcher
