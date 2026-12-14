// Writing a container (container.md 1.6, 2.5, 5.1): the folder form while it writes, then the zip or the folder.
#include <system_error>

#include "internal.hpp"

namespace paperboat::pbr {

namespace fs = std::filesystem;

namespace {

fs::path part_path(const fs::path& root, const std::string& path) {
  return root / fs::path(std::u8string(path.begin(), path.end()));
}

std::pair<std::string, std::uint64_t> hash_file(const fs::path& file) {
  Sha256 h;
  std::uint64_t n = 0;
  auto in = open_file(file);
  char buf[1 << 16];
  while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got), n += got;
  return {h.hex(), n};
}

}  // namespace

Writer::Writer(const fs::path& target, Value manifest_, const Kind* kind)
    : manifest(std::move(manifest_)), kind_(kind) {
  target_ = fs::absolute(target);
  if (!manifest.contains("kind") || !manifest.contains("kind_version"))
    throw Error("a manifest needs its kind and kind_version");
  manifest.erase("part");
  if (!kind_) kind_ = find_kind(manifest.at("kind").as_string());
  folder_ = target_.parent_path() / ("." + target_.filename().string() + ".writing");
  if (fs::exists(folder_))
    throw Error(folder_.string() + " is there: a write that stopped. Open it (it reads as a container) or remove it");
  fs::create_directories(folder_);
  write_manifest();
}

Writer::~Writer() {
  for (auto& [p, f] : open_) f.close();
}

Value Writer::full(const std::string& state, const Value& parts) const {
  Value m;
  m.set("format", "paperboat");
  m.set("kind", manifest.at("kind"));
  m.set("version", manifest.contains("version") ? manifest.at("version") : Value(std::string(kVersion)));
  m.set("kind_version", manifest.at("kind_version"));
  m.set("state", state);
  for (std::size_t i = 0; i < manifest.size(); ++i)
    if (!m.contains(manifest.keys()[i])) m.set(manifest.keys()[i], manifest.items()[i]);
  if (parts.size() > 0) m.set("part", parts);
  return m;
}

void Writer::write_manifest(const std::string& state, const Value& parts) {
  const std::string text = dump_manifest(full(state, parts), kind_);
  if (text.size() > kManifestLimit) throw Error("the manifest is over 1 MiB");
  std::ofstream f(folder_ / "manifest.toml", std::ios::binary | std::ios::trunc);
  f.write(text.data(), static_cast<std::streamsize>(text.size()));
  if (!f) throw Error("cannot write " + (folder_ / "manifest.toml").string());
}

void Writer::write_manifest() {
  Value parts = Value::array();
  for (const auto& [p, e] : as_is_) parts.push_back(e);
  for (const auto& [p, e] : parts_) parts.push_back(e);
  write_manifest("writing", parts);
}

fs::path Writer::file(const std::string& path) {
  const auto problem = path_problem(path);
  if (problem || path == kManifest)
    throw Error(path + ": " + (problem ? *problem : std::string("the manifest is written by the writer")));
  const std::u32string low = folded(path);
  for (const auto* m : {&parts_, &as_is_})
    for (const auto& [p, e] : *m)
      if (p != path && folded(p) == low) throw Error(path + " and " + p + " differ only by case");
  const fs::path full = part_path(folder_, path);
  fs::create_directories(full.parent_path());
  return full;
}

void Writer::entry(const std::string& path, const std::string& type, const std::string& role, const Value& extra) {
  Value e;
  e.set("path", path);
  e.set("type", type);
  if (!role.empty()) e.set("role", role);
  for (std::size_t i = 0; i < extra.size(); ++i) e.set(extra.keys()[i], extra.items()[i]);
  as_is_.erase(path);
  parts_[path] = std::move(e);
}

void Writer::add(const std::string& path, std::string_view data, const std::string& type, const std::string& role,
                 const Value& extra) {
  std::ofstream f(file(path), std::ios::binary | std::ios::trunc);
  f.write(data.data(), static_cast<std::streamsize>(data.size()));
  if (!f) throw Error("cannot write " + path);
  entry(path, type, role, extra);
}

