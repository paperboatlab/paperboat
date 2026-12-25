// The finished files the service deletes (docs/pbr/api.md 2.3).
#include "retention.hpp"

#include "changes.hpp"  // lock_of
#include "shared.hpp"

#include <algorithm>
#include <cerrno>
#include <tuple>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using pbr::Value;

namespace {

struct Run {
  std::string created;  // the manifest's time, without its Z, so that a fraction sorts after the whole second
  fs::file_time_type changed;
  fs::path at;
  std::string path;  // beneath the root, as the file it is or will be
};

Run run_of(const fs::path& at, std::string path, const Value* manifest) {
  Run r;
  r.at = at;
  r.path = std::move(path);
  if (const Value* v = manifest ? manifest->find("created") : nullptr; v && v->is_datetime()) {
    r.created = v->as_string();
    if (r.created.ends_with('Z')) r.created.pop_back();
  }
  std::error_code ec;
  r.changed = fs::last_write_time(at, ec);
  return r;
}

// A run locked against the programs that hold it, each with a shared flock on its folder (or its file, in the zip form).
// Where the system or the drive has no such lock nobody holds one.
class Alone {
 public:
  explicit Alone(const fs::path& run) : fd_(::open(run.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)) {
    held_ = fd_ >= 0 && ::flock(fd_, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
  }
  ~Alone() {
    if (fd_ >= 0) ::close(fd_);
  }
  Alone(const Alone&) = delete;
  Alone& operator=(const Alone&) = delete;
  bool held() const { return held_; }  // by another

 private:
  int fd_;
  bool held_ = false;
};

// Deletes all but the `keep` newest. One whose time cannot be read is the oldest. Each goes under the lock an edit of
// it takes, unless `spare` answers true for it then.
void remove_past(std::vector<Run> runs, std::size_t keep, const Going& going,
                 const std::function<bool(const fs::path&)>& spare = {}) {
  std::sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) {
    return std::tie(a.created, a.changed, a.at) > std::tie(b.created, b.changed, b.at);
  });
  for (std::size_t i = keep; i < runs.size(); ++i) {
    const std::shared_ptr<std::mutex> one = lock_of(runs[i].at);
    const std::lock_guard held(*one);
    if (spare && spare(runs[i].at)) continue;
    const Alone alone(runs[i].at);
    if (alone.held()) continue;
    going(runs[i].path);
    try {
      pbr::Beneath::to_write(runs[i].at).remove();
    } catch (const std::exception&) {  // it stays, and is asked for again next time
    }
  }
}

// A folder's files and folders: no link, and nothing that would hold a reader for ever.
std::vector<fs::path> entries(const fs::path& folder) {
  using What = pbr::Beneath::What;
  std::vector<fs::path> out;
  try {
    for (const auto& [name, what] : pbr::Beneath::to_read(folder).list())
      if (what == What::file || what == What::folder) out.push_back(folder / fs::path(name));
  } catch (const std::exception&) {  // gone, or a link by now
  }
  return out;
}

std::optional<std::string> primary_path(const pbr::Container& c) {
  const Value* src = primary_source(c.manifest, c.kind);
  if (!src) return std::nullopt;
  return src->string_or("path");
}

std::string origin(const pbr::Container& c, const char* key) {
  const Value* o = c.manifest.find("origin");
  return o && o->is_table() ? o->string_or(key) : std::string();
}

// A title, a view saved or a value corrected each leave an edit mark (container.md 2.8): a person's work.
bool marked(const pbr::Container& c) { return c.manifest.find("edit") != nullptr; }

}  // namespace

void retain_auto(const Root& root, const std::string& made, const Limits& limits, const Going& going) {
  const File mine = open_file(root, made, limits);
  if (origin(*mine.c, "saved") != "auto") return;
  const Value* kind = kind_file(mine.c->kind);
  const Value* keep = kind ? kind->find("retention") : nullptr;
  if (!keep || keep->as_int() < 1) return;

  const std::string app = origin(*mine.c, "app");
  const std::optional<std::string> source = primary_path(*mine.c);
  const std::string dir = made.substr(0, made.rfind('/') + 1);  // empty at the root
  std::vector<Run> runs;
  for (const fs::path& at : entries(root.dir / fs::path(dir))) {
    const std::string name = at.filename().string(), path = dir + name;
    if (!name.ends_with(".pbr") || name.starts_with(".") || path == made || under(path, root.readonly_paths)) continue;
    try {
      const File f = open_file(root, path, limits);
      if (f.c->opens == pbr::Opens::kind && f.c->kind == mine.c->kind && !f.c->stopped &&
          origin(*f.c, "saved") == "auto" && origin(*f.c, "app") == app && primary_path(*f.c) == source && !marked(*f.c))
        runs.push_back(run_of(at, path, &f.c->manifest));
    } catch (const std::exception&) {  // what cannot be read is not known to be automatic
    }
  }
  // `made` is one of those kept. One edited since it was read above stays too.
  remove_past(std::move(runs), static_cast<std::size_t>(keep->as_int()) - 1, going, [&](const fs::path& at) {
    try {
      return marked(*open_file(root, dir + at.filename().string(), limits).c);
    } catch (const std::exception&) {
      return true;
    }
  });
}

void retain_runs(const fs::path& dir, const std::string& group, std::size_t keep, const std::string& made,
                 const std::function<bool(const fs::path&)>& writing, const Going& going) {
  std::vector<Run> runs;
  for (const fs::path& at : entries(group.empty() ? dir : dir / fs::path(group.substr(0, group.size() - 1)))) {
    const std::string name = at.filename().string();
    const bool finished = name.ends_with(".pbr") && !name.starts_with(".");
    const bool left = name.starts_with(".") && name.ends_with(".pbr.writing");
    if ((!finished && !left) || group + name == made || (left && writing(at))) continue;
    const std::string path = group + (left ? name.substr(1, name.size() - 1 - std::string_view(".writing").size()) : name);
    try {
      const pbr::Container c = pbr::Container::open(at);
      runs.push_back(run_of(at, path, &c.manifest));
    } catch (const std::exception&) {  // the spool is the service's own: what cannot be read goes first
      runs.push_back(run_of(at, path, nullptr));
    }
  }
  remove_past(std::move(runs), made.empty() ? keep : keep - 1, going);
}

}  // namespace paperboat::pbrd
