// GET find (docs/pbr/api.md 2.7).
#include "find.hpp"

#include "shared.hpp"
#include "writes.hpp"

#include <algorithm>
#include <optional>

#include <sys/stat.h>

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using pbr::Value;

namespace {

constexpr int kDeepest = 64;      // folders inside folders
constexpr std::size_t kKept = 4096;  // heads kept at once, those of files since gone among them

// The .pbr files under `dir` (empty, or ending in /): no link is followed and no hidden folder entered. A file that is
// being written, or was left, is named as the file it will be.
void walk(const Root& root, const std::string& dir, bool deep, std::vector<std::string>& out, int depth = 0) {
  std::error_code ec;
  for (fs::directory_iterator it(root.dir / fs::path(dir), ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code no;
    if (it->is_symlink(no) || no) continue;
    const bool folder = it->is_directory(no);
    if (!folder && !it->is_regular_file(no)) continue;
    const std::string name = it->path().filename().string();
    if (pbr::path_problem(name)) continue;  // a name no route takes
    if (!name.starts_with(".")) {
      if (name.ends_with(".pbr")) out.push_back(dir + name);
      else if (folder && deep && depth < kDeepest) walk(root, dir + name + "/", deep, out, depth + 1);
    } else if (folder && name.ends_with(".pbr.writing")) {
      const std::string file = name.substr(1, name.size() - 1 - std::string_view(".writing").size());
      if (!fs::exists(fs::symlink_status(it->path().parent_path() / fs::path(file), no))) out.push_back(dir + file);
    }
  }
}

// A time of the query, without its Z, so that two compare as text.
std::optional<std::string> time_of(const Request& r, const char* key) {
  const std::string given = query(r, key);
  if (given.empty()) return std::nullopt;
  Value t = Value::table();
  t.set(key, given);
  make_time(t, key);
  return given.substr(0, given.size() - 1);
}

std::optional<bool> flag_of(const Request& r, const char* key) {
  const std::string given = query(r, key);
  if (given.empty()) return std::nullopt;
  if (given != "true" && given != "false") invalid(std::string(key) + " is true or false");
  return given == "true";
}

std::string created_of(const ojson& head) {
  if (!head.contains("created") || !head["created"].is_string()) return {};
  std::string s = head["created"].get<std::string>();
  if (s.ends_with('Z')) s.pop_back();
  return s;
}

}  // namespace

Index::Entry Index::entry(const Root& root, const std::string& path, const Limits& limits, const Writes& writes) {
  const fs::path at = resolve(root, path, limits.path_bytes);
  // Only a zip is kept: a folder's parts change without the folder saying so.
  struct stat st{};
  const bool zip = ::lstat(at.c_str(), &st) == 0 && S_ISREG(st.st_mode);
  Entry e;
  if (zip) {
#ifdef __APPLE__
    const timespec changed = st.st_mtimespec, moved = st.st_ctimespec;
#else
    const timespec changed = st.st_mtim, moved = st.st_ctim;
#endif
    constexpr std::int64_t second = 1'000'000'000;
    e.stamp = {static_cast<std::int64_t>(st.st_dev), static_cast<std::int64_t>(st.st_ino),
               static_cast<std::int64_t>(st.st_size), changed.tv_sec * second + changed.tv_nsec,
               moved.tv_sec * second + moved.tv_nsec};
    const std::lock_guard lock(mutex_);
    if (const auto found = files_.find(at); found != files_.end() && found->second.stamp == e.stamp)
      return found->second;
  }

  const File f = open_file(root, path, limits);
  e.head = head_json(f, writes.writing(f.at));
  e.head.erase("path");  // as this root names it: another root's finds read the same head
  if (const Value* src = f.c->manifest.find("source"); src && src->is_array())
    for (const auto& s : src->items())
      if (s.is_table()) e.sources.push_back(s.string_or("path"));
  if (zip) {
    const std::lock_guard lock(mutex_);
    if (files_.size() >= kKept) files_.clear();  // read again as they are asked for
    files_[at] = e;
  }
  return e;
}

Response Index::find(const Root& root, const Request& r, const Limits& limits, const Writes& writes) {
  std::string dir = query(r, "dir");
  if (dir.ends_with('/')) dir.pop_back();
  if (!dir.empty()) {
    if (!fs::is_directory(resolve(root, dir, limits.path_bytes))) missing("no folder " + dir);
    dir += '/';
  }
  const std::string kind = query(r, "kind"), app = query(r, "app"), source = query(r, "source"),
                    state = query(r, "state");
  const std::optional<std::string> since = time_of(r, "since"), until = time_of(r, "until");
  const std::optional<bool> edited = flag_of(r, "edited");
  const bool deep = flag_of(r, "deep").value_or(false);

  std::vector<std::string> paths;
  walk(root, dir, deep, paths);
  std::vector<std::pair<std::string, ojson>> found;  // by when each was made
  for (const std::string& path : paths) {
    Entry e;
    try {
      e = entry(root, path, limits, writes);
    } catch (const std::exception&) {  // what cannot be read has no head to list
      continue;
    }
    ojson head = {{"path", path}};
    head.update(e.head);
    const std::string created = created_of(head);
    if (!kind.empty() && head["kind"] != kind) continue;
    if (!app.empty() && head["origin"].value("app", std::string()) != app) continue;
    if (!state.empty() && head["state"] != state) continue;
    if (edited && head["edited"] != *edited) continue;
    if (!source.empty() && std::find(e.sources.begin(), e.sources.end(), source) == e.sources.end()) continue;
    if ((since || until) && created.empty()) continue;
    if ((since && created < *since) || (until && created > *until)) continue;
    found.emplace_back(created, std::move(head));
  }
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
    if (a.first != b.first) return a.first > b.first;
    return a.second["path"] < b.second["path"];
  });

  ojson files = ojson::array();
  for (auto& [created, head] : found) files.push_back(std::move(head));
  return json_answer({{"files", files}});
}

}  // namespace paperboat::pbrd
