#pragma once
// Export and Import (api.md 2.5): a results file's signals out as CSV, MAT or a smaller .pbr, downloaded or written
// into the root, and a CSV or a MATLAB v4 results file made a .pbr in it. The converting is the library's (convert.hpp,
// subset_results); here are the guards, the names and the files.
#include "changes.hpp"  // Changes::Spools
#include "service.hpp"
#include "writes.hpp"  // Before

#include <filesystem>

namespace paperboat::pbrd {

class Exports {
 public:
  void before_changes(Before before) { before_ = std::move(before); }
  // GET export, streamed with its hash. `scratch`: where a subset is made before it is sent.
  Response download(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                    const std::string& version, const Writes& writes, const std::filesystem::path& scratch);
  // POST export: the same, written into the root; a .pbr is a subset, which Changes makes.
  Response export_into(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                       const std::string& version, Writes& writes, Changes& changes, const Changes::Spools& spools);
  // POST import: the .pbr made, and its head.
  Response import_file(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                       const Writes& writes);

 private:
  Before before_;
};

}  // namespace paperboat::pbrd
