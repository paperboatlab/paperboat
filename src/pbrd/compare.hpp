#pragma once
// Two results files side by side (api.md 2.6, paperboat#589): the one's values beside the other's at every time either
// has a row, each between its own rows as its signal's interpolation says.
#include "service.hpp"

#include <paperboat/pbr/results.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace paperboat::pbrd {

// A table's rows as they come, t never falling: t and the asked columns' values. False at the end.
using RowSource = std::function<bool(double& t, std::vector<paperboat::pbr::Datum>& values)>;

enum class Between { linear,
                     hold,
                     none };
Between between(const paperboat::pbr::Value& signal, const paperboat::pbr::Value* table);

// What a file says at a time: just before it and just after it, which differ only at an event, and its rows there.
struct Moment {
  std::vector<paperboat::pbr::Datum> left, right;
  int rows = 0;
};

// Calls `at` for every time either file has a row, in order, until it says stop. The two have the same columns, and
// `how_a` and `how_b` say of each what lies between a file's rows. A file has nothing outside its first and last.
void beside(RowSource a, std::vector<Between> how_a, RowSource b, std::vector<Between> how_b,
            const std::function<bool(double t, const Moment& a, const Moment& b)>& at);

// b less a, for two numbers: 0 when they are the same (two NaN, one infinity), NaN when only one is NaN. None when
// either is missing or a text.
std::optional<double> gap(const paperboat::pbr::Datum& a, const paperboat::pbr::Datum& b);

// A table's rows with the asked columns, of one of the two files.
using RowsOf = std::function<RowSource(const std::string& table, const std::vector<std::string>& columns)>;

// What `compare` answers of b beside a.
ojson compare(const paperboat::pbr::Results& a, const RowsOf& rows_a, const paperboat::pbr::Results& b,
              const RowsOf& rows_b);

}  // namespace paperboat::pbrd
