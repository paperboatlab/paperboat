# Develop for Paperboat

Extend Paperboat: write packages, blocks, stations, models and whole apps.

Nearly everything in Paperboat comes as a package, and a package is a folder with one file that says what is in it. A toolkit of blocks, a Modelica library, a set of examples and an app all travel that way, from your disk, from Git or from an index. These pages describe the formats exactly. Start with [[develop/architecture|How Paperboat fits together]] if you want to know which part does what, or with [[develop/packages|The package file]] if you have something to publish.

For a package of your own scripts and models you need none of this: [[guides/packages/make|Make a package]] does it from a window.

## Topics

### How it works

```toctree hidden
[[develop/architecture]]
[[develop/api]]
[[develop/config]]
```

- [[develop/architecture|How Paperboat fits together]]: which program does what, and how they talk to each other
- [[develop/api|APIs and protocols]]: all the ways in which a program of yours can talk to Paperboat
- [[develop/config|Configuration files]]: the files that describe apps, runtimes and indexes, with every key

### Packages

```toctree hidden
[[develop/packages]]
[[develop/package-build]]
[[develop/package-index]]
[[develop/package-signing]]
[[develop/package-versions]]
[[develop/package-install]]
```

- [[develop/packages|The package file]]: every key of `paperboat-package.toml`
- [[develop/package-build|Make and pack a package]]: start from files that you have, or by hand, and end with one file to give away
- [[develop/package-index|Package indexes]]: publish packages in a list that Paperboat can read
- [[develop/package-signing|Sign an index]]: prove to everybody who uses it that its entries come from you
- [[develop/package-versions|Versions and dependencies]]: how Paperboat reads a range of versions, and finds out what a file needs
- [[develop/package-install|How packages are installed]]: the plan, the installation, the record and the repair

### Things to put in a package

```toctree hidden
[[develop/toolkits]]
[[develop/stations]]
[[develop/modelica]]
[[develop/examples]]
[[develop/writing-an-app]]
```

- [[develop/toolkits|Write a toolkit]]: make blocks for Simplicial, in C++
- [[develop/stations|Write a station]]: take a station from an empty folder to a file you can send
- [[develop/modelica|Write a Modelica library]]: make models that stand in Articula's **Library** tab, in every folder
- [[develop/examples|Write an example]]: show what your package can do, ready to run
- [[develop/writing-an-app|Write an app]]: put a web server of your own in a Paperboat window, in any language

### Results

```toctree hidden
[[develop/results]]
```

- [[develop/results|Results in Python and C++]]: keep the runs of your own programs in `.pbr` files

### Work on Paperboat itself

```toctree hidden
[[develop/building]]
[[develop/writing-docs]]
```

- [[develop/building|Build from source]]: run a build of your own beside the Paperboat you use
- [[develop/writing-docs|Write docs]]: correct a page of this guide, or add one

## Specifications

The contracts that Paperboat's own code and tests follow are in the repository:

| Specification | What it fixes |
| --- | --- |
| [paperboat-control/0](https://github.com/paperboatlab/paperboat/blob/main/docs/control.md) | How apps and programs talk to `paperboatd` |
| [paperboat-runtime/0](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md) | How `paperboatd` talks to a runtime |
| [App servers](https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md) | How an app's server starts, and what it must answer |
| [The Paperboat container](https://github.com/paperboatlab/paperboat/tree/main/docs/pbr) | The `.pbr` format of results files |

## Related information

- [[concepts/index|Concepts]]
- [[reference/commands|Commands]]
