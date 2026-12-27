# Write an app

An app is a web server with a small file that describes it. `paperboat` starts the server with a folder and a port, and shows its page in a window. You can write it in any language. This page builds *Readings*, a small app that lists the measurements in a folder. Then it says what else an app can do, and how others get it.

## The app

```text
readings/
  app.toml
  commands.toml
  bin/readings
  bin/readings-list
```

`app.toml` says what the app is called and which program starts it. [[develop/config#an-app-app-toml|Configuration files]] has every key:

```toml
name        = "readings"
label       = "Readings"
description = "Lists the measurements in a folder."
alias       = ["csv", "measurements", "tables", "data"]
launch      = "bin/readings"
port        = 30475
needs       = ["node"]
commands    = ["readings"]
opens       = ["csv"]
```

`bin/readings` is the server, here in JavaScript for Node.js. It answers with a page, and under `/files` with the names of the CSV files:

```js
#!/usr/bin/env node
import { createServer } from "node:http";
import { readdirSync } from "node:fs";
import { homedir } from "node:os";

// started as: bin/readings [<folder>] --port <port>
const args = process.argv.slice(2);
const folder = args[0].startsWith("--") ? homedir() : args[0];
const port = Number(args[args.indexOf("--port") + 1]);

const page = `<!doctype html><title>Readings</title><h1>Readings</h1><ul></ul><script>
  fetch("files").then((answer) => answer.json()).then((names) => {
    for (const name of names) {
      const row = document.createElement("li");
      row.textContent = name;
      document.querySelector("ul").append(row);
    }
  });
</script>`;

const tables = () => JSON.stringify(readdirSync(folder).filter((name) => name.endsWith(".csv")));

createServer((question, answer) => {
  const files = question.url === "/files";
  answer.setHeader("content-type", files ? "application/json" : "text/html; charset=utf-8");
  answer.end(files ? tables() : page);
}).listen(port, "127.0.0.1");
```

Make the file executable, let Paperboat check the folder, and link it. The app now stands beside the others, and Paperboat uses your folder as it is:

```text
$ chmod +x readings/bin/*
$ paperboat app check readings
/home/mei/readings/app.toml: readings is a good app.toml
$ paperboat app install readings --from readings
installed readings from /home/mei/readings · paperboat app open readings
```

Open it on a folder with measurements. A window shows the page:

```text
$ paperboat app open readings ~/runs
started readings-30475 on /home/mei/runs · http://127.0.0.1:30475/
```

After a change in the server, `paperboat session restart readings-30475` starts it again. What it prints goes into a log, which `paperboat session logs readings-30475` shows. When you are done, `paperboat app uninstall readings` takes the app off the list, and your folder stays.

## What the server must do

- **Start.** It is started as `<launch> <folder> --port <port>`, in that folder. Without a folder it starts in the home folder and shows a start page.
- **Listen.** It must listen on `127.0.0.1` at that port within 30 seconds. Other computers can't reach that address, and shouldn't.
- **End.** When the last window closes, Paperboat ends the server and everything that it started.

Its environment tells it more:

| Variable | What it says |
| --- | --- |
| `PAPERBOAT_BIN` | Which `paperboat` to run for commands |
| `PAPERBOAT_EXAMPLE` | The folder is this example, such as `julix/02-notebook`. Don't write into it |
| `PAPERBOAT_USES` | The kinds of app packages that the app uses, with commas between them |
| `PAPERBOAT_FROM` | The app's name. A notification then says that a change came from the app |
| `PAPERBOAT_SESSION` | A mark by which Paperboat finds everything that belongs to the session |

## Add a command

With a `commands.toml`, the app adds commands to `paperboat`. They appear in the help, in the Launcher's search and in the terminal interface:

```toml
cli = "bin/readings-list"

[[command]]
id    = "readings"
name  = "readings"
args  = "<folder>"
desc  = "Lists the measurements in a folder"
group = "Readings"
```

`cli` is the program that runs them. It gets the words as they were typed:

```sh
#!/bin/sh
# started as: bin/readings-list readings <folder>
cd "$2" && ls *.csv
```

```text
$ paperboat readings ~/runs
step-1.csv
step-2.csv
$ paperboat help readings
paperboat readings <folder>
  Lists the measurements in a folder
  from readings
```

## Do more

- **Run code.** The server asks `paperboatd` for a session in Julia, Python or OpenModelica: [[develop/api#run-code-from-a-program|Run code from a program]]. For an example it adds `"readonly": true`, so that the code can't change the example either.
- **Use packages.** List the kinds you use in `uses`. When one of them is installed, updated or removed, `paperboatd` sends `packages.changed`, and the app can load it again: [[develop/api#events|Events]].
- **Offer something for a file.** An [[develop/config#what-an-app-can-do-actions|action]] in `app.toml` puts an entry for a file into the menus of the other apps.
- **Show results.** With `views = ["pbr"]`, results files can be opened in the app. [[develop/results|The libraries for Python and C++]] read them.
- **Use the system's dialogs.** In a Paperboat window, `window.paperboatShell` opens the dialogs for files and folders, and shows a file in the file manager. In a browser it isn't there.
- **Say what isn't saved.** With `window.paperboatWindow.unsaved(["tank.csv"], save)` the page names its files with unsaved changes. Closing the window then asks *Save changes to tank.csv?*, or gives the number of files and lists them, with **Save**, **Don't save** and **Cancel**. **Save** calls your function `save`. If it can't save, the window stays open and the question says why. An empty list says that everything is saved.
- **Answer only your own user.** Every user of the computer can reach `127.0.0.1`. The servers of Malachite, Julix, Articula and Simplicial answer the programs of the user they run as, and on Linux those of `root`, and give anybody else one sentence with the status 403. To do the same, ask `paperboat::local::refusal` in `include/paperboat/local/local.hpp` for each connection in C++, or call `ownUserOnly` of `@paperboatlab/ui/app-server` before `listen` in Node. Neither refuses anybody on Windows.
- **Write the server in C++.** The [[develop/api#c-libraries|C++ libraries]] of Paperboat open files safely in a shared hub and give your app the same trash as the others.
- **Look like the others.** [`@paperboatlab/ui`](https://github.com/paperboatlab/paperboat-ui) has the windows, menus, dialogs, the tree of files and the plots of Paperboat's apps as React components.

## Give it to others

1. Make one archive for each system: `readings-0.1.0-linux-x86_64.tar.gz`, `readings-0.1.0-darwin-arm64.tar.gz`. Each has one folder at the top, with `app.toml` in it.
2. Publish the archives, for example as a release on GitHub.
3. Write a [[develop/packages|package]] with the app as its `app` part, and list it in a [[develop/package-index|package index]]. With the app's `app.toml` beside the entry, the app is in the list of apps before anybody has installed it.
4. Run `paperboat app check` in the tests of your repository. It ends with 1 when something in `app.toml` is wrong.

For a guide like this one, write the pages as a hub in `docs`: [[develop/writing-docs|Write docs]].

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *readings ended while starting* | The server stopped with an error. The message shows its last lines |
| *readings did not listen on port 30475 within 30 s* | The server runs, but on another port or address. Use the one after `--port`, on `127.0.0.1` |
| *launch 'bin/readings' isn't in the folder* | The path in `launch` starts at the folder of `app.toml` |
| *… is unknown (a typo, or a newer format?)* | A key is misspelt, or your Paperboat is older than it |

## See also

- **Concepts:** [[concepts/sessions|Sessions]], [[concepts/platform|The platform]]
- **Reference:** [[develop/config|Configuration files]], [[develop/api|APIs and protocols]], [the contract for servers](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md)
- **For developers:** [[develop/packages|The package file]], [[develop/architecture|How Paperboat fits together]]
