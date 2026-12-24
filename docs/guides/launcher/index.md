# Use the Launcher

Open apps, and see and manage everything Paperboat runs on your computer.

The Launcher is Paperboat's own window, and its rail has five pages. **Apps** installs and opens the apps, and lists the sessions that are open: a session is one app running on one folder. **Runtimes** shows the Julia, Python and OpenModelica that do the computing. **Stations** lists the programs that Simplicial's diagrams run in. **Packages** has the toolkits, libraries and examples, which have [[guides/packages/index|pages of their own]]. **Console** takes any `paperboat` command.

You can close the Launcher while you work. The apps keep running without it, and it shows them again when you open it.

> [!note] Picture: paperboat-launcher-commands
> **Shows:** the search over the Launcher, with a few words typed.
> **State:** the four apps installed, nothing running; Ctrl K pressed and `install julia` typed, so that commands and a page are listed, each with the words that found it.
> **Crop:** the search dialog with a margin of the dimmed page around it.
> **Alt:** The Launcher's search, listing the commands and pages for "install julia".
> **Caption:** Ctrl K finds a page or a command by your own words. The sentence below the list says what the chosen one does.

## Topics

### Apps

```toctree
[[guides/launcher/manage-apps|Manage apps: open, update and remove them]]
[[guides/launcher/sessions]]
```

### Runtimes and stations

```toctree
[[guides/launcher/runtimes|Manage runtimes: Julia, Python and OpenModelica]]
[[guides/launcher/stations|Manage stations: check, build and pack them]]
```

### Commands

```toctree
[[guides/launcher/console]]
```

## Related information

- [[reference/launcher|The Launcher]]: every page and dialog, part by part
- [[concepts/sessions|Sessions]] and [[concepts/runtimes|runtimes]]: what runs when an app is open
- [[guides/terminal/index|Use the terminal]]: the same without a window
