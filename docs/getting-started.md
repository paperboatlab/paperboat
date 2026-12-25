# Getting started with Paperboat

Paperboat runs four apps for technical work: Simplicial for block diagrams, Articula for models, Julix for Julia and Malachite for notes. You install and open them from one window, the Launcher.

On this page you install Paperboat, add Julix from the Launcher, and run a first script. It takes about 15 minutes, most of it downloads.

> [!note] Picture: paperboat-getting-started-launcher
> **Shows:** the Launcher as it opens for the first time, on the Apps page, with the four app cards.
> **State:** a home with Paperboat and no app installed; no hub in use, so the button in the middle says *connect*; nothing runs; the version button isn't yellow; the rail at its normal width.
> **Labels:** 1 the rail, 2 the hub button in the middle of the bar, 3 the version button, 4 the running runtimes key and the bell, 5 the card of Julix, 6 its Install key, 7 the foot of the rail (Commands, Settings, Help, About).
> **Place:** here. Also in reference/launcher.md, section *The window*, with the caption *The Launcher on its Apps page. The numbers are those of the table.*
> **Crop:** the whole window.
> **Alt:** The Launcher with the cards of Simplicial, Malachite, Julix and Articula, each with an Install key.
> **Caption:** The Launcher after installing Paperboat. No app is installed yet.

## The Launcher window

The numbers are those in the picture.

1. **The rail.** The five pages of the Launcher. **Stations** appears once Simplicial is installed or a hub is in use.
2. **The hub button.** A hub is a folder that keeps its history and that every app can open. Click here to make one or to choose one.
3. **The version button.** Your update channel and the version of Paperboat. It turns yellow when a newer version is out.
4. **Running runtimes and notifications.** The Julia, Python and OpenModelica that compute right now, and what the Launcher told you.
5. **An app's card.** What the app is, where it comes from and which runtimes it uses.
6. **Install.** Becomes **Open** once the app is there.
7. **Commands, settings and help.** {kbd}`Ctrl K` finds a command, a setting, an example or a package by your own words.

## Install Paperboat

Follow the page for your system, then come back:

- [[guides/install/linux|Install on Linux]]: Fedora, Ubuntu or Debian on a 64-bit Intel or AMD computer
- [[guides/install/macos|Install on a Mac]]: a Mac with Apple silicon

On a Mac, press {kbd}`⌘` where these pages say {kbd}`Ctrl`.

## Install Julix

1. Open **Paperboat Launcher** from your applications menu. On a Mac, open **paperboat-launcher** from Applications.
2. On the card of **Julix**, press **Install**.

The Launcher downloads Julix, and Julia with it, about 330 MB together. A notification says when it is done, and the card now has the key **Open**.

## Run a script

1. Press **Open** on the card. Julix opens in a window of its own, on its Start page.
2. Press **Open folder…** and choose an empty folder.
3. Press {kbd}`Ctrl N`, keep the name `untitled.jl` and press **Create**.
4. Below the lines that are already there, type:

   ```julia
   t = 0:0.1:10
   y = exp.(-0.3 .* t) .* cos.(2 .* t)
   ```

5. Press {kbd}`F5`.

Julix saves the script and starts Julia. The first start also installs JulixPlot, the package that draws figures, and takes a few minutes; a notification shows how far it is. From then on Julia starts in seconds.

When the script has run, `t` and `y` appear in the **Workspace**, the panel that lists your variables. `t` is the time, from 0 to 10 in steps of 0.1. `y` has 101 values: the swing of a pendulum that slowly comes to rest.

> [!note] Picture: paperboat-getting-started-julix
> **Shows:** Julix after the run: the script, and t and y in the Workspace.
> **State:** a folder `pendulum` with the one script of this page, `untitled.jl`, run once with F5; y selected in the Workspace, so that its values show.
> **Crop:** the whole window.
> **Alt:** Julix with a short script and the two variables it made in the Workspace.
> **Caption:** The script has run. The Workspace lists t and y with their sizes.

## See what runs

Go back to the Launcher. Under **Active sessions**, Julix has a row with its name, its age and its address. The key with the number in the bar lists the Julia it started. **Stop** on the row ends both.

## Next steps

| To | Read |
| --- | --- |
| Learn Julix, step by step | [Getting started with Julix](pb:julix/getting-started) |
| Keep the files of a project with their history | [[guides/hubs/create\|Make a hub]] |
| Add a Julia or Python package | [[guides/packages/runtime-package\|Add a Julia, Python or Modelica package]] |
| Take a model from one app to the next | [[workflows/index\|Work across apps]] |

## Contents

### Introduction

```toctree
[[index]]
[[tutorials/index]]
[[concepts/index]]
[[apps/index]]
```

### Topics

```toctree
[[guides/install/index]]
[[guides/launcher/index]]
[[guides/hubs/index]]
[[guides/packages/index]]
[[guides/organise/index]]
[[workflows/index]]
[[guides/terminal/index]]
```

### Reference

```toctree
[[reference/launcher]]
[[reference/interface|Interface: what every app's window shares]]
[[reference/commands]]
[[reference/commands/apps]]
[[reference/commands/examples]]
[[reference/commands/packages]]
[[reference/commands/runtimes]]
[[reference/commands/hubs]]
[[reference/commands/results]]
[[reference/commands/paperboat]]
[[reference/shortcuts]]
[[reference/settings]]
[[reference/formats]]
[[reference/packages]]
[[reference/screenshots]]
[[reference/requirements]]
[[reference/messages/index]]
[[troubleshooting]]
[[release-notes]]
```

### For developers

```toctree
[[develop/index]]
```
