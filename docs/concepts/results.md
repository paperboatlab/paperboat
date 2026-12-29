# Results files

A results file keeps one run: its signals, and everything needed to understand them later. Its name ends in `.pbr`. Simplicial and Julix write one when you save a run, and each can read what the other wrote.

## What is in it

A CSV file has the numbers, and nothing else. A month later you no longer know which gains gave that curve. A results file has the answer inside:

| Part | What it holds |
| --- | --- |
| Tables | The signals, with their times, names and units |
| Parameters | The value of every parameter in that run |
| Events | What happened at one moment, such as a switch |
| Log | The messages of the run |
| Sources | Copies of the flow, the model or the script |

It is a zip archive of plain text. Rename a copy to end in `.zip`, open it, and you can read every part with an editor, in ten years too, without Paperboat.

## Passwords stay out

A results file is made to be passed on, and a password has no place in it. When Simplicial or a Python script writes the file, `[removed]` takes the place of everything that looks like a password, a key or a token. That goes for every part of it: the parameters, the events, the log, and a signal that is text. A flow or a script with a secret in it isn't copied: the file only names it, with its checksum. The last line of the log says how many secrets were removed.

A secret is recognised by its form, such as that of a GitHub token, or by the name beside it, such as `password` or `api_key`. Two things get through:

- A password that stands inside a message or another text, without its name, can stay there. One of letters only, of digits only, or with fewer than 8 characters always does.
- A file from a Julia script has whatever the script put into it.

So look into a file before you send it to somebody.

## Is it still true?

The file remembers the checksum of the flow it came from. So Paperboat can tell whether the flow on your disk is still the same:

```text
$ paperboat pbr inspect runs/speed.pbr
runs/speed.pbr: Paperboat results (results 1.0, container 1.0), complete, …
created: 2026-12-24T20:58:52Z by simplicial …
source: speed.psf (current)
```

Change a gain in `speed.psf`, and the last line says *stale*. The results are as good as before. They belong to the flow as it was then.

## Has somebody changed it?

Every part has a checksum too, so a damaged file is noticed when it is read. A change on purpose, such as a title or a scaled signal, leaves a mark in the file that says who did it, when and with which app. It can be undone, because the file keeps what was there before.

The mark goes with the file. Whoever gets it sees the user name of the person and the name of the computer. For somebody who changed the file in a [[guides/hubs/share|shared hub]], these are the name they gave at sign-in and the computer that shares the hub.

## Which app opens it

The one that wrote it. In another app, a click shows what the file is, with a key that leads there. Malachite [draws its plots](pb:malachite/guides/see-results/show-a-results-file) too: a click shows them in a tab, and `![[runs/speed.pbr]]` puts one into a note. Scripts read it with `load_results` in Julia and `paperboat.results` in Python.

## See also

- **Topics:** [[guides/terminal/check-results|Work with results files]], [Save results in Julix](pb:julix/guides/share/save-results)
- **Reference:** [[reference/formats#pbr|File formats]]
- **For developers:** [[develop/results|Results in Python and C++]]
