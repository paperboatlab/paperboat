# Manage runtimes

Julia, Python and OpenModelica compute for the apps. Paperboat starts each of them in a container of its own when an app needs it. The **Runtimes** page lists the three, together with the one that builds C++ stations. There you see what is computing and for whom, and you can stop a computation that takes too long.

> [!note] Picture: paperboat-runtimes-interrupt
> **Shows:** a Julia that is computing, with the key that interrupts it.
> **State:** Julix open on the folder `pendulum` with a script that loops for a minute, running; in the Launcher the Runtimes page, Julia chosen, the tab Running.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Runtimes page with one busy Julia session, its CPU and memory, and the keys Interrupt and Logs.
> **Caption:** The session of Julix is busy. Interrupt stops the computation and keeps the variables.

## Stop a computation

1. Open **Runtimes** and choose the runtime at the left, for example **julia**.
2. On the tab **Running**, find the row of your app. **CPU** and **Memory** are measured every three seconds.
3. Press **Interrupt** on the row.

The computation stops as if it had met an error, and the session goes on: your variables are still there, and the next run starts at once. {menu}`Kernel > Interrupt` in the app does the same. If the program doesn't react, for example because it is inside a long call to a C library, stop the whole app under [[guides/launcher/sessions|Active sessions]].

**Logs** on the row shows the last 200 lines that the program wrote. Look there when Julia or Python ended without a message in the app.

## Download a runtime ahead of time

An app brings its runtimes when you install it. The others come when something first needs them, and that first start then takes some minutes. To have a runtime ready, press **Download** beside its name, for example **wasm-build** before you build your first C++ station without a network.

```text
$ paperboat runtime list
RUNTIME                MODES                 WHERE                       RUNNING
julia@1.11.9           session,station,exec  podman                      1 running
omc@1.27.1             session,exec          podman                      
python@3.12            session,station,exec  podman                      
wasm-build@0.13.0-dev  exec                  podman (pulls when needed)  
```

`omc` is OpenModelica's compiler. The words *pulls when needed* mean that the runtime isn't downloaded.

## See where runtimes run

**Where runtimes run**, below the list, names what Paperboat found on this computer: *podman*, *docker* and *this computer*. It takes the first of them that works. *This computer* means that the Julia, Python or OpenModelica you installed yourself is used, without a container around it. [[concepts/runtimes|Runtimes and containers]] explains what the container adds.

If the line of podman or docker says *installed, not running*, start it, and come back to the page: it looks again by itself. On a Mac, [[guides/install/macos#add-node-js-and-podman|Podman's machine]] is made from here too.

## Free disk space

On the tab **Image**, **Remove unused** deletes the packages that were kept for folders you have since deleted, and the built stations that nothing has used for 30 days. To see what would go, type:

```text
$ paperboat runtime prune --dry-run
Nothing to remove.
```

## Commands

| Command | What it does |
| --- | --- |
| `paperboat runtime ps` | Lists what runs, with the app that holds it |
| `paperboat runtime stats <instance>` | Shows processor, memory and processes of one of them |
| `paperboat runtime interrupt <instance>` | Stops its computation |
| `paperboat runtime logs <instance>` | Prints the last 200 lines it wrote |
| `paperboat runtime pull <runtime>` | Downloads a runtime |
| `paperboat runtime prune` | Deletes what nothing uses any more |

## See also

- **Topics:** [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]], [[guides/launcher/sessions|See and stop what runs]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]]
- **Reference:** [[reference/launcher#runtimes|The Runtimes page]]
