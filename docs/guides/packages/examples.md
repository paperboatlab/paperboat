# Open an example

Every app comes with examples: scripts, models, flows and whole hubs that work and that you may take apart. They open read-only, so you can run and look at everything without harm. When you want to change one, you make a copy.

> [!note] Picture: paperboat-examples-search
> **Shows:** the search of an app, listing examples.
> **State:** Julix on its Start page; Ctrl K pressed and `example` typed.
> **Crop:** the search dialog with a margin of the dimmed window.
> **Alt:** The search of Julix with a list of examples.
> **Caption:** Type *example* in the search to see them all.

## Open one

1. In an app or in the Launcher, press {kbd}`Ctrl K`. The search opens.
2. Type `example`. To narrow the list, add a word, for example `example pendulum`.
3. Choose **Open example:** with the name you want.

An example opens in the app it is made for, which need not be the one you are in. At the end of the list are examples of packages that you don't have. When you choose one, you are asked whether to install its package first.

In the Launcher, **Packages** also has the examples on the page of the package that brings them, with the key **Open**.

[[tutorials/index|Tutorials and examples]] shows pictures of the best ones.

## Make a copy to change

The line at the top says that the example is read-only. Press **Copy to a folder…** and choose where the copy goes. It opens as an ordinary folder of yours.

> [!note] Picture: paperboat-examples-copy
> **Shows:** an example open in its app, with the line that offers a copy.
> **State:** the example 02 Notebook open in Julix, not run; `main.jl` open.
> **Crop:** the top of the window: the bar, the line at the top and the first lines of the script.
> **Alt:** Julix with an example, and a line above it that says it is read-only, with the key Copy to a folder….
> **Caption:** The original stays as it is, so you can always start again.

## Use a terminal

```text
$ paperboat example search pendulum
EXAMPLE                      APP       NAME                DESCRIPTION
julix/01-numerics            julix     01 Numerics         Scripts and cells: linear …
modelica/05-double-pendulum  articula  05 Double pendulum  MSL MultiBody: two bodies …
$ paperboat example open julix/01-numerics
$ mkdir ~/copies
$ paperboat example copy julix/02-notebook --to ~/copies
/home/mei/copies/02-notebook
```

`copy` puts the example into a folder of its own inside the one you name, which must exist. `paperboat example list` shows all of them.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| No examples in the search | They are downloaded once and need the network the first time. Connect and try again |
| *… is there already; copy it to another folder* | You have made a copy there before. Choose another folder, or delete the old copy |

## See also

- **Examples:** [[tutorials/index|Tutorials and examples]]
- **Topics:** [[guides/packages/install|Install a Paperboat package]], [[guides/organise/open-work|Open your work]]
