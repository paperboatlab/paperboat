# APIs and protocols

How a program of yours can talk to Paperboat: from a script, from an app, from Python or C++, and directly to the background service. Each way has a page or a specification with the details.

| You want to | Use |
| --- | --- |
| Do in a script what a person does | The command line with `--json` |
| Run Julia, Python or Modelica code from a program | `paperboatd`, over its socket |
| Bring a new language | A runtime |
| Write an app with a window | An app server |
| Read and write results | `paperboat.results` in Python and C++ |

## The command line

Every command prints JSON with `--json`, and ends with 0, 1 or 2. [[guides/terminal/command-line|Use the command line]] shows it, and [[reference/commands|Commands]] lists all. For TypeScript there is `@paperboat/client`, which the Launcher uses itself.

## The service: paperboat-control/0

`paperboatd` listens on the socket `control.sock` in its [runtime folder](architecture.md#where-things-live). You send one JSON object in a line and get one back. This asks for the list of runtimes:

```sh
printf '%s\n' '{"id": 1, "op": "runtimes.list", "args": {}}' \
  | nc -U "$XDG_RUNTIME_DIR/paperboat/control.sock"
```

```json
{"id":1,"ok":true,"result":{"backends":[{"name":"podman","available":true,…}],"runtimes":[…]}}
```

The answer has the `id` of the question, `ok`, and a `result` or an `error`.

| Operation | What it does |
| --- | --- |
| `hello` | Agrees on the version |
| `backends`, `runtimes.list`, `pull` | What can run, and downloading it |
| `acquire`, `release` | Get a runtime for a folder, give it back |
| `ps`, `stats`, `logs`, `interrupt` | Look after what runs |
| `subscribe` | From then on, events arrive on the same connection |
| `packages.status` | What is installed |

The [specification](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md) has every operation with its fields.

## Events

After `subscribe`, a line arrives for each thing that happens, such as `lease.released`, `runtime.stopped` or `packages.changed`. In a terminal, `paperboat runtime events` shows those about runtimes.

An app hears of changed packages this way. `packages.changed` names the kinds that changed, and the variable `PAPERBOAT_USES` tells the app's server which kinds concern it. [How packages are installed](package-install.md#telling-the-apps) lists the three events about packages.

## A runtime: paperboat-runtime/0

A runtime is a language in a container, with a small library that speaks this protocol on a socket: frames of JSON, each with its length in front. It has up to three modes:

| Mode | What it is for |
| --- | --- |
| `session` | A live session, in which one piece of code follows another. Julix and Malachite use it |
| `station` | Objects that are asked for a value at each step of a run. Simplicial uses it |
| `exec` | One command, such as a build |

[The specification](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md) describes the frames, and [Configuration files](config.md#a-runtime-runtime-toml) the `runtime.toml`.

## An app server

An app is a program that `paperboat` starts with a folder and a port, and that serves its page there. [[develop/writing-an-app|Write an app]] says what it must do, and [the contract](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md) everything it may ask for.

## Results files

[[develop/results|Results in Python and C++]] shows both libraries. The format itself is [specified](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md), so that any program can read it.

## Stations

A station that is compiled to WebAssembly runs in `paperboat-station`, which speaks Simplicial's protocol to its page. [[develop/stations|Write a station]] explains the module.

## See also

- **Reference:** [[develop/architecture|How Paperboat fits together]], [[develop/config|Configuration files]]
- **For developers:** [[develop/writing-an-app|Write an app]]
