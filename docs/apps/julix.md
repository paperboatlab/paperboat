# Julix

Write Julia, run it one part at a time, and see every value and figure beside the code.

Julix works on plain `.jl` files. Lines that start with `##` split a script into cells, and you run one cell, a line or the whole script. The variables stay in the session and show in the Workspace; figures open next to the script, in 2D and 3D. While Simplicial runs a flow, it can read Julix's variables and use them as settings of its blocks.

![Julix with a script and its figure: measured points with the fitted curve, and a surface in 3D.](../shots/paperboat-examples-julixplot-light.webp)

*The example 03 JulixPlot: a model fitted to measured points, with the surface the fit searched.*

## Its files

| File | What it is |
| --- | --- |
| `.jl` | A Julia script |
| `.pbr` | Signals or a table that a script saved, for another script or a flow to read |

## Its guide

- [Julix overview](pb:julix/index)
- [Getting started with Julix](pb:julix/getting-started)

## See also

- **Topics:** [[guides/install/add-an-app|Install an app]], [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]]
- **Examples:** [[workflows/controller-in-julix|Design a controller in Julix]]
