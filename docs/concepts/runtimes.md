# Runtimes and containers

A **runtime** is what runs your code: **Julia**, **Python**, **OpenModelica**, and the build image that turns C++ stations into modules. `paperboatd` starts them when an app asks and ends them when they are no longer used.

## Why it works this way

In a container, the same code meets the same versions on every computer, and it cannot reach the rest of your computer: no network unless an app asks and you allow it, no capabilities, your own user, and a read-only system.

## What it means in practice

- Podman, else Docker, runs the containers. Without either, the runtimes use the Julia, Python or OpenModelica on your `PATH`, and the session says why.
- On a Mac they run in podman's machine (or Colima), which Paperboat starts when needed and stops when idle if it started it. A folder outside your home may not be shared with it.
- OpenModelica has no official Mac release: on a Mac it runs in a container. Its Mac pre-release builds ([openmodelica.org](https://openmodelica.org/download/download-mac/)) with Xcode's command line tools are the native way.
- The first use of a runtime downloads its image.
- Python packages are installed for you on this computer only.
- Figures from Python (matplotlib, plotly) are not shown: the output says so. For plots, use a Julia cell with JulixPlot.

| Runtime | Version | Default limits |
| --- | --- | --- |
| Julia | 1.11.9 | 4 GB memory, 2 CPUs, 512 processes |
| Python | 3.12 | 4 GB, 2 CPUs, 512 processes |
| OpenModelica | 1.27.1 | 8 GB, 4 CPUs, 1024 processes |

## See also

- [Manage runtimes](../guides/launcher/runtimes.md)
- [The runtime specification](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md)
