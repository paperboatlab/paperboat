# Install on Linux

Paperboat runs on Fedora 40, Ubuntu 24.04, Debian 13 and every newer version of them, on a computer with a 64-bit Intel or AMD processor. You download packages and install them with your system's package manager. The three of a desktop computer are 110 to 130 MB together.

## Download the packages

Take the packages for your system from the [download page](https://paperboatlab.org/download/) or from the [releases on GitHub](https://github.com/paperboatlab/paperboat/releases). Their names end in `.rpm` for Fedora and in `.deb` for Ubuntu and Debian. Take all of them from the same release, because they only fit each other.

| Package | What it brings |
| --- | --- |
| `paperboat-cli` | The command `paperboat`, and the service behind it |
| `paperboat-devel` | What C++ stations are built with |
| `paperboat-launcher` | The window where you install and open the apps |

Each release also has them under names without a version, so `https://github.com/paperboatlab/paperboat/releases/latest/download/paperboat-cli.rpm` is always the newest command line. If you want proof that the files are the published ones, [[guides/install/check-a-download|check the download]] before you go on.

With `paperboat-cli` come the programs that Paperboat works with. **Podman** runs Julia, Python and OpenModelica in containers: closed boxes that bring everything they need, so none of the three has to be on your computer. **Node.js** runs Malachite, Julix and Paperboat's terminal interface. **Tailscale** gives a [[guides/hubs/share-from-a-server|hub that stays on a server]] its address; installing it switches nothing on.

## Fedora

Open a terminal in the folder with the packages and type:

```sh
sudo dnf install ./paperboat-cli*.rpm ./paperboat-devel*.rpm ./paperboat-launcher*.rpm
```

On Fedora 40 and 41, Node.js is older than the 22.18 that Paperboat needs. Add the packages of [NodeSource](https://nodesource.com/), which has a newer one, before you type the line above:

```sh
curl -fsSL https://rpm.nodesource.com/setup_22.x | sudo bash -
```

## Ubuntu and Debian

```sh
sudo apt install curl podman
curl -fsSL https://deb.nodesource.com/setup_22.x | sudo bash -
sudo apt install nodejs
sudo apt install ./paperboat-cli*.deb ./paperboat-devel*.deb ./paperboat-launcher*.deb
```

The Node.js of Ubuntu and Debian doesn't run the apps: it is too old on Ubuntu 24.04 and Debian 13, and on Ubuntu 26.04 it lacks what they need. The second line adds the packages of NodeSource, which has one that does.

The second line runs a script from the internet as root. The script adds NodeSource's package list and its signing key. To read it before it runs, save it first:

```sh
curl -fsSL -o setup.sh https://deb.nodesource.com/setup_22.x
less setup.sh
sudo bash setup.sh
```

Ubuntu and Debian have no Tailscale of their own. For a hub that stays on a server, add [Tailscale's packages](https://tailscale.com/download/linux).

## On a server

A server that [[guides/hubs/share-from-a-server|shares a hub]] needs the command line alone. On Fedora 42 or newer that is one file:

```sh
curl -LO https://github.com/paperboatlab/paperboat/releases/latest/download/paperboat-cli.rpm
sudo dnf install ./paperboat-cli.rpm
```

openSUSE Tumbleweed and Leap 16 take the same file. Ask zypper for the programs that come with it, and tell it that the file carries no signature:

```sh
sudo zypper install --recommends --allow-unsigned-rpm ./paperboat-cli.rpm
```

## Open the Launcher

**Paperboat Launcher** is now in your applications menu. The command works in every terminal:

```text
$ paperboat about
paperboat 0.20.1 (release)
paperboatd not running (it starts when needed)
apps: none installed
toolkits: none installed
```

The word in brackets is your [[concepts/channels|update channel]]. `paperboatd` is the service behind the command: it runs Julia, Python and OpenModelica for the apps. It starts when an app needs it, and stops by itself when nothing has used it for ten minutes.

The next step is to [[guides/install/add-an-app|install an app]].

## Use an Arduino board

With `paperboat-cli` installed, whoever sits at the computer can use a board that has Arduino's own USB numbers, without joining a group. A board with one of the common serial chips, such as CH340, FTDI or CP210x, needs the right to use serial ports, which most systems give through a group: `sudo usermod -aG dialout "$USER"`, then sign out and in.

## Use Docker, or no containers

Paperboat uses Podman when it is there, and Docker otherwise. You don't have to set anything.

Without either, Paperboat runs the Julia, Python and OpenModelica that are installed on your computer. That works for most things, with two differences: they aren't kept apart from the rest of your computer, and C++ stations can't be built. [[concepts/runtimes|Runtimes and containers]] explains what a container protects.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| dnf or apt says that something the packages need is missing | Your system is older than those named above, or the packages come from different releases. Compare your system with the [[reference/requirements\|system requirements]], and download them again from one release. |
| *julix is installed, but to open it needs Node.js 22.18 or newer* | Node.js is missing or too old. The message ends with the command that installs it. |
| The Launcher isn't in the applications menu | Sign out and in again, so that your desktop reads the menu anew. `paperboat launcher` opens it from a terminal meanwhile. |

## See also

- **Topics:** [[guides/install/add-an-app|Install an app]], [[guides/install/update|Update Paperboat and the apps]], [[guides/install/uninstall|Uninstall Paperboat or an app]]
- **Reference:** [[reference/requirements|System requirements]]
