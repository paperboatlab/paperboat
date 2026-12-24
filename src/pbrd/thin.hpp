#pragma once
// Thinning for the screen (api.md 2.2, results/thin): the range from..to is cut into equal intervals of t, and of each
// one a column keeps its first, lowest, highest and last sample. The data is never thinned: these are among its rows.
// Where cells are missing between two it keeps, a sample with no value stands between them, so a line breaks there.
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

// A missing cell: where a line breaks.
struct Gap {
  std::uint64_t row = 0;
  double t = 0;
};

struct Sample {
  std::uint64_t row = 0;
  double t = 0;
  paperboat::pbr::Datum value;   // missing only in the sample of a gap
  std::optional<Gap> after = {};  // the first missing cell between it and the next sample
};

// One column's samples as they come, t never falling. What a bucket keeps is handed on, in row order and none twice,
// once a sample of a later bucket comes, or at the end. A NaN can be a first or a last, never a lowest or a highest.
// Between two handed on with missing cells between them comes a sample of no value, at the first of those cells.
class Picks {
 public:
  using Take = std::function<bool(const Sample&)>;  // false: stop
  bool add(std::uint64_t bucket, const Sample& sample, const Take& take);
  void gap(std::uint64_t row, double t);  // a missing cell, after the samples so far
  bool finish(const Take& take);

 private:
  std::uint64_t bucket_ = 0;
  std::optional<Sample> first_, low_, high_, last_;
  std::optional<Gap> broken_;  // after the last sample handed on
};

}  // namespace paperboat::pbrd
