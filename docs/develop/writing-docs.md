# Writing docs

How the docs of the platform and every app are written and published.

## The hub

Every repository's `docs/` is a Malachite hub (it has `.paperboat/`): Markdown notes with an `index.md`. The website builds it with `malachite hub site --check`, at the Malachite release it pins; this repository's is at `/docs/paperboat/`, each app's at `/docs/<name>/`. `next/` is `main`, and each release has its own folder.

- Each folder's `index.md` lists its pages in a `toctree` block, one `[[page]]` a line.
- A link to another page is a Markdown link, with a heading's id if needed: `[Updating](../guides/install/update.md)`. A link to an app's docs is a `pb:` link, `pb:julix/getting-started`.
- A page's front matter `help:` lists the help ids it answers, as `id` or `id#heading`. F1 and **Learn more** open them.
- A `reference messages export/<program>/messages.json` block draws a program's messages; `reference keys` and `reference settings` draw theirs. The files under `export/` are made by `npm run docs:export`, never by hand.
- Keys are ``{kbd}`Ctrl K` ``; menu and settings paths ``{menu}`File > Settings…` ``.
- The specifications read on GitHub are left out by `ignore` in `docs/.paperboat/hub.toml`.

## Screenshots

A screenshot is a pair in `docs/shots/`, `<name>-light.webp` and `<name>-dark.webp`. Embed the light one: the reader shows its dark twin in the dark theme. The check fails on a picture without its twin and on one in `shots/` that no page shows. A screenshot still to take is a `> [!note] Screenshot placeholder:` callout that says what it shows.

## Check it

```sh
malachite hub site docs out --check
node scripts/docs-offline.ts out
npm run docs:export -w @paperboat/launcher -- --check
```

`--check` fails on a link or a toctree line to nothing and on a heading that a link or a help id names and that is not there. CI's `docs` job runs it on every pull request, then `scripts/docs-offline.ts`, which checks that the export reads with no connection and that every help id of `docs/export/*/help-ids.json` has its page.

## Fixing the docs of a release

The website's default docs come from the `release` branch: the latest release tag plus docs fixes. A fix for a released version is a pull request against `release`, and lands on `main` too.

## See also

- [Building from source](building.md)
