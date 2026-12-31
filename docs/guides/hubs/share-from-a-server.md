# Share a hub from a server

Put a hub on a computer that stays on, and the people you invite reach it at an address of its own, whether your own computer is running or not. Each of them comes in with a link, and you say for each person whether they may run code. To let somebody in for an afternoon, from the computer you work at, [[guides/hubs/share|share the hub with a developer code]] instead.

The server is a computer with Linux: in a lab, at home, or a machine you rent. Its address comes from [Tailscale](https://tailscale.com/), a service that connects computers into a private network and gives each one a name. You need a Tailscale account, and on your own computer the [[guides/launcher/index|Launcher]].

## Install Paperboat on the server

On Fedora 42 or newer one file is enough. It brings Node.js, Podman and Tailscale with it:

```sh
curl -LO https://github.com/paperboatlab/paperboat/releases/latest/download/paperboat-cli.rpm
sudo dnf install ./paperboat-cli.rpm
```

For other systems, see [[guides/install/linux|Install on Linux]].

## Share the hub

Sign in to the server as an ordinary user, not as `root`, type `paperboat share` there, and answer two questions: the name of the hub, and who may reach it. Paperboat installs the apps it lacks, then asks you to open one or two pages of Tailscale in a browser, on any computer. You do that once for each server.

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

The command ends here, and a service goes on sharing the hub. A name that no hub of yours has makes a new hub in the folder `~/Hubs`.

## Become the host

The host is the person who invites the others. Open the link on your own computer, within 24 hours, and press **Open in Paperboat**. The Launcher asks for your name; press **Join**. The hub is now under **Server** in your Hubs window, and you can [[guides/hubs/invite|invite people]].

You can also paste the link into [[guides/hubs/connect-remote|Connect to remote hub…]]. If you press **Join** in the browser page instead, you work in the hub there, but inviting people needs the Launcher.

## Type the command again

Typed again on the server, `paperboat share` says how many people have joined and prints another link that makes you the host. Use it for a second computer, or after a link has run out.

```text
$ paperboat share
✓ Furuta Lab is running. 3 people have joined.
A link for another computer of yours. It works once and makes you the host there.

  https://furuta-lab.tail1234.ts.net/join#XXXX-XXXX-XXXX
```

## Who can reach the hub

| The answer | With `--open` | Who reaches the address |
| --- | --- | --- |
| **people you invite, from anywhere** | `anywhere` | Every computer with internet. Who has no link gets no further than the page that asks for one |
| **people in your Tailscale network** | `tailscale` | Only computers that are in your Tailscale network |

With either answer, the address leads to the shared hubs and to nothing else on the server.

To change the answer later, type the command with the hub's name or folder and the other `--open`, as below. A hub that is the only one shared on the server keeps its address. When the server shares several, each answer has an address of its own, and the second one ends in `:8443`. The hub then moves: the command says from where to where, and asks before it does anything. After a move, what you and the others saved no longer reaches the hub: open the link that the command prints, and send the others new ones.

## Without questions

`--name` and `--open` answer the two questions, for a script or to skip the form. To keep a hub that you already have, give its folder together with `--open`.

```sh
paperboat share --name "Furuta Lab" --open anywhere
paperboat share ~/Documents/paperboat/"Furuta Lab" --open tailscale
```

`--json` prints the hub, its address and the host link as JSON. The pages of Tailscale go to the error output. In a script nothing is asked: a hub that moves to another address does so at once, and the error output says it.

## Restarts, upgrades and stopping

The hub is shared again after the server restarts, without anybody signing in to it. After you upgrade Paperboat, type `paperboat share` once, and the service starts again with the new version.

A server without systemd for your user shares the hub only while the terminal stays open, and the command says so.

`paperboat share --stop` ends the sharing of every hub, and `paperboat share --stop` with a hub's folder ends that one. Apps first get time to finish writing. The hub and its list of people stay, so the same people come back when you share it again.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Paperboat gives a hub an address on Linux only, for now.* | Use a computer with Linux as the server |
| *as root, Paperboat can't give a hub an address yet: start it as an ordinary user* | You are signed in to the server as `root`, as on many rented computers at first. Make an ordinary user there, sign in as that user and type the command again |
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
