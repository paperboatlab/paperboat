---
help: ["launcher.dialog.settings"]
---

# Settings

{menu}`File > Settings…` ({kbd}`Ctrl ,`) opens one window in every app and the Launcher. A change applies at once; there is no Save. The settings are for all apps at once and are kept in [settings.json](formats.md#settings-json).

> [!note] Picture: paperboat-settings-general
> **Shows:** the General page of the Settings.
> **State:** Settings opened in Julix with Ctrl ,; the page General; Theme on System.
> **Crop:** the dialog.
> **Alt:** The Settings dialog on its General page: theme, interface scale and how another app's file opens.
> **Caption:** The General page is the same in every app.

## The pages

| Page | What it has | Shown in |
| --- | --- | --- |
| General | Theme, size and how other apps open | Every app and the Launcher |
| Launcher | Updates | The Launcher |
| Editor | The code editor | Julix, Malachite and Articula |
| Shortcuts | The keys of the window | Everywhere |

Apps add their own pages, described in their guides.

## Theme and size

| Setting (key) | Values | Default | Meaning |
| --- | --- | --- | --- |
| Theme (`theme`) | Light, Dark, System | System | The colours of every app |
| Interface scale (`scale`) | Compact 75 %, Default 100 %, Large 125 % | 100 % | The size of the interface |

## Other apps

| Setting (key) | Values | Default | Meaning |
| --- | --- | --- | --- |
| When you click another app's file (`otherFiles`) | Preview first, Straight to the app | Preview first | A preview with **Open in** above it, or the app at once |
| Where the other app opens (`open`) | In this window, In a new window | In this window | The window turns into the other app, or a new window opens |
| Keep the previous app running (`keepMinutes`) | 0 to 1440 | 10 | Minutes the app you left keeps running; 0 stops it at once |

## Updates

| Setting | Values | Default | Meaning |
| --- | --- | --- | --- |
| Automatic updates (`launcher.updates`) | Off, Check and ask | Off | Checks at start and every six hours, and asks before it installs |
| Update channel | Release, Beta, Dev | Release | Which versions are offered ([Channels](../concepts/channels.md)) |

The **Version** row has **Check for updates**. The update channel is kept in `config.toml`, not in `settings.json`.

## Editor

| Setting (key) | Values | Default |
| --- | --- | --- |
| Theme (`editor.theme`) | `fleet`, `paperboat` or your own | fleet |
| Font (`editor.font`) | mono, system, serif | mono |
| Size (`editor.fontSize`) | 11, 12, 12.5, 13, 14, 15, 16 px | 12.5 |
| Line height (`editor.lineHeight`) | 20, 22, 24, 26, 28 px | 20 |
| Keys (`editor.keymap`) | Standard, Vim, Helix | Standard |
| Tab size (`editor.tabSize`) | 2, 4, 8 | 4 |
| Wrap lines (`editor.wrap`) | on, off | off |
| Autocomplete (`editor.autocomplete`) | on, off | on |
| Close brackets (`editor.brackets`) | on, off | on |
| Lint (`editor.lint`) | on, off | on |
| Preview tabs (`editor.previewTabs`) | on, off | on |
| Your themes (`editor.themes`) | named themes: a base and the colours it changes | none |

## Example

```bash
paperboat settings set '{"theme": "dark", "keepMinutes": 30}'
```

## See also

- [settings.json](formats.md#settings-json)
- [Shortcuts](shortcuts.md)
