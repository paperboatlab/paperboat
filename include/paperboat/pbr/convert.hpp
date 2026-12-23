#pragma once
// CSV in and out of a results file, and MAT out (paperboat's docs/pbr/api.md 2.5): Export › CSV writes signals on one
// time base under `name (unit)` headers, Export › MAT each as a struct of a MATLAB v7 file, and Import › CSV makes a
// results file of any CSV whose first column is the time.
//
//   auto r = paperboat::pbr::Results::open("runs/motor-step.pbr");
//   paperboat::pbr::export_csv(r, {.signals = {"motor.w"}}, [&](std::string_view s) { out << s; return true; });
#include <paperboat/pbr/results.hpp>

#include <functional>

namespace paperboat::pbr {

// Takes the next piece of an export; false: stop.
using Sink = std::function<bool(std::string_view)>;

struct Export {
  std::vector<std::string> signals = {};      // columns by id (motor.w, pos[2]), in this order; empty: every signal's
  std::optional<double> from = {}, to = {};   // both ends in; absent: the whole run
  // A table's rows; by default the file's. A service that limits what a part may inflate to gives its own.
  std::function<Rows(const std::string& part)> rows = {};
  std::string created = {};  // what a MAT file's header says of when (RFC 3339); empty: now
};

// The signals on one time base: "t (s)", then each column as `name (unit)`, numbers spelt as the format spells them. A
// time more than one table has is one row, a time a table has twice (an event) two, a column with no sample at a row's
// time is empty, and a sample whose time is NaN is left out. Error for an unknown signal, or tables whose t are in
// different units.
void export_csv(const Results& r, const Export& what, const Sink& out);

// A MATLAB v7 file (level 5, each variable compressed), for MATLAB, Simulink's From Workspace, SciPy and MAT.jl: each
// column a struct `{time, values, unit}` named by its id as MATLAB names variables (`motor.w` is `motor_w`), with its
// own table's times, and the parameters one struct `parameters`. A missing cell is NaN. A text signal is left out,
// and an Error when it is asked for by name; an Error too for a signal of more than 2 GB, which v7 cannot hold.
void export_mat(const Results& r, const Export& what, const Sink& out);

struct Import {
  std::string title = {}, app = {}, created = {};  // of the manifest; empty: as ResultsWriter has them
  std::map<std::string, std::string> units = {};   // by a column's name, over the header's
};

// A results file at `target` of a CSV: the first column the time, in seconds, each other a signal named by its header,
// its unit from a header's `(unit)`. An empty cell is missing, a column with anything but numbers in it text, and a
// blank line nothing. `open` gives the CSV from its start: it is read twice, row by row. Error for a CSV without a time
// and another column, or with a time that is no number or goes back; then nothing is written.
void import_csv(const std::function<std::unique_ptr<Stream>()>& open, const std::filesystem::path& target,
                const Import& options = {}, Form form = Form::zip);

// A results file at `target` of the results file OpenModelica (`_res.mat`) or Dymola (`dsres.mat`) writes: MATLAB v4,
// each variable over time a signal (`x[1]`, `x[2]`, … one signal of that shape), each constant a parameter. `init`, when
// not empty, is OpenModelica's `_init.xml`, which says of each variable its type, unit, description and variability:
// parameters and constants go to parameters.csv, discrete ones to a `changes` table, and the initial values of states
// beside them. Error for a file that is neither, or is cut short; then nothing is written.
void import_dsres(std::string_view mat, std::string_view init, const std::filesystem::path& target,
                  const Import& options = {}, Form form = Form::zip);

}  // namespace paperboat::pbr
