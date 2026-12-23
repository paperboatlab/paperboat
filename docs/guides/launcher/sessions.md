# See and stop what runs

Use this when something is still running, or an app misbehaves.

## Steps

1. Press {kbd}`Alt 1` for **Apps**.
2. Look under **Active sessions**.
3. Press **Logs** to read the last 200 lines of a session.
4. Press **Stop** to end it, or **Restart** to start it again. **Stop all** ends every session.

## What you see when it worked

The row leaves the table. When none are left it says *Nothing is running.*

## Variations

- **In a terminal.** `paperboat session list`, `paperboat session logs <session>`, `paperboat session stop <session>|--all`.
- **Runtimes.** A session's kernels and stations are on the **Runtimes** page ([Manage runtimes](runtimes.md)).

## If it doesn't work

Stopping a session ends its app server and everything that server started. Unsaved work in that app window is lost, so save first.

## See also

- [Sessions](../../concepts/sessions.md)
- [Troubleshooting](../../troubleshooting.md)
