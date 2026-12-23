# Sessions

A **session** is an app running on a folder, or a station running. An app's server is a program on your computer; the code it runs is in a runtime, started by `paperboatd`.

## Why it works this way

The server keeps running while you work, and the window shows it. Runtimes are kept separate, so a stuck computation can be stopped without closing the app.

## What it means in practice

- **Active sessions** in the Launcher lists them; `paperboat session list` too.
- Closing an app's last window stops its session, after it asks about unsaved work.
- Stopping a session ends its server and everything it started.
- A window you turned into another app keeps the old app running for a while ([Settings](../reference/settings.md#other-apps)).
- Each app listens on its own port; when it is taken, on a free port between 30500 and 30599.

## See also

- [See and stop what runs](../guides/launcher/sessions.md)
