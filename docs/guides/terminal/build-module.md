# Build a station module

A station written in C++ has to be compiled before it can run. The result is its *module*, `station.wasm`, a program that runs on every computer Paperboat runs on. Simplicial makes it for you when a station starts, and Articula when it sends a model there. Do it yourself in a terminal when you write a station in your own editor, or in a script that checks it.

## Before you start

You need Podman or Docker. The compiler and its libraries come in a container that Paperboat downloads the first time, 310 MB. Nothing else has to be installed.

## Build it

The example is the cart with a pole that comes with Paperboat's examples:

```text
$ mkdir ~/cart
$ paperboat example copy simplicial/02-cart-pole-cpp --to ~/cart
/home/mei/cart/02-cart-pole-cpp
$ paperboat module build ~/cart/02-cart-pole-cpp
building 02-cart-pole-cpp's module in the build image…
/home/mei/cart/02-cart-pole-cpp/build-wasm/station.wasm
sha256 b936c1993cc4de5e… · ABI 3 · paperboat-runtime-wasm-build:0.15.0-dev-r1
web part control 0.3.0 in /home/mei/.paperboat/web-parts/control@0.3.0
```

The first line after the wait is the module. The second has its checksum and the versions it was built with, which tell you later whether two modules are the same. `--to <folder>` writes the module elsewhere.

Now start the station:

```text
$ paperboat run ~/cart/02-cart-pole-cpp
simplicial running paperboat-station on ws://localhost:51302
[02-cart-pole-cpp] simplicial station (02-cart-pole-cpp) on ws://localhost:51302
```

Open Simplicial, press **Choose a station…** and choose **02-cart-pole-cpp** in the list: its diagram opens. In a window that shows a flow, the list is in {menu}`Run > Choose a station…`. {kbd}`Ctrl C` in the terminal stops the station. `run` also builds a module that is missing or older than the code, so for a station that you only want to use, this one command is enough.

## See which toolkits it uses

A *toolkit* is a library of blocks, such as the controllers of `control`. A station names the toolkits it needs, and the module gets them from the container, with what they need themselves:

```text
$ paperboat module toolkits ~/cart/02-cart-pole-cpp
TOOLKIT       VERSION  FROM
control       0.3.0    the build image
optimization  0.1.1    the build image
```

The container has `control`, `optimization` and `opencv`. With any other toolkit the build stops and names it. Such a station still runs in Simplicial on your computer, but not as a module that you can send to others.

## Know what a module may do

A module is closed off from your computer. Its blocks read files from the station's own folder, by names such as `data/road.csv`, and write only to `output` inside it.

The first run of a new module prepares it for your processor, which takes up to a second. Paperboat keeps what it built: building a station again that hasn't changed takes under a second. `paperboat runtime prune` clears away what hasn't been used for 30 days.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *a station's module is built in Paperboat's build image, which needs podman or docker* | Neither is installed. [[guides/install/linux\|Install Podman]]. |
| The build stops at a line of your C++ | The compiler's message names the file and the line. |
| It refuses a file in `domain` | The file is a link that leads out of the station's folder. Put the file itself there. |

## See also

- **Topics:** [Write a station in C++](pb:simplicial/guides/stations/write-a-cpp-station), [Pack a station](pb:simplicial/guides/share/pack-a-station), [[guides/launcher/stations|Manage stations]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]]
- **For developers:** [[develop/stations|Write a station]]
