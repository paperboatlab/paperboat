# Uninstall Paperboat or an app

Do this to remove an app, or Paperboat itself. Your projects, hubs and settings stay.

## Remove one app

1. Open the Launcher on **Apps**.
2. On the app's card, open **More** and choose **Uninstall <App> (your projects stay)**.

In a terminal: `paperboat app uninstall <app>`.

## Remove Paperboat

1. On Fedora: `sudo dnf remove paperboat-cli paperboat-devel paperboat-launcher`.
2. On Ubuntu or Debian: `sudo apt remove paperboat-cli paperboat-devel paperboat-launcher`.

Removing `paperboat-cli` on Linux also removes every user's installed apps under `~/.local/share/paperboat` and stops their `paperboatd`.

On a Mac there is no uninstaller. Run `paperboat app uninstall --all` and `paperboat daemon stop`, then drag **paperboat-launcher** from Applications to the Trash. The command line's files stay in `/usr/local`; `pkgutil --files org.paperboatlab.paperboat.cli` lists them.

## What you see when it worked

The Launcher is gone from your applications menu. Your folders and hubs are where they were.

## Variations

- **Remove every app, keep Paperboat.** `paperboat app uninstall --all`.

## If it doesn't work

Apps installed under your own `PAPERBOAT_HOME` are not removed with the packages. Run `paperboat app uninstall --all` first.

## See also

- [Install on Linux](linux.md)
- [Where Paperboat keeps files](../../reference/formats.md#folders)
