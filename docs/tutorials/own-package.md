# A package of your own

In this tutorial you write a Julia function, make it a package and use it from another folder. It takes about ten minutes. You need Julix, and two empty folders: this page calls them `steps-work` and `steps-try`.

## Write the function

1. In Julix, press {kbd}`Ctrl Shift O` and choose `steps-work`.
2. Press {kbd}`Ctrl N`, type `steps.jl` as the **Name** and press **Create**.
3. Replace what is in the new script with this line:

   ```julia
   unit_step(t, t0) = t >= t0 ? 1.0 : 0.0
   ```

4. Press {kbd}`Ctrl S`.

The name is `unit_step` because Julia already has a function called `step`.

## Make the package

1. In a terminal, go to `steps-work`.
2. Run:

   ```sh
   paperboat package make my-steps steps.jl --license MIT
   paperboat package install --from my-steps
   ```

The package is installed for you, in every folder.

## Use it

1. In Julix, press {kbd}`Ctrl Shift O` and choose `steps-try`.
2. In the REPL's input, type `using MySteps` and press {kbd}`Enter`.
3. Type `unit_step(2, 1)` and press {kbd}`Enter`.

The REPL shows `1.0`. A package named `my-steps` becomes the Julia module `MySteps`, which exports the functions your files define.

## Share it

```sh
paperboat package pack my-steps
```

Run it in `steps-work`. It writes `my-steps-0.1.0.pbpkg`, one file to send. The receiver installs it with [Install from Git or disk](../guides/packages/from-git-or-disk.md).

## See also

- [Make a package](../guides/packages/make.md)
- [Writing a package](../develop/packages.md)
