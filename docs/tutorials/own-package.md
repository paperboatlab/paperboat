# A package of your own

In this tutorial you write a Julia function, make it a package and use it from another folder. It takes about ten minutes. You need Julix.

## Write the function

1. Open a folder in Julix.
2. Make a new script `steps.jl` with:

   ```julia
   step(t, t0) = t >= t0 ? 1.0 : 0.0
   ```

3. Save it.

## Make the package

1. In a terminal, in the folder, run:

   ```sh
   paperboat package make my-steps steps.jl --license MIT
   paperboat package install --from my-steps
   ```

2. The package is installed for you, in every folder.

## Use it

1. Open another folder in Julix.
2. Type `using MySteps` and `step(2, 1)`, and run.

A package named `my-steps` becomes the Julia module `MySteps`. If `step(2, 1)` is not found, call it as `MySteps.step(2, 1)`.

## Share it

```sh
paperboat package pack my-steps
```

This writes `my-steps-0.1.0.pbpkg`, one file to send. The receiver installs it with [Install from Git or disk](../guides/packages/from-git-or-disk.md).

## See also

- [Make a package](../guides/packages/make.md)
- [Writing a package](../develop/packages.md)
