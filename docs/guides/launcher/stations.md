# Manage stations

A station is a block of code that Simplicial runs. Use the **Stations** page to make one, check it, build it and pack it into a `.pst` file.

## Steps

1. Open **Stations** in the rail.
2. Press **New station…**, choose a name and a language (C++, Python or Julia), then a folder.
3. Press **Check** on the new station.
4. For C++, press **Build**.
5. Press **Pack…** to write one `.pst` file to share.

## What you see when it worked

The check passes, and packing writes the `.pst` file.

## Variations

- **With a hub in use**, **New station…** makes a `.pst` in the hub, under `stations/`.
- **Run it** from the station's detail, or press **Open in Simplicial**.
- **In a terminal**, the station commands are added by Simplicial: see [its guide](pb:simplicial/index).

## If it doesn't work

- **Build** or **Pack** of a C++ station needs podman or docker: it is built in Paperboat's build image, not with a compiler on your computer.
- A station that needs a toolkit the build image does not have cannot be built as a module; Simplicial runs it natively.

## See also

- [Stations for developers](../../develop/stations.md)
