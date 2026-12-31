# Share a hub

Let other people into the hub on your computer for a while: an afternoon, a lab session. They work in it from their browser, with nothing to install, edit notes, scripts, models and flows together with you, and see who has which file open. It is shared for as long as the command runs, and whoever has the address and the developer code comes in. For a hub that stays on a server, where each person comes in with a link of their own, see [[guides/hubs/share-from-a-server|Share a hub from a server]].

![Malachite in a browser with the note arm-motor open and, in the bar, the disc of a second person.](../../shots/paperboat-share-hub-light.webp)

*Tomas sees Mei's hub in a browser. The disc in the bar shows that both have the note open.*

## Before you start

Malachite and Simplicial must be [[guides/install/add-an-app|installed]], because they serve the hub. Julix and Articula are shared as well when you have them.

A shared hub answers on this computer only, at `127.0.0.1`. Guests reach it through an SSH connection, a safe tunnel into your computer. So each guest needs a login here, or on a server where you keep the hub and share it from.

## Share it

Type `paperboat share` with the hub's folder. The command goes on running; {kbd}`Ctrl C` ends the sharing with everything it started.

```text
$ paperboat share ~/Documents/paperboat/"Furuta Lab"
Shared hub http://127.0.0.1:30470/h/h_my0nhgz65d3f7adb/
Developer code <five groups of five letters and digits>
```

Every guest needs two things: the address after *Shared hub* and the developer code. The code stays the same the next time you share this hub. Capitals, dashes and spaces don't matter when a guest types it.

## Let a guest in

1. The guest opens the tunnel on their own computer and leaves it running:

   ```sh
   ssh -N -L 30470:127.0.0.1:30470 mei@lab-computer
   ```

   `mei@lab-computer` stands for the login and the name of your computer.
2. They open the address in a browser. The page asks for the **Code** and **Your name**.
3. After **Continue**, Malachite opens on the hub. A click on a flow opens it in Simplicial, and {kbd}`Alt A` lists all the apps.

A guest who has Paperboat can [[guides/hubs/connect-remote|connect the Launcher to the hub]] instead of using a browser. A sign-in lasts a week.

## Take part yourself

Your own Malachite window takes part. While the command runs, it writes the same notes live with your guests, under the [[guides/hubs/settings|author name]] of the hub, and you see each other's words and cursors. Nobody has to open the address in a browser for that. The Malachite guide says more in [Share a hub](pb:malachite/guides/share/share-a-hub) and [Live editing](pb:malachite/concepts/live-editing).

The windows of your other apps aren't part of the shared session. They work on the same files: a change of yours reaches the guests when it is saved, and theirs appear in your window a few seconds later. In Simplicial, press **Edit live** before you change a flow that a guest has open. Otherwise your window can't save it.

To work live with your guests in those apps too, open the address in your own browser, with the code and your name. There you see what they type, and who has which file open.

## What guests can do

| Guests can | Guests can't |
| --- | --- |
| Open, make, change and delete the files of this hub | See your other hubs and folders |
| Check models and run flows | Run scripts, cells and simulations, unless you allow it |
| Bring back an older version of a note | Install packages or change the hub's settings |

A flow on a [station](pb:simplicial/concepts/flows-and-stations) of your own runs for guests if the station is written in C++ or exported from Articula, and is in the hub as a `.pst` file. Guests can't start one that is written in Python or Julia.

The [[guides/hubs/history|history]] names the guest beside each version they made, so you see who wrote what and can go back.

## Let guests run code

Julia scripts, Julia cells and simulations of models run for guests only when you share with `--run-code`. Without it, they also can't make a package that holds more than subsystems of Simplicial. Cells in Python never run for guests.

```text
$ paperboat share ~/Documents/paperboat/"Furuta Lab" --run-code
Shared hub http://127.0.0.1:30470/h/h_my0nhgz65d3f7adb/
Running code is on: anyone who signs in can run any code on this computer, as your user.
Give the code only to people you trust with this computer.
Developer code <five groups of five letters and digits>
```

> [!warning] Only for people you trust with the computer
> Code that a guest runs can read, change and delete all your files, not only those of the hub.

One Julia runs for the whole hub, so everybody sees the same variables and who started a run. An example that is open read-only can't be shared with `--run-code`.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Julix is not shared. Update Julix to share it.* | The installed version can't be shared. [[guides/install/update\|Update the app]] |
| *Sharing as root: a guest who may run code works with the rights of root on this computer.* | You typed the command as `root`. Stop it with {kbd}`Ctrl C`, and share the hub as an ordinary user |
| *Choose a registered hub folder.* | The folder isn't a hub, or it isn't on your list. [[guides/hubs/create\|Make or add it]] first |
| *This hub is shared already. Stop that share first.* | It is shared from another terminal: press {kbd}`Ctrl C` there, or use the address and the code that share has printed. Or it is a [[guides/hubs/share-from-a-server\|hub that stays]]: `paperboat share --stop` with its folder ends that |
| *address already in use* | Another hub is shared at the moment, or a program holds port 30470. Set another port with `PAPERBOAT_SHARE_PORT=30480 paperboat share …`, and use it in the tunnel too |
| The browser gets no page at an address of your own, such as a proxy's | The share answers to `127.0.0.1` and its port only. Use the tunnel, with the same port at both ends |

## See also

- **Topics:** [[guides/hubs/share-from-a-server|Share a hub from a server]], [[guides/hubs/connect-remote|Connect to a remote hub]], [[guides/hubs/organise|Rename, move or remove a hub]]
- **Reference:** [[reference/commands/hubs#share|paperboat share]]
