# Write docs

This guide is a folder of notes in the repository, `docs/`, and every app has one too. You can correct a page with any editor, see it as it will be on the website, and propose the change on GitHub. This page shows how, and what the pages are made of.

## Correct a page

1. Find the file. The end of a page's address is its place in `docs`: the page `guides/hubs/share.html` is made from `docs/guides/hubs/share.md`.
2. Change the text. `docs` is a [[concepts/hubs|hub]], so you can open it in Malachite and see the page while you write.
3. Make the website from it and let Paperboat check it. You need Malachite for that:

   ```text
   $ paperboat hub site docs out --check
   …
   exported Paperboat docs: 104 pages to ~/paperboat/out
   the check: 0 errors, 86 warnings
   ```

4. Start a small web server for it, then open `http://localhost:8000` in a browser and read your page. {kbd}`Ctrl C` ends the server:

   ```sh
   python3 -m http.server --directory out 8000
   ```

   A double click on `out/index.html` shows the pages too, but plainer and without the search.

5. Send a pull request against `main`.

The warnings are about links to other guides, whose addresses only the website knows. An error names the page and what it found there:

```text
error: reference/commands/hubs.md: guides/hubs/shared: a link to no file of the hub
error: reference/commands/hubs.md: reference/formats.md#hub-tomll: reference/formats.md has no …
error: guides/hubs/index.md:43: [[guides/hubs/shared]]: no such note
```

## What to write how

| To get | Write |
| --- | --- |
| A link to a page or a heading | `[[guides/hubs/share\|Share a hub]]`, `[[reference/formats#pbr\|File formats]]` |
| A link to an app's guide | `[Getting started with Julix](pb:julix/getting-started)` |
| Keys, and a way through a menu | `` {kbd}`Ctrl K` ``, `` {menu}`File > Settings…` `` |
| A plot, a flow | `![[step.csv]]`, `![[speed.psf]]`, with the file beside the page |
| A drawing | `![[diagrams/hubs-1.diagram.svg]]` |
| A formula | `$\tau = J R / k^2$` |

The rest is Markdown, as in every note of Malachite.

**A new page** needs two lines in its folder's `index.md`, or nobody finds it. One goes into a `toctree` block, which gives the page its place in the contents. The word `hidden` keeps the block itself off the page. The other goes into the list below the block, and says what the page is good for:

````markdown
```toctree hidden
[[guides/hubs/create]]
[[guides/hubs/share]]
```

- [[guides/hubs/create|Make a hub]]: start with an empty one, or turn a folder you have into one
- [[guides/hubs/share|Share a hub]]: let other people work in it from their browser
````

The start page, `getting-started.md`, lists the folders and the pages of `reference`. Its blocks are not hidden: they are the contents you see there.

**Help in the apps.** {kbd}`F1` and **Learn more** open the page that names the id of the dialog or the message. The names stand at the top of the page, each with the heading to jump to:

```yaml
---
help: ["launcher.page.apps#apps", "launcher.page.stations#stations"]
---
```

**Lists that come from the code.** Messages, shortcuts and settings are written once, in the code of the app. This command puts them into `docs/export`, and a block in a page draws them:

```sh
npm run docs:export -w @paperboat/launcher
```

````markdown
```reference messages export/launcher/messages.json
```
````

Don't change a file in `docs/export` by hand. Change the text in the code and run the command again.

## Add a picture

A picture is a pair of files in `docs/shots`, one for the light theme and one for the dark: `hub-dialog-light.webp` and `hub-dialog-dark.webp`. [[guides/organise/screenshot|The screenshot tool]] takes both at once. Put only the light one into the page, and the reader changes it with the theme:

```markdown
![[shots/hub-dialog-light.webp]]
```

The pictures of this guide have two pixels for each one of the window, so that their text is sharp, and the reader draws them at half their size. `shots_scale = 2` in `docs/.paperboat/reader.toml` tells it to. The screenshot tool saves one pixel for each, so a picture from it shows half as large as the window was. A click on it enlarges it.

The check finds a picture whose other half is missing, and one that no page shows.

## Run all the checks

A pull request runs these three:

| Command | What it finds |
| --- | --- |
| `paperboat hub site docs out --check` | Links, headings and help ids that lead nowhere |
| `node scripts/docs-offline.ts out` | Pages that can't be read without a network |
| `npm run docs:export -w @paperboat/launcher -- --check` | Lists that no longer match the code |

The second one opens the guide in Chrome with the network cut off. It finds a page that loads something from another website, and a help id that doesn't lead to its heading. If your Chrome or Chromium isn't found, name it in `CHROME`.

## Correct the guide of a release

The website opens with the guide of the latest release, which comes from the branch `release`. A mistake in there is corrected with a pull request against `release`, and another one against `main`, so that the next release has it too. What is only on `main` stays there until it is released.

The specifications in `docs`, such as `control.md` and the folder `pbr`, are read on GitHub. `docs/.paperboat/hub.toml` leaves them out of the guide.

## See also

- **Topics:** [Write notes](pb:malachite/guides/write/index), [Export a hub as a website](pb:malachite/guides/share/export-a-site)
- **Concepts:** [[concepts/hubs|Hubs]]
- **Reference:** [Note syntax](pb:malachite/reference/note-syntax), [[reference/commands/hubs#hub-site|hub site]], [[reference/screenshots|Screenshots]]
- **For developers:** [[develop/building|Build from source]]
