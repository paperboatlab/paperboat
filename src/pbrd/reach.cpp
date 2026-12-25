// Where the pbr service goes (docs/pbr/api.md 6).
#include "reach.hpp"

#include "doors.hpp"

#include <paperboat/paths.hpp>

#include <cstdlib>

#include <toml++/toml.hpp>

#include <pwd.h>
#include <unistd.h>

namespace paperboat::pbrd {

namespace fs = std::filesystem;

namespace {

fs::path from_env(const char* name) {
  const char* v = std::getenv(name);
  return v && *v ? fs::path(v) : fs::path();
}

fs::path home_folder() {
  if (fs::path h = from_env("HOME"); !h.empty()) return h;
  const passwd* p = ::getpwuid(::getuid());  // before any thread
  return p && p->pw_dir ? fs::path(p->pw_dir) : fs::path();
}

// The folder of each hub in hubs.toml, which is read and never written here.
std::vector<fs::path> known_hubs() {
  std::vector<fs::path> out;
  std::error_code ec;
  const fs::path list = paths::home() / "hubs.toml";
  if (!fs::is_regular_file(list, ec)) return out;
  try {
    const toml::table t = toml::parse_file(list.string());
    if (const toml::array* hubs = t["hub"].as_array())
      for (const toml::node& node : *hubs)
        if (const toml::table* hub = node.as_table())
          if (const fs::path p = (*hub)["path"].value_or(std::string()); p.is_absolute()) out.push_back(p);
  } catch (const std::exception&) {  // a list that cannot be read names no folder
  }
  return out;
}

}  // namespace

Reach reach_of(const fs::path& socket) {
  Reach r;
  const auto add = [](std::vector<fs::path>& to, const fs::path& p) {
    std::error_code ec;
    const fs::path real = p.empty() ? fs::path() : fs::weakly_canonical(p, ec);
    if (!ec && !real.empty() && real != real.root_path()) to.push_back(real);  // never the whole file system
  };
  std::error_code ec;
  fs::create_directories(paths::home(), ec);  // a rule is for a folder that is there
  for (const fs::path& p : {home_folder(), paths::home(), paths::runtime_dir(), socket.parent_path(), from_env("TMPDIR")})
    add(r.write, p);
  for (const char* p : {"/tmp", "/mnt", "/media", "/srv", "/dev/null"}) add(r.write, p);
  // /run/media is made when a disk is first put there: until then, /run holds its place
  add(r.write, fs::is_directory("/run/media", ec) ? "/run/media" : "/run");
  for (const fs::path& hub : known_hubs()) add(r.write, hub);
  for (const char* p : {"/usr", "/etc", "/lib", "/lib64", "/proc", "/sys", "/dev"}) add(r.read, p);
  add(r.read, paths::exe_dir().parent_path());
  add(r.read, from_env("PAPERBOAT_DATA_DIR"));
  return r;
}

Reach reach_of(const Opening& lease) {
  Reach r;
  for (std::size_t i = 0; i < lease.held.size() && i < lease.door.folders.size(); ++i)
    // the open folder itself, whatever its name leads to by now
    (lease.door.folders[i].root.write ? r.write : r.read).push_back("/proc/self/fd/" + std::to_string(lease.held[i]));
  std::error_code ec;
  const fs::path downloads = paths::home() / "cache" / "pbr" / "exports";
  fs::create_directories(downloads, ec);
  r.write.push_back(downloads);
  r.write.emplace_back("/dev/null");
  for (const char* p : {"/usr", "/etc", "/lib", "/lib64", "/dev/urandom"}) r.read.emplace_back(p);
  return r;
}

}  // namespace paperboat::pbrd
