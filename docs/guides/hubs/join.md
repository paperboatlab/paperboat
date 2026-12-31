# Join a hub with a link

Somebody has sent you a link to a hub that stays on their server. With it you work in the hub together with them, in your browser with nothing to install, or in windows of your own with the [[guides/launcher/index|Launcher]]. The files stay on the server, and code runs there. If you were sent an address and a developer code instead, see [[guides/hubs/connect-remote|Connect to a remote hub]].

A link ends in `/join#` and three groups of characters. Some links work once and some for several people, and each has a last day. If the person shares the hub inside their own Tailscale network only, your computer has to be in that network.

## Join in a browser

Open the link. The page shows the name of the hub and who invites you. Type **Your name**, which the others see, and press **Join**. Malachite opens on the hub. A click on a flow opens it in Simplicial, and {kbd}`Alt A` lists all the apps.

![A page that invites to Furuta Lab, with a field for the name and the keys Join and Open in Paperboat.](../../shots/paperboat-join-page-light.webp)

*Join works here in the browser. Open in Paperboat goes to the Launcher.*

## Join with the Launcher

On a computer that has the Launcher, press **Open in Paperboat** on that page. You can also copy the link, press **Connect to remote hub…** in the Hubs window and paste it as the address. Either way the Launcher asks before it joins:

![A dialog with the hub's name, who invites, the address, a field for the name and the keys Join and Cancel.](../../shots/paperboat-join-window-light.webp)

*Nothing is joined until you press Join.*

Look at the **Address**: it is the server that you are about to join, while the two names above it are what that server says. Press **Join**, and the hub appears under **Server** in your Hubs window. [[guides/hubs/connect-remote|Connect to a remote hub]] says how you work in it.

## Stay signed in

You join once on each computer or browser. After that you stay signed in there, and open the address or the hub without a link. The sign-in ends when you sign out, when the host takes you out, or after 400 days in which you haven't used the hub.

A second computer joins as a second person, so ask for another link for it.

## Leave

In a browser, click the hub's name in the bar and press **Sign out**. That takes you out of the hub. The page that follows says how you come in again: with the same link, if it was made for several people and still works, and otherwise with a new one.

In the Launcher, **Close hub** goes back to your own computer, and **Forget…** takes the hub off your list. The host still sees you among the people until they remove you.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *This link has been used. It worked once.* | The link was for one person, and somebody has joined with it. Ask for a new one |
| *This link no longer works.* | Its last day has passed, the host has taken it back, or a part of it was lost when it was copied. Ask for a new one |
| *This hub is full.* | It has its 200 people. The host has to take somebody out |
| *Too many tries. Wait a moment, then try again.* | Somebody has tried many wrong links. Wait a minute |
| *This hub isn't reachable right now. Try again in a moment.* | The hub isn't being shared at the moment, or its folder is missing on the server. Tell the host |
| *Can't reach the hub. Check your connection, then try again.* | You are offline, the server is off, or the hub is for the host's Tailscale network and your computer isn't in it |
| *… has taken you out of this hub.* | The host removed you. Press **Remove from the list**, or ask for a new invitation |

## See also

- **Topics:** [[guides/hubs/connect-remote|Connect to a remote hub]], [[guides/hubs/invite|Invite people and say what they may do]]
- **Reference:** [[reference/launcher#connect-to-remote-hub|The dialog Connect to remote hub]]
