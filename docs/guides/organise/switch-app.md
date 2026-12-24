# Switch to another app

A project often needs more than one app: a model from Articula, a script in Julix, a note about both. You go from one app to the next on the same folder or hub, without looking for the files again.

## Go to an app that is running

Press {kbd}`Alt A`, or choose {menu}`View > Switch app…`.

> [!note] Picture: paperboat-switch-app-list
> **Shows:** the Switch app dialog.
> **State:** the hub **Furuta Lab** with the files that the examples in [[workflows/index|Work across apps]] make, open in Julix, with Articula, Simplicial and Malachite running on it; Alt A pressed.
> **Place:** here. Also in reference/interface.md, section *Switch app*, with the same caption.
> **Crop:** the dialog with a margin of the dimmed window.
> **Alt:** The Switch app dialog with three running apps and the last files opened.
> **Caption:** Choose a running app, or a file, which opens in the app it belongs to.

**Running** lists the other apps that are open on this folder, each with the file you had there. **Recent** lists the last files of the folder, whichever app you opened them in. Type a few letters to find one.

The window turns into the other app. {kbd}`Alt ←`, or the back button of the mouse, takes you back.

## Open another app's file

In **Files** you see the files of all apps. Click one that belongs to another app, and it shows here first, with a key above it that takes you there:

> [!note] Picture: paperboat-switch-app-file-preview
> **Shows:** the preview of another app's file.
> **State:** the hub **Furuta Lab** with the files that the examples in [[workflows/index|Work across apps]] make, open in Articula with `ArmMotor` on the diagram; `speed.psf` clicked in Files, with the setting Preview first.
> **Crop:** the whole window.
> **Alt:** The drawing of a Simplicial flow in a window over Articula, with the key Open in Simplicial above it.
> **Caption:** A flow, looked at from Articula. **Open in Simplicial** goes there.

What you see depends on the file: a drawing of a flow, the text of a script or a model, a picture, or only a line that says which app opens it. The key starts that app if it isn't running yet.

| Files | Belong to |
| --- | --- |
| `.md` | Malachite |
| `.jl` | Julix |
| `.mo`, `.fmu` | Articula |
| `.psf`, `.pst` | Simplicial |
| `.pbr` | The app that wrote the results |

## Choose how it works

Three settings in {menu}`Settings > General`, under **Other apps**, hold for all apps at once:

| Setting | Choices |
| --- | --- |
| **When you click another app's file** | **Preview first**, or **Straight to the app** |
| **Where the other app opens** | **In this window**, which turns into the other app, or **In a new window** |
| **Keep the previous app running** | How many minutes the app you left keeps running, at first 10. While it runs, you come back at once, with everything as it was |

A Julia session ends with its app. Set the last value higher if a script should go on while you work elsewhere.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *Articula draws this once it is installed* | The app isn't installed. Get it on the **Apps** page of the Launcher. |
| The list is empty | No other app runs on this folder, and none of its files was opened lately. Click another app's file in **Files** instead. |
| {kbd}`Alt A` does nothing | No folder or hub is open. |

## See also

- **Topics:** [[workflows/index|Work across apps]], [[guides/launcher/sessions|See what is running, and stop it]]
- **Reference:** [[reference/interface#switch-app|Switch app]], [[reference/settings|Settings]]
