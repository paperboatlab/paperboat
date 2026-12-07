#pragma once

#include <paperboat/sdk.hpp>

namespace tanks {

// Adds the tank: a station object that is a Model with feedthrough, and linear.
void add_blocks(paperboat::Registry& registry);

}  // namespace tanks
