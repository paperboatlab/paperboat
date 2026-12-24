# Manage stations

A station is the program that a diagram in Simplicial talks to: a simulated motor, a robot, a camera. It is written in C++, Python or Julia, and has inputs and outputs that become blocks. The **Stations** page of the Launcher lists the stations you have, checks and builds them, and packs one into a single file for somebody else.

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

## Check and build a station

**Check** compares the station's description with its code, and tells you what doesn't fit before you run anything. A station in C++ also has **Build**, which turns the code into the program that runs. It is built in a container that holds the compiler, so you need Podman or Docker but no compiler of your own. The result of both comes as a notification.

**Run** starts the station without a diagram, for a program of yours that talks to it. The card **Location** then shows its address.

## Pack a station into one file

**Pack…** asks for a folder and writes a file that ends in `.pst`. It has everything the station needs, for C++ the built program too. Whoever gets it opens it in Simplicial, without a compiler.

A `.pst` that lies in a hub is listed under **In this hub**. There you can **Rename…** it, or **Move to trash…**. A station in the trash can come back: open the hub in Malachite and [[guides/organise/trash|restore it]].

## Make a station

Make one in Simplicial, or in a terminal. This line makes the folder `spring` with a station in Python that already runs:

```sh
paperboat new spring --python
```

`--cpp` and `--julia` make one in C++ or Julia. [Create a station](pb:simplicial/guides/stations/create-a-station) goes on from there.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| There is no **Stations** page | Install Simplicial, or put a hub in use. |
| **Build** or **Pack…** of a C++ station fails without Podman or Docker | The compiler comes in a container. [[guides/install/linux\|Install Podman]]. |
| A station can't be packed because of a toolkit | The station uses a C++ library that the container doesn't have. Simplicial still runs it on this computer. |

## See also

- **Topics:** [Create a station](pb:simplicial/guides/stations/create-a-station), [Pack a station](pb:simplicial/guides/share/pack-a-station), [[workflows/model-to-flow|Run a model from Articula in a flow]]
- **Reference:** [[reference/launcher#stations|The Stations page]]
- **For developers:** [[develop/stations|Write a station]]
