// The modules `paperboat module build` made, kept so that the same build is not run twice: the build image gives the
// same station.wasm for the same sources (pb#300), so what was built once is taken from
//   PAPERBOAT_HOME/cache/builds/<key>/station.wasm, station.wasm.json, web-parts/, sha256
#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace paperboat::module_builds {

namespace fs = std::filesystem;

fs::path root();  // paths::home()/cache/builds

// What a build is made of: the image (ref@digest), the command run in it, the toolkits it links, and every file of
// `sources`, the folder the build is given
std::string key(const std::string& image, const nlohmann::json& command, const nlohmann::json& toolkits, const fs::path& sources);

// The module built as `key`, put into `work` as the build would have left it, and marked used now; false when there is
// none, or it isn't whole
bool take(const fs::path& root, const std::string& key, const fs::path& work);

// Keeps what a build left in `work`: its module, its record and the web parts of `toolkits` (files only, never a link
// the build made). Then the builds over the limit go (module_cache::over_limit). A cache that can't be written stays as
// it was.
void keep(const fs::path& root, const std::string& key, const fs::path& work, const std::vector<std::string>& toolkits) noexcept;

struct Removed {
  fs::path path;
  std::uintmax_t bytes = 0;
};
// The builds unused for `unused`, and what a writer that stopped left a day ago
std::vector<Removed> prune(const fs::path& root, std::chrono::hours unused, bool dry_run);

}  // namespace paperboat::module_builds
