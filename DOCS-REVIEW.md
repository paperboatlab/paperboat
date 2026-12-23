# Review of the 1.0.0 documentation (Paperboat)

Branch `docs/1.0.0`. Checked with Malachite 0.14.0: `malachite hub site docs <out> --check` gives 0 errors and 30 warnings, all of them `pb:` links that need `--guides`. Help ids: 394 resolved before, 394 after, none lost its section. `npm run docs:export -w @paperboat/launcher -- --check` passes. Pages: 33 before, 94 after. Nothing was run in a window: labels come from the code.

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

Removed: `user/index.md` (Home and the category pages replace it) and the old `user/` pages above. Removed from the text: version marks and history ("from 0.x"), TODO and Unconfirmed notes, the "outline for now" note. Also removed: the list of known limitations of old versions (libgbm before 0.7.0, toolkits installed with 0.5.0, "Simplicial's Mac build comes with 0.7.0", Python figures not shown, Cancel not stopping a Mac simulation). Check whether any of these is still true at 1.0.0.

`control.md` (a spec, not a hub page): added `runtime.cancel`, the lease state `building` and the `precompile.*` events, and replaced the old OpenModelica-on-a-Mac example. `pbr/`, `apps.md`, `building.md`, `runtime.md` unchanged.

## Where the old facts are now

| Old page and section | Facts are now in | Left out, and why |
| --- | --- | --- |
| `index.md` | `index.md` | The "outline for now" note; the two-manuals wording |
| `user/install.md`: What you need | `reference/requirements.md`, `guides/install/linux.md` | Behaviour of 0.7.0 and earlier without git |
| `user/install.md`: Install, Checking the packages, First start | `guides/install/linux.md`, `macos.md`, `check-a-download.md`, `add-an-app.md`, `getting-started.md` | Version marks |
| `user/install.md`: Update channels, Updating | `concepts/channels.md`, `guides/install/channel.md`, `update.md` | How 0.4.0 and 0.5.0 updates behaved |
| `user/install.md`: Known limitations | `reference/requirements.md` (Windows, Linux), `guides/install/macos.md` (quarantine, Docker Desktop), `concepts/runtimes.md` (Mac containers, Python figures and packages), `concepts/hubs.md` | libgbm in 0.7.0 packages and Simplicial's Mac build at 0.7.0 (fixed by later releases). Cancel of a Mac Articula run: left to Articula, see section 3 |
| `user/launcher.md`: window, About, Apps, logs, Stations, Packages, Runtimes, Hubs, Console, Updates | `reference/launcher.md`, `guides/launcher/`, `guides/hubs/` | `--page toolkits` alias; screenshot keys (the commands have none now) |
| `user/commands.md`: Using it, In every app, In the Launcher | `reference/commands.md`, `reference/launcher.md`, `reference/shortcuts.md` | The `Alt S` key (removed from the kit) |
| `user/commands.md`: command tables, app commands | `reference/commands.md` (tables, Notes on commands, Commands Simplicial adds) | "From 0.x" and what 0.3.1 refused. Malachite's hub commands are now Paperboat's own `hub` commands |
| `user/settings.md` | `reference/settings.md`, `reference/formats.md` | "Version" row described as CLI and daemon versions (it has Check for updates) |
| `user/shortcuts.md`: shared keys | `reference/shortcuts.md` | `Alt S` |
| `user/shortcuts.md`: keys of some apps | each app's guide (`Ctrl E`, `Alt V`, `Alt M`, `Ctrl Alt F`, `F5` to `F11`, `Ctrl 0 = -`, `Ctrl R`, `Ctrl Enter`, `Shift Enter`, `Ctrl Shift Y`) | Kept out so each key has one home; check the four app guides have them |
| `user/tasks.md`: install, open, examples, screenshot, update | `guides/install/`, `guides/launcher/`, `guides/packages/examples.md`, `guides/organise/` | |
| `user/tasks.md`: packages, folders from before, open apps, lock, indexes | `guides/packages/`, `reference/packages.md` | `--project` and `package folders` are gone commands |
| `user/tasks.md`: station modules | `guides/terminal/build-module.md`, `develop/stations.md` | ABI and behaviour history of 0.3.1 to 0.5.0 |
| `user/tasks.md`: see and stop | `guides/launcher/sessions.md` | |
| `user/screenshots.md` | `guides/organise/screenshot.md`, `reference/screenshots.md` | Version marks |
| `user/terminal.md` | `guides/terminal/`, `reference/commands.md` | "Node.js 22 or newer" (it is 22.18) |
| `user/apps/*` | `apps/*`; window details in each app's guide | Outline TODOs |
| `user/messages-*.md` | `reference/messages/` | |
| `concepts/hubs.md` | `concepts/hubs.md`, `guides/hubs/` | |
| `reference/interface.md` | same page | Old names of the two "other app" settings |
| `reference/formats.md` | `reference/formats.md`, `reference/settings.md` | |
| `technical/*` | `develop/*` | TODO, Unconfirmed and Screenshot notes; "from 0.x", issue numbers and release history, mostly in `packages.md`, `stations.md`, `toolkits.md`. Diff `docs/technical/` against `docs/develop/` to check nothing current went with them |

