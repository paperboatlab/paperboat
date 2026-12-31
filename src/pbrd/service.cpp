// The pbr service's routes (docs/pbr/api.md): reading. Every answer is built here, whoever carries it.
#include "changes.hpp"
#include "exports.hpp"
#include "columns.hpp"
#include "compare.hpp"
#include "find.hpp"
#include "shared.hpp"
#include "thin.hpp"
#include "watch.hpp"
#include "writes.hpp"

#include <paperboat/paths.hpp>
#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <fstream>
#include <future>
#include <list>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <random>
#include <set>

#include <sys/stat.h>
#include <time.h>  // clock_gettime, for AwakeClock
#include <unistd.h>

#include "../pbr/internal.hpp"  // the kinds registry's files, embedded with the library

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using pbr::Value;

// ---- errors (api.md 1.4) ----

void missing(const std::string& m, const std::string& part) { throw ApiError(404, "missing", m, part); }
void invalid(const std::string& m, const std::string& part) { throw ApiError(422, "invalid", m, part); }

Response json_answer(const ojson& j, int status) {
  Response r;
  r.status = status;
  r.headers.emplace_back("Content-Type", "application/json");
  // a path that is not UTF-8 is in no JSON: its bytes are replaced, never an exception with an empty 500 (S2)
  r.body = j.dump(-1, ' ', false, ojson::error_handler_t::replace);
  return r;
}

namespace {

// A part that inflates past what it may: a zip bomb stops here (api.md 6).
using Limit = pbr::LimitError;  // the library's too, for a row past `row_bytes`

// Set when a part stops at its limit, so a reader that wraps the error in its own still answers 413.
thread_local bool t_limit = false;
// The folder of the request's root, so a message never says where it is on this disk (S3 of the QA nits on 0.9.0).
thread_local std::string t_root_dir;

// A message without the root's folder: "cannot open ./runs/a.pbr", not where on this disk that is (S3).
std::string without_root(std::string m) {
  if (t_root_dir.empty()) return m;
  for (std::size_t at = m.find(t_root_dir); at != std::string::npos; at = m.find(t_root_dir, at)) {
    const bool slash = m.compare(at + t_root_dir.size(), 1, "/") == 0;
    m.replace(at, t_root_dir.size() + (slash ? 1 : 0), slash ? "" : ".");
  }
  return m;
}

Response error_answer(int status, const std::string& code, const std::string& message, const std::string& part = {}) {
  ojson e = {{"code", code}, {"message", without_root(message)}};
  if (!part.empty()) e["part"] = part;
  return json_answer({{"error", e}}, status);
}

}  // namespace

// ---- values (api.md 1.3) ----

ojson double_json(double x) {
  if (std::isnan(x)) return "NaN";
  if (std::isinf(x)) return x > 0 ? "Inf" : "-Inf";
  return x;
}

namespace {

ojson i64_json(std::int64_t i) {
  constexpr std::int64_t kSafe = std::int64_t{1} << 53;
  if (i >= -kSafe && i <= kSafe) return i;
  return std::to_string(i);
}

}  // namespace

std::string bare_hash(std::string h) { return h.starts_with("sha256:") ? h.substr(7) : h; }

std::string interpolation(const Value& signal, const Value* table) {
  if (const Value* i = signal.find("interpolation"); i && i->is_string()) return i->as_string();
  if (table && table->string_or("kind") == "changes") return "hold";
  return "linear";
}

ojson value_json(const Value& v) {
  switch (v.type()) {
    case Value::Type::boolean: return v.as_bool();
    case Value::Type::integer: return i64_json(v.as_int());
    case Value::Type::floating: return double_json(v.as_double());
    case Value::Type::string:
    case Value::Type::datetime: return v.as_string();
    case Value::Type::array: {
      ojson a = ojson::array();
      for (const auto& x : v.items()) a.push_back(value_json(x));
      return a;
    }
    case Value::Type::table: {
      ojson o = ojson::object();
      for (std::size_t i = 0; i < v.keys().size(); ++i) o[v.keys()[i]] = value_json(v.items()[i]);
      return o;
    }
  }
  return nullptr;
}

namespace {

ojson datum_json(const pbr::Datum& d) {
  if (const auto* x = std::get_if<double>(&d)) return double_json(*x);
  if (const auto* i = std::get_if<std::int64_t>(&d)) return i64_json(*i);
  if (const auto* b = std::get_if<bool>(&d)) return *b;
  if (const auto* s = std::get_if<std::string>(&d)) return *s;
  return nullptr;
}

ojson string_or_null(const Value& table, std::string_view key) {
  const Value* v = table.find(key);
  return v && (v->is_string() || v->is_datetime()) ? ojson(v->as_string()) : ojson(nullptr);
}

std::uint64_t count(const std::string& text, const std::string& what) {
  if (text.empty() || text.size() > 18 || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }))
    invalid(what + " is \"" + text + "\", not a count");
  return std::stoull(text);
}

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  if (s.empty()) return out;
  std::size_t from = 0;
  for (;;) {
    const auto at = s.find(sep, from);
    out.push_back(s.substr(from, at - from));
    if (at == std::string::npos) return out;
    from = at + 1;
  }
}

// A text with each %XX as its byte; nothing when a % is not followed by two hex digits.
std::optional<std::string> percent_decoded(std::string_view s) {
  const auto hex = [](char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '%') {
      out += s[i];
      continue;
    }
    if (i + 2 >= s.size() || hex(s[i + 1]) < 0 || hex(s[i + 2]) < 0) return std::nullopt;
    out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2]));
    i += 2;
  }
  return out;
}

}  // namespace

// A query's number: what a caller sends as from, to or t.
double number(const std::string& text, const std::string& what) {
  double x = 0;
  try {
    x = pbr::parse_double(text);
  } catch (const pbr::Error&) {
    invalid(what + " is \"" + text + "\", not a number");
  }
  // NaN is no time: every comparison with it is false, so it filtered nothing and answered the whole table (S3)
  if (std::isnan(x)) invalid(what + " is \"" + text + "\", not a number");
  return x;
}

// A query's list of ids (api.md 1.3): split at its commas, then each id percent-decoded, so an id may hold a comma.
std::vector<std::string> listed_ids(const std::string& s) {
  std::vector<std::string> out;
  for (const auto& sent : split(s, ',')) {
    auto id = percent_decoded(sent);
    if (!id) invalid("\"" + sent + "\" is not a percent-encoded id: a % is written %25");
    out.push_back(std::move(*id));
  }
  return out;
}

ojson json_body(const Request& r, const Limits& limits, std::uint64_t most) {
  if (r.body.size() > std::max(most, limits.json_bytes)) throw ApiError(413, "limit", "a request's JSON is over its limit");
  ojson body;
  try {
    body = r.body.empty() ? ojson::object() : ojson::parse(r.body);
  } catch (const ojson::exception&) {
    invalid("the body is not JSON");
  }
  if (!body.is_object()) invalid("the body is not a JSON object");
  return body;
}

