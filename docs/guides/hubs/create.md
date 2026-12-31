# Make a hub

A hub is a folder that all your apps share, with a history of its files. Make one for each project or course. You can start with an empty hub, or turn a folder you already have into one. The files stay plain files either way.

The history is recorded by [Malachite](pb:malachite/index), the app for notes, so [[guides/install/add-an-app|install Malachite]] first. The other apps offer hubs once it is there.

## Start an empty hub

1. In the Launcher, click the button in the middle of the bar. It says *connect* while you use no hub. The **Hubs** window opens.
2. Press the plus above the list, **New hub…**.
3. Type a name, for example `Furuta Lab`. If the dialog asks **On**, choose **This computer**.
4. Press **Make**.
5. Press **Use this hub**.

The button in the bar now says *Furuta Lab · local*, and every app you open from the **Apps** page works in that hub. Its folder is `Documents/paperboat/Furuta Lab` in your home folder. Fill it as you like: Paperboat has no rules for the names of folders and files.

Malachite makes hubs too, with **New hub…** on its Start page. And so does a terminal:

```text
$ paperboat hub new "Furuta Lab"
made Furuta Lab in ~/Documents/paperboat/Furuta Lab · …
```

## Make a hub on your server

When you are the host of a [[guides/hubs/share-from-a-server|hub on a server]], the Launcher makes further hubs there, so you don't sign in to the server again. Press **New hub…**, type the name, choose **Server** under **On**, and press **Make**. **Folder** shows where the hub goes: into `~/Hubs` on the server. With several servers, **On** lists them by their addresses.

> [!note] Picture: paperboat-new-hub-server
> **Shows:** the dialog that makes a hub, with the server chosen as the place.
> **State:** the Launcher of the host of Furuta Lab, which is on a server; **New hub…** pressed, `Pump Study` typed.
> **Crop:** the dialog.
> **Alt:** The dialog New hub with a name, the choice between this computer and the server, and the folder.
> **Caption:** The hub is made on the server, which shares it at once.

The new hub appears under **Server** in the list, with you as its one person. Press **Use this hub** to work in it, and **Invite…** to [[guides/hubs/invite|let others in]].

## Turn a folder into a hub

Suppose the scripts and measurements of a course are in the folder `tank-course`. Choose {menu}`File > Open folder…` in Malachite and pick the folder. Malachite says *tank-course isn't a hub*. Press **Make it a hub**.

Your files stay where they are, unchanged. Paperboat adds a folder `.paperboat`, which holds the hub's settings and its log, and which the apps don't show.

In a terminal, `--in` names the folder that becomes the hub:

```text
$ paperboat hub new "Tank course" --in ~/tank-course
made Tank course in ~/tank-course · …
```

Either way, what your apps have in their own trash of this folder moves into the [[guides/organise/trash|trash]] of the hub.

## Add a hub you already have

A hub that you copied from another computer, or got back from a backup, is a hub already. Only the list on this computer doesn't know it. Press the folder above the list, **Add a hub folder…**, and choose it, or type `paperboat hub add <folder>`.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| Julix, Articula or Simplicial has no **Connect to a hub…** in its File menu | Malachite isn't installed, or the app is open in a browser tab and not in a window of the Launcher |
| *… is not a hub* after **Add a hub folder…** | The folder has no hub settings yet. Turn it into a hub as above |

## See also

- **Topics:** [[guides/hubs/open|Open and close a hub]], [[guides/hubs/settings|Change a hub's settings]]
- **Concepts:** [[concepts/hubs|Hubs]]
- **Examples:** [[tutorials/hub-with-history|Make a hub and go back in its history]]
