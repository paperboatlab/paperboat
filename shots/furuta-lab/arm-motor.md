# Arm motor

The motor that turns the arm of the rotary pendulum.
The arm should reach 10 rad/s in half a second.

## The model

The voltage $u$ drives the arm, with the inertia $J$,
through a winding with the resistance $R$:

$$J\,\dot w = \frac{k}{R}\,(u - k\,w)$$

![[ArmMotor.mo]]

## The controller

The script makes the loop as fast as $\omega$ = 5 rad/s
and writes the gains to `gains.toml`.

![[design.jl]]

## Does the model fit the motor?

On the bench the motor got 0.5 V from rest. The speed:

![[data/step.csv]]

```julia
using DelimitedFiles
data = readdlm("data/step.csv", ','; skipstart = 1)
t, w = data[:, 1], data[:, 2]
model = @. -b / a * 0.5 * (1 - exp(a * t))

fig = Figure(size = (640, 300))
ax = Axis(fig[1, 1]; xlabel = "t (s)", ylabel = "w (rad/s)")
scatter!(ax, t, w; label = "measured")
lines!(ax, t, model; label = "model")
axislegend(ax; position = :rb)
fig
```

The friction of the bearings is missing from the model.
The integral part of the controller makes up for it.

## The loop

![[speed.psf]]
