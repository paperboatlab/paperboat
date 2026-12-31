---
help: ["launcher.dialog.settings"]
---

# Settings

{menu}`File > Settings…`, or {kbd}`Ctrl ,`, opens the same window in every app and in the Launcher. What you change applies at once, in all windows and all apps. There is nothing to save.

| Page | What it has | Where |
| --- | --- | --- |
| **General** | The theme, the size, and how other apps open | Everywhere |
| **Launcher** | Updates | In the Launcher |
| **Editor** | The code editor | In Julix, Malachite and Articula |
| **Shortcuts** | All keys of this window | Everywhere |

The page with an app's own name is described in its guide.

## Theme and size

| Setting | Choices | At first | Key |
| --- | --- | --- | --- |
| **Theme** | Light, Dark, System, which follows your desktop | System | `theme` |
| **Interface scale** | Compact 75 %, Default 100 %, Large 125 % | 100 % | `scale` |

## Other apps

| Setting | Choices | At first | Key |
| --- | --- | --- | --- |
| **When you click another app's file** | Preview first, Straight to the app | Preview first | `otherFiles` |
| **Where the other app opens** | In this window, In a new window | In this window | `open` |
| **Keep the previous app running** | 0 to 1440 minutes. 0 ends it at once. Above 0, Simplicial stays until a run of a saved flow is done | 10 | `keepMinutes` |

[[guides/organise/switch-app|Switch to another app]] shows what they do.

## Updates

| Setting | Choices | At first | Key |
| --- | --- | --- | --- |
| **Automatic updates** | Off, Check and ask | Off | `launcher.updates` |
| **Update channel** | Release, Beta, Dev | Release | In `config.toml` |

The window shows **Automatic updates** under **Updates**, and the other two under **Channel and version**.

**Check and ask** looks for a newer version at the start and every six hours, and asks before it installs. The row **Version** under **Channel and version** has **Check for updates** and the **Release notes**. [[guides/install/channel|Change the update channel]] explains the choice.

## Editor

| Setting | Choices | At first | Key |
| --- | --- | --- | --- |
| **Theme** | `fleet`, `paperboat`, or one of your own | `fleet` | `editor.theme` |
| **Font** | Mono, system, serif | Mono | `editor.font` |
| **Size** | 11, 12, 12.5, 13, 14, 15 or 16 px | 12.5 px | `editor.fontSize` |
| **Line height** | 20, 22, 24, 26 or 28 px | 20 px | `editor.lineHeight` |
| **Keys** | Standard, Vim, Helix | Standard | `editor.keymap` |
| **Tab size** | 2, 4 or 8 | 4 | `editor.tabSize` |
| **Wrap lines** | On, off | Off | `editor.wrap` |
| **Autocomplete** | On, off | On | `editor.autocomplete` |
| **Close brackets** | On, off | On | `editor.brackets` |
| **Lint** | On, off | On | `editor.lint` |
| **Preview tabs** | On, off | On | `editor.previewTabs` |
| **Your themes** | A theme and what you change in it | None | `editor.themes` |

**Lint** marks mistakes while you type. The settings of Articula have neither **Autocomplete** nor **Lint**.

## In a terminal

The last column of the tables is the name of a setting for scripts and for a second computer. `paperboat settings` prints what you have changed, and this changes two settings:

```sh
paperboat settings set '{"theme": "dark", "keepMinutes": 30}'
```

Open windows follow at once. `null` as the value puts a setting back to what it was at first.

## See also

- **Topics:** [[guides/organise/switch-app|Switch to another app]], [[guides/install/channel|Change the update channel]]
- **Reference:** [[reference/shortcuts|Keyboard shortcuts]], [[reference/formats#settings-json|settings.json]]
