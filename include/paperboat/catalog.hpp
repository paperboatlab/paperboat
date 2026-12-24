#pragma once

// The runtimes this host knows: every runtime.toml (or <name>.runtime.toml) in the catalog folders,
// except those with enabled = false.
// Folders, in order: the ones shipped with paperboat (share/paperboat/runtimes), the user's
// ($PAPERBOAT_HOME/runtimes), $PAPERBOAT_RUNTIMES_PATH (':'-separated), and any an app or toolkit adds.
// paperboatd reads them again when what they hold has changed.

#include "paperboat/manifest.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace paperboat {

class Catalog {
 public:
  // Load every manifest under dir (recursively). A bad file is kept in errors(), never fatal.
  void add_dir(const fs::path& dir) { add_dir(dir, {}); }
  void add(Manifest m);  // a later manifest with the same id replaces the earlier one

  const std::vector<Manifest>& all() const { return manifests_; }
  const std::vector<std::string>& errors() const { return errors_; }
  // Files reread() could no longer read, and why: each counts as it was last read, so its runtime stays (pb#914)
  const std::vector<std::string>& kept() const { return kept_; }

  // "julia", "julia@1.11", "julia@1.11.6": the newest match, or nullptr.
  const Manifest* resolve(std::string_view spec) const;

  // Whether add_dir's folders hold other manifest files than it read (one added, removed or changed since): what this
  // catalog knows is old.
  bool stale() const;
  // The same folders, read as they are now (what add() put in is not).
  Catalog reread() const;

 private:
  // Every manifest file under a folder, with what tells it has changed
  using Files = std::map<fs::path, std::pair<fs::file_time_type, std::uintmax_t>>;
  static Files files_in(const fs::path& dir);
  // `before`: what the files said when they were last read, for one that can't be read now
  void add_dir(const fs::path& dir, const std::map<fs::path, Manifest>& before);

  std::vector<Manifest> manifests_;
  std::vector<std::string> errors_, kept_;
  std::map<fs::path, Manifest> read_;  // each file's, the ones not enabled too
  std::vector<fs::path> dirs_;  // add_dir's, in order, missing ones too
  Files files_;                 // theirs, as add_dir read them
};

// The default folders, in order (missing ones skipped by add_dir).
std::vector<fs::path> catalog_dirs();
Catalog default_catalog();

// "julia@1.11" -> {"julia", "1.11"}
std::pair<std::string, std::string> split_spec(std::string_view spec);

}  // namespace paperboat
