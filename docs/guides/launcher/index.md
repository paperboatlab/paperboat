# Use the Launcher

Open apps, and see and manage everything Paperboat runs on your computer.

The Launcher is Paperboat's own window, and its rail has five pages. **Apps** installs and opens the apps, and lists the sessions that are open: a session is one app running on one folder. **Runtimes** shows the Julia, Python and OpenModelica that do the computing. **Stations** lists the programs that Simplicial's diagrams run in. **Packages** has the toolkits, libraries and examples, which have [[guides/packages/index|pages of their own]]. **Console** shows what Paperboat does as it happens, and takes any `paperboat` command.

You can close the Launcher while you work. The apps keep running without it, and it shows them again when you open it.

![The Launcher's search, listing commands and pages of this guide for "install julia".](../../shots/paperboat-launcher-commands-light.webp)

*Ctrl K finds a command, or a page of the guide, by your own words. The sentence below the list says what the chosen one does.*

## Topics

### Apps

```toctree hidden
[[guides/launcher/manage-apps]]
[[guides/launcher/sessions]]
```

- [[guides/launcher/manage-apps|Manage apps]]: open, stop, update and remove an app from its card
- [[guides/launcher/sessions|See and stop what runs]]: find every app that is open, and end one that doesn't answer

### Runtimes and stations

```toctree hidden
[[guides/launcher/runtimes]]
[[guides/launcher/stations]]
```

- [[guides/launcher/runtimes|Manage runtimes]]: see what Julia, Python and OpenModelica compute, and stop what takes too long
- [[guides/launcher/stations|Manage stations]]: check and build the programs that Simplicial's diagrams run in, and pack one into a file

### Commands

```toctree hidden
[[guides/launcher/console]]
```

- [[guides/launcher/console|Run a command in the Console]]: use every `paperboat` command without a terminal

## Related information

- [[reference/launcher|The Launcher]]: every page and dialog, part by part
- [[concepts/sessions|Sessions]] and [[concepts/runtimes|runtimes]]: what runs when an app is open
- [[guides/terminal/index|Use the terminal]]: the same without a window
