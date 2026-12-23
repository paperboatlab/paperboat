# Share a hub

Share a hub when someone else should use it from their browser. It is served on this computer only, on `127.0.0.1:30470`, with one sign-in.

## Before you start

You need Malachite and Simplicial installed, and Node.js 22.18 or newer. Julix and Articula are shared too if installed and their versions support sharing.

> [!warning] Running code
> With `--run-code`, anyone who signs in can run any code on this computer as your user. Give the code only to people you trust with this computer.

## Steps

1. In a terminal, run `paperboat share <hub folder>`.
2. Note the **Developer code**. A terminal shows it spoken; otherwise the command says which file holds it.
3. Make the port reachable to the people you share with, for example through your own tunnel.
4. Give them the address `http://127.0.0.1:30470/h/<hub id>` (or your tunnel's address) and the code.

## What you see when it worked

The page asks for the code and a display name, then shows the hub's apps. A sign-in lasts a week.

> [!note] Screenshot placeholder: paperboat-hubs-share-terminal
> **Shows:** a terminal after paperboat share, then the sign-in page in a browser.
> **State:** a hub with Malachite and Simplicial shared, without --run-code.
> **Label:** 1 the address; 2 the developer code; 3 the sign-in form.
> **Crop:** the two windows side by side. Light and dark.

## Variations

- **Run code.** Add `--run-code` to let guests run Julia and Modelica. Example hubs refuse it.
- **Another port.** Set `PAPERBOAT_SHARE_PORT`.

## If it doesn't work

- *Julix is not shared. Update Julix to share it.*: update that app.

## See also

- [Connect to a remote hub](connect-remote.md)
