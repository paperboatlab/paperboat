# APIs and protocols

How a program of yours can talk to Paperboat: from a script, from an app, from Python or C++, and directly to the background service. Each way has a page or a specification with the details.

| You want to | Use |
| --- | --- |
| Do in a script what a person does | The command line with `--json` |
| Run Julia, Python or Modelica code from a program | `paperboatd`, over its socket |
| Bring a new language | A runtime |
| Write an app with a window | An app server |
| Read and write results | `paperboat.results` in Python and C++ |
| Work with files and the trash in C++ | [The C++ libraries](#c-libraries) |

## The command line

Every command prints JSON with `--json`, and ends with 0, 1 or 2. [[guides/terminal/command-line|Use the command line]] shows it, and [[reference/commands|Commands]] lists all. For TypeScript there is `@paperboat/client`, which the Launcher uses itself.

## The service: paperboat-control/0

`paperboatd` listens on the socket `control.sock` in its [[develop/architecture#where-things-live|runtime folder]]. You send one JSON object in a line and get one back. This asks for the list of runtimes:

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

An app hears of changed packages this way. `packages.changed` names the kinds that changed, and the variable `PAPERBOAT_USES` tells the app's server which kinds concern it. [[develop/package-install#telling-the-apps|How packages are installed]] lists the three events about packages.

## A runtime: paperboat-runtime/0

A runtime is a language in a container, with a small library that speaks this protocol on a socket: frames of JSON, each with its length in front. It has up to three modes:

| Mode | What it is for |
| --- | --- |
| `session` | A live session, in which one piece of code follows another. Julix and Malachite use it |
| `station` | Objects that are asked for a value at each step of a run. Simplicial uses it |
| `exec` | One command, such as a build |

[The specification](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md) describes the frames, and [[develop/config#a-runtime-runtime-toml|Configuration files]] the `runtime.toml`.

### Run code from a program

This script, `ask.py`, gets a Julia session, sends two pieces of code and prints what comes back. It uses nothing but Python's standard library:

```python
import json, os, socket, struct, time

# Ask the service for a Julia session in this folder
control = socket.socket(socket.AF_UNIX)
control.connect(os.environ["XDG_RUNTIME_DIR"] + "/paperboat/control.sock")
lines = control.makefile("rw")
args = {"runtime": "julia", "mode": "session", "project": os.getcwd()}
print(json.dumps({"id": 1, "op": "acquire", "args": args}), file=lines, flush=True)
lease = json.loads(lines.readline())["result"]

# Connect to the session. Its first frame says hello
session = socket.socket(socket.AF_UNIX)
while session.connect_ex(lease["ipc"] + "/runtime.sock"):
    time.sleep(0.2)

def receive():
    size, = struct.unpack("<I", session.recv(4, socket.MSG_WAITALL))
    return json.loads(session.recv(size, socket.MSG_WAITALL))

receive()

# Send code, and read frames until its answer is there
def run(code):
    frame = json.dumps({"id": 1, "op": "eval", "args": {"code": code}}).encode()
    session.sendall(struct.pack("<I", len(frame)) + frame)
    while "ok" not in (answer := receive()):
        pass
    return answer["result"]["data"]["text/plain"]

print(run("using LinearAlgebra; A = [0 1; -20 -9]; eigvals(A)"))
print(run("det(A)"))
```

```text
$ paperboat runtime ps
Nothing is running.
$ python3 ask.py
2-element Vector{Float64}:
 -4.999999999999999
 -4.000000000000001
20.0
```

- `paperboatd` runs only while something uses it. The first command starts it. If its socket is somewhere else, as on a Mac, `paperboat daemon status` says where.
- The second piece of code knows `A` from the first, because both run in the same session.
- The session belongs to the connection `control`. When the script ends, Paperboat stops it.
- While code runs, more frames arrive: what it prints (`stream`), its figures (`display`) and messages (`log`). The script skips them.
- If the code fails, `ok` is `false`, and `error` has the message and where it happened.
- The code finds the folder at `/work/project` and starts in `/`. It can read the folder but not write to it, unless `args` has `"policy": {"writable_project": True}` as well.

## An app server

An app is a program that `paperboat` starts with a folder and a port, and that serves its page there. [[develop/writing-an-app|Write an app]] says what it must do, and [the contract](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md) everything it may ask for.

## C++ libraries

The package `paperboat-devel` has the C++ libraries that Paperboat and its apps are built with. `find_package(paperboat)` gives five targets for CMake:

| Target | What it is for |
| --- | --- |
| `paperboat::pbr` | Results files, written by a program or from the page of an app |
| `paperboat::files` | Files in a folder that other programs write to as well, such as a hub |
| `paperboat::trash` | The trash that all apps share: put a file in, list what is there, bring it back |
| `paperboat::local` | Whether a connection to your server comes from the same user's programs |
| `paperboat::runtime` | Asking `paperboatd` for a runtime, and running code in it |

The first four have a folder of headers each, such as `paperboat/files/`, and each header begins with an example. In `paperboat/pbr/`, `client.hpp` asks the service that writes results files, `service_writer.hpp` writes a run through it, and `relay.hpp` lets the page of an app ask it. The headers of `paperboat::runtime` are `paperboat/control.hpp` and `paperboat/runtime.hpp`. They speak the first two protocols of this page.

This program adds a line to a note in a hub:

```cpp
#include <paperboat/files/files.hpp>

int main() {
  using paperboat::files::Beneath;
  const auto note = Beneath::under("Furuta Lab", "notes/levels.md");
  note.put(note.whole() + "Pump 2 is repaired.\n");
}
```

`put` writes the file whole, in one step, so nobody ever reads half of it. `Beneath` never follows a link out of the folder. If `levels.md` is one, it stops with *notes/levels.md is a symbolic link*. For a file that two programs may change at the same moment, `Hold` keeps the other one waiting between reading and writing.

[[develop/results#read-and-write-in-c|Results in Python and C++]] has a whole program with its `CMakeLists.txt`.

## Results files

[[develop/results|Results in Python and C++]] shows both libraries. The format itself is [specified](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md), so that any program can read it.

## Stations

A station that is compiled to WebAssembly runs in `paperboat-station`, which speaks Simplicial's protocol to its page. [[develop/stations|Write a station]] explains the module.

## See also

- **Reference:** [[develop/architecture|How Paperboat fits together]], [[develop/config|Configuration files]]
- **For developers:** [[develop/writing-an-app|Write an app]]
