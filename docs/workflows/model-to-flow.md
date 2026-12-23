# From a model to a flow

Use this to run an Articula model as a block in a Simplicial flow. You need Articula and Simplicial installed, and podman or docker, which builds the station.

## Steps

1. In Articula, open a model or a block. Give it inputs and outputs, and Paperboat parameters for what you want to change in the flow.
2. Check it, so that it is balanced.
3. Press {kbd}`Ctrl E`, choose **Station** under **For Paperboat**, and keep the path `stations/<model>.pst`.
4. Export.
5. Open the notch's **⋯** menu and choose **Start in Simplicial**, then **Open in Simplicial**.
6. In a flow of your own, add the station's block and wire it.

## What you see when it worked

The block runs with the model's behaviour, and its parameters are properties of the station's object.

## Variations

- **Several models at one operating point:** choose **Linear station** to export the model linearised.
- **Without Articula's menu:** the file appears on the Launcher's **Stations** page and in Simplicial.

## If it doesn't work

- The export names what a station cannot take; change the model ([Articula's station export](pb:articula/reference/export-station)).
- The module cannot be built: install podman or docker.

## See also

- [Export a station](pb:articula/guides/share/export-a-station)
- [Manage stations](../guides/launcher/stations.md)
