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
#include <tuple>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif
#ifdef __APPLE__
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

// The cache trusts its writers (docs/runtime.md), so only this user may be one: the .cwasm and the folders from root
// down to it must each be this user's, not a symlink, and writable by no one else. Anything else is not loaded
bool trusted(const fs::path& root, const fs::path& f) {
#ifdef _WIN32
  (void)root, (void)f;  // %LOCALAPPDATA% is the user's own; its ACLs aren't read here
  return true;
#else
  const auto own = [](const fs::path& p, bool dir) {
    struct stat st{};
    if (::lstat(p.c_str(), &st) != 0 || (dir ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode))) return false;
    return st.st_uid == ::geteuid() && (st.st_mode & (S_IWGRP | S_IWOTH)) == 0;
  };
  const fs::path cpu_dir = f.parent_path(), version_dir = cpu_dir.parent_path();
  return own(f, false) && own(cpu_dir, true) && own(version_dir, true) && own(root, true);
#endif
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
  if (!fs::is_regular_file(f, ec) || !trusted(root, f)) return std::nullopt;
  fs::last_write_time(f, fs::file_time_type::clock::now(), ec);  // used now; a read-only cache still loads
  return f;
}

std::string header(const Key& k, std::string_view payload) {
  check(k);
  return "paperboat-cwasm 1\nwasmtime " + k.wasmtime + "\ncpu " + k.cpu + "\nmodule " + k.sha256 + "\npayload " + sha256_hex(payload) +
         "\nbytes " + std::to_string(payload.size()) + "\n\n";
}

std::optional<std::string_view> payload(std::string_view file, const Key& k) {
  // The header's own end, then exactly the header this payload would have: its size first (cheap: a torn file stops
  // here), then its sha256 (a flipped bit)
  const auto end = file.find("\n\n");
  if (end == std::string_view::npos || end > 512) return std::nullopt;
  const std::string_view head = file.substr(0, end + 2), rest = file.substr(end + 2);
  const std::string size_line = "\nbytes " + std::to_string(rest.size()) + "\n\n";
  if (!head.ends_with(size_line)) return std::nullopt;
  if (head != header(k, rest)) return std::nullopt;
  return rest;
}

std::optional<std::string> load(const fs::path& root, const Key& k, bool* refused) {
  if (refused) *refused = false;
  const auto f = find(root, k);
  if (!f) return std::nullopt;
  std::ifstream in(*f, std::ios::binary);
  std::string bytes{std::istreambuf_iterator<char>(in), {}};
  if (in.bad()) return std::nullopt;  // unreadable now: a miss
  const auto p = payload(bytes, k);
  if (!p) {
    if (refused) *refused = true;
    return std::nullopt;
  }
  bytes.erase(0, bytes.size() - p->size());
  return bytes;
}

void write_new(const fs::path& p, std::string_view bytes) {
#ifdef _WIN32
  const int fd = ::_wopen(p.c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
  const int fd = ::open(p.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
#endif
  if (fd < 0) throw std::runtime_error("can't make " + p.string() + ": " + std::strerror(errno));
  bool ok = true;
  for (std::size_t done = 0; ok && done < bytes.size();) {
    const auto chunk = static_cast<unsigned>(std::min<std::size_t>(bytes.size() - done, 1u << 30));
#ifdef _WIN32
    const auto n = ::_write(fd, bytes.data() + done, chunk);
#else
    const auto n = ::write(fd, bytes.data() + done, chunk);
#endif
    if (n < 0 && errno == EINTR) continue;
    ok = n > 0;
    if (ok) done += static_cast<std::size_t>(n);
  }
  const int saved = errno;
#ifdef _WIN32
  ok = ok && ::_commit(fd) == 0;  // on disk before the rename: a crash leaves no torn .cwasm under its name
  ::_close(fd);
#else
  ok = ok && ::fsync(fd) == 0;
  ok = ::close(fd) == 0 && ok;
#endif
  if (!ok) {
    std::error_code ec;
    fs::remove(p, ec);
    throw std::runtime_error("can't write " + p.string() + ": " + std::strerror(saved ? saved : errno));
  }
}

std::vector<fs::path> over_limit(std::vector<Entry> entries) {
  // each group in one run, the last used first
  std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return std::tie(a.group, b.used) < std::tie(b.group, a.used); });
  const auto since = fs::file_time_type::clock::now() - std::chrono::duration_cast<fs::file_time_type::duration>(kUnused);
  std::vector<fs::path> out;
  for (std::size_t i = 0, rank = 0; i < entries.size(); ++i) {
    rank = i && entries[i].group == entries[i - 1].group ? rank + 1 : 0;
    if (rank >= kKept || entries[i].used < since) out.push_back(entries[i].path);
  }
  return out;
}

fs::path store(const fs::path& root, const Key& k, std::string_view cwasm) {
  const fs::path f = file(root, k);
  private_dirs(root, f.parent_path());
  std::random_device rd;
  const fs::path tmp = f.parent_path() / ("." + f.filename().string() + ".tmp-" + std::to_string(rd()));
  write_new(tmp, header(k, cwasm) + std::string(cwasm));  // throws leaving nothing: a name taken is never ours to remove
  try {
    fs::rename(tmp, f);  // atomic: another process loading it sees the old file or the new one
  } catch (...) {
    std::error_code ec;
    fs::remove(tmp, ec);
    throw;
  }
#ifndef _WIN32
  if (const int dir = ::open(f.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); dir >= 0) {  // the rename too
    ::fsync(dir);
    ::close(dir);
  }
#endif
  // A new one is written, so the old ones go, each Wasmtime version's on its own. A station that loaded one has read it
  // into its memory; on Windows one being read right now stays (the remove fails, which is no error)
  std::vector<Entry> all;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const fs::path p = it->path();
    if (it->is_symlink(ec) || !it->is_regular_file(ec) || p.extension() != ".cwasm" || p.filename().string().starts_with(".")) continue;
    const auto used = it->last_write_time(ec);
    if (!ec) all.push_back({p.lexically_relative(root).begin()->string(), used, p});
  }
  for (const auto& p : over_limit(std::move(all)))
    if (p != f) fs::remove(p, ec);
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
    out.push_back({p, it->file_size(ec), !cwasm});
  }
  if (dry_run) return out;
  for (const auto& r : out) fs::remove(r.path, ec);
  std::ranges::sort(dirs, std::greater{});  // the deepest first
  for (const auto& d : dirs)
    if (fs::is_empty(d, ec)) fs::remove(d, ec);
  return out;
}

}  // namespace paperboat::module_cache
