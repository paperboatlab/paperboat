#include "paperboat/index.hpp"

#include "paperboat/manifest.hpp"
#include "paperboat/version.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <regex>
#include <sstream>

namespace paperboat {

namespace fs = std::filesystem;

namespace {
// An entry of a format later than this paperboat reads: nothing else of it can be said to be wrong or right here. A file
// that doesn't parse, or says no such number, is left to load_package, which says what is wrong with it.
bool newer_format(const fs::path& entry) {
  try {
    const toml::table t = toml::parse_file(entry.string());
    const auto* format = t.get_as<std::int64_t>("paperboat-package");
    return format && format->get() > kPackageFormat;
  } catch (const toml::parse_error&) {
    return false;
  }
}
}  // namespace

namespace {
bool built(const PackageManifest& m) {
  return std::ranges::all_of(m.addons, [](const Addon& x) { return x.optional || x.built_here; });
}
}  // namespace

bool preferred(const PackageManifest& a, const PackageManifest& b, std::string_view paperboat, const FitsHere& here) {
  if (built(a) != built(b)) return built(a);
  if (const bool mine = fits(paperboat, a.paperboat); mine != fits(paperboat, b.paperboat)) return mine;
  if (here)
    if (const bool mine = here(a); mine != here(b)) return mine;
  return compare_versions(a.version, b.version) > 0;
}

const PackageManifest* Index::held(const std::string& package, const std::string& than, std::string_view paperboat) const {
  const PackageManifest* best = nullptr;
  for (const auto& e : entries)
    if (e.name() == package && e.version().find('-') == std::string::npos && built(e.manifest) && !needed(paperboat, e.manifest.paperboat).empty() &&
        (than.empty() || compare_versions(e.version(), than) > 0) && (!best || compare_versions(e.version(), best->version) > 0))
      best = &e.manifest;
  return best;
}

const PackageManifest* Index::newest(const std::string& package, const std::string& range, std::string_view paperboat, const FitsHere& here) const {
  const bool pre = range.find('-') != std::string::npos;  // 1.2.0-beta.1 in the range: pre-releases may fit
  const PackageManifest* best = nullptr;
  for (const auto& e : entries)
    if (e.name() == package && fits(e.version(), range) && (pre || e.version().find('-') == std::string::npos) &&
        (!best || preferred(e.manifest, *best, paperboat, here)))
      best = &e.manifest;
  return best;
}

Index load_index(const fs::path& root, const std::string& only, const IndexLimits& limits, bool signature_checked) {
  static const std::regex kName(R"([a-z0-9][a-z0-9-]{0,63})");
  Index i;
  i.root = root;
  const fs::path head = root / "index.toml";
  std::error_code ec;
  for (const fs::path& p : {head, root / kIndexTrees[0], root / kIndexTrees[1]})
    if (fs::is_symlink(p, ec)) throw IndexError(p.string() + " is a link: an index is never read through one");
  toml::table t;
  try {
    t = toml::parse_file(head.string());
  } catch (const toml::parse_error& e) {
    throw IndexError(head.string() + ": " + std::string(e.description()));
  }
  const auto format = t["paperboat-index"].value<int64_t>();
  if (!format) throw IndexError(head.string() + ": paperboat-index: missing (the format version: paperboat-index = 1)");
  if (*format != 1) throw IndexError(head.string() + ": paperboat-index: format " + std::to_string(*format) + " isn't known to this paperboat: update it");
  i.name = t["name"].value_or(std::string());
  i.description = t["description"].value_or(std::string());
  if (!std::regex_match(i.name, kName)) throw IndexError(head.string() + ": name: '" + i.name + "' isn't an index name (a-z, 0-9 and -)");
  i.signing_key = t["signing"]["key"].value_or(std::string());
  i.serial = t["serial"].value_or(std::int64_t{0});
  if (t.contains("signing") && !signature_checked)  // a signed index is never read unchecked
    throw IndexError(head.string() + ": this index is signed, but no key is recorded for it here: paperboat index remove " + i.name +
                     ", then index add it again to trust the key it declares (or add it with --key)");
  std::uintmax_t read = 0;
  bool full = false;
  const auto skip = [&](const fs::path& f, const std::string& why) {
    i.warnings.push_back(f.lexically_relative(root).generic_string() + " " + why);
  };
  for (const std::string tree : kIndexTrees)
    for (const auto& dir : fs::directory_iterator(root / tree, ec)) {
      if (full) break;
      if (dir.is_symlink(ec)) {
        i.warnings.push_back(tree + "/" + dir.path().filename().string() + " is a link: skipped (links are never followed)");
        continue;
      }
      if (!dir.is_directory(ec) || (!only.empty() && dir.path().filename() != only)) continue;
      // Each version's entry: <tree>/<name>/<version>.toml, or <tree>/<name>/<version>/paperboat-package.toml, which a
      // Paperboat before 0.6.0 never reads (it reads only the .toml files in a package's folder), so an entry it can't
      // read sits there and it says nothing about it (QA of 0.6.0, NB3). One version is one entry: both is said, the folder's skipped.
      std::vector<std::pair<fs::path, std::string>> files;  // the entry's file, and the version its name says
      for (const auto& f : fs::directory_iterator(dir.path(), ec)) {
        if (f.path().extension() == ".toml") files.emplace_back(f.path(), f.path().stem().string());
        else if (const fs::path in = f.path() / "paperboat-package.toml"; fs::exists(fs::symlink_status(in, ec))) {
          if (f.is_symlink(ec)) skip(f.path(), "is a link: skipped (links are never followed)");
          else files.emplace_back(in, f.path().filename().string());
        }
      }
      std::ranges::sort(files);
      for (const auto& [file, named] : files) {
        if (file.filename() == "paperboat-package.toml" && fs::exists(fs::symlink_status(dir.path() / (named + ".toml"), ec))) {
          skip(file, "is also " + tree + "/" + dir.path().filename().string() + "/" + named + ".toml: skipped, a version has one entry");
          continue;
        }
        const fs::directory_entry f(file, ec);
        if (f.is_symlink(ec)) {
          skip(f.path(), "is a link: skipped (links are never followed)");
          continue;
        }
        if (!f.is_regular_file(ec)) continue;
        const auto size = f.file_size(ec);
        if (size > limits.entry_bytes) {
          skip(f.path(), "is bigger than " + std::to_string(limits.entry_bytes) + " bytes: skipped");
          continue;
        }
        if (read + size > limits.index_bytes) {
          i.warnings.push_back("the index is bigger than " + std::to_string(limits.index_bytes) + " bytes: the rest isn't read");
          full = true;
          break;
        }
        read += size;
        if (newer_format(f.path())) {  // a later Paperboat's: passed over, with nothing said
          i.newer.push_back({dir.path().filename().string(), f.path()});
          continue;
        }
        PackageManifest m;
        try {
          m = load_package(f.path());
        } catch (const PackageError& e) {
          skip(f.path(), std::string("doesn't read (") + e.what() + "): skipped");
          continue;
        }
        if (m.name != dir.path().filename().string() || m.version != named) {
          skip(f.path(), "says " + m.name + " " + m.version + ": skipped, the file is " + tree + "/<name>/<version>.toml (or <version>/paperboat-package.toml)");
          continue;
        }
        if (std::ranges::any_of(m.addons, [](const Addon& a) { return a.source.type == "path"; })) {
          skip(f.path(), "has a path source, and an index entry has no folder: skipped");
          continue;
        }
        IndexEntry e{std::move(m), f.path(), {}};
        const fs::path app = dir.path() / e.version() / "app.toml";
        if (fs::exists(fs::symlink_status(app, ec))) {
          if (fs::is_symlink(fs::symlink_status(app, ec))) skip(app, "is a link: its app.toml isn't read (links are never followed)");
          else if (!fs::is_regular_file(app, ec)) skip(app, "isn't a file: its app.toml isn't read");
          else if (fs::file_size(app, ec) > limits.entry_bytes) skip(app, "is bigger than " + std::to_string(limits.entry_bytes) + " bytes: its app.toml isn't read");
          else e.app_toml = app;
        }
        // the same name and version in both folders (a fault of the index): packages-2/'s, read after, takes its place
        if (tree == kIndexTrees[1])
          std::erase_if(i.entries, [&](const IndexEntry& o) { return o.name() == e.name() && o.version() == e.version(); });
        i.entries.push_back(std::move(e));
      }
    }
  std::ranges::sort(i.entries, [](const IndexEntry& a, const IndexEntry& b) {
    return a.name() != b.name() ? a.name() < b.name() : compare_versions(a.version(), b.version()) < 0;
  });
  return i;
}

void read_left(Index& i, const IndexLimits& limits) {
  const fs::path file = i.root / kIndexLeft;
  std::error_code ec;
  const auto status = fs::symlink_status(file, ec);
  if (!fs::exists(status)) return;
  const auto skip = [&](const std::string& why) { i.warnings.push_back(std::string(kIndexLeft) + " " + why); };
  if (fs::is_symlink(status)) return skip("is a link: skipped (links are never followed)");
  if (!fs::is_regular_file(status) || fs::file_size(file, ec) > limits.entry_bytes) return skip("is no file of an entry's size: skipped");
  toml::table t;
  try {
    t = toml::parse_file(file.string());
  } catch (const toml::parse_error& e) {
    return skip("doesn't read (" + std::string(e.description()) + "): skipped");
  }
  const auto has = [&](const std::string& name) {
    return std::ranges::any_of(i.entries, [&](const IndexEntry& e) { return e.name() == name; }) ||
           std::ranges::any_of(i.newer, [&](const NewerEntry& e) { return e.package == name; });
  };
  for (const auto& [key, line] : t) {
    const std::string name(key.str());
    const auto* row = line.as_table();
    const auto date = row ? (*row)["date"].value<toml::date>() : std::nullopt;
    const std::string instead = row ? (*row)["instead"].value_or(std::string()) : std::string();
    if (!date || has(name) || !has(instead)) continue;
    std::ostringstream on;
    on << *date;
    i.left[name] = {on.str(), instead};
  }
}

}  // namespace paperboat
