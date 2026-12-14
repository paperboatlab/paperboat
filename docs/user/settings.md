---
help: ["launcher.dialog.settings"]
---

# Settings

Every Paperboat window has one Settings window ({menu}`File > Settings…`, or {kbd}`Ctrl ,`; in the Launcher, the rail's foot): its pages down the left, a change applied at once, with no Save. This page covers the pages every app shares and the Launcher's own; each app's pages are on its page ([The apps](apps/index.md)).

> [!note]
> Screenshot needed: `paperboat-settings-general-light.webp` (and `-dark`): the Launcher's Settings on General.

## General

Read from the Launcher (`apps/launcher/src/App.tsx`) and `paperboat-ui`'s `ThemeSetting` and `ScaleSetting`:

- **Theme**: Light, Dark or System (it follows your computer's).
- **Interface scale**: Compact (75 %), Default or Large (125 %); text, icons and keys alike.

Both apply to every Paperboat app, and every app starts in them next time.

> [!note]
> Unconfirmed: how a change made in one open app reaches the others already open.

## Launcher

- **Update channel**: Release (tested versions), Beta (the next version early) or Dev (every change on main). The same as `paperboat channel` ([Install, channels and known limitations](install.md)).
- **Automatic updates**: Off, or Check and ask (looks for a newer release at start and every six hours, and asks before it installs; nothing installs on its own).
- **Version**: the versions of `paperboat` and `paperboatd`.

## Shortcuts

Every key the window binds, by menu ([Keyboard shortcuts](shortcuts.md)).

## Each app's pages

> [!note]
> TODO: link each app's own pages (Simplicial: Station, Runs, Canvas; Hub; Articula's; Julix's; Malachite's) from [The apps](apps/index.md) once they are written there.
