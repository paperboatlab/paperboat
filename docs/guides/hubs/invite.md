# Invite people and say what they may do

In a [[guides/hubs/share-from-a-server|hub on a server]], everybody has come in with a link from the host. As the host, you make the links, you say for each person whether they may run code, and you can take them out again. For a hub that you share with a developer code, see [[guides/hubs/share|Share a hub]].

You do this in the Hubs window of the [[guides/launcher/index|Launcher]], with your hub chosen under **Server**, on the tab **People** (1), which also says how many are in. In a browser you do it on [[guides/hubs/join#the-hubs-page|the hub's page]]: click the hub's name in the bar and choose **People**. The apps show who is in the hub at the moment, and have no window for inviting. A guest sees the same list of people and changes nothing in it.

![The People tab of a hub with a host, two guests and one invitation.](../../shots/paperboat-invite-people-light.webp)

*Everybody in the hub, what each may do, and the links that still let people in.*

## Make a link

Press **Invite…** (2). The window **Invitation** opens with a link that already works: for one person, who may edit, for seven days.

![The Invitation window with its three choices, the link and its QR code.](../../shots/paperboat-invite-link-light.webp)

*Choose first, then copy the link.*

| Setting | Choices |
| --- | --- |
| **For** (1) | **One person**: the link works once. **Several people**: everybody who has it can join, for a course or a team |
| **May** (2) | **Edit**, or **Edit and run code** |
| **Until** (3) | **Tomorrow**, or a day seven or thirty days from now |

Press **Copy link** and send the link (4) to the person, by mail or in a chat. Somebody who sits beside you can scan the QR code beside it with a phone. For a hub that is shared [[guides/hubs/share-from-a-server#who-can-reach-the-hub|on one network only]], the computer or phone that opens the link has to be on that network. When you close the window on a link that you haven't copied and that nobody has used or opened, the link is taken back.

A link that still works is listed under **Invitations**, where you copy it once more (5) or press **Take back**, the bin beside **Copy link**. Whoever has joined stays in the hub when their link ends. [[guides/hubs/join|Join a hub with a link]] shows what the guest sees.

## What a guest may do

| With | A guest can | A guest can't |
| --- | --- | --- |
| **Edit** | Open, make, change and delete the files of this hub, check models, run flows and bring back older versions of a note | Run scripts, cells and simulations, install packages or change the hub's settings |
| **Edit and run code** | The same, and run Julia scripts, Julia cells and simulations of models | Run cells in Python, install packages or change the hub's settings |

> [!warning] Only for people you trust with the server
> Code that a guest runs can read, change and delete every file of your user on the server, not only those of the hub.

Under **People**, the list beside a name (3) says which of the two the person has. Choose the other one at any time. The change counts at once. An app that the person has open follows by itself within a few seconds, and what they typed stays. When you take the right to run code away, a cell or a script of theirs that runs stops, and one that still waits for its turn doesn't start. A simulation of a model that runs goes on to its end.

## Take somebody out

Open the menu at the end of the person's line (4), choose **Remove…** and confirm with **Remove**. They leave the hub at once. A cell, a script or a flow that they started stops, what they wrote stays, and they need a new link to come back. Their browser shows a page that says that you took them out.

If they came with a link for several people, that link still works for them too. The window says so: press **Take it back**.

## See also

- **Topics:** [[guides/hubs/share-from-a-server|Share a hub from a server]], [[guides/hubs/join|Join a hub with a link]]
- **Reference:** [[reference/launcher#hubs|The Hubs window]]
