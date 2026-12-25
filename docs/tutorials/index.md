# Tutorials and examples

Worked examples to type along, and finished ones to open and change.

A tutorial takes you from an empty folder to a result, with everything you type on the page. An example is finished work to look at, run and change: it opens read-only in its app, and one key copies it into a folder of yours. [[guides/packages/examples|Open an example]] shows how.

## Tutorials

```toctree hidden
[[tutorials/hub-with-history]]
[[tutorials/own-package]]
```

| ![The History tab with three versions of a note, the newest one restored from the first.](../shots/paperboat-hub-with-history-result-light.webp) |  | ![Simplicial with a flow of a step, a controller and the motor from Articula, and a plot of its speed.](../shots/paperboat-model-to-flow-result-light.webp) |
| --- | --- | --- |
| **[[tutorials/hub-with-history\|Make a hub and go back in its history]]** | **[[tutorials/own-package\|Make a package of your own]]** | **[[workflows/index\|Work across apps]]** |
| Write a note, spoil it, and bring the good version back. | Turn a Julia function into a package, and use it in another project. | Three examples that follow one motor from the model to the flow, the controller and the note. |

## Examples

Paperboat fetches these by itself. Press {kbd}`Ctrl K` in the app that the table names, and type the name of the example. Packages can bring more.

> [!note] Picture: paperboat-examples-cart-pole
> **Shows:** the example 02 Cart-Pole running in Simplicial, with its Board.
> **State:** `paperboat example open` with the example 02 Cart-Pole; its station started and run for about five seconds, the pole upright; the Board shown.
> **Place:** table *Examples*, first row of pictures, column 1. Also in apps/index.md, the table of apps, first row of pictures, column 1; and in apps/simplicial.md below the first paragraph of text, with the caption *The example 02 Cart-Pole: a controller keeps the pole upright while you change its gains.*
> **Crop:** the whole window, which is 16:10.
> **Alt:** Simplicial with the cart-pole on its Board: the cart, the pole and plots of the angle and the force.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-examples-julixplot
> **Shows:** the example 03 JulixPlot in Julix, with a figure of two axes.
> **State:** the example 03 JulixPlot opened in Julix and run with F5; the figure with the fit and the cost surface shown large beside the script.
> **Place:** table *Examples*, first row of pictures, column 2. Also in apps/index.md, the table of apps, second row of pictures, column 1; and in apps/julix.md below the first paragraph of text, with the caption *The example 03 JulixPlot: a model fitted to measured points, with the surface the fit searched.*
> **Crop:** the whole window, which is 16:10.
> **Alt:** Julix with a script and its figure: measured points with the fitted curve, and a surface in 3D.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-examples-double-pendulum
> **Shows:** the example 05 Double pendulum in Articula, with its 3D view.
> **State:** the example 05 Double pendulum opened in Articula and simulated; the 3D view beside the diagram, the pendulum in the middle of its swing.
> **Place:** table *Examples*, first row of pictures, column 3. Also in apps/index.md, the table of apps, first row of pictures, column 2; and in apps/articula.md below the first paragraph of text, with the caption *The example 05 Double pendulum: two bodies on two joints, simulated and drawn in 3D.*
> **Crop:** the whole window, which is 16:10.
> **Alt:** Articula with the diagram of a double pendulum and the pendulum drawn in 3D.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-examples-tank-lab
> **Shows:** the example Tank Lab in Malachite, on a note with a picture, a table and a run cell.
> **State:** the example Tank Lab opened in Malachite; the note `projects/tank-level/tank-level.md` open, scrolled so that the photo of the rig and a cell with its result are both in view.
> **Place:** table *Examples*, second row of pictures, column 1. Also in apps/index.md, the table of apps, second row of pictures, column 2; and in apps/malachite.md below the first paragraph of text, with the caption *The example Tank Lab: a lab notebook with a photo of the rig, a table and code that ran.*
> **Crop:** the whole window, which is 16:10.
> **Alt:** Malachite with a lab note: a photo of a water tank, a table and a cell with its output.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-examples-my-hub
> **Shows:** the example My Hub in Malachite, on its note about the guitar pedal.
> **State:** the example My Hub opened in Malachite; the note `pedal/pedal.md` open, with the drawing of the model and the flow in view.
> **Place:** table *Examples*, second row of pictures, column 2.
> **Crop:** the whole window, which is 16:10.
> **Alt:** Malachite with a note that shows a model and a flow of a tone filter.
> **Caption:** none here, the table has the words.

> [!note] Picture: paperboat-examples-robot
> **Shows:** the example 06 Robot Pick-and-Place running in Simplicial.
> **State:** the example 06 Robot Pick-and-Place opened in Simplicial; its station started, the robot holding a box over the pallet.
> **Place:** table *Examples*, second row of pictures, column 3.
> **Crop:** the whole window, which is 16:10.
> **Alt:** Simplicial with a robot arm that stacks boxes on a pallet.
> **Caption:** none here, the table has the words.

| **02 Cart-Pole** | **03 JulixPlot** | **05 Double pendulum** |
| --- | --- | --- |
| Simplicial. A controller written in C++ keeps a pole upright on a cart. | Julix. A fit with its residual and its cost surface, in 2D and 3D. | Articula. Two bodies on two joints, falling, drawn in 3D. |
| **Tank Lab** | **My Hub** | **06 Robot Pick-and-Place** |
| Malachite. A lab notebook with pictures, tables and cells in Python and Julia. | Malachite. One student's projects in every app: notes, a script, a model, a flow. | Simplicial. A robot arm stacks boxes along smooth paths. |

The other examples, with what each one shows, are in the guides of their apps: [Simplicial](pb:simplicial/tutorials/index), [Julix](pb:julix/tutorials/index), [Articula](pb:articula/tutorials/index) and [Malachite](pb:malachite/tutorials/index).

## Related information

- [[getting-started|Getting started with Paperboat]]
- [[guides/packages/examples|Open an example]]
