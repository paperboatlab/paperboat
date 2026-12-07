#include "eat.hpp"

#include <cstddef>
#include <vector>

namespace hungry {

namespace {

struct Eat final : paperboat::NumericBlock {
  explicit Eat(const paperboat::Values& p) : mb(paperboat::get_or(p, "mb", 64)) {}
  void step_into(const paperboat::Context&, paperboat::Ports ports) override {
    held.emplace_back(static_cast<std::size_t>(mb) << 20, char{1});  // written, so every page of it is taken
    ports.out[0] = static_cast<double>(held.size()) * mb;
  }
  double mb;
  std::vector<std::vector<char>> held;
};

}  // namespace

void add_blocks(paperboat::Registry& registry) {
  registry.add(paperboat::define_block<Eat>(
      "hungry", {.type = "eat", .label = "Eat", .kind = paperboat::Kind::Source, .outputs = {{"mb"}}, .params = {{.id = "mb", .default_value = 64}}}));
}

}  // namespace hungry
