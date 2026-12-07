#pragma once

#include <paperboat/sdk.hpp>

namespace nans {

// Adds Nan: a source that gives a NaN with a payload, 0x7ff4000000000001, every step.
void add_blocks(paperboat::Registry& registry);

}  // namespace nans
