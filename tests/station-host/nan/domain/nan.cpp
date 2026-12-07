#include "nan.hpp"

#include <bit>
#include <cstdint>

namespace nans {

namespace {

struct Nan final : paperboat::NumericBlock {
  explicit Nan(const paperboat::Values&) {}
  void step_into(const paperboat::Context&, paperboat::Ports ports) override {
    ports.out[0] = std::bit_cast<double>(std::uint64_t{0x7ff4000000000001});  // copied, never computed with: its bits stay
  }
};

}  // namespace

void add_blocks(paperboat::Registry& registry) {
  registry.add(paperboat::define_block<Nan>("nans", {.type = "nan", .label = "Nan", .kind = paperboat::Kind::Source, .outputs = {{"y"}}}));
}

}  // namespace nans
