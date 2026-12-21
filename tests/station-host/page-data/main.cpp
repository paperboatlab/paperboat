// Test receiver for Paperboat's From series host integration. Its node type matches the production source block;
// the engine's SeriesSource contract is the same one pb_page_data feeds.
#include <paperboat/sdk.hpp>

#include "domain/from_series.hpp"

int main(int argc, char** argv) {
  static const paperboat::Registry registry = [] {
    paperboat::Registry r = paperboat::builtins();
    page_data::add_blocks(r);
    return r;
  }();
  static const paperboat::Catalog catalog = paperboat::load_descriptor_file(PAPERBOAT_DESCRIPTOR, registry);
  return paperboat::main({.engine = "page-data-test", .catalog = &catalog, .run = {.dt = 0.01, .duration = 1.0}}, argc,
                         argv, 8792);
}
