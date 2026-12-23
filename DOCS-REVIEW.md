# Review of the 1.0.0 documentation (Paperboat)

Branch `docs/1.0.0`, with `origin/main` at `69810385f` merged in (#768, #799, #800, #801, #803). Checked with Malachite 0.14.0: `malachite hub site docs <out> --check` gives 0 errors and 30 warnings, all of them `pb:` links that need `--guides`. Help ids: 394 resolved before, 394 after, none lost its section. `npm run docs:export -w @paperboat/launcher -- --check` passes. Pages: 33 before, 94 after. Nothing was run in a window: labels come from the code.

## 1. What changed, page by page

The hub opens on `getting-started.md` (`start` in `docs/.paperboat/reader.toml`); the contents list is at its end, and `index.md` is the Home page inside it.

New:

- `reference/packages.md` (package behaviour) and `reference/screenshots.md`
- `index.md` (rewritten as Home), `getting-started.md`, `with-other-apps.md`, `troubleshooting.md`, `release-notes.md`
- `tutorials/` (index, hub-with-history, own-package), `workflows/` (index, model-to-flow, controller-in-julix, keep-the-trail)
- `guides/` with install, launcher, hubs, packages, organise, terminal
- `concepts/` (platform, packages, channels, runtimes, sessions, results; hubs rewritten)
- `reference/` index, launcher, shortcuts, settings, commands, requirements, messages/index
- `apps/` (short introductions)

Moved (old -> new):

- `user/launcher.md` -> `reference/launcher.md` (rewritten, help ids with it) and `guides/launcher/`
- `user/install.md` -> `guides/install/` and `reference/requirements.md`
- `user/commands.md` -> `reference/commands.md`; `user/shortcuts.md` -> `reference/shortcuts.md`; `user/settings.md` -> `reference/settings.md`
- `user/tasks.md` -> `guides/packages/`, `guides/launcher/`, `guides/organise/`
- `user/screenshots.md` -> `guides/organise/screenshot.md` (shortened)
- `user/terminal.md` -> `guides/terminal/`
- `user/messages-cli.md` -> `reference/messages/cli.md`; `user/messages-launcher.md` -> `reference/messages/launcher.md`
- `user/apps/*` -> `apps/*`
- `technical/*` -> `develop/*` (`apps.md` -> `writing-an-app.md`, `docs.md` -> `writing-docs.md`)
- `reference/interface.md` and `reference/formats.md` stay, updated
- `concepts/hubs.md` stays, rewritten

Removed: `user/index.md` (Home and the category pages replace it) and the old `user/` pages above. Removed from the text: version marks and history ("from 0.x"), TODO and Unconfirmed notes, the "outline for now" note. The old known limitations were each checked on main:

| Limitation | On main | Where it is |
| --- | --- | --- |
| Launcher packages without libgbm and libasound | Fixed: the 0.12.1 rpm and deb require them (issue #538 is still open) | left out |
| Simplicial has no Mac build | Fixed: 0.12.2 has a `darwin-arm64` archive | left out |
| Cancel does not stop a simulation on a Mac | Fixed: `runtime.cancel`, which Articula 0.9.3 uses | left out |
| Toolkits installed with 0.5.0 are not updated with Simplicial | Still true (#537) | `reference/packages.md`, `troubleshooting.md` |
| Python figures are not shown | Still true (#158) | `concepts/runtimes.md`, `troubleshooting.md` |
| Python packages are on this computer only | Still true | `concepts/runtimes.md`, `guides/packages/runtime-package.md` |

## Corrected in the second pass

- Only Malachite records a hub's versions. The history tutorial used Julix and could not work; it now uses Malachite, and the hub pages say so.
- The own-package tutorial defined `step`, which Julia already has; it now defines `unit_step`.
- Folder-only packages and `--project` are gone (#714): removed from `reference/packages.md`, `reference/commands.md` and `develop/packages.md`.
- `addon add --dry-run` and `package add --dry-run` do take the lock.
- A share is reached by forwarding its port over SSH: the gateway refuses any other host name, so "your own tunnel" was wrong.
- Screenshots: the Pen tool, Ctrl+click to mark a part, the Replace question.
- Terminal interface keys, hub settings labels, the runtime package and Git install steps, `.pbr` Open with.
- The three workflows and the two tutorials now say what to press and type.

`control.md` (a spec, not a hub page): added `runtime.cancel`, the lease state `building` and the `precompile.*` events, and replaced the old OpenModelica-on-a-Mac example. `pbr/`, `apps.md`, `building.md`, `runtime.md` unchanged.

## Where the old facts are now

| Old page and section | Facts are now in | Left out, and why |
| --- | --- | --- |
| `index.md` | `index.md` | The "outline for now" note; the two-manuals wording |
| `user/install.md`: What you need | `reference/requirements.md`, `guides/install/linux.md` | Behaviour of 0.7.0 and earlier without git |
| `user/install.md`: Install, Checking the packages, First start | `guides/install/linux.md`, `macos.md`, `check-a-download.md`, `add-an-app.md`, `getting-started.md` | Version marks |
| `user/install.md`: Update channels, Updating | `concepts/channels.md`, `guides/install/channel.md`, `update.md` | How 0.4.0 and 0.5.0 updates behaved |
| `user/install.md`: Known limitations | `reference/requirements.md` (Windows, Linux), `guides/install/macos.md` (quarantine, Docker Desktop), `concepts/runtimes.md`, `concepts/hubs.md`, `reference/packages.md` | Three fixed ones (table in section 1) |
| `user/launcher.md`: window, About, Apps, logs, Stations, Packages, Runtimes, Hubs, Console, Updates | `reference/launcher.md`, `guides/launcher/`, `guides/hubs/` | `--page toolkits` alias; screenshot keys (the commands have none now) |
| `user/commands.md`: Using it, In every app, In the Launcher | `reference/commands.md`, `reference/launcher.md`, `reference/shortcuts.md` | The `Alt S` key (removed from the kit) |
| `user/commands.md`: command tables, app commands | `reference/commands.md` (tables, Notes on commands, Commands Simplicial adds) | "From 0.x" and what 0.3.1 refused. Malachite's hub commands are now Paperboat's own `hub` commands |
| `user/settings.md` | `reference/settings.md`, `reference/formats.md` | "Version" row described as CLI and daemon versions (it has Check for updates) |
| `user/shortcuts.md`: shared keys | `reference/shortcuts.md` | `Alt S` |
| `user/shortcuts.md`: keys of some apps | each app's guide (`Ctrl E`, `Alt V`, `Alt M`, `Ctrl Alt F`, `F5` to `F11`, `Ctrl 0 = -`, `Ctrl R`, `Ctrl Enter`, `Shift Enter`, `Ctrl Shift Y`) | Kept out so each key has one home; check the four app guides have them |
| `user/tasks.md`: install, open, examples, screenshot, update | `guides/install/`, `guides/launcher/`, `guides/packages/examples.md`, `guides/organise/` | |
| `user/tasks.md`: packages, folders from before, open apps, lock, indexes | `guides/packages/`, `reference/packages.md` | `--project`, `package folders` and folder records are gone (#714) |
| `user/tasks.md`: station modules | `guides/terminal/build-module.md`, `develop/stations.md` | ABI and behaviour history of 0.3.1 to 0.5.0 |
| `user/tasks.md`: see and stop | `guides/launcher/sessions.md` | |
| `user/screenshots.md` | `guides/organise/screenshot.md`, `reference/screenshots.md` | Version marks |
| `user/terminal.md` | `guides/terminal/`, `reference/commands.md` | "Node.js 22 or newer" (it is 22.18) |
| `user/apps/*` | `apps/*`; window details in each app's guide | Outline TODOs |
| `user/messages-*.md` | `reference/messages/` | |
| `concepts/hubs.md` | `concepts/hubs.md`, `guides/hubs/` | |
| `reference/interface.md` | same page | Old names of the two "other app" settings |
| `reference/formats.md` | `reference/formats.md`, `reference/settings.md` | |
| `technical/*` | `develop/*` | TODO, Unconfirmed and Screenshot notes; "from 0.x", issue numbers and release history, mostly in `packages.md`, `stations.md`, `toolkits.md`. Compared with `docs/technical/` on main; current facts that had gone are back |

## 2. Page checks

- [ ] `index.md`: read only
- [ ] `getting-started.md`: Try: the whole page on a fresh install, in order
- [ ] `tutorials/index.md`: read only
- [ ] `tutorials/hub-with-history.md`: Try: the two Ctrl S versions showing in the Launcher's History; Restore of the second one
- [ ] `tutorials/own-package.md`: Try: `package make` then `install --from`; `using MySteps` and `unit_step(2, 1)` in the REPL (no Julia here to run it)
- [ ] `workflows/index.md`: read only
- [ ] `workflows/model-to-flow.md`: Try: Export station, then File > Open file… in Simplicial; wiring and Ctrl R
- [ ] `workflows/controller-in-julix.md`: Try: F5 on the script as written (omc and Julia were not run; the function name and matrix layout are from OpenModelica 1.27.1's source); the import and the wiring of the gain
- [ ] `workflows/keep-the-trail.md`: Try: embedding a `.mo`, a flow and a `.csv`; Run on the script card
- [ ] `guides/index.md`: read only
- [ ] `guides/install/index.md`: read only
- [ ] `guides/install/linux.md`: Try: the commands on a clean machine, the NodeSource lines above all (they are outside this repository)
- [ ] `guides/install/macos.md`: Try: the two xattr blocks; `runtime machine init`
- [ ] `guides/install/check-a-download.md`: Try: `gh attestation verify` on a release file
- [ ] `guides/install/add-an-app.md`: Try: Install on a card, and what the card says after
- [ ] `guides/install/update.md`: Try: the restart dialog with something running
- [ ] `guides/install/channel.md`: Try: changing the channel in Settings and with `paperboat channel`
- [ ] `guides/install/uninstall.md`: Try: the Mac paragraph
- [ ] `guides/launcher/index.md`: read only
- [ ] `guides/launcher/manage-apps.md`: Try: Uninstall from **More**; a `.pbr` through **Open with**
- [ ] `guides/launcher/sessions.md`: Try: Logs, Restart and Stop on a running session
- [ ] `guides/launcher/runtimes.md`: Try: Interrupt on a busy cell; Remove unused
- [ ] `guides/launcher/stations.md`: Try: New station…, Check, Pack…
- [ ] `guides/launcher/console.md`: Try: Tab completion; a command chosen with Ctrl K
- [ ] `guides/hubs/index.md`: read only
- [ ] `guides/hubs/create.md`: Try: New hub… then Use this hub
- [ ] `guides/hubs/open.md`: Try: File > Connect to a hub… from an app; File > Close hub
- [ ] `guides/hubs/history.md`: Try: Restore of one file, then of the whole hub
- [ ] `guides/hubs/settings.md`: Try: Keep versions, and Leave out saved with Enter
- [ ] `guides/hubs/organise.md`: Try: Rename, Move…, Find folder… after moving it by hand
- [ ] `guides/hubs/share.md`: Try: the SSH forward from a second computer
- [ ] `guides/hubs/connect-remote.md`: Try: connecting to that share; Forget…
- [ ] `guides/packages/index.md`: read only
- [ ] `guides/packages/runtime-package.md`: Try: Add of a Julia and of a Python package from the Runtimes page
- [ ] `guides/packages/install.md`: Try: Install from Available; the notification
- [ ] `guides/packages/from-git-or-disk.md`: Try: a folder and a Git URL with a tag
- [ ] `guides/packages/update-remove.md`: Try: Update all; Restart station in Simplicial
- [ ] `guides/packages/examples.md`: Try: Open example from Ctrl K; Copy to a folder…
- [ ] `guides/packages/make.md`: Try: Make a package… with Install it for me now; Save as .pbpkg
- [ ] `guides/packages/index-add.md`: Try: adding a folder index and removing it
- [ ] `guides/packages/repair.md`: Try: Check again and Repair on the Developer tab
- [ ] `guides/organise/index.md`: read only
- [ ] `guides/organise/open-work.md`: Try: Open folder…, a recent entry, Close folder
- [ ] `guides/organise/files.md`: Try: F2, drag to move, Ctrl Z after a delete
- [ ] `guides/organise/trash.md`: Try: Restore when the name is taken
- [ ] `guides/organise/switch-app.md`: Try: Alt A, then Alt ← back
- [ ] `guides/organise/screenshot.md`: Try: Ctrl+click a part, Retake after closing a panel, Save… twice with one name
- [ ] `guides/terminal/index.md`: read only
- [ ] `guides/terminal/command-line.md`: read only
- [ ] `guides/terminal/terminal-ui.md`: Try: `/packages`: i, o and Esc
- [ ] `guides/terminal/check-results.md`: Try: `pbr inspect` and `pbr check` on a real file
- [ ] `guides/terminal/build-module.md`: Try: `module build` of a new C++ station
- [ ] `concepts/index.md`: read only
- [ ] `concepts/platform.md`: read only
- [ ] `concepts/hubs.md`: read only
- [ ] `concepts/packages.md`: read only
- [ ] `concepts/channels.md`: read only
- [ ] `concepts/runtimes.md`: read only
- [ ] `concepts/sessions.md`: read only
- [ ] `concepts/results.md`: read only
- [ ] `reference/index.md`: read only
- [ ] `reference/interface.md`: read only
- [ ] `reference/launcher.md`: read only
- [ ] `reference/shortcuts.md`: read only
- [ ] `reference/settings.md`: read only
- [ ] `reference/commands.md`: read only
- [ ] `reference/packages.md`: read only (checked against src/cli/main.cpp)
- [ ] `reference/screenshots.md`: read only (checked against the kit's source)
- [ ] `reference/formats.md`: read only
- [ ] `reference/messages/index.md`: read only
- [ ] `reference/messages/cli.md`: read only
- [ ] `reference/messages/launcher.md`: read only
- [ ] `reference/requirements.md`: read only (glibc and libstdc++ read from the 0.12.1 packages)
- [ ] `apps/index.md`: read only
- [ ] `apps/simplicial.md`: read only
- [ ] `apps/malachite.md`: read only
- [ ] `apps/julix.md`: read only
- [ ] `apps/articula.md`: read only
- [ ] `with-other-apps.md`: read only
- [ ] `troubleshooting.md`: read only
- [ ] `release-notes.md`: read only
- [ ] `develop/index.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/architecture.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/writing-an-app.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/packages.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/toolkits.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/stations.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/modelica.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/config.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/api.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/results.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/examples.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/building.md`: read only (compared with docs/technical on main; what was current is kept)
- [ ] `develop/writing-docs.md`: read only (compared with docs/technical on main; what was current is kept)

## 3. What needs you

- The website's manual address: the old pages were `user/...`. Do you want redirects?
- Which of the open pull requests in section 5 are meant for 1.0.0.
- Nothing was run in a window, and no Julia or OpenModelica was run. The checkboxes above say what to try.
- Docker Desktop on a Mac is stated as untested.
- From issue #580, not written here because they belong to the other apps' guides: the run pass on slots, `NumericBlock::state_into` / `set_state_from` and `Model::set_x_from` (Simplicial), vectors in Julix, Articula's editor settings, Malachite's screenshot link, views and "When Malachite stops".

## 4. Screenshot placeholders (16, plus the example in `develop/writing-docs.md`)

- `paperboat-getting-started-apps` (getting-started.md): the whole Launcher window on the Apps page, with the rail, the bar and the app cards.
- `paperboat-getting-started-julix` (getting-started.md): the Julix window after the run.
- `paperboat-update-restart-dialog` (guides/install/update.md): the Restart for Paperboat dialog.
- `paperboat-history-tab` (guides/hubs/history.md): the Hubs window on the History tab of a local hub.
- `paperboat-share-terminal` (guides/hubs/share.md): a terminal after paperboat share, then the sign-in page in a browser.
- `paperboat-install-packages-available` (guides/packages/install.md): the Packages page on Available with one package chosen.
- `paperboat-make-dialog` (guides/packages/make.md): the Make a package dialog.
- `paperboat-trash-dialog` (guides/organise/trash.md): the Trash dialog of an app in a folder.
- `paperboat-switch-app-file-preview` (guides/organise/switch-app.md): the preview of another app's file over Julix.
- `paperboat-screenshot-annotate-window` (guides/organise/screenshot.md): the annotate window over a dimmed app.
- `paperboat-launcher-window` (reference/launcher.md): the whole Launcher window on Apps, with the rail expanded.
- `paperboat-launcher-apps` (reference/launcher.md): the Apps page with its cards and the Active sessions table.
- `paperboat-launcher-packages` (reference/launcher.md): the Packages page on Installed, with one package chosen.
- `paperboat-launcher-runtimes` (reference/launcher.md): the Runtimes page with the Julia runtime chosen, on Running.
- `paperboat-launcher-hubs` (reference/launcher.md): the Hubs window on the Overview tab of a local hub.
- `paperboat-launcher-console` (reference/launcher.md): the Console page with one command and its output.

## 5. Bugs, reader problems, links, features

### Scripts, CI and code that still use old paths (they were not changed)

- `scripts/docs-offline.ts` opens `user/launcher.html`, `user/install.html`, `user/messages-launcher.html`, `user/messages-cli.html` (now `reference/launcher.html`, `guides/install/`, `reference/messages/`): CI's `docs` job will fail on this branch.
- `scripts/docs-quarantine-test.sh` and `scripts/install-test.sh` read `docs/user/install.md`; `.github/workflows/install-test.yml` watches it. The commands are now in `guides/install/linux.md` and `macos.md`: CI's `docs-macos` and `install-test` will fail.
- `.github/workflows/package.yml` (comment), `scripts/README.md`, `README.md`, `ARCHITECTURE.md`, `indexes.toml`, `src/lib/package.cpp` (an error message), `src/lib/process.cpp` (comment) name `docs/user/` or `docs/technical/`.
- `cmake/macos/ReadMe.txt` (shown by the Mac installer) links `/docs/paperboat/next/user/install.html`; `README.md` links `/paperboat/user/install.html`.
- Website (paperboatlab.github.io): `pages/download.html` uses `{{paperboat_docs}}user/install.html`, `pages/download-shell.html` uses `user/launcher.html`; `test_build.py` expects both (and `concepts/hubs.html`, which still exists). New targets: `guides/install/index.html` and `reference/launcher.html`. Not changed there: only the docs notice was removed (branch `docs/1.0.0`, commit ee03481; 50 tests pass, 2 skipped).

### Possible app bugs

- `package doctor`'s description in `src/cli/commands.toml` still says it installs "what a folder had from before", which #714 removed.
- The message for a missing Node says "22 or newer" (`src/cli/main.cpp`, `launch_tui`); the need is 22.18.
- Nothing registers the `.pbr` file type (`apps/launcher/linux/paperboat-launcher.desktop` has no `MimeType`), so **Open with** does not offer Paperboat by itself.
- `runtimes/wasm-build/runtime.toml` still pins the image with station ABI 2, while `images/images.toml` builds ABI 3. When the pin moves, `develop/stations.md` must say 3.
- The meaning of `paperboat.msg.no-backend` in `src/cli/messages.toml` still has the old OpenModelica-on-a-Mac wording (#580, after #680).

### Reader

- No reader problem seen in the export; the pages were not looked at in a browser.

### Links to other apps

Checked with all five guides' `docs/1.0.0` exported together and `--guides` given: every `pb:` link written in a page, with its heading, resolves. The shared line that a `reference` block draws still links old Paperboat pages (below).

### Features not on main

No open-PR feature is documented. These open pull requests would change pages:

- #769, #774, #783: what removing a hub takes with it, and adding an app package that packages hold (`guides/packages/`, `guides/hubs/`, `reference/launcher.md`)
- #805, #806, #807: Launcher counts and versions, choosing a package file to install, "Reveal folder" (`reference/launcher.md`, `guides/packages/`)
- #808: moves the pinned module build image (`develop/stations.md`)
- #809: version 0.12.2
- #802: what the Isolation card says (`reference/launcher.md`, `concepts/runtimes.md`)
- #736: app action metadata in the command registry (`reference/commands.md`)

## Cross-check of the five guides

Changed:

- `concepts/hubs`: switching to another note also makes a version.
- `concepts/results`, `develop/results`, `with-other-apps`: not every app shows a results file, and a Malachite note draws none (`shared/reader/embeds.ts` gives a name card).
- `guides/packages/runtime-package`: a new package needs no restart in Julix or Malachite; an update or removal does.
- `guides/packages/make`: **Install it for me now** is on by default (the kit's dialog), and the dialog's shared defaults are here now.
- `reference/shortcuts`: Articula's Console key.
- `workflows/model-to-flow`: the Linear station line was garbled.
- `develop/packages`, `develop/toolkits`: links to Simplicial's old `technical_manual.html` now go to its 1.0.0 page.
- Category pages use the contents list's labels, so titles no longer show twice. Eight placeholders renamed to `paperboat-<page>-<what>`.

**App bug (Malachite's reader, `shared/reader/reference.ts`), affects the four app guides:** the line a `reference` block writes about shared entries links `user/shortcuts`, `user/commands`, `user/settings` and `user/messages-launcher` in the Paperboat guide. At 1.0.0 those pages are `reference/...`, so 16 links (four in each app guide) lead nowhere on the site. The export's `--check` does not report them. No docs change can fix it without stand-in pages at the old addresses.

To check by hand:

- [ ] `guides/packages/runtime-package`: add a Julia package while Julix is open, then `using` it.
- [ ] `guides/packages/make`: open the dialog and check its defaults.

## Since the cross-check: main merged

- #768: `--hub` is gone from `package list`, `add`, `remove`, `update`, `doctor` and `offer` (`reference/commands.md`), `package hub-policy` and `inherit_user` are gone (`reference/commands.md`, `reference/formats.md`, `guides/hubs/settings.md`), and the Console passes the hub to `package install`, `package status` and `runtime ps` only (`reference/launcher.md`).
- #799: a module build refuses a link that leads out of the station's folder (`develop/stations.md`, `guides/terminal/build-module.md`).
- #803 (undo an edit of a results file) is in the C++ library only and no app calls it yet, and #801 is a label ("1 version"): no page changed.
- #800: no page changed. The share tells Simplicial's server `--run-code` (`PAPERBOAT_SHARE_RUN_CODE=1`), and nothing in Simplicial reads it. No open Simplicial pull request reads it either. When one does, say in `guides/hubs/share.md` and in Simplicial's shared-hub page what the flag then decides.
- Picking up a new package: a running session needs no restart, for Julia and Python, from the Runtimes page or from a package (both install into the same environment for you). `guides/launcher/runtimes.md`, `troubleshooting.md` and `apps.md` now agree. Why: the julia runtime's load path has `@paperboat` (`runtimes/julia/runtime.toml`, `JULIA_LOAD_PATH`), which Julia reads at each `using`; the python runtime adds the user's site-packages before every cell (`runtimes/python/lib/paperboat_runtime/__init__.py`, `Session.eval` calls `_add_package_volume`). Both were run with a package added after the start.

**App bug:** the Launcher says "Restart a running app or notebook to use a package you just added." (`apps/launcher/src/Runtimes.tsx`, about line 622). It is needed only after an update or a removal.

**App bug:** `package list`'s description in `src/cli/commands.toml` still says "(yours, or a hub's)".
