#pragma once

#include <paperboat/sdk.hpp>

namespace hungry {

// Adds Eat: a source that takes `mb` more megabytes each step, keeps them, and gives how many it holds.
void add_blocks(paperboat::Registry& registry);

}  // namespace hungry
