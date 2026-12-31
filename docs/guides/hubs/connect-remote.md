# Connect to a remote hub

A remote hub is a hub that somebody else shares from their computer or from a server. Connect the Launcher to it, and its apps open in windows on your desktop as if the files were here. The files stay on the other computer, and the code runs there too.

This page is for a hub that somebody shares with an address and a developer code. [[guides/hubs/share|Share a hub]] shows their side. If you were sent a link with `/join#` in it, [[guides/hubs/join|join the hub with the link]]: after that you work in it in the same way.

![The dialog with the address, a label, the developer code as dots and a name.](../../shots/paperboat-connect-remote-dialog-light.webp)

*The label is only for your own list. The name is what the others see.*

## Connect

1. In the Launcher, click the button in the middle of the bar. In the Hubs window press **Connect to remote hub…**, the last of the three keys above the list.
2. Paste the address. It ends in `/h/` and the hub's number or name. It begins with `https://`, or with `http://` for a computer on your own network, such as one whose name ends in `.local`.
3. Type a label for your list, or leave it empty.
4. Type the developer code. It is hidden as you type. A field for your name appears below it.
5. Press **Connect**.

The hub is now under **Server** in the list and in use: the bar shows its name and *server*. If the other person gave you an SSH tunnel, open it first, and use the address with `127.0.0.1`.

![The Hubs window with a hub on this computer and a hub on a server, and the overview of the second.](../../shots/paperboat-connect-remote-hubs-light.webp)

*A hub on a server has two tabs: what it holds, and who is in it.*

Your own hubs are under **This computer** (1), and the hubs on other computers under **Server** (2). A hub that you joined with a link has the tabs **Overview** and **People** (3).

## Work in it

**Open** on the **Apps** page opens an app on the remote hub. You see in the window's bar who else is there. Several people can type in one note or script at a time.

Everything that would change the other computer is off in the Launcher: installing and removing apps and packages, stopping runtimes, renaming stations. The **Console** runs only commands that read:

| Command | What it shows |
| --- | --- |
| `about` | The versions on the server |
| `app list`, `runtime list`, `station list`, `example list` | What is there |
| `runtime ps` | What computes for this hub |
| `package status`, `package check` | The packages of this hub |
| `hub show` | What the hub holds |

## Leave it

**Close hub** in the Hubs window goes back to your own computer; the hub stays in the list. **Forget…** removes the saved address. Nothing changes on the server, and if you came with a link, the host still sees you among the people.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| **Sign in…** appears on the hub | The sign-in with a developer code is over after a week, or the code has changed. Press it and type the code again |
| The hub doesn't answer | The other person has stopped sharing, or the tunnel is closed. Then press **Try again** |
| *The server could not read what it has* | The other computer couldn't list its packages or stations. Go to another page and back, and the Launcher asks again. If the message stays, tell the person who shares the hub |
| *Julix isn't shared on this hub* | The app isn't installed there, or its version can't share |
| *An address outside your network needs https.* | The address begins with `http://` and isn't one of your own network. Ask for the address with `https://`, or open a tunnel to it |
| *… has taken you out of this hub.* | The host removed you. Press **Remove from the list**, or ask for a new invitation |

## See also

- **Topics:** [[guides/hubs/share|Share a hub]], [[guides/hubs/join|Join a hub with a link]], [[guides/hubs/open|Open and close a hub]]
- **Reference:** [[reference/launcher#connect-to-remote-hub|The dialog Connect to remote hub]]
