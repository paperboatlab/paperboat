# Repair packages

Paperboat writes down every package it installs, with all its parts. If a part is taken out in its app or its folder is deleted by hand, the notes and the truth drift apart: a block is missing in Simplicial, or an example isn't in the Launcher any more. **Doctor** compares the two and puts them right.

![The Developer tab: Doctor lists one problem, with the keys Check again and Repair.](../../shots/paperboat-repair-doctor-light.webp)

*Each problem names the package and what the repair will do.*

## Check and repair

1. Open **Packages** in the Launcher, then the tab **Developer**.
2. Read the list under **Doctor**. A line names the package, what is wrong with it and the command that repairs it.
3. Press **Repair**. **Check again** then finds nothing more.

In a terminal:

```text
$ paperboat package doctor
✗ toolkit optimization came with package optimization but is not installed
    paperboat package doctor --fix puts it back
$ paperboat package doctor --fix
…
put back toolkit optimization of package optimization → Simplicial toolkits
$ paperboat package doctor
Nothing to fix: every app package is where its record says.
```

Doctor installs what is missing and corrects its notes. It never deletes a part. Where that would be needed, it tells you to remove the package and to install it again.

## What Doctor looks at

Doctor asks your apps what they have, and looks into Paperboat's own folders. So it notices

- a toolkit, a library of subsystems, a template, an example, a runtime or an app that is gone, or that is there and not in the notes,
- a toolkit that was built for another version of its app,
- a package that comes with an app, when the app needs another version of it,
- an install or an update that was cut short.

It doesn't look at the packages inside a language. If somebody deleted a Julia or Python package by hand, Doctor finds nothing. Remove the Paperboat package that brought it, and install that again.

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
| A toolkit is still on the list after **Repair** | Its blocks are built on your computer, and that failed. The line says why; most often [[guides/packages/install#install-blocks-for-simplicial\|CMake or a compiler is missing]] |
| Doctor finds nothing, but a package doesn't load | A session that was open before keeps its old state. Restart it in the app |

## See also

- **Topics:** [[guides/packages/update-remove|Update and remove packages]], [[troubleshooting|Troubleshooting]]
- **Reference:** [[reference/launcher#packages|The Packages page]]
