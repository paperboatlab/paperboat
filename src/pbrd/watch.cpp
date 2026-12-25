// Events for watching (docs/pbr/api.md 4).
#include "watch.hpp"

#include "find.hpp"
#include "shared.hpp"
#include "writes.hpp"

#include <fstream>
#include <set>

#include <sys/stat.h>

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using pbr::Value;

namespace {

constexpr std::chrono::milliseconds kBetweenGrew{250};  // at most four a second for a file
constexpr std::chrono::seconds kRetiredFor{60};
constexpr std::chrono::milliseconds kLook{250};   // how late a change from outside may be seen
constexpr std::chrono::seconds kQuiet{10};        // a reader that went away is found by writing to it
constexpr std::chrono::minutes kFollowed{10};     // how long after its last news a written file is still looked at

using Stamp3 = std::array<std::int64_t, 3>;

struct There {
  bool folder = false, file = false;
  Stamp3 stamp = {};
};

// What is at `p`, not following a link.
There there(const fs::path& p) {
  struct stat st{};
  if (::lstat(p.c_str(), &st) != 0) return {};
#ifdef __APPLE__
  const timespec changed = st.st_mtimespec;
#else
  const timespec changed = st.st_mtim;
#endif
  return {S_ISDIR(st.st_mode), S_ISREG(st.st_mode), {static_cast<std::int64_t>(st.st_ino), static_cast<std::int64_t>(st.st_size), changed.tv_sec * std::int64_t{1'000'000'000} + changed.tv_nsec}};
}

}  // namespace

// ---- the bell ----

void Bell::ring() {
  {
    const std::lock_guard lock(mutex_);
    ++rings_;
  }
  rung_.notify_all();
}

void Bell::wait(std::uint64_t& seen, std::chrono::milliseconds at_most) {
  std::unique_lock lock(mutex_);
  rung_.wait_for(lock, at_most, [&] { return rings_ != seen; });
  seen = rings_;
}

void Bell::retired(const fs::path& path) {
  const std::lock_guard lock(mutex_);
  const auto now = std::chrono::steady_clock::now();
  std::erase_if(retired_, [&](const auto& r) { return now - r.second > kRetiredFor; });
  retired_[path] = now;
}

bool Bell::was_retired(const fs::path& path) const {
  const std::lock_guard lock(mutex_);
  const auto found = retired_.find(path);
  return found != retired_.end() && std::chrono::steady_clock::now() - found->second <= kRetiredFor;
}

// ---- a watch ----

namespace {

// Reads what a table's file has gained: its whole rows, and the t of the last.
template <class Table>
void read_on(const fs::path& file, Table& t) {
  const There at = there(file);
  if (!at.file) return;
  if (static_cast<std::uint64_t>(at.stamp[1]) < t.read) t = {t.id, t.part};  // written anew
  std::ifstream in;
  try {
    in = pbr::Beneath::to_read(file).read();
  } catch (const std::exception&) {
    return;
  }
  in.seekg(static_cast<std::streamoff>(t.read));
  char chunk[65536];
  while (in) {
    in.read(chunk, sizeof chunk);
    const std::streamsize n = in.gcount();
    for (std::streamsize i = 0; i < n; ++i) {
      const char ch = chunk[i];
      if (ch == '"') t.quoted = !t.quoted;
      if (!t.quoted && ch == '\n') {
        if (t.lines > 0) {  // the first is the header
          try {
            t.t = pbr::parse_double(t.first);
          } catch (const std::exception&) {
          }
        }
        ++t.lines;
        t.first.clear();
        t.past_first = false;
      } else if (!t.quoted && ch == ',') {
        t.past_first = true;
      } else if (!t.past_first && t.first.size() < 64) {
        t.first += ch;
      }
    }
    t.read += static_cast<std::uint64_t>(n);
  }
}

}  // namespace

Watch::Watch(Root root, std::string dir, std::string path, const Writes& writes, const Bell& bell, Limits limits)
    : root_(std::move(root)), dir_(std::move(dir)), path_(std::move(path)), writes_(writes), bell_(bell), limits_(limits) {
  if (!path_.empty() && !dir_.empty()) invalid("events takes a folder, dir, or a file, path");
  if (!path_.empty()) (void)resolve(root_, path_, limits_.path_bytes, false);
  if (dir_.ends_with('/')) dir_.pop_back();
  if (!dir_.empty()) {
    if (!fs::is_directory(resolve(root_, dir_, limits_.path_bytes))) missing("no folder " + dir_);
    dir_ += '/';
  }
  std::vector<std::string> paths = path_.empty() ? pbr_files(root_, dir_, false) : std::vector<std::string>{path_};
  for (const std::string& p : paths) look_at(p, std::chrono::steady_clock::now(), nullptr);
}

Watch::Watch(Root root, const Writes& writes, const Bell& bell, Limits limits)
    : root_(std::move(root)), writes_(writes), bell_(bell), limits_(limits), following_(true) {}

void Watch::follow(const std::string& path, bool fresh, std::chrono::steady_clock::time_point now) {
  if (!files_.contains(path)) {
    if (fresh) files_[path] = {};
    else look_at(path, now, nullptr);
  }
  files_[path].changed = now;
}

bool Watch::writing() const {
  return std::any_of(files_.begin(), files_.end(), [](const auto& f) { return f.second.is == Is::writing; });
}

Watch::Seen Watch::see(const std::string& path, Seen s) const {
  try {
    (void)resolve(root_, path, limits_.path_bytes, false);  // still through no link
  } catch (const ApiError&) {
    return {};
  }
  const fs::path at = root_.dir / fs::path(path), folder = writing_folder(at);
  const There file = there(at), writing = there(folder);
  const bool live = writing.folder && writes_.writing(folder);

  if (writing.folder && (live || !(file.file || file.folder))) {
    s.is = Is::writing;
    s.live = live;
    const There manifest = there(folder / std::string(pbr::kManifest));
    if (manifest.stamp != s.stamp) {
      try {  // one being written this instant is read at the next look
        const pbr::Container c = pbr::Container::open(folder);
        s.kind = c.kind;
        std::map<std::string, Table> tables;
        const Value* results = c.manifest.find("results");
        if (const Value* list = results && results->is_table() ? results->find("table") : nullptr;
            list && list->is_array())
          for (const auto& x : list->items()) {
            if (!x.is_table()) continue;
            const std::string id = x.string_or("id"), part = x.string_or("part");
            if (!part.starts_with("tables/") || pbr::path_problem(part)) continue;
            const auto kept = s.tables.find(id);
            tables[id] = kept != s.tables.end() && kept->second.part == part ? kept->second : Table{id, part};
          }
        s.tables = std::move(tables);
        s.stamp = manifest.stamp;
      } catch (const std::exception&) {
      }
    }
    for (auto& [id, t] : s.tables) read_on(folder / fs::path(t.part), t);
    return s;
  }

  if (!file.file && !file.folder) return {};
  // a folder's manifest is written anew with each change
  const Stamp3 stamp = file.folder ? there(at / std::string(pbr::kManifest)).stamp : file.stamp;
  if (s.is != Is::file || stamp != s.stamp) {
    try {
      const File f = open_file(root_, path, limits_);
      s.kind = f.c->kind;
      const auto marks = pbr::marks(f.c->manifest);
      s.marks = static_cast<int>(marks.size());
      s.mark = !marks.empty() && marks.back().entry ? value_json(*marks.back().entry).dump() : std::string();
      const Value* source = primary_source(f.c->manifest, f.c->kind);
      s.source = source ? std::optional(source->string_or("path")) : std::nullopt;
      s.source_hash = source ? source->string_or("sha256") : std::string();
      s.stamp = stamp;
      s.source_stamp = {};
    } catch (const std::exception&) {  // one being copied in is read when it is whole
      return s;
    }
  }
  s.is = Is::file;
  s.live = false;
  s.tables.clear();
  if (s.source) {
    Stamp3 now = {};
    try {
      now = there(resolve(root_, *s.source, limits_.path_bytes)).stamp;
    } catch (const std::exception&) {
    }
    if (now != s.source_stamp || s.source_state.empty()) {
      s.source_stamp = now;
      s.source_state = source_state_of(root_, *s.source, s.source_hash, limits_);
    }
  }
  return s;
}

void Watch::look_at(const std::string& path, std::chrono::steady_clock::time_point now, std::vector<Event>* out) {
  const auto found = files_.find(path);
  const Seen before = found == files_.end() ? Seen{} : found->second;
  Seen after = see(path, before);

  bool said = false;
  auto say = [&](const char* name, const ojson& more = ojson::object()) {
    if (!out) return;
    said = true;
    ojson data = {{"root", root_.id}, {"path", path}, {"kind", after.is == Is::nothing ? before.kind : after.kind}};
    data.update(more);
    out->push_back({name, std::move(data)});
  };

  if (after.is == Is::writing) {
    if (before.is != Is::writing) say("pbr.writing");
    else if (before.live && !after.live) say("pbr.stopped");
    std::uint64_t rows = 0;
    ojson tables = ojson::array();
    for (const auto& [id, t] : after.tables) {
      const std::uint64_t n = t.lines > 0 ? t.lines - 1 : 0;
      rows += n;
      tables.push_back({{"id", id}, {"rows", n}, {"t", t.t ? ojson(*t.t) : ojson(nullptr)}});
    }
    if (!out) {
      after.rows = rows;
    } else if (rows > after.rows && now - after.grew >= kBetweenGrew) {
      say("pbr.grew", {{"tables", tables}});
      after.rows = rows;
      after.grew = now;
    }
  } else if (after.is == Is::file) {
    after.rows = 0;
    if (before.is == Is::writing && before.live && there(writing_folder(root_.dir / fs::path(path))).folder) {
      say("pbr.stopped");  // a rewrite of this name that was left
    } else if (before.is != Is::file) {
      say("pbr.finished");
    } else if (before.stamp != after.stamp) {
      if (after.marks > 0 && (after.marks != before.marks || after.mark != before.mark))
        say("pbr.edited", {{"n", after.marks}, {"mark", ojson::parse(after.mark, nullptr, false)}});
      else
        say("pbr.finished");  // written again
    }
    if (before.is == Is::file && before.source == after.source && !before.source_state.empty()) {
      if (after.source_state == "stale" && before.source_state != "stale") say("pbr.stale");
      if (after.source_state == "current" && before.source_state != "current") say("pbr.current");
    }
  } else if (before.is != Is::nothing) {
    say("pbr.removed", {{"reason", bell_.was_retired(root_.dir / fs::path(path)) ? "retention" : "user"}});
  }

  after.changed = said ? now : before.changed;
  if (after.is == Is::nothing && !following_) files_.erase(path);
  else files_[path] = std::move(after);
}

Response events(const Root& root, const Request& r, const Writes& writes, Bell& bell, const Limits& limits) {
  auto watch = std::make_shared<Watch>(root, query(r, "dir"), query(r, "path"), writes, bell, limits);
  Response out;
  out.headers = {{"Content-Type", "text/event-stream"}, {"Cache-Control", "no-store"}};
  out.stream = [watch, &bell](const Write& write) -> Headers {
    if (!write(": watching\n\n")) return {};  // the reader hears at once that what changes from now on is told
    std::uint64_t seen = 0;
    auto told = std::chrono::steady_clock::now();
    for (;;) {
      bell.wait(seen, kLook);
      const auto now = std::chrono::steady_clock::now();
      for (const Event& e : watch->look(now)) {
        if (!write("event: " + e.name + "\ndata: " + e.data.dump() + "\n\n")) return {};
        told = now;
      }
      if (now - told >= kQuiet) {
        if (!write(": here\n\n")) return {};
        told = now;
      }
    }
  };
  return out;
}

std::vector<Event> Watch::look(std::chrono::steady_clock::time_point now) {
  if (following_)
    std::erase_if(files_, [&](const auto& f) { return f.second.is != Is::writing && now - f.second.changed > kFollowed; });
  std::set<std::string> paths;
  for (const auto& [path, seen] : files_) paths.insert(path);
  if (!path_.empty()) paths.insert(path_);
  else if (!following_)
    for (std::string& p : pbr_files(root_, dir_, false)) paths.insert(std::move(p));
  std::vector<Event> out;
  for (const std::string& path : paths) look_at(path, now, &out);
  return out;
}

// ---- what the service writes ----

News::News(const Writes& writes, Bell& bell, Limits limits) : writes_(writes), bell_(bell), limits_(limits) {}

void News::follow(const Root& root, const std::string& path, bool fresh) {
  const std::lock_guard lock(mutex_);
  const auto at = roots_.try_emplace({root.lease, root.id}, root, writes_, bell_, limits_).first;
  at->second.follow(path, fresh, std::chrono::steady_clock::now());
}

std::vector<ojson> News::next(std::uint64_t& seen) {
  bool writing = false;
  {
    const std::lock_guard lock(mutex_);
    writing = writing_;
  }
  bell_.wait(seen, writing ? kLook : std::chrono::duration_cast<std::chrono::milliseconds>(kQuiet));
  const std::lock_guard lock(mutex_);
  std::vector<ojson> out;
  writing_ = false;
  for (auto& [whose, watch] : roots_) {
    for (Event& e : watch.look(std::chrono::steady_clock::now())) {
      ojson told = {{"event", e.name}};
      if (!whose.first.empty()) told["lease"] = whose.first;
      told.update(e.data);
      out.push_back(std::move(told));
    }
    writing_ = writing_ || watch.writing();
  }
  std::erase_if(roots_, [](const auto& w) { return w.second.idle(); });
  return out;
}

}  // namespace paperboat::pbrd
