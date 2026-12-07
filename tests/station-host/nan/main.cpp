// paperboat-station's test station whose numbers are NaNs with a payload (descriptor.toml).
#include <paperboat/sdk.hpp>

#include "domain/nan.hpp"

int main(int argc, char** argv) {
  static const paperboat::Registry registry = [] {
    paperboat::Registry r = paperboat::builtins();
    nans::add_blocks(r);
    return r;
  }();
  static const paperboat::Catalog catalog = paperboat::load_descriptor_file(PAPERBOAT_DESCRIPTOR, registry);
  return paperboat::main({.engine = "nans", .catalog = &catalog, .run = {.dt = 0.1, .duration = 0.3}}, argc, argv, 8793);
}
