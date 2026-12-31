# The pictures of the Paperboat guide

One scene a picture; the pictures are in [`docs/shots/`](../docs/shots/), light and dark.

```sh
. <docs-next-env>/copies/<name>/env.sh   # a test copy, never your own Paperboat
shots/take.sh                            # every picture
shots/take.sh paperboat-trash-dialog     # one or more
```

`take.sh` runs a scene with the picture tool, or a terminal picture from `terminal/<name>.keys`.

- `<name>.env` sets what one scene alone needs: a pretend update, another temporary folder.
- `# corners 14`, `# cut-top 1`, `# cut-bottom 20` at the head of a scene are done by `take.sh` after the capture.
- A scene's folder under `sets/` has a `shots-setup.sh` that makes it; `lib.sh` has what they share.
- A scene that builds a station or runs Julia from its setup needs `podman-sandbox.conf` in its `.env`: podman
  cannot use systemd from inside the picture tool's sandbox. Building a station also needs the apps' toolchain
  images, which the test copy brings.
- `install-updates` and `launcher-apps` need a copy with an older Julix (0.14.0), so that an update is offered.
- `open-hub-over-app` and `organise-folder-menu` need a window of the Launcher, which a browser tab is not:
  `window/` opens Julix from its card, in a virtual display.
- `invite-*`, `join-*`, `connect-remote-hubs`, `launcher-hubs`, `new-hub-server` and `hub-page*` show a hub on a server. `server-hub/up.sh` makes
  one that isn't: the released `paperboat share` serves it at a made-up address, with stand-ins for Tailscale and
  systemd. `server-hub/launcher` is the Launcher given the link of an invitation, and `page/` opens the same link in
  a browser. `page/browser` is that browser as the picture tool drives it, for the hub's own page. No code in a picture lets anybody in.
- `screenshots-marks` draws every kind of mark with the picture tool, not by hand in the annotate window.

