# Writing the docs

How these manuals and every app's are written and published, for whoever fills them in. Read from paperboatlab.github.io's `build.py` and Malachite reader's export (`malachite hub site`, Malachite 0.7.0).

## How they are published

- Every repository's `docs/` is a Malachite hub (it has `.paperboat/`), read in Malachite reader: a folder of Markdown notes with an `index.md`. This repository's is `/docs/paperboat/`, each app's `/docs/<name>/`: `next/` is `main`, and each release from the first with a hub has its own folder. Releases from before stay as their Sphinx builds (`/paperboat/`, `/apps/<name>/`).
- paperboatlab.github.io's `build.py` exports them with `malachite hub site --check`, at the Malachite release it pins, nightly and on a `docs` dispatch.
- `--check` is the docs' warnings-as-errors: a link or a toctree line to nothing, a heading a link or a help id names that isn't there. CI's `docs` job runs it on every pull request, then `scripts/docs-offline.ts`: the export the Launcher and the CLI open on F1 reads with no connection, and every help id of `docs/export/*/help-ids.json` has its page.
- Each folder's `index.md` lists its pages in a `toctree` block, one `[[page]]` a line. A link to another page is a Markdown link to its note, with the heading's id (`[Updating](install.md#updating)`); a link into an app's docs is a `pb:` link (`[Run code](pb:julix/guides/run-code)`).
- A page's front matter `help:` lists the help ids it documents, `id#heading` for a section. A `reference messages export/<program>/messages.json` block draws a program's messages, each a section whose heading's id is its help id.
- Keys are ``{kbd}`Ctrl K` ``, menu and Settings paths ``{menu}`File > Settings…` ``.
- The specs read on GitHub (`docs/*.md`, `docs/pbr/`) are left out of the hub: `ignore` in `docs/.paperboat/hub.toml`.

## Fixing the docs after a release

The site's default docs come from the `release` branch: the latest release tag, plus docs fixes for it. A fix for the released version is a pull request against `release`, and lands on `main` too. Docs for what is on `main` but not released stay on `main`, and no code goes on `release`. At each release, `release` moves to the new tag. The routine is in paperboatlab.github.io's [Release branches](https://github.com/paperboatlab/paperboatlab.github.io#release-branches-docs-fixes-after-a-release).

## Placeholders and screenshots

- A page not written yet: a `> [!note]` callout, `Not written yet: …` or `TODO: …`.
- A fact not yet confirmed from the code: `> [!note]` with `Unconfirmed: …`.
- A screenshot to take: `> [!note]` with `Screenshot needed: <app>-<what>-light.webp` (and `-dark`): WebP, as the site's app pages use. Put the pair in `docs/shots/` and embed the `-light` one; the reader shows its `-dark` twin in the dark theme (a picture without its twin, or one in `shots/` no page shows, fails the check).

> [!note]
> Unconfirmed: the window size for screenshots (the site's app pages use 1440x900).

## Build it locally

```sh
malachite hub site docs out --check   # Malachite 0.7.0's command line (`paperboat hub site` with Malachite installed)
node scripts/docs-offline.ts out      # CHROME=<a Chrome> when it isn't where Linux keeps it
```
