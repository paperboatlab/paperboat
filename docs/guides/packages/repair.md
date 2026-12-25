# Repair packages

Paperboat writes down every package it installs. If something is deleted by hand or taken out in its app, the notes and the truth drift apart: a block is missing in Simplicial, or `using` can't find a package that is listed as installed. **Doctor** compares the two and puts them right.

> [!note] Picture: paperboat-repair-doctor
> **Shows:** the Developer tab with something to repair.
> **State:** the package `lab-tools` installed, and its Julia package then removed from the disk by hand, so that Doctor lists one problem; the tab Developer.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Developer tab: Doctor lists one problem, with the keys Check again and Repair.
> **Caption:** Each problem names the package and what the repair will do.

## Check and repair

1. Open **Packages** in the Launcher, then the tab **Developer**.
2. Read the list under **Doctor**. A line names the package, what is wrong with it and the command that repairs it.
3. Press **Repair**. **Check again** then finds nothing more.

In a terminal:

```text
$ paperboat package doctor
✗ julixplot 0.2.4 comes with Julix, but 0.2.3 is installed
    paperboat package doctor --fix installs it
$ paperboat package doctor --fix
…
installed what comes with Julix (julixplot 0.2.4)
$ paperboat package doctor
Nothing to fix: every app package is where its record says.
```

Doctor installs what is missing and corrects its notes. It never deletes a part. Where that would be needed, it tells you to remove the package and to install it again.

## After an install that was cut short

If the computer goes off or you close the terminal while a package is installed, nothing stays half installed. The next command that changes packages first takes out what was in, and says so. Then install the package again.

```text
$ paperboat package list
paperboat: an install of optimization 0.3.0 was cut short: the next command that changes …
PACKAGE    VERSION  APP PACKAGES  FROM
…
$ paperboat package doctor --fix
…
an install of optimization 0.3.0 was cut short: what it had put in is taken out again
```

## Read the rest of the tab

**Loose app packages** lists what you installed alone, without a Paperboat package around it: a Julia package you added on the **Runtimes** page, for example. **Kinds** lists what your apps can take: toolkits, Julia packages, templates and so on.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| A toolkit is still on the list after **Repair** | Its blocks are built on your computer, and that failed. The line says why; most often [[guides/packages/install#install-blocks-for-simplicial\|CMake or a compiler is missing]]. A toolkit that needed neither when you installed it, such as `optimization`, comes back if you remove its package and install it again |
| Doctor finds nothing, but a package doesn't load | A session that was open before keeps its old state. Restart it in the app |

## See also

- **Topics:** [[guides/packages/update-remove|Update and remove packages]], [[troubleshooting|Troubleshooting]]
- **Reference:** [[reference/launcher#packages|The Packages page]]
