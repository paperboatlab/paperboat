# Simplicial

Build a system as a block diagram, run it, and tune it while it runs.

A diagram is called a flow: blocks for signals, controllers and plants, with wires between them. It runs in a station, a program in C++, Python or Julia that holds the parts you write yourself, such as the physics of a machine. While the flow runs you turn knobs and watch plots on its Board. Blocks for a field, such as control or image processing, come in toolkits that you add as packages.

![Simplicial with the cart-pole: the cart and pole in 3D, the flow that drives them, and plots of the angle and the position.](../shots/paperboat-examples-cart-pole-light.webp)

*The example 02 Cart-Pole: a controller keeps the pole upright while you change its gains.*

## Its files

| File | What it is |
| --- | --- |
| `.psf` | A flow |
| `.pst` | A station, packed into one file with the flow it starts with |
| `.pbr` | Results saved from a run |

## Its guide

- [Simplicial overview](pb:simplicial/index)
- [Getting started with Simplicial](pb:simplicial/getting-started)

## See also

- **Topics:** [[guides/install/add-an-app|Install an app]], [[guides/packages/install|Install a Paperboat package]]
- **Examples:** [[workflows/model-to-flow|Run a model from Articula in a flow]]
