# Getting started

In this tutorial you install Paperboat, install the Julix app from the Launcher, and run a script. It takes about fifteen minutes, most of it downloads.

You need Linux (x86_64) or a Mac (Apple silicon), and podman or docker to run code in containers. The full list is in [What you need](reference/requirements.md). On a Mac, press {kbd}`⌘` where this page says {kbd}`Ctrl`.

## 1. Install Paperboat

Follow the guide for your system:

- [Install on Linux](guides/install/linux.md)
- [Install on a Mac](guides/install/macos.md)

## 2. Open the Launcher

Open **Paperboat Launcher** from your applications menu (on a Mac, **paperboat-launcher** in Applications), or run `paperboat launcher` in a terminal.

The Launcher opens on the **Apps** page: one card for each app.

> [!note] Screenshot placeholder: paperboat-getting-started-apps
> **Shows:** the whole Launcher window on the Apps page, with the rail, the bar and the app cards.
> **State:** a fresh install with no app installed yet, on the release channel.
> **Label:** 1 the rail; 2 the hub pill in the bar; 3 Check for updates; 4 the Julix card; 5 its Install key.
> **Crop:** whole window 1440x900. Light and dark.

## 3. Install Julix

On the **Julix** card, press **Install**.

The Launcher installs Julix and the Julia runtime it uses. A notification says how it went. When it is done, the card has an **Open** key.

## 4. Open Julix

Press **Open** on the card.

Julix opens in its own window, on its Start page. The Start page is the same in every app: what you can open at the left, what you opened lately at the right ([The window](reference/interface.md#start)).

## 5. Open a folder and write a script

1. Press **Open folder…** and choose an empty folder.
2. Press {kbd}`Ctrl N`, keep the name `untitled.jl` and press **Create**.
3. Below the lines already there, type this line:

   ```julia
   y = [sin(t) for t in 0:0.1:10]
   ```

4. Save it with {kbd}`Ctrl S`.
5. Press {kbd}`F5` to run it.

The first run starts a Julia session in a container, which takes longer than later runs: the image is downloaded once. The variable `y` appears in Julix's workspace panel.

> [!note] Screenshot placeholder: paperboat-getting-started-julix
> **Shows:** the Julix window after the run.
> **State:** a folder open with the one script of this tutorial, run once.
> **Label:** 1 the bar; 2 Files; 3 the script; 4 the variables panel with y.
> **Crop:** whole window 1440x900. Light and dark.

## 6. See the session in the Launcher

Go back to the Launcher and press {kbd}`Alt 1` for **Apps**. Under **Active sessions** you see Julix, its folder and its state. **Stop** ends it.

## What you have now

You have Paperboat, one app and one runtime. Next:

- [Julix's getting started](pb:julix/getting-started): a longer tour of the app.
- [Make a hub](guides/hubs/create.md): keep your files with their history.
- [Add a package](guides/packages/runtime-package.md): use a Julia or Python package.

## All the documentation

```toctree
[[index]]
[[tutorials/index]]
[[workflows/index]]
[[guides/index]]
[[concepts/index]]
[[reference/index]]
[[apps/index]]
[[with-other-apps]]
[[troubleshooting]]
[[release-notes]]
[[develop/index]]
```

## See also

- [The Launcher](reference/launcher.md)
- [Troubleshooting](troubleshooting.md)
