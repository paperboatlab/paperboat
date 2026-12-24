# Journeys

Small, user-shaped walks through the **release builds**, as a user installs them: no beta is published until they
pass. paperboat's package workflow (at its own commit) and each app's release workflow (at a pin) call
[`journeys.yml`](../.github/workflows/journeys.yml) with the release's own files before they upload it; it also runs
nightly against the newest betas, and on demand with versions. A fork's `v*` tag runs paperboat's whole release gate,
journeys included, and publishes nothing: that is how a change to the gate is tried.

The examples they open (`hubs/my-hub`, `julix/03-julixplot`,
`modelica/01-decay`) come from paperboat-examples until each group is in its app's package: CI checks it out at a pin
(`EXAMPLES` in the workflow), and a local run reads a checkout beside this one (`../../paperboat-examples` from here) or
`JOURNEYS_EXAMPLES`.

| Project | Journeys |
| --- | --- |
| every app | no file: the Start page (Simplicial: the station picker, with Open .pst); Ctrl K › Open example: in a Paperboat window, read-only, an edit refused, Copy gives a folder of your own; Settings: every dropdown has a chevron and opens a menu |
| `julix`, `malachite`, `articula` | Settings › Editor › Keys › Vim: the mode line one row and over no code (a note in Live: at its pane's foot, the end scrolls clear; in one mode, its source from Ctrl K › Edit source), insert mode, `:w` saves; Edit › Editor keys |
| `julix` | a folder's Julia session ready shortly after it opens, the first figure; the Board (from 0.4.3, julix#224): a pendulum run, θ and Figure 1 dragged out of the Workspace panel to a Board (the Board shows as the pointer leaves the panel, the cells light up, back to the script with a note), the figure split into its two plots (and Undo), θ pinned, the script run again (the plots follow it, the pinned θ keeps its run), a card resized and another removed, a figure's card clicked off (the Figure pane next to the script closes), Save board as… writes a `.pbr`; Alt B opens the Board |
| `malachite` | a Python cell runs; a Julia cell runs and a JulixPlot figure renders (skipped on CI runners: malachite#93); a note's table: a cell typed in its grid (Live's, or the note's in one mode, malachite#141), and its diagram: Edit, a box drawn, Done, both still there after a reload (malachite#64, #45) |
| `articula` | Check a model, Export station makes a .pst |
| every app, My Hub | the beginner tutorial's hub (`hubs/my-hub`) opens read-only, and its step for the app works: Malachite's Important/All files, a Python run card cached, Copy then a table cell, a missing note created and a diagram box; the Julia cards and the JulixPlot figure (skipped on CI runners: malachite#93); a note's embeds: `watering.psf` and its frame `#Each pot` drawn, the `.mo` card, a note's `#The answer` section, the CSV's plot (malachite#105, #106); Julix runs `knobs.jl`; Simplicial runs the Step flow `watering.psf` on the scratchpad; Articula checks and simulates `ToneFilter.mo` |
| `together` | k = 2.5 in Julix shows in Simplicial with no station (Variables › From Julix); a flow opened on a station lists k in its variable dropdown, a mouse click binds it, a run uses it; My Hub's `knobs.jl` shows `drive` and `tone_hz`; a `.md` clicked in Julix turns the window into Malachite at the note (morph mode, paperboat-ui#116), and with Open other apps' files: New window it opens a second window; a `.psf` clicked in Julix morphs into Simplicial, its well's Files key opens the hub tree, Alt Left goes back to Julix and Alt A (Switch app…) to Simplicial again (paperboat-ui#129); a step test recorded in Simplicial with To series and played back in Julix with `simulate(…; data)` gives the same bits (julix#265) |
| `launcher` | the toolkits on Packages, Available (the Toolkits page before paperboat 0.3.0); Check for updates, and Update now runs the installer (a stand-in for pkexec that runs paperboat#140's root script with a recording dnf) |

Malachite's journeys take its note either way, one mode (Blocks, malachite#141) or Read, Live and Edit up to 0.1.7
(`lib.ts` `oneMode`, `noteSource`, `readView`), so a release of either passes them, whatever order the pins move in. So do
its Files filter, a key in the panel's head up to 0.7.1 and a checkbox in its ⋯ menu from 0.7.2, where every file shows at
first (`importantFilesOnly`), and the My Hub step, which checks both states.

A journey that fails because of a known bug is marked `knownBug(issue, why, {app: lastVersionWithTheBug})`, just
before the step that shows it: on those builds it must fail there, and any newer build must pass. A release that
carries the fix is never held back by the mark, and the nightly run against older betas stays green.

## Run

Needs Node 22, `rpm2cpio`, podman, an X display (`xvfb-run`) and a paperboat-examples checkout (above). From this folder:

```sh
git clone https://github.com/paperboatlab/paperboat-examples ../../paperboat-examples   # or JOURNEYS_EXAMPLES=<checkout>
npm ci
./fetch.sh .run/dist                       # the newest releases; or julix=0.1.0-beta.13 paperboat=0.2.0-beta.12 …
xvfb-run -a npx playwright test --project julix
```

Simplicial's stations and Julix's sharing meet in `/tmp/paperboat-runtime` and on ports 51301–51312 for every
Paperboat on the machine (the apps fix that path). Where another Paperboat runs Simplicial, the `simplicial` and
`together` journeys fail, saying so, rather than reach into it; `JOURNEYS_SKIP=simplicial,together` leaves them out
of a local run (never in CI, where nothing else runs). A skip is never decided by what else runs.

`setup.ts` installs everything into a run folder of its own (`~/.cache/paperboat-journeys`, `JOURNEYS_ROOT`): the
rpms' files (no scriptlets), each app with `paperboat app install` from its tarball through a GitHub of files, an
empty `PAPERBOAT_HOME`, a fresh paperboatd on its own socket (`PAPERBOAT_RUNTIME_DIR`), podman with a store (images
and containers), run root and `XDG_RUNTIME_DIR` of the run's own, gone with it (the pinned images are pulled each run). `lib.ts` refuses to run when any of these is the user's own.
Each project starts as a new user (no recents, hubs, app settings or page storage). The run ends what it started and
nothing else: its paperboatd by its own socket, its containers, the processes whose command line names its folder,
and their station files in `/tmp/paperboat-runtime`. A desktop's own Paperboat, daemon and containers are never touched.

A run only ever deletes folders a run made: `JOURNEYS_ROOT`, its runtime dir and `JOURNEYS_DEPS` get a
`.paperboat-journeys` marker when a run creates them (`owned.ts`). An existing folder without it is refused, and so is
any folder that is, holds or sits inside your home's own (`~/.local/share/paperboat`, `~/.config`, `/run/user/UID`…).
`owned.test.ts` tries those and checks that nothing changes (`node --test --experimental-strip-types owned.test.ts`).
`JOURNEYS_REUSE=1` (writing a journey) skips setup and teardown: the last run's paperboatd, stations and podman's
pause process stay until the next full run ends them.

Each journey leaves a screenshot in `shots/` and in the HTML report (`report/`); one that fails also leaves what each
window's bell says, in the report and the log. The only network is the release
downloads, the runtimes' images (pinned by digest in each `runtime.toml`) and, on a first run, the Julia packages
the JulixPlot example's Manifest pins; the package folders are kept between local runs (`JOURNEYS_DEPS`); CI runs cold, as a release does.
