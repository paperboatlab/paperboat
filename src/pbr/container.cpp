// Reading a container, the zip form or the folder form (container.md 1, 2, 5).
#include <algorithm>
#include <cstdlib>

#include "internal.hpp"

namespace paperboat::pbr {

namespace fs = std::filesystem;

const std::map<KeyPath, std::vector<std::string>>& container_keys() {
  static const std::map<KeyPath, std::vector<std::string>> keys = {
      {{},
       {"format", "kind", "version", "kind_version", "state", "created", "title", "description", "origin",
        "environment", "source", "component", "seed", "part", "edit"}},
      {{"origin"}, {"app", "app_version", "engine_version", "paperboat_version", "saved"}},
      {{"environment"}, {"os", "os_version", "arch", "cpu", "cores"}},
      {{"source"}, {"path", "role", "sha256", "bytes", "copied"}},
      {{"component"}, {"kind", "name", "version", "sha256"}},
      {{"seed"}, {"path", "value"}},
      {{"part"}, {"path", "type", "bytes", "sha256", "role"}},
      {{"edit"},
       {"at", "app", "app_version", "via", "by", "account", "what", "summary", "note", "undoes", "from", "parts",
        "before", "after", "spans", "undo"}},
  };
  return keys;
}

const std::set<std::string>& container_roles() {
  static const std::set<std::string> roles = {"source", "log", "extension", "undo"};
  return roles;
}

std::pair<int, int> major_minor(const Value* v, const std::string& what) {
  const std::string text = v && v->is_string() ? v->as_string() : std::string();
  const auto dot = text.find('.');
  auto digits = [](std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
  };
  if (dot == std::string::npos || !digits(std::string_view(text).substr(0, dot)) ||
      !digits(std::string_view(text).substr(dot + 1)))
    throw Refused("not-container", what + " is \"" + text + "\", not \"major.minor\"");
  return {std::atoi(text.substr(0, dot).c_str()), std::atoi(text.substr(dot + 1).c_str())};
}

namespace {

std::string u8(const fs::path& p) {
  const auto s = p.generic_u8string();
  return {s.begin(), s.end()};
}

// A stopped container's text part: its bytes up to the last \n, the rest held back until it is known to be whole.
class CutStream : public Stream {
 public:
  explicit CutStream(std::unique_ptr<Stream> in) : in_(std::move(in)) {}
  std::size_t read(char* out, std::size_t n) override {
    while (ready_ == 0) {
      char buf[1 << 16];
      const std::size_t got = in_->read(buf, sizeof buf);
      if (got == 0) return 0;  // what is held back is a line cut short
      held_.append(buf, got);
      const auto nl = held_.rfind('\n');
      if (nl != std::string::npos) ready_ = nl + 1;
    }
    const std::size_t m = std::min(n, ready_);
    std::copy_n(held_.data(), m, out);
    held_.erase(0, m);
    ready_ -= m;
    return m;
  }

