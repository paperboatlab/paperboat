#include "domain/from_series.hpp"

#include <algorithm>
#include <memory>
#include <vector>

#include <paperboat/toolkit/series_data.hpp>

namespace page_data {
namespace {

namespace tk = paperboat::toolkit;

double sample_at(const std::vector<double>& times, const std::vector<double>& values, bool hold, double t) {
  if (times.empty()) return 0.0;
  const auto right = std::upper_bound(times.begin(), times.end(), t);
  if (right == times.begin()) return values.front();
  const std::size_t left = static_cast<std::size_t>(right - times.begin() - 1);
  if (right == times.end() || hold) return values[left];
  const std::size_t next = left + 1;
  const double span = times[next] - times[left];
  if (span == 0.0) return values[next];
  const double fraction = (t - times[left]) / span;
  return values[left] + fraction * (values[next] - values[left]);
}

class FromSeries final : public paperboat::Block, public tk::SeriesSource {
 public:
  tk::Values step(const paperboat::Context& ctx, const tk::Values&) override {
    std::vector<double> first;
    first.reserve(data_.times.size());
    for (std::size_t row = 0; row < data_.times.size(); ++row) first.push_back(data_.values[row * 2]);
    return {{"y", sample_at(data_.times, first, data_.hold, ctx.t)}};
  }
  bool stateless() const override { return true; }
  double next_breakpoint(double t) const override {
    const auto it = std::upper_bound(data_.times.begin(), data_.times.end(), t);
    return it == data_.times.end() ? tk::Block::next_breakpoint(t) : *it;
  }
  std::size_t data_columns() const override { return 2; }
  void set_data(tk::SeriesData data) override { data_ = std::move(data); }

 private:
  tk::SeriesData data_;
};

}  // namespace

void add_blocks(paperboat::Registry& registry) {
  paperboat::Template source;
  source.name = "base/from_series";
  source.def.type = "from_series";
  source.def.label = "From series test source";
  source.def.kind = paperboat::Kind::Source;
  source.def.outputs = {{"y"}};
  source.def.sample_time = "continuous";
  source.make = [](const paperboat::Values&, const paperboat::Config&) { return std::make_unique<FromSeries>(); };
  registry.add(std::move(source));

  paperboat::Template unrelated;
  unrelated.name = "base/probe";
  unrelated.def.type = "probe";
  unrelated.def.label = "Unrelated file-parameter probe";
  unrelated.def.kind = paperboat::Kind::Source;
  unrelated.def.outputs = {{"y"}};
  unrelated.def.sample_time = "continuous";
  unrelated.make = [](const paperboat::Values&, const paperboat::Config&) { return std::make_unique<FromSeries>(); };
  registry.add(std::move(unrelated));
}

}  // namespace page_data
