# Use the terminal interface

Type `paperboat` and nothing else, and you get a prompt that knows all commands. It completes them while you type, remembers what you ran, and has a full-screen view of your packages. On a computer that you reach over SSH it stands in for the Launcher.

## Run a command

1. Type `/` and the beginning of a command, such as `/app`. The commands that fit appear below, each with a sentence about it.
2. Choose one with {kbd}`↓` and {kbd}`↑`, and take it with {kbd}`Tab`.
3. Press {kbd}`Enter`.

The result appears above the prompt and stays there, so you can scroll back to it. The line at the foot says how many apps run and which version you have. A package that somebody installs elsewhere, for example in the Launcher, prints a line too.

| Key | What it does |
| --- | --- |
| {kbd}`Tab` or {kbd}`→` | Takes the suggestion |
| {kbd}`↑` {kbd}`↓` | Choose in the list. With nothing typed, they bring back earlier commands |
| {kbd}`Ctrl R` | Searches the earlier commands |
| {kbd}`Esc` | Clears the line |
| {kbd}`Ctrl L` | Clears what is above |
| {kbd}`?` | Shows all keys |
| {kbd}`Ctrl C` twice | Quits, as `/quit` does |

## Manage packages

`/packages` opens a view of its own, with the same tabs as the [[guides/packages/index|Packages page of the Launcher]]:

> [!note] Picture: paperboat-terminal-ui-packages
> **Shows:** the full-screen Packages view.
> **State:** a terminal of 100 columns and 30 rows; `/packages` run, the tab Installed, `julixplot` chosen.
> **Crop:** the terminal window.
> **Alt:** The Packages view in a terminal, with tabs, a list and the detail of one package.
> **Caption:** The line at the foot shows the keys that work on the chosen package.

{kbd}`Tab` goes to the next tab. Press {kbd}`/` and type to search the indexes, and {kbd}`Enter` to end the search. Then:

| Key | What it does with the chosen package |
| --- | --- |
| {kbd}`i` | Installs it |
| {kbd}`u`, {kbd}`r` | Updates it, removes it |
| {kbd}`o` | Opens its first example, and installs the package first if you don't have it |
| {kbd}`c` | Copies its first example into the folder you are in |
| {kbd}`d` | Shows the whole message when something was refused |
| {kbd}`f` | Repairs, on the tab **Developer** |
| {kbd}`Esc` | Goes back to the prompt |

A package that came with an app can't be updated or removed by itself. It goes along with its app.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| `paperboat` prints the list of commands and ends | The terminal interface needs Node.js 22.18 or newer. See what you have with `node --version`. |
| The frames look broken | The terminal's font has no box characters. Choose another font. |

## See also

- **Topics:** [[guides/terminal/command-line|Use the command line]], [[guides/packages/install|Install a Paperboat package]]
- **Reference:** [[reference/commands|Commands]]
