# Run a model from Articula in a flow

Use this to run an Articula model as a block in a Simplicial flow. You need Articula and Simplicial installed, and podman or docker, which builds the station.

> [!note] Picture: paperboat-model-to-flow-result
> **Shows:** the finished flow, running.
> **State:** the files of this page in the hub **Furuta Lab**; `arm-motor/speed.psf` open in Simplicial and run for ten seconds; the Board with the plot of the speed and the knob for the set point beside the Flow.
> **Place:** here, at the top. Also in index.md, table *Featured examples*, column 1; workflows/index.md, the table of examples, column 1; tutorials/index.md, table *Tutorials*, column 3.
> **Crop:** 16:10, the whole window.
> **Alt:** Simplicial with a flow of a step, the motor from Articula and a plot of its speed.
> **Caption:** The motor is Articula's model. Simplicial drives it and plots its speed.

> [!note] Picture: paperboat-model-to-flow-export
> **Shows:** the export of the model as a station.
> **State:** Articula on `arm-motor/ArmMotor.mo`; Ctrl E pressed, Station chosen under For Paperboat.
> **Crop:** the dialog.
> **Alt:** Articula's export dialog with Station chosen and the parameters that go with it.
> **Caption:** The export writes one file, which Simplicial opens.

## Steps

1. In Articula, open the model. If it has no inputs or outputs yet, press {kbd}`Ctrl B`, choose the **Library** tab, drag a `RealInput` and a `RealOutput` onto the diagram and wire them to the model's parts.
2. Press {kbd}`Alt V` and open the **paperboat** tab. Under **Parameters passed to Paperboat**, turn on each parameter you want to change in the flow, then choose **Save pins**.
3. Press {kbd}`Ctrl S`, then {kbd}`Ctrl Shift C`, and fix what the check reports.
4. Press {kbd}`Ctrl E`, choose **Station** under **For Paperboat** and press **Export station**. The file is `stations/<model>.pst`, the model's name in lower case (`stations/mass-spring.pst` for `MassSpring`).
5. Press {kbd}`Alt A` and choose Simplicial.
6. Choose {menu}`File > Open file…` and pick the `.pst`. Its station opens on a starting flow.
7. Press {kbd}`Alt 2` to show the Flow. To add a block, press {kbd}`/`, type part of its name and press {kbd}`Enter`. Drag from an output port to an input port to wire it.
8. Press {kbd}`Ctrl R`.

## What you see when it worked

The flow runs with the model's behaviour, and the parameters you turned on are properties of the station's object.

## Variations

- **A linear model:** choose **Linear station** to export the model linearised at an operating point.
- **Try it before writing a file:** the notch's **⋯** menu in Articula has **Start in Simplicial** and then **Open in Simplicial**.
- **Without Articula's menu:** the file appears on the Launcher's **Stations** page and in Simplicial.

## If it doesn't work

- The export names what a station cannot take; change the model ([Articula's station export](pb:articula/reference/export-station)).
- The module cannot be built: install podman or docker.

## See also

- [Export a station](pb:articula/guides/share/export-a-station)
- [Manage stations](../guides/launcher/stations.md)