| Scene (`paperboat-…`) | Folder | Page |
| --- | --- | --- |
| `channel-settings` | `sets/none/Furuta Lab` | [guides/install/channel](../docs/guides/install/channel.md) |
| `connect-remote-dialog` | `sets/none/Furuta Lab` | [guides/hubs/connect-remote](../docs/guides/hubs/connect-remote.md) |
| `connect-remote-hubs` | `sets/server-guest/pendulum` | [guides/hubs/connect-remote](../docs/guides/hubs/connect-remote.md) |
| `console-output` | `sets/console/Furuta Lab` | [guides/launcher/console](../docs/guides/launcher/console.md), [reference/launcher](../docs/reference/launcher.md) |
| `controller-in-julix-result` | `sets/furuta/Furuta Lab` | [index](../docs/index.md), [workflows/controller-in-julix](../docs/workflows/controller-in-julix.md), [workflows/index](../docs/workflows/index.md) |
| `controller-in-julix-variable` | `sets/julix-var/Furuta Lab` | [workflows/controller-in-julix](../docs/workflows/controller-in-julix.md) |
| `examples-cart-pole` | `sets/ex/cart-pole` | [apps/index](../docs/apps/index.md), [apps/simplicial](../docs/apps/simplicial.md), [tutorials/index](../docs/tutorials/index.md) |
| `examples-copy` | `sets/organise/pendulum` | [guides/packages/examples](../docs/guides/packages/examples.md) |
| `examples-double-pendulum` | `sets/ex/double-pendulum` | [apps/articula](../docs/apps/articula.md), [apps/index](../docs/apps/index.md), [tutorials/index](../docs/tutorials/index.md) |
| `examples-julixplot` | `sets/ex/julixplot` | [apps/index](../docs/apps/index.md), [apps/julix](../docs/apps/julix.md), [tutorials/index](../docs/tutorials/index.md) |
| `examples-my-hub` | `sets/ex/my-hub` | [tutorials/index](../docs/tutorials/index.md) |
| `examples-robot` | `sets/ex/robot` | [tutorials/index](../docs/tutorials/index.md) |
| `examples-search` | `sets/organise/pendulum` | [guides/packages/examples](../docs/guides/packages/examples.md) |
| `examples-tank-lab` | `sets/ex/tank-lab` | [apps/index](../docs/apps/index.md), [apps/malachite](../docs/apps/malachite.md), [tutorials/index](../docs/tutorials/index.md) |
| `files-tree` | `sets/furuta/Furuta Lab` | [guides/organise/files](../docs/guides/organise/files.md), [reference/interface](../docs/reference/interface.md) |
| `getting-started-julix` | `sets/first-run/pendulum` | [getting-started](../docs/getting-started.md) |
| `getting-started-launcher` | `sets/bare/Furuta Lab` | [getting-started](../docs/getting-started.md), [reference/launcher](../docs/reference/launcher.md) |
| `hub-page` | `sets/server-page/pendulum` | [guides/hubs/join](../docs/guides/hubs/join.md) |
| `hub-page-phone` | `sets/server-page/pendulum` | [guides/hubs/join](../docs/guides/hubs/join.md) |
| `hub-remove-dialog` | `sets/packages/Furuta Lab` | [guides/hubs/organise](../docs/guides/hubs/organise.md) |
| `hub-settings-tab` | `sets/settings/Furuta Lab` | [guides/hubs/settings](../docs/guides/hubs/settings.md) |
| `hub-with-history-result` | `sets/tank-study/Tank study` | [tutorials/hub-with-history](../docs/tutorials/hub-with-history.md), [tutorials/index](../docs/tutorials/index.md) |
| `hubs-overview` | `sets/hubs/Furuta Lab` | [guides/hubs/index](../docs/guides/hubs/index.md) |
| `index-launcher` | `sets/sessions/Furuta Lab` | [index](../docs/index.md) |
| `install-packages-available` | `sets/packages/Furuta Lab` | [guides/packages/install](../docs/guides/packages/install.md) |
| `install-updates` | `sets/updates/Furuta Lab` | [guides/install/index](../docs/guides/install/index.md) |
| `interface-bar` | `sets/furuta/Furuta Lab` | [reference/interface](../docs/reference/interface.md) |
| `interface-panels` | `sets/furuta/Furuta Lab` | [reference/interface](../docs/reference/interface.md) |
| `interface-preview-tab` | `sets/furuta/Furuta Lab` | [reference/interface](../docs/reference/interface.md) |
| `invite-link` | `sets/server-people/Furuta Lab` | [guides/hubs/invite](../docs/guides/hubs/invite.md) |
| `invite-people` | `sets/server-people/Furuta Lab` | [guides/hubs/invite](../docs/guides/hubs/invite.md) |
| `join-page` | `page/` | [guides/hubs/join](../docs/guides/hubs/join.md) |
| `join-window` | `sets/server-guest/pendulum` | [guides/hubs/join](../docs/guides/hubs/join.md) |
| `keep-the-trail-result` | `sets/furuta/Furuta Lab` | [index](../docs/index.md), [workflows/index](../docs/workflows/index.md), [workflows/keep-the-trail](../docs/workflows/keep-the-trail.md) |
| `launcher-apps` | `sets/apps/Furuta Lab` | [reference/launcher](../docs/reference/launcher.md) |
| `launcher-commands` | `sets/bare-installed/Furuta Lab` | [guides/launcher/index](../docs/guides/launcher/index.md) |
| `launcher-hubs` | `sets/server-listed/Furuta Lab` | [reference/launcher](../docs/reference/launcher.md) |
| `launcher-packages` | `sets/optimization/Furuta Lab` | [reference/launcher](../docs/reference/launcher.md) |
| `launcher-runtimes` | `sets/julix-ran/Furuta Lab` | [reference/launcher](../docs/reference/launcher.md) |
| `launcher-stations` | `sets/station/Furuta Lab` | [guides/launcher/stations](../docs/guides/launcher/stations.md), [reference/launcher](../docs/reference/launcher.md) |
| `make-dialog` | `sets/make/Furuta Lab` | [guides/packages/make](../docs/guides/packages/make.md), [reference/launcher](../docs/reference/launcher.md) |
| `manage-apps-more` | `sets/julix-open/Furuta Lab` | [guides/launcher/manage-apps](../docs/guides/launcher/manage-apps.md) |
| `messages-notification` | `sets/none/Furuta Lab` | [reference/messages/index](../docs/reference/messages/index.md) |
| `model-to-flow-export` | `sets/furuta/Furuta Lab` | [workflows/model-to-flow](../docs/workflows/model-to-flow.md) |
| `model-to-flow-result` | `sets/furuta/Furuta Lab` | [index](../docs/index.md), [tutorials/index](../docs/tutorials/index.md), [workflows/index](../docs/workflows/index.md), [workflows/model-to-flow](../docs/workflows/model-to-flow.md) |
| `new-hub-server` | `sets/server-people/Furuta Lab` | [guides/hubs/create](../docs/guides/hubs/create.md) |
| `open-work-start` | `sets/start/pendulum` | [guides/organise/open-work](../docs/guides/organise/open-work.md), [reference/interface](../docs/reference/interface.md) |
| `open-hub-over-app` | `window/` | [guides/hubs/open](../docs/guides/hubs/open.md) |
| `organise-folder-menu` | `window/` | [guides/organise/index](../docs/guides/organise/index.md) |
| `own-package-result` | `sets/own/tank-test` | [tutorials/index](../docs/tutorials/index.md), [tutorials/own-package](../docs/tutorials/own-package.md) |
| `packages-installed` | `sets/packages/Furuta Lab` | [guides/packages/index](../docs/guides/packages/index.md) |
| `repair-doctor` | `sets/broken/Furuta Lab` | [guides/packages/repair](../docs/guides/packages/repair.md) |
| `runtime-package-offer` | `sets/no-modelica/Furuta Lab` | [guides/packages/runtime-package](../docs/guides/packages/runtime-package.md) |
| `runtime-package-search` | `sets/none/Furuta Lab` | [guides/packages/runtime-package](../docs/guides/packages/runtime-package.md) |
| `runtimes-interrupt` | `sets/julix-busy/Furuta Lab` | [guides/launcher/runtimes](../docs/guides/launcher/runtimes.md) |
| `screenshot-annotate-window` | `sets/annotate/Furuta Lab` | [guides/organise/screenshot](../docs/guides/organise/screenshot.md) |
| `screenshots-marks` | `sets/ex/notebook` | [reference/screenshots](../docs/reference/screenshots.md) |
| `sessions-table` | `sets/sessions/Furuta Lab` | [guides/launcher/sessions](../docs/guides/launcher/sessions.md) |
| `share-hub` | `sets/share/Furuta Lab` | [guides/hubs/share](../docs/guides/hubs/share.md) |
| `switch-app-file-preview` | `sets/furuta/Furuta Lab` | [guides/organise/switch-app](../docs/guides/organise/switch-app.md) |
| `switch-app-list` | `sets/switch/Furuta Lab` | [guides/organise/switch-app](../docs/guides/organise/switch-app.md), [reference/interface](../docs/reference/interface.md) |
| `trash-dialog` | `sets/trash/Furuta Lab` | [guides/organise/trash](../docs/guides/organise/trash.md), [reference/interface](../docs/reference/interface.md) |
| `update-restart-dialog` | `sets/restart/Furuta Lab` | [guides/install/update](../docs/guides/install/update.md), [reference/launcher](../docs/reference/launcher.md) |
| `terminal-prompt` | `terminal/` | [guides/terminal/index](../docs/guides/terminal/index.md) |
| `terminal-ui-packages` | `terminal/` | [guides/terminal/terminal-ui](../docs/guides/terminal/terminal-ui.md) |
