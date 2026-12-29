# Build from source

Build Paperboat yourself to change it, to follow the newest state, or to try somebody's pull request. Your build can run beside the Paperboat you use without touching your apps, hubs or packages. For an app or a package of your own you need none of this: they work with the installed Paperboat.

## What you need

| Tool | Version | What it is for |
| --- | --- | --- |
| Git, with an SSH key on GitHub | any | The source, and the parts it takes from other repositories |
| Node.js and npm | 22.18 or newer | The Launcher |
| CMake and Ninja | 3.25 or newer | The command line and `paperboatd` |
| A C++ compiler | GCC 14, Xcode 16.3 or newer | The same |
| Python | 3.11 or newer | Checks |
| Podman or Docker | any | Runs Julia, Python and OpenModelica. You don't install these |

On Fedora, one line installs all of it:

```sh
sudo dnf install git nodejs npm cmake ninja-build gcc-c++ podman python3
```

[The lines for Ubuntu and the Mac](https://github.com/paperboatlab/paperboat/blob/main/docs/building.md), and the tools for single checks, are in the repository.

## Build it

```sh
git clone https://github.com/paperboatlab/paperboat.git
cd paperboat
npm ci                                 # tools and libraries for the Launcher
scripts/build.sh                       # paperboat and paperboatd, into build
npm run build -w @paperboat/launcher   # the Launcher
```

The first build downloads the C++ libraries and takes longest. It uses two processor cores, so that you can go on working. `JOBS=8 scripts/build.sh` uses eight.

## Try your build

Put `scripts/sandbox.sh` and a folder before a command. The command then has a home of its own in that folder, with its own apps, packages and containers:

```text
$ scripts/sandbox.sh ../try build/paperboat app list
APP         STATE      VERSION  FROM
malachite   available  0.15.6   github.com/paperboatlab/malachite
julix       available  0.10.1   github.com/paperboatlab/julix
articula    available  0.10.1   github.com/paperboatlab/articula
simplicial  available  0.14.1   github.com/paperboatlab/simplicial
```

No app is installed there, whatever you have on your computer. Use the same folder again and you find everything as you left it. Choose one that isn't in `/tmp`, because the containers it downloads are large.

To see the Launcher with your build:

```sh
PAPERBOAT_BIN=$PWD/build/paperboat npm start -w @paperboat/launcher
```

> [!note] The Launcher shows what you really have
> This window works with your own apps and hubs, as the installed Launcher does. Only the programs behind it are the ones you built.

## Test a change

| Command | What it checks |
| --- | --- |
| `npm run check` | Format, common mistakes and types, in seconds. Run it before every commit |
| `scripts/test.sh` | The command line and its libraries |
| `npm test -w @paperboat/client` | The library that the Launcher talks through |
| `npm run e2e -w @paperboat/launcher` | The Launcher, on a screen that you don't see. Needs Xvfb |
| `python3 -m unittest discover -s tests/python` | The Python library for results files |
| `scripts/container-test.sh` | Julia, Python and OpenModelica in Podman. Takes about 20 minutes |

The tests put themselves into a sandbox. `npm run format` corrects what `npm run check` says about the format.

A pull request on GitHub runs the same commands. Those that need containers run on `main`, after a change is merged. [`scripts/README.md`](https://github.com/paperboatlab/paperboat/blob/main/scripts/README.md) describes every script.

## Change an app together with Paperboat

Each app is a repository of its own. Clone it, and tell your Paperboat to use the folder instead of the released app:

```sh
scripts/sandbox.sh ../try build/paperboat app install julix --from ../julix
```

After a change, restart the app's [[develop/architecture#app-sessions|session]]. [[develop/writing-an-app|Write an app]] explains what a folder needs to be an app.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| `npm ci` ends with *Permission denied (publickey)* | A part comes from GitHub over SSH. Add your SSH key to your account on GitHub |
| `scripts/build.sh` fails in the C++ on Ubuntu 24.04 | Its compiler, GCC 13, is too old. Install `g++-14` and set `CXX=g++-14 CC=gcc-14` |
| *test.sh: no build/tests/paperboat_tests* | The tests are built with everything else. Run `scripts/build.sh` first |

## See also

- **Reference:** [[develop/architecture|How Paperboat fits together]], [[reference/commands/apps|Commands for apps and sessions]]
- **For developers:** [[develop/writing-docs|Write docs]], [ARCHITECTURE.md](https://github.com/paperboatlab/paperboat/blob/main/ARCHITECTURE.md), the map of the code
