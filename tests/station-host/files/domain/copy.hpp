#pragma once

#include <paperboat/sdk.hpp>

namespace files {

// Adds Copy: a source that reads a number from its `from` file and writes it, doubled, to its `to` file, once, at its
// first step, and gives that number every step. A file it can't read or write fails the run, naming the path.
void add_blocks(paperboat::Registry& registry);

}  // namespace files
