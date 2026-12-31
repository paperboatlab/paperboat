#pragma once
// The column cache (api.md 6): a large table's columns as raw values, with the rows of the lowest and highest of each
// block of them, made in one pass over its CSV and found again by the part's hash. The values are in one file, in
// groups of rows, and the blocks in another. It is the service's own, never in a hub; anything in it can be removed at
// any time, and is made again when it is asked for. It goes when no file it was made from or read for has that table
// any more.
#include "service.hpp"

#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/results.hpp>  // Datum

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace paperboat::pbrd {

// A part of less than this is read as fast as its cache would be.
constexpr std::uint64_t kCachedFrom = std::uint64_t{4} << 20;

class Columns {
 public:
  // The cache of the table `part` of `file` under `dir`, made if it is not there. `columns` are the table's numeric
  // ones, (id, type), all of them kept; only the `asked` can be read from what is returned. Calls for one part at once
  // wait for one of them to make it, and get none if it could not. None, and the caller reads the CSV, for a part under
  // kCachedFrom or not listed, a file still being written or left so, a part whose bytes are not its hash, a t that is
  // not finite or falls, or a disk that says no.
  static std::shared_ptr<const Columns> of(const std::filesystem::path& dir, const paperboat::pbr::Container& file,
                                           const std::string& part,
                                           const std::vector<std::pair<std::string, std::string>>& columns,
                                           const std::vector<std::string>& asked, const Limits& limits);
  ~Columns();

  std::uint64_t rows() const;
  double t(std::uint64_t row) const;
  // A reader that goes forward with t() and value() is done with the rows before `row`: their pages are let go, so a
  // long run is never all in memory. Only for the one reader of this object; thin() sees to its own.
  void passed(std::uint64_t row) const;
  // Where the column `id`, one of those asked, is for value(), which is asked for every row of a long run.
  std::size_t place(const std::string& id) const;
  paperboat::pbr::Datum value(std::size_t column, std::uint64_t row) const;
  // What thinning keeps of the column `id` (api.md 2.2), in row order: for each of `buckets` intervals of from..to its
  // first, lowest, highest and last sample, none twice. False when `take` says stop.
  bool thin(const std::string& id, double from, double to, std::uint64_t buckets,
            const std::function<bool(double t, const paperboat::pbr::Datum&)>& take) const;

 private:
  struct Data;
  explicit Columns(std::unique_ptr<Data> data);
  std::unique_ptr<Data> data_;
};

// Removes from `dir` all that is no whole cache: what a service left that stopped while it made or removed one. Only
// for when nothing is being made there.
void clear_unfinished_columns(const std::filesystem::path& dir);

// Removes from `dir` each cache whose files are all deleted, or hold other data now.
void drop_left_columns(const std::filesystem::path& dir);

// Removes the caches under `dir` least lately used until those left fit under `cap` bytes; `keep` stays.
void trim_columns(const std::filesystem::path& dir, const std::filesystem::path& keep, std::uint64_t cap);

}  // namespace paperboat::pbrd
