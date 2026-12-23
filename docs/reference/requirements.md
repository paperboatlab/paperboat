# System requirements

## System

| System | Needs |
| --- | --- |
| Linux | x86_64, glibc 2.38 or newer and a recent libstdc++ (GCC 13.2 for the rpm, GCC 14 for the deb): Fedora 40 or newer, Ubuntu 24.04 or newer, Debian 13 or newer |
| Mac | macOS 14 or newer, Apple silicon |
| Windows | Not supported |

Ubuntu 22.04 and Debian 12 are too old: their package manager refuses the packages.

## Programs

| Program | Needed for |
| --- | --- |
| Node.js 22.18 or newer | Malachite, Julix, the terminal interface and `paperboat share` |
| git | Indexes and packages from repositories. The Linux packages install it |
| podman or docker | Running Julia, Python and OpenModelica in containers, and building C++ station modules |

Without a container engine, runtimes use the Julia, Python or OpenModelica on your `PATH`.

## Packages

A release has three packages for each Linux system: `paperboat-cli` (the command line and the daemon `paperboatd`, with the runtimes and registries), `paperboat-devel` (headers and the CMake package; the CLI needs it) and `paperboat-launcher`. On a Mac, one `.pkg` holds the command line and development files, and a `.dmg` holds the Launcher.

## See also

- [Install on Linux](../guides/install/linux.md)
- [Install on a Mac](../guides/install/macos.md)
