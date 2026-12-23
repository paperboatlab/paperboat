// A station with From series blocks, for Paperboat's host integration tests, and one block with a file parameter
// that is not a From series.
#include <paperboat/sdk.hpp>

#include "domain/probe.hpp"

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
