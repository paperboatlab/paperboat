# Keyboard shortcuts

Every Paperboat app gives a key one meaning: the same key does the same thing in every app. This page lists the keys every app shares and the ones only some apps have. Each app's {menu}`Settings > Shortcuts` lists every key that app binds ({kbd}`Ctrl /`, or {menu}`Help > Keyboard shortcuts`). Ctrl is ⌘ on a Mac.

> [!note]
> Copied from the shortcut registry (`UI kit and design system/files/rebrand/shortcuts.toml` in the design hub); check it again before the release. A key marked *being decided* has two meanings or two keys today.

> [!note]
> Screenshot needed: `paperboat-settings-shortcuts-light.webp` (and `-dark`): Settings › Shortcuts in the Launcher.

## In every app

| Keys | What it does |
| --- | --- |
| {kbd}`Ctrl N` | New (a flow, a script, a note, a model) |
| {kbd}`Ctrl O` | Open file… |
| {kbd}`Ctrl Shift O` | Open folder… |
| {kbd}`Ctrl S` | Save |
| {kbd}`Ctrl Shift S` | Save as… |
| {kbd}`Ctrl W` | Close file |
| {kbd}`Ctrl ,` | Settings… |
| {kbd}`Ctrl Z` | Undo |
| {kbd}`Ctrl Shift Z` | Redo |
| {kbd}`Ctrl X` | Cut |
| {kbd}`Ctrl C` | Copy |
| {kbd}`Ctrl V` | Paste |
| {kbd}`Ctrl A` | Select all |
| {kbd}`Ctrl F` | Find… (in the open file or view) |
| {kbd}`Ctrl K` | Command search (Search … in Malachite: the hub and the commands) |
| {kbd}`Alt 1` | The app's first page ({kbd}`Alt 1` … {kbd}`Alt 6`: its pages in rail order) |
| {kbd}`Ctrl B` | Show or hide the left panel (Files; Simplicial's Library; Articula's Files and library) |
| {kbd}`Ctrl Alt B` | Show or hide the right panel (Links; Variables; Source and Simulate) |
| {kbd}`Ctrl J` | Show or hide the bottom panel *(being decided)* |
| {kbd}`Ctrl \` | Collapse or expand the rail |
| {kbd}`Alt S` | Screenshot and annotate… ({kbd}`Option S` on a Mac; with Helix keys, in a code editor, Helix keeps it: use {kbd}`Ctrl K`). In the Launcher too, from Paperboat 0.6.0: [Take and annotate a screenshot](screenshots.md) |
| {kbd}`Esc` | Cancel the run (Simplicial); everywhere else: close the topmost dialog, menu or search |
| {kbd}`F1` | Docs: on a panel, page or dialog, its page in the Interface reference; on the word or block under the cursor where the app can, its docs; elsewhere, the manual |
| {kbd}`Ctrl /` | Keyboard shortcuts (opens {menu}`Settings > Shortcuts`); in an editor or on selected blocks: Comment or uncomment |

## In some apps

| Keys | Apps | What it does |
| --- | --- | --- |
| {kbd}`` Ctrl ` `` | Simplicial | Show or hide the Console *(being decided)* |
| {kbd}`Ctrl Alt F` | Julix | Show or hide the Figure panel |
| {kbd}`Ctrl Shift F` | Julix, Articula, Simplicial | Focus mode: every panel collapses, and comes back as it was |
| {kbd}`Alt M` | Simplicial | Next view mode |
| {kbd}`Alt V` | Articula | Interface sheet |
| {kbd}`Ctrl E` | Articula | Export… (the Export dialog, on the kind used last: a station, a linear station, A, B, C, D, an FMU…) |
| {kbd}`Ctrl 0` | Simplicial, Articula, Malachite | Back to the usual size: Zoom to fit (a canvas); the note text at its usual size (Malachite) |
| {kbd}`Ctrl =` | Malachite | Bigger note text (the editor and the Read view; the interface keeps its size) |
| {kbd}`Ctrl -` | Malachite | Smaller note text |
| {kbd}`Ctrl R` | Simplicial, Articula | Run (Simplicial's flow; Articula's Simulate) |
| {kbd}`F5` | Julix | Run the file; Continue while a debug run waits |
| {kbd}`Ctrl F5` | Julix | Start debugging |
| {kbd}`Shift F5` | Julix | Stop debugging |
| {kbd}`F6` | Julix | Pause debugging |
| {kbd}`F9` | Julix | Toggle a breakpoint (in the editor) |
| {kbd}`F10` | Julix | Step over |
| {kbd}`F11` | Julix | Step into |
| {kbd}`Shift F11` | Julix | Step out |
| {kbd}`Ctrl Enter` | Julix, Malachite | Run the cell (in the editor); Open to the side (in a file tree) (in the editor (Julix); the file tree (Malachite)) |
| {kbd}`Shift Enter` | Julix | Run the line or selection (in the editor) |
| {kbd}`Ctrl Shift Y` | Simplicial | Bypass the selected blocks (in the canvas) |
| {kbd}`Del` | Simplicial, Julix, Malachite, Articula | Delete the selection (blocks); Move to trash (a file tree row) (in the canvas; the file tree) |
| {kbd}`F2` | Julix, Malachite | Rename… (in the file tree) |
| {kbd}`Enter` | Julix, Malachite | Open (in the file tree) |
| {kbd}`Left` | Simplicial, Julix, Malachite, Articula | Close the folder, or go up a level (in the file tree; from Julix 0.4.2, Malachite 0.6.3, Simplicial 0.5.2, Articula 0.5.3) |
| {kbd}`Backspace` | Simplicial, Julix, Malachite, Articula | Go up a level; it never deletes: only {kbd}`Del` moves a row to the trash (in the file tree; from Julix 0.4.2, Malachite 0.6.3, Simplicial 0.5.2, Articula 0.5.3) |
