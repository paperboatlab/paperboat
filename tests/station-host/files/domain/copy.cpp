#include "copy.hpp"

#include <fstream>
#include <stdexcept>
#include <string>

namespace files {

namespace {

struct Copy final : paperboat::NumericBlock {
  // a file param is text: the block's config, as the descriptor's graph gives it
  Copy(const paperboat::Values&, const paperboat::Config& config) : from(text(config, "from")), to(text(config, "to")) {}
  static std::string text(const paperboat::Config& config, const std::string& id) {
    const auto it = config.find(id);
    return it == config.end() ? std::string() : it->second;
  }
  void step_into(const paperboat::Context&, paperboat::Ports ports) override {
    if (!done) {
      std::ifstream in(from);
      if (!(in >> value)) throw std::runtime_error("cannot read \"" + from + "\"");
      std::ofstream out(to);
      if (!(out << value * 2 << "\n") || !out.flush()) throw std::runtime_error("cannot write \"" + to + "\"");
      done = true;
    }
    ports.out[0] = value;
  }
  std::string from, to;
  double value = 0;
  bool done = false;
};

}  // namespace

void add_blocks(paperboat::Registry& registry) {
  registry.add(paperboat::define_block<Copy>(
      "files", {.type = "copy", .label = "Copy", .kind = paperboat::Kind::Source, .outputs = {{"y"}},
                .params = {{.id = "from", .type = "file", .default_text = "data/in.txt"}, {.id = "to", .type = "file", .default_text = "output/out.txt"}}}));
}

}  // namespace files
