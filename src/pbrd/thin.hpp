#pragma once
// Thinning for the screen (api.md 2.2, results/thin): the range from..to is cut into equal intervals of t, and of each
// one a column keeps its first, lowest, highest and last sample. The data is never thinned: these are among its rows.
#include <paperboat/pbr/results.hpp>

#include <cstdint>
#include <functional>
#include <optional>

namespace paperboat::pbrd {

// The intervals from + k·w <= t < from + (k+1)·w, w = (to - from) / count, the last one closed.
class Buckets {
 public:
  Buckets(double from, double to, std::uint64_t count) : from_(from), w_((to - from) / static_cast<double>(count)), count_(count) {}
  std::uint64_t of(double t) const;  // for t within from..to

 private:
  double from_, w_;
  std::uint64_t count_;
};

struct Sample {
  std::uint64_t row = 0;
  double t = 0;
  paperboat::pbr::Datum value;  // never a missing one
};

// One column's samples as they come, t never falling. What a bucket keeps is handed on, in row order and none twice,
// once a sample of a later bucket comes, or at the end. A NaN can be a first or a last, never a lowest or a highest.
class Picks {
 public:
  using Take = std::function<bool(const Sample&)>;  // false: stop
  bool add(std::uint64_t bucket, const Sample& sample, const Take& take);
  bool finish(const Take& take);

 private:
  std::uint64_t bucket_ = 0;
  std::optional<Sample> first_, low_, high_, last_;
};

}  // namespace paperboat::pbrd
