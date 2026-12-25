#include "module_builds.hpp"

#include "paperboat/module_cache.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/sha256.hpp"

#include <algorithm>
#include <fstream>
#include <unistd.h>

namespace paperboat::module_builds {
namespace {

bool is_file(const fs::path& p) {
  std::error_code ec;
  return fs::is_regular_file(fs::symlink_status(p, ec));
}

bool is_folder(const fs::path& p) {
  std::error_code ec;
  return fs::is_directory(fs::symlink_status(p, ec));
}

// station.wasm, its record and `toolkits`' web parts from one folder to another
void copy_built(const fs::path& from, const fs::path& to, const std::vector<std::string>& toolkits) {
  fs::create_directories(to);
  for (const char* f : {"station.wasm", "station.wasm.json"}) fs::copy_file(from / f, to / f, fs::copy_options::overwrite_existing);
  if (!is_folder(from / "web-parts")) return;
  for (const auto& t : toolkits) {
    const fs::path part = from / "web-parts" / t;
    if (!is_folder(part)) continue;
    fs::create_directories(to / "web-parts" / t);
    for (const char* f : {"index.js", "index.css"})
      if (is_file(part / f)) fs::copy_file(part / f, to / "web-parts" / t / f, fs::copy_options::overwrite_existing);
  }
}

std::vector<std::string> folders_in(const fs::path& p) {
  std::vector<std::string> names;
  std::error_code ec;
  for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
    if (is_folder(it->path())) names.push_back(it->path().filename().string());
  return names;
}

std::uintmax_t size_of(const fs::path& p) {
  std::uintmax_t bytes = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
    if (is_file(it->path())) bytes += it->file_size(ec);
  return bytes;
}

}  // namespace

fs::path root() { return paths::home() / "cache" / "builds"; }

std::string key(const std::string& image, const nlohmann::json& command, const nlohmann::json& toolkits, const fs::path& sources) {
  std::vector<std::string> files;
  for (const auto& e : fs::recursive_directory_iterator(sources))
    if (e.is_regular_file()) files.push_back(e.path().lexically_relative(sources).generic_string());
  std::ranges::sort(files);
  nlohmann::json made = {{"image", image}, {"command", command}, {"toolkits", toolkits}, {"files", nlohmann::json::array()}};
  for (const auto& f : files) made["files"].push_back({f, sha256_file(sources / f)});
  return sha256_hex(made.dump());
}

bool take(const fs::path& root, const std::string& key, const fs::path& work) {
  const fs::path kept = root / key;
  try {
    if (!is_folder(kept) || !is_file(kept / "station.wasm") || !is_file(kept / "station.wasm.json")) return false;
    std::string sha;
    std::ifstream(kept / "sha256") >> sha;
    if (sha != sha256_file(kept / "station.wasm")) return false;
    copy_built(kept, work, folders_in(kept / "web-parts"));
    std::error_code ec;
    fs::last_write_time(kept / "station.wasm", fs::file_time_type::clock::now(), ec);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void keep(const fs::path& root, const std::string& key, const fs::path& work, const std::vector<std::string>& toolkits) noexcept {
  try {
    if (!is_file(work / "station.wasm") || !is_file(work / "station.wasm.json")) return;
    const fs::path next = root / (".new-" + std::to_string(::getpid()));
    std::error_code ec;
    fs::remove_all(next, ec);
    copy_built(work, next, toolkits);
    std::ofstream sha(next / "sha256");
    sha << sha256_file(next / "station.wasm") << "\n";
    sha.close();
    if (!sha) return;
    fs::remove_all(root / key, ec);
    fs::rename(next, root / key, ec);  // whole or not at all
    if (ec) {
      fs::remove_all(next, ec);
      return;
    }
    // A new one is kept, so the old ones go
    std::vector<module_cache::Entry> all;
    for (const auto& name : folders_in(root)) {
      if (name.starts_with(".")) continue;
      const auto used = fs::last_write_time(root / name / "station.wasm", ec);
      if (!ec) all.push_back({"", used, root / name});
    }
    for (const auto& p : module_cache::over_limit(std::move(all)))
      if (p != root / key) fs::remove_all(p, ec);
  } catch (const std::exception&) {
  }
}

std::vector<Removed> prune(const fs::path& root, std::chrono::hours unused, bool dry_run) {
  std::vector<Removed> out;
  const auto now = fs::file_time_type::clock::now();
  for (const auto& name : folders_in(root)) {
    const fs::path dir = root / name;
    std::error_code ec;
    const bool temp = name.starts_with(".");
    const auto when = fs::last_write_time(temp ? dir : dir / "station.wasm", ec);
    if (!ec && now - when < std::chrono::duration_cast<fs::file_time_type::duration>(temp ? std::chrono::hours(24) : unused))
      continue;
    out.push_back({dir, size_of(dir)});
  }
  if (!dry_run)
    for (const auto& r : out) {
      std::error_code ec;
      fs::remove_all(r.path, ec);
    }
  return out;
}

}  // namespace paperboat::module_builds
