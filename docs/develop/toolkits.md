# Write a toolkit

A *toolkit* is a set of blocks for Simplicial, written in C++. This page makes one with a single block, `encoder`, which turns the counts of an encoder on a shaft into an angle. Then it puts the toolkit into a package that others can install.

You need Simplicial, CMake and a C++ compiler. How a block with states, tables or an instrument of its own is written is in [Simplicial's guide](pb:simplicial/reference/cpp-api).

## The files

```text
labblocks/
  paperboat-package.toml
  engine/toolkit/labblocks/
    toolkit.toml
    CMakeLists.txt
    include/paperboat/toolkit/labblocks.hpp
    src/labblocks/encoder/encoder.cpp
```

One name goes through all of them, here `labblocks`: the package, the toolkit, the header, the namespace, the library in CMake and the function `register_labblocks`. Use lower case letters and digits only. Each further block gets a folder of its own beside `encoder`.

`encoder.cpp` has the block and says what it looks like from outside:

```cpp
#include <numbers>
#include <paperboat/toolkit/labblocks.hpp>

namespace paperboat::toolkit::labblocks {

struct Encoder final : NumericBlock {
  explicit Encoder(const Values& p) : resolution(get_or(p, "resolution", 4096)) {}
  void step_into(const Context&, Ports ports) override {
    ports.out[0] = 2 * std::numbers::pi * ports.in[0] / resolution;
  }
  double resolution;
};

void register_labblocks(Registry& registry) {
  registry.add(define_block<Encoder>(
      "labblocks", {.type = "encoder",
                    .label = "Encoder",
                    .inputs = {{"counts"}},
                    .outputs = {{"angle"}},
                    .params = {{.id = "resolution", .default_value = 4096}},
                    .description = "The angle of a shaft in radians, "
                                   "from the counts of its encoder."}));
}

}  // namespace paperboat::toolkit::labblocks
```

`labblocks.hpp` declares the function that Simplicial calls:

```cpp
#pragma once
#include <paperboat/toolkit/registry.hpp>

namespace paperboat::toolkit::labblocks {
void register_labblocks(Registry& registry);
}
```

`CMakeLists.txt` builds it, and `toolkit.toml` names it:

```cmake
add_library(paperboat_toolkit_labblocks src/labblocks/encoder/encoder.cpp)
target_include_directories(paperboat_toolkit_labblocks PUBLIC include)
target_link_libraries(paperboat_toolkit_labblocks PUBLIC paperboat::toolkit)
```

```toml
name     = "labblocks"
version  = "0.1.0"
optional = true
register = ["register_labblocks"]
```

## Install and try it

Simplicial takes the toolkit straight from its folder and compiles it:

```text
$ paperboat addon add toolkit ~/labblocks
[info] installing toolkit "labblocks" version local (local) from /home/mei/labblocks…
[info] building toolkit "labblocks" as a plugin…
[info] installed toolkit labblocks; restart station to load changes
added toolkit labblocks → Simplicial toolkits · Restart the station to load its blocks
$ paperboat toolkit blocks labblocks
…
Flow blocks (1):
  labblocks/encoder  Encoder  The angle of a shaft in radians, from the counts of its encoder.
```

In Simplicial, choose {menu}`Run > Restart station`, double-click the canvas and type `encoder`. With a **Constant** of 1024 at its input, a **Display** at its output shows a quarter turn, 1.5708 rad.

After a change to the code, run the same command again and restart the station. `paperboat addon remove toolkit labblocks` takes the toolkit out.

## Its package

`paperboat-package.toml` makes the folder a [[develop/packages|package]]:

```toml
paperboat-package = 1

[package]
name        = "labblocks"
version     = "0.1.0"
description = "Blocks for the encoders of the lab."
alias       = ["encoder", "counts", "angle", "sensor"]
license     = "MIT"

[[addon]]
kind     = "toolkit"
name     = "labblocks"
source   = { path = "engine/toolkit/labblocks" }
provides = ["encoder"]
```

`provides` lists the blocks. A search for `encoder` then finds the package, and Simplicial can say which toolkit a flow lacks. A package may also hold examples that use the blocks, or a Julia package that goes with them.

Install it once in the way the others will. Take out the toolkit that you added from the folder first, because a package leaves what is there already as it is:

```text
$ paperboat addon remove toolkit labblocks
…
removed toolkit labblocks
$ paperboat package install --from ~/labblocks
…
added toolkit labblocks → Simplicial toolkits · Restart the station to load its blocks
installed labblocks 0.1.0
  toolkit labblocks
```

For the next version, change the number in `paperboat-package.toml` and `toolkit.toml`. `paperboat package update labblocks` then builds the toolkit again.

## Publish it

Put the folder into a Git repository and tag the version, `v0.1.0`. Others can now [[guides/packages/from-git-or-disk|install the package from its address]].

To have it found by its name and its blocks, list it in a [[develop/package-index|package index]]. An index of your own is a folder with two files:

```text
lab-index/
  index.toml
  packages/labblocks/0.1.0.toml
```

The second is a copy of the package file in which the source is the repository instead of the folder, with the commit of the tag:

```toml
source = { git = "https://example.org/mei/labblocks.git", tag = "v0.1.0", commit = "52ee9856…" }
```

Whoever adds the index has the toolkit in the list, and in the search of Simplicial:

```text
$ paperboat index add lab ~/lab-index
added index lab
$ paperboat toolkit list
TOOLKIT       KIND      STATE      DESCRIPTION
base          base      installed  The eight packages every station can use: …
control       optional  available  Control blocks: filters, nonlinear and discrete blocks, …
labblocks     optional  available  Blocks for the encoders of the lab.
…
```

To share the index, put it into a repository of its own and let the others run `paperboat index add lab <its address>`. For everybody, propose the entry to [the index of Paperboat Lab](https://github.com/paperboatlab/paperboat-index). There, `scripts/check_toolkits.py` compares each entry with the repository: `provides` must name the blocks that are in `engine/toolkit/<name>/src`, and each commit must be the one its tag points to. For a repository on GitHub, `paperboat toolkit info labblocks` shows what people see of it.

## Without a compiler

A release can bring the toolkit ready-built, as one WebAssembly file for all systems. Whoever installs it then needs neither CMake nor a compiler. The entry in the index names the file and its checksum:

```toml
[[addon]]
kind   = "toolkit"
name   = "optimization"
plugin = { url = "https://github.com/…/v0.3.0/optimization.plugin.wasm", sha256 = "145dc0c6…" }
```

The file is built in the image that [[develop/stations#the-module-of-a-c-station|builds stations]], with the CMake function `paperboat_add_toolkit_plugin`. [Simplicial's guide](pb:simplicial/technical/toolkit-plugins) says how, and which blocks can't be built this way.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *unknown toolkit "blocks", and … has no toolkit.toml to say what it is* | The folder has another name than the toolkit: add `--name labblocks`. Or the file is missing. It belongs at the top of the folder or in `engine/toolkit/<name>` |
| *app simplicial could not install toolkit labblocks* | The compiler stopped. The line with *error:* above says where. Correct the code and run the command again |
| The toolkit stays as it was after `package update` | You had added it from the folder, too: `paperboat addon remove toolkit labblocks`, then `paperboat package install --from ~/labblocks` |
| The block isn't in the search | The station still runs with the old blocks: {menu}`Run > Restart station` |

## See also

- **Topics:** [Install a toolkit](pb:simplicial/guides/run/install-toolkits), [[guides/packages/index-add|Add an index]]
- **Reference:** [[develop/packages|The package file]], [[develop/package-index|Package indexes]]
- **Commands:** [[reference/commands/packages#toolkit-list|toolkit list]], [[reference/commands/packages#toolkit-info|toolkit info]]
