# Concepts

How Paperboat works, and what its words mean.

You can use the apps without reading these pages. They help when you want to know what happens behind a window: why a script keeps its variables after you close its tab, where a package goes, why the first run of Julia takes longer, or what a hub does with your files. Each page explains one idea with a small example. None of them has steps; those are in the topics.

![An app's window has a session, which has a folder or hub and asks paperboatd for a runtime.](diagrams/index-1.diagram.svg)

An app's window belongs to a session, one app running on one folder or hub. When it has to compute, the session asks `paperboatd`, Paperboat's background service, for a runtime: Julia, Python or OpenModelica in a container. Packages add blocks and libraries to both.

## Topics

### The whole

```toctree hidden
[[concepts/platform]]
```

- [[concepts/platform|The platform]]: what the four apps have in common, and which part does what

### Your files

```toctree hidden
[[concepts/hubs]]
[[concepts/results]]
```

- [[concepts/hubs|Hubs]]: the folder of a project, with its history, its trash and the people you let in
- [[concepts/results|Results files]]: what a `.pbr` file keeps of a run, and how you can tell later whether it still fits

### What runs

```toctree hidden
[[concepts/sessions]]
[[concepts/runtimes]]
```

- [[concepts/sessions|Sessions]]: what lives behind an app's window, and what ends it
- [[concepts/runtimes|Runtimes and containers]]: where Julia, Python and OpenModelica come from, and why each runs in a container

### What you install

```toctree hidden
[[concepts/packages]]
[[concepts/channels]]
```

- [[concepts/packages|Packages and indexes]]: what one package can bring, and where Paperboat finds it
- [[concepts/channels|Versions and channels]]: what Release, Beta and Dev offer you, and the rule behind it

## Related information

- [[index|Paperboat overview]]
- [[develop/architecture|How Paperboat fits together]]: the same in depth, for developers
