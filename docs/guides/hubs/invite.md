# Invite people and say what they may do

In a [[guides/hubs/share-from-a-server|hub on a server]], everybody has come in with a link from the host. As the host, you make the links, you say for each person whether they may run code, and you can take them out again. For a hub that you share with a developer code, see [[guides/hubs/share|Share a hub]].

You do this in the Hubs window of the [[guides/launcher/index|Launcher]], with your hub chosen under **Server**. The apps show who is in the hub at the moment, and have no window for inviting. A guest sees the same list of people and changes nothing in it.

> [!note] Picture: paperboat-invite-people
> **Shows:** the Hubs window with Furuta Lab chosen under **Server** and the tab **People**, seen by the host: Mei, Tomas and Aiko, and one invitation.
> **State:** a hub on a server with three people: Mei (host) in Malachite, Tomas with **Edit and run code** in Julix, Aiko with **Edit**, not there. One link for several people, used by one.
> **Labels:** 1 the tab People with how many are in, 2 Invite…, 3 what a person may do, 4 the menu with Remove…, 5 an invitation with Copy link and Take back.
> **Crop:** the right panel.
> **Alt:** The People tab of a hub with a host, two guests and one invitation.
> **Caption:** Everybody in the hub, what each may do, and the links that still let people in.

## Make a link

Press **Invite…**. The window **Invitation** opens with a link that already works: for one person, who may edit, for seven days.

> [!note] Picture: paperboat-invite-link
> **Shows:** the window **Invitation** for one person who may edit.
> **State:** **Invite…** just pressed. Paint over the link after `#` and the whole QR code.
> **Labels:** 1 one person or several, 2 what the link lets them do, 3 how long it works, 4 the link and its QR code.
> **Crop:** the dialog.
> **Alt:** The Invitation window with its three choices, the link and a QR code.
> **Caption:** Choose first, then copy the link.

| Setting | Choices |
| --- | --- |
| **For** | **One person**: the link works once. **Several people**: everybody who has it can join, for a course or a team |
| **May** | **Edit**, or **Edit and run code** |
| **Until** | **Tomorrow**, or a day seven or thirty days from now |

Press **Copy link** and send the link to the person, by mail or in a chat. Somebody who sits beside you can scan the QR code under the link with a phone. When you close the window on a link that you haven't copied and that nobody has used or opened, the link is taken back.

A link that still works is listed under **Invitations**, where you copy it once more or press **Take back**. Whoever has joined stays in the hub when their link ends. [[guides/hubs/join|Join a hub with a link]] shows what the guest sees.

## What a guest may do

| With | A guest can | A guest can't |
| --- | --- | --- |
| **Edit** | Open, make, change and delete the files of this hub, check models, run flows and bring back older versions of a note | Run scripts, cells and simulations, install packages or change the hub's settings |
| **Edit and run code** | The same, and run Julia scripts, Julia cells and simulations of models | Run cells in Python, install packages or change the hub's settings |

> [!warning] Only for people you trust with the server
> Code that a guest runs can read, change and delete every file of your user on the server, not only those of the hub.

Under **People**, the list beside a name says which of the two the person has. Choose the other one at any time. The change counts at once, and an app that the person has open may show it only after they close it and open it again.

## Take somebody out

Open the menu at the end of the person's line, choose **Remove…** and confirm with **Remove**. They leave the hub at once, what they wrote stays, and they need a new link to come back.

If they came with a link for several people, that link still works for them too. The window says so: press **Take it back**.

## See also

- **Topics:** [[guides/hubs/share-from-a-server|Share a hub from a server]], [[guides/hubs/join|Join a hub with a link]]
- **Reference:** [[reference/launcher#hubs|The Hubs window]]
