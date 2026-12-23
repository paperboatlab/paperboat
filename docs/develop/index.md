# Develop for Paperboat

Extend Paperboat: write packages, blocks, stations, models and whole apps.

Nearly everything in Paperboat comes as a package, and a package is a folder with one file that says what is in it. A toolkit of blocks, a Modelica library, a set of examples and an app all travel that way, from your disk, from Git or from an index. These pages describe the formats exactly. Start with [[develop/architecture|How Paperboat fits together]] if you want to know which part does what, or with [[develop/packages|The package file]] if you have something to publish.

For a package of your own scripts and models you need none of this: [[guides/packages/make|Make a package]] does it from a window.

## Topics

### How it works

```toctree
[[develop/architecture]]
[[develop/api]]
[[develop/config]]
```

### Packages

```toctree
[[develop/packages]]
[[develop/package-build]]
[[develop/package-index]]
[[develop/package-signing]]
[[develop/package-versions]]
[[develop/package-install]]
```

### Things to put in a package

```toctree
[[develop/toolkits]]
[[develop/stations]]
[[develop/modelica]]
[[develop/examples]]
[[develop/writing-an-app]]
```

### Results

```toctree
[[develop/results]]
```

### Work on Paperboat itself

```toctree
[[develop/building]]
[[develop/writing-docs]]
```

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
