What this installs

  paperboat           the command line
  paperboatd          the background daemon the command line and the apps use
  paperboat-station   Simplicial's station host
  headers and a CMake package, for building against paperboat

All of it goes into /usr/local. Nothing else on your Mac is changed.

What it does not install

The Launcher, Paperboat's window for opening and updating your apps, is a separate download: paperboat-launcher-<version>-arm64.dmg, from the same release. Open it and drag paperboat-launcher to Applications.

You need macOS 14 or newer on Apple silicon.

Where to read more

The guide is at https://paperboatlab.org/docs/paperboat/ and the install page is https://paperboatlab.org/docs/paperboat/next/guides/install/macos.html

After installing, open a terminal and run: paperboat help
