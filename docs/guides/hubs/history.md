# Go back to an earlier version

Malachite records the files of a hub as versions while you work. When a note was better yesterday, or a file is gone, you can bring back that one file, a folder, or the whole hub.

## See the versions

1. Click the button in the middle of the Launcher's bar and choose the hub in the Hubs window.
2. Open the tab **History**. Each row says when the version was made, what changed and who made it, the newest on top.
3. To see one file or folder only, type its path into **Only this file or folder…**, for example `levels.md` or `data`.

The list shows the last 200 versions. In a terminal the same list looks like this:

```text
$ paperboat hub history "Tank study" levels.md
VERSION        WHEN               WHO   WHAT
e2c047d91a7f   2026-12-23 22:42   Mei   Edited
c67c4acaef68   2026-12-23 22:41   Mei   Added
```

## Bring a version back

Press **Restore…** on the version you want, then **Restore**. Only the file or folder you typed goes back. With an empty field it is the whole hub: every file of that version is as it was again, and deleted ones return. Files you made later stay where they are, and a note that is [sealed](pb:malachite/guides/organise/seal-a-note) stays as it is.

Nothing is lost by this. What you had before the restore stays in the history as a version of its own, so you can go forward again. The newest row has no **Restore…**, because it is what you have now.

```text
$ paperboat hub restore "Tank study" c67c4acaef68 levels.md
restored levels.md from c67c4acaef68; the version before is kept
$ paperboat hub history "Tank study" levels.md
VERSION        WHEN               WHO   WHAT
1736df4f0ff9   2026-12-23 22:42   Mei   Restored from 2026-12-23 22:41
e2c047d91a7f   2026-12-23 22:42   Mei   Edited
c67c4acaef68   2026-12-23 22:41   Mei   Added
```

In Malachite you find the versions of the note you are reading in the panel **Links**, under **Versions**. [Its guide](pb:malachite/guides/organise/restore-a-version) shows how to restore from there.

## Know when a version is made

While Malachite has the hub open, it records a version when you press {kbd}`Ctrl S` or change to another note, when the files have been still for two minutes, and when it closes the hub. What another app or program changed while Malachite was closed becomes one version the next time Malachite opens the hub. So save an important state with {kbd}`Ctrl S` in Malachite before you try something risky in another app.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *No versions yet* | Malachite hasn't had this hub open since it was made, or the program Git is missing, which stores the versions. On a Mac, `xcode-select --install` installs it |
| A file has no versions | It is [[guides/hubs/settings#leave-files-out-of-the-history\|left out of the history]], or it lies in a folder that is a Git repository of its own |
| You deleted the file a moment ago | [[guides/organise/trash\|The trash]] is quicker, and it also keeps files that no version holds yet |

## See also

- **Concepts:** [[concepts/hubs|Hubs]]
- **Examples:** [[tutorials/hub-with-history|Make a hub and go back in its history]]
- **Reference:** [[reference/launcher#hubs|The Hubs window]]
