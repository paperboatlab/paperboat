# Install on a Mac

Paperboat runs on a Mac with Apple silicon and macOS 14 or newer. You install two files, one for the command line and one for the Launcher, then two programs that Paperboat works with. The two files together are about 145 MB.

## Download the two files

Take both from the [download page](https://paperboatlab.org/download/), or from one of the [releases on GitHub](https://github.com/paperboatlab/paperboat/releases).

| File | What it brings |
| --- | --- |
| `paperboat-<version>-Darwin.pkg` | The command `paperboat`, and the service behind it |
| `paperboat-launcher-<version>-arm64.dmg` | The Launcher, where you install and open the apps |

If you want proof that the files are the published ones, [[guides/install/check-a-download|check the download]] before you go on.

## Let macOS open them

The two files aren't notarized: Apple hasn't looked at them. macOS puts a quarantine mark on such a file when a browser downloads it, and then says that the file can't be opened or is damaged. Remove the mark in a terminal:

```sh
cd ~/Downloads  # or the folder where you saved the files
xattr -c paperboat-*.pkg paperboat-launcher-*.dmg
```

Files that you fetch with `curl` or `gh`, and those of a later `paperboat update`, don't get the mark. The two lines do no harm to them.

## Install the command line

Open the `.pkg`. The installer shows a welcome, a read-me and the licence, and asks for your password. It puts everything into `/usr/local` and changes nothing else on your Mac.

## Install the Launcher

1. Open the `.dmg` and drag **paperboat-launcher** to **Applications**.
2. The copy has a quarantine mark of its own. Remove it:

```sh
xattr -cr /Applications/paperboat-launcher.app
```

## Add Node.js and Podman

Malachite, Julix and Paperboat's terminal interface run on Node.js 22.18 or newer. Julia, Python and OpenModelica run in containers, closed boxes that bring everything they need, and Podman runs those. With [Homebrew](https://brew.sh/) you get both:

```sh
brew install node podman
paperboat runtime machine init
```

On a Mac, containers need a small Linux computer that runs inside yours, a machine. The second line makes it, once. It downloads 936 MB and takes 11 GB of disk. From then on Paperboat starts the machine when an app needs it, which takes about ten seconds, and stops it again when nothing uses it.

You can leave the second line out. The Launcher then says on its **Runtimes** page that *Podman needs its virtual machine*, with the key **Make the machine**, which does the same.

Without Homebrew, take the installers of [Node.js](https://nodejs.org/) and [Podman](https://podman.io/). Paperboat finds both, wherever these installers put them.

Paperboat also uses git, to read the lists of packages you can install. If `git --version` finds nothing, `xcode-select --install` brings it.

## Open the Launcher

Open **paperboat-launcher** from Applications. The command works in every terminal: `paperboat about` prints the versions that are installed.

The next step is to [[guides/install/add-an-app|install an app]].

## Keep your projects in your home folder

The machine sees the files in your home folder. A project elsewhere, on an external disk for example, can't be read by the Julia that runs in it. The app then says so, and the message gives the commands that share the folder with the machine.

## Use Colima or Docker Desktop

Paperboat also works with [Colima](https://github.com/abiosoft/colima). When Podman isn't there and Colima runs, Paperboat reaches it with the `docker` command. Docker Desktop is expected to work in the same way, but isn't tested.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| macOS says that the file can't be opened or is damaged | The quarantine mark is still there. Repeat the `xattr` line for the file, and for the Launcher in Applications. |
| *Podman needs its virtual machine (a 936 MB download)* | Press **Make the machine** on the notification, or type `paperboat runtime machine init`. |
| *Articula opens here, but can't check or simulate yet* | Podman or its machine is missing, and OpenModelica has no release for the Mac to use instead. Install Podman as above. |
| *julix is installed, but to open it needs Node.js 22.18 or newer* | Node.js is missing or too old. The message ends with the command that installs it. |
| *The paperboat command is older than the Launcher* | Only one of the two files was replaced. Press **Update the CLI** on the notification. |

## See also

- **Topics:** [[guides/install/add-an-app|Install an app]], [[guides/install/update|Update Paperboat and the apps]], [[guides/install/uninstall|Uninstall Paperboat or an app]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]]
- **Reference:** [[reference/requirements|System requirements]]