 private:
  std::unique_ptr<Stream> in_;
  std::string held_;
  std::size_t ready_ = 0;
};

}  // namespace

Container::Container() = default;
Container::Container(Container&&) noexcept = default;
Container& Container::operator=(Container&&) noexcept = default;
Container::~Container() = default;

Container Container::open(const fs::path& source) {
  Container c;
  c.source = source;
  c.form = fs::is_directory(source) ? "folder" : "zip";
  if (c.form == "folder") c.open_folder();
  else c.open_zip();
  c.read_manifest();
  return c;
}

void Container::open_folder() {
  std::vector<std::string> names;
  std::vector<fs::path> files;
  for (auto it = fs::recursive_directory_iterator(source); it != fs::recursive_directory_iterator(); ++it) {
    const std::string rel = u8(fs::relative(it->path(), source));
    if (it->is_symlink()) throw Refused("link", rel + " is a symbolic link", rel);
    if (it->is_regular_file()) {
      names.push_back(rel);
      files.push_back(it->path());
    }
  }
  check_paths(names);
  if (std::find(names.begin(), names.end(), kManifest) == names.end())
    throw Refused("not-container", "no manifest.toml in " + source.string());
  for (std::size_t i = 0; i < names.size(); ++i) files_[names[i]] = files[i];
}

void Container::open_zip() {
  auto entries = read_zip_directory(source);
  std::stable_sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
  if (entries.empty() || entries.front().name != kManifest)
    throw Refused("not-container", source.string() + ": its first entry is not manifest.toml");
  std::vector<std::string> names;
  for (auto& e : entries) {
    if (((e.external_attr >> 16) & 0170000) == 0120000) throw Refused("link", e.name + " is a symbolic link", e.name);
    if ((e.method != 0 && e.method != 8) || (e.flags & 1))
      throw Refused(
          "method",
          e.name + ": compression method " + std::to_string(e.method) + ", or encrypted: only stored and deflated",
          e.name);
    if (!e.name.empty() && e.name.back() == '/') continue;  // a directory entry: allowed, means nothing
    if (entries_.contains(e.name)) throw Refused("path", e.name + " is in the zip twice", e.name);
    names.push_back(e.name);
    entries_[names.back()] = std::make_unique<ZipEntry>(std::move(e));
  }
  check_paths(names);
}

std::unique_ptr<Stream> Container::raw(const std::string& path) const {
  if (form == "folder") {
    const auto it = files_.find(path);
    if (it == files_.end()) throw Error("no part " + path);
    return open_file(it->second);
  }
  const auto it = entries_.find(path);
  if (it == entries_.end()) throw Error("no part " + path);
  return open_zip_entry(source, *it->second);
}

bool Container::has(std::string_view path) const {
  const std::string p(path);
  return form == "folder" ? files_.contains(p) : entries_.contains(p);
}

void Container::read_manifest() {
  auto in = raw(std::string(kManifest));
  std::string data;
  char buf[1 << 16];
  while (const std::size_t n = in->read(buf, sizeof buf)) {
    data.append(buf, n);
    if (data.size() > kManifestLimit) throw Refused("not-container", "manifest.toml is over 1 MiB");
  }
  if (!is_utf8(data)) throw Refused("not-container", "manifest.toml is not UTF-8");
  try {
    manifest = parse_manifest(data);
  } catch (const Error& e) {
    throw Refused("not-container", std::string("manifest.toml is not TOML: ") + e.what());
  }
  if (manifest.string_or("format") != "paperboat")
    throw Refused("not-container", "manifest.toml does not say format = \"paperboat\"");
  const auto [major, minor] = major_minor(manifest.find("version"), "version");
  if (major > kMajor) {
    const std::string v = manifest.at("version").as_string();
    throw Refused("version",
                  "container " + v + ": this reader knows " + std::string(kVersion) + "; a newer Paperboat reads it",
                  {}, v);
  }
  const Value* k = manifest.find("kind");
  if (!k || !k->is_string()) throw Refused("not-container", "manifest.toml has no kind");
  kind = k->as_string();
  version = manifest.at("version").as_string();
  state = manifest.string_or("state");
  kind_version = manifest.string_or("kind_version");
  stopped = state == "writing";
  const Kind* known = find_kind(kind);
  const int kind_major = major_minor(manifest.find("kind_version"), "kind_version").first;
  kind_spec = known && kind_major == known->major ? known : nullptr;
  opens = kind_spec ? Opens::kind : Opens::container;
  std::map<std::string, const Value*> listed;
  if (const Value* ps = manifest.find("part"); ps && ps->is_array())
    for (const auto& p : ps->items())
      if (p.is_table())
        if (const Value* path = p.find("path"); path && path->is_string()) listed[path->as_string()] = &p;
  std::vector<std::string> names;
  if (form == "folder")
    for (const auto& [n, f] : files_) names.push_back(n);
  else
    for (const auto& [n, e] : entries_) names.push_back(n);
  for (const auto& n : names) {
    if (n == kManifest) continue;
    Part part;
    part.path = n;
    const auto it = listed.find(n);
    part.listed = it != listed.end();
    if (part.listed) {
      part.entry = *it->second;
      part.type = part.entry.string_or("type");
      part.role = part.entry.string_or("role");
    }
    parts[n] = std::move(part);
  }
  unknown = find_unknown();
}

std::vector<std::string> Container::find_unknown() const {
  std::vector<std::string> found;
  const auto& keys = container_keys();
  std::set<std::string> top(keys.at({}).begin(), keys.at({}).end());
  top.insert(kind);
  top.insert("extensions");
  for (const auto& k : manifest.keys())
    if (!top.contains(k)) found.push_back("key " + k);
  for (const auto& [section, known] : keys) {
    if (section.empty() || (section == KeyPath{"part"} && opens != Opens::kind))
      continue;  // a part's other keys are its kind's
    const Value* value = manifest.find(section[0]);
    if (!value) continue;
    std::vector<const Value*> items;
    if (value->is_array())
      for (const auto& x : value->items()) items.push_back(&x);
    else if (value->is_table()) items.push_back(value);
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (!items[i]->is_table()) continue;
      const std::string where = section[0] + (value->is_array() ? "[" + std::to_string(i) + "]" : "");
      for (const auto& k : items[i]->keys())
        if (std::find(known.begin(), known.end(), k) == known.end()) found.push_back("key " + where + "." + k);
    }
  }
  if (opens == Opens::kind) {
    for (const auto& [path, p] : parts)
      if (p.listed && !container_roles().contains(p.role) && !kind_spec->roles.contains(p.role) &&
          !path.starts_with("extensions/"))
        found.push_back("part " + path);
    if (kind_spec->unknown)
      for (auto& u : kind_spec->unknown(*this)) found.push_back(std::move(u));
  }
  return found;
}

