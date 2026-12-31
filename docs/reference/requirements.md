# System requirements

What a computer needs to run Paperboat and its apps.

## Systems

| System | Versions |
| --- | --- |
| Linux, on a 64-bit Intel or AMD processor | Fedora 40, Ubuntu 24.04 or Debian 13, and every newer version of them |
| Mac, with Apple silicon | macOS 14 or newer |
| Windows | Paperboat has no version for Windows |

A [[guides/hubs/share-from-a-server|hub that stays on a server]] needs a server with Linux. People join it from any system, with a browser, a phone included. Shared on the server's network only, it needs no account anywhere.

The packages need glibc 2.38 or newer, and the C++ library of GCC 13.2 (`.rpm`) or GCC 14 (`.deb`). Ubuntu 22.04 and Debian 12 are too old: their package manager refuses the packages.

## Programs

| Program | What needs it | How it comes |
| --- | --- | --- |
| Podman, or Docker | Running Julia, Python and OpenModelica in containers, and building C++ stations | On Linux, installing Paperboat brings Podman. On a Mac you install it, or [Colima](https://github.com/abiosoft/colima) |
| Node.js 22.18 or newer | Malachite, Julix, the terminal interface and `paperboat share` | On Fedora 42 and newer, installing Paperboat brings it. For Ubuntu and Debian, [[guides/install/linux#ubuntu-and-debian\|Install on Linux]] says where to get it. On a Mac you install it |
| Tailscale 1.94 or newer | A hub that stays on a server and is reached through Tailscale | On Fedora, installing Paperboat brings it. Elsewhere, take Tailscale's [packages](https://tailscale.com/download/linux) |
| `passt` | The same: it keeps Paperboat's Tailscale apart from the rest of the computer | On Fedora, installing Paperboat brings it |
| systemd for your user | A hub that stays on a server, to start again with the computer | Linux distributions have it |
| avahi, or the name service of systemd | A hub shared on one network only, so that others find the server's `.local` name | Desktop systems have it. On a fresh Ubuntu Server, install `avahi-daemon` |
| git, curl, `ssh-keygen` of OpenSSH, and tar | git reads the lists of packages, the packages that come from a repository and the versions of a hub; curl downloads; `ssh-keygen` checks a list's signature; tar unpacks | The Linux packages bring them. A Mac has all but git, which `xcode-select --install` brings |
| CMake and a C++ compiler | Toolkits for Simplicial that are built on your computer, such as `control` | You install them, for example with `sudo dnf install cmake gcc-c++` |

Without Podman or Docker, Paperboat uses the Julia, Python and OpenModelica that are installed on your computer. [[concepts/runtimes|Runtimes and containers]] explains the difference.

## Download sizes

| Part | Size |
| --- | --- |
| Paperboat, three `.rpm` files | 110 MB |
| Paperboat, three `.deb` files | 130 MB |
| Paperboat on a Mac, two files | 145 MB |
| Podman's machine, on a Mac only | 936 MB, and 11 GB on the disk |
| Simplicial, Malachite, Julix, Articula | 10 to 30 MB each |
| Julia, for Julix and Malachite | 320 MB, and 1.1 GB on the disk |
| OpenModelica, for Articula | 290 MB, and 1.7 GB on the disk |
| Python, for Malachite | 45 MB, and 125 MB on the disk |
| The tools that build C++ stations | 310 MB, and 1 GB on the disk |

Each runtime is downloaded once and shared by all apps.

## Networks

Paperboat needs the internet to install and to update, and works without it otherwise. The Launcher's guide needs it too: {kbd}`F1` and **Learn more** open it on the website. Malachite, Julix, Articula and Simplicial bring theirs along and show them without a connection. A hub that is reached through Tailscale needs it for as long as it is shared. A hub shared on one network only needs that network, and port 30470 of the server open to it.

Paperboat downloads from GitHub, from GitHub's container registry (`ghcr.io`) and from Docker Hub (`docker.io`). Packages of Julia and Python come from the servers those languages use.

## See also

- **Topics:** [[guides/install/linux|Install on Linux]], [[guides/install/macos|Install on a Mac]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]]
