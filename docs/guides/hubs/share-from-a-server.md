# Share a hub from a server

Put a [[concepts/hubs|hub]], the folder with your notes, scripts and models, on a computer that stays on, and the people you invite reach it at an address of its own, whether your own computer is running or not. Each of them comes in with a link, and you say for each person whether they may run code. To let somebody in for an afternoon, from the computer you work at, [[guides/hubs/share|share the hub with a developer code]] instead.

The server is a computer with Linux: in a lab, at home, or a machine you rent. **You need no account anywhere** when the people you invite are on the same network as the server, such as one building or one Wi-Fi. That way isn't encrypted. To reach the hub from elsewhere, or over an encrypted connection, the address comes from [Tailscale](https://tailscale.com/), a service that connects computers into a private network and gives each one a name, and you need a Tailscale account.

## Install Paperboat on the server

On Fedora 42 or newer one file is enough. It brings Node.js, Podman and Tailscale with it:

```sh
curl -LO https://github.com/paperboatlab/paperboat/releases/latest/download/paperboat-cli.rpm
sudo dnf install ./paperboat-cli.rpm
```

For other systems, see [[guides/install/linux|Install on Linux]].

## Who can reach the hub

`paperboat share` asks you this, and `--open` answers it in advance.

| The answer | With `--open` | Who reaches the hub | Its address |
| --- | --- | --- | --- |
| **people you invite, from anywhere** | `anywhere` | Every computer with internet. Who has no link gets no further than the page that asks for one | `https://furuta-lab.tail1234.ts.net`, from your Tailscale account |
| **people in your Tailscale network** | `tailscale` | Only computers that are in your Tailscale network | The same kind of address |
| **people you invite, on this network only** | `network` | Only computers on the same network as the server. No Tailscale account | `http://lab-server.local:30470`, from the server's name |

With any answer, the address leads to the shared hubs and to nothing else on the server.

> [!warning] On this network only means unencrypted
> Others on the network can read what goes between a browser and the server, your notes and your sign-in included. The command says *Not encrypted: others on this network can read what you send.* Choose it on a network you trust.

## Share the hub

Sign in to the server as an ordinary user, not as `root`, type `paperboat share` there, and answer two questions: the name of the hub, and who may reach it. Paperboat installs the apps it lacks. For the two answers with Tailscale, it then asks you to open one or two pages of Tailscale in a browser, on any computer. You do that once for each server.

```text
$ paperboat share
Hub      Furuta Lab
Folder   ~/Hubs/Furuta Lab
Open to  people you invite, from anywhere
✓ Malachite, Julix, Simplicial and Articula
Tailscale gives this computer its address. Sign in, once:
  https://login.tailscale.com/a/…
✓ Signed in as mei@example.com
Let people outside your network reach it, once:
  https://login.tailscale.com/…
✓ https://furuta-lab.tail1234.ts.net
✓ Furuta Lab is running, and starts again with this computer.
Open this link on your own computer. It works once and makes you the host.

  https://furuta-lab.tail1234.ts.net/join#XXXX-XXXX-XXXX
```

On this network only there is nothing to sign in to. The server is called `lab-server` here:

```text
$ paperboat share --name "Furuta Lab" --open network
✓ http://lab-server.local:30470
✓ Furuta Lab is running, and starts again with this computer.
Not encrypted: others on this network can read what you send.
Open this link on your own computer. It works once and makes you the host.

  http://lab-server.local:30470/join#XXXX-XXXX-XXXX
```

The command ends here, and a service goes on sharing the hub. A name that no hub of yours has makes a new hub in the folder `~/Hubs`.

## Become the host