std::unique_ptr<Stream> Container::open_part(const std::string& path) const {
  const auto it = parts.find(path);
  if (stopped && (it == parts.end() || it->second.text()) && path != kManifest)
    return std::make_unique<CutStream>(raw(path));
  return raw(path);
}

std::uint64_t Container::size(const std::string& path) const {
  if (form == "folder") {
    const auto it = files_.find(path);
    if (it == files_.end()) throw Error("no part " + path);
    return fs::file_size(it->second);
  }
  const auto it = entries_.find(path);
  if (it == entries_.end()) throw Error("no part " + path);
  return it->second->size;
}

std::optional<std::uint64_t> Container::packed(const std::string& path) const {
  if (form == "folder") return std::nullopt;
  const auto it = entries_.find(path);
  if (it == entries_.end()) throw Error("no part " + path);
  return it->second->compressed;
}

// ---- the edit marks (container.md 2.8) ----

bool Mark::data() const { return what != "meta" && what != "parts" && what != "undo"; }

std::vector<Mark> marks(const Value& manifest) {
  std::vector<Mark> out;
  const Value* edits = manifest.find("edit");
  if (!edits || !edits->is_array()) return out;
  for (const auto& e : edits->items()) {
    Mark m;
    m.n = static_cast<int>(out.size()) + 1;
    m.entry = &e;
    if (e.is_table()) {
      m.what = e.string_or("what");
      if (const Value* u = e.find("undoes"); u && u->is_integer()) m.undoes = static_cast<int>(u->as_int());
    }
    out.push_back(std::move(m));
  }
  // in force unless a later mark in force names it in undoes: each depends only on those after it
  for (std::size_t i = out.size(); i-- > 0;) {
    out[i].in_force = true;
    for (std::size_t j = i + 1; j < out.size(); ++j)
      if (out[j].in_force && out[j].what == "undo" && out[j].undoes == out[i].n) out[i].in_force = false;
  }
  for (std::size_t i = 0; i < out.size(); ++i) {
    Mark& m = out[i];
    if (!m.in_force || m.what == "subset" || !m.entry->is_table() || !m.entry->find("undo")) continue;
    bool ok = true;
    for (std::size_t j = i + 1; j < out.size(); ++j)
      if (out[j].in_force && (m.what == "undo" || out[j].what != "undo")) ok = false;
    m.undoable = ok;
  }
  return out;
}

bool edited(const std::vector<Mark>& marks) {
  return std::any_of(marks.begin(), marks.end(), [](const Mark& m) { return m.in_force && m.data(); });
}

std::string Container::read(const std::string& path) const { return open_part(path)->read_all(); }

Rows Container::csv(const std::string& path) const { return Rows(path, open_part(path)); }

std::string Container::check(const std::string& path) const {
  const Part& part = parts.at(path);
  if (!part.listed || stopped) return "unchecked";
  Sha256 h;
  std::uint64_t n = 0;
  auto in = raw(path);
  char buf[1 << 16];
  while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got), n += got;
  const Value* bytes = part.entry.find("bytes");
  const bool size_ok = bytes && bytes->is_integer() && bytes->as_int() == static_cast<std::int64_t>(n);
  return size_ok && part.entry.string_or("sha256") == h.hex() ? "ok" : "wrong";
}

}  // namespace paperboat::pbr
