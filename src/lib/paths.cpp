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
  // In the shared temporary folder another user could make it first and see or swap what goes in it (the socket, the
  // session records, a token): it is a folder (no link) of ours, closed to others (an older paperboat's 0755 is
  // closed now), or refused (pb#176).
  const fs::path d = fs::temp_directory_path() / ("paperboat-" + std::to_string(getuid()));
  ::mkdir(d.c_str(), 0700);  // fails when it is there: checked as any
  struct stat st{};
  if (::lstat(d.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
      ((st.st_mode & 077) != 0 && ::chmod(d.c_str(), 0700) != 0))
    throw std::runtime_error(d.string() + " is not a folder of this user's: remove it, or set XDG_RUNTIME_DIR");
  return d;
#endif
}

fs::path control_socket() { return runtime_dir() / "control.sock"; }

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
  timeval tv{};
  std::size_t n = sizeof tv;
  if (::sysctlbyname("kern.boottime", &tv, &n, nullptr, 0) != 0) return {};
  return std::to_string(tv.tv_sec) + "." + std::to_string(tv.tv_usec);
#endif
  std::ifstream f("/proc/sys/kernel/random/boot_id");
  std::string id;
  std::getline(f, id);
  return id;
}

}  // namespace paperboat::paths
