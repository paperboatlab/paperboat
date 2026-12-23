# Review of the 1.0.0 documentation (Paperboat)

Branch `docs/1.0.0`. Checked with Malachite 0.14.0: `malachite hub site docs <out> --check` gives 0 errors and 30 warnings, all of them `pb:` links that need `--guides`. Help ids: 394 resolved before, 394 after, none lost its section. `npm run docs:export -w @paperboat/launcher -- --check` passes. Pages: 33 before, 92 after. Nothing was run in a window: labels come from the code.

## 1. What changed, page by page

New:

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
- Python figures: is a matplotlib or plotly figure still not shown in a Python cell? Not said on any page now.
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