namespace {

// A guest's name as a server sends it, percent-encoded UTF-8, made fit for a mark: without what doesn't show or turns
// text around, trimmed, and 60 characters at most, as the share's sign-in takes it. "" when nothing is left of it, or
// it isn't such text.
std::string guest_name(const std::string& sent) {
  const auto decoded = percent_decoded(sent);
  if (!decoded || !pbr::is_utf8(*decoded)) return {};
  const std::string& bytes = *decoded;
  std::string out;
  std::size_t kept = 0;
  for (std::size_t i = 0, n = 0; i < bytes.size() && kept < 60; i += n) {
    const auto lead = static_cast<unsigned char>(bytes[i]);
    n = lead < 0x80 ? 1 : static_cast<std::size_t>(std::countl_one(lead));
    char32_t c = n == 1 ? lead : lead & (0x7f >> n);
    for (std::size_t k = 1; k < n; ++k) c = (c << 6) | (static_cast<unsigned char>(bytes[i + k]) & 0x3f);
    // controls, line and paragraph breaks, and the marks that hide or reorder text
    if (c < 0x20 || (c >= 0x7f && c <= 0x9f) || (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
        (c >= 0x2060 && c <= 0x2069) || c == 0xfeff)
      continue;
    if (c == ' ' && out.empty()) continue;
    out.append(bytes, i, n);
    ++kept;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

}  // namespace

// The one place that decides whose name a mark says (container.md 2.8). A server that relays for a guest of a shared
// hub sends the name the guest signed in with as X-Paperboat-Person-Name, only for a request it knows came through the
// share gateway, and the mark says name@host. Without one it is this computer's user@host. A lease's runtime is no such
// server: what it says of a name is not heard.
Stamp Service::stamp_for(const Request& r, const Door* door) const {
  Stamp as;
  {
    std::lock_guard lock(mutex_);
    as = stamp_;
  }
  if (door) {
    if (as.by.empty()) as.by = door->person;
    return as;
  }
  const auto given = r.headers.find("x-paperboat-person-name");
  if (given == r.headers.end()) return as;
  if (const std::string name = guest_name(given->second); !name.empty()) {
    const std::string host = pbr::this_host();
    as.by = name + "@" + (host.empty() ? "unknown" : host);
  }
  return as;
}

std::string query(const Request& r, const std::string& key, const std::string& fallback) {
  const auto it = r.query.find(key);
  return it == r.query.end() ? fallback : it->second;
}

std::string required(const Request& r, const std::string& key) {
  const auto it = r.query.find(key);
  if (it == r.query.end() || it->second.empty()) invalid("the route needs " + key + "=");
  return it->second;
}

// ---- paths beneath a root (api.md 1.2) ----

namespace {

bool is_link(const fs::path& p) {
  struct stat st{};
  return ::lstat(p.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
}

bool exists_plain(const fs::path& p) {
  struct stat st{};
  return ::lstat(p.c_str(), &st) == 0;
}

}  // namespace

fs::path resolve(const Root& root, const std::string& path, std::uint64_t path_bytes, bool must_exist) {
  if (path.empty()) throw ApiError(400, "path", "no path given");
  if (path.size() > path_bytes) throw ApiError(400, "path", path + ": longer than " + std::to_string(path_bytes) + " bytes");
  if (const auto why = pbr::path_problem(path)) throw ApiError(400, "path", path + ": " + *why);
  const auto names = split(path, '/');
  for (std::size_t i = 0; i < names.size(); ++i) {
    const bool writing = i + 1 == names.size() && names[i].ends_with(".writing") && names[i].size() > 9;
    if (names[i].starts_with(".") && !writing) throw ApiError(400, "path", path + ": a hidden name");
  }
  fs::path at = root.dir;
  for (std::size_t i = 0; i < names.size(); ++i) {
    at /= fs::path(names[i]);  // a path's names are its UTF-8 bytes
    if (is_link(at)) throw ApiError(400, "path", path + ": through a symbolic link");
    if (!exists_plain(at)) {
      // a file being written, or left by a crash: its folder .<name>.writing beside it
      if (i + 1 == names.size()) {
        const fs::path folder = at.parent_path() / fs::path("." + names[i] + ".writing");
        if (!is_link(folder) && fs::is_directory(folder)) return folder;
      }
      if (must_exist) missing("no file " + path);
      return at;
    }
  }
  return at;
}

// Whatever its letters' case: a volume may not tell them apart.
bool under(const std::string& path, const std::vector<std::string>& dirs) {
  return std::any_of(dirs.begin(), dirs.end(), [low = pbr::folded(path)](const std::string& d) {
    const std::u32string p = pbr::folded(d.ends_with('/') ? d.substr(0, d.size() - 1) : d);
    return low == p || low.starts_with(p + U"/");
  });
}

// ---- a container, opened for one request ----

namespace {

void map_library_error(const std::exception& e) {
  if (dynamic_cast<const pbr::Conflict*>(&e)) throw ApiError(409, "conflict", e.what());
  if (dynamic_cast<const pbr::Exists*>(&e)) throw ApiError(409, "exists", e.what());
  if (const auto* r = dynamic_cast<const pbr::Refused*>(&e)) {
    if (r->reason == "version") throw ApiError(422, "version", r->what());
    throw ApiError(422, "invalid", r->reason + ": " + r->what(), r->path);
  }
  if (dynamic_cast<const Limit*>(&e)) throw ApiError(413, "limit", e.what());
  if (dynamic_cast<const pbr::Error*>(&e)) throw ApiError(422, "invalid", e.what());
  if (dynamic_cast<const fs::filesystem_error*>(&e)) throw ApiError(500, "io", e.what());
}

std::optional<FileStamp> file_stamp(const fs::path& at) {  // of a regular file, and not through a link
  struct stat st{};
  if (::lstat(at.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return std::nullopt;
#ifdef __APPLE__
  const timespec changed = st.st_mtimespec, moved = st.st_ctimespec;
#else
  const timespec changed = st.st_mtim, moved = st.st_ctim;
#endif
  constexpr std::int64_t second = 1'000'000'000;
  return FileStamp{static_cast<std::int64_t>(st.st_dev), static_cast<std::int64_t>(st.st_ino),
                   static_cast<std::int64_t>(st.st_size), changed.tv_sec * second + changed.tv_nsec,
                   moved.tv_sec * second + moved.tv_nsec};
}

// Of a zip, or of a folder's manifest.toml.
std::optional<FileStamp> manifest_stamp(const fs::path& at) {
  std::error_code ec;
  return file_stamp(fs::is_directory(fs::symlink_status(at, ec)) ? at / std::string(pbr::kManifest) : at);
}

// The large manifests of files opened lately, as they were parsed and checked, each kept while its file's size and times
// stay (#1157): 100 000 signals take most of a second, and a page asks for a file's head, signals and frames one after
// another. The file itself is opened anew each time.
class Manifests {
 public:
  struct Opened {
    pbr::Container c;
    std::string etag;  // when the manifest is one that is kept
    std::optional<FileStamp> stamp;  // none when the file was written while it was opened
  };
  Opened open(const fs::path& at) {
    const auto stamp = manifest_stamp(at);
    const auto kept = stamp ? find(at, *stamp) : nullptr;
    pbr::Container c = pbr::Container::open(at, kept ? &kept->parsed : nullptr);
    if (stamp != manifest_stamp(at)) return {kept ? pbr::Container::open(at) : std::move(c), {}, {}};  // written meanwhile
    if (kept) return {std::move(c), kept->etag, stamp};
    if (!stamp || c.stopped) return {std::move(c), {}, stamp};
    const std::uint64_t bytes = c.size(std::string(pbr::kManifest));
    if (bytes < kFrom) return {std::move(c), {}, stamp};
    const std::string etag = pbrd::etag(c);
    keep(std::make_shared<const Kept>(Kept{at, *stamp, bytes, {c.manifest, c.unknown}, etag}));
    return {std::move(c), etag, stamp};
  }

 private:
  static constexpr std::uint64_t kFrom = std::uint64_t{256} << 10, kMost = std::uint64_t{32} << 20;  // of manifest.toml
  struct Kept {
    fs::path at;
    FileStamp stamp;
    std::uint64_t bytes;
    pbr::Parsed parsed;
    std::string etag;
  };

  std::shared_ptr<const Kept> find(const fs::path& at, const FileStamp& stamp) {
    const std::lock_guard lock(mutex_);
    for (auto it = kept_.begin(); it != kept_.end(); ++it)
      if ((*it)->at == at && (*it)->stamp == stamp) {
        kept_.splice(kept_.begin(), kept_, it);  // the latest used stays longest
        return kept_.front();
      }
    return nullptr;
  }

  void keep(std::shared_ptr<const Kept> latest) {
    const std::lock_guard lock(mutex_);
    kept_.remove_if([&](const auto& k) { return k->at == latest->at; });
    kept_.push_front(std::move(latest));
    std::uint64_t bytes = 0;
    for (const auto& k : kept_) bytes += k->bytes;
    for (; bytes > kMost && kept_.size() > 1; kept_.pop_back()) bytes -= kept_.back()->bytes;
  }

  std::mutex mutex_;
  std::list<std::shared_ptr<const Kept>> kept_;
};

// A results table's rows and its first and last t, which results/signals says with each table. Finding them is reading
// the whole table, seconds for one of 100 000 columns (#1157), so they are kept while the file they are read from stays:
// the zip, or in a folder the table's own file.
struct Ends {
  std::uint64_t rows = 0;
  double first = 0, last = 0;  // when it has rows
};

class TableEnds {
 public:
  Ends of(const File& f, const std::string& part, const std::function<Ends()>& read) {
    const bool folder = f.c->form == "folder";
    const fs::path at = folder ? f.at / part : f.at;
    const std::optional<FileStamp> stamp = folder ? file_stamp(at) : f.stamp;  // as it was before it is read
    const std::pair<std::string, std::string> key{f.at.string(), part};
    if (stamp) {
      const std::lock_guard lock(mutex_);
      if (const auto it = kept_.find(key); it != kept_.end() && it->second.first == *stamp) return it->second.second;
    }
    const Ends ends = read();
    if (stamp && stamp == file_stamp(at)) {  // the same file all the while
      const std::lock_guard lock(mutex_);
      if (kept_.size() >= kMost) kept_.clear();
      kept_[key] = {*stamp, ends};
    }
    return ends;
  }

 private:
  static constexpr std::size_t kMost = 4096;  // tables
  std::mutex mutex_;
  std::map<std::pair<std::string, std::string>, std::pair<FileStamp, Ends>> kept_;
};

}  // namespace

File open_file(const Root& root, const std::string& path, const Limits& limits) {
  static Manifests manifests;
  File f{path, resolve(root, path, limits.path_bytes), nullptr, nullptr, {}, {}};
  {
    // a folder or a regular file only: opening a pipe or a device would wait for ever, holding its thread
    struct stat st{};
    if (::lstat(f.at.c_str(), &st) != 0 || !(S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)))
      throw ApiError(400, "path", path + ": not a file or a folder");
  }
  try {
    auto [c, kept_etag, stamp] = manifests.open(f.at);
    f.etag = std::move(kept_etag);
    f.stamp = stamp;
    if (c.opens == pbr::Opens::kind && c.kind == "results") {
      const auto results = std::make_shared<pbr::Results>(pbr::Results::of(std::move(c)));
      f.c = std::shared_ptr<pbr::Container>(results, &results->container);
      f.results = results;
    } else {
      f.c = std::make_shared<pbr::Container>(std::move(c));
    }
  } catch (const ApiError&) {
    throw;
  } catch (const std::exception& e) {
    map_library_error(e);
    throw ApiError(500, "io", e.what());
  }
  if (f.c->parts.size() + 1 > limits.entries)
    throw ApiError(413, "limit", path + ": more than " + std::to_string(limits.entries) + " entries");
  return f;
}

namespace {

// A part's bytes, never more than it may hold: its listed size in a complete file, else as many as the zip says it
// holds, at most `inflate_ratio` times its packed size (api.md 6).
class Bounded : public pbr::Stream {
 public:
  Bounded(std::unique_ptr<pbr::Stream> in, std::uint64_t most, std::string part)
      : in_(std::move(in)), left_(most), part_(std::move(part)) {}
  std::size_t read(char* out, std::size_t n) override {
    const std::size_t got = in_->read(out, n);
    if (got > left_) {
      t_limit = true;
      throw Limit(part_ + ": inflates past what it may hold");
    }
    left_ -= got;
    return got;
  }

 private:
  std::unique_ptr<pbr::Stream> in_;
  std::uint64_t left_;
  std::string part_;
};

}  // namespace

std::unique_ptr<pbr::Stream> open_part(const pbr::Container& c, const std::string& part, const Limits& limits) {
  if (!c.has(part)) missing("no part " + part);
  std::uint64_t most = UINT64_MAX;
  if (const auto packed = c.packed(part)) most = std::max<std::uint64_t>(*packed, 1) * limits.inflate_ratio;
  if (part == pbr::kManifest) most = limits.manifest_bytes;
  const auto it = c.parts.find(part);
  if (it != c.parts.end() && it->second.listed && !c.stopped)
    if (const Value* b = it->second.entry.find("bytes"); b && b->is_integer() && b->as_int() >= 0)
      most = std::min<std::uint64_t>(most, static_cast<std::uint64_t>(b->as_int()));
  return std::make_unique<Bounded>(c.open_part(part), most, part);
}

namespace {

pbr::Rows csv(const pbr::Container& c, const std::string& part, const Limits& limits) {
  return pbr::Rows(part, open_part(c, part, limits), limits.row_bytes);
}

std::string sha256_of(pbr::Stream& in) {
  pbr::Sha256 h;
  char buf[1 << 16];
  while (const std::size_t n = in.read(buf, sizeof buf)) h.add(buf, n);
  return h.hex();
}

}  // namespace

// A [[source]]'s state by the stale rule (container.md 2.3): its file beside the container, hashed where it is.
std::string source_state_of(const Root& root, const std::string& path, const std::string& sha256, const Limits& limits) {
  try {
    const fs::path at = resolve(root, path, limits.path_bytes);
    if (!fs::is_regular_file(at)) return "missing";
    auto in = pbr::open_file(at);
    return sha256_of(*in) == bare_hash(sha256) ? "current" : "stale";
  } catch (const std::exception&) {
    return "missing";
  }
}

std::string etag(const pbr::Container& c) { return "sha256:" + pbr::sha256_hex(c.read(std::string(pbr::kManifest))); }

namespace {

std::uint64_t bytes_on_disk(const fs::path& at) {
  const pbr::Beneath file = pbr::Beneath::to_read(at);
  if (file.what() != pbr::Beneath::What::folder) return file.bytes();
  std::uint64_t n = 0;
  for (const std::string& part : file.files()) n += file.in(part).bytes();
  return n;
}

// The kinds registry, by name: each file's values.
const std::map<std::string, Value>& kinds() {
  static const std::map<std::string, Value> k = [] {
    std::map<std::string, Value> out;
    for (std::size_t i = 0; i < pbr::kKindFileCount; ++i) out[pbr::kKindFiles[i].name] = pbr::parse_manifest(pbr::kKindFiles[i].toml);
    return out;
  }();
  return k;
}

}  // namespace

const Value* kind_file(const std::string& kind) {
  const auto it = kinds().find(kind);
  return it == kinds().end() ? nullptr : &it->second;
}

const Value* primary_source(const Value& manifest, const std::string& kind) {
  std::set<std::string> roles;
  if (const Value* kf = kind_file(kind))
    if (const Value* pr = kf->find("primary_roles"); pr && pr->is_array())
      for (const auto& x : pr->items()) roles.insert(x.as_string());
  if (const Value* src = manifest.find("source"); src && src->is_array())
    for (const auto& x : src->items())
      if (x.is_table() && roles.contains(x.string_or("role"))) return &x;
  return nullptr;
}

namespace {

// The first app that views `extension` (apps.toml's views), for a file whose origin names no app.
std::string first_viewer(const std::string& extension) {
  static const std::map<std::string, std::string> viewers = [] {
    std::map<std::string, std::string> out;
    std::vector<fs::path> dirs;
    if (const char* d = std::getenv("PAPERBOAT_DATA_DIR"); d && *d) dirs.emplace_back(d);
    try {
      dirs.push_back(paths::exe_dir().parent_path() / "share" / "paperboat");
      dirs.push_back(paths::exe_dir());
    } catch (...) {
    }
    for (const auto& d : dirs) {
      std::error_code ec;
      if (!fs::exists(d / "apps.toml", ec)) continue;
      try {
        std::ifstream in(d / "apps.toml", std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const Value apps = pbr::parse_manifest(text);
        if (const Value* list = apps.find("apps"); list && list->is_array())
          for (const auto& a : list->items())
            if (const Value* views = a.find("views"); views && views->is_array())
              for (const auto& v : views->items())
                if (v.is_string() && !out.contains(v.as_string())) out[v.as_string()] = a.string_or("id");
      } catch (...) {
      }
      break;
    }
    return out;
  }();
  const auto it = viewers.find(extension);
  return it == viewers.end() ? std::string() : it->second;
}

// `live`: the service writes it itself. Else a writing container is asked of its writer's mark: still writing, stopped
// where it stopped (container.md 1.6), or "" where nobody here can tell, which is left unsaid.
std::string state_word(const File& f, bool live) {
  if (live) return "writing";
  return f.c->state == "writing" ? pbr::writer_state(f.at) : f.c->state;
}

bool is_results(const pbr::Container& c) { return c.opens == pbr::Opens::kind && c.kind == "results"; }

}  // namespace

[[noreturn]] void not_kind(const pbr::Container& c) {
  const std::string app = c.manifest.find("origin") ? c.manifest.at("origin").string_or("app") : std::string();
  throw ApiError(422, "version",
                 "a " + c.kind + " " + c.kind_version + " file: this service reads it as a container only" +
                     (app.empty() ? std::string() : "; open it in " + app));
}

ojson head_json(const File& f, bool live) {
  const pbr::Container& c = *f.c;
  const Value* kf = c.opens == pbr::Opens::kind ? kind_file(c.kind) : nullptr;
  ojson h;
  h["path"] = f.path;
  h["form"] = c.form;
  h["kind"] = c.kind;
  h["label"] = kf ? kf->string_or("label", c.kind) : c.kind;
  h["icon"] = kf ? kf->string_or("icon", "file") : "file";
  if (const Value* t = c.manifest.find("title"); t && t->is_string()) h["title"] = t->as_string();
  if (const std::string s = state_word(f, live); !s.empty()) h["state"] = s;
  h["created"] = string_or_null(c.manifest, "created");
  h["version"] = c.version;
  h["kind_version"] = c.kind_version;
  ojson origin = ojson::object();
  std::string app;
  if (const Value* o = c.manifest.find("origin"); o && o->is_table()) {
    for (const char* k : {"app", "app_version", "saved"})
      if (const Value* v = o->find(k); v && v->is_string()) origin[k] = v->as_string();
    app = o->string_or("app");
  }
  h["origin"] = origin;
  if (app.empty()) app = first_viewer(kf ? kf->string_or("extension", "pbr") : "pbr");
  h["opens"] = app.empty() ? ojson(nullptr) : ojson(app);
  const auto marks = pbr::marks(c.manifest);
  h["edited"] = pbr::edited(marks);
  h["edits"] = {{"marks", marks.size()},
                {"data", std::count_if(marks.begin(), marks.end(), [](const pbr::Mark& m) { return m.data(); })}};
  h["etag"] = f.etag.empty() ? etag(c) : f.etag;
  h["bytes"] = bytes_on_disk(f.at);
  return h;
}

namespace {

// ---- results: tables and their columns ----

struct TableInfo {
  const Value* table = nullptr;
  std::string id, part;
  std::map<std::string, const Value*> signal_of;  // a known column's signal, by its id
};

TableInfo table_info(const pbr::Results& r, const std::string& id) {
  TableInfo t;
  t.table = r.table(id);
  if (!t.table) missing("no table " + id);
  t.id = id;
  t.part = t.table->string_or("part");
  for (const auto* s : r.signals)
    if (s->string_or("table") == id)
      for (const auto& e : pbr::element_ids(*s)) t.signal_of[e] = s;
  return t;
}

// A table's rows as they are read, each kept column's cell and t's value.
class TableReader {
 public:
  TableReader(const pbr::Container& c, const TableInfo& info, const std::vector<std::string>& ids, const Limits& limits)
      : rows_(csv(c, info.part, limits)) {
    const auto place = pbr::places(rows_.header());
    auto index = [&](const std::string& id) -> std::size_t {
      const auto it = place.find(id);
      if (it == place.end()) invalid("table " + info.id + " has no column " + id, info.part);
      return it->second;
    };
    t_ = index("t");
    for (const auto& id : ids) keep_.push_back(index(id));
  }
  bool next() {
    if (!rows_.next(row_)) return false;
    if (!row_[t_]) invalid(rows_.path() + ", row " + std::to_string(rows_.row_number()) + ": t is missing", rows_.path());
    t = pbr::parse_double(*row_[t_]);
    ++n;
    return true;
  }
  const pbr::Cell& cell(std::size_t i) const { return row_[keep_[i]]; }
  const pbr::Cell& t_cell() const { return row_[t_]; }
  double t = 0;
  std::uint64_t n = 0;  // rows read

 private:
  pbr::Rows rows_;
  pbr::Row row_;
  std::size_t t_ = 0;
  std::vector<std::size_t> keep_;
};

// Columns frames (api.md 1.3): one JSON line, then each column's values and its missing mask.
class Frames {
 public:
  // A frame holds at most `most_rows` rows and about `most_bytes`, whichever is fewer rows: memory is the same however
  // many columns a table has (a 50 x 50 matrix's signal has 2 500 of them).
  Frames(std::vector<std::pair<std::string, std::string>> columns, std::uint64_t most_rows, std::uint64_t most_bytes)
      : cols_(std::move(columns)), data_(cols_.size()), missing_(cols_.size()) {
    std::uint64_t width = 1;  // a row's bytes in a frame: each value, and a bit of each column's mask
    for (const auto& c : cols_) width += (c.second == "bool" ? 1u : 8u) + 1;
    most_ = std::clamp<std::uint64_t>(most_bytes / width, 1, std::max<std::uint64_t>(most_rows, 1));
  }

  bool add(const std::vector<pbr::Datum>& row, const Write& write) {
    for (std::size_t i = 0; i < cols_.size(); ++i) {
      std::string& d = data_[i];
      auto& m = missing_[i];
      if (m.size() * 8 <= rows_) m.push_back(0);
      const pbr::Datum& v = row[i];
      std::uint64_t bits = 0;
      if (std::holds_alternative<std::monostate>(v)) {
        m[rows_ / 8] = static_cast<unsigned char>(m[rows_ / 8] | (1u << (rows_ % 8)));
        any_.insert(i);
      } else if (const auto* x = std::get_if<double>(&v)) {
        bits = std::bit_cast<std::uint64_t>(*x);
      } else if (const auto* n = std::get_if<std::int64_t>(&v)) {
        bits = static_cast<std::uint64_t>(*n);
      } else if (const auto* b = std::get_if<bool>(&v)) {
        bits = *b ? 1 : 0;
      }
      if (cols_[i].second == "bool") {
        d.push_back(static_cast<char>(bits & 1));
      } else {
        for (int k = 0; k < 8; ++k) d.push_back(static_cast<char>((bits >> (8 * k)) & 0xFF));
      }
    }
    ++rows_;
    if (rows_ >= most_) return flush(write);
    return true;
  }

  bool flush(const Write& write, bool even_empty = false) {
    if (rows_ == 0 && !(even_empty && !sent_)) return true;
    ojson cols = ojson::array();
    for (std::size_t i = 0; i < cols_.size(); ++i) {
      ojson c = {{"id", cols_[i].first}, {"type", cols_[i].second}};
      if (any_.contains(i)) c["missing"] = true;
      cols.push_back(c);
    }
    ojson head = {{"columns", cols}, {"rows", rows_}};
    if (!for_.empty()) head["for"] = for_;
    std::string out = head.dump() + "\n";
    for (std::size_t i = 0; i < cols_.size(); ++i) {
      out += data_[i];
      if (any_.contains(i)) out.append(missing_[i].begin(), missing_[i].end());
      data_[i].clear();
      missing_[i].clear();
    }
    any_.clear();
    rows_ = 0;
    sent_ = true;
    return write(out);
  }

  std::string for_;

 private:
  std::vector<std::pair<std::string, std::string>> cols_;
  std::uint64_t most_ = 1, rows_ = 0;
  std::vector<std::string> data_;
  std::vector<std::vector<unsigned char>> missing_;
  std::set<std::size_t> any_;
  bool sent_ = false;
};

// The columns a data route is asked for: those of columns=, else every known one in the header's order. t is in none.
std::vector<std::string> asked_columns(const Request& r, const pbr::Container& c, const TableInfo& info,
                                       const Limits& limits) {
  std::vector<std::string> ids;
  if (const std::string cols = query(r, "columns"); !cols.empty()) {
    for (const auto& id : listed_ids(cols)) {
      if (id == "t") continue;
      if (!info.signal_of.contains(id)) missing("table " + info.id + " has no column " + id);
      ids.push_back(id);
    }
  } else {
    pbr::Rows head = csv(c, info.part, limits);
    for (const auto& h : head.header())
      if (info.signal_of.contains(h)) ids.push_back(h);
  }
  return ids;
}

const pbr::Results& open_results(const File& f) {
  if (!f.results) not_kind(*f.c);
  return *f.results;
}

// The answer's stream, errors and all: a stream that fails half-way ends the body short (the reader sees it cut).
Response streamed(std::string type, std::function<Headers(const Write&)> body) {
  Response r;
  r.headers.emplace_back("Content-Type", std::move(type));
  r.stream = std::move(body);
  return r;
}

// The columns a table's cache keeps (columns.hpp): all its numeric ones, whatever is asked for now.
std::vector<std::pair<std::string, std::string>> cached_columns(const pbr::Container& file, const TableInfo& info,
                                                                const Limits& limits) {
  std::vector<std::pair<std::string, std::string>> out;
  pbr::Rows head = csv(file, info.part, limits);
  for (const auto& id : head.header()) {
    const auto signal = info.signal_of.find(id);
    if (signal == info.signal_of.end()) continue;
    const std::string type = pbr::signal_type(*signal->second);
    if (type == "f64" || type == "i64" || type == "bool") out.emplace_back(id, type);
  }
  return out;
}

// What says the columns' values at a time: the sample there (at an event's two rows, the side's), or the rows before
// and after it. Nothing of either outside the table's times.
struct Around {
  std::vector<pbr::Datum> on, before, after;
  double before_t = 0, after_t = 0;
};

Around around(const pbr::Container& file, const TableInfo& info, const std::vector<std::string>& ids,
              const std::vector<std::string>& types, double t, bool left, const Limits& limits) {
  Around a;
  TableReader reader(file, info, ids, limits);
  std::vector<pbr::Datum> prev(ids.size()), cur(ids.size());
  bool have_prev = false;
  double prev_t = 0;
  while (reader.next()) {
    for (std::size_t k = 0; k < ids.size(); ++k) cur[k] = pbr::decode(reader.cell(k), types[k]);
    if (reader.t == t) {
      if (a.on.empty() || !left) a.on = cur;
    } else if (reader.t > t) {
      if (a.on.empty() && have_prev) a = {{}, prev, cur, prev_t, reader.t};
      break;
    }
    prev = cur;
    prev_t = reader.t;
    have_prev = true;
  }
  return a;
}

// The first row of the cache at `t` or after it.
std::uint64_t first_at(const Columns& kept, double t) {
  std::uint64_t lo = 0, hi = kept.rows();
  while (lo < hi) {
    const std::uint64_t mid = lo + (hi - lo) / 2;
    if (kept.t(mid) < t) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// The same from the cache, whose t never falls.
Around around(const Columns& kept, const std::vector<std::string>& ids, double t, bool left) {
  std::uint64_t lo = first_at(kept, t);
  auto at = [&](std::uint64_t row) {
    std::vector<pbr::Datum> out;
    for (const auto& id : ids) out.push_back(kept.value(kept.place(id), row));
    return out;
  };
  Around a;
  if (lo < kept.rows() && kept.t(lo) == t) {
    while (!left && lo + 1 < kept.rows() && kept.t(lo + 1) == t) ++lo;
    a.on = at(lo);
  } else if (lo > 0 && lo < kept.rows()) {
    a = {{}, at(lo - 1), at(lo), kept.t(lo - 1), kept.t(lo)};
  }
  return a;
}

// What thin and the difference are asked of t: buckets=, and from= and to= where given.
struct Asked {
  std::uint64_t buckets = 0;
  std::optional<double> from, to;
};

Asked asked_range(const Request& r, const Limits& limits) {
  Asked a;
  a.buckets = count(required(r, "buckets"), "buckets");
  if (a.buckets == 0) invalid("buckets is at least 1");
  if (a.buckets > limits.buckets)
    throw ApiError(413, "limit", "buckets is at most " + std::to_string(limits.buckets));
  for (const auto& [name, at] : {std::pair{"from", &a.from}, std::pair{"to", &a.to}})
    if (const std::string v = query(r, name); !v.empty()) {
      *at = number(v, name);
      if (!std::isfinite(**at)) invalid(std::string(name) + " is \"" + v + "\", not a time of the table");
    }
  if (a.from && a.to && *a.from > *a.to) invalid("from is after to");
  return a;
}

// results/thin: each column's frames of what its buckets keep, "for" the column. A large table's come from its column
// cache under `cache`; else in one pass over its rows (two when the range is the table's own, to find it).
Response thin(const Request& r, const std::shared_ptr<pbr::Container>& file, const TableInfo& info, const Limits& limits,
              const fs::path& cache) {
  const Asked asked = asked_range(r, limits);
  const auto [buckets, from, to] = asked;

  std::vector<std::string> ids;
  std::vector<std::string> types;
  for (const auto& id : asked_columns(r, *file, info, limits)) {
    const std::string type = pbr::signal_type(*info.signal_of.at(id));
    if (type != "f64" && type != "i64" && type != "bool") {
      if (!query(r, "columns").empty()) invalid(id + " is " + type + ": it has no lowest nor highest");
      continue;
    }
    ids.push_back(id);
    types.push_back(type);
  }
  (void)TableReader(*file, info, ids, limits);  // the header's check now, so it is an error, not a cut body

  TableInfo own;  // what the stream reads: info's table and signals point into the results, which end with the request
  own.id = info.id;
  own.part = info.part;
  const auto numeric = cached_columns(*file, info, limits);
  return streamed("application/vnd.paperboat.columns", [=](const Write& write) -> Headers {
    if (const auto kept = Columns::of(cache, *file, own.part, numeric, ids, limits); kept && kept->rows() > 0) {
      const double first = from ? *from : kept->t(0), last = to ? *to : kept->t(kept->rows() - 1);
      // columns are thinned side by side, a machine's worth at a time so that the points held stay few
      using Points = std::vector<std::pair<double, pbr::Datum>>;
      const std::size_t together = std::max(std::thread::hardware_concurrency(), 1u);
      for (std::size_t i = 0; i < ids.size();) {
        std::vector<std::future<Points>> found;
        for (std::size_t k = i; k < std::min(ids.size(), i + together); ++k)
          found.push_back(std::async(std::launch::async, [&, k] {
            Points points;
            if (first <= last)
              kept->thin(ids[k], first, last, buckets, [&](double t, const pbr::Datum& v) {
                points.emplace_back(t, v);
                return true;
              });
            return points;
          }));
        for (auto& column : found) {
          Frames out({{"t", "f64"}, {ids[i], types[i]}}, limits.frame_rows, limits.frame_bytes);
          out.for_ = ids[i++];
          for (const auto& [t, v] : column.get())
            if (!out.add({t, v}, write)) return {};
          if (!out.flush(write, true)) return {};
        }
      }
      return {};
    }
    std::optional<double> first = from, last = to;
    if (!from || !to) {
      TableReader rows(*file, own, {}, limits);
      while (rows.next()) {
        if (!std::isfinite(rows.t)) continue;
        if (!from && !first) first = rows.t;
        if (!to) last = rows.t;
      }
    }
    std::vector<Frames> out;
    std::vector<Picks> picks(ids.size());
    // the frames held at once stay within frame_bytes, however many columns there are
    const std::uint64_t each = limits.frame_bytes / std::max<std::size_t>(ids.size(), 1);
    for (std::size_t i = 0; i < ids.size(); ++i) {
      out.emplace_back(std::vector<std::pair<std::string, std::string>>{{"t", "f64"}, {ids[i], types[i]}},
                       limits.frame_rows, each);
      out.back().for_ = ids[i];
    }
    std::vector<Picks::Take> takes;  // made once: a sample of every row passes through one
    for (std::size_t i = 0; i < ids.size(); ++i)
      takes.emplace_back([&out, &write, i](const Sample& s) { return out[i].add({s.t, s.value}, write); });
    if (first && last && *first <= *last) {
      const Buckets cut(*first, *last, buckets);
      TableReader rows(*file, own, ids, limits);
      while (rows.next()) {
        if (!(rows.t >= *first)) continue;
        if (rows.t > *last) break;
        const std::uint64_t k = cut.of(rows.t);
        for (std::size_t i = 0; i < ids.size(); ++i) {
          const pbr::Datum v = pbr::decode(rows.cell(i), types[i]);
          if (std::holds_alternative<std::monostate>(v)) picks[i].gap(rows.n - 1, rows.t);
          else if (!picks[i].add(k, {rows.n - 1, rows.t, v}, takes[i])) return {};
        }
      }
    }
    for (std::size_t i = 0; i < ids.size(); ++i)
      if (!picks[i].finish(takes[i]) || !out[i].flush(write, true)) return {};
    return {};
  });
}

// ---- two files (2.6) ----

// A table's rows for compare and the difference, the columns `ids` of the types `types`: those whose t is a number.
RowSource rows_of(const std::shared_ptr<pbr::Container>& file, const TableInfo& info,
                  const std::vector<std::string>& ids, const std::vector<std::string>& types, const Limits& limits) {
  auto reader = std::make_shared<TableReader>(*file, info, ids, limits);
  return [file, reader, types, part = info.part, last = -std::numeric_limits<double>::infinity()](
             double& t, std::vector<pbr::Datum>& values) mutable {
    do {
      if (!reader->next()) return false;
    } while (!std::isfinite(reader->t));
    if (reader->t < last) invalid(part + ", row " + std::to_string(reader->n) + ": t falls", part);
    t = last = reader->t;
    values.resize(types.size());
    for (std::size_t k = 0; k < types.size(); ++k) values[k] = pbr::decode(reader->cell(k), types[k]);
    return true;
  };
}

// The same from a column cache, from its row `row`.
RowSource rows_of(const std::shared_ptr<const Columns>& kept, const std::string& id, std::uint64_t row) {
  return [kept, column = kept->place(id), row](double& t, std::vector<pbr::Datum>& values) mutable {
    if (row >= kept->rows()) return false;
    kept->passed(row);
    t = kept->t(row);
    values.assign(1, kept->value(column, row));
    ++row;
    return true;
  };
}

// compare: b beside a, read from their CSV.
Response compare_files(const File& a, const File& b, const Limits& limits) {
  const pbr::Results &x = open_results(a), &y = open_results(b);
  auto reads = [&limits](const File& f, const pbr::Results& r) -> RowsOf {
    return [&limits, &f, &r](const std::string& table, const std::vector<std::string>& ids) {
      const TableInfo info = table_info(r, table);
      std::vector<std::string> types;
      for (const auto& id : ids) types.push_back(pbr::signal_type(*info.signal_of.at(id)));
      return rows_of(f.c, info, ids, types, limits);
    };
  };
  return json_answer(compare(x, reads(a, x), y, reads(b, y)));
}

// One file's side of a difference: what of it the stream reads, which outlives the results.
struct Subtracted {
  std::shared_ptr<pbr::Container> file;
  TableInfo info;  // id and part: its table and signals end with the results
  std::vector<std::pair<std::string, std::string>> numeric;  // the columns its cache keeps
  std::string type, unit;                                    // the signal's, and t's
  Between how = Between::linear;
};

Subtracted subtracted(const File& f, const std::string& signal, const Limits& limits) {
  const pbr::Results& res = open_results(f);
  for (const auto* s : res.signals) {
    const auto ids = pbr::element_ids(*s);
    if (std::find(ids.begin(), ids.end(), signal) == ids.end()) continue;
    Subtracted out;
    out.type = pbr::signal_type(*s);
    if (out.type != "f64" && out.type != "i64" && out.type != "bool")
      invalid(signal + " is " + out.type + ": it has no difference");
    const TableInfo info = table_info(res, s->string_or("table"));
    out.file = f.c;
    out.info.id = info.id;
    out.info.part = info.part;
    out.how = between(*s, info.table);
    out.unit = info.table->string_or("unit", "s");
    out.numeric = cached_columns(*f.c, info, limits);
    (void)TableReader(*f.c, info, {signal}, limits);  // the header's check now, so it is an error, not a cut body
    return out;
  }
  missing(f.path + " has no signal " + signal);
}

// results/difference: b less a of one signal at a's rows, b between its own by its interpolation, thinned as thin.
// Where a has two rows at a time, or b jumps, there are two.
Response difference(const Request& r, const File& a, const File& b, const Limits& limits, const fs::path& cache) {
  const Asked asked = asked_range(r, limits);
  const std::string signal = required(r, "signal");
  const Subtracted x = subtracted(a, signal, limits), y = subtracted(b, signal, limits);
  if (x.unit != y.unit) invalid("t is in " + x.unit + " in one file and in " + y.unit + " in the other");
  return streamed("application/vnd.paperboat.columns", [=](const Write& write) -> Headers {
    auto cached = [&](const Subtracted& side) {
      auto kept = Columns::of(cache, *side.file, side.info.part, side.numeric, {signal}, limits);
      return kept && kept->rows() > 0 ? kept : nullptr;
    };
    const auto kept_a = cached(x), kept_b = cached(y);
    // a's from the first row in the range, b's from the one before it, which says what b is up to its next
    auto rows = [&](const Subtracted& side, const std::shared_ptr<const Columns>& kept, bool before) {
      if (!kept) return rows_of(side.file, side.info, {signal}, {side.type}, limits);
      std::uint64_t row = asked.from ? first_at(*kept, *asked.from) : 0;
      if (before && row > 0) --row;
      return rows_of(kept, signal, row);
    };
    std::optional<double> first = asked.from, last = asked.to;
    if (kept_a) {
      first = first.value_or(kept_a->t(0));
      last = last.value_or(kept_a->t(kept_a->rows() - 1));
    } else if (!first || !last) {
      RowSource pass = rows_of(x.file, x.info, {}, {}, limits);
      std::vector<pbr::Datum> none;
      for (double t = 0; pass(t, none);) {
        if (!first) first = t;
        if (!asked.to) last = t;
      }
    }
    Frames out({{"t", "f64"}, {signal, "f64"}}, limits.frame_rows, limits.frame_bytes);
    out.for_ = signal;
    if (first && last && *first <= *last) {
      const Buckets cut(*first, *last, asked.buckets);
      Picks picks;
      const Picks::Take take = [&](const Sample& s) { return out.add({s.t, s.value}, write); };
      std::uint64_t row = 0;
      bool heard = true;
      beside(rows(x, kept_a, false), {x.how}, rows(y, kept_b, true), {y.how},
             [&](double t, const Moment& in_a, const Moment& in_b) {
               if (t > *last) return false;
               if (in_a.rows == 0 || t < *first) return true;
               const auto left = gap(in_a.left[0], in_b.left[0]), right = gap(in_a.right[0], in_b.right[0]);
               auto traced = [&](const std::optional<pbr::Datum>& d) {
                 if (d) return picks.add(cut.of(t), {row++, t, *d}, take);
                 picks.gap(row++, t);  // one of the two has no value here: the trace breaks
                 return true;
               };
               heard = traced(left);
               if (heard && (in_a.rows > 1 || left != right)) heard = traced(right);
               return heard;
             });
      if (!heard || !picks.finish(take)) return {};
    }
    (void)out.flush(write, true);
    return {};
  });
}

}  // namespace

// ---- Response ----

std::string Response::header(std::string_view name) const {
  for (const auto& [k, v] : headers)
    if (k.size() == name.size() &&
        std::equal(k.begin(), k.end(), name.begin(), [](char a, char b) { return std::tolower(a) == std::tolower(b); }))
      return v;
  return {};
}

std::string Response::read_all(Headers* trailer) const {
  if (!stream) return body;
  std::string out;
  const Headers t = stream([&](std::string_view s) {
    out.append(s);
    return true;
  });
  if (trailer) *trailer = t;
  return out;
}

ojson Limits::json() const {
  return {{"manifest_bytes", manifest_bytes}, {"entries", entries}, {"path_bytes", path_bytes}, {"inflate_ratio", inflate_ratio}, {"upload_bytes", upload_bytes}, {"json_bytes", json_bytes}, {"buckets", buckets}, {"frame_rows", frame_rows}, {"frame_bytes", frame_bytes}, {"row_bytes", row_bytes}, {"records", records}, {"cache_bytes", cache_bytes}};
}

ojson registry() {
  ojson out = ojson::array();
  for (std::size_t i = 0; i < pbr::kKindFileCount; ++i) out.push_back(value_json(kinds().at(pbr::kKindFiles[i].name)));
  return out;
}

// ---- the service ----

// A root's id carries what this service instance is: after the helper restarts its roots are gone, and a caller that
// kept "r1" would have asked another caller's folder (S4 of the QA nits on 0.9.0).
Service::~Service() = default;

std::size_t Service::unfinished() const { return writes_->unfinished(); }
AwakeClock::time_point AwakeClock::now() noexcept {
  timespec t{};
#ifdef __APPLE__
  ::clock_gettime(CLOCK_UPTIME_RAW, &t);
#else
  ::clock_gettime(CLOCK_MONOTONIC, &t);
#endif
  return time_point(std::chrono::seconds(t.tv_sec) + std::chrono::nanoseconds(t.tv_nsec));
}

void Service::drop_left_caches() { drop_left_columns(columns_); }

void Service::tidy() {
  clear_unfinished_columns(columns_);
  drop_left_caches();
  std::error_code ec;
  fs::remove_all(exports_scratch_, ec);  // a subset on its way out when the last one stopped
}

void Service::leave(const std::string& lease) { writes_->leave(lease); }

void Service::expire(AwakeClock::time_point now) {
  writes_->expire(now);
  bell_->ring();
}

Service::Service(std::string version)
    : version_(std::move(version)), bell_(std::make_unique<Bell>()), writes_(std::make_unique<Writes>(*bell_)), changes_(std::make_unique<Changes>()), exports_(std::make_unique<Exports>()), index_(std::make_unique<Index>()), spool_(paths::home() / "cache" / "pbr" / "spool"), columns_(paths::home() / "cache" / "pbr" / "columns"), exports_scratch_(paths::home() / "cache" / "pbr" / "exports") {
  news_ = std::make_unique<News>(*writes_, *bell_, limits_);
  std::random_device entropy;
  char nonce[9];
  std::snprintf(nonce, sizeof nonce, "%08x", entropy());
  instance_ = nonce;
}

std::string Service::add_root(const fs::path& dir, bool write, std::vector<std::string> readonly_paths) {
  std::error_code ec;
  const fs::path real = fs::canonical(dir, ec);
  if (ec || !fs::is_directory(real)) throw ApiError(404, "missing", "no folder " + dir.string());
  for (const auto& p : readonly_paths)
    if (pbr::path_problem(p)) throw ApiError(400, "path", "readonly_paths: " + p + " is not a path in the folder");
  std::lock_guard lock(mutex_);
  if (reach_) {
    const auto holds = [&](const std::vector<fs::path>& folders) {
      return std::any_of(folders.begin(), folders.end(), [&](const fs::path& folder) {
        return std::mismatch(folder.begin(), folder.end(), real.begin(), real.end()).first == folder.end();
      });
    };
    if (!holds(reach_->write) && (write || !holds(reach_->read)))
      throw ApiError(403, "refused",
                     real.string() + ": the results service may not " + (write ? "write" : "read") +
                         " there. It reaches your home folder, /mnt, /media, /run/media, /srv, /tmp and the hubs "
                         "Paperboat knew when it started");
  }
  pbr::no_links_in(real);  // others write there too: what resolve() found is held to when it is opened
  const std::string id = "r" + instance_ + "-" + std::to_string(++next_root_);
  roots_[id] = {id, real, write, std::move(readonly_paths)};
  return id;
}

void Service::prepare(Door& door) const {
  door.person = pbr::this_person();
  std::error_code ec;
  fs::create_directories(exports_scratch_, ec);
  std::string made = (exports_scratch_ / "lease-XXXXXX").string();
  if (::mkdtemp(made.data())) door.downloads = made;  // where it can't be made, a download says so
}

void Service::admit(const Door& door) {
  for (const Door::Folder& f : door.folders) {
    const fs::path& dir = f.root.dir;
    if (!dir.is_absolute() || fs::canonical(dir) != dir) throw ApiError(403, "refused", dir.string() + " is not where it was");
    pbr::no_links_in(dir);
    (void)fs::directory_iterator(dir);  // throws where the wall round this thread leaves it out
    for (const auto& p : f.root.readonly_paths)
      if (pbr::path_problem(p)) throw ApiError(400, "path", "readonly_paths: " + p + " is not a path in the folder");
  }
}

void Service::follow_changes() {
  auto before = [this](const Root& root, const std::string& path, bool fresh) { news_->follow(root, path, fresh); };
  writes_->before_changes(before);
  changes_->before_changes(before);
  exports_->before_changes(before);
}

std::vector<ojson> Service::news(std::uint64_t& seen) { return news_->next(seen); }

void Service::spool_at(fs::path dir) {
  std::lock_guard lock(mutex_);
  spool_ = std::move(dir);
}

void Service::confined(Reach reach) {
  std::lock_guard lock(mutex_);
  reach_ = std::move(reach);
}

void Service::stamp(Stamp s) {
  std::lock_guard lock(mutex_);
  stamp_ = std::move(s);
}

void Service::drop_root(const std::string& id) {
  std::lock_guard lock(mutex_);
  if (!roots_.erase(id)) throw ApiError(404, "missing", "no root " + id);
}

std::optional<Root> Service::root(const std::string& id) const {
  std::lock_guard lock(mutex_);
  if (id.starts_with("spool:")) {
    // an app's name, which is its folder's: nothing that could name another folder
    const std::string_view app = std::string_view(id).substr(6);
    const auto plain = [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_'; };
    if (app.empty() || app.size() > 64 || !std::all_of(app.begin(), app.end(), plain)) return std::nullopt;
    return Root{id, spool_ / fs::path(app), true, {}};
  }
  const auto it = roots_.find(id);
  if (it == roots_.end()) return std::nullopt;
  return it->second;
}

Response Service::handle(const Request& request, const Door* door) {
  t_limit = false;
  t_root_dir.clear();
  try {
    Response out = route(request, door);
    if (request.method != "GET") bell_->ring();  // a change of the service's own is seen at once
    return out;
  } catch (const ApiError& e) {
    return error_answer(e.status, e.code, e.what(), e.part);
  } catch (const std::exception& e) {
    if (t_limit) return error_answer(413, "limit", e.what());
    try {
      map_library_error(e);
    } catch (const ApiError& m) {
      return error_answer(m.status, m.code, m.what(), m.part);
    }
    return error_answer(500, "io", e.what());
  }
}

namespace {

[[noreturn]] void beyond() {
  throw ApiError(403, "refused", "a lease's socket reaches its own project and work folders, and no other");
}

}  // namespace

Response Service::route(const Request& r, const Door* door) {
  const std::string& m = r.method;
  const std::string& route = r.route;
  const bool get = m == "GET" || m == "HEAD";
  // the columns kept of a part are found by its hash alone, which is no proof that a lease has the part
  const fs::path columns = door ? fs::path() : columns_;
  if (!door) expire();  // others' writes are not a lease's to end

  // A write from a page carries Paperboat-Pbr: 0, so a form or a link from another site can't make one (api.md 1).
  if (!get) {
    const auto h = r.headers.find("paperboat-pbr");
    if (h == r.headers.end() || h->second != "0")
      throw ApiError(403, "refused", "a " + m + " must carry the header Paperboat-Pbr: 0");
  }
  ojson body;
  auto parse_body = [&] { body = json_body(r, limits_); };
  auto the_root = [&]() -> Root {
    const std::string id = query(r, "root");
    if (door) {
      for (const Door::Folder& f : door->folders)
        if (id.empty() || id == f.root.id) {
          t_root_dir = f.root.dir.string();
          return f.root;
        }
      beyond();
    }
    if (id.empty()) missing("no root given: register a folder with POST roots and pass root=");
    auto found = root(id);
    if (!found) missing("no root " + id);
    t_root_dir = found->dir.string();
    return *found;
  };

  // ---- what the service is (2.1, 2.8) ----
  if (get && route == "hello") {
    ojson ks = ojson::array();
    for (std::size_t i = 0; i < pbr::kKindFileCount; ++i) {
      const Value& k = kinds().at(pbr::kKindFiles[i].name);
      ks.push_back({{"kind", k.string_or("kind")},
                    {"kind_version", k.string_or("kind_version")},
                    {"label", k.string_or("label")},
                    {"served", k.string_or("kind") == "results"}});
    }
    ojson hello = {{"protocol", kProtocol},
                   {"version", version_},
                   {"container", {{"reads", "1.1"}, {"writes", "1.1"}}},
                   {"kinds", ks},
                   // what an earlier service may not serve: a client asks before it offers one (api.md 2.1)
                   {"features", ojson::array({"difference", "export", "import", "runs"})},
                   {"limits", limits_.json()}};
    if (door) {
      ojson roots = ojson::array();
      for (const Door::Folder& f : door->folders)
        roots.push_back({{"root", f.root.id}, {"dir", f.seen}, {"write", f.root.write}, {"readonly_paths", f.root.readonly_paths}});
      hello["roots"] = std::move(roots);
    }
    return json_answer(hello);
  }
  if (get && route == "limits") return json_answer(limits_.json());
  if (get && route == "kinds") return json_answer({{"kinds", registry()}});
  if (get && route.starts_with("kinds/")) {
    const Value* k = kind_file(route.substr(6));
    if (!k) missing("no kind " + route.substr(6) + " in the registry");
    return json_answer(value_json(*k));
  }

  // ---- roots (1.2) ----
  if (door && (route == "roots" || route.starts_with("roots/"))) beyond();
  if (route == "roots" && get) {
    ojson list = ojson::array();
    std::lock_guard lock(mutex_);
    for (const auto& [id, rt] : roots_)
      list.push_back({{"root", id}, {"dir", rt.dir.string()}, {"write", rt.write}, {"readonly_paths", rt.readonly_paths}});
    return json_answer({{"roots", list}});
  }
  if (route == "roots" && m == "POST") {
    parse_body();
    if (!body.contains("dir") || !body["dir"].is_string()) invalid("roots needs { dir }");
    const fs::path dir = body["dir"].get<std::string>();
    if (!dir.is_absolute()) throw ApiError(400, "path", "dir must be an absolute folder");
    std::vector<std::string> ro;
    if (body.contains("readonly_paths")) {
      if (!body["readonly_paths"].is_array()) invalid("readonly_paths is a list of paths");
      for (const auto& p : body["readonly_paths"]) {
        if (!p.is_string()) invalid("readonly_paths is a list of paths");
        ro.push_back(p.get<std::string>());
      }
    }
    if (body.contains("write") && !body["write"].is_boolean()) invalid("write is true or false");
    const bool w = body.value("write", false);
    return json_answer({{"root", add_root(dir, w, std::move(ro))}});
  }
  if (route.starts_with("roots/") && m == "DELETE") {
    drop_root(route.substr(6));
    return json_answer(ojson::object());
  }

  // ---- routes that write (2.3 to 2.5): their guards, then their work ----
  static const std::set<std::pair<std::string, std::string>> writes = {
      {"POST", "write"},
      {"PATCH", "file"},
      {"POST", "edit"},
      {"POST", "subset"},
      {"POST", "undo"},
      {"POST", "export"},
      {"POST", "import"},
      {"DELETE", "runs"},
  };
  if (writes.contains({m, route}) || route.starts_with("write/")) {
    // POST write may name an app, whose kept runs it then writes to instead of a root
    std::optional<Root> spool;
    if (m == "POST" && route == "write") {
      parse_body();
      if (body.contains("spool")) {
        if (door) beyond();
        if (!query(r, "root").empty()) invalid("write takes a root, or spool");
        const std::string app = text_of(body, "spool");
        spool = root("spool:" + app);
        if (!spool) invalid("spool is an app's name: " + app);
        t_root_dir = spool->dir.string();
      }
    }
    const Root rt = spool ? *spool : the_root();
    if (!rt.write) throw ApiError(403, "refused", "the folder is read-only");
    std::string target = query(r, route == "import" ? "target" : "path");
    // a source's path= is what the manifest calls it: its bytes come with it, and no file is written by that name
    if (route.starts_with("write/")) target.clear();
    if (route == "export") {  // its body's path is what it reads: what it writes is target's
      parse_body();
      target = body.contains("target") && body["target"].is_object() ? text_of(body["target"], "path") : std::string();
    } else if (target.empty() && (route == "write" || route == "subset")) {
      parse_body();
      if (body.contains("path") && body["path"].is_string()) target = body["path"].get<std::string>();
      if (body.contains("to") && body["to"].is_object() && body["to"].contains("path") && body["to"]["path"].is_string())
        target = body["to"]["path"].get<std::string>();
    }
    if (!target.empty()) {
      (void)resolve(rt, target, limits_.path_bytes, false);
      if (under(target, rt.readonly_paths)) throw ApiError(403, "refused", target + " is in a read-only path");
    }
    if (m == "POST" && route == "write") return writes_->start(rt, body, limits_);
    if (route == "runs") {
      Response removed = writes_->remove(rt, r, limits_);
      drop_left_caches();
      return removed;
    }
    if (route.starts_with("write/")) return writes_->feed(rt, r, limits_);
    const Stamp as = stamp_for(r, door);
    const Changes::Spools spools = [&](const std::string& app) {
      if (door) beyond();
      return root("spool:" + app);
    };
    if (route == "export") return exports_->export_into(rt, r, limits_, as, version_, *writes_, *changes_, spools);
    if (route == "import") return exports_->import_file(rt, r, limits_, as, *writes_);
    return changes_->handle(rt, r, limits_, as, version_, *writes_, spools);
  }

  if (route == "heads" && m == "POST") {
    parse_body();
    if (!body.contains("paths") || !body["paths"].is_array()) invalid("heads needs { paths: [...] }");
    const Root rt = the_root();
    ojson heads = ojson::array();
    for (const auto& p : body["paths"]) {
      const std::string path = p.is_string() ? p.get<std::string>() : std::string();
      try {
        const File f = open_file(rt, path, limits_);
        heads.push_back(head_json(f, writes_->writing(f.at)));
      } catch (const std::exception& e) {  // one file's trouble (a disk error too) is its own entry, not the listing's
        ApiError found(500, "io", e.what());
        try {
          if (const auto* a = dynamic_cast<const ApiError*>(&e)) throw ApiError(*a);
          map_library_error(e);
        } catch (const ApiError& a) {
          found = a;
        }
        ojson err = {{"code", found.code}, {"message", found.what()}};
        if (!found.part.empty()) err["part"] = found.part;
        heads.push_back({{"path", path}, {"error", err}});
      }
    }
    return json_answer({{"heads", heads}});
  }

  if (!get) missing("no route " + m + " " + route);

  if (route == "find") return index_->find(the_root(), r, limits_, *writes_);
  if (route == "events") return events(the_root(), r, *writes_, *bell_, limits_);
  if (route == "export")
    return exports_->download(the_root(), r, limits_, stamp_for(r, door), version_, *writes_, door ? door->downloads : exports_scratch_);

  if (route == "compare" || route == "results/difference") {  // two files of one root, a= and b=
    const Root rt = the_root();
    const File a = open_file(rt, required(r, "a"), limits_), b = open_file(rt, required(r, "b"), limits_);
    return route == "compare" ? compare_files(a, b, limits_) : difference(r, a, b, limits_, columns);
  }

  static const std::set<std::string> reads = {"head", "manifest", "parts", "check", "state", "edits", "part",
                                              "sources", "results/signals", "results/rows", "results/thin", "results/at",
                                              "results/records"};
  if (!reads.contains(route)) missing("no route GET " + route);
  const Root rt = the_root();
  const std::string path = required(r, "path");

  if (route == "check") {
    // the full check (api.md 2.1): a file a reader refuses is its one error
    ojson problems = ojson::array();
    auto problem = [&](const std::string& level, const std::string& code, const std::string& message,
                       const std::string& part = {}) {
      ojson p = {{"level", level}, {"code", code}};
      if (!part.empty()) p["part"] = part;
      p["message"] = message;
      problems.push_back(p);
    };
    std::optional<File> f;
    try {
      f = open_file(rt, path, limits_);
    } catch (const ApiError& e) {
      if (e.status != 422 && e.status != 413) throw;
      problem("error", e.code, e.what(), e.part);
    }
    if (f) {
      const pbr::Container& c = *f->c;
      std::set<std::string> listed;
      if (const Value* ps = c.manifest.find("part"); ps && ps->is_array())
        for (const auto& p : ps->items())
          if (p.is_table()) listed.insert(p.string_or("path"));
      for (const auto& p : listed)
        if (!c.has(p)) problem("error", "missing", "the manifest lists " + p + ", which isn't in the file", p);
      for (const auto& [p, part] : c.parts) {
        if (!part.listed) {
          problem("warning", "not-listed", p + " is in the file but not in its manifest: kept, not trusted", p);
          continue;
        }
        if (c.stopped) continue;  // a writing container's hashes aren't checked (container.md 1.6)
        try {
          auto in = open_part(c, p, limits_);
          std::uint64_t n = 0;
          pbr::Sha256 h;
          char buf[1 << 16];
          while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got), n += got;
          const Value* b = part.entry.find("bytes");
          if (!(b && b->is_integer() && b->as_int() == static_cast<std::int64_t>(n)) || part.entry.string_or("sha256") != h.hex())
            problem("error", "hash", p + ": its bytes don't match the hash and size its manifest gives", p);
        } catch (const Limit& e) {
          t_limit = false;  // said here: a later error in this request is its own
          problem("error", "limit", e.what(), p);
        } catch (const pbr::Error& e) {
          problem("error", "invalid", e.what(), p);
        }
      }
      if (is_results(c)) {
        try {
          const pbr::Results& res = open_results(*f);
          for (const auto* t : res.tables) {
            const std::string id = t->string_or("id"), part = t->string_or("part");
            if (!c.has(part)) continue;  // said above
            try {
              const TableInfo info = table_info(res, id);
              std::vector<std::string> ids;
              for (const auto& [col, s] : info.signal_of) ids.push_back(col);
              TableReader rows(c, info, ids, limits_);
              std::vector<std::string> types;
              for (const auto& col : ids) types.push_back(pbr::signal_type(*info.signal_of.at(col)));
              while (rows.next())
                for (std::size_t i = 0; i < ids.size(); ++i) (void)pbr::decode(rows.cell(i), types[i]);
              const Value* want = t->find("rows");
              if (!c.stopped && want && want->is_integer() && want->as_int() != static_cast<std::int64_t>(rows.n))
                problem("error", "schema",
                        "table " + id + " has " + std::to_string(rows.n) + " rows; its manifest says " +
                            std::to_string(want->as_int()),
                        part);
            } catch (const ApiError& e) {
              problem("error", e.code == "invalid" ? "schema" : e.code, e.what(), part);
            } catch (const Limit& e) {
              t_limit = false;
              problem("error", "limit", e.what(), part);
            } catch (const pbr::Error& e) {
              problem("error", "invalid", e.what(), part);
            }
          }
          for (const auto* s : res.signals)
            if (!res.table(s->string_or("table")))
              problem("error", "schema", "signal " + s->string_or("id") + " is on table " + s->string_or("table") + ", which isn't listed");
          for (const char* part : {"events.csv", "parameters.csv", "log.csv"}) {
            if (!c.has(part)) continue;
            try {
              pbr::Rows rows = csv(c, part, limits_);
              pbr::Row row;
              while (rows.next(row)) {
              }
            } catch (const Limit& e) {
              t_limit = false;
              problem("error", "limit", e.what(), part);
            } catch (const pbr::Error& e) {
              problem("error", "invalid", e.what(), part);
            }
          }
        } catch (const pbr::Error& e) {
          problem("error", "schema", e.what());
        }
      }
      if (!c.unknown.empty())
        problem("note", "unknown",
                "made by a newer " + (c.manifest.find("origin") ? c.manifest.at("origin").string_or("app", "writer") : std::string("writer")) +
                    ": " + std::to_string(c.unknown.size()) + (c.unknown.size() == 1 ? " field" : " fields") + " not shown");
      if (pbr::edited(pbr::marks(c.manifest))) problem("note", "edited", "its data was edited since the run: see its marks");
    }
    const bool ok = std::none_of(problems.begin(), problems.end(), [](const ojson& p) { return p["level"] == "error"; });
    return json_answer({{"ok", ok}, {"problems", problems}});
  }

  const File f = open_file(rt, path, limits_);
  const pbr::Container& c = *f.c;

  if (route == "head") return json_answer(head_json(f, writes_->writing(f.at)));

  if (route == "manifest") {
    Response out;
    const std::string text = c.read(std::string(pbr::kManifest));
    if (query(r, "as") == "toml") {
      out.headers.emplace_back("Content-Type", "application/toml");
      out.body = text;
    } else {
      out = json_answer(value_json(c.manifest));
    }
    out.headers.emplace_back("ETag", "\"sha256:" + pbr::sha256_hex(text) + "\"");
    return out;
  }

  if (route == "parts") {
    ojson parts = ojson::array();
    for (const auto& [p, part] : c.parts) {
      ojson j;
      j["path"] = p;
      j["type"] = part.listed ? ojson(part.type) : ojson(nullptr);
      j["role"] = part.listed && !part.role.empty() ? ojson(part.role) : ojson(nullptr);
      const Value* b = part.listed ? part.entry.find("bytes") : nullptr;
      j["bytes"] = b && b->is_integer() ? ojson(b->as_int()) : ojson(c.size(p));
      j["sha256"] = part.listed && part.entry.find("sha256") ? ojson(part.entry.string_or("sha256")) : ojson(nullptr);
      j["listed"] = part.listed;
      std::string hash = "unchecked";
      if (part.listed && !c.stopped) {
        try {
          auto in = open_part(c, p, limits_);
          std::uint64_t n = 0;
          pbr::Sha256 h;
          char buf[1 << 16];
          while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got), n += got;
          hash = b && b->is_integer() && b->as_int() == static_cast<std::int64_t>(n) &&
                         part.entry.string_or("sha256") == h.hex()
                     ? "ok"
                     : "wrong";
        } catch (const pbr::Error&) {
          hash = "wrong";
        }
      }
      j["hash"] = hash;
      parts.push_back(j);
    }
    return json_answer({{"parts", parts}});
  }

  if (route == "state") {
    ojson s;
    if (const std::string st = state_word(f, writes_->writing(f.at)); !st.empty()) s["state"] = st;
    std::string stale = "none";
    const Value* primary = primary_source(c.manifest, c.kind);
    auto source_state = [&](const Value& src) {
      return source_state_of(rt, src.string_or("path"), src.string_or("sha256"), limits_);
    };
    if (primary) stale = source_state(*primary);
    s["stale"] = stale;
    if (primary) s["source"] = {{"path", primary->string_or("path")}, {"role", primary->string_or("role")}};
    s["edited"] = pbr::edited(pbr::marks(c.manifest));
    s["newer"] = {{"fields", c.unknown.size()}};
    return json_answer(s);
  }

  if (route == "edits") {
    const auto marks = pbr::marks(c.manifest);
    ojson list = ojson::array();
    for (auto it = marks.rbegin(); it != marks.rend(); ++it) {
      ojson e = it->entry ? value_json(*it->entry) : ojson::object();
      if (!e.is_object()) e = ojson::object();
      e["n"] = it->n;
      e["in_force"] = it->in_force;
      e["undoable"] = it->undoable;
      list.push_back(e);
    }
    return json_answer({{"edits", list}});
  }

  if (route == "sources") {
    ojson list = ojson::array();
    if (const Value* src = c.manifest.find("source"); src && src->is_array())
      for (const auto& x : src->items()) {
        if (!x.is_table()) continue;
        ojson j;
        j["path"] = x.string_or("path");
        j["role"] = string_or_null(x, "role");
        j["sha256"] = x.find("sha256") ? ojson(bare_hash(x.string_or("sha256"))) : ojson(nullptr);
        const Value* b = x.find("bytes");
        j["bytes"] = b && b->is_integer() ? ojson(b->as_int()) : ojson(nullptr);
        j["copied"] = string_or_null(x, "copied");
        const std::string st = source_state_of(rt, x.string_or("path"), x.string_or("sha256"), limits_);
        j["state"] = st;
        list.push_back(j);
      }
    return json_answer({{"sources", list}});
  }

  if (route == "part") {
    const std::string part = required(r, "part");
    if (!c.has(part)) missing("no part " + part);
    const auto it = c.parts.find(part);
    const std::string type = it != c.parts.end() && it->second.listed && !it->second.type.empty()
                                 ? it->second.type
                                 : (part == pbr::kManifest ? "application/toml" : "application/octet-stream");
    auto file = f.c;
    const Limits limits = limits_;
    Response out = streamed(type, [file, part, limits](const Write& write) -> Headers {
      auto in = open_part(*file, part, limits);
      pbr::Sha256 h;
      std::vector<char> buf(std::size_t{1} << 16);
      while (const std::size_t n = in->read(buf.data(), buf.size())) {
        h.add(buf.data(), n);
        if (!write({buf.data(), n})) return {};
      }
      return {{"Paperboat-Hash", "sha256:" + h.hex()}};
    });
    out.headers.emplace_back("Trailer", "Paperboat-Hash");
    if (!c.stopped || part == pbr::kManifest) {  // a stopped file's text parts end at their last whole line: no Range
      out.length = c.size(part);
      out.range = [file, part, limits](std::uint64_t offset, std::uint64_t length, const Write& write) {
        auto in = open_part(*file, part, limits);
        std::vector<char> buf(std::size_t{1} << 16);
        while (offset > 0) {  // a deflated part is read from its start
          const std::size_t n = in->read(buf.data(), static_cast<std::size_t>(std::min<std::uint64_t>(offset, buf.size())));
          if (n == 0) return;
          offset -= n;
        }
        while (length > 0) {
          const std::size_t n = in->read(buf.data(), static_cast<std::size_t>(std::min<std::uint64_t>(length, buf.size())));
          if (n == 0 || !write({buf.data(), n})) return;
          length -= n;
        }
      };
    }
    return out;
  }

  // ---- the results kind's routes (2.2) ----
  const pbr::Results& res = open_results(f);

  if (route == "results/signals") {
    ojson tables = ojson::array();
    for (const auto* t : res.tables) {
      ojson j;
      const std::string id = t->string_or("id");
      j["id"] = id;
      j["kind"] = string_or_null(*t, "kind");
      j["unit"] = t->string_or("unit", "s");
      ojson first = nullptr, last = nullptr;
      std::uint64_t n = 0;
      if (const std::string part = t->string_or("part"); c.has(part)) {
        static TableEnds kept;
        const Ends ends = kept.of(f, part, [&] {
          Ends found;
          TableReader rows(c, table_info(res, id), {}, limits_);
          while (rows.next()) {
            if (found.rows++ == 0) found.first = rows.t;
            found.last = rows.t;
          }
          return found;
        });
        n = ends.rows;
        if (n) first = double_json(ends.first), last = double_json(ends.last);
      }
      const Value* want = t->find("rows");
      j["rows"] = want && want->is_integer() && !c.stopped ? want->as_int() : static_cast<std::int64_t>(n);
      j["first"] = first;
      j["last"] = last;
      tables.push_back(j);
    }
    ojson signals = ojson::array();
    for (const auto* s : res.signals) {
      ojson j;
      j["id"] = s->string_or("id");
      j["name"] = string_or_null(*s, "name");
      j["unit"] = string_or_null(*s, "unit");
      j["display_unit"] = string_or_null(*s, "display_unit");
      j["path"] = string_or_null(*s, "path");
      j["description"] = string_or_null(*s, "description");
      j["type"] = pbr::signal_type(*s);
      const Value* shape = s->find("shape");
      j["shape"] = shape ? value_json(*shape) : ojson(nullptr);
      j["columns"] = pbr::element_ids(*s);
      j["interpolation"] = interpolation(*s, res.table(s->string_or("table")));
      j["table"] = s->string_or("table");
      signals.push_back(j);
    }
    return json_answer({{"tables", tables}, {"signals", signals}});
  }

  if (route == "results/rows") {
    const std::string table = required(r, "table");
    const TableInfo info = table_info(res, table);
    const std::vector<std::string> ids = asked_columns(r, c, info, limits_);  // t is always first
    std::optional<double> from, to;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> rows;
    if (const std::string v = query(r, "from"); !v.empty()) from = number(v, "from");
    if (const std::string v = query(r, "to"); !v.empty()) to = number(v, "to");
    if (const std::string v = query(r, "rows"); !v.empty()) {
      const auto ab = split(v, '-');
      if (ab.size() != 2) invalid("rows is a-b, the first and last row, from 0");
      rows = {count(ab[0], "rows"), count(ab[1], "rows")};
      if (rows->first > rows->second) invalid("rows is a-b, the first and last row: " + v + " ends before it starts");
      if (from || to) invalid("rows= or from= and to=, not both");
    }
    const std::string as = query(r, "as", "columns");
    if (as != "columns" && as != "csv") invalid("as is columns or csv");
    std::vector<std::pair<std::string, std::string>> cols = {{"t", "f64"}};
    for (const auto& id : ids) cols.emplace_back(id, pbr::signal_type(*info.signal_of.at(id)));
    if (as == "columns")
      for (const auto& [id, type] : cols)
        if (type != "f64" && type != "i64" && type != "bool") invalid(id + " is " + type + ": ask for it as=csv");
    // the header's check now, so a table without a column is an error, not a cut body
    (void)TableReader(c, info, ids, limits_);
    auto file = f.c;
    const Limits limits = limits_;
    const bool frames = as == "columns";
    TableInfo own;  // what the stream reads: info's table and signals point into `res`, which ends with this call
    own.id = info.id;
    own.part = info.part;
    // Frames of a large table come from its column cache, as thin's and at's do. CSV is the part's own text.
    const auto numeric = frames ? cached_columns(c, info, limits_) : std::vector<std::pair<std::string, std::string>>{};
    return streamed(frames ? "application/vnd.paperboat.columns" : "text/csv",
                    [=, cache = columns](const Write& write) -> Headers {
                      if (const auto kept = frames ? Columns::of(cache, *file, own.part, numeric, ids, limits) : nullptr) {
                        std::uint64_t first = 0, end = kept->rows();
                        if (rows) {
                          first = rows->first;
                          end = std::min(end, rows->second + 1);
                        }
                        if (from) first = first_at(*kept, *from);
                        if (to) end = first_at(*kept, std::nextafter(*to, HUGE_VAL));  // the first row past it
                        std::vector<std::size_t> places;
                        for (const auto& id : ids) places.push_back(kept->place(id));
                        Frames out(cols, limits.frame_rows, limits.frame_bytes);
                        std::vector<pbr::Datum> row(cols.size());
                        for (std::uint64_t i = first; i < end; ++i) {
                          kept->passed(i);
                          row[0] = kept->t(i);
                          for (std::size_t k = 0; k < places.size(); ++k) row[k + 1] = kept->value(places[k], i);
                          if (!out.add(row, write)) return {};
                        }
                        out.flush(write, true);
                        return {};
                      }
                      TableReader reader(*file, own, ids, limits);
                      Frames out(cols, limits.frame_rows, limits.frame_bytes);
                      std::string text;
                      if (!frames) {
                        pbr::Row head;
                        for (const auto& [id, type] : cols) head.emplace_back(id);
                        text = pbr::format_row(head);
                      }
                      std::vector<pbr::Datum> row(cols.size());
                      pbr::Row cells(cols.size());
                      while (reader.next()) {
                        const std::uint64_t i = reader.n - 1;
                        if (rows && i < rows->first) continue;
                        if (rows && i > rows->second) break;
                        if (from && reader.t < *from) continue;
                        if (to && reader.t > *to) break;
                        if (frames) {
                          row[0] = reader.t;
                          for (std::size_t k = 0; k < ids.size(); ++k) row[k + 1] = pbr::decode(reader.cell(k), cols[k + 1].second);
                          if (!out.add(row, write)) return {};
                        } else {
                          cells[0] = reader.t_cell();
                          for (std::size_t k = 0; k < ids.size(); ++k) cells[k + 1] = reader.cell(k);
                          text += pbr::format_row(cells);
                          if (text.size() >= (std::size_t{1} << 16)) {
                            if (!write(text)) return {};
                            text.clear();
                          }
                        }
                      }
                      if (frames) out.flush(write, true);
                      else if (!text.empty()) write(text);
                      return {};
                    });
  }

  if (route == "results/thin") return thin(r, f.c, table_info(res, required(r, "table")), limits_, columns);

  if (route == "results/at") {
    const double t = number(required(r, "t"), "t");
    const std::string side = query(r, "side", "right");
    if (side != "left" && side != "right") invalid("side is left or right");
    std::vector<std::string> wanted;
    if (const std::string cols = query(r, "columns"); !cols.empty()) wanted = listed_ids(cols);
    else
      for (const auto* s : res.signals)
        for (const auto& e : pbr::element_ids(*s)) wanted.push_back(e);
    // Each column's table, read once for all of its columns. There may be 100 000 of them, so nothing is searched once
    // for each.
    std::unordered_map<std::string, const Value*> signal_of;
    for (const auto* s : res.signals)
      for (auto& e : pbr::element_ids(*s)) signal_of[std::move(e)] = s;
    std::map<std::string, std::vector<std::string>> by_table;
    std::unordered_map<std::string_view, ojson> found;  // each column's value, null where it has none
    for (const auto& id : wanted) {
      const auto it = signal_of.find(id);
      if (it == signal_of.end()) missing("no column " + id);
      by_table[it->second->string_or("table")].push_back(id);
      found.try_emplace(id, nullptr);
    }
    for (const auto& [table, ids] : by_table) {
      const TableInfo info = table_info(res, table);
      std::vector<std::string> types;
      for (const auto& id : ids) types.push_back(pbr::signal_type(*signal_of.at(id)));
      const auto numeric = cached_columns(c, info, limits_);
      std::unordered_set<std::string_view> numbers;
      for (const auto& n : numeric) numbers.insert(n.first);
      const bool all = std::all_of(ids.begin(), ids.end(), [&](const std::string& id) { return numbers.contains(id); });
      const auto kept = all ? Columns::of(columns, c, info.part, numeric, ids, limits_) : nullptr;
      const bool left = side == "left";
      const Around a = kept ? around(*kept, ids, t, left) : around(c, info, ids, types, t, left, limits_);
      for (std::size_t k = 0; k < ids.size(); ++k) {
        if (!a.on.empty()) {
          found[ids[k]] = datum_json(a.on[k]);
        } else if (!a.before.empty()) {
          const std::string how = types[k] == "f64" ? interpolation(*signal_of.at(ids[k]), info.table) : "hold";
          const auto* x = std::get_if<double>(&a.before[k]);
          const auto* y = std::get_if<double>(&a.after[k]);
          if (how == "linear" && x && y)
            found[ids[k]] = double_json(*x + (*y - *x) * (t - a.before_t) / (a.after_t - a.before_t));
          else if (how == "hold") found[ids[k]] = datum_json(a.before[k]);
        }
      }
    }
    ojson::object_t values;  // in the order asked; only appended to, for it looks a key up by trying them all
    for (const auto& id : wanted)
      if (auto one = found.extract(id)) values.emplace_back(id, std::move(one.mapped()));
    return json_answer({{"t", double_json(t)}, {"values", ojson(std::move(values))}});
  }

  if (route == "results/records") {
    const std::string part = required(r, "part");
    if (part != "events.csv" && part != "parameters.csv" && part != "log.csv")
      invalid("records are of events.csv, parameters.csv or log.csv");
    if (!c.has(part)) missing("no part " + part);
    const std::uint64_t offset = query(r, "offset").empty() ? 0 : count(query(r, "offset"), "offset");
    const std::uint64_t asked = query(r, "limit").empty() ? 1000 : count(query(r, "limit"), "limit");
    if (asked == 0) invalid("limit is at least 1");
    const std::uint64_t limit = std::min<std::uint64_t>(asked, limits_.records);
    pbr::Rows rows = csv(c, part, limits_);
    const auto header = rows.header();
    ojson list = ojson::array();
    pbr::Row row;
    std::uint64_t i = 0;
    bool more = false;
    while (rows.next(row)) {
      if (i++ < offset) continue;
      if (list.size() >= limit) {
        more = true;
        break;
      }
      ojson o = ojson::object();
      for (std::size_t k = 0; k < header.size(); ++k) {
        if (!row[k]) o[header[k]] = nullptr;
        else if (header[k] == "t") o[header[k]] = double_json(pbr::parse_double(*row[k]));
        else o[header[k]] = *row[k];
      }
      list.push_back(o);
    }
    return json_answer({{"part", part}, {"rows", list}, {"next", more ? ojson(offset + list.size()) : ojson(nullptr)}});
  }

  missing("no route GET " + route);
}

}  // namespace paperboat::pbrd
