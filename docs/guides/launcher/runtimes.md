# Manage runtimes

Use the **Runtimes** page to see what code runs, stop a long computation or free disk space.

> [!note] Picture: paperboat-runtimes-interrupt
> **Shows:** a Julia that is computing, with the key that interrupts it.
> **State:** Julix open on the folder `pendulum` with a script that loops for a minute, running; in the Launcher the Runtimes page, Julia chosen, the tab Running.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Runtimes page with one busy Julia session, its CPU and memory, and the keys Interrupt and Logs.
> **Caption:** The session of Julix is busy. Interrupt stops the computation and keeps the variables.

## Steps

1. Open **Runtimes** in the rail.
2. Choose a runtime in the list, for example **Julia**.
3. On **Running**, press **Interrupt the kernel** to stop a running cell, or **Logs** to read its output.
4. On **Image**, press **Remove unused** under **Package volumes** to delete volumes of deleted projects.

## What you see when it worked

The interrupted cell stops with an error in its app, and the kernel stays. Removed volumes are listed.

## Variations

- **Pull an image early.** Press **Pull** on a runtime you have not used, or run `paperboat runtime pull <runtime>`. Otherwise it is pulled the first time an app asks for it.
- **On a Mac.** When podman has no machine, **Where runtimes run** offers to make one.
- **In a terminal.** `paperboat runtime ps`, `stats`, `logs`, `interrupt`, `prune --dry-run`, `events`.

## If it doesn't work

- A runtime says it runs natively: no container engine was found. Install podman or docker.
- An old version of a package still runs: restart the session. A new package needs no restart.

## See also

- [Runtimes and containers](../../concepts/runtimes.md)
- [Add a runtime package](../packages/runtime-package.md)
