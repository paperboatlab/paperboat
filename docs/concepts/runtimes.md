# Runtimes and containers

A runtime is a language that Paperboat runs for you: Julia, Python or OpenModelica. You install none of them. The first time an app needs one, Paperboat downloads it, and from then on it is there for all apps.

## Why a container

![[diagrams/runtimes-1.diagram.svg]]

*What the code can reach: your folder and your packages. The rest of the computer isn't there for it.*

A runtime comes as a *container*, a closed box that holds a language with everything it needs. That has two effects.

**The same everywhere.** The box has one exact version of the language. A script that runs on your computer runs on your colleague's, and an update of your system can't break it.

**Closed off.** Code from the internet, an example or a package, can do no more than the box allows:

| In the container | |
| --- | --- |
| Your folder | There. Read-only unless the app needs to write, as Julix does |
| Your other files | Not there |
| The network | Off, unless an app asks for it |
| Rights | Yours, never those of the administrator |
| Memory and processors | Limited, so that a mistake can't freeze the computer |

The limits, for each running runtime:

| Runtime | Memory | Processors | Processes |
| --- | --- | --- | --- |
| Julia and Python | 4 GB | 2 | 512 |
| OpenModelica | 8 GB | 4 | 1024 |

## What runs the containers

[Podman](https://podman.io) or Docker does. Paperboat takes Podman when both are there. `paperboat runtime list` tells you what it found:

```text
$ paperboat runtime list
RUNTIME                MODES                 WHERE   RUNNING
julia@1.11.9           session,station,exec  podman  1 running
omc@1.27.1             session,exec          podman
python@3.12            session,station,exec  podman
wasm-build@0.15.0-dev  exec                  podman

✓ podman  podman 6.2.1, rootless, SELinux
  docker  docker is not installed
✓ native  processes on this host (environment cleaned, no sandbox; …)
```

`omc` is OpenModelica, and `wasm-build` holds the compiler for C++ stations.

Containers need Linux. On a Mac, Podman runs them in a small virtual machine. Paperboat starts that machine when an app needs it, and stops it again.

## Without containers

If there is neither Podman nor Docker, Paperboat uses the Julia, Python or OpenModelica that is installed on your computer, which the last line above calls *native*. It works, with two differences. You have whatever version you installed, and your code runs like any other program of yours, with access to all your files. An app says so when it starts a session this way.

C++ stations are the exception. Their compiler comes only in the container.

## Where packages go

A package that you add for a runtime is kept outside the container, once for each version of the language, and every session sees it. That is why it is there in every folder, and why it survives an update of the runtime's image.

What you open read-only, such as an example, reads the packages that are there and keeps any that it adds to itself.

## See also

- **Topics:** [[guides/launcher/runtimes|Manage runtimes]], [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]], [[guides/install/linux|Install on Linux]]
- **Concepts:** [[concepts/sessions|Sessions]]
- **Reference:** [[reference/requirements|System requirements]]
