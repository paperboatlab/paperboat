# File formats

The files Paperboat reads and writes. Each app's own files are in its guide.

## Folders

| Folder | Holds |
| --- | --- |
| `~/.local/share/paperboat` (`PAPERBOAT_HOME`, or `$XDG_DATA_HOME/paperboat`) | `config.toml`, `settings.json`, `recent.json`, apps, toolkits, caches |
| `$XDG_RUNTIME_DIR/paperboat` (`PAPERBOAT_RUNTIME_DIR`) | The daemon's socket and session logs |
| `~/Documents/paperboat` | Where new hubs are made |

## settings.json

One JSON object in Paperboat's folder, with a key for each setting you changed. A change shows at once in every window. A key that is missing, or has a value Paperboat does not take, has its default. `version`, `rev` and keys that start with `moved.` are Paperboat's own.

```json
{ "version": 1, "rev": 12, "theme": "dark", "scale": 1.25, "editor.fontSize": 14 }
```

The keys and their values are in [Settings](settings.md). Two apps add keys of their own: `malachite.noteSize`, `malachite.margin`, `malachite.files`, `malachite.files.order` and `simplicial.minimap`, described in their guides.

`paperboat settings` prints the file. `paperboat settings set '<json>'` changes the keys you give; `null` puts one back to its default. A file that is not valid JSON is renamed to `settings.json.bad-<time>`, and the change is not made.

## recent.json

The folders, hubs and files you opened, newest first, at most 40. Each entry has `kind` (`folder`, `hub` or `file`), `path`, the `hub` and `app` where there is one, and `at` (seconds since 1970). **Clear recent** in Julix, Articula and Simplicial empties the list for every app; in Malachite it removes the hubs and Malachite's notes.

## config.toml

Paperboat's own settings in its folder, such as the update `channel`. See [Configuration files](../develop/config.md).

## hub.toml

`.paperboat/hub.toml` makes a folder a hub.

| Key | Meaning |
| --- | --- |
| `id` | The hub's identity; it stays when you rename or move the folder |
| `name` | The name the apps show |
| `schema` | The format version |
| `author`, `created` | Who made it, and when |
| `keep` | How long history and the trash are kept: `90d`, `1y` or `always` |
| `ignore` | What the history leaves out |
| `[packages] inherit_user` | Whether the hub takes your packages and runtime dependencies |

The `.paperboat` folder also holds `history/` and `trash/`. Change these settings with [the hub controls](../guides/hubs/settings.md).

## paperboat-package.toml and .pbpkg

A package is a folder or repository with a `paperboat-package.toml`; `.pbpkg` is one packed into a file. See [Writing a package](../develop/packages.md).

## .pbr

Results files of runs: a zip of plain text whose parts read the same unzipped in a folder. See [Results](../concepts/results.md) and the [specs](https://github.com/paperboatlab/paperboat/tree/main/docs/pbr).

## .pst

A packed station: one file, made by **Pack** in the Launcher or Simplicial. See [Stations](../develop/stations.md).

## See also

- [Settings](settings.md)
