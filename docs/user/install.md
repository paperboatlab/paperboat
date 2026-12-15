# Install, channels and known limitations

How to install Paperboat on Fedora, Ubuntu and macOS, the update channels and how updating works, and what does not work yet. The packages are on the [releases page](https://github.com/paperboatlab/paperboat/releases) (and the [download page](https://paperboatlab.org/download/)).

## What you need

- **Linux** (x86\_64) with **glibc 2.38** or newer and a recent libstdc++ (GCC 13.2's for the rpm, GCC 14's for the deb): **Fedora 40** or newer (rpm), **Ubuntu 24.04** or newer, or **Debian 13** or newer (deb). Ubuntu 22.04 and Debian 12 are too old: their package manager refuses the packages.
- **macOS**: 14 or newer, on Apple silicon (arm64).
- **Node.js 22.18** or newer: Malachite, Julix and the terminal UI run on it. Fedora 42 and newer have it; for Fedora 40 and 41, Ubuntu and Debian the lines below add [NodeSource's](https://nodesource.com/) (their own is older). On macOS: `brew install node` or the installer from [nodejs.org](https://nodejs.org/). The deb, and the rpm from Paperboat 0.6.0, recommend `nodejs` (dnf and apt install it with them, unless told not to). Only the apps whose `app.toml` says `needs = ["node"]` (Julix and Malachite) need it: without it, `paperboat app install julix` installs the app but says so, and `app open` refuses, naming the command that installs it here (`sudo dnf install nodejs`, `sudo apt install nodejs`, `brew install node`). On macOS, from Paperboat 0.6.0, the CLI and the Launcher look for programs where `paperboatd` does: after `PATH`, in `/opt/homebrew/bin` (Homebrew), `/usr/local/bin` (the nodejs.org installer), `/opt/podman/bin` and Docker's. So they find `node` and `brew` even when the Launcher is opened from the Finder or the Dock, whose `PATH` has none of them.
- **git** fetches the indexes (the apps and packages you can install) and packages that come from a repository. The packages require it (`git-core` for the rpm, `git` for the deb), so dnf and apt install it with them; in 0.7.0 and before, a system without it showed, on every command, that the default index "can't be reached", with no reason. Without git, `paperboat` now says so (`git is not installed`), not that you are offline; on macOS git comes with the Xcode command line tools (`xcode-select --install`) or `brew install git`. Apps and packages from a folder or a `.pbpkg` still install without it, and so do an app's own releases from GitHub.
- **Podman** (or Docker) runs the Julia, Python and OpenModelica runtimes in containers. The packages suggest it but don't require it: without it, runtimes run natively, from the Julia, Python or OpenModelica on your `PATH`. A C++ station's module is built only in a container: to build or pack one (`paperboat module build`, Simplicial's `pack`, Articula's export to a `.pst`) you need podman or docker, but no compiler or CMake (from 0.4.0; in 0.3.1 `module build` refuses).

## Install

Each release has three packages per system: `paperboat-cli` (`paperboat` and the daemon `paperboatd`, with the runtimes and the registries), `paperboat-devel` (headers and the CMake package; the CLI needs it) and `paperboat-launcher` (the Launcher). Install all three from the same release.

The `curl … | sudo bash -` lines below run NodeSource's setup script as root: it adds NodeSource's package repository and its signing key, so your package manager installs and updates Node.js 22 from there. To read the script first, open its URL in a browser, or save it with `curl -fsSL -o setup.sh <url>` and run `sudo bash setup.sh`.

**Fedora 40 and 41**, first (their Node.js is older than 22.18):

```sh
curl -fsSL https://rpm.nodesource.com/setup_22.x | sudo bash -
```

**Fedora** (rpm):

```sh
sudo dnf install podman nodejs
sudo dnf install ./paperboat-cli-*.x86_64.rpm ./paperboat-devel-*.x86_64.rpm ./paperboat-launcher-*.x86_64.rpm
```

**Ubuntu** and **Debian** (deb; the `curl` line adds NodeSource's repository, as above):

```sh
sudo apt install curl podman
curl -fsSL https://deb.nodesource.com/setup_22.x | sudo bash -
sudo apt install nodejs
sudo apt install ./paperboat-cli_*_amd64.deb ./paperboat-devel_*_amd64.deb ./paperboat-launcher_*_amd64.deb
```

**macOS**: open `paperboat-<version>-Darwin.pkg` (the CLI, into `/usr/local`), then `paperboat-launcher-<version>-arm64.dmg` and drag **paperboat-launcher** to Applications. Install podman too (`brew install podman`, then `podman machine init` once): sessions and stations run in their containers on a Mac as on Linux, and paperboat starts podman's machine when it is stopped (see [Known limitations](install.md#known-limitations)).

### Checking the packages

Every file of a release is attested by the workflow that built it (GitHub's build provenance): the attestation says which commit of `paperboatlab/paperboat` and which workflow run made it. With the GitHub CLI, check a downloaded package before you install it:

```sh
gh attestation verify paperboat-cli-*.x86_64.rpm --repo paperboatlab/paperboat \
  --signer-workflow paperboatlab/paperboat/.github/workflows/package.yml
```

It prints the workflow and commit when the release workflow built the file, and fails otherwise (`--signer-workflow` refuses an attestation from any other workflow of the repository). Each release also lists the SHA-256 of its files in `SHA256SUMS` (`sha256sum -c SHA256SUMS --ignore-missing`). The packages themselves aren't signed yet.

### First start

Open **Paperboat Launcher** from the applications menu (on macOS, **paperboat-launcher** in Applications), or run `paperboat launcher`. The daemon starts on first use; a runtime's container image is pulled the first time an app asks for that runtime, so the first run of each takes longer.

Install the apps from the Launcher's **Apps** page (**Install**), or from a terminal:

```sh
paperboat app install simplicial
```

An app installs the newest version on your channel (below: on beta, the newer of its newest beta and newest release), with the runtimes it uses.

## Update channels

Paperboat and every app follow the same rule: each channel offers its newest, and only when it is newer than what you have, so switching channels never moves you back; a fresh install takes the same newest.

- **release** (the default): the newest release, tested versions only.
- **beta**: the newest of beta and release, the next version early. An app at release 0.5.1 whose newest beta is 0.5.1-beta.2 is offered its newest release 0.6.0; an app whose last beta is a year old installs and updates to its newest release.
- **dev**: the newest of nightly, beta and release. Each app's CI builds main every night into the GitHub pre-release tagged `nightly`, its version `X.Y.Z-nightly.<date>.g<commit>` (above the newest tag before it, a beta or rc included), and Update installs it. Paperboat itself has no nightly: the update check names main's newest commit when yours isn't built from it, opens it on GitHub, and you build it from a checkout ([Building from source](../technical/building.md)); main has no package.

A version with a `-` part (`0.6.1-beta.1`, `0.6.1-rc1`) is a beta, one without a release, whatever GitHub's pre-release flag says.

`paperboat channel` shows the channel and `paperboat channel beta` sets it (kept in `<PAPERBOAT_HOME>/config.toml` as `channel`); the Launcher has it in {menu}`Settings > Launcher`. The channel decides what `paperboat update`, `app update` and the Launcher's **Update** keys offer, and which version `app install` picks.

### Updating

`paperboat update` says whether a newer version is on your channel. `paperboat update --install` downloads its packages, checks each against the release's SHA-256, and installs them with your system's installer, which asks for your password. In the Launcher, **Check for updates** (in About, and in {menu}`Settings > Launcher`) does the same, and **Automatic updates** there checks at start and every six hours, and asks before it installs. Once the packages are installed, the Launcher asks for a restart: the open Launcher is still the old version until then.

From Paperboat 0.5.0, the running `paperboatd` of the version before is restarted for you when nothing runs in it: by the update, by the package's own install script (`dnf`, `apt`), by `paperboat` the next time it connects, or by the daemon itself once its runtimes end. While a runtime runs in it, it keeps serving the version before, and `paperboat` says so in one line on each command (`paperboat daemon status` and `paperboat about` note it too); `paperboat daemon stop` restarts it and ends its runtimes. The rpm and deb install scripts stop an idle `paperboatd` of the release before, so an update from 0.4.0 doesn't leave the old one serving either.

## Known limitations

- **No Windows build** yet ([paperboat#3](https://github.com/paperboatlab/paperboat/issues/3)).

- **macOS: runtimes in containers**. Sessions and stations run in podman's machine (or Colima), which paperboat starts when it is stopped (about 10 s) and stops when it is idle, if it started it. A folder the machine doesn't share (outside your home folder) is refused, saying how to share it. Natively only when no engine can run, and the session says why. Docker Desktop is expected to work like Colima, not tested ([paperboat#1](https://github.com/paperboatlab/paperboat/issues/1)).

- **macOS: Simplicial's Mac build comes with 0.7.0**; before that, Simplicial runs on Linux only.

- **macOS: Articula checks and simulates in OpenModelica's container**, so it needs podman (or Colima). With no engine, a check or a simulation fails, saying that *OpenModelica can't run on a Mac yet*. Cancel doesn't stop a running simulation there yet ([paperboat#1](https://github.com/paperboatlab/paperboat/issues/1)).

- **macOS: the pkg and the dmg aren't notarized yet**, so Gatekeeper quarantines them when they are downloaded, and macOS says they can't be opened or are damaged. Clear that before opening them, and again for the Launcher's app once it is copied out of the dmg. Only files downloaded in a browser are quarantined (those fetched with `curl`, `gh release download` or `paperboat update` aren't), and the lines are safe on either. Run the first in the folder where you saved the files (`~/Downloads` is where a browser puts them):

  ```sh
  cd ~/Downloads  # or the folder where you saved the files
  xattr -c paperboat-*.pkg paperboat-launcher-*.dmg
  xattr -cr /Applications/paperboat-launcher.app
  ```

- **Linux: x86\_64 only**, on Fedora 40, Ubuntu 24.04, Debian 13 or newer ([What you need](install.md#what-you-need)).

- **Linux: the Launcher's package of 0.7.0 and before doesn't require all its libraries.** Its rpm doesn't name `libgbm` and `libasound`, and its deb doesn't name `libgbm`; a desktop usually has them already. On a system without them (dnf with `install_weak_deps=False`, a minimal install), that Launcher doesn't start: `libgbm.so.1` is missing. Install them by hand: `sudo dnf install mesa-libgbm alsa-lib`, or `sudo apt install libgbm1`; the next release's packages require them ([paperboat#538](https://github.com/paperboatlab/paperboat/issues/538)).

- **Toolkits installed with Paperboat 0.5.0 aren't updated with Simplicial.** `paperboat app update simplicial` installs the toolkits again for the new Simplicial, but not those installed under 0.5.0, and `package doctor` doesn't say them; when `paperboat check` says a toolkit isn't loaded, remove its package and install it again ([paperboat#537](https://github.com/paperboatlab/paperboat/issues/537)).

- **Python packages are on this computer only:** `paperboat package add python` installs them for you, in every folder ([Add a package](tasks.md#add-a-package)), on this computer only, so another computer needs them added again (it says so after each add) ([paperboat#158](https://github.com/paperboatlab/paperboat/issues/158)).

- **Hubs need Malachite.** Julix, Articula and Simplicial can connect to a hub, but only with Malachite installed: without it they work in plain folders ([Hubs](../concepts/hubs.md)).

- **Python figures aren't shown yet**: a matplotlib or plotly figure in a Python cell only says so in its output; for plots, use a Julia cell with JulixPlot ([paperboat#158](https://github.com/paperboatlab/paperboat/issues/158)).
