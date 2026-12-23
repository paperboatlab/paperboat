# Simplicial

Build a system as a block diagram, run it, and tune it while it runs.

A diagram is called a flow: blocks for signals, controllers and plants, with wires between them. It runs in a station, a program in C++, Python or Julia that holds the parts you write yourself, such as the physics of a machine. While the flow runs you turn knobs and watch plots on its Board. Blocks for a field, such as control or image processing, come in toolkits that you add as packages.

> [!note] Picture: paperboat-examples-cart-pole
> **Shows:** the same picture as in [[tutorials/index|Tutorials and examples]].
> **Crop:** the whole window.
> **Alt:** Simplicial with the cart-pole on its Board: the cart, the pole and plots of the angle and the force.
> **Caption:** The example 02 Cart-Pole: a controller keeps the pole upright while its gains can be changed.

## Its files

| File | What it is |
| --- | --- |
| `.psf` | A flow |
| `.pst` | A station with its flow, in one file |

## Its guide

- [Simplicial overview](pb:simplicial/index)
- [Getting started with Simplicial](pb:simplicial/getting-started)

## See also

- [[guides/install/add-an-app|Install an app]]
- [[workflows/model-to-flow|Run a model from Articula in a flow]]
