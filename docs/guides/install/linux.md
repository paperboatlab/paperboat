# Install on Linux

Do this once, on a computer that runs Fedora, Ubuntu or Debian on x86_64.

## Before you start

Check [What you need](../../reference/requirements.md). Fedora 40 and 41, Ubuntu and Debian ship a Node.js older than 22.18, which Malachite, Julix and the terminal interface need. For those, the steps below add [NodeSource's](https://nodesource.com/) repository first. Its setup script runs as root: to read it first, download it and then run it with `sudo bash`.

Fedora 42 and newer already have Node.js 22.18. The packages recommend `nodejs` (dnf and apt install it unless told not to) and require git, and suggest podman without requiring it. A release's three packages must come from the same release.

## Steps

1. Download the three packages of one release, `paperboat-cli`, `paperboat-devel` and `paperboat-launcher`, from the [download page](https://paperboatlab.org/download/) or the [releases page](https://github.com/paperboatlab/paperboat/releases).
2. On **Fedora 40 or 41** only, add NodeSource:

   ```sh
   curl -fsSL https://rpm.nodesource.com/setup_22.x | sudo bash -
   ```

3. On **Fedora**, install podman, Node.js and the three packages:

   ```sh
   sudo dnf install podman nodejs
   sudo dnf install ./paperboat-cli-*.x86_64.rpm ./paperboat-devel-*.x86_64.rpm ./paperboat-launcher-*.x86_64.rpm
   ```

4. On **Ubuntu** or **Debian**, install podman, Node.js and the three packages:

   ```sh
   sudo apt install curl podman
   curl -fsSL https://deb.nodesource.com/setup_22.x | sudo bash -
   sudo apt install nodejs
   sudo apt install ./paperboat-cli_*_amd64.deb ./paperboat-devel_*_amd64.deb ./paperboat-launcher_*_amd64.deb
   ```

## What you see when it worked

**Paperboat Launcher** is in your applications menu, and `paperboat about` prints the version.

## Variations

- **Docker instead of podman.** Paperboat uses docker when podman is not there.
- **No container engine.** The runtimes then use the Julia, Python or OpenModelica on your `PATH`. You cannot build C++ stations without podman or docker.

## If it doesn't work

- The package manager refuses the packages: your system is older than [What you need](../../reference/requirements.md) lists.
- `paperboat app open` names a command to install Node.js: run that command.

## See also

- [Check a download](check-a-download.md)
- [Install an app](add-an-app.md)
- [Troubleshooting](../../troubleshooting.md)
