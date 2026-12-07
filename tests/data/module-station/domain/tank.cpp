// A tank: x' = (u − x)/tau, outputs x, y = x + d·u (feedthrough when d ≠ 0) and u; linear, so it gives its matrices.
#include "domain/tank.hpp"

#include "domain/feedthrough.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tanks {
namespace {

using paperboat::Values;
using paperboat::get_or;

// A Model of numbers (#258): x, u and y are arrays, u and y in the linked block's ports' order.
class Tank final : public paperboat::NumericModel {
 public:
  explicit Tank(const Values& p) : NumericModel({get_or(p, "x0")}), tau_(get_or(p, "tau", 1)), d_(get_or(p, "d")) {}
  void derivatives_into(double, std::span<const double> x, std::span<const double> u, std::span<double> dx) const override {
    dx[0] = (u[0] - x[0]) / tau_;
  }
  void outputs_into(double, std::span<const double> x, std::span<const double> u, std::span<double> y) const override {
    y[0] = x[0];
    y[1] = tank_feedthrough(x[0], d_, u[0]);  // in C (#346)
    y[2] = u[0];
  }
  bool feedthrough() const override { return d_ != 0; }
  std::vector<paperboat::toolkit::StateDef> states() const override { return {{.id = "level", .unit = "m"}}; }
  std::optional<paperboat::toolkit::LinearModel> linear() const override {
    return paperboat::toolkit::LinearModel{.inputs = {"u"}, .outputs = {"x", "y", "u"}, .states = 1, .A = {-1 / tau_}, .B = {1 / tau_},
                                           .C = {1, 1, 0}, .D = {0, d_, 1}};
  }
  std::vector<paperboat::Entity> entities(const std::string& id, double z) const override {
    return {{.id = id + "/water", .shape = "box", .pos = {0, x()[0] / 2, z}, .size = {1, x()[0], 1}}};
  }

 private:
  double tau_, d_;
};

}  // namespace

void add_blocks(paperboat::Registry& registry) {
  registry.add(paperboat::define_object<Tank>(
      "tanks", {.type = "tank",
                .label = "Tank",
                .props = {{.id = "x0", .default_value = 0, .unit = "m"}, {.id = "tau", .default_value = 1, .unit = "s"},
                          {.id = "d", .default_value = 0}},
                .block = paperboat::BlockDef{.type = "tank", .label = "Tank", .kind = paperboat::Kind::Source,
                                             .inputs = {{.id = "u", .unit = "m"}},
                                             .outputs = {{.id = "x", .unit = "m"}, {.id = "y", .unit = "m"}, {.id = "u", .unit = "m"}}}}));
}

}  // namespace tanks
