# Run a model from Articula in a flow

You describe a motor by its equation in Articula, and a controller built from blocks in Simplicial brings it to its speed. The motor turns the arm of a rotary pendulum. The other two examples go on with it.

> [!note] Picture: paperboat-model-to-flow-result
> **Shows:** the finished flow after a run: the blocks above, the plot of the wanted and the real speed below.
> **State:** the files of this page in the hub **Furuta Lab**; `speed.psf` open in Simplicial, run once with Ctrl R; the view **Commander**, the Station panel hidden, so that the Flow has the whole width; the flow fitted into its panel; nothing selected.
> **Place:** here, at the top. Also in index.md, table *Featured examples*, column 1; workflows/index.md, the table of examples, column 1; tutorials/index.md, table *Tutorials*, column 3.
> **Crop:** 16:10, the whole window.
> **Alt:** Simplicial with a flow of a step, a controller and the motor from Articula, and a plot of its speed.
> **Caption:** The block ArmMotor is Articula's model. Simplicial drives it and plots its speed.

## Before you start

You need the apps Articula and Simplicial, and Podman or Docker, which build the model into a program. Make a [[guides/hubs/create|hub]] for the project, here **Furuta Lab**, and open it in Articula. An ordinary folder does as well.

## 1. Write the model

Press {kbd}`Ctrl N`, type `ArmMotor` and press {kbd}`Enter`. Choose **Text** above the model and replace what is there:

```modelica
model ArmMotor "DC motor that turns the arm of a rotary pendulum"
  parameter Real R = 8.4 "Resistance of the winding in Ohm";
  parameter Real k = 0.042 "Torque in N.m per ampere";
  parameter Real J = 0.00023 "Inertia of arm and rotor in kg.m2";
  Modelica.Blocks.Interfaces.RealInput u "Voltage in V";
  Modelica.Blocks.Interfaces.RealOutput w(start = 0, fixed = true) "Speed of the arm in rad/s";
equation
  J * der(w) = k * (u - k * w) / R;
end ArmMotor;
```

The voltage `u` goes in and the speed `w` comes out. The faster the motor turns, the more voltage it makes against yours, `k * w`, and what is left drives the arm.

Press {kbd}`Ctrl S`, then {kbd}`Ctrl Shift C`. The check answers *0 errors · 0 warnings*.

## 2. Export it as a station

A *station* is a file that holds a model as a finished program, for Simplicial to run.

1. Press {kbd}`Ctrl E`.
2. Choose **Station** under **For Paperboat**.
3. Press **Export station**.

> [!note] Picture: paperboat-model-to-flow-export
> **Shows:** the export of the model as a station.
> **State:** Articula on the hub **Furuta Lab** with `ArmMotor.mo` open; Ctrl E pressed, **Station** chosen under **For Paperboat**.
> **Crop:** the dialog.
> **Alt:** Articula's export dialog with Station chosen, and the file it writes.
> **Caption:** The export writes one file, `stations/arm-motor.pst`.

Articula has the program built in a container, which takes a minute the first time. Then it says *Exported stations/arm-motor.pst*.

## 3. Open it in Simplicial

In Articula's **Files**, open the folder `stations`, click `arm-motor.pst` and press **Open in Simplicial**. The window turns into Simplicial, still on the same hub.

The station comes with a flow to start from: a Step of 1 V, the motor and a Graph. Press {kbd}`Ctrl R` and choose **Commander** at the top right, which shows the plots below the flow. The Graph ends at 23.8 rad/s, the speed at which the motor makes 1 V itself: 1/0.042.

## 4. Build the controller

The arm should turn at 10 rad/s, whatever voltage that takes. This flow compares the wanted speed with the real one and sets the voltage from the difference:

![[speed.psf]]

1. Double-click the Step and set its **value** to `10`. It is now the speed you want, in rad/s.
2. Double-click the empty canvas, type `sum` and press {kbd}`Enter`. Add a PID the same way.
3. Click the Graph, press {kbd}`Delete`, and add a Scope in its place.
4. Set the values of the table.
5. Draw the wires of the picture: drag from an output to an input. The wire from the PID to the motor replaces the one from the Step.

| Block | Setting | Value | What it does |
| --- | --- | --- | --- |
| Sum | **signs** | `+-` | The wanted speed minus the real one |
| PID | **kp** | `0.1` | Volts for each rad/s that is missing |
| PID | **ki** | `0.1` | Volts that add up for as long as speed is missing |

Press {kbd}`Ctrl R`. The arm passes 9 rad/s one second after the step and settles at 10. Save the flow with {kbd}`Ctrl S` as `speed.psf`.

> [!example]- The file speed.psf
> Instead of building the flow, you can save this text as `speed.psf` in the hub and open it in Simplicial.
>
> ```json
> {
>   "paperboat": 1,
>   "station": { "name": "arm-motor", "version": "0.1.0", "path": "stations/arm-motor.pst" },
>   "flow": {
>     "nodes": [
>       { "id": "step-1", "type": "step", "pos": [0, -70], "params": { "value": 10, "at": 1 } },
>       { "id": "sum-1", "type": "sum", "pos": [220, 40], "params": { "signs": "+-" } },
>       { "id": "pid-1", "type": "pid", "pos": [420, 40], "params": { "kp": 0.1, "ki": 0.1 } },
>       { "id": "arm-motor-1", "type": "arm-motor", "pos": [640, 40] },
>       { "id": "scope-1", "type": "scope", "pos": [900, -62] }
>     ],
>     "edges": [
>       { "from": ["step-1", "y"], "to": ["sum-1", "a"] },
>       { "from": ["sum-1", "y"], "to": ["pid-1", "e"] },
>       { "from": ["pid-1", "u"], "to": ["arm-motor-1", "u"] },
>       { "from": ["arm-motor-1", "w"], "to": ["sum-1", "b"] },
>       { "from": ["step-1", "y"], "to": ["scope-1", "a"] },
>       { "from": ["arm-motor-1", "w"], "to": ["scope-1", "b"] }
>     ]
>   },
>   "run": { "duration": 6 }
> }
> ```

## 5. Try a heavier arm

The parameters of the model came along. Choose **Navigator** and press {kbd}`Alt 1`: the **Station** page shows the motor with `R`, `k` and `J`. Set `J` to `0.00046`, twice the inertia, and run again.

![[heavier-arm.csv]]

*The speed of the arm in rad/s: the wanted speed, the motor as it was, and with twice the inertia.*

The arm now takes 1.3 s to pass 9 rad/s, and swings on to 10.9 before it comes back. The controller is no longer a good match. [[workflows/controller-in-julix|Design a controller in Julix]] computes a better one.

That change belongs to this flow only. To change the motor itself, edit the model in Articula and export it to the same file again. The flow stays as it is.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *the station isn't packed: …* | The program couldn't be built, and the message says why. Podman or Docker must be installed. |
| *Waiting for the station* | The first start unpacks the file and takes a few seconds. If it stays, start the station once more from the **Stations** page of the Launcher. |
| The plot stays at 0 | A wire is missing. Compare your flow with the picture above. |

## See also

- **Topics:** [Export a station](pb:articula/guides/share/export-a-station), [Add and wire blocks](pb:simplicial/guides/write/add-and-wire-blocks), [[guides/launcher/stations|Manage stations]]
- **Examples:** [[workflows/controller-in-julix|Design a controller in Julix]], [Control a model in Simplicial](pb:articula/tutorials/station-for-simplicial)
- **Concepts:** [Flows and stations](pb:simplicial/concepts/flows-and-stations)
