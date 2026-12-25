# Commands for examples

Find finished examples, open them, and copy one to work on. An example has a name in two parts, such as `julix/02-notebook`.

## example list

Lists the examples, each with the app it opens in. `paperboat examples` does the same.

```sh
paperboat example list [--app <app>] [--package <package>] [--index] [--refresh]
```

| Option | What it does |
| --- | --- |
| `--app <app>` | Only the examples of one app |
| `--package <package>` | Only the examples of one package |
| `--index` | Also those of packages that you don't have |
| `--refresh` | Fetches the list again, instead of using the copy on your computer |

```text
$ paperboat example list --app articula
EXAMPLE                         APP       NAME                   DESCRIPTION
modelica/01-decay               articula  01 First-order decay   One state, …
modelica/02-mass-spring-damper  articula  02 Mass-spring-damper  Second order …
modelica/03-tank-loop           articula  03 Tank loop           A package of …
…
```

## example search

Finds examples by words in their name, description, app or package.

```sh
paperboat example search <text> [--app <app>] [--index]
```

```text
$ paperboat example search pendulum
EXAMPLE                      APP       NAME                DESCRIPTION
julix/01-numerics            julix     01 Numerics         Scripts and cells: …
modelica/05-double-pendulum  articula  05 Double pendulum  MSL MultiBody: two …
```

With several words, an example must have all of them. `--app` looks only among the examples of one app, and `--index` searches the packages you don't have as well.

## example open

Opens an example in its app, where it lies. It is read-only there.

```sh
paperboat example open <example> [--to <folder>] [--no-open]
```

`--to` says in which folder the key **Copy to a folder…** puts its copy. With `--no-open` the app starts without a window, and the command only prints where the example lies. If the example belongs to a package that you don't have, the command offers to install that.

## example copy

Copies an example into a folder of yours, where you can change it.

```sh
paperboat example copy <example> --to <folder> [--open]
```

```text
$ mkdir ~/copies
$ paperboat example copy julix/02-notebook --to ~/copies
/home/mei/copies/02-notebook
```

The folder has to be there already, and `--to .` takes the one you are in. `--open` opens the copy at once.

## example check

Runs examples without a window and compares what comes out with what should. It is made for those who write examples.

```sh
paperboat example check <example or folder>… [--list] [--update] [--strict]
                        [--package <package>]
```

| Option | What it does |
| --- | --- |
| `--list` | Only says what would be checked |
| `--update` | Writes the results of this run as the ones to compare with |
| `--strict` | An example that can't be run here counts as failed |
| `--package <package>` | Checks the examples of a package |

```text
$ paperboat example check julix/01-numerics
ok      julix/01-numerics
1 ok
```

## See also

- **Topics:** [[guides/packages/examples|Open an example]]
- **For developers:** [[develop/examples|Write an example]]
- **Reference:** [[reference/commands|All commands]]
