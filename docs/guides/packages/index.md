# Add packages

Add toolkits, libraries, examples and apps, and make packages of your own.

There are two kinds of package here. A **Paperboat package** can hold anything the apps use: a toolkit of blocks for Simplicial, a Modelica library, a Julia package, a set of examples, or a whole app. You find them in an index, a published list of packages, and the Launcher's **Packages** page installs them. A **runtime package** belongs to a language: a Julia package from Julia's own registry, a Python package from PyPI, or a Modelica library. You add those on the **Runtimes** page.

Both are installed once, for you. Every folder, hub and app on your computer then has them.

> [!note] Picture: paperboat-packages-installed
> **Shows:** the Packages page with what is installed, and the detail of one package.
> **State:** the four apps installed, and the packages `julixplot` and `lab-tools` (the one that [[guides/packages/make|Make a package]] makes); the Installed tab open, `julixplot` chosen, so that its app packages and examples show at the right.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Packages page: a list of installed packages, and julixplot with its parts and examples.
> **Caption:** What a package brings is listed on its page: julixplot has a Julia package and its examples.

## Topics

### Add and update

```toctree hidden
[[guides/packages/runtime-package]]
[[guides/packages/install]]
[[guides/packages/from-git-or-disk]]
[[guides/packages/update-remove]]
[[guides/packages/examples]]
```

- [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]]: give your scripts, notes and models a library that other people wrote
- [[guides/packages/install|Install a Paperboat package]]: find blocks, libraries and examples in an index, and add them to your apps
- [[guides/packages/from-git-or-disk|Install a package from Git or disk]]: install a `.pbpkg` file, a repository or a folder
- [[guides/packages/update-remove|Update and remove packages]]: get newer versions, and see how apps that are open take up the change
- [[guides/packages/examples|Open an example]]: run and look at finished work, and copy it to change it

### Make your own

```toctree hidden
[[guides/packages/make]]
```

- [[guides/packages/make|Make a package]]: install your own functions and models once, and give them to others as one file

### Look after them

```toctree hidden
[[guides/packages/index-add]]
[[guides/packages/repair]]
```

- [[guides/packages/index-add|Add an index]]: get the packages that your group, course or company publishes
- [[guides/packages/repair|Repair packages]]: find what is missing or damaged, and put it right

## Commands

| Command | Description |
| --- | --- |
| [[reference/commands/packages#package-search\|paperboat package search]] | Find a package in the indexes |
| [[reference/commands/packages#package-install\|paperboat package install]] | Install a package |
| [[reference/commands/packages#addon-add\|paperboat addon add]] | Add a Julia, Python or Modelica package |
| [[reference/commands/examples#example-open\|paperboat example open]] | Open an example |
| [[reference/commands/packages#package-make\|paperboat package make]] | Make a package from your files |

## Related information

- [[concepts/packages|Packages and indexes]]: how they fit together
- [[reference/packages|Packages]]: what happens when a package changes while an app is open
- [[develop/packages|The package file]]: for people who write packages by hand
