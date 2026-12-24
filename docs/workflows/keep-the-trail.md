# Keep the trail in a note

A few weeks later nobody remembers why a gain is 0.418. In this example you write it down in Malachite. One note holds the model, the script, a measurement and the flow, shows each file as it is now, and runs the script.

> [!note] Picture: paperboat-keep-the-trail-result
> **Shows:** the finished note.
> **State:** the files of this page in the hub **Furuta Lab**; the note `arm-motor.md` open in Malachite and run once with Ctrl Shift Enter; scrolled so that the figure with the measured points and, below it, the drawing of the flow are in view.
> **Place:** here, at the top. Also in index.md, table *Featured examples*, column 3; workflows/index.md, the table of examples, column 3.
> **Crop:** 16:10, the whole window.
> **Alt:** A Malachite note with a figure of measured points on the curve of the model, and the drawing of a flow.
> **Caption:** The note computes with the measurement and draws the flow as it is saved.

## Before you start

You need Malachite, and the hub of the first two examples, with `ArmMotor.mo`, `design.jl` and `speed.psf`. Add a measurement: the speed of the motor on the bench, after 0.5 V was switched on. It goes into the folder `data` as `step.csv`.

> [!example]- The file data/step.csv
>
> ```text
> t,w
> 0.00,0.00
> 0.25,2.40
> 0.50,4.38
> 0.75,5.81
> 1.00,6.98
> 1.25,7.85
> 1.50,8.65
> 1.75,9.34
> 2.00,9.73
> 2.25,10.14
> 2.50,10.35
> 2.75,10.58
> 3.00,10.73
> 3.25,10.70
> 3.50,11.03
> 3.75,11.09
> 4.00,11.15
> 4.25,11.01
> 4.50,11.04
> 4.75,11.15
> 5.00,11.22
> ```

## 1. Start the note

Open the hub in Malachite, press {kbd}`Ctrl N`, type `Arm motor` and press {kbd}`Enter`. Below the title, write down what the motor is for: *The arm should reach 10 rad/s in half a second.*

## 2. Put the files in it

Type `![[` on an empty line, then the first letters of a file, and press {kbd}`Enter` when it is chosen. Do that for the four files, with a heading or a sentence before each:

| File | What the note shows |
| --- | --- |
| `ArmMotor.mo` | The name of the model and its description, with **Open in Articula** |
| `design.jl` | A card with **Run**. The code is folded under **Source** |
| `data/step.csv` | A plot of the measurement |
| `speed.psf` | The blocks and wires of the flow, with **Open in Simplicial** |

The note holds links, no copies. Change the flow in Simplicial, and the note shows the changed flow.

## 3. Run the script in it

Press **Run** on the card of `design.jl`. Malachite starts Julia for the notes of this hub, which takes a while the first time, and runs the script in its own folder. Below the card appear the two printed lines and the figure:

```text
kp = 0.418, ki = 1.15
largest speed: 10.9 rad/s
```

They are kept with the hub, so the note opens with them the next time. When somebody changes `design.jl`, in Julix or anywhere else, the card says *stale · file changed* until you press **Rerun**. A result in the note can't quietly be older than its script.

## 4. Compare the model with the motor

A note can compute, too. Type `/julia` on an empty line, press {kbd}`Enter`, and write this *cell*:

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

Press {kbd}`Ctrl Enter`. The cell never defines `a`, `b` or `Figure`. It has them from the card above, because the scripts and cells of a hub share one Julia session.

![[bench.csv]]

*The measured speed in rad/s after 0.5 V was switched on, and what the model says.*

The points lie on the curve for the first two seconds and end below it: 11.2 rad/s where the model says 11.8. Write down what you make of that, right below the figure: *The friction of the bearings is missing from the model. The integral part of the controller makes up for it.*

{kbd}`Ctrl Shift Enter` runs everything in the note from top to bottom, which shows whether the story still holds after a change.

> [!example]- The whole note
> Malachite puts a few lines with the date and the author above this text.
>
> ````markdown
> # Arm motor
>
> The motor that turns the arm of the rotary pendulum.
> The arm should reach 10 rad/s in half a second.
>
> ## The model
>
> The voltage $u$ drives the arm, with the inertia $J$,
> through a winding with the resistance $R$:
>
> $$J\,\dot w = \frac{k}{R}\,(u - k\,w)$$
>
> ![[ArmMotor.mo]]
>
> ## The controller
>
> The script makes the loop as fast as $\omega$ = 5 rad/s
> and writes the gains to `gains.toml`.
>
> ![[design.jl]]
>
> ## Does the model fit the motor?
>
> On the bench the motor got 0.5 V from rest. The speed:
>
> ![[data/step.csv]]
>
> ```julia
> using DelimitedFiles
> data = readdlm("data/step.csv", ','; skipstart = 1)
> t, w = data[:, 1], data[:, 2]
> model = @. -b / a * 0.5 * (1 - exp(a * t))
>
> fig = Figure(size = (640, 300))
> ax = Axis(fig[1, 1]; xlabel = "t (s)", ylabel = "w (rad/s)")
> scatter!(ax, t, w; label = "measured")
> lines!(ax, t, model; label = "model")
> axislegend(ax; position = :rb)
> fig
> ```
>
> The friction of the bearings is missing from the model.
> The integral part of the controller makes up for it.
>
> ## The loop
>
> ![[speed.psf]]
> ````

## 5. See how it came about

The project is a hub, so each save of the note, the script, the model and the flow is a version. In the panel **Links** at the right, **Versions** lists those of the note, and **Whole hub** those of all files together. **Restore** brings one back. [[guides/hubs/history|Go back to an earlier version]] shows it from the start.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *UndefVarError: `a` not defined* below the cell | The script's card hasn't run in this session yet. Press **Run** on the card, then run the cell. |
| The card of the script fails at `include` | `out/ArmMotor-lin.jl` is missing. Articula writes it, as in [[workflows/controller-in-julix\|Design a controller in Julix]]. |
| *Package JulixPlot not found* | The plotting package comes with Julix. Install Julix, or the package by itself: `paperboat package install julixplot`. |

## See also

- **Topics:** [Show results in a note](pb:malachite/guides/see-results/show-results-in-a-note), [Run a script from a note](pb:malachite/guides/run/run-a-script), [[guides/hubs/share|Share a hub]]
- **Concepts:** [[concepts/hubs|Hubs]], [Cells and sessions](pb:malachite/concepts/cells-and-sessions)
- **Examples:** [[workflows/model-to-flow|Run a model from Articula in a flow]]
