# Design a controller in Julix

In [[workflows/model-to-flow|Run a model from Articula in a flow]] the gains of the controller were a guess. Here a script computes them from the model. The flow takes them from the running script, and a small file carries them back into Articula.

> [!note] Picture: paperboat-controller-in-julix-result
> **Shows:** the script and the step response of the controlled motor.
> **State:** the files of this page in the hub **Furuta Lab**; `design.jl` open in Julix and run with F5; its figure in the Figure panel, wide enough for the legend; `kp` and `ki` in view in the Workspace.
> **Place:** here, at the top. Also in index.md, table *Featured examples*, column 2; workflows/index.md, the table of examples, column 2.
> **Crop:** 16:10, the whole window.
> **Alt:** Julix with the design script and a figure: the speed of the motor with the controller and with a constant voltage.
> **Caption:** With the controller, the arm is at its speed after a quarter of a second.

## Before you start

You need Articula, Simplicial and Julix, and the files of the first example in one hub or folder: `ArmMotor.mo`, `stations/arm-motor.pst` and `speed.psf`.

## 1. Get the motor as matrices

A controller is designed from a *linear model*: matrices that say how the states change with the states and the inputs. Articula computes them.

1. Open `ArmMotor` in Articula and press {kbd}`Ctrl E`.
2. Choose **Linear model**. Leave the language on **Julia**.
3. Press **Export linear model**.

This writes `out/ArmMotor-lin.jl`, a Julia function that returns the matrices. For the motor each has a single number:

```julia
  local A = [-0.9130434782608697]

  local B = [21.73913043478261]
```

In words: the speed $w$ changes by $\dot w = a\,w + b\,u$, with $a = -0.913$ and $b = 21.7$.

## 2. Compute the gains

The controller of the flow gives the voltage $u = k_p\,(r - w) + k_i \int (r - w)\,dt$ for a wanted speed $r$. Put into the equation of the motor, it makes a loop with the polynomial

$$s^2 + (b\,k_p - a)\,s + b\,k_i.$$

A loop that is as fast as $\omega$ and has the damping $\zeta$ has $s^2 + 2\zeta\omega\,s + \omega^2$. Compare the two, and the gains are

$$k_p = \frac{2\zeta\omega + a}{b}, \qquad k_i = \frac{\omega^2}{b}.$$

Open the same hub in Julix, press {kbd}`Ctrl N`, name the script `design.jl` and paste this into it:

```julia
# The gains of the speed controller, from the linear model of the motor
using JulixPlot, LinearAlgebra, TOML

include("out/ArmMotor-lin.jl")
A, B = linearized_model()[6:7]
a, b = A[1], B[1]            # the motor: dw/dt = a*w + b*u

ω, ζ = 5.0, 1.0              # how fast the loop is, in rad/s, and how well damped
kp = (2ζ * ω + a) / b
ki = ω^2 / b
println("kp = ", round(kp; digits = 3), ", ki = ", round(ki; digits = 3))

open("gains.toml", "w") do io
    TOML.print(io, Dict("kp" => kp, "ki" => ki))
end

# A step to 10 rad/s; the states of the loop are the speed and the integral of the error
M = [a-b*kp b*ki; -1 0]
N = [b * kp, 1]
ts = 0:0.01:4
controlled = [10 * (M \ ((exp(M * t) - I) * N))[1] for t in ts]
constant = [10 * (1 - exp(a * t)) for t in ts]
println("largest speed: ", round(maximum(controlled); digits = 1), " rad/s")

fig = Figure()
ax = Axis(fig[1, 1]; title = "Speed of the arm", xlabel = "t (s)", ylabel = "w (rad/s)")
lines!(ax, ts, constant; label = "constant voltage", color = :gray)
lines!(ax, ts, controlled; label = "with the controller")
axislegend(ax; position = :rb)
fig
```

Press {kbd}`F5`. The REPL shows:

