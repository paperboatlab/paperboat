# Concepts

How Paperboat works, and what its words mean.

You can use the apps without reading these pages. They help when you want to know what happens behind a window: why a script keeps its variables after you close its tab, where a package goes, why the first run of Julia takes longer, or what a hub does with your files. Each page explains one idea with a small example. None of them has steps; those are in the topics.

![An app's window has a session, which has a folder or hub and asks paperboatd for a runtime.](diagrams/index-1.diagram.svg)

An app's window belongs to a session, one app running on one folder or hub. When it has to compute, the session asks `paperboatd`, Paperboat's background service, for a runtime: Julia, Python or OpenModelica in a container. Packages add blocks and libraries to both.

## Topics

### The whole

```toctree
[[concepts/platform]]
```

### Your files

```toctree
[[concepts/hubs]]
[[concepts/results|Results files: what a .pbr file holds]]
```

### What runs

```toctree
[[concepts/sessions]]
[[concepts/runtimes]]
```

### What you install

```toctree
[[concepts/packages]]
[[concepts/channels]]
```

## Related information

- [[index|Paperboat overview]]
- [[develop/architecture|How Paperboat fits together]]: the same in depth, for developers