std::ofstream& Writer::append(const std::string& path, const std::string& type, const std::string& role,
                              const Value& extra) {
  auto it = open_.find(path);
  if (it == open_.end()) {
    it = open_.emplace(path, std::ofstream(file(path), std::ios::binary | std::ios::trunc)).first;
    if (!it->second) throw Error("cannot write " + path);
    entry(path, type, role, extra);
  }
  return it->second;
}

void Writer::keep(const std::string& path, std::string_view data, const std::optional<Value>& entry_) {
  std::ofstream f(file(path), std::ios::binary | std::ios::trunc);
  f.write(data.data(), static_cast<std::streamsize>(data.size()));
  if (!f) throw Error("cannot write " + path);
  if (entry_) as_is_[path] = *entry_;
}

void Writer::close(Form form) {
  for (auto& [p, f] : open_) {
    f.close();
    if (!f) throw Error("cannot write " + p);
  }
  open_.clear();
  Value parts = Value::array();
  std::map<std::string, std::string> types;
  for (const auto& [p, e] : as_is_) {
    parts.push_back(e);
    types[p] = e.string_or("type");
  }
  for (const auto& [path, e] : parts_) {
    const auto [digest, size] = hash_file(part_path(folder_, path));
    Value full_entry;
    full_entry.set("path", path);
    full_entry.set("type", e.at("type"));
    full_entry.set("bytes", static_cast<std::int64_t>(size));
    full_entry.set("sha256", digest);
    for (std::size_t i = 0; i < e.size(); ++i)
      if (!full_entry.contains(e.keys()[i])) full_entry.set(e.keys()[i], e.items()[i]);
    types[path] = e.string_or("type");
    parts.push_back(std::move(full_entry));
  }
  write_manifest("complete", parts);
  const fs::path parent = target_.parent_path();
  const std::string name = target_.filename().string();
  if (form == Form::folder) {
    if (fs::is_directory(target_)) {  // a folder written again in place: the old one goes once the new is there
      const fs::path old = parent / ("." + name + ".old");
      fs::rename(target_, old);
      fs::rename(folder_, target_);
      fs::remove_all(old);
    } else {
      fs::rename(folder_, target_);
    }
  } else {
    const fs::path zipping = parent / ("." + name + ".zipping");
    zip_folder(folder_, zipping, types);
    fs::rename(zipping, target_);
    fs::remove_all(folder_);
  }
  done_ = true;
}

void Writer::abort() {
  for (auto& [p, f] : open_) f.close();
  open_.clear();
  std::error_code ec;
  fs::remove_all(folder_, ec);
  done_ = true;
}

void rewrite(const fs::path& source, const fs::path& target, const std::function<void(Value&)>& edit,
             const std::map<std::string, std::string>& replace, Form form) {
  const Container c = Container::open(source);
  Value manifest = c.manifest;
  std::map<std::string, Value> listed;
  if (const Value* ps = manifest.find("part"); ps && ps->is_array())
    for (const auto& p : ps->items())
      if (p.is_table() && p.find("path") && p.at("path").is_string()) listed[p.at("path").as_string()] = p;
  manifest.erase("part");
  manifest.erase("format");
  manifest.erase("state");
  if (edit) edit(manifest);
  Writer w(target, manifest, c.kind_spec);
  try {
    for (const auto& [path, part] : c.parts) {
      if (replace.contains(path)) continue;
      const auto it = listed.find(path);
      w.keep(path, c.read(path), it == listed.end() ? std::nullopt : std::optional<Value>(it->second));
    }
    for (const auto& [path, data] : replace) {
      const auto it = listed.find(path);
      const Value old = it == listed.end() ? Value() : it->second;
      Value extra;
      for (std::size_t i = 0; i < old.size(); ++i) {
        const auto& k = old.keys()[i];
        if (k != "path" && k != "type" && k != "role" && k != "bytes" && k != "sha256") extra.set(k, old.items()[i]);
      }
      const std::string type = old.string_or("type");
      w.add(path, data, type.empty() ? media_type(path) : type, old.string_or("role"), extra);
    }
  } catch (...) {
    w.abort();
    throw;
  }
  w.close(form);
}

}  // namespace paperboat::pbr
