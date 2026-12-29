# Write a Modelica library

A Modelica library that travels in a Paperboat package is installed with one command. It then stands in Articula's **Library** tab beside the Modelica Standard Library, in every folder. This page makes one with a single model, the motor of an arm, and shows how a model uses it and what happens when you change it.

To turn finished `.mo` files into a package with a few clicks, see [[guides/packages/make|Make a package]]. Write the library yourself when it is to grow, or when it lives in a repository.

## The files

```text
servo-parts/
  paperboat-package.toml
  ServoParts/
    package.mo
    package.order
    ArmMotor.mo
```

The folder `ServoParts` is the library. Its `package.mo` gives the name, the version, and the libraries that yours builds on:

```modelica
package ServoParts "Motors and gears of the lab's servo drives"
  annotation(version = "0.1.0", uses(Modelica(version = "4.1.0")));
end ServoParts;
```

Each model is a file of its own, which begins with the name of the library it is in:

```modelica
within ServoParts;
model ArmMotor "The motor of an arm, driven by a voltage"
  parameter Modelica.Units.SI.Inertia J = 0.0023 "Inertia of motor and arm";
  parameter Real k(unit = "N.m/A") = 0.042 "Torque constant";
  parameter Modelica.Units.SI.Resistance R = 8.4 "Resistance of the winding";
  Modelica.Blocks.Interfaces.RealInput u(unit = "V") "Voltage";
  Modelica.Blocks.Interfaces.RealOutput w(start = 0, fixed = true, unit = "rad/s") "Speed";
equation
  J * der(w) = k * (u - k * w) / R;
end ArmMotor;
```

`package.order` lists the models in the order in which the Library shows them, one name in a line.

`paperboat-package.toml` makes the outer folder a [[develop/packages|package]] that brings the library:

```toml
paperboat-package = 1

[package]
name        = "servo-parts"
version     = "0.1.0"
description = "Motors and gears of the lab's servo drives."
alias       = ["motor", "gearbox", "actuator", "drive"]
license     = "MIT"

[[addon]]
kind     = "modelica-library"
name     = "ServoParts"
source   = { path = "ServoParts" }
provides = ["ServoParts.ArmMotor"]
```

The `name` of the add-on is the name of the library in `package.mo`: letters, digits and `_`, with no digit at the start. `provides` lists the models that a search should find, and `alias` other words that people type for the package.

## Install and use it

```text
$ paperboat package check ~/servo-parts
/home/mei/servo-parts/paperboat-package.toml: servo-parts is a good paperboat-package.toml
$ paperboat package install --from ~/servo-parts
adding /home/mei/servo-parts/ServoParts for every folder (omc, network allowed for this step)…
…
ServoParts        0.1.0
installed servo-parts 0.1.0
  modelica-library ServoParts
```

`omc` is the compiler of OpenModelica, which Paperboat runs for Articula. From now on every model can use the motor, in any folder:

```modelica
model Drive "The motor of ServoParts at 1 V"
  ServoParts.ArmMotor motor;
equation
  motor.u = 1;
  annotation(uses(ServoParts(version = "0.1.0")));
end Drive;
```

Open `Drive.mo` in Articula. OpenModelica finds the library by itself, and the notch says that the model is **balanced**: 2 equations for 2 unknowns. `uses` notes the version that the model was written with.

## Release a new version

1. Change the library.
2. Raise the version in `package.mo` and in `paperboat-package.toml`. Both have the same number.
3. Say in `package.mo` from which versions a model needs no change:

   ```modelica
   annotation(version = "0.2.0", conversion(noneFromVersion = "0.1.0"),
     uses(Modelica(version = "4.1.0")));
   ```

4. Run `paperboat package update servo-parts`. It ends with *updated servo-parts 0.1.0 → 0.2.0*, and Articula loads the new version at once.

`Drive`, which still names version 0.1.0, is then checked with 0.2.0. Only one version of your library is installed at a time.

To give it to others, [[develop/package-build|build the package]] into one file or list it in a [[develop/package-index|package index]].

## Where OpenModelica finds libraries

- **Yours:** `paperboat addon add modelica-library Buildings` gets a library of the OpenModelica index, and the package above brings its own. Both lie in one place for all folders, and `paperboat package list omc` lists them.
- **Removed again:** `paperboat addon remove modelica-library Buildings` takes out the version that you added. Another version, which came with a package or from OMEdit, stays.
- **Without a container:** where there is neither Podman nor Docker, the `omc` that is installed on your computer runs. It uses `~/.openmodelica/libraries`, the folder of OMEdit.

## Ask OpenModelica from a program

A program can have a session with `omc` as Articula does. [[develop/api#run-code-from-a-program|This script]] opens one if you write `"runtime": "omc"` in it. A piece of code is one expression of OpenModelica's scripting language:

| You send | You get |
| --- | --- |
| `loadModel(ServoParts)` | `true` |
| `getVersion(ServoParts)` | `"0.2.0"` |
| `getClassNames(ServoParts)` | `{ArmMotor}` |
| `checkModel(ServoParts.ArmMotor)` | `"Check of ServoParts.ArmMotor completed successfully. …"` |

Expressions are answered one after the other, and `omc` can't stop in the middle of one, so an interrupt ends the whole session. The session starts in the folder `/`. Before you build something, change to one it may write to: `cd("/work/out")`.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *its package.mo isn't the package ServoParts* | The add-on and the library have different names. Write the name of `package.mo` in `paperboat-package.toml` |
| *… isn't a Modelica name* | The name has a `-` or begins with a digit |

## See also

- **Topics:** [Install Modelica libraries](pb:articula/guides/organise/manage-libraries), [[guides/packages/make|Make a package]], [[guides/packages/runtime-package|Add a Julia, Python or Modelica package]]
- **Concepts:** [Libraries](pb:articula/concepts/libraries)
- **Reference:** [[develop/packages|The package file]]
- **For developers:** [[develop/examples|Write an example]], [the specification of the runtimes](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md)
