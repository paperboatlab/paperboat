# Results files

A `.pbr` file holds the results of one run: its signals, events, parameters and log, and what made it. It is a zip of plain text whose parts read the same when unzipped in a folder.

## Why it works this way

A run can be kept, compared and read by an app or a script long after it ran. Each part has a hash, so a changed file is noticed.

## What it means in practice

- A results file opens in the app that wrote it. A click on it in another app offers **Open in** that app.
- `paperboat pbr inspect` and `check` tell what a file holds and whether it is intact.
- Python sessions read and write it with `paperboat.results`, with nothing to install.

## See also

- [Check a results file](../guides/terminal/check-results.md)
- [Results in Python and C++](../develop/results.md)