The host is the person who invites the others. Open the link on your own computer, within 24 hours. Press **Join** to work in the browser, on [[guides/hubs/join#the-hubs-page|the hub's page]]. Or press **Open in Paperboat**: the [[guides/launcher/index|Launcher]] asks for your name, you press **Join**, and the hub is under **Server** in your Hubs window. You can also paste the link into [[guides/hubs/connect-remote|Connect to remote hub…]]. In the browser and in the Launcher you can [[guides/hubs/invite|invite people]].

## Type the command again

Typed again on the server, `paperboat share` says how many people have joined and prints another link that makes you the host. Use it for a second computer, or after a link has run out.

```text
$ paperboat share
✓ Furuta Lab is running. 3 people have joined.
A link for another computer of yours. It works once and makes you the host there.

  https://furuta-lab.tail1234.ts.net/join#XXXX-XXXX-XXXX
```

## Change who can reach the hub

Type the command with the hub's name or folder and the other `--open`. The hub may then get another address:

- between the two answers with Tailscale, a hub that is the only one shared on the server keeps its address. When the server shares several, each answer has an address of its own, and the second one ends in `:8443`;
- to or from this network only, the address always changes.

Before a hub moves, the command says from where to where, and asks before it does anything. After a move, what you and the others saved no longer reaches the hub: open the link that the command prints, and send the others new ones.

## Without questions

`--name` and `--open` answer the two questions, for a script or to skip the form. To keep a hub that you already have, give its folder, with `--open` or without it.

```sh
paperboat share --name "Furuta Lab" --open anywhere
paperboat share ~/Documents/paperboat/"Furuta Lab" --open tailscale
```

`--json` prints the hub, its address and the host link as JSON. The pages of Tailscale go to the error output. In a script nothing is asked: a hub that moves to another address does so at once, and the error output says it.

## Restarts, updates and stopping

The hub is shared again after the server restarts, without anybody signing in to it. An update of Paperboat with its package, or of one of its apps, starts a running share again with the new version. The hubs keep their address, and the people in them stay signed in. Where the service can't be started again, a `paperboat` command says so and names the line that does it.

A server without systemd for your user shares the hub only while the terminal stays open, and the command says so. After an update, end such a share with {kbd}`Ctrl C` and share again.

`paperboat share --stop` ends the sharing of every hub, and `paperboat share --stop` with a hub's folder ends that one. Apps first get time to finish writing. The hub and its list of people stay, so the same people come back when you share it again.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Paperboat gives a hub an address on Linux only, for now.* | Use a computer with Linux as the server |
| *as root, Paperboat shares a hub on this network only: add --open network* | You are signed in to the server as `root`, as on many rented computers at first. Make an ordinary user there, sign in as that user and type the command again. Or share on this network only |
| *If others can't open the link, let them through this computer's firewall:* followed by a command | The server's firewall keeps others out, as on Fedora Server. Run that command once |
| *Others can't open the link until this computer answers for …:* followed by a command | Nothing on the server answers for its `.local` name, as on a fresh Ubuntu Server. Run that command once |
| A link on this network doesn't open on another computer | That computer is on another network, or the network keeps its computers apart, as some guest Wi-Fi does. Share the hub with one of the answers with Tailscale |
| *Tailscale isn’t installed on this computer. Install the package tailscale.* | Install it. Tailscale has [packages for many systems](https://tailscale.com/download/linux) |
| *Tailscale on this computer is too old: Paperboat needs 1.94 or newer. Update the package tailscale.* | Update Tailscale with your package manager |
| *pasta, which keeps Paperboat’s Tailscale apart from the rest of this computer, isn’t installed or can’t do that here. Install the package passt, or update it.* | Install or update `passt` |
| *Paperboat’s Tailscale didn’t start*, followed by the reason | The message ends with the path of its log. Read it there |
| *Tailscale waits for you: run `paperboat share` to see what it asks.* | A sign-in has run out. Type `paperboat share` and open the page it prints |
| *It runs while you are signed in here: an administrator keeps it running with loginctl enable-linger* with your login | Your user may not keep services running after you sign out. Ask an administrator to run that line |
| The hub doesn't come back after a restart | `journalctl --user -u paperboat-share` says why |

## See also

- **Topics:** [[guides/hubs/invite|Invite people and say what they may do]], [[guides/hubs/join|Join a hub with a link]], [[guides/hubs/share|Share a hub]]
- **Reference:** [[reference/commands/hubs#share|paperboat share]], [[reference/requirements|System requirements]]