## 2. Page checks

- [ ] `index.md`: the list of categories and the free/open-source sentence (CHARTER.md)
- [ ] `getting-started.md`: Install key and Active sessions labels (apps/launcher/src/Apps.tsx); F5, Ctrl N, the Workspace panel (Julix)
- [ ] `tutorials/index.md`: every page of the category is listed
- [ ] `tutorials/hub-with-history.md`: how soon a version is saved after an edit (not checked in code)
- [ ] `tutorials/own-package.md`: module name MySteps and whether step is exported without qualification (not run)
- [ ] `workflows/index.md`: every page of the category is listed
- [ ] `workflows/model-to-flow.md`: Articula export labels (Articula docs/1.0.0 and its export dialog)
- [ ] `workflows/controller-in-julix.md`: TOML K row format (articula src/transfer/Transfer.tsx); the function the .jl file defines is not named on the page
- [ ] `workflows/keep-the-trail.md`: what a note embeds and runs (Malachite docs/1.0.0)
- [ ] `guides/index.md`: every page of the category is listed
- [ ] `guides/install/index.md`: every page of the category is listed
- [ ] `guides/install/linux.md`: package names and commands (CMakeLists.txt CPack; old user/install.md); NodeSource lines
- [ ] `guides/install/macos.md`: the two xattr blocks (old install.md); paperboat runtime machine init (src/cli/commands.toml)
- [ ] `guides/install/check-a-download.md`: gh attestation command (.github/workflows/package.yml)
- [ ] `guides/install/add-an-app.md`: card keys and states (Apps.tsx)
- [ ] `guides/install/update.md`: restart dialog keys, automatic updates (Updates.tsx, update.ts)
- [ ] `guides/install/channel.md`: Settings > Launcher > Update channel (launcher settings); paperboat channel
- [ ] `guides/install/uninstall.md`: package removal removes every user's apps (cmake/rpm-cli-preun.sh); no Mac uninstall is documented
- [ ] `guides/launcher/index.md`: every page of the category is listed
- [ ] `guides/launcher/manage-apps.md`: labels and steps against the app (not run in a window)
- [ ] `guides/launcher/sessions.md`: labels and steps against the app (not run in a window)
- [ ] `guides/launcher/runtimes.md`: labels and steps against the app (not run in a window)
- [ ] `guides/launcher/stations.md`: labels and steps against the app (not run in a window)
- [ ] `guides/launcher/console.md`: labels and steps against the app (not run in a window)
- [ ] `guides/hubs/index.md`: every page of the category is listed
- [ ] `guides/hubs/create.md`: labels and steps against the app (not run in a window)
- [ ] `guides/hubs/open.md`: labels and steps against the app (not run in a window)
- [ ] `guides/hubs/history.md`: labels and steps against the app (not run in a window)
- [ ] `guides/hubs/settings.md`: labels and steps against the app (not run in a window)
- [ ] `guides/hubs/organise.md`: labels and steps against the app (not run in a window)
- [ ] `guides/hubs/share.md`: port 30470, --run-code, developer code (apps/share); that reaching it through a tunnel works was NOT checked
- [ ] `guides/hubs/connect-remote.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/index.md`: every page of the category is listed
- [ ] `guides/packages/runtime-package.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/install.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/from-git-or-disk.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/update-remove.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/examples.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/make.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/index-add.md`: labels and steps against the app (not run in a window)
- [ ] `guides/packages/repair.md`: labels and steps against the app (not run in a window)
- [ ] `guides/organise/index.md`: every page of the category is listed
- [ ] `guides/organise/open-work.md`: labels and steps against the app (not run in a window)
- [ ] `guides/organise/files.md`: labels and steps against the app (not run in a window)
- [ ] `guides/organise/trash.md`: labels and steps against the app (not run in a window)
- [ ] `guides/organise/switch-app.md`: labels and steps against the app (not run in a window)
- [ ] `guides/organise/screenshot.md`: capture choices and tool keys (old screenshots.md; screenshot commands have no key at 8ba41be)
- [ ] `guides/terminal/index.md`: every page of the category is listed
- [ ] `guides/terminal/command-line.md`: labels and steps against the app (not run in a window)
- [ ] `guides/terminal/terminal-ui.md`: the Packages view keys (old terminal.md; apps/cli)
- [ ] `guides/terminal/check-results.md`: labels and steps against the app (not run in a window)
- [ ] `guides/terminal/build-module.md`: labels and steps against the app (not run in a window)
- [ ] `concepts/index.md`: every page of the category is listed
- [ ] `concepts/platform.md`: read for wording; facts repeat the reference pages
- [ ] `concepts/hubs.md`: read for wording; facts repeat the reference pages
- [ ] `concepts/packages.md`: read for wording; facts repeat the reference pages
- [ ] `concepts/channels.md`: the channel rule (src/cli/channel.hpp, apps/launcher/src/channel.ts)
- [ ] `concepts/runtimes.md`: runtime versions and limits (runtimes/*/runtime.toml)
- [ ] `concepts/sessions.md`: ports 30500-30599 and what stopping ends (src/cli/main.cpp, apps.toml)
- [ ] `concepts/results.md`: read for wording; facts repeat the reference pages
- [ ] `reference/index.md`: every page of the category is listed
- [ ] `reference/interface.md`: menus, Start, Files keys, Trash, Switch app, preview (paperboat-ui at 8ba41be, the pin of the apps)
- [ ] `reference/launcher.md`: every label against apps/launcher/src (App, Apps, Stations, Packages, Runtimes, Hubs, Console, Updates .tsx); help ids in front matter
- [ ] `reference/shortcuts.md`: shared keys (design repo shortcuts.toml; paperboat-ui commands); Launcher table generated from export/launcher/keys.json
- [ ] `reference/settings.md`: keys, values, defaults (paperboat-ui settings/settingsSchema.ts at 8ba41be)
- [ ] `reference/commands.md`: made once from src/cli/commands.toml by a throwaway script (no generator exists in the repo); compare when commands change
- [ ] `reference/packages.md`: lock, index and app-reload lines (old user/tasks.md; not re-checked in code)
- [ ] `reference/screenshots.md`: old user/screenshots.md, commands against paperboat-ui; the dialogs were not opened
- [ ] `reference/formats.md`: hub.toml keys (src/cli/hub.cpp); settings.json, recent.json
- [ ] `reference/messages/index.md`: every page of the category is listed
- [ ] `reference/messages/cli.md`: generated block from export/paperboat/messages.json
- [ ] `reference/messages/launcher.md`: generated block from export/launcher/messages.json
- [ ] `reference/requirements.md`: glibc and distribution minimums (old install.md), Node 22.18 (src/cli/main.cpp kHostTools)
- [ ] `apps/index.md`: every page of the category is listed
- [ ] `apps/simplicial.md`: one-line description and the link to the app's guide
- [ ] `apps/malachite.md`: one-line description and the link to the app's guide
- [ ] `apps/julix.md`: one-line description and the link to the app's guide
- [ ] `apps/articula.md`: one-line description and the link to the app's guide
- [ ] `with-other-apps.md`: read for wording; facts repeat the reference pages
- [ ] `troubleshooting.md`: read for wording; facts repeat the reference pages
- [ ] `release-notes.md`: read for wording; facts repeat the reference pages
- [ ] `develop/index.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/architecture.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/writing-an-app.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/packages.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/toolkits.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/stations.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/modelica.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/config.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/api.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/results.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/examples.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/building.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name
- [ ] `develop/writing-docs.md`: moved from technical/; old version history removed, short pages rewritten: check against the code they name

## 3. Not confirmed, and questions

- Does a tunnel or proxy work in front of `paperboat share` (it listens on 127.0.0.1 only)? `guides/hubs/share.md` says to use your own tunnel.
- Is there a supported way to uninstall on a Mac? None is documented.
- Is Cancel for a running Articula simulation on a Mac still not working (paperboat#1)? Left to Articula's guide.
- From issue #580, not written here because they belong to the other apps' guides: the run pass on slots, `NumericBlock::state_into` / `set_state_from` and `Model::set_x_from` (Simplicial), vectors in Julix, Articula's editor settings, Malachite's screenshot link, views and "When Malachite stops".
- Docker Desktop on a Mac is stated as untested.
- The website's manual address: old pages were `user/...`; do you want redirects?

## 4. Screenshot placeholders (16)

- `paperboat-getting-started-apps` (getting-started.md): the whole Launcher window on the Apps page, with the rail, the bar and the app cards.
- `paperboat-getting-started-julix` (getting-started.md): the Julix window after the run.
- `paperboat-install-update-restart` (guides/install/update.md): the Restart for Paperboat dialog.
- `paperboat-hubs-history` (guides/hubs/history.md): the Hubs window on the History tab of a local hub.
- `paperboat-hubs-share-terminal` (guides/hubs/share.md): a terminal after paperboat share, then the sign-in page in a browser.
- `paperboat-packages-available` (guides/packages/install.md): the Packages page on Available with one package chosen.
- `paperboat-packages-make-dialog` (guides/packages/make.md): the Make a package dialog.
- `paperboat-organise-trash-dialog` (guides/organise/trash.md): the Trash dialog of an app in a folder.
- `paperboat-organise-file-preview` (guides/organise/switch-app.md): the preview of another app's file over Julix.
- `paperboat-organise-annotate-window` (guides/organise/screenshot.md): the annotate window over a dimmed app.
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

- The meaning of `paperboat.msg.no-backend` in `src/cli/messages.toml` still has the old OpenModelica-on-a-Mac wording (#580, after #680).

### Reader

- No reader problem seen in the export; the pages were not looked at in a browser.

### Links to other apps

All `pb:` links resolve to a file in the other apps' `docs/1.0.0` worktrees as of this run. Those branches were still being written: check them again after all five are merged.

### Features not on main

No open-PR feature is documented. None of these open pull requests has a milestone, so which are meant for 1.0.0 is not known. They would change pages:

- #768, #769, #774, #783: removing hubs' packages and adding held app packages (`guides/packages/`, `reference/launcher.md`)
- #802: what the Isolation card says (`reference/launcher.md`, `concepts/runtimes.md`)
- #803: undo an edit of a results file (`concepts/results.md`)
- #800, #799: `paperboat share --run-code` with Simplicial's server, and which files `module build` takes
- #736: app action metadata in the command registry (`reference/commands.md`)
