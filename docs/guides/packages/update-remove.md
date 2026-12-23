# Update and remove packages

## Steps

1. Open **Packages**.
2. To update, open **Updates** and press **Update all**, or choose one package and press **Update to X**.
3. To remove, open **Installed**, choose the package and press **Remove**.

## What you see when it worked

A notification says what changed. Open apps that use it pick up the change.

| App | When a package changes |
| --- | --- |
| Julix, Malachite | A new Julia package loads with `using`; a new Python package imports next time. An update or removal takes effect after the session restarts. |
| Articula | A new or updated Modelica library loads into the open session. A removed one stays until Articula restarts. |
| Simplicial | A running station keeps its blocks. It offers **Restart station**. |

## Variations

- **In a terminal.** `paperboat package update [<name>…]`, `paperboat package remove <name>`.

## If it doesn't work

- A package that comes with an app (marked *with* the app) has no **Remove** or **Update**: it changes with the app.

## See also

- [Repair packages](repair.md)
