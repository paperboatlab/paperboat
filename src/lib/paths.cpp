#include "paperboat/paths.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#endif

namespace paperboat::paths {

namespace {
std::string env(const char* key) {
  const char* v = std::getenv(key);
  return v ? v : "";
}

#ifndef _WIN32
// In the shared temporary folder another user could make `d` first and see or swap what goes in it (the socket, the
// session records, a token): it is a folder (no link) of ours, closed to others (an older paperboat's 0755 is closed
// now), or refused (pb#176). `instead`: the variable that puts it elsewhere.
fs::path own_dir(const fs::path& d, const std::string& instead) {
  ::mkdir(d.c_str(), 0700);  // fails when it is there: checked as any
  struct stat st{};
  if (::lstat(d.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
      ((st.st_mode & 077) != 0 && ::chmod(d.c_str(), 0700) != 0))
    throw std::runtime_error(d.string() + " is not a folder of this user's: remove it, or set " + instead);
  return d;
}
#endif
}  // namespace

void add_tool_dirs(bool overridable) {
#ifndef _WIN32
  std::string dirs;
  if (const char* v = overridable ? std::getenv("PAPERBOAT_TOOL_DIRS") : nullptr) dirs = v;
#ifdef __APPLE__
  else dirs = "/opt/homebrew/bin:/usr/local/bin:/opt/podman/bin:/Applications/Docker.app/Contents/Resources/bin";
#endif
  if (dirs.empty()) return;
  std::string path = env("PATH").empty() ? "/usr/bin:/bin:/usr/sbin:/sbin" : env("PATH");
  for (std::size_t at = 0; at <= dirs.size();) {
    const std::size_t end = std::min(dirs.find(':', at), dirs.size());
    if (const std::string d = dirs.substr(at, end - at); !d.empty() && (":" + path + ":").find(":" + d + ":") == std::string::npos) path += ":" + d;
    at = end + 1;
  }
  ::setenv("PATH", path.c_str(), 1);
#endif
}

fs::path home() {
  if (const auto v = env("PAPERBOAT_HOME"); !v.empty()) return v;
#ifdef _WIN32
  if (const auto v = env("LOCALAPPDATA"); !v.empty()) return fs::path(v) / "paperboat";
#endif
  if (const auto v = env("XDG_DATA_HOME"); !v.empty()) return fs::path(v) / "paperboat";
  return fs::path(env("HOME")) / ".local" / "share" / "paperboat";
}

fs::path runtime_dir() {
  if (const auto v = env("PAPERBOAT_RUNTIME_DIR"); !v.empty()) return v;
#ifdef _WIN32
  return home() / "run";
#else
  if (const auto v = env("XDG_RUNTIME_DIR"); !v.empty()) return fs::path(v) / "paperboat";
  return own_dir(fs::temp_directory_path() / ("paperboat-" + std::to_string(getuid())), "XDG_RUNTIME_DIR");
#endif
}

fs::path control_socket() { return runtime_dir() / "control.sock"; }

fs::path ipc_dir(const fs::path& socket) {
  fs::path d = socket.string() + ".ipc";
#ifndef _WIN32
  // room for "/<lease>/runtime.sock.tmp" (a lease is <pid>-<n> in hex; a runtime binds the .tmp, then renames it)
  constexpr std::size_t kLeaseRoom = 40;
  if (d.string().size() + kLeaseRoom <= sizeof(sockaddr_un{}.sun_path) - 1) return d;
  std::uint64_t h = 14695981039346656037ull;  // FNV-1a of the socket's path: two daemons never share a folder
  for (const char c : socket.string()) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
  static constexpr char kHex[] = "0123456789abcdef";
  std::string name(8, '0');
  for (std::size_t i = name.size(); i-- > 0; h >>= 4) name[i] = kHex[h & 0xF];
  d = own_dir(fs::path("/tmp") / ("paperboat-" + std::to_string(getuid())), "PAPERBOAT_RUNTIME_DIR to a shorter folder") / (name + ".ipc");
#endif
  return d;
}

fs::path exe_dir() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return fs::path(std::wstring(buf, n)).parent_path();
#elif defined(__APPLE__)
  char buf[4096];
  std::uint32_t n = sizeof buf;
  if (_NSGetExecutablePath(buf, &n) != 0) return fs::current_path();
  std::error_code ec;
  const auto p = fs::canonical(buf, ec);
  return ec ? fs::path(buf).parent_path() : p.parent_path();
#else
  std::error_code ec;
  const auto p = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::current_path() : p.parent_path();
#endif
}

std::string boot_id() {
#ifdef __APPLE__
  // a UUID made at each boot; kern.boottime moves when the clock is set, so a running Mac would seem to have restarted
  char uuid[64] = {};
  std::size_t n = sizeof uuid;
  if (::sysctlbyname("kern.bootsessionuuid", uuid, &n, nullptr, 0) != 0) return {};
  return std::string(uuid);
#endif
  std::ifstream f("/proc/sys/kernel/random/boot_id");
  std::string id;
  std::getline(f, id);
  return id;
}

fs::path link_out(const fs::path& folder, const fs::path& rel) {
  std::error_code ec;
  const fs::path own = fs::canonical(folder, ec);
  if (ec || rel.is_absolute()) return {};
  fs::path at;
  for (const fs::path& part : rel) {
    at /= part;
    // neither a plain file nor a plain folder: a symlink, or what a system has beside it (a Windows junction)
    const fs::file_type type = fs::symlink_status(folder / at, ec).type();
    if (type == fs::file_type::not_found) break;
    if (type == fs::file_type::regular || type == fs::file_type::directory) continue;
    const fs::path real = fs::canonical(folder / at, ec);
    if (ec) return at;
    const fs::path in = real.lexically_relative(own);
    if (in.empty() || *in.begin() == "..") return at;
  }
  return {};
}

}  // namespace paperboat::paths
