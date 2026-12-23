# APIs and protocols

The interfaces a program can use, and which specification to read for each.

## The daemon: paperboat-control/0

One JSON object per line over a Unix socket, `<runtime dir>/control.sock` (mode 0600): `{"id", "op", "args"}` in, `{"id", "ok", "result" | "error"}` out, and events after `subscribe`. Specification: [docs/control.md](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md).

## A runtime: paperboat-runtime/0

Length-prefixed JSON frames on `$PAPERBOAT_IPC/runtime.sock`, in **session** mode (a live namespace, for Malachite and Julix) or **station** mode (domain objects, for Simplicial). Specification: [docs/runtime.md](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md).

## Results files

The Paperboat container and its `results` kind: [docs/pbr](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md), and [Results in Python and C++](results.md).

## App servers

What `paperboat` tells an app's server when it starts one, and what the server can ask: [docs/apps.md](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md) and [Writing an app](writing-an-app.md).

## The command line

Every command is in `src/cli/commands.toml`; `--json` asks for JSON ([Commands](../reference/commands.md)). `@paperboat/client` is the TypeScript client the Launcher and the terminal interface use.

## See also

- [Architecture](architecture.md)
