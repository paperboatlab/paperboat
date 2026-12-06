#include "paperboat/module_cache.hpp"

#include "paperboat/sha256.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace paperboat::module_cache {

namespace {

constexpr const char* kArch =
#if defined(__x86_64__) || defined(_M_X64)
    "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    "aarch64";
#else
    "other";
#endif

std::string trim(std::string_view s) {
  const auto b = s.find_first_not_of(" \t\r\n");
  if (b == std::string_view::npos) return {};
  return std::string(s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1));
}

// What this machine's CPU offers, as the key reads it: Linux's feature flags; elsewhere the CPU's name (macOS's
// machdep.cpu.brand_string, Windows' ProcessorNameString: libuv's, so Julia's Sys.cpu_info()[1].model)
std::string features_here() {
#if defined(_WIN32)
  char name[256] = {};
  DWORD size = sizeof name;
  if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString", RRF_RT_REG_SZ,
                   nullptr, name, &size) == ERROR_SUCCESS)
    return name;
  return {};
#elif defined(__APPLE__)
  char name[256] = {};
  std::size_t size = sizeof name;
  if (sysctlbyname("machdep.cpu.brand_string", name, &size, nullptr, 0) == 0) return name;
  return {};
#else
  std::ifstream in("/proc/cpuinfo");
  return cpu_features(std::string(std::istreambuf_iterator<char>(in), {}));
#endif
}

void check(const Key& k) {
  static const std::regex version(R"([0-9A-Za-z.+-]{1,64})"), cpu_re(R"([a-z0-9_]{1,16}-[0-9a-f]{16})"), sha(R"([0-9a-f]{64})");
  if (!std::regex_match(k.wasmtime, version) || k.wasmtime.find("..") != std::string::npos || !std::regex_match(k.cpu, cpu_re) ||
      !std::regex_match(k.sha256, sha))
    throw std::invalid_argument("not a module cache key: " + k.wasmtime + "/" + k.cpu + "/" + k.sha256);
}

void private_dirs(const fs::path& root, const fs::path& dir) {
  fs::create_directories(dir);
  for (fs::path d = dir; !d.empty() && d != root.parent_path(); d = d.parent_path()) {
    fs::permissions(d, fs::perms::owner_all, fs::perm_options::replace);
    if (d == root) break;
  }
}

bool is_temp(const fs::path& p) {
  const std::string n = p.filename().string();
  return n.starts_with(".") && n.find(".cwasm.tmp-") != std::string::npos;
}

}  // namespace

fs::path root() { return paths::home() / "cache" / "modules"; }

std::string cpu_key(std::string_view arch, std::string_view features) {
  std::istringstream in{std::string(features)};
  const std::set<std::string> words{std::istream_iterator<std::string>(in), {}};
  std::string joined;
  for (const auto& w : words) joined += (joined.empty() ? "" : " ") + w;
  return std::string(arch) + "-" + sha256_hex(joined).substr(0, 16);
}

std::string cpu_features(std::string_view cpuinfo) {
  std::istringstream in{std::string(cpuinfo)};
  for (std::string line; std::getline(in, line);) {
    if (trim(line).empty()) break;  // the first processor's block only
    const auto colon = line.find(':');
    if (colon == std::string::npos) continue;
    const std::string name = trim(std::string_view(line).substr(0, colon));
    if (name == "flags" || name == "Features") return trim(std::string_view(line).substr(colon + 1));
  }
  return {};
}

std::string cpu() {
  static const std::string here = cpu_key(kArch, features_here());
  return here;
}

Key key(std::string_view module, std::string_view wasmtime) { return {std::string(wasmtime), cpu(), sha256_hex(module)}; }

fs::path file(const fs::path& root, const Key& k) {
  check(k);
  return root / k.wasmtime / k.cpu / (k.sha256 + ".cwasm");
}

std::optional<fs::path> find(const fs::path& root, const Key& k) {
  const fs::path f = file(root, k);
  std::error_code ec;
  if (!fs::is_regular_file(f, ec)) return std::nullopt;
  fs::last_write_time(f, fs::file_time_type::clock::now(), ec);  // used now; a read-only cache still loads
  return f;
}

std::optional<std::string> load(const fs::path& root, const Key& k) {
  const auto f = find(root, k);
  if (!f) return std::nullopt;
  std::ifstream in(*f, std::ios::binary);
  std::string bytes{std::istreambuf_iterator<char>(in), {}};
  if (!in && !in.eof()) return std::nullopt;
  return bytes;
}

fs::path store(const fs::path& root, const Key& k, std::string_view cwasm) {
  const fs::path f = file(root, k);
  private_dirs(root, f.parent_path());
  std::random_device rd;
  const fs::path tmp = f.parent_path() / ("." + f.filename().string() + ".tmp-" + std::to_string(rd()));
  try {
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
      out.write(cwasm.data(), static_cast<std::streamsize>(cwasm.size()));
      out.close();
      if (!out) throw std::runtime_error("can't write " + tmp.string());
    }
    fs::rename(tmp, f);  // atomic: another process loading it sees the old file or the new one
  } catch (...) {
    std::error_code ec;
    fs::remove(tmp, ec);
    throw;
  }
  return f;
}

void forget(const fs::path& root, const Key& k) {
  std::error_code ec;
  fs::remove(file(root, k), ec);
}

std::vector<Removed> prune(const fs::path& root, std::chrono::hours unused, bool dry_run) {
  std::vector<Removed> out;
  std::error_code ec;
  if (!fs::is_directory(root, ec)) return out;
  const auto now = fs::file_time_type::clock::now();
  std::vector<fs::path> dirs;
  for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const fs::path p = it->path();
    if (it->is_symlink(ec)) continue;  // not ours: neither it nor what it points to is removed
    if (it->is_directory(ec)) {
      dirs.push_back(p);
      continue;
    }
    if (!it->is_regular_file(ec)) continue;
    const bool cwasm = p.extension() == ".cwasm" && !p.filename().string().starts_with(".");
    if (!cwasm && !is_temp(p)) continue;  // not ours: left alone
    const auto when = it->last_write_time(ec);
    if (ec || now - when < (cwasm ? std::chrono::duration_cast<fs::file_time_type::duration>(unused)
                                  : std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::hours(24))))
      continue;
    out.push_back({p, it->file_size(ec)});
  }
  if (dry_run) return out;
  for (const auto& r : out) fs::remove(r.path, ec);
  std::ranges::sort(dirs, std::greater{});  // the deepest first
  for (const auto& d : dirs)
    if (fs::is_empty(d, ec)) fs::remove(d, ec);
  return out;
}

}  // namespace paperboat::module_cache
