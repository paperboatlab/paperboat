# Manage apps

The **Apps** page of the Launcher has a card for each app. The card tells you which version you have and what it computes with, and has the keys that open, stop, update and remove the app.

![The card of Julix, marked running, with the More menu open.](../../shots/paperboat-manage-apps-more-light.webp)

*What you need less often is in the More menu of a card.*

## Read a card

| On the card | What it tells you |
| --- | --- |
| The words beside the mark | *running* while the app is open. An app you don't have says *available*, *in the index*, *no release yet* or *no build*. During an install or an update they name the step, such as *downloading omc@1.27* |
| **From** | Where the app comes from: its page on GitHub, a [[guides/packages/index-add\|package index]], a file, or your own checkout |
| **Version** or **Package** | The version you have. An arrow with a second version means that a newer one is out |
| **Runtimes** | What the app computes with, and how it runs here: `julia 1.11.9 · ready` in a container, or `this computer's Julia 1.11` without one |

## Open an app

Press **Open**. The app opens in a window of its own, on its Start page, where you choose a folder to work in. If a [[concepts/hubs|hub]] is in use, the app skips the Start page and opens in the hub. An app that is open already comes to the front.

In a terminal you name the folder, and the window opens in it:

```text
$ paperboat app open julix ~/pendulum
started julix-30473 on /home/mei/pendulum · http://127.0.0.1:30473/
```

The address at the end is where the app runs on your computer. You can open it in a browser too, but only the app's own window has your system's file dialogs.

## Stop an app

**Stop** on the card ends the app in every folder it is open in. To end it in one folder only, use its row under [[guides/launcher/sessions|Active sessions]]. [[guides/launcher/sessions#close-the-last-window|Closing the last window]] of a session ends it too. Either way the Launcher [[reference/launcher#closing-an-app-with-unsaved-changes|asks first]] about a change that isn't saved, and you can keep the window open.

## Update or remove an app

The **Update** key is there when a newer version that runs with your Paperboat is out on your [[guides/install/channel|update channel]]. A version that needs a newer Paperboat is named on the card instead; [[guides/install/update|Update Paperboat and the apps]] has the details, among them what an update [[guides/install/update#update-an-app|asks]] about your packages. To remove an app, choose {menu}`More > Uninstall Julix (your projects stay)`. The packages that came with it go too, and those that you installed stay. The **More** menu also links to the release notes of your version and of the newer one.

## Open a results file

A run saved by one of the apps is a file that ends in `.pbr`. On Linux, open it from your file manager with **Paperboat Launcher**, or type:

```sh
paperboat-launcher step-response.pbr
```

The Launcher opens it in the app that wrote it, and in another app that can show it when that one isn't installed.

## Commands

| Command | What it does |
| --- | --- |
| `paperboat app list` | Lists the apps with their state and version |
| `paperboat app open <app> [<folder>]` | Opens an app, in a folder if you name one |
| `paperboat app stop <app>` | Ends every session of an app |
| `paperboat app update <app>` | Updates an app |
| `paperboat app uninstall <app>` | Removes an app |

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| **Install** is greyed out and there is no **More** menu | A remote hub is in use, and its apps belong to the server. Press **Close hub** in the **Hubs** window to go back to your own computer. |
| *julix needs Node.js 22.18 or newer* | Julix and Malachite run on Node.js. The message ends with the command that installs it. |
| An app isn't on the page | The page has the apps of Paperboat Lab and of the package indexes you added. Add the index that has it, or install it from a file. |

## See also

- **Topics:** [[guides/install/add-an-app|Install an app]], [[guides/launcher/sessions|See and stop what runs]], [[guides/hubs/open|Open and close a hub]]
- **Reference:** [[reference/launcher#apps|The Apps page]], [[reference/commands/apps|Commands for apps and sessions]]
