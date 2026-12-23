# The platform

Paperboat is what the apps run on. It has four parts you meet: the **Launcher**, a window that installs and opens the apps; the **`paperboat` command**, which does the same from a terminal; **`paperboatd`**, a small daemon that starts and ends runtimes; and the **runtimes**, Julia, Python and OpenModelica, which run your code.

## Why it works this way

Every app needs the same things: files, settings, packages and code that runs. Paperboat does them once, so the apps behave the same and share what you set. The Launcher's commands are the command line's words, so both do exactly the same.

## What it means in practice

A setting changed in one app applies in all. A package added once is there in every folder. An app is small: it brings its own interface, and Paperboat brings the rest.

## See also

- [Runtimes and containers](runtimes.md)
- [Architecture](../develop/architecture.md)
