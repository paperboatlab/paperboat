# Make a package of your own

You write a small Julia function in one project, turn it into a package, and use it in another project. It takes about ten minutes.

> [!note] Picture: paperboat-own-package-result
> **Shows:** the package used from another folder.
> **State:** Julix on the folder `tank-test`, its script `tank.jl` of this page run with F5; the REPL shows the rise time.
> **Place:** here, at the top. Also in tutorials/index.md, table *Tutorials*, column 2.
> **Crop:** 16:10, the whole window.
> **Alt:** Julix with a script that starts with using StepTools, and the rise time 3.07 in the REPL.
> **Caption:** The function `rise_time` comes from the package. The folder has only this one script.

## Before you start

You need [[guides/install/add-an-app|Julix]], and two empty folders, here `step-tools` and `tank-test`.

## 1. Write the function

The *rise time* says how fast something answers: the time from 10 % to 90 % of its last value.

Open the folder `step-tools` in Julix. Press {kbd}`Ctrl N`, name the script `rise.jl`, and write:

```julia
"The time a step response `y(t)` takes from 10 % to 90 % of its last value."
function rise_time(t, y)
    from = findfirst(>=(0.1 * y[end]), y)
    to = findfirst(>=(0.9 * y[end]), y)
    t[to] - t[from]
end
```

Save it with {kbd}`Ctrl S`. The words above the function are its help text, which goes into the package too.

## 2. Make the package

1. In **Files**, right-click `rise.jl` and choose **Make a package from these…**.
2. Type `step-tools` as the **Name**. Under **It becomes** stands `StepTools`, the name for Julia.
3. Under **Where**, press **Choose…** and pick a folder for your packages, here `packages` in the home folder.
4. Leave **Install it for me now** on, and press **Make package**.

The notification says *Making step-tools* and, when it is done, that the package is installed. That takes up to a minute, because Julia prepares the package.

Your script stays where it is. The package has a copy of it, in a folder `step-tools` at the place you chose.

## 3. Use it somewhere else

Open the folder `tank-test`, press {kbd}`Ctrl N`, name the script `tank.jl`, and write:

```julia
using StepTools

t = 0:0.01:10
y = 5 .* (1 .- exp.(-t ./ 1.4))   # the level of a tank in cm, after a step

rise_time(t, y)
```

Press {kbd}`F5`. The REPL shows the rise time in seconds:

```text
3.0700000000000003
```

The package works in every folder and in Malachite's notes, without a copy of the script.

## 4. Improve it

Add a second function to the copy in the package. Open `julia-package/rise.jl` in the folder of the package and write below the first:

```julia
"How far a step response `y` goes over its last value, in percent."
overshoot(y) = 100 * (maximum(y) / y[end] - 1)
```

Then open `paperboat-package.toml`, which lies in the folder of the package itself, and raise the version from `0.1.0` to `0.2.0`. In a terminal, bring it into your apps:

```text
$ paperboat package update step-tools
…
updated step-tools 0.1.0 → 0.2.0
```

A session that was open keeps the old version. Choose {menu}`Kernel > Restart the Julia session`, and `overshoot(y)` is there.

## 5. Give it to a colleague

```text
$ paperboat package pack ~/packages/step-tools --to ~/packages
packed step-tools 0.2.0 → /home/mei/packages/step-tools-0.2.0.pbpkg
```

That one file is the package. Whoever gets it installs it on the **Packages** page of the Launcher: press the plus, choose **Install from…** and pick the file.

## See also

- **Topics:** [[guides/packages/make|Make a package]], [[guides/packages/from-git-or-disk|Install a package from Git or disk]], [Use a Julia package](pb:julix/guides/run/use-a-package)
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **For developers:** [[develop/packages|The package file]], to put a package into an index
