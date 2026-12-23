# Julix

Write Julia, run it one part at a time, and see every value and figure beside the code.

Julix works on plain `.jl` files. Lines that start with `##` split a script into cells, and you run one cell, a line or the whole script. The variables stay in the session and show in the Workspace; figures open next to the script, in 2D and 3D. While Simplicial runs a flow, it can read Julix's variables and use them as settings of its blocks.

## Its files

| File | What it is |
| --- | --- |
| `.jl` | A Julia script |
| `.pbr` | Results saved from a run, to compare or to show in a note |

## Its guide

- [Julix overview](pb:julix/index)
- [Getting started with Julix](pb:julix/getting-started)

## See also

- [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]]
- [[guides/install/add-an-app|Install an app]]
- [[workflows/controller-in-julix|Design a controller in Julix]]
