#include "domain/probe.hpp"

#include <memory>

namespace page_data {
namespace {

// A block with a file and a signal parameter that is no From series: the host must leave it alone.
class Probe final : public paperboat::Block {
 public:
  paperboat::toolkit::Values step(const paperboat::Context&, const paperboat::toolkit::Values&) override {
    return {{"y", 0.0}};
  }
  bool stateless() const override { return true; }
};

}  // namespace

void add_blocks(paperboat::Registry& registry) {
  paperboat::Template probe;
  probe.name = "base/probe";
  probe.def.type = "probe";
  probe.def.label = "Unrelated file-parameter probe";
  probe.def.kind = paperboat::Kind::Source;
  probe.def.outputs = {{"y"}};
  probe.def.params = {{.id = "file", .type = "file"}, {.id = "signal", .type = "text"}};
  probe.def.sample_time = "continuous";
  probe.make = [](const paperboat::Values&, const paperboat::Config&) { return std::make_unique<Probe>(); };
  registry.add(std::move(probe));
}

}  // namespace page_data
