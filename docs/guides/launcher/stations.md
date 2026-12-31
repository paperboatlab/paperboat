# Manage stations

A station is the program that a diagram in Simplicial talks to: a simulated motor, a robot, a camera. It is written in C++, Python or Julia, and has inputs and outputs that become blocks. The **Stations** page of the Launcher lists the stations you have, checks and builds them, and packs one into a single file for somebody else.

![The Stations page with its groups at the left and the page of the Cart-Pole station at the right.](../../shots/paperboat-launcher-stations-light.webp)

*The groups (1), and for the chosen station what you can do (2), what it is (3) and where it is (4).*

The page is there when Simplicial is installed, or when a [[concepts/hubs|hub]] is in use.

## Find a station

The list at the left is in groups:

| Group | What is in it |
| --- | --- |
| **Built-in** | Stations that Simplicial brings |
| **Installed** | Stations that you installed yourself |
| **Examples**, **Packages** | Stations of the examples, and of packages you installed |
| **In this hub** | The packed stations of the hub that is in use, wherever in the hub they are |

Choose one to read what it does and where its files are. **Open in Simplicial** opens it with its diagram.

## Make a station

Stations are made in a terminal. This line makes the folder `spring` with a station in Python that already runs:

```text
$ paperboat new spring --python
[ok] created Python station "spring" in /home/mei/spring
```

`--cpp` and `--julia` make one in C++ or Julia. [Create a station](pb:simplicial/guides/stations/create-a-station) goes on from there: it changes the block that the station brings.

## Check and build a station

**Check** tells you whether a station is fit to be used. It reads the station's files, starts the station, runs its diagram without a window, and compares the values at the end with those in the file `expected.json`. The answer comes as a notification. In a terminal, `paperboat check` does the same and shows every step:

```text
$ paperboat check spring
station "spring" (0.1.0, python):
  [ok] manifest: format 0, descriptor.toml, python (0.06s)
  [ok] catalog: 58 blocks, 0 station objects (3.30s)
  [ok] smoke: protocol smoke test passed on port 18765 (6.50s)
  [ok] golden: expected.json matched (4.33s)
[ok] station verification passed (all steps)
```

A station in C++ has to be compiled before it runs. That happens by itself when you check, run, pack or open it, in a container that holds the compiler. So you need Podman or Docker, but no compiler of your own. The key **Build** is for the rare station that uses a C++ library which the container doesn't have: it compiles the station on this computer, with CMake 3.25 or newer and a C++ compiler that you have installed.

**Run** starts the station by itself, for a program of yours that talks to it at the address in the card **Location**. While it runs, the key is **Stop**, and the station is a row under [[guides/launcher/sessions|Active sessions]], where **Logs** shows what it prints. It goes on when you close the Launcher. In a terminal, `paperboat run` does the same, and {kbd}`Ctrl C` ends it.

## See which stations run

At the top of the page, the list **Running** has what runs on your computer. Each app has its folder and address, with the stations that it started under it. After them, under *Started in a terminal*, come the stations that somebody started with `paperboat run`. **Stop** on a station's row ends that station alone, and its app goes on. **Stop** on an app's row does what it does under [[guides/launcher/sessions|Active sessions]].

The list isn't there in a browser, or while a remote hub is in use. In a terminal, `paperboat session stations` shows the same stations:

```text
$ paperboat session stations
STATION        NAME              STATE    SESSION  FOLDER
station-51302  02-cart-pole-cpp  running           /home/mei/cart/02-cart-pole-cpp
$ paperboat session stop station-51302
stopped station-51302
```

## Run a station on a board

A station that was exported, for example [from Articula](pb:articula/guides/share/export-a-station), has a page of its own with its flow, at the address in the card **Location** while it runs. The page can run the flow on a board that is plugged into the computer: with the board's **Real pins**, or with the station's own **Model** behind them, as you choose in the run controls. It needs the board's package, such as `arduino`, and the station has to import the toolkit `pins`, which has the blocks for the pins. If a run with the model is refused with *export this station again to run its model behind a board's pins, or choose Real pins*, export the station again.

## Pack a station into one file

**Pack…** asks for a folder and writes a file that ends in `.pst`. It has everything the station needs, for C++ the built program too. Whoever gets it opens it in Simplicial, without a compiler.

A `.pst` that lies in a hub is listed under **In this hub**. There you can **Rename…** it, or **Move to trash…**. A station in the trash can come back: open the hub in Simplicial or Malachite and [[guides/organise/trash|restore it]].

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| There is no **Stations** page | Install Simplicial, or put a hub in use. |
| **Check**, **Run** or **Pack…** of a C++ station fails without Podman or Docker | The compiler comes in a container. [[guides/install/linux\|Install Podman]]. |
| **Build** says *cmake configure failed* | It needs CMake 3.25 or newer on this computer. Most stations don't need **Build**: use **Check**. |
| A station can't be packed because of a toolkit | The station uses a C++ library that the container doesn't have. Simplicial still runs it on this computer. |

## See also

- **Topics:** [Create a station](pb:simplicial/guides/stations/create-a-station), [Pack a station](pb:simplicial/guides/share/pack-a-station), [[workflows/model-to-flow|Run a model from Articula in a flow]]
- **Reference:** [[reference/launcher#stations|The Stations page]]
- **For developers:** [[develop/stations|Write a station]]
