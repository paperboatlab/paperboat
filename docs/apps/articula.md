# Articula

Model physical systems in Modelica, as a diagram or as text, and simulate them.

You put together a circuit, a drive or a mechanism from the parts of the Modelica Standard Library, or write the equations yourself. Articula checks the model, simulates it with OpenModelica, and plots any quantity in it. A finished model can leave as a station that Simplicial runs, or as a linear model for a design in Julix.

![Articula with a double pendulum drawn in 3D, beside its flat model and a plot of the angle at a joint.](../shots/paperboat-examples-double-pendulum-light.webp)

*The example 05 Double pendulum: two bodies on two joints, simulated and drawn in 3D.*

## Its files

| File | What it is |
| --- | --- |
| `.mo` | A Modelica model, or a package of them |
| `.fmu` | A model, exported for other simulation programs |
| `.csv` | The results of a simulation, exported for scripts and spreadsheets |

## Its guide

- [Articula overview](pb:articula/index)
- [Getting started with Articula](pb:articula/getting-started)

## See also

- **Topics:** [[guides/install/add-an-app|Install an app]], [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]]
- **Examples:** [[workflows/model-to-flow|Run a model from Articula in a flow]]
