# Paperboat overview

One place for the apps you model, compute and write with, and for the files they share.

Paperboat is what Simplicial, Malachite, Julix and Articula have in common. Its window, the Launcher, installs and opens the apps. It runs their Julia, Python and OpenModelica in containers, so there is nothing else to set up. It keeps a project in a hub, a folder with its history that every app can open, and it brings in packages: toolkits, libraries and examples. Because all four apps work on the same files, a model you write in Articula runs in a Simplicial diagram, a gain you compute in Julix goes back into the model, and a Malachite note shows all of it.

> [!note] Picture: paperboat-index-launcher
> **Shows:** the Launcher with the four apps installed, a hub in use and two sessions.
> **State:** all four apps installed from the index; the hub **Furuta Lab** in use, so the button in the middle names it; Simplicial and Julix running on that hub, their cards marked *running*; two rows under Active sessions; the version button isn't yellow.
> **Crop:** the whole window.
> **Alt:** The Launcher with four app cards, two of them running, and the hub Furuta Lab in use.
> **Caption:** The four apps, and the two that are open on the hub Furuta Lab.

## Topics

| Topic | What you do there |
| --- | --- |
| [[guides/install/index\|Install and update]] | Put Paperboat and the apps on your computer, and keep them current |
| [[guides/launcher/index\|Use the Launcher]] | Open apps, see what runs, manage runtimes and stations |
| [[guides/hubs/index\|Work with hubs]] | Keep a project with its history, go back to an earlier version, share it |
| [[guides/packages/index\|Add packages]] | Add toolkits, libraries and examples, and make packages of your own |
| [[guides/organise/index\|Organise your work]] | Open folders, manage files, move between apps, take pictures |
| [[workflows/index\|Work across apps]] | Take a project from a model to a flow, a controller and a note |
| [[guides/terminal/index\|Use the terminal]] | Do the same by typing, and in scripts |

## Featured examples

One motor, followed through all four apps.

> [!note] Picture: paperboat-model-to-flow-result
> **Shows:** the same picture as at the top of [[workflows/model-to-flow|Run a model from Articula in a flow]].
> **Crop:** 16:10, in the first row of the table below, first column.
> **Alt:** A flow in Simplicial that runs the motor from Articula, with its speed on the Board.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-controller-in-julix-result
> **Shows:** the same picture as at the top of [[workflows/controller-in-julix|Design a controller in Julix]].
> **Crop:** 16:10, in the first row of the table below, second column.
> **Alt:** A script in Julix with the step response of the controlled motor.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-keep-the-trail-result
> **Shows:** the same picture as at the top of [[workflows/keep-the-trail|Keep the trail in a note]].
> **Crop:** 16:10, in the first row of the table below, third column.
> **Alt:** A Malachite note with the script, the model and the flow of the motor in it.
> **Caption:** none here, the table has the words.

| **[[workflows/model-to-flow\|Run a model from Articula in a flow]]** | **[[workflows/controller-in-julix\|Design a controller in Julix]]** | **[[workflows/keep-the-trail\|Keep the trail in a note]]** |
| --- | --- | --- |
| Write the motor in Articula, export it, and drive it with blocks in Simplicial. | Take the model's linear form to Julia, compute a gain, and use it in the flow. | Put the model, the script, the flow and the results in one note that runs. |

## Related information

- [[getting-started|Getting started with Paperboat]]
- [[apps/index|The apps]], with links to their guides
- [[concepts/platform|The platform]]: what Paperboat is made of
- [The open-core charter](https://github.com/paperboatlab/paperboat/blob/main/CHARTER.md): Paperboat and the apps are free and open source, and what stays so
