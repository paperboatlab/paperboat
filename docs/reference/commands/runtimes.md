# Commands for runtimes and modules

See what computes, stop a computation, and build the program of a C++ station. A *runtime* is a language that Paperboat runs, such as `julia`. An *instance* is one that is running, with a name such as `4a15-1`.

## runtime list

Lists the runtimes, where they can run, and what Paperboat found to run them with. `paperboat runtimes` does the same.

```sh
paperboat runtime list
```

```text
RUNTIME                MODES                 WHERE   RUNNING
julia@1.11.9           session,station,exec  podman  1 running
omc@1.27.1             session,exec          podman
python@3.12            session,station,exec  podman
wasm-build@0.15.0-dev  exec                  podman

✓ podman  podman 6.2.1, rootless, SELinux
  docker  docker is not installed
✓ native  processes on this host (environment cleaned, no sandbox; …)
```

## runtime pull

Downloads a runtime before an app needs it, or again when it is damaged.

```sh
paperboat runtime pull <runtime>
```

```text
$ paperboat runtime pull julia
…
pulled julia@1.11.9 (docker.io/library/julia@sha256:d291bad1d6ce…)
```

## runtime machine init

Makes the small virtual machine in which Podman runs containers on a Mac. Paperboat offers this by itself when it is needed.

```sh
paperboat runtime machine init
```

## runtime ps

Lists the running instances, and who uses each.

```sh
paperboat runtime ps [--hub <hub folder>]
```

```text
INSTANCE  RUNTIME       KIND    BACKEND  STATE    HELD BY                   UP
4a15-1    julia@1.11.9  kernel  podman   running  julix:/home/mei/pendulum  13s
```

`--hub` shows only those of one hub.

## runtime stats

Shows how much an instance takes.

```sh
paperboat runtime stats <instance>
```

```text
$ paperboat runtime stats 4a15-1
cpu 97.9%  memory 368.2 MiB  processes 12
```

## runtime interrupt

Stops the computation of an instance. The session and its variables stay.

```sh
paperboat runtime interrupt <instance>
```

```text
$ paperboat runtime interrupt 4a15-1
interrupted 4a15-1
```

## runtime logs

Shows the last 200 lines that an instance wrote. What a script prints isn't in it, because that goes to the app.

```sh
paperboat runtime logs <instance> [--tail <lines>]
```

## runtime events

Shows what happens to runtimes while it happens, one line each, until you press {kbd}`Ctrl C`.

```sh
paperboat runtime events
```

```text
runtime.interrupted  {"cell":"5","delivered":true,…,"lease":"4a15-1"}
runtime.stopped  {…,"reason":"released","runtime":"julia@1.11.9"}
```

## runtime prune

Removes packages that were kept for folders that are gone, and station builds and modules that weren't used for 30 days.

```sh
paperboat runtime prune [--dry-run]
```

`--dry-run` lists what would go, and removes nothing.

## module build

Builds the program of a C++ station, `station.wasm`, in a container that has the compiler.

```sh
paperboat module build <station folder> [--to <folder>]
```

```text
$ paperboat module build ~/cart/02-cart-pole-cpp
building 02-cart-pole-cpp's module in the build image…
/home/mei/cart/02-cart-pole-cpp/build-wasm/station.wasm
sha256 b936c1993cc4de5e… · ABI 3 · paperboat-runtime-wasm-build:0.15.0-dev-r1
```

`--to` writes it into another folder than `build-wasm`.

## module toolkits

Lists the toolkits that the module of a station gets from the container, and those the container doesn't have.

```sh
paperboat module toolkits <station folder>
```

```text
$ paperboat module toolkits ~/cart/02-cart-pole-cpp
TOOLKIT       VERSION  FROM
control       0.3.0    the build image
optimization  0.1.1    the build image
```

## See also

- **Topics:** [[guides/launcher/runtimes|Manage runtimes]], [[guides/terminal/build-module|Build a station module]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]]
- **Reference:** [[reference/commands|All commands]]
