# Articula

Model physical systems in Modelica, as a diagram or as text, and simulate them.

You put together a circuit, a drive or a mechanism from the parts of the Modelica Standard Library, or write the equations yourself. Articula checks the model, simulates it with OpenModelica, and plots any quantity in it. A finished model can leave as a station that Simplicial runs, or as a linear model for a design in Julix.

> [!note] Picture: paperboat-examples-double-pendulum
> **Shows:** the same picture as in [[tutorials/index|Tutorials and examples]].
> **Crop:** the whole window.
> **Alt:** Articula with the diagram of a double pendulum and the pendulum drawn in 3D.
> **Caption:** The example 05 Double pendulum: two bodies on two joints, simulated and drawn in 3D.

## Its files

| File | What it is |
| --- | --- |
| `.mo` | A Modelica model, or a package of them |
| `.pbr` | Results saved from a simulation |

## Its guide

- [Articula overview](pb:articula/index)
- [Getting started with Articula](pb:articula/getting-started)

## See also

- [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]]
- [[guides/install/add-an-app|Install an app]]
- [[workflows/model-to-flow|Run a model from Articula in a flow]]
