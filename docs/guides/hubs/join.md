# Join a hub with a link

Somebody has sent you a link to a [[concepts/hubs|hub]], a folder of notes, scripts and models, that stays on their server. With it you work in the hub together with them, in your browser with nothing to install, or in windows of your own with the [[guides/launcher/index|Launcher]]. The files stay on the server, and code runs there. If you were sent an address and a developer code instead, see [[guides/hubs/connect-remote|Connect to a remote hub]].

A link ends in `/join#` and three groups of characters. Some links work once and some for several people, and each has a last day. It also shows where the hub is shared:

| The link begins with | Your computer or phone |
| --- | --- |
| `https://` | Has to be in the person's Tailscale network if they share the hub inside that network only. Otherwise any computer with internet will do |
| `http://` and a name that ends in `.local` | Has to be on the same network as the server, such as the same building or Wi-Fi. The connection isn't encrypted: others on that network can read what you send |

## Join in a browser

Open the link. The page shows the name of the hub and who invites you. Type **Your name**, which the others see, and press **Join**. The hub's page opens. On a hub for one network only, the page with the link also says *Not encrypted: others on this network can read what you send.*

![A page that invites to Furuta Lab, with a field for the name and the keys Join and Open in Paperboat.](../../shots/paperboat-join-page-light.webp)

*Join works here in the browser. Open in Paperboat goes to the Launcher.*

## The hub's page

The address of a hub has a page of its own. It has a card for each app, and **Open** (4) on a card opens that app on this hub, in the same tab. The other pages stand at the side (3). The browser's back key brings you to the page again. In an app, {kbd}`Alt A` lists the apps, and a click on a flow in Malachite opens it in Simplicial.

> [!note] Picture: paperboat-hub-page
> **Shows:** the hub's own page in a browser, as a guest sees it: a card for each of the four apps.
> **State:** Furuta Lab shared from a server; signed in as Tomas; Mei is in the hub too.
> **Labels:** 1 the hub's name in the bar, 2 the discs of who is in, 3 the pages at the side, 4 **Open** on a card.
> **Crop:** the whole page.
> **Alt:** The page of the hub Furuta Lab with cards for Malachite, Julix, Articula and Simplicial.
> **Caption:** The page of a hub in a browser. The hub's name opens what is in the hub and who is in it.

| On the page | What you find |
| --- | --- |
| The hub's name in the bar (1) | The window **Hub**. **Overview** counts the notes, runs, models and files and lists the latest changes. **People** lists everybody in the hub, and as the host you [[guides/hubs/invite\|invite people]] there |
| The discs beside it (2) | Who is in the hub at the moment |
| **Apps** | The cards of the apps |
| **Stations** | The hub's [stations](pb:simplicial/concepts/flows-and-stations), the sets of blocks and devices that flows run on, each with **Open in Simplicial** |
| **Packages** and **Runtimes** | The packages and the programs on the server that the hub's code runs with. You look at them and change nothing |
| **Console** | Commands of `paperboat` that only read |
| **Settings** | The theme: **Light**, **Dark** or **System**. What you choose holds for the hub's apps in this browser too |

The page fits a phone: the cards stand in one column, and the pages are in a bar at the foot.

> [!note] Picture: paperboat-hub-page-phone
> **Shows:** the hub's page on a phone.
> **State:** as in `paperboat-hub-page`, in a window 390 points wide.
> **Crop:** the whole page.
> **Alt:** The page of a hub on a narrow screen, with the cards in one column and a bar of icons at the foot.
> **Caption:** The same page on a phone.

## Join with the Launcher

On a computer that has the Launcher, press **Open in Paperboat** on the page of the link. You can also copy the link, press **Connect to remote hub…** in the Hubs window and paste it as the address. Either way the Launcher asks before it joins:

![A dialog with the hub's name, who invites, the address, a field for the name and the keys Cancel and Join.](../../shots/paperboat-join-window-light.webp)

*Nothing is joined until you press Join.*

Look at the **Address**: it is the server that you are about to join, while the two names above it are what that server says. Press **Join**, and the hub appears under **Server** in your Hubs window. [[guides/hubs/connect-remote|Connect to a remote hub]] says how you work in it.

## Stay signed in

You join once on each computer or browser. After that you stay signed in there, and open the address or the hub without a link. The sign-in ends when you sign out, when the host takes you out, or after 400 days in which you haven't used the hub.

A second computer joins as a second person, so ask for another link for it.

## Leave

In a browser, click the hub's name in the bar and press **Sign out**. That takes you out of the hub, and a run that you started stops. The page that follows says how you come in again: with the same link, if it was made for several people and still works, and otherwise with a new one.

In the Launcher, **Close hub** goes back to your own computer, and **Forget…** takes the hub off your list. The host still sees you among the people until they remove you.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *This link has been used. It worked once.* | The link was for one person, and somebody has joined with it. Ask for a new one |
| *This link no longer works.* | Its last day has passed, the host has taken it back, or a part of it was lost when it was copied. Ask for a new one |
| *This hub is full.* | It has its 200 people. The host has to take somebody out |
| *Too many tries. Wait a moment, then try again.* | Somebody has tried many wrong links. Wait a minute |
| *This hub isn't reachable right now. Try again in a moment.* | The hub isn't being shared at the moment, or its folder is missing on the server. Tell the host |
| *Can't reach the hub. Check your connection, then try again.* | You are offline, the server is off, or your computer isn't on the network that the hub is shared in: the host's Tailscale network, or the network of the server |
| *To come in, open your invitation link.* | You opened the hub's address in a browser that isn't signed in. Open your link there, or ask for one |
| *… has taken you out of this hub.* | The host removed you. Ask for a new invitation. In the Launcher, **Remove from the list** takes the hub off your list |

## See also

- **Topics:** [[guides/hubs/connect-remote|Connect to a remote hub]], [[guides/hubs/invite|Invite people and say what they may do]]
- **Reference:** [[reference/launcher#connect-to-remote-hub|The dialog Connect to remote hub]]
