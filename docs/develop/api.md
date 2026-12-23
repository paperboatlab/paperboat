# APIs and protocols

The interfaces a program can use, and which specification to read for each.

## The daemon: paperboat-control/0

One JSON object per line over a Unix socket, `<runtime dir>/control.sock` (mode 0600): `{"id", "op", "args"}` in, `{"id", "ok", "result" | "error"}` out, and events after `subscribe`. Operations include `hello`, `backends`, `runtimes.list`, `pull`, `acquire`, `release`, `ps`, `stats`, `interrupt`, `runtime.cancel`, `logs`, `machine.init`, `volumes`, `prune` and `packages.status`. The command line reports a package change with `packages.changed` and `packages.failed`, which reach every subscriber as events of the same name. Specification: [docs/control.md](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md).

## A runtime: paperboat-runtime/0

Length-prefixed JSON frames on `$PAPERBOAT_IPC/runtime.sock`, in **session** mode (a live namespace, for Malachite and Julix) or **station** mode (domain objects, for Simplicial). Specification: [docs/runtime.md](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md).

## Results files

The Paperboat container and its `results` kind: [docs/pbr](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md), and [Results in Python and C++](results.md).

## App servers

What `paperboat` tells an app's server when it starts one (`<launch> [<folder>] --port <port>`, `PAPERBOAT_EXAMPLE`, and `PAPERBOAT_FROM` and `PAPERBOAT_USES` for package changes), and what the server can ask: [docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md) and [Writing an app](writing-an-app.md).

## Simplicial's page

Simplicial's engine speaks `paperboat/0` to its page; `paperboat-station` serves the same protocol for a station's module ([Writing a station](stations.md)).

## The command line

Every command is in `src/cli/commands.toml`; `--json` asks for JSON ([Commands](../reference/commands.md)). `@paperboat/client` is the TypeScript client the Launcher and the terminal interface use.

## See also

- [Architecture](architecture.md)
