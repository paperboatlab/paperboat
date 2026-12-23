// Thinning for the screen (docs/pbr/api.md 2.2).
#include "thin.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <variant>

namespace paperboat::pbrd {

std::uint64_t Buckets::of(double t) const {
  if (!(w_ > 0)) return 0;  // from is to
  std::uint64_t k = std::min(count_ - 1, static_cast<std::uint64_t>((t - from_) / w_));
  // the edges as they are defined, whatever the division rounded to
  while (k + 1 < count_ && t >= from_ + static_cast<double>(k + 1) * w_) ++k;
  while (k > 0 && t < from_ + static_cast<double>(k) * w_) --k;
  return k;
}

bool Picks::add(std::uint64_t bucket, const Sample& sample, const Take& take) {
  if (first_ && bucket != bucket_ && !finish(take)) return false;
  bucket_ = bucket;
  if (!first_) first_ = sample;
  last_ = sample;
  if (const double* x = std::get_if<double>(&sample.value); x && std::isnan(*x)) return true;
  // a column's values are of one type, which the variant compares by value
  if (!low_ || sample.value < low_->value) low_ = sample;
  if (!high_ || high_->value < sample.value) high_ = sample;
  return true;
}

void Picks::gap(std::uint64_t row, double t) {
  for (std::optional<Sample>* s : {&first_, &low_, &high_, &last_})
    if (*s && !(*s)->after) (*s)->after = Gap{row, t};
}

bool Picks::finish(const Take& take) {
  std::array<const Sample*, 4> kept = {};
  std::size_t n = 0;
  for (const std::optional<Sample>* s : {&first_, &low_, &high_, &last_})
    if (*s) kept[n++] = &**s;
  std::sort(kept.begin(), kept.begin() + static_cast<std::ptrdiff_t>(n),
            [](const Sample* a, const Sample* b) { return a->row < b->row; });
  bool ok = true;
  for (std::size_t i = 0; i < n && ok; ++i)
    if (i == 0 || kept[i]->row != kept[i - 1]->row) {
      if (broken_ && broken_->row < kept[i]->row) ok = take({broken_->row, broken_->t, {}});
      ok = ok && take(*kept[i]);
      broken_ = kept[i]->after;
    }
  first_.reset();
  low_.reset();
  high_.reset();
  last_.reset();
  return ok;
}

}  // namespace paperboat::pbrd
