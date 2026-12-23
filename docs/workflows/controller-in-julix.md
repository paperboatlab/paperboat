# Design a controller in Julix

Use this to take a model's linear form to Julia, design a state-feedback gain there, and put the gain back into the model. You need Articula and Julix, both on the same folder or hub.

## Steps

1. In Articula, open the model, press {kbd}`Ctrl E` and choose **Linear model**.
2. Set the operating point (parameter changes and the time), keep **Julia** and export. The file is `<model folder>/out/<model>-lin.jl`.
3. Press {kbd}`Alt A` and go to Julix.
4. In a script, `include` the file and call the function it defines to get the matrices `A`, `B`, `C` and `D`.
5. Compute a gain `K` with the control packages you have added.
6. Write it, row by row, to a TOML file:

   ```julia
   using TOML
   open("gain.toml", "w") do io
       TOML.print(io, Dict("K" => [K[i, :] for i in axes(K, 1)]))
   end
   ```

7. Press {kbd}`Alt A` and go back to Articula.
8. Choose {menu}`Model > Import > Linear model` and pick `gain.toml`. Check the preview, then import.
9. Wire the block it adds, a gain with u = −K x, to the states and the input.

## What you see when it worked

The model has a `MatrixGain` block with your gain. Simulate it to see the closed loop, then export it as a station ([From a model to a flow](model-to-flow.md)).

## Variations

- **A whole state-space controller:** a TOML file with `A`, `B`, `C` and `D` adds a `StateSpace` block.
- **Watch Julix's values in a flow:** while Julix is open and a station runs on this computer, its session variables show in Simplicial under **From Julix** and can be bound to a block's setting.

## If it doesn't work

- A linearisation may take up to 10 minutes, and fails on a model OpenModelica refuses: check it first.
- The import shows nothing: the file needs a matrix `K`, or `A`, `B`, `C` and `D`.

## See also

- [Export a linear model](pb:articula/guides/share/export-a-linear-model)
- [Add a runtime package](../guides/packages/runtime-package.md)
