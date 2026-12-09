#pragma once

// A Paperboat package (pb#252, P1 pb#253): one paperboat-package.toml listing add-ons, each for whichever installed
// app or runtime declares its kind. A kind is an opaque string here: nothing in this file knows a kind or an app.
// The paid fields (entitlement, editions, an add-on's edition, store sources) are read and checked now and do
// nothing until the store is switched on (pb#262).

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace paperboat {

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
  std::vector<std::string> platforms;  // store: os-arch it is built for
};

// A prebuilt plugin the app installs with an add-on (a toolkit's <name>.plugin.wasm, simplicial#412): one file, the
// same on every platform, fetched and checked by paperboat and given to the app's install in PAPERBOAT_ADDON_PLUGIN.
struct AddonPlugin {
  std::string url, sha256;  // https, and its SHA-256 (64 lowercase hex)
};

struct Addon {
  std::string kind;  // matched against what installed apps and runtimes declare (pb#254)
  std::string name;
  AddonSource source;
  std::vector<std::string> provides;  // symbols in the kind's namespace: block types, modules, libraries
  std::string host;                   // a range over the declaring app's or runtime's version
  bool optional = false;              // its failure doesn't fail the package
  std::string edition;                // installed only with an entitlement covering it (pb#262)
  std::string description;            // what it is, in a line (an example's, shown and searched before install, pb#296)
  std::string app;                    // the app it opens in, when it is opened in one (an example's, pb#296)
  AddonPlugin plugin;                 // none: url empty
};

struct PackageManifest {
  int format = 1;
  std::string name, version, label, description, license, publisher, repo;
  std::string paperboat;                            // the range of Paperboat it needs
  std::string icon;                                 // its own icon, a path inside the package (.svg or .png); "" for the generic one
  std::map<std::string, std::string> dependencies;  // package -> range
  std::vector<std::string> entitlement;             // "publisher/product": a paid package (pb#262)
  std::vector<std::string> editions;
  std::vector<Addon> addons;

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
