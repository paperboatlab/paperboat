# Work across apps

Take one project through several apps: a model to a flow, a gain to a controller, and all of it to a note.

Each app writes ordinary files, and the others read them. Articula exports a model as a station, which Simplicial runs as a block. Julix reads the model's linear form, and what it computes goes back as a file or straight into a running flow. Malachite draws scripts, models, flows and results inside a note and runs the scripts there. Keep the project in a hub and every app finds the same files.

![Articula gives Simplicial a station and Julix a linear model; the script and the flow end up in a Malachite note.](diagrams/index-1.diagram.svg)

## Topics

### Examples

```toctree hidden
[[workflows/model-to-flow]]
[[workflows/controller-in-julix]]
[[workflows/keep-the-trail]]
```

The three examples follow one motor, the one that turns the arm of a rotary pendulum. You can do them in order or start with any of them: each lists the files it needs in full.

| ![Simplicial with a flow of a step, a controller and the motor from Articula, and a plot of its speed.](../shots/paperboat-model-to-flow-result-light.webp) | ![Julix with the design script and a figure: the speed of the motor with the controller and with a constant voltage.](../shots/paperboat-controller-in-julix-result-light.webp) | ![A Malachite note with a figure of measured points on the curve of the model, and the drawing of a flow.](../shots/paperboat-keep-the-trail-result-light.webp) |
| --- | --- | --- |
| **[[workflows/model-to-flow\|Run a model from Articula in a flow]]** | **[[workflows/controller-in-julix\|Design a controller in Julix]]** | **[[workflows/keep-the-trail\|Keep the trail in a note]]** |
| Write the motor in Articula, export it, and drive it with blocks in Simplicial. | Take the model's linear form to Julia, compute a gain, and use it in the flow. | Put the model, the script, the flow and the results in one note that runs. |

### What fits together

```toctree hidden
[[with-other-apps]]
```

- [[with-other-apps|What goes from app to app]]: look up every file and value that one app can give another

## Related information

- [[guides/organise/switch-app|Switch to another app]] on the same folder or hub
- [[guides/hubs/create|Make a hub]] for the project
- [[apps/index|The apps]], with links to their guides
