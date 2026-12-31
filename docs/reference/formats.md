# File formats

The files that Paperboat itself reads and writes. What an app saves, such as a flow or a note, is in the guide of that app.

| File | What it is |
| --- | --- |
| [`settings.json`](#settings-json) | Your settings, for all apps |
| [`recent.json`](#recent-json) | What you opened lately |
| [`config.toml`](#config-toml) | Your channel |
| [`hub.toml`](#hub-toml) | What makes a folder a hub |
| [`paperboat-package.toml`, `.pbpkg`](#paperboat-package-toml-and-pbpkg) | A package |
| [`.pbr`](#pbr) | The results of a run |
| [`.pst`](#pst) | A station in one file |

## Folders

| Folder | What is in it |
| --- | --- |
| `~/.local/share/paperboat` | Your settings, the apps, packages, and copies of what was downloaded |
| `$XDG_RUNTIME_DIR/paperboat` | The logs of running sessions, what the apps print in a share that runs in a terminal (`share.log`), and the socket of `paperboatd` |
| `~/Documents/paperboat` | New hubs, unless you choose another place |

The variables `PAPERBOAT_HOME` and `PAPERBOAT_RUNTIME_DIR` move the first and the second.

## settings.json

One JSON object with a key for each setting that you changed:

```json
{ "version": 1, "rev": 12, "theme": "dark", "scale": 1.25, "editor.fontSize": 14 }
```

What isn't in the file has its first value. So does a key with a value that Paperboat doesn't know. `version`, `rev` and keys that begin with `moved.` belong to Paperboat. The other keys are in [[reference/settings|Settings]]. Malachite and Simplicial add their own, which are in their guides: `malachite.noteSize`, `malachite.margin`, `malachite.files`, `malachite.files.order` and `simplicial.minimap`.

Change the file with `paperboat settings set` rather than by hand, because an open window may write at the same moment. A file that isn't valid JSON is put aside as `settings.json.bad-<time>`, and nothing in it is lost.

## recent.json

The folders, hubs and files you opened, the newest first, 40 at most:

```json
{
  "version": 1,
  "recent": [
    { "kind": "folder", "path": "/home/mei/tank-test", "app": "julix", "at": 1798147095 }
  ]
}
```

`kind` is `folder`, `hub` or `file`, and `at` the time in seconds since 1970. {menu}`File > Open recent > Clear recent` empties it for all apps. In Malachite, it clears the hubs and Malachite's notes only.

## config.toml

One setting of Paperboat itself, `channel`: which releases you get. `paperboat channel` changes it, and [[guides/install/channel|Change the update channel]] explains the three.

## hub.toml

The file `.paperboat/hub.toml` makes a folder a [[concepts/hubs|hub]]:

```toml
id = "h_my0oqxwg53b78606"
name = "Furuta Lab"
schema = 3
author = "Mei"
created = "2026-12-23T22:09:37Z"
keep = "always"
ignore = ".paperboat/out/ out/ *.tmp"
```

| Key | What it means |
| --- | --- |
| `id` | How Paperboat recognises the hub. It stays when you rename or move the folder |
| `name` | The name that the apps show |
| `schema` | The version of this format |
| `author`, `created` | Who made the hub, and when |
| `keep` | How long the hub keeps what you delete: `90d`, `1y` or `always` |
| `ignore` | What gets no versions, as patterns with spaces between them |
| `[packages]` | Packages that the hub needs, each with where it comes from |

Beside it, `.paperboat` holds the versions in `history` and what you deleted in `trash`. Change the settings in the window **Hubs** or with `paperboat hub config`: [[guides/hubs/settings|Change a hub's settings]].

## paperboat-package.toml and .pbpkg

A folder or repository with a `paperboat-package.toml` is a [[concepts/packages|package]]. A `.pbpkg` file is one packed into a single file to send. [[develop/packages|The package file]] describes every key.

## .pbr

The [[concepts/results|results]] of a run: a zip archive of plain text. [[guides/terminal/check-results|Work with results files]] shows how to look into one, and the [specification](https://github.com/paperboatlab/paperboat/tree/main/docs/pbr) has every detail.

## .pst

A station packed into one file, with its program. The Launcher, Simplicial and Articula write it. [Station files](pb:simplicial/reference/station-files) describes what is in it.

## See also

- **Reference:** [[reference/settings|Settings]]
- **For developers:** [[develop/config|Configuration files]]
