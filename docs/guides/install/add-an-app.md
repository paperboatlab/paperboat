# Install an app

Paperboat's apps install one by one, so you only have the ones you use. An app brings the runtimes it computes with. A runtime is Julia, Python or OpenModelica in a version that Paperboat has tested, ready to run.

## Install from the Launcher

1. Open the Launcher and press {kbd}`Alt 1` for the **Apps** page.
2. Press **Install** on the app's card.

The card says what is going on, such as *downloading julia@1.11*. At the end a notification says *Installed Julix*, and the card has the key **Open**. On Linux the app also gets an entry of its own in your applications menu, so you can open it without the Launcher.

The first app that computes with Julia takes the longest, because Julia comes with it. A runtime that is there already isn't downloaded again.

| App | What it is for | Download | Runtimes it brings |
| --- | --- | --- | --- |
| [[apps/simplicial\|Simplicial]] | Block diagrams that run | 25 MB | None. Python and Julia come when a station first needs them |
| [[apps/articula\|Articula]] | Models in Modelica | 10 MB | OpenModelica, 290 MB |
| [[apps/julix\|Julix]] | Scripts in Julia | 14 MB | Julia, 320 MB |
| [[apps/malachite\|Malachite]] | Notes that compute | 23 MB | Julia, 320 MB, and Python, 45 MB |

## Install in a terminal

`paperboat app install` does the same. With an `@` and a version you get that version instead of the newest one.

```sh
paperboat app install julix
paperboat app install julix@0.9.3
```

`paperboat app list` shows which apps there are, and which you have:

```text
$ paperboat app list
APP         STATE      VERSION  FROM
malachite   available  0.15.6   github.com/paperboatlab/malachite
julix       installed  0.10.1   github.com/paperboatlab/julix
articula    available  0.10.1   github.com/paperboatlab/articula
simplicial  available  0.14.1   github.com/paperboatlab/simplicial
```

## Install an app from a file or a folder

Somebody may give you an app as a package, a file that ends in `.pbpkg`. Install it with [[guides/packages/from-git-or-disk|Install from Git or disk]]. Its card then says *unverified*, because nobody but the sender vouches for it.

If you work on an app yourself, Paperboat can run it from its source folder. Choose {menu}`More > Install from a folder…` on the card, or name the folder in a terminal:

```sh
paperboat app install julix --from ~/src/julix
```

What you build in that folder is what opens. You update it with git, and Paperboat leaves it alone.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| The card says **no release yet** or **no build** | There is no version of the app on your update channel, or none for your computer. [[guides/install/channel\|Another channel]] may have one. |
| *julix is installed, but to open it needs Node.js 22.18 or newer* | Julix and Malachite run on Node.js. The message ends with the command that installs it. |
| `julia@1.11` *not pulled* | Julia couldn't be downloaded, or Podman isn't there to run it. The message says which. The app is installed all the same, and Paperboat tries again when the app first needs Julia. |

## See also

- **Topics:** [[guides/launcher/manage-apps|Manage apps]], [[guides/install/update|Update Paperboat and the apps]], [[guides/install/uninstall|Uninstall Paperboat or an app]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]]
- **Reference:** [[reference/commands/apps#app-install|paperboat app install]]
