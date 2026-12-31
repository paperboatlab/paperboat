#pragma once

// A Paperboat package (pb#252, P1 pb#253): one paperboat-package.toml listing add-ons, each for whichever installed
// app or runtime declares its kind. A kind is an opaque string here: nothing in this file knows a kind or an app.
// The paid fields (entitlement, editions, an add-on's edition, store sources) are read and checked now and do
// nothing until the store is switched on (pb#262).

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace paperboat {

// The latest manifest format this paperboat reads (paperboat-package = 1 or 2; one version's entry is the same in
// both). An index's entry of a later one is passed over. 2 is the entry that asks for Paperboat 0.20.0 or later:
// whoever reads it takes the newest version that fits this Paperboat, which one before 0.20.0 does not.
inline constexpr std::int64_t kPackageFormat = 2;
// The first Paperboat that reads an example's `host` as the versions of its app (pb#1254): one before it compares them
// with its own version, so a package with such an example asks for this one or later.
inline constexpr const char* kExampleHostSince = "0.20.3";

struct PackageError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Where an add-on's bytes come from, always pinned. `type` says which fields are set.
struct AddonSource {
  std::string type;                    // git | url | path | registry | store
  std::string git, tag, commit;        // git: commit required (40 hex), tag for people
  std::string url, sha256;             // url: an archive and its SHA-256
  std::string path;                    // path: inside the package, relative, never ..
  std::string subdir;                  // git, url: the folder in the repository or archive that is the add-on (relative, never ..)
  std::string registry, version;       // registry: the ecosystem's (General, PyPI, …) at one version
  std::string store, artifact;         // store: a gated artifact ("sha256:<hex>"), pb#262
  std::vector<std::string> platforms;  // url, store: the machines it is built for, as written (aarch64 read as arm64; pb#415)
};

// The machines a source serves (pb#415): its `platforms`; a url source that names none is linux-x86_64's only, and
// a git, path or registry source is built or resolved on the machine, so it serves every one ("any").
std::vector<std::string> platforms_of(const AddonSource& s);
bool serves(const AddonSource& s, const std::string& platform);

// This machine: linux-x86_64, linux-arm64, darwin-arm64 or darwin-x86_64 ($PAPERBOAT_TEST_PLATFORM in the tests).
std::string host_platform();

// A prebuilt plugin the app installs with an add-on (a toolkit's <name>.plugin.wasm, simplicial#412): one file, the
// same on every platform, fetched and checked by paperboat and given to the app's install in PAPERBOAT_ADDON_PLUGIN.
struct AddonPlugin {
  std::string url, sha256;  // https, and its SHA-256 (64 lowercase hex)
};

// What one block of an add-on is, in words, for a search ([[addon.blocks]]): plain text within the limits of sentence() and
// aliases() (manifest.hpp).
struct BlockWords {
  std::string type;  // one of the add-on's `provides`
  std::string label, description;
  std::vector<std::string> alias;
};

struct Addon {
  std::string kind;  // matched against what installed apps and runtimes declare (pb#254)
  std::string name;
  AddonSource source;                 // the one for this machine (host_platform()), else the first listed
  std::vector<AddonSource> sources;   // every source listed: `source = [{ url, sha256, platforms }, …]` (pb#415)
  bool built_here = true;             // whether one of them serves this machine
  std::vector<std::string> provides;  // symbols in the kind's namespace: block types, modules, libraries
  std::vector<BlockWords> blocks;     // the words of those that are blocks, each once
  std::string host;                   // a range over the declaring app's or runtime's version
  bool optional = false;              // its failure doesn't fail the package
  std::string edition;                // installed only with an entitlement covering it (pb#262)
  std::string description;            // what it is, in a line (an example's, shown and searched before install, pb#296)
  std::vector<std::string> alias;     // other words for it, for a search (aliases(), manifest.hpp)
  std::string app;                    // the app it opens in, when it is opened in one (an example's, pb#296)
  AddonPlugin plugin;                 // none: url empty
};

struct PackageManifest {
  int format = 1;
  std::string name, version, label, description, license, publisher, repo;
  std::vector<std::string> alias;                   // other words for it, for a search (aliases(), manifest.hpp)
  std::string paperboat;                            // the range of Paperboat it needs
  std::string icon;                                 // its own icon, a path inside the package (.svg or .png); "" for the generic one
  std::map<std::string, std::string> dependencies;  // package -> range
  std::vector<std::string> entitlement;             // "publisher/product": a paid package (pb#262)
  std::vector<std::string> editions;
  std::vector<Addon> addons;
  std::vector<std::string> unknown;  // the keys passed over (decides(), manifest.hpp): `package check` names them
  std::vector<std::string> odd;      // the words that don't count, and why: it warns about them

  bool paid() const { return !entitlement.empty(); }
};

// Reads and checks a manifest; a PackageError names the key and what is wrong ("addon[1].source.commit: missing").
PackageManifest parse_package(std::string_view toml, const std::filesystem::path& source = "<memory>");
PackageManifest load_package(const std::filesystem::path& file);

nlohmann::json to_json(const PackageManifest& p);

// Whether `url` is a repository a published package may name: https, git, ssh or user@host:path; never a local path,
// a transport helper, or a host, user or path starting with "-" (pb#254).
bool valid_git_url(std::string_view url);

// Whether `name` is a safe kind or add-on name (letters, digits, . _ -; never anything a shell reads).
bool valid_addon_name(std::string_view name);

}  // namespace paperboat
