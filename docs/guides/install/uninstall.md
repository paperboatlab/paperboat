# Uninstall Paperboat or an app

You can remove one app and keep the rest, or remove Paperboat with everything it installed. Your projects, your hubs and your settings stay in both cases.

## Remove an app

On the **Apps** page of the Launcher, open **More** on the app's card and choose **Uninstall Julix (your projects stay)**. Stop the app first if it runs: its card then has the key **Stop**.

In a terminal:

```text
$ paperboat app uninstall julix
removed julix; your projects stay
```

The packages that came with the app go too. The runtimes stay, because other apps may use them.

## Remove Paperboat on Linux

On Fedora:

```sh
sudo dnf remove paperboat-cli paperboat-devel paperboat-launcher
```

On Ubuntu and Debian:

```sh
sudo apt remove paperboat-cli paperboat-devel paperboat-launcher
```

This also stops Paperboat and removes the installed apps, for every user of the computer.

If you keep Paperboat's files in a folder of your own, with the variable `PAPERBOAT_HOME`, the package manager doesn't know about it. Type `paperboat app uninstall --all` before you remove the packages.

## Remove Paperboat on a Mac

A Mac has no uninstaller for the command line, so you remove the parts one by one.

1. Remove the apps and stop the service:

   ```sh
   paperboat app uninstall --all
   paperboat daemon stop
   ```

2. Drag **paperboat-launcher** from Applications to the Trash.
3. The files of the command line are in `/usr/local`. This line lists them, so that you can delete them:

   ```sh
   pkgutil --files org.paperboatlab.paperboat.cli
   ```

## What stays

| What | Where |
| --- | --- |
| Projects and hubs | The folders you made them in. New hubs go into `paperboat` in your Documents folder |
| Settings, packages and the list of your hubs | `~/.local/share/paperboat` |
| Julia, Python and OpenModelica | Podman's or Docker's own store. `podman image ls` lists them, and `podman image rm` removes one |

## See also

- **Topics:** [[guides/install/linux|Install on Linux]], [[guides/install/macos|Install on a Mac]], [[guides/launcher/manage-apps|Open, update and remove apps]]
- **Reference:** [[reference/formats#folders|Where Paperboat keeps files]]
