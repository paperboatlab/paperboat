# Work with results files

A `.pbr` file holds the results of a run. Use this to see what is in one and whether it is intact.

## Steps

1. Run `paperboat pbr inspect <file.pbr>` to see its kind, state, source, parts and edit marks.
2. Run `paperboat pbr check <file.pbr>` to check its paths, every hash and its tables.

## What you see when it worked

`check` reports no problem.

## Variations

- `paperboat pbr kinds` lists the kinds Paperboat knows.
- Open a `.pbr` file in the app that wrote it: `paperboat-launcher <file.pbr>` (Linux).

## If it doesn't work

A failed check names the part. Make the file again from its source.

## See also

- [Results files](../../concepts/results.md)
