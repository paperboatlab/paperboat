# Files the apps share

Two files that every Paperboat app reads and writes: your settings, and what you opened lately. Both are in Paperboat's folder, `~/.local/share/paperboat` (`%LOCALAPPDATA%\paperboat` on Windows), or the one `PAPERBOAT_HOME` names. Paperboat's own configuration files are in [Configuration files](../technical/config.md), and each app's files on that app's pages.

## settings.json

Your settings, for every app and the Launcher, in `settings.json` in Paperboat's folder (`~/.local/share/paperboat`). It holds what you choose in {menu}`File > Settings…` ([Settings](../user/settings.md)). You don't need to edit it, but you can: a change shows at once in every open window, whether an app, the Launcher or you made it.

It is one JSON object, with a key for each setting you changed:

```json
{
  "version": 1,
  "rev": 12,
  "theme": "dark",
  "scale": 1.25,
  "editor.fontSize": 14,
  "editor.previewTabs": false
}
```

A key that isn't there, or whose value isn't one of those below, has its default. `version`, `rev` and any key that starts with `moved.` are Paperboat's own; leave them as they are.

**Every app** ({menu}`Settings > General`):

- `theme`: `"light"`, `"dark"`, or `"system"`, which follows your computer's. Default `"system"`.
- `scale`: the size of the interface: `0.75`, `1` or `1.25`. Default `1`.
- `open`: another app's file: `"morph"` turns this window into that app, `"window"` opens a new one ([Switch app](interface.md#switch-app)). Default `"morph"`.
- `keepMinutes`: how many minutes the app you left keeps running: `0` to `1440`. Default `10`.

**The editor** of Julix, Malachite and Articula ({menu}`Settings > Editor`):

- `editor.theme`: the colours: `"fleet"`, `"paperboat"`, or the name of a theme of yours. Default `"fleet"`.
- `editor.font`: `"mono"`, `"system"` or `"serif"`. Default `"mono"`.
- `editor.fontSize`: `11`, `12`, `12.5`, `13`, `14`, `15` or `16`. Default `12.5`.
- `editor.lineHeight`: `20`, `22`, `24`, `26` or `28`. Default `20`.
- `editor.keymap`: `"standard"`, `"vim"` or `"helix"`. Default `"standard"`.
- `editor.tabSize`: `2`, `4` or `8`. Default `4`.
- `editor.wrap`: long lines wrap: `true` or `false`. Default `false`.
- `editor.autocomplete`: completion as you type, `true` or `false`. Default `true`.
- `editor.brackets`: brackets close themselves, `true` or `false`. Default `true`.
- `editor.lint`: problems marked in the text, `true` or `false`. Default `true`.
- `editor.previewTabs`: [Preview tabs](interface.md#preview-tabs), `true` or `false`. Default `true`.
- `editor.themes`: your own themes, by name: each with the theme it starts from (`base`), a `label` if you like, and the colours it changes. Default `{}`.

**One app's own**:

- `malachite.noteSize`: the size of a note's text: `0.8`, `0.9`, `1`, `1.1`, `1.25`, `1.4` or `1.6`. Default `1`.
- `malachite.margin`: the width of a note: `"zen"`, `"normal"` or `"fill"`. Default `"normal"`.
- `malachite.files`: the files the tree shows: `"all"` or `"important"`. Default `"all"`.
- `malachite.files.order`: their order: `"contents"` or `"name"`. Default `"contents"`.
- `simplicial.minimap`: the flow's minimap, `true` or `false`. Default `true`.
- `launcher.updates`: automatic updates: `"off"`, or `"ask"`, which looks for one and asks before it installs. Default `"off"`.

In a terminal, `paperboat settings` prints the file, and `paperboat settings set` changes the keys you give and keeps the others; `null` puts one back to its default:

```bash
paperboat settings set '{"scale": 1}'
```

If the file can't be read as JSON, `paperboat settings set` doesn't make the change and says so: it renames the file to `settings.json.bad-` and the time, and the next change starts a new one.

What each setting does in an app is on that app's page: [Julix](pb:julix/reference/settings), [Articula](pb:articula/settings), [Malachite](pb:malachite/getting_started#settings), [Simplicial](pb:simplicial/user_manual#settings). A hub's own settings are not here: they travel with the hub, in its `.malachite/hub.toml` ([Hubs](../concepts/hubs.md)).

## recent.json

The folders, hubs and files you opened, newest first, 40 at most, for every app's [Start page](interface.md#start) and {menu}`File > Open recent`. Each entry has its `kind` (`folder`, `hub` or `file`), its `path`, the `hub` and the `app` where there is one, and when it was opened (`at`, in seconds since 1970).

**Clear recent** in Julix and Articula empties the list for every app; in Malachite it takes away the hubs and Malachite's own notes, and leaves the rest. Your files are not touched.
