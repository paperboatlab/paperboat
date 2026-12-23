# From a model to a flow

Use this to run an Articula model as a block in a Simplicial flow. You need Articula and Simplicial installed, and podman or docker, which builds the station.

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

- **Several models at one operating point:** choose **Linear station** to export the model linearised.
- **Try it before writing a file:** the notch's **⋯** menu in Articula has **Start in Simplicial** and then **Open in Simplicial**.
- **Without Articula's menu:** the file appears on the Launcher's **Stations** page and in Simplicial.

## If it doesn't work

- The export names what a station cannot take; change the model ([Articula's station export](pb:articula/reference/export-station)).
- The module cannot be built: install podman or docker.

## See also

- [Export a station](pb:articula/guides/share/export-a-station)
- [Manage stations](../guides/launcher/stations.md)
