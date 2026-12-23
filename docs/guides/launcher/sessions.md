# See and stop what runs

Use this when something is still running, or an app misbehaves.

> [!note] Picture: paperboat-sessions-table
> **Shows:** the Active sessions table with two sessions.
> **State:** the hub **Furuta Lab** with the folder `arm-motor` that the examples in [[workflows/index|Work across apps]] make in use; Simplicial and Julix open on it, Julix after a run.
> **Crop:** the Active sessions table with its head.
> **Alt:** Two sessions, Simplicial and Julix, each with its address and the keys Open, Restart, Logs and Stop.
> **Caption:** One row for each app that is open.

> [!note] Picture: paperboat-sessions-logs
> **Shows:** the logs of a session.
> **State:** as above; Logs pressed on the row of Julix.
> **Crop:** the dialog.
> **Alt:** A dialog with the last lines that Julix wrote, and the keys Refresh and Close.
> **Caption:** The last 200 lines of a session. The newest is at the bottom.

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
