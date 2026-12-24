// Writing a container (container.md 1.6, 2.5, 5.1): the folder form while it writes, then the zip or the folder.
#include <cstdio>
#include <random>
#include <system_error>

#ifdef __linux__
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <stdio.h>  // renamex_np
#endif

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

// Where a saved file is written again: hidden beside it, its own for each write, and short enough for any name.
fs::path again_folder(const fs::path& target) {
  std::string name = target.filename().string();
  if (name.size() > 200) name = sha256_hex(name).substr(0, 16);
  std::random_device random;
  char id[9];
  std::snprintf(id, sizeof id, "%08x", static_cast<unsigned>(random()));
  return target.parent_path() / ("." + name + ".rewriting-" + id);
}

// Swaps two folders in one step, where the system and the file system can.
bool exchange([[maybe_unused]] const fs::path& a, [[maybe_unused]] const fs::path& b) {
#if defined(__linux__) && defined(SYS_renameat2)
  constexpr unsigned kRenameExchange = 2;
  return ::syscall(SYS_renameat2, AT_FDCWD, a.c_str(), AT_FDCWD, b.c_str(), kRenameExchange) == 0;
#elif defined(__APPLE__)
  return ::renamex_np(a.c_str(), b.c_str(), RENAME_SWAP) == 0;
#else
  return false;
#endif
}

// A file written again keeps who may read and write it.
void keep_permissions(const fs::path& was, const fs::path& now) {
  std::error_code ec;
  const auto status = fs::status(was, ec);
  if (!ec && fs::exists(status)) fs::permissions(now, status.permissions(), ec);
}

}  // namespace

Writer::Writer(const fs::path& target, Value manifest_, const Kind* kind, Writing writing)
    : manifest(std::move(manifest_)), kind_(kind), writing_(writing) {
  target_ = fs::absolute(target);
  if (!manifest.contains("kind") || !manifest.contains("kind_version"))
    throw Error("a manifest needs its kind and kind_version");
  manifest.erase("part");
  if (!kind_) kind_ = find_kind(manifest.at("kind").as_string());
  folder_ = writing_ == Writing::again ? again_folder(target_)
                                       : target_.parent_path() / ("." + target_.filename().string() + ".writing");
  if (fs::exists(folder_))
    throw Error(folder_.string() + " is there: a write that stopped. Open it (it reads as a container) or remove it");
  fs::create_directories(folder_);
  try {
    write_manifest();
  } catch (...) {  // nothing was written: no folder stays to stand in the way of the next write
    std::error_code ec;
    fs::remove_all(folder_, ec);
    throw;
  }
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
    // a part already added whole goes on where it ends
    const bool begun = parts_.contains(path);
    it = open_.emplace(path, std::ofstream(file(path), std::ios::binary | (begun ? std::ios::app : std::ios::trunc))).first;
    if (!it->second) throw Error("cannot write " + path);
    if (!begun) entry(path, type, role, extra);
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
  try {
    place(form, types);
  } catch (...) {
    if (writing_ == Writing::again) abort();  // nothing of it is worth keeping: the file is as it was
    throw;
  }
  done_ = true;
}

void Writer::place(Form form, const std::map<std::string, std::string>& types) {
  const fs::path parent = target_.parent_path();
  const std::string name = target_.filename().string();
  const bool again = writing_ == Writing::again;
  if (form == Form::folder) {
    if (again) keep_permissions(target_, folder_);
    if (!fs::is_directory(target_)) {
      fs::rename(folder_, target_);
    } else if (again && exchange(folder_, target_)) {
      fs::remove_all(folder_);  // what was there
    } else {  // a folder written again in place: the old one goes once the new is there
      const fs::path old = again ? fs::path(folder_.string() + ".old") : parent / ("." + name + ".old");
      fs::rename(target_, old);
      std::error_code ec;
      fs::rename(folder_, target_, ec);
      if (ec) {
        fs::rename(old, target_);
        throw fs::filesystem_error("rename", folder_, target_, ec);
      }
      fs::remove_all(old);
    }
    return;
  }
  const fs::path zipping = again ? fs::path(folder_.string() + ".zipping") : parent / ("." + name + ".zipping");
  try {
    zip_folder(folder_, zipping, types);
    if (again) keep_permissions(target_, zipping);
    fs::rename(zipping, target_);
  } catch (...) {
    std::error_code ec;
    fs::remove(zipping, ec);
    throw;
  }
  fs::remove_all(folder_);
}

void Writer::abort() {
  for (auto& [p, f] : open_) f.close();
  open_.clear();
  std::error_code ec;
  fs::remove_all(folder_, ec);
  done_ = true;
}

Value again_manifest(const Container& c) {
  Value manifest = c.manifest;
  manifest.erase("part");
  manifest.erase("format");
  manifest.erase("state");
  return manifest;
}

std::map<std::string, Value> listed_parts(const Container& c) {
  std::map<std::string, Value> listed;
  if (const Value* ps = c.manifest.find("part"); ps && ps->is_array())
    for (const auto& p : ps->items())
      if (p.is_table() && p.find("path") && p.at("path").is_string()) listed[p.at("path").as_string()] = p;
  return listed;
}

Value entry_extra(const Value& entry) {
  Value extra;
  for (std::size_t i = 0; i < entry.size(); ++i) {
    const auto& k = entry.keys()[i];
    if (k != "path" && k != "type" && k != "role" && k != "bytes" && k != "sha256") extra.set(k, entry.items()[i]);
  }
  return extra;
}

void write_again(const Container& c, const fs::path& target, Value manifest,
                 const std::map<std::string, NewPart>& parts, Form form) {
  const auto listed = listed_parts(c);
  Writer w(target, std::move(manifest), c.kind_spec, Writing::again);
  try {
    for (const auto& [path, part] : c.parts) {
      if (parts.contains(path)) continue;
      const auto it = listed.find(path);
      w.keep(path, c.read(path), it == listed.end() ? std::nullopt : std::optional<Value>(it->second));
    }
    for (const auto& [path, p] : parts) w.add(path, p.data, p.type, p.role, p.extra);
  } catch (...) {
    w.abort();
    throw;
  }
  w.close(form);
}

void rewrite(const fs::path& source, const fs::path& target, const std::function<void(Value&)>& edit,
             const std::map<std::string, std::string>& replace, Form form) {
  const Container c = Container::open(source);
  Value manifest = again_manifest(c);
  if (edit) edit(manifest);
  const auto listed = listed_parts(c);
  std::map<std::string, NewPart> parts;
  for (const auto& [path, data] : replace) {
    const auto it = listed.find(path);
    const Value old = it == listed.end() ? Value() : it->second;
    const std::string type = old.string_or("type");
    parts[path] = {data, type.empty() ? media_type(path) : type, old.string_or("role"), entry_extra(old)};
  }
  write_again(c, target, std::move(manifest), parts, form);
}

}  // namespace paperboat::pbr
