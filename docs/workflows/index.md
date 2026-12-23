# Work across apps

Take one project through several apps: a model to a flow, a gain to a controller, and all of it to a note.

Each app writes ordinary files, and the others read them. Articula exports a model as a station, which Simplicial runs as a block. Julix reads the model's linear form, and what it computes goes back as a file or straight into a running flow. Malachite draws scripts, models, flows and results inside a note and runs the scripts there. Keep the project in a hub and every app finds the same files.

![Articula gives Simplicial a station and Julix a linear model; the script and the flow end up in a Malachite note.](diagrams/index-1.diagram.svg)

The three examples below follow one motor, the one that turns the arm of a rotary pendulum. You can do them in order or start with any of them: each lists the files it needs in full.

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

## Topics

### Examples

```toctree
[[workflows/model-to-flow]]
[[workflows/controller-in-julix]]
[[workflows/keep-the-trail]]
```

### What fits together

```toctree
[[with-other-apps]]
```

## Related information

- [[guides/organise/switch-app|Switch to another app]] on the same folder or hub
- [[guides/hubs/create|Make a hub]] for the project
- [[apps/index|The apps]], with links to their guides
