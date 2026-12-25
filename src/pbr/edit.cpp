// The edit marks a writer leaves (container.md 2.8, 5.7; results.md "Edits").
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <cstdlib>

#include "internal.hpp"

#ifndef _WIN32
#include <pwd.h>
#include <unistd.h>
#endif

namespace paperboat::pbr {

namespace fs = std::filesystem;

std::string this_host() {
#ifdef _WIN32
  if (const char* h = std::getenv("COMPUTERNAME")) return h;
  return {};
#else
  char name[256] = {};
  return gethostname(name, sizeof name - 1) == 0 ? std::string(name) : std::string();
#endif
}

// user@host, the computer's user and host names; "unknown" when either can't be told.
std::string this_person() {
  std::string user;
#ifdef _WIN32
  if (const char* u = std::getenv("USERNAME")) user = u;
#else
  std::vector<char> buffer(std::size_t{1} << 14);
  passwd entry{};
  passwd* found = nullptr;
  if (getpwuid_r(getuid(), &entry, buffer.data(), buffer.size(), &found) == 0 && found) user = found->pw_name;
#endif
  const std::string host = this_host();
  return user.empty() || host.empty() ? "unknown" : user + "@" + host;
}

namespace {

void erase_from(Value& table, const KeyPath& path, std::size_t from) {
  if (from + 1 == path.size()) {
    table.erase(path[from]);
    return;
  }
  if (Value* v = table.find(path[from]); v && v->is_table()) {
    erase_from(*v, path, from + 1);
    if (v->size() == 0) table.erase(path[from]);
  }
}

std::string dotted(const KeyPath& path) {
  std::string out;
  for (const auto& key : path) out += (out.empty() ? "" : ".") + key;
  return out;
}

// "Changed title, description" with `changed`'s words that are not in it yet, after what `summary` already says.
std::string changed_summary(const std::string& summary, const std::vector<Changed>& changed) {
  static const std::string lead_in = "Changed ";
  std::string before;
  std::vector<std::string> words;
  const auto at = summary.rfind(lead_in);
  if (at != std::string::npos && (at == 0 || (at >= 2 && summary.compare(at - 2, 2, "; ") == 0))) {
    before = summary.substr(0, at);
    for (std::size_t start = at + lead_in.size(); start < summary.size();) {
      const auto comma = std::min(summary.find(", ", start), summary.size());
      words.push_back(summary.substr(start, comma - start));
      start = comma + 2;
    }
  } else if (!summary.empty()) {
    before = summary + "; ";
  }
  for (const auto& c : changed)
    if (std::find(words.begin(), words.end(), c.word) == words.end()) words.push_back(c.word);
  std::string out = before + lead_in;
  for (std::size_t i = 0; i < words.size(); ++i) out += (i ? ", " : "") + words[i];
  return out;
}

}  // namespace

const Value* find_at(const Value& table, const KeyPath& path) {
  const Value* v = &table;
  for (const auto& key : path) {
    if (!v->is_table()) return nullptr;
    v = v->find(key);
    if (!v) return nullptr;
  }
  return v;
}

void set_at(Value& table, const KeyPath& path, Value value) {
  Value* v = &table;
  for (std::size_t i = 0; i + 1 < path.size(); ++i) v = &v->get_or_add(path[i], Value::table());
  v->set(path.back(), std::move(value));
}

void erase_at(Value& table, const KeyPath& path) { erase_from(table, path, 0); }

std::string fragment_of(Value fragment, const Value& was, const std::vector<Changed>& changed, const Kind* kind) {
  Value absent = fragment.find("absent") ? *fragment.find("absent") : Value::array();
  for (const auto& ch : changed) {
    const std::string name = dotted(ch.path);
    const bool recorded = find_at(fragment, ch.path) || std::any_of(absent.items().begin(), absent.items().end(),
                                                                    [&](const Value& v) { return v == Value(name); });
    if (recorded) continue;
    if (const Value* old = find_at(was, ch.path)) set_at(fragment, ch.path, *old);
    else absent.push_back(name);
  }
  if (absent.size() > 0) fragment.set("absent", std::move(absent));
  return dump_fragment(fragment, kind);
}

// A meta mark merged with the one before keeps the oldest values of both (container.md 2.8).
int meta_mark(const Container& c, Value& manifest, const Value& was, const std::vector<Changed>& changed,
              const Change& change, std::map<std::string, NewPart>& parts) {
  Value& edits = manifest.get_or_add("edit", Value::array());
  if (!edits.is_array()) throw Error("the manifest's edit is not a list of marks");
  const auto record_path = [](std::size_t n) { return "edits/" + std::to_string(n) + ".ndjson"; };
  const auto kept_path = [](std::size_t n) { return "edits/" + std::to_string(n) + "/manifest.toml"; };
  const auto record = [](const std::string& kept) { return "{\"do\":\"manifest\",\"from\":\"" + kept + "\"}\n"; };

  Value fragment;
  bool merge = false;
  if (const std::size_t last = edits.size(); last > 0) {
    const Value& e = edits.items()[last - 1];
    if (e.is_table() && e.string_or("what") == "meta" && e.string_or("app") == change.app &&
        e.string_or("by") == change.by && e.string_or("undo") == record_path(last) &&
        c.parts.contains(record_path(last)) && c.parts.contains(kept_path(last)) &&
        c.read(record_path(last)) == record(kept_path(last))) {
      fragment = parse_manifest(c.read(kept_path(last)));
      merge = true;
    }
  }
  const std::size_t n = merge ? edits.size() : edits.size() + 1;

  parts[record_path(n)] = {record(kept_path(n)), "application/x-ndjson", "undo"};
  parts[kept_path(n)] = {fragment_of(std::move(fragment), was, changed, c.kind_spec), "application/toml", "undo"};

  if (merge) {
    Value& e = edits.items()[n - 1];
    e.set("at", Value::datetime(change.at));
    if (change.app_version.empty()) e.erase("app_version");
    else e.set("app_version", change.app_version);
    e.set("via", change.via);
    e.set("summary", changed_summary(e.string_or("summary"), changed));
    if (!change.note.empty()) e.set("note", change.note);
  } else {
    Value mark;
    mark.set("what", "meta");
    mark.set("summary", changed_summary({}, changed));
    mark.set("undo", record_path(n));
    add_mark(manifest, change, std::move(mark));
  }
  return static_cast<int>(n);
}

Change filled(Change change) {
  if (change.app.empty()) change.app = "script";
  if (change.via.empty()) change.via = compiler();
  if (change.by.empty()) change.by = this_person();
  if (change.at.empty()) change.at = now_utc();
  remove_secrets(change.note, std::string());
  return change;
}

void add_mark(Value& manifest, const Change& change, Value mark) {
  Value entry;
  entry.set("at", Value::datetime(change.at));
  entry.set("app", change.app);
  if (!change.app_version.empty()) entry.set("app_version", change.app_version);
  entry.set("via", change.via);
  entry.set("by", change.by);
  for (std::size_t i = 0; i < mark.size(); ++i) entry.set(mark.keys()[i], mark.items()[i]);
  if (!change.note.empty()) entry.set("note", change.note);
  manifest.get_or_add("edit", Value::array()).push_back(std::move(entry));
  // a writer writes the lowest version that has what the file uses (container.md 2.1), and marks came with 1.1
  if (major_minor(manifest.find("version"), "version").second < 1) manifest.set("version", "1.1");
}

int patch_results(const fs::path& source, const fs::path& target, const ResultsPatch& patch, const Change& change,
                  Form form) {
  const Results r = Results::open(source);
  const Container& c = r.container;
  if (c.stopped) throw Error(source.string() + " is still being written, or stopped: it can't be changed");
  const Value was = again_manifest(c);
  Value manifest = was;
  std::vector<Changed> changed;

  // one key set, or removed when `value` is null; a change only when the manifest then differs
  const auto put = [&](const KeyPath& path, const Value* value, const std::string& word) {
    const Value before = manifest;
    if (value) {
      Value given = *value;
      remove_secrets(given, {});
      set_at(manifest, path, std::move(given));
      make_doubles(manifest);
    } else {
      erase_at(manifest, path);
    }
    if (manifest == before) return;
    changed.push_back({path, word});
  };
  for (const auto& [key, text] : {std::pair{"title", patch.title}, std::pair{"description", patch.description}}) {
    if (!text) continue;
    const Value value(*text);
    put({key}, text->empty() ? nullptr : &value, key);
  }
  if (patch.views) {
    const Value views = Value::array(*patch.views);
    put({"results", "view"}, patch.views->empty() ? nullptr : &views, "views");
  }
  for (const auto& [app, table] : patch.extensions) {
    if (!table.is_table()) throw Error("extensions." + app + " is not a table");
    put({"extensions", app}, table.size() == 0 ? nullptr : &table, app + " extension");
  }

  std::error_code ec;
  if (changed.empty()) {
    if (!fs::equivalent(source, target, ec)) write_again(c, target, std::move(manifest), {}, form);
    return 0;
  }
  std::map<std::string, NewPart> parts;
  const int n = meta_mark(c, manifest, was, changed, filled(change), parts);
  write_again(c, target, std::move(manifest), parts, form);
  return n;
}

}  // namespace paperboat::pbr
