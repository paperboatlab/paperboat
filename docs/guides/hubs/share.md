# Share a hub

Share a hub when someone else should use it from their browser. It is served on this computer only, on `127.0.0.1:30470`, with one sign-in.

> [!note] Picture: paperboat-share-sign-in
> **Shows:** what a guest sees first in the browser.
> **State:** a terminal has run `paperboat share` on the hub **Furuta Lab**; the address opened in a browser; `Mei` typed as the name, the code field filled (dots).
> **Crop:** the sign-in form with a margin of the page.
> **Alt:** A sign-in page with the fields for the developer code and a name.
> **Caption:** The guest types the code you gave them, and the name the others see.

> [!note] Picture: paperboat-share-hub
> **Shows:** the shared hub in the browser after signing in.
> **State:** as above, signed in as Mei; the page that lists the hub's apps.
> **Crop:** the browser page.
> **Alt:** The page of the shared hub Furuta Lab with its apps.
> **Caption:** After signing in, the guest chooses an app. The files are yours, on your computer.

## Before you start

You need Malachite and Simplicial installed, and Node.js 22.18 or newer. Julix and Articula are shared too if installed and their versions support sharing.

> [!warning] Running code
> With `--run-code`, anyone who signs in can run any code on this computer as your user. Give the code only to people you trust with this computer.

## Steps

1. In a terminal, run `paperboat share <hub folder>`.
2. Note the **Developer code**. A terminal shows it spoken; otherwise the command says which file holds it.
3. Give the other person an SSH login on this computer. On their own computer they run:

   ```sh
   ssh -N -L 30470:127.0.0.1:30470 <user>@<this computer>
   ```

4. Give them the address the command printed, `http://127.0.0.1:30470/h/<hub id>/`, and the code.

## What you see when it worked

The page asks for the code and a display name, then shows the hub's apps. A sign-in lasts a week.

## Variations

- **Run code.** Add `--run-code` to let guests run Julia and Modelica. Example hubs refuse it.
- **Another port.** Set `PAPERBOAT_SHARE_PORT`.

## If it doesn't work

- The page is refused through a proxy or a tunnel with its own address: the share answers only to `127.0.0.1:30470`. Forward the same port, as above.
- *Julix is not shared. Update Julix to share it.*: update that app.

## See also

- [Connect to a remote hub](connect-remote.md)
