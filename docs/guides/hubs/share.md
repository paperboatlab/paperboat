# Share a hub

Let other people into the [[concepts/hubs|hub]] on your computer for a while: an afternoon, a lab session. They work in it from their browser, with nothing to install, edit notes, scripts, models and flows together with you, run code, and see who has which file open. It is shared for as long as the command runs, and whoever has the address and the developer code comes in. For a hub that stays shared, where each person comes in with a link of their own, see [[guides/hubs/share-from-a-server|Share a hub from a server]].

![Malachite in a browser with the note arm-motor open and, in the bar, the disc of a second person.](../../shots/paperboat-share-hub-light.webp)

*Tomas sees Mei's hub in a browser. The disc in the bar shows that both have the note open.*

## Before you start

Malachite and Simplicial must be [[guides/install/add-an-app|installed]], because they serve the hub. Julix and Articula are shared as well when you have them.

A shared hub answers on this computer only, at `127.0.0.1`. Guests reach it through an SSH connection, a safe tunnel into your computer. So each guest needs a login here, or on a server where you keep the hub and share it from.

## Share it

Type `paperboat share` with the hub's folder and `--run-code`. The command goes on running; {kbd}`Ctrl C` ends the sharing with everything it started.

```text
$ paperboat share ~/Documents/paperboat/"Furuta Lab" --run-code
Shared hub http://127.0.0.1:30470/h/h_my0nhgz65d3f7adb/
Running code is on: anyone who signs in can run any code on this computer, as your user.
Give the code only to people you trust with this computer.
Developer code <five groups of five letters and digits>
```

> [!warning] Only for people you trust with the computer
> Code that a guest runs can read, change and delete all your files, not only those of the hub.

To let somebody in who may edit and not run code, share the hub with [[guides/hubs/share-from-a-server#who-can-reach-the-hub|invitation links]] instead, which works on your own Linux computer too: you choose for each person what they may do.

Every guest needs two things: the address after *Shared hub* and the developer code. The code stays the same the next time you share this hub. Capitals, dashes and spaces don't matter when a guest types it.

## Let a guest in

1. The guest opens the tunnel on their own computer and leaves it running:

   ```sh
   ssh -N -L 30470:127.0.0.1:30470 mei@lab-computer
   ```

   `mei@lab-computer` stands for the login and the name of your computer.
2. They open the address in a browser. The page asks for the **Code** and **Your name**.
3. After **Continue**, [[guides/hubs/join#the-hubs-page|the hub's page]] opens, with a card for each app. **Open** on a card opens the app on the hub.

A guest who has Paperboat can [[guides/hubs/connect-remote|connect the Launcher to the hub]] instead of using a browser. A sign-in lasts a week. When a guest signs out, everything that they started stops.

## Take part yourself

Your own windows take part. While the command runs, a window of yours that has the hub open works live with your guests: what you type reaches them at once, under the [[guides/hubs/settings|author name]] of the hub, and theirs appears in your window. Code that you run in your own window runs apart from the code that your guests run. To compute together with them, open the address in your browser as well, with the code and your name.

The guide of each app says what its window shows of the others: [Malachite](pb:malachite/guides/share/share-a-hub), [Julix](pb:julix/guides/share/share-a-hub), [Simplicial](pb:simplicial/guides/share/work-in-a-shared-hub) and [Articula](pb:articula/guides/share/work-in-a-shared-hub).

## What guests can do

| Guests can | Guests can't |
| --- | --- |
| Open, make, change and delete the files of this hub | See your other hubs and folders |
| Check models and run flows | Run cells in Python |
| Run Julia scripts, Julia cells and simulations of models | Install packages or change the hub's settings |
| Bring back an older version of a note | |

One Julia runs for all of your guests, so they see the same variables and who started a run. An example that is open read-only can't be shared this way.

A flow on a [station](pb:simplicial/concepts/flows-and-stations) of your own runs for guests if the station is written in C++ or exported from Articula, and is in the hub as a `.pst` file. Guests can't start one that is written in Python or Julia.

The [[guides/hubs/history|history]] names the guest beside each version they made, so you see who wrote what and can go back.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Julix is not shared. Update Julix to share it.* | The installed version can't be shared. [[guides/install/update\|Update the app]] |
| *say who may reach the hub: --open anywhere\|tailscale\|network*, or the question **Open to** | You left out `--run-code`, so the command is about to [[guides/hubs/share-from-a-server\|share the hub with invitation links]]. Add `--run-code` for a developer code |
| *Sharing as root: a guest who may run code works with the rights of root on this computer.* | You typed the command as `root`. Stop it with {kbd}`Ctrl C`, and share the hub as an ordinary user |
| *Choose a registered hub folder.* | The folder isn't a hub, or it isn't on your list. [[guides/hubs/create\|Make or add it]] first |
| *This hub is shared already. Stop that share first.* | It is shared from another terminal: press {kbd}`Ctrl C` there, or use the address and the code that share has printed. Or it is a [[guides/hubs/share-from-a-server\|hub that stays]]: `paperboat share --stop` with its folder ends that |
| *address already in use* | Another hub is shared at the moment, or a program holds port 30470. Set another port with `PAPERBOAT_SHARE_PORT=30480 paperboat share …`, and use it in the tunnel too |
| *paperboat share: … so the share stops.* | A program of an app has ended or couldn't be started. The terminal shows only what Paperboat says; what the apps print is in the file `share.log`, and the line after the message names it. Read it, then share again |
| The browser gets no page at an address of your own, such as a proxy's | The share answers to `127.0.0.1` and its port only. Use the tunnel, with the same port at both ends |

## See also

- **Topics:** [[guides/hubs/share-from-a-server|Share a hub from a server]], [[guides/hubs/connect-remote|Connect to a remote hub]], [[guides/hubs/organise|Rename, move or remove a hub]]
- **Reference:** [[reference/commands/hubs#share|paperboat share]]
