# Design a controller in Julix

Use this to take a model's linear form to Julia, design a state-feedback gain there, and put the gain back into the model.

## Before you start

You need Articula and Julix on the same folder or hub, and a model with at least one state, one input and one output. This page takes it to be a model `Plant` saved in the top folder; use your model's name instead.

Add the control package once, in a terminal:

```sh
paperboat addon add julia-package ControlSystemsBase
```

## Steps

1. In Articula, open `Plant` and press {kbd}`Ctrl E`.
2. Choose **Linear model**, keep the **Language** at **Julia**, give the operating point if it is not zero, and press **Export linear model**. This writes `out/Plant-lin.jl`.
3. Press {kbd}`Alt A` and choose Julix.
4. Press {kbd}`Ctrl N`, type `design.jl` as the **Name** and press **Create**.
5. Replace what is in the script with:

   ```julia
   include("out/Plant-lin.jl")
   n, m, p, x0, u0, A, B, C, D, states, inputs, outputs = linearized_model()

   using ControlSystemsBase, LinearAlgebra, TOML
   B = reshape(B, n, m)  # one input arrives as a vector
   K = lqr(Continuous, A, B, Matrix(1.0I, n, n), Matrix(1.0I, m, m))

   open("gain.toml", "w") do io
       TOML.print(io, Dict("K" => [K[i, :] for i in axes(K, 1)]))
   end
   println(states)
   ```

6. Press {kbd}`F5`. The REPL prints the states' names in the order of the columns of `K`. The two identity matrices are the weights on the states and the inputs; change them to tune the design.
7. Press {kbd}`Alt A` and go back to Articula.
8. Choose {menu}`Model > Import > Linear model`, choose `gain.toml` as the **File** and press **Import linear model**. A block `gain` appears, with no wires.
9. Drag the signals that measure the states, in the printed order, to the input of `gain`, and drag from its output to the model's input. With more than one state, join them first with a `Multiplex` block from the Library ({kbd}`Ctrl B`).
10. Press {kbd}`Ctrl S`, then {kbd}`Ctrl Shift C`.

## What you see when it worked

The model has a `MatrixGain` block holding −K, so that u = −K x. Press {kbd}`Ctrl R` to simulate the closed loop, then export it as a station ([From a model to a flow](model-to-flow.md)).

## Variations

- **A whole state-space controller:** a TOML file with `A`, `B`, `C` and `D` adds a `StateSpace` block.
- **Watch Julix's values in a flow:** while Julix is open and a station runs on this computer, its session variables show in Simplicial under **From Julix** and can be bound to a block's setting.

## If it doesn't work

- A linearisation may take up to 10 minutes, and fails on a model OpenModelica refuses: check it first.
- The import shows nothing: the file needs a matrix `K`, or `A`, `B`, `C` and `D`.

## See also

- [Export a linear model](pb:articula/guides/share/export-a-linear-model)
- [Add a runtime package](../guides/packages/runtime-package.md)
