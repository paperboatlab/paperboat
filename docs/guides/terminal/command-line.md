# Use the command line

Use this for scripts and for doing things without the Launcher.

## Steps

1. Open a terminal.
2. Run `paperboat help` to list the commands, or `paperboat help <command>` for one.
3. Run a command, for example `paperboat app list`.

## What you see when it worked

The command prints what it did. A command that refuses says why and changes nothing.

## Variations

- **JSON.** `--json` asks for JSON, for scripts, on the commands that have a result to print. A refusal then has a `msg` id from [the message catalogue](../../reference/messages/cli.md).
- **Stop a long command** with {kbd}`Ctrl C`.

## If it doesn't work

- *… is running; try again when it is done*: one command changes packages at a time. Run it again.
- *`paperboatd` still runs the version before*: stop your sessions or run `paperboat daemon stop`.

## See also

- [Commands](../../reference/commands.md)
