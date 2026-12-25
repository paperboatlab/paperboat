# Add a Julia, Python or Modelica package

Your scripts, notes and models can build on libraries that other people wrote. You add a library to its runtime, which is the Julia, Python or OpenModelica that computes for your apps. From then on every app and every folder on your computer can use it.

> [!note] Picture: paperboat-runtime-package-search
> **Shows:** the search for a Julia package.
> **State:** the Runtimes page, julia chosen, the tab Packages, Add packages; `ControlSystems` typed in the search, four packages found.
> **Crop:** the page without the rail and the bar.
> **Alt:** The Packages tab of Julia with a search for ControlSystems and four results, each with the key Add.
> **Caption:** The search looks in the list of all public Julia packages.

## Find and add a package

1. In the Launcher, open **Runtimes** and choose **julia**, **python** or **omc**, which is OpenModelica.
2. Open the tab **Packages** and there **Add packages**.
3. Type the name. For Julia you get a list of all public packages whose name matches. For Python and Modelica, type the exact name.
4. Press **Add**.

A notification follows the work. Julia compiles a package while adding it, so a large one takes some minutes. When it is done, the package is under **Installed** with its version, and a script in Julix can say `using ControlSystems` at once, without a restart.

To get a certain version, type it after the name, for example `ControlSystems@1.10`.

## Add it in a terminal

The kind of package comes before its name: `julia-package`, `python-package` or `modelica-library`.

```text
$ paperboat addon add julia-package MatrixEquations
checking MatrixEquations against your packages (julia)…
adding MatrixEquations for every folder (julia, network allowed for this step)…
PACKAGE          VERSION
MatrixEquations  3.0.2
JulixPlot        0.2.4
JulixBase        0.4.1
```

With `--dry-run`, Paperboat only checks whether a Julia or Python package fits those you have.

A Julia package can also come from a Git repository. `v0.2.0` is a tag here; Paperboat notes the commit it names now, so what you have stays the same if somebody moves the tag:

```sh
paperboat addon add julia-package https://github.com/mei/MotorModels.jl@v0.2.0
```

## Take the package that brings it

Some libraries are part of a larger [[guides/packages/install|Paperboat package]] that brings more, for example a toolkit of blocks and examples. The Launcher then names that package and offers it as a whole.

> [!note] Picture: paperboat-runtime-package-offer
> **Shows:** the offer to install a Paperboat package that brings the library.
> **State:** the Runtimes page, omc chosen, Add packages; `Modelica` typed and Add pressed, while neither the package `modelica-standard-library` nor a library Modelica is installed.
> **Crop:** the dialog.
> **Alt:** The dialog Install the modelica-standard-library package?, with what the package brings.
> **Caption:** Modelica, the standard library, is part of the package modelica-standard-library.

In a terminal, `--yes` takes the whole package without asking, and `--only` takes the library alone.

## Remove a package

Press the cross in its row under **Installed**, or type `paperboat addon remove julia-package MatrixEquations`. A Julia or Python that is running keeps what it has loaded. Restart it in the app to get rid of the old version.

What came with an app or with a Paperboat package can't go alone: the message names the one that brought it. If you had added a version of your own in its place, yours goes, and the one that the app was tested with is back.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *… can't be installed: it conflicts with your packages* | No versions exist that suit both this package and those you have. Nothing was changed. The message names the package in the way: update or remove it, or add another version |
| A script finds a package in one folder and not in another | The folder has a `Project.toml` of its own. Julia then takes the packages that this file lists before yours |
| A Python package is missing on your other computer | Packages are installed for one computer. Add it there too |

## See also

- **Topics:** [[guides/packages/update-remove|Update and remove packages]], [Use a Julia package](pb:julix/guides/run/use-a-package), [Add Julia and Python packages in Malachite](pb:malachite/guides/run/add-packages)
- **Concepts:** [[concepts/runtimes|Runtimes and containers]], [[concepts/packages|Packages and indexes]]
