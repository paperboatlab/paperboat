// Writing a container (container.md 1.6, 2.5, 5.1): the folder form while it writes, then the zip or the folder.
#include <cerrno>
#include <cstdio>
#include <random>
#include <system_error>

#include "internal.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace paperboat::pbr {

namespace fs = std::filesystem;

namespace {

std::pair<std::string, std::uint64_t> hash_file(const Beneath& file) {
  Sha256 h;
  std::uint64_t n = 0;
  auto in = open_file(file);
  char buf[1 << 16];
  while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got), n += got;
  return {h.hex(), n};
}

// What `in` gives, into the file `to`, a block at a time.
void pour(Stream& in, const Beneath& to, const std::string& path) {
  std::ofstream f = to.write();
  std::vector<char> buf(std::size_t{1} << 16);
  while (f) {
    const std::size_t got = in.read(buf.data(), buf.size());
    if (got == 0) break;
    f.write(buf.data(), static_cast<std::streamsize>(got));
  }
  f.close();
  if (!f) cannot_write(path);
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

// kWriterMark made in `folder` and locked: its descriptor, or -1 where the disk has no such lock (then there is no mark).
int hold_mark(const fs::path& folder) {
#ifndef _WIN32
  const fs::path at = folder / kWriterMark;
  const int fd = ::open(at.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
  if (fd < 0) return -1;
  const std::string host = this_host();
  // waited for: a reader that asks who writes holds it for a moment
  if (::flock(fd, LOCK_EX) == 0 && ::write(fd, host.data(), host.size()) == static_cast<ssize_t>(host.size())) return fd;
  ::close(fd);
  ::unlink(at.c_str());
#else
  (void)folder;
#endif
  return -1;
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
  target_at_ = std::make_unique<const Beneath>(Beneath::to_write(target_));
  folder_at_ = std::make_unique<const Beneath>(target_at_->beside(folder_.filename().string()));
  if (!folder_at_->make_folder())
    throw Error(folder_.string() + " is there: a write that stopped. Open it (it reads as a container) or remove it");
  if (writing_ != Writing::again) mark_ = hold_mark(folder_);  // a file written again is listed by no folder of its own
  try {
    write_manifest();
  } catch (...) {  // nothing was written: no folder stays to stand in the way of the next write
    folder_at_->remove();
    unlock();
    throw;
  }
}

Writer::~Writer() {
  for (auto& [p, f] : open_) f.close();
  unlock();  // a mark still in the folder stays there with nobody's lock: a write that stopped
}

void Writer::unlock() {
#ifndef _WIN32
  if (mark_ >= 0) ::close(mark_);
  mark_ = -1;
#endif
}

std::string writer_state(const fs::path& folder) {
#ifndef _WIN32
  const int fd = ::open((folder / kWriterMark).c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd >= 0) {
    const bool held = ::flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    char name[256] = {};
    const auto n = held ? 0 : ::read(fd, name, sizeof name - 1);
    ::close(fd);
    if (held) return "writing";
    if (std::string(name, n > 0 ? static_cast<std::size_t>(n) : 0) != this_host()) return "";
  }
#else
  (void)folder;
#endif
  return "stopped";
}

void cannot_write(const std::filesystem::path& file) {
  const int why = errno;  // of the last call that failed, which is this write's
  throw std::filesystem::filesystem_error("cannot write", file, std::error_code(why ? why : EIO, std::generic_category()));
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

namespace {

// Why a manifest of `bytes` isn't written: a results file names every variable there, so it says how many there are and
// about how many like them fit.
std::string too_large(const Value& manifest, std::size_t bytes) {
  std::size_t variables = 0;
  if (const Value* results = manifest.find("results"))
    for (const char* list : {"signal", "parameter"})
      if (const Value* entries = results->find(list); entries && entries->is_array()) variables += entries->items().size();
  const auto mib = [](std::size_t n) { return std::to_string((n + (1 << 20) - 1) >> 20) + " MiB"; };
  const std::string over = mib(bytes) + ", over the " + mib(kManifestLimit) + " a file's may be";
  if (!variables) return "the manifest is " + over;
  const std::size_t fit = static_cast<std::size_t>(static_cast<double>(variables) * kManifestLimit / static_cast<double>(bytes));
  return "the manifest naming these " + std::to_string(variables) + " variables is " + over + ": about " +
         std::to_string(fit / 100 * 100) + " like them fit";
}

}  // namespace

void Writer::write_manifest(const std::string& state, const Value& parts) {
  const std::string text = dump_manifest(full(state, parts), kind_);
  if (text.size() > kManifestLimit) throw Error(too_large(manifest, text.size()));
  std::ofstream f = folder_at_->in(std::string(kManifest)).write();
  f.write(text.data(), static_cast<std::streamsize>(text.size()));
  f.close();
  if (!f) cannot_write(folder_ / "manifest.toml");
}

void Writer::write_manifest() {
  Value parts = Value::array();
  for (const auto& [p, e] : as_is_) parts.push_back(e);
  for (const auto& [p, e] : parts_) parts.push_back(e);
  write_manifest("writing", parts);
}

Beneath Writer::file(const std::string& path) {
  const auto problem = path_problem(path);
  if (problem || path == kManifest)
    throw Error(path + ": " + (problem ? *problem : std::string("the manifest is written by the writer")));
  const std::u32string low = folded(path);
  for (const auto* m : {&parts_, &as_is_})
    for (const auto& [p, e] : *m)
      if (p != path && folded(p) == low) throw Error(path + " and " + p + " differ only by case");
  if (const auto slash = path.rfind('/'); slash != std::string::npos) folder_at_->in(path.substr(0, slash)).make_folder();
  copied_.erase(path);  // written anew
  return folder_at_->in(path);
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
  std::ofstream f = file(path).write();
  f.write(data.data(), static_cast<std::streamsize>(data.size()));
  f.close();
  if (!f) cannot_write(path);
  entry(path, type, role, extra);
}

std::ofstream& Writer::append(const std::string& path, const std::string& type, const std::string& role,
                              const Value& extra) {
  auto it = open_.find(path);
  if (it == open_.end()) {
    // a part already added whole goes on where it ends
    const bool begun = parts_.contains(path);
    it = open_.emplace(path, file(path).write(begun)).first;
    if (!begun) entry(path, type, role, extra);
  }
  return it->second;
}

void Writer::keep(const Container& from, const std::string& path, const std::optional<Value>& entry_) {
  const Beneath to = file(path);
  // a stopped container's text ends at its last whole line, so it is read, not copied
  if (from.form == "zip" && !from.stopped)
    copied_[path] = std::make_shared<const Copied>(Copied{*from.at_, *from.entries_.at(path)});
  else
    pour(*from.open_part(path), to, path);
  if (entry_) as_is_[path] = *entry_;
}

void Writer::again(const std::string& path,
                   const std::function<void(std::unique_ptr<Stream> was, std::ostream& out)>& make) {
  std::ofstream& f = open_.at(path);
  f.close();
  const Beneath part = folder_at_->in(path), made = folder_at_->beside(folder_.filename().string() + ".again");
  std::ofstream out = made.write();
  make(open_file(part), out);
  out.close();
  if (!out) cannot_write(path);
  made.rename(part);
  f = part.write(true);
}

void Writer::close(Form form) {
  for (auto& [p, f] : open_) {
    f.close();
    if (!f) cannot_write(p);
  }
  open_.clear();
  Value parts = Value::array();
  std::map<std::string, std::string> types;
  for (const auto& [p, e] : as_is_) {
    parts.push_back(e);
    types[p] = e.string_or("type");
  }
  for (const auto& [path, e] : parts_) {
    const auto [digest, size] = hash_file(folder_at_->in(path));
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
  if (mark_ >= 0) folder_at_->in(std::string(kWriterMark)).remove();  // before its lock goes: no reader finds it left
  unlock();
  try {
    place(form, types);
  } catch (...) {
    if (writing_ == Writing::again) abort();  // nothing of it is worth keeping: the file is as it was
    throw;
  }
  done_ = true;
}

void Writer::place(Form form, const std::map<std::string, std::string>& types) {
  const Beneath &target = *target_at_, &folder = *folder_at_;
  const bool again = writing_ == Writing::again;
  const auto gone = [](const Beneath& b) {
    if (!b.remove()) throw Error("cannot remove " + b.at().string());
  };
  // beside it, by a name of this write's: the folder's own when a file is written again
  const auto beside = [&](const char* ending) {
    return target.beside((again ? folder_.filename().string() : "." + target_.filename().string()) + ending);
  };
  const auto taken = [&] { return Exists(target_.string() + " is there already"); };
  if (form == Form::folder) {
    // a folder has each part's own bytes
    for (const auto& [path, from] : copied_) pour(*open_zip_entry(from->zip, from->entry), folder.in(path), path);
    if (!over) {
      if (!folder.rename_new(target)) throw taken();
      return;
    }
    if (again) folder.mode_of(target);
    const auto there = target.what();
    if (there != Beneath::What::folder && there != Beneath::What::link) {
      folder.rename(target);
    } else if (again && folder.exchange(target)) {
      gone(folder);  // what was there
    } else {  // a folder written again in place: the old one goes once the new is there
      const Beneath old = beside(".old");
      target.rename(old);
      try {
        folder.rename(target);
      } catch (...) {
        old.rename(target);
        throw;
      }
      gone(old);
    }
    return;
  }
  const Beneath zipping = beside(".zipping");
  try {
    zip_folder(folder, zipping, types, copied_);
    if (again) zipping.mode_of(target);
    if (over) zipping.rename(target);
    else if (!zipping.rename_new(target)) throw taken();
  } catch (...) {
    zipping.remove();
    throw;
  }
  gone(folder);
}

void Writer::abort() {
  for (auto& [p, f] : open_) f.close();
  open_.clear();
  folder_at_->remove();  // the mark with it
  unlock();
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
      w.keep(c, path, it == listed.end() ? std::nullopt : std::optional<Value>(it->second));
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
