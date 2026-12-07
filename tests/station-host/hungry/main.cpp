// paperboat-station's test station that runs out of memory (descriptor.toml).
#include <paperboat/sdk.hpp>

#include "domain/eat.hpp"

int main(int argc, char** argv) {
  static const paperboat::Registry registry = [] {
    paperboat::Registry r = paperboat::builtins();
    hungry::add_blocks(r);
    return r;
  }();
  static const paperboat::Catalog catalog = paperboat::load_descriptor_file(PAPERBOAT_DESCRIPTOR, registry);
  return paperboat::main({.engine = "hungry", .catalog = &catalog, .run = {.dt = 0.01, .duration = 1.0}}, argc, argv, 8792);
}
