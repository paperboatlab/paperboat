#pragma once

// A Paperboat index (pb#256): where packages are found by name. A folder (or a git repository cloned into one) with
//   index.toml                              paperboat-index = 1, name, description; serial and [signing] key, when signed
//   packages/<name>/<version>.toml          a package manifest (paperboat-package.toml) for that version
//   packages/<name>/<version>/app.toml      beside an app's package (P9, pb#261): the app's app.toml, read before install.
//                                           A folder, so 0.5.0 (which reads every packages/<name>/*.toml) never sees it (QA N11)
//   packages-2/<name>/<version>/…           a second folder, read the same way beside packages/: a Paperboat that reads only
//                                           packages/ (before 0.15.0) never sees what is there, and says nothing of it
// Several indexes are read together; the platform's default one is only an entry in a list. Nothing here knows where
// an index lives. A signed index's SHA256SUMS.sig is checked by the CLI, against the key it recorded (load_index's
// `signature_checked`).

#include "paperboat/package.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <map>
#include <string>
#include <vector>

namespace paperboat {

struct IndexError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// An entry of a later format than this paperboat reads (kPackageFormat): passed over without a warning.
struct NewerEntry {
  std::string package;  // its folder's name
  std::filesystem::path file;
};

struct IndexEntry {
  PackageManifest manifest;
  std::filesystem::path file;  // <tree>/<name>/<version>.toml, or <tree>/<name>/<version>/paperboat-package.toml
  std::filesystem::path app_toml;  // <tree>/<name>/<version>/app.toml when there (a file, never a link); else empty
  const std::string& name() const { return manifest.name; }
  const std::string& version() const { return manifest.version; }
};

// Whether the apps here take a version's parts, as the command line says it (their `host`); none: every version.
using FitsHere = std::function<bool(const PackageManifest&)>;

// Whether `a` is taken before `b`, two versions of a package, by the Paperboat of version `paperboat` on this computer:
// one this computer can install (a build of every part it can't go without) before one it can't, then one whose
// `paperboat` range that Paperboat fits before one it doesn't, then one the apps here take (`here`), then the newer. A
// version that is out for another system first, or for a newer Paperboat or app, isn't offered here until it can be;
// when none can, the newest, which says so.
bool preferred(const PackageManifest& a, const PackageManifest& b, std::string_view paperboat, const FitsHere& here = {});

// A package that has left the index (a line of its left.toml): when, and the package that takes its place.
struct LeftPackage {
  std::string date, instead;
};

struct Index {
  std::string name, description;
  std::filesystem::path root;
  std::vector<IndexEntry> entries;
  std::vector<std::string> warnings;  // the entries skipped, and why: one bad entry never hides the rest
  std::vector<NewerEntry> newer;      // the entries passed over as of a later format: `index list` says how many packages
  std::map<std::string, LeftPackage> left;  // the packages that have left, by name (read_left)
  std::string signing_key;            // what index.toml's [signing] key says (the key it is signed with), if any
  std::int64_t serial = 0;            // index.toml's `serial`: a signed index's goes up with every signing, so an older one is refused

  // The version of `package` in `range` (the version rule) that is taken (preferred()), or none. Pre-releases only when the
  // range names one.
  const PackageManifest* newest(const std::string& package, const std::string& range, std::string_view paperboat, const FitsHere& here = {}) const;
  // The newest version of `package` newer than `than` ("": any) that has a build for this computer and waits for a newer
  // Paperboat than `paperboat`, or none: what is said of it beside the version that is offered instead. No pre-releases.
  const PackageManifest* held(const std::string& package, const std::string& than, std::string_view paperboat) const;
};

// What an index may cost to read (review of pb#282): an entry is a small manifest, and an index read on every command.
struct IndexLimits {
  std::uintmax_t entry_bytes = std::uintmax_t{1} << 20;  // an entry bigger than this is skipped
  std::uintmax_t index_bytes = std::uintmax_t{64} << 20;  // past this, nothing more of the index is read
};

// The folders an index's entries are in, in reading order: a name and version in both is packages-2/'s.
inline constexpr const char* kIndexTrees[] = {"packages", "packages-2"};

// Reads the index's entries, or only those of the package `only` when given. index.toml must read, be format 1, not be
// signed unless `signature_checked`, and be no link, nor may packages/ or packages-2/ be one: else an
// IndexError. In each of the two, an entry is <name>/<version>.toml or <name>/<version>/paperboat-package.toml (which a
// Paperboat before 0.6.0 never reads; both for one version: the folder's is skipped and said). The two hold one list of
// versions for a name; the same name and version in both is a fault of the index (check_index.py refuses it), and
// packages-2/'s is taken, with nothing said. An entry whose paperboat-package number is later than kPackageFormat is
// passed over, kept in `newer` and not in `warnings`. An entry that can't be used is skipped and said in `warnings`: one
// that doesn't read, whose file isn't named after its name and version, with a path source (an entry has no folder of
// its own), too big, or a link (links are never followed). An entry's <version>/app.toml is the app.toml of that entry,
// kept in `app_toml` when it is a file no bigger than an entry may be (else said and left out).
// `signature_checked`: the caller checked SHA256SUMS.sig against a key it trusts (and drops entries that don't match);
// without it, an index whose index.toml declares [signing] is refused, so it is never read unchecked.
Index load_index(const std::filesystem::path& root, const std::string& only = "", const IndexLimits& limits = {}, bool signature_checked = false);

// Reads the index's left.toml into `left`, a line for each package that has left:
// `<name> = { date = 2026-12-31, instead = "<package>" }`. A line counts where the name has no entry any more and the
// index has `instead`. A signed index's file is checked against the signature before this is called.
inline constexpr const char* kIndexLeft = "left.toml";
void read_left(Index& index, const IndexLimits& limits = {});

}  // namespace paperboat
