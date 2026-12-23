# Install on a Mac

Do this once, on a Mac with Apple silicon and macOS 14 or newer.

The package and the disk image are not notarized. Files you download in a browser are quarantined, and macOS says they cannot be opened or are damaged until you clear that (step 2 and step 5).

## Steps

1. Download `paperboat-<version>-Darwin.pkg` and `paperboat-launcher-<version>-arm64.dmg` from the [download page](https://paperboatlab.org/download/) or the [releases page](https://github.com/paperboatlab/paperboat/releases).
2. In the folder where you saved them, clear the quarantine:

   ```sh
   cd ~/Downloads  # or the folder where you saved the files
   xattr -c paperboat-*.pkg paperboat-launcher-*.dmg
   ```

3. Open the `.pkg` to install the command line into `/usr/local`.
4. Open the `.dmg` and drag **paperboat-launcher** to Applications.
5. Clear the quarantine of the copied app:

   ```sh
   xattr -cr /Applications/paperboat-launcher.app
   ```

6. Install Node.js 22.18 or newer: `brew install node`, or the installer from [nodejs.org](https://nodejs.org/).
7. Install podman, and make its machine once:

   ```sh
   brew install podman
   paperboat runtime machine init
   ```

Only files downloaded in a browser are quarantined; files fetched with `curl`, `gh release download` or `paperboat update` are not, and the `xattr` lines are safe on either. git comes with Xcode's command line tools (`xcode-select --install`) or `brew install git`.

## What you see when it worked

**paperboat-launcher** opens from Applications, and `paperboat about` prints the version.

## Variations

- **Colima instead of podman.** Paperboat uses a running Colima through docker.
- **Docker Desktop.** It is expected to work like Colima, but it is not tested.

## If it doesn't work

- A folder outside your home folder is refused by a runtime: podman's machine does not share it. The message says how to share it.
- `node` or `brew` is installed but not found: the CLI and the Launcher also look in `/opt/homebrew/bin`, `/usr/local/bin`, `/opt/podman/bin` and Docker's folder.

## See also

- [Runtimes and containers](../../concepts/runtimes.md)
- [Install an app](add-an-app.md)
- [Troubleshooting](../../troubleshooting.md)
