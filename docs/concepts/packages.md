# Packages and indexes

A package is what you install to give the apps something more: blocks for Simplicial, a library for Articula, functions for Julia, or finished examples. One package can bring several of these at once, and Paperboat puts each where it belongs.

## A package and its parts

![[diagrams/packages-1.diagram.svg]]

*The package `julixplot` brings a plotting library for Julia and an example for Julix.*

The parts are called *app packages*, and each has a *kind*, which says who takes it:

| Kind | What it is | Who takes it |
| --- | --- | --- |
| Toolkit | Blocks | Simplicial |
| Subsystem library | Subsystems, made of blocks | Simplicial |
| Modelica library | Models and components | Articula, through OpenModelica |
| Julia package, Python package | Functions | Every script and cell in that language |
| Tool | Programs that an app runs, such as the compiler that the toolkit `arduino` needs | Paperboat |
| Template | Notes to start from | Malachite |
| Example | Finished work to open | The app it was made in |

A package can also need others. `control` needs `optimization`, so installing the first brings the second.

A tool is kept in Paperboat's own folder, `~/.local/share/paperboat/tools`, and isn't added to your `PATH`.

If a part belongs to an app that you don't have, or needs a newer version of one, the package installs all the same. That part waits, and goes in when the app is installed or updated.

## Installed for you

A package is installed for you, on this computer, and works in every folder. There is no installation for one folder only, with one exception from Julia itself: a folder that has its own `Project.toml` keeps its own versions, and they come first there.

Because there is one set for everything, versions must fit together. Where a package needs a newer version of one that you have, the install updates that one too. Where the two can't be made to fit, the install is refused, and the message says which disagree. Nothing is changed then.

Some packages come with an app, such as `julixplot` with Julix. The app needs a certain version, so these follow the app and can't be updated or removed by themselves.

## Where packages come from

An *index* is a list of packages with their versions. The one of Paperboat Lab is there from the start. A group can keep its own, as a Git repository or a folder, and you can add it beside the first.

| It comes from | What the Launcher shows |
| --- | --- |
| An index that is signed | *signed*. The list can't have been changed on its way to you |
| An index that isn't | *unsigned* |
| A file, a folder or a repository | *unverified*. Nobody has checked it but whoever gave it to you |

A package names the exact state of everything in it, by a checksum or a commit of Git. You get the same bytes today and in two years, and one that was tampered with doesn't install.

## See also

- **Topics:** [[guides/packages/install|Install a Paperboat package]], [[guides/packages/make|Make a package]], [[guides/packages/index-add|Add an index]]
- **Examples:** [[tutorials/own-package|Make a package of your own]]
- **Reference:** [[reference/packages|Packages]]
- **For developers:** [[develop/packages|The package file]]