```text
kp = 0.418, ki = 1.15
largest speed: 10.9 rad/s
```

The figure compares two ways to bring the arm to 10 rad/s. A constant voltage needs two and a half seconds for the first 9 rad/s. The controller needs 0.18 s, goes over the mark by 9 % and is steady after one second.

## 3. Use them in the flow

While Julix is open, Simplicial sees the variables of its session. Open `speed.psf` in Simplicial and look at the **Variables** card at the right: `kp` and `ki` stand under **From Julix**.

1. Double-click the PID.
2. Click the value of **kp**, type `kp` and press {kbd}`Enter`. Do the same with **ki**.
3. Press {kbd}`Ctrl R`.

> [!note] Picture: paperboat-controller-in-julix-variable
> **Shows:** a block of the flow that takes its gains from Julix.
> **State:** Julix open on the hub with `design.jl` run; Simplicial on `speed.psf`, view **Navigator**, page Flow; the PID double-clicked, its settings `kp` and `ki` bound to the variables of the same names; the Variables card with **From Julix** at the right.
> **Labels:** 1 the settings that name a variable, 2 the values from Julix.
> **Crop:** the Flow from the Sum to the right, with the Variables card.
> **Alt:** Simplicial with the card of the PID open, its gains named kp and ki, and the list From Julix with their values.
> **Caption:** The PID names the variables. Their values come from the script's last run.

Now the design and the flow go together. Change `ω` to `8.0` in the script, press {kbd}`F5`, and run the flow again: the PID has the new gains, 0.694 and 2.94, and the arm is steady after two thirds of a second. It also starts with 7 V instead of 4 V, which a real supply has to give.

![[gains.csv]]

*Three runs of the flow, in rad/s: with the guess of the first example, and with the gains of both designs.*

The flow keeps the names, not the values. To make it work without Julix, type the two numbers into the PID.

## 4. Take them back into the model

The script also wrote `gains.toml`:

```toml
kp = 0.418
ki = 1.15
```

In Articula, make a model `SpeedLoop` with {kbd}`Ctrl N`, and give it this text. It is the motor with its controller, and the gains are still the old guess:

```modelica
model SpeedLoop "The motor with its speed controller"
  parameter Real kp = 0.1 "Volts for each rad/s that is missing";
  parameter Real ki = 0.1 "Volts for each rad/s that has been missing for a second";
  parameter Real r = 10 "Wanted speed in rad/s";
  ArmMotor motor;
  Real q(start = 0, fixed = true) "Integral of the error";
equation
  der(q) = r - motor.w;
  motor.u = kp * (r - motor.w) + ki * q;
end SpeedLoop;
```

Choose {menu}`Model > Import > Parameters…` and the file `gains.toml`. The dialog puts the old values beside the new ones, 0.1 → 0.418 and 0.1 → 1.15. Press **Import parameters**, then {kbd}`Ctrl R`. The plot of `motor.w` has the same peak of 10.9 rad/s as the script's figure.

The motor of this example is linear, so model and script agree. With a pendulum on the arm they don't, and the model shows how far the design holds.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *opening file "…/out/ArmMotor-lin.jl": No such file or directory* | Export the linear model first, and keep `design.jl` in the top folder, beside `out`. |
| **From Julix** isn't there | Julix is closed, or the script hasn't run since it was opened. |
| The run fails with *unknown variable "kp"* | The same: open Julix and run the script, or type numbers into the PID. |

## See also

- **Topics:** [Export a linear model](pb:articula/guides/share/export-a-linear-model), [Use variables](pb:simplicial/guides/write/use-variables), [Import parameters and data](pb:articula/guides/share/import-data)
- **Examples:** [[workflows/keep-the-trail|Keep the trail in a note]], [Balance a cart-pole from a script](pb:julix/tutorials/balance-a-cart-pole)
- **Concepts:** [[concepts/sessions|Sessions]]
