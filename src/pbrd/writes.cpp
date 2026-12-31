// The pbr service's routes that write a file as it is made (docs/pbr/api.md 2.3).
#include "writes.hpp"

#include "changes.hpp"  // lock_of
#include "find.hpp"     // pbr_files
#include "retention.hpp"
#include "watch.hpp"

#include "shared.hpp"

#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <limits>
#include <random>
#include <set>
#include <utility>

#include <sys/stat.h>

#include "../pbr/internal.hpp"  // is_utf8, now_utc, make_doubles

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using pbr::Value;

struct Writes::Write {
  struct Table {
    pbr::ResultsWriter::TableRows* rows = nullptr;
    std::vector<std::string> ids, types;  // the columns, t first
  };
  std::mutex mutex;  // one request at a time feeds a file
  fs::path root, folder;
  std::string path;                        // beneath the root
  std::unique_ptr<pbr::ResultsWriter> w;  // none once it is finished, dropped or left
  std::map<std::string, Table> tables;
  Time fed;  // guarded by Writes::mutex_
  std::string lease;     // whose socket it came through, if a lease's
  std::size_t keep = 0;  // a kept run: how many runs its app keeps; 0 for a file in a folder
  std::string group;     // a kept run's: the folder of its group in the spool, with its /
};

// The folder of a group of kept runs in its app's spool, with its /, and the spool itself for no group. A group is any
// text, which no name need hold, so the folder is a hash of it.
std::string group_folder(const std::string& group) {
  return group.empty() ? std::string() : pbr::sha256_hex(group).substr(0, 16) + "/";
}

// ---- what a caller sends ----

Value from_json(const ojson& j, int depth) {
  if (depth > 32) invalid("the body is nested too deep");
  if (j.is_boolean()) return j.get<bool>();
  if (j.is_number_unsigned() && j.get<std::uint64_t>() > std::uint64_t{std::numeric_limits<std::int64_t>::max()})
    invalid("a number past what the manifest holds: " + j.dump());
  if (j.is_number_integer()) return Value(j.get<std::int64_t>());
  if (j.is_number_float()) return j.get<double>();
  if (j.is_string()) return j.get<std::string>();
  if (j.is_array()) {
    Value a = Value::array();
    for (const auto& x : j) a.push_back(from_json(x, depth + 1));
    return a;
  }
  if (j.is_object()) {
    Value t;
    for (const auto& [k, v] : j.items()) t.set(k, from_json(v, depth + 1));
    return t;
  }
  invalid("null has no place in a manifest");
}

std::string text_of(const ojson& j, const char* key, const std::string& fallback) {
  if (!j.contains(key)) return fallback;
  if (!j[key].is_string()) invalid(std::string(key) + " is text");
  return j[key].get<std::string>();
}

fs::path writing_folder(const fs::path& target) {
  return target.parent_path() / ("." + target.filename().string() + ".writing");
}

namespace {

bool is_time(const std::string& s) {
  constexpr std::string_view shape = "dddd-dd-ddTdd:dd:dd";
  if (s.size() < shape.size() + 1 || s.back() != 'Z') return false;
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  for (std::size_t i = 0; i < shape.size(); ++i)
    if (shape[i] == 'd' ? !digit(s[i]) : s[i] != shape[i]) return false;
  const std::string_view rest = std::string_view(s).substr(shape.size(), s.size() - shape.size() - 1);
  return rest.empty() || (rest.size() > 1 && rest[0] == '.' && std::all_of(rest.begin() + 1, rest.end(), digit));
}

}  // namespace

void make_time(Value& table, const std::string& key) {
  Value* v = table.find(key);
  if (!v || v->is_datetime()) return;
  if (!v->is_string() || !is_time(v->as_string())) invalid(key + " is a time, as 2026-12-09T14:42:09Z");
  *v = Value::datetime(v->as_string());
}

namespace {

void make_times(Value& manifest) {
  make_time(manifest, "created");
  if (Value* section = manifest.find("results"); section && section->is_table())
    if (Value* run = section->find("run"); run && run->is_table()) {
      make_time(*run, "started");
      make_time(*run, "finished");
    }
}

// The manifest a caller gives: every key of the container's and the kind's but those the writer says itself.
Value given_manifest(const ojson& j) {
  if (!j.is_object()) invalid("manifest is an object");
  for (const char* k : {"format", "kind", "version", "kind_version", "state", "part", "edit"})
    if (j.contains(k)) invalid(std::string("manifest.") + k + " is the service's to write");
  if (j.contains("results")) {
    if (!j["results"].is_object()) invalid("manifest.results is an object");
    for (const char* k : {"table", "signal"})
      if (j["results"].contains(k))
        invalid(std::string("manifest.results.") + k + " is declared by write/{id}/results/table");
  }
  Value m = from_json(j);
  make_times(m);
  return m;
}

// Tables are merged key by key and everything else replaced; [[source]] is merged by path, so what the service added
// to an entry stays.
void merge(Value& into, const Value& from) {
  for (std::size_t i = 0; i < from.size(); ++i) {
    const std::string& key = from.keys()[i];
    const Value& v = from.items()[i];
    Value* was = into.find(key);
    if (was && was->is_table() && v.is_table()) merge(*was, v);
    else into.set(key, v);
  }
}

void merge_manifest(Value& into, Value from) {
  Value* sources = into.find("source");
  if (const Value* given = from.find("source"); given && given->is_array() && sources && sources->is_array()) {
    Value now = Value::array();  // those given, in their order, then the others
    std::vector<Value>& had = sources->items();
    for (const auto& s : given->items()) {
      const auto it = std::find_if(had.begin(), had.end(), [&](const Value& x) {  // a file read twice, changed between, is two
        return x.is_table() && s.is_table() && x.string_or("path") == s.string_or("path") &&
               (!x.contains("sha256") || !s.contains("sha256") || x.string_or("sha256") == s.string_or("sha256"));
      });
      if (it == had.end()) {
        now.push_back(s);
        continue;
      }
      merge(*it, s);
      now.push_back(std::move(*it));
      had.erase(it);
    }
    for (auto& left : had) now.push_back(std::move(left));
    *sources = std::move(now);
    from.erase("source");
  }
  merge(into, from);
}

// The tables or the signals a finish gives again (`list`), in the order they are to have and with their last keys: every
// one that was declared, each still what it was (`fixed`), as its rows are written, and those that got no rows
// (`empty`), of a run that stopped before them.
void redeclare(Value& section, const ojson& given, const std::string& list, const std::vector<std::string>& fixed,
               const std::function<bool(const Value&)>& empty) {
  if (!given.is_array()) invalid("manifest.results." + list + " is a list");
  Value& declared = section.get_or_add(list, Value::array());
  Value now = Value::array();
  std::map<std::string, const Value*> before;
  for (const auto& v : declared.items()) before[v.string_or("id")] = &v;
  std::set<std::string> seen;
  std::size_t again = 0;
  for (const auto& entry : given) {
    const std::string id = entry.is_object() ? text_of(entry, "id") : std::string();
    const auto was = before.find(id);
    if (id.empty() || !seen.insert(id).second) invalid("a " + list + " has no id, or is there twice: " + id);
    Value v = from_json(entry);
    if (v.contains("start_date")) make_time(v, "start_date");
    if (was == before.end()) {
      if (v.contains("part") || v.contains("rows") || !empty(v)) invalid(list + " " + id + " was not declared before its rows");
      now.push_back(std::move(v));
      continue;
    }
    ++again;
    for (const auto& key : fixed) {
      const Value *had = was->second->find(key), *has = v.find(key);
      if (has && !(had && *had == *has)) invalid(list + " " + id + ": its " + key + " was declared");
      if (had && !has) v.set(key, *had);
    }
    now.push_back(std::move(v));
  }
  if (again != declared.size()) invalid("manifest.results." + list + " is every " + list + " that was declared, or not given");
  declared = std::move(now);
}

std::optional<std::string> cell_of(const ojson& row, const char* key) {
  if (!row.contains(key) || row[key].is_null()) return std::nullopt;
  if (!row[key].is_string()) invalid(std::string(key) + " is text or null");
  return row[key].get<std::string>();
}

std::optional<double> time_of(const ojson& row, const char* key) {
  if (!row.contains(key) || row[key].is_null()) return std::nullopt;
  if (row[key].is_number()) return row[key].get<double>();
  const std::string s = row[key].is_string() ? row[key].get<std::string>() : std::string();
  if (s != "NaN" && s != "Inf" && s != "-Inf") invalid(std::string(key) + " is a number or null");
  return pbr::parse_double(s);
}

// The rows of a records route: { rows: [object] }, each with no key but the part's columns.
ojson record_rows(const Request& r, const Limits& limits, const std::set<std::string>& columns) {
  ojson body = json_body(r, limits);
  if (!body.contains("rows") || !body["rows"].is_array()) invalid("the body is { rows: [...] }");
  for (const auto& row : body["rows"]) {
    if (!row.is_object()) invalid("a row is an object");
    for (const auto& [k, v] : row.items())
      if (!columns.contains(k)) invalid("a row has no column " + k);
  }
  return std::move(body["rows"]);
}

// ---- the name of a new file (api.md 2.3) ----

// A name as a file's: what the container's path rules refuse becomes -.
std::string file_name(std::string name) {
  for (char& c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || std::string_view("/\\:<>\"|?*").find(c) != std::string_view::npos)
      c = '-';
  while (!name.empty() && (name.front() == '.' || name.front() == ' ')) name.erase(0, 1);
  if (std::size_t n = 150; name.size() > n) {  // room for the date, the number and .writing in one name
    while (n > 0 && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80) --n;
    name.resize(n);
  }
  while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
  return name.empty() ? "results" : name;
}

// `time` (RFC 3339, UTC) as this computer's clock says it: YYYY-MM-DD HH-MM.
std::string local_stamp(const std::string& time) {
  std::tm utc{};
  if (std::sscanf(time.c_str(), "%d-%d-%dT%d:%d:%d", &utc.tm_year, &utc.tm_mon, &utc.tm_mday, &utc.tm_hour, &utc.tm_min,
                  &utc.tm_sec) != 6)
    invalid("created is a time, as 2026-12-09T14:42:09Z");
  utc.tm_year -= 1900;
  utc.tm_mon -= 1;
  const std::time_t at = ::timegm(&utc);
  std::tm local{};
  ::localtime_r(&at, &local);
  char b[32];
  std::strftime(b, sizeof b, "%Y-%m-%d %H-%M", &local);
  return b;
}

bool there(const fs::path& p) {
  struct stat st{};
  return ::lstat(p.c_str(), &st) == 0;
}

// ---- rows ----

class Text : public pbr::Stream {
 public:
  explicit Text(std::string s) : s_(std::move(s)) {}
  std::size_t read(char* out, std::size_t n) override {
    n = std::min(n, s_.size() - at_);
    std::memcpy(out, s_.data() + at_, n);
    at_ += n;
    return n;
  }

 private:
  std::string s_;
  std::size_t at_ = 0;
};

// Each row of a batch in turn, with its number from 1. A batch is gone through twice, as all of its rows are written or
// none: held as values, it would be many times its bytes.
using EachRow = std::function<void(std::uint64_t, const std::vector<pbr::Datum>&)>;

// CSV rows with no header, a cell per column in the table's order.
void csv_rows(const std::string& body, const std::vector<std::string>& ids, const std::vector<std::string>& types,
              const Limits& limits, const EachRow& each) {
  std::string text = pbr::format_row(pbr::Row(ids.begin(), ids.end())) + body;
  if (text.back() != '\n') text += '\n';
  pbr::Rows rows("rows", std::make_unique<Text>(std::move(text)), limits.row_bytes);
  pbr::Row row;
  std::vector<pbr::Datum> values(ids.size());
  for (std::uint64_t n = 1; rows.next(row); ++n) {
    for (std::size_t i = 0; i < ids.size(); ++i) {
      try {
        values[i] = pbr::decode(row[i], types[i]);
      } catch (const pbr::Error& e) {
        invalid("row " + std::to_string(n) + ", column " + ids[i] + ": " + e.what());
      }
    }
    each(n, values);
  }
}

// Columns frames (api.md 1.3), one after another: every column of the table in each.
void frame_rows(const std::string& body, const std::vector<std::string>& ids, const std::vector<std::string>& types,
                const EachRow& each) {
  std::uint64_t number = 0;
  std::vector<pbr::Datum> row(ids.size());
  for (std::size_t at = 0; at < body.size();) {
    const auto end = body.find('\n', at);
    if (end == std::string::npos) invalid("a columns frame starts with a line of JSON");
    ojson head;
    try {
      head = ojson::parse(body.begin() + static_cast<std::ptrdiff_t>(at), body.begin() + static_cast<std::ptrdiff_t>(end));
    } catch (const ojson::exception&) {
      invalid("a columns frame starts with a line of JSON");
    }
    at = end + 1;
    if (!head.is_object() || !head.contains("rows") || !head["rows"].is_number_unsigned() || !head.contains("columns") ||
        !head["columns"].is_array())
      invalid("a columns frame's line is { columns, rows }");
    const std::uint64_t n = head["rows"].get<std::uint64_t>();
    // the line is checked whole, and the bytes it promises counted, before a row is made
    struct Column {
      std::size_t i, width;
      bool missing_some;
      std::size_t values = 0, mask = 0;  // where they start in the body
    };
    std::vector<Column> columns;
    std::set<std::size_t> seen;
    const auto column_at = pbr::places(ids);
    std::size_t row_bytes = 0, masks = 0;  // bytes a row, and columns with a mask
    for (const auto& c : head["columns"]) {
      if (!c.is_object()) invalid("a column of a frame is { id, type }");
      const std::string id = text_of(c, "id"), type = text_of(c, "type");
      const auto it = column_at.find(id);
      if (it == column_at.end()) invalid("the table has no column " + id);
      const std::size_t i = it->second;
      if (!seen.insert(i).second) invalid("column " + id + " is twice in a frame");
      if (type != types[i]) invalid("column " + id + " is " + types[i] + ", not " + type);
      if (type == "text") invalid("column " + id + " is text, which no frame carries: send text/csv");
      columns.push_back({i, type == "bool" ? std::size_t{1} : std::size_t{8}, c.contains("missing") && c["missing"] == true});
      row_bytes += columns.back().width;
      masks += columns.back().missing_some ? 1u : 0u;
    }
    if (seen.size() != ids.size()) invalid("a frame holds every column of the table");
    const std::size_t left = body.size() - at;
    if (n > left / row_bytes || n * row_bytes + masks * ((n + 7) / 8) > left) invalid("a columns frame is cut short");

    const auto rows = static_cast<std::size_t>(n);
    for (Column& c : columns) {
      c.values = std::exchange(at, at + rows * c.width);
      if (c.missing_some) c.mask = std::exchange(at, at + (rows + 7) / 8);
    }
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(body[i]); };
    for (std::size_t r = 0; r < rows; ++r) {
      for (const Column& c : columns) {
        pbr::Datum& d = row[c.i];
        if (c.missing_some && (byte(c.mask + r / 8) >> (r % 8) & 1u)) {
          d = {};
          continue;
        }
        std::uint64_t bits = 0;
        for (std::size_t k = 0; k < c.width; ++k) bits |= std::uint64_t{byte(c.values + r * c.width + k)} << (8 * k);
        const std::string& type = types[c.i];
        if (type == "bool") d = bits != 0;
        else if (type == "i64") d = std::bit_cast<std::int64_t>(bits);
        else d = std::bit_cast<double>(bits);
      }
      each(++number, row);
    }
  }
}

// ---- parts ----

// A part a caller may give as it is: not one the service writes through a route of its own, where its secrets are
// taken out and its marks left.
std::string given_part(const Request& r) {
  const std::string part = required(r, "part");
  if (const auto why = pbr::path_problem(part)) throw ApiError(400, "path", part + ": " + *why);
  if (part == pbr::kManifest) invalid("the manifest is written by the service", part);
  if (part.starts_with("edits/") || part.starts_with("signatures/")) invalid(part + " is written by the service", part);
  if (part.starts_with("tables/")) invalid("a table is written by write/{id}/results/table and rows", part);
  if (part == "events.csv" || part == "parameters.csv" || part == "log.csv")
    invalid(part + " is written by write/{id}/results/" + part.substr(0, part.find('.')), part);
  return part;
}

}  // namespace

Writes::Writes(Bell& bell) : bell_(bell) {}
Writes::~Writes() = default;

std::function<void(const std::string&)> Writes::going(const Root& root, std::string_view why) {
  return [this, root, retired = why == "retention"](const std::string& path) {
    if (retired) bell_.retired(root.dir / fs::path(path));
    if (before_) before_(root, path, false);
  };
}

// ---- starting one ----

Response Writes::start(const Root& root, const ojson& body, const Limits& limits) {
  const std::string kind = text_of(body, "kind");
  if (kind.empty()) invalid("write needs { kind, manifest, path or name }");
  if (kind != "results")
    throw ApiError(422, "version", "write makes results files: a " + kind + " file is written by its app");
  if (body.contains("auto") && !body["auto"].is_boolean()) invalid("auto is true or false");
  Value manifest = given_manifest(body.value("manifest", ojson::object()));
  const Value* origin = manifest.find("origin");
  if (!origin || !origin->is_table() || origin->string_or("app").empty())
    invalid("manifest.origin.app names the app that writes");
  if (body.value("auto", false)) {
    Value& o = *manifest.find("origin");
    if (o.contains("saved") && o.string_or("saved") != "auto") invalid("auto and origin.saved disagree");
    o.set("saved", "auto");
  }
  if (!manifest.contains("created")) manifest.set("created", Value::datetime(pbr::now_utc()));

  std::string path = text_of(body, "path");
  const std::string name = text_of(body, "name");
  if (path.empty() == name.empty()) invalid("write takes a path, or a name");

  // a kept run (api.md 2.3): in its app's spool, or in its group's folder there, which holds as many as the app says
  const bool kept = root.kept();
  std::size_t keep = 0;
  std::string group;
  if (kept) {
    const ojson n = body.value("keep", ojson());
    if (!n.is_number_unsigned() || n.get<std::uint64_t>() < 1 || n.get<std::uint64_t>() > 1000)
      invalid("a kept run says how many its app keeps, as keep: 1 to 1000");
    keep = n.get<std::size_t>();
    if (body.contains("dir") || path.find('/') != std::string::npos)
      invalid("the kept runs of an app are in one folder: a run has a name, not a path");
    if (body.contains("group")) group = group_folder(text_of(body, "group"));
    if (!path.empty()) path = group + path;
    retain_runs(root.dir, group, keep, {}, [this](const fs::path& folder) { return writing(folder); }, going(root));
  } else if (body.contains("keep") || body.contains("group")) {
    invalid("keep and group are for kept runs (spool)");
  }

  std::unique_lock lock(mutex_);  // one name is taken at a time
  if (!name.empty())
    path = free_path(root, kept ? group.substr(0, group.find('/')) : text_of(body, "dir", "runs"), name, manifest.at("created").as_string());
  if (!path.ends_with(".pbr")) throw ApiError(400, "path", path + ": a results file ends .pbr");
  (void)resolve(root, path, limits.path_bytes, false);  // beneath the root, through no link, no hidden name
  if (under(path, root.readonly_paths)) throw ApiError(403, "refused", path + " is in a read-only path");

  auto write = std::make_shared<Write>();
  write->root = root.dir;
  write->lease = root.lease;
  write->path = path;
  write->keep = keep;
  write->group = group;
  const fs::path target = root.dir / fs::path(path);
  write->folder = writing_folder(target);
  if (fs::is_directory(target)) throw ApiError(409, "conflict", path + " is a folder: it is not written over");
  check_may_change(root, path);
  if (!root.lease.empty() && std::count_if(writes_.begin(), writes_.end(), [&](const auto& w) { return w.second->lease == root.lease; }) >= kOfALease)
    throw ApiError(413, "limit", "a session writes " + std::to_string(kOfALease) + " files at once: finish one first");
  for (const auto& [id, other] : writes_)
    if (other->folder == write->folder) throw ApiError(409, "conflict", path + " is being written");
  if (there(write->folder))
    throw ApiError(409, "conflict", path + ": a write that stopped left it: open it, or remove it first");
  write->w = writing_to(path, [&] { return std::make_unique<pbr::ResultsWriter>(target, std::move(manifest)); });
  write->fed = AwakeClock::now();

  std::random_device entropy;
  char id[18];
  std::snprintf(id, sizeof id, "w%08x%08x", static_cast<unsigned>(entropy()), static_cast<unsigned>(entropy()));
  writes_[id] = std::move(write);
  lock.unlock();
  if (before_) before_(root, path, true);
  return json_answer({{"id", id}, {"path", path}, {"root", root.id}});
}

std::string Writes::free_path(const Root& root, const std::string& dir, const std::string& name,
                              const std::string& created, const std::string& extension) const {
  const std::string stem = (dir.empty() ? std::string() : dir + "/") + file_name(name) + " " + local_stamp(created);
  for (int n = 1;; ++n) {
    std::string path = stem + (n > 1 ? " (" + std::to_string(n) + ")" : "") + extension;
    const fs::path at = root.dir / fs::path(path);
    if (!there(at) && !there(writing_folder(at)) && !reserved_.contains(at)) return path;
  }
}

std::string Writes::reserve(const Root& root, const std::string& dir, const std::string& name,
                            const std::string& created, const std::string& extension) {
  std::lock_guard lock(mutex_);
  std::string path = free_path(root, dir, name, created, extension);
  reserved_.insert(root.dir / fs::path(path));
  return path;
}

void Writes::release(const Root& root, const std::string& path) {
  std::lock_guard lock(mutex_);
  reserved_.erase(root.dir / fs::path(path));
}

// ---- feeding it ----

std::shared_ptr<Writes::Write> Writes::find(const std::string& id, const Root& root) {
  std::lock_guard lock(mutex_);
  const auto it = writes_.find(id);
  // a write is its root's, and its lease's: another folder's caller does not reach it
  if (it == writes_.end() || it->second->root != root.dir || it->second->lease != root.lease) missing("no write " + id);
  it->second->fed = AwakeClock::now();
  return it->second;
}

void Writes::drop(const std::string& id) {
  std::lock_guard lock(mutex_);
  writes_.erase(id);
}

bool Writes::writing(const fs::path& folder) const {
  std::lock_guard lock(mutex_);
  return std::any_of(writes_.begin(), writes_.end(), [&](const auto& w) { return w.second->folder == folder; });
}

std::size_t Writes::unfinished() const {
  std::lock_guard lock(mutex_);
  return writes_.size();
}

void Writes::leave(const std::string& lease) {
  std::vector<std::shared_ptr<Write>> left;
  {
    std::lock_guard lock(mutex_);
    std::erase_if(writes_, [&](const auto& w) {
      if (w.second->lease != lease) return false;
      left.push_back(w.second);
      return true;
    });
  }
  for (const auto& write : left) {  // one being fed is let go when that request ends
    const std::lock_guard busy(write->mutex);
    write->w.reset();  // its folder stays
  }
}

void Writes::expire(Time now) {
  std::lock_guard lock(mutex_);
  for (auto it = writes_.begin(); it != writes_.end();) {
    const std::shared_ptr<Write> write = it->second;  // outlives the lock on its mutex
    const std::unique_lock busy(write->mutex, std::try_to_lock);
    if (busy && write->lease.empty() && now - write->fed >= kIdle) {  // a lease's lasts until its lease ends
      write->w.reset();  // its folder stays
      it = writes_.erase(it);
    } else {
      ++it;
    }
  }
}

// The kept run `path`, those of a `group`, or all: an app's own, and the service asks nobody whether they are held.
Response Writes::remove(const Root& root, const Request& r, const Limits& limits) {
  if (!root.kept()) invalid("runs are an app's kept runs: root is spool:<app>");
  const std::string path = query(r, "path");
  const bool of_group = r.query.contains("group");
  if (!path.empty() && of_group) invalid("runs takes a path, or a group");
  const std::string group = of_group ? group_folder(query(r, "group")) : std::string();
  std::vector<std::string> paths = {path};
  if (path.empty()) paths = pbr_files(root, group, !of_group);

  ojson removed = ojson::array();
  const auto gone = going(root, "user");
  for (const std::string& run : paths) {
    if (!run.ends_with(".pbr")) throw ApiError(400, "path", run + ": a kept run ends .pbr");
    const fs::path at = resolve(root, run, limits.path_bytes, !path.empty());  // the folder a stopped one left, too
    const std::shared_ptr<std::mutex> one = lock_of(root.dir / fs::path(run));
    const std::lock_guard lock(*one);
    if (writing(writing_folder(root.dir / fs::path(run)))) {
      if (!path.empty()) throw ApiError(409, "conflict", run + " is being written");
      continue;
    }
    gone(run);
    if (pbr::Beneath::to_write(at).remove()) removed.push_back(run);
  }
  std::error_code ec;  // a group's folder goes with its last run
  for (const std::string& run : paths)
    if (const auto slash = run.find('/'); slash != std::string::npos) fs::remove(root.dir / fs::path(run.substr(0, slash)), ec);
  return json_answer({{"removed", std::move(removed)}});
}

Response Writes::feed(const Root& root, const Request& r, const Limits& limits) {
  const std::string rest = r.route.substr(std::string_view("write/").size());
  const auto slash = rest.find('/');
  const std::string id = rest.substr(0, slash);
  const std::string what = slash == std::string::npos ? std::string() : rest.substr(slash + 1);
  const std::shared_ptr<Write> write = find(id, root);
  const std::lock_guard lock(write->mutex);
  if (!write->w) missing("no write " + id);
  if (under(write->path, root.readonly_paths)) throw ApiError(403, "refused", write->path + " is in a read-only path");
  return writing_to(write->path, [&] { return feed(root, r, limits, id, what, write); });
}

Response Writes::feed(const Root& root, const Request& r, const Limits& limits, const std::string& id, const std::string& what,
                      const std::shared_ptr<Write>& write) {
  pbr::ResultsWriter& w = *write->w;
  if (r.method == "DELETE" && what.empty()) {
    w.abort();
    write->w.reset();
    drop(id);
    return json_answer(ojson::object());
  }

  if (r.method == "PUT" && what == "part") {
    const std::string part = given_part(r);
    const std::string type = query(r, "type", pbr::media_type(part));
    // a copy of a source is checked for keys, whether or not its caller says that it is one
    const std::string role = query(r, "role", part.starts_with("sources/") ? "source" : "");
    if (!pbr::is_text(type) || !pbr::is_utf8(r.body)) invalid("a results file holds no binary part", part);
    if (role == "table" || role == "events" || role == "parameters" || role == "log")
      invalid("a part of role " + role + " is written by its results route", part);
    w.add(part, r.body, type, role);
    return json_answer({{"part", part}});
  }
  if (r.method != "POST") missing("no route " + r.method + " " + r.route);
  if (what.empty()) return json_answer({{"path", write->path}});  // its writer is still there

  if (what == "append") {
    const std::string part = given_part(r);
    if (part.starts_with("sources/")) invalid("a source is copied whole, by write/{id}/source or part", part);
    w.append(part, r.body);
    return json_answer({{"part", part}});
  }

  if (what == "source") {
    // by its own path with its bytes, or one of the root by its path there; a kept run's are not in the spool
    const bool sent = root.kept() || r.query.contains("path");
    const std::string from = required(r, sent ? "path" : "from");
    if (sent) {
      if (const std::string copied = query(r, "copied"); !copied.empty() && !copied.starts_with("sources/"))
        invalid("a source is copied below sources/", copied);
      w.source(from, r.body, query(r, "copied"), query(r, "role"));
    } else {
      const fs::path at = resolve(root, from, limits.path_bytes);
      if (!fs::is_regular_file(at)) throw ApiError(400, "path", from + ": not a file");
      w.source_file(from, at, query(r, "role"));
    }
    ojson out = {{"path", from}, {"copied", nullptr}};
    for (const auto& s : w.manifest().at("source").items())
      if (s.string_or("path") == from) {
        out["sha256"] = s.string_or("sha256");
        out["bytes"] = s.at("bytes").as_int();
        if (s.contains("copied")) out["copied"] = s.string_or("copied");
      }
    return json_answer(out);
  }

  if (what == "results/table") {
    // a table's signals as JSON are what a manifest may hold, and longer than as TOML
    const ojson body = json_body(r, limits, 2 * limits.manifest_bytes);
    if (!body.contains("table") || !body["table"].is_object() || !body.contains("signals") || !body["signals"].is_array())
      invalid("results/table takes { table, signals }");
    const ojson& given = body["table"];
    const std::string table = text_of(given, "id");
    if (table.empty() || table.find('/') != std::string::npos || pbr::path_problem("tables/" + table + ".csv"))
      invalid("a table's id names its part: " + table);
    if (write->tables.contains(table)) invalid("table " + table + " is already declared");
    const std::string kind = text_of(given, "kind", "variable");
    if (kind != "variable" && kind != "fixed" && kind != "changes") invalid("a table is variable, fixed or changes");
    if (given.contains("part") || given.contains("rows")) invalid("a table's part and rows are the service's to write");
    if (given.contains("dt") && !given["dt"].is_number()) invalid("dt is a number");

    std::set<std::string> taken = {"t"};
    for (const auto& s : w.manifest().at("results").at("signal").items()) taken.insert(s.string_or("id"));
    std::vector<Value> signals;
    Write::Table t;
    t.ids = {"t"};
    t.types = {"f64"};
    for (const auto& entry : body["signals"]) {
      if (!entry.is_object()) invalid("a signal is an object");
      const std::string name = text_of(entry, "id");
      if (name.empty() || name.find_first_of("[]") != std::string::npos) invalid("a signal needs an id with no [ or ]");
      if (!taken.insert(name).second) invalid("signal " + name + " is there twice, or is t");
      if (text_of(entry, "table", table) != table) invalid("signal " + name + " is of another table");
      const std::string type = text_of(entry, "type", "f64");
      if (type != "f64" && type != "i64" && type != "bool" && type != "text")
        invalid("signal " + name + ": a type is f64, i64, bool or text");
      std::uint64_t elements = 1;
      if (entry.contains("shape")) {
        if (!entry["shape"].is_array()) invalid("shape is a list of counts");
        for (const auto& d : entry["shape"]) {
          if (!d.is_number_unsigned() || d.get<std::uint64_t>() == 0 || d.get<std::uint64_t>() > limits.entries)
            invalid("shape is a list of counts");
          elements *= d.get<std::uint64_t>();
          if (elements > limits.entries) throw ApiError(413, "limit", "signal " + name + " has too many elements");
        }
      }
      Value s = from_json(entry);
      s.set("table", table);
      if (s.contains("start_date")) make_time(s, "start_date");
      for (auto& e : pbr::element_ids(s)) {
        t.ids.push_back(std::move(e));
        t.types.push_back(type);
      }
      if (t.ids.size() > limits.entries) throw ApiError(413, "limit", "table " + table + " has too many columns");
      signals.push_back(std::move(s));
    }
    if (body.contains("columns")) {  // the order they have in the table, when it is not the signals'
      const ojson& order = body["columns"];
      Write::Table asked;
      std::map<std::string, std::size_t> at_id;  // a table may have 100 000 columns: not searched one by one
      for (std::size_t i = 0; i < t.ids.size(); ++i) at_id.emplace(t.ids[i], i);
      for (const auto& c : order.is_array() ? order : ojson::array())
        if (const auto at = at_id.find(c.is_string() ? c.get<std::string>() : std::string()); at != at_id.end()) {
          asked.ids.push_back(at->first);
          asked.types.push_back(t.types[at->second]);
        }
      const std::set<std::string> once(asked.ids.begin(), asked.ids.end());
      if (!order.is_array() || order.size() != t.ids.size() || once.size() != t.ids.size() || asked.ids[0] != "t")
        invalid("columns are t, then each column of the signals once");
      t = std::move(asked);
    }
    Value declared = from_json(given);
    declared.set("kind", kind);
    if (body.contains("manifest")) merge_manifest(w.manifest(), given_manifest(body["manifest"]));
    Value& results = *w.manifest().find("results");  // looked for again: a key before it may have come
    results.find("table")->push_back(std::move(declared));
    for (auto& s : signals) results.find("signal")->push_back(std::move(s));
    pbr::make_doubles(w.manifest());
    t.rows = &w.open_table(table, t.ids);
    const ojson columns = t.ids;
    write->tables[table] = std::move(t);
    return json_answer({{"table", table}, {"columns", columns}});
  }

  if (what == "results/rows") {
    const std::string table = required(r, "table");
    const auto it = write->tables.find(table);
    if (it == write->tables.end()) missing("no table " + table);
    Write::Table& t = it->second;
    const auto header = r.headers.find("content-type");
    const std::string type = header == r.headers.end() ? std::string() : header->second;
    const auto rows = [&](const EachRow& each) {
      if (type.starts_with("text/csv")) csv_rows(r.body, t.ids, t.types, limits, each);
      else if (type.starts_with("application/vnd.paperboat.columns")) frame_rows(r.body, t.ids, t.types, each);
      else invalid("rows are text/csv or application/vnd.paperboat.columns");
    };
    // all of them or none
    rows([](std::uint64_t n, const auto& row) {
      if (std::holds_alternative<std::monostate>(row[0])) invalid("row " + std::to_string(n) + ": t is missing");
    });
    rows([&](std::uint64_t, const auto& row) { t.rows->append(row); });
    t.rows->flush();
    return json_answer({{"table", table}, {"rows", t.rows->rows()}});
  }

  if (what == "results/events") {
    std::vector<pbr::Event> events;
    for (const auto& row : record_rows(r, limits, {"t", "kind", "name", "value", "note", "signal"}))
      events.push_back({time_of(row, "t"), cell_of(row, "kind"), cell_of(row, "name"), cell_of(row, "value"),
                        cell_of(row, "note"), cell_of(row, "signal")});
    w.events(events);
    return json_answer(ojson::object());
  }

  if (what == "results/parameters") {
    std::vector<pbr::Parameter> parameters;
    for (const auto& row :
         record_rows(r, limits, {"kind", "name", "value", "type", "unit", "path", "description"})) {
      const auto type = cell_of(row, "type");
      if (type && *type != "f64" && *type != "i64" && *type != "bool" && *type != "text")
        invalid("a type is f64, i64, bool or text");
      pbr::Datum value;
      if (row.contains("value") && !row["value"].is_null()) {
        const ojson& v = row["value"];
        // the service spells every number: a number's text is read as its type, then spelt again
        if (v.is_string() && type && *type != "text") value = pbr::decode(v.get<std::string>(), *type);
        else if (v.is_string()) value = v.get<std::string>();
        else if (v.is_boolean()) value = v.get<bool>();
        else if (v.is_number_integer()) value = v.get<std::int64_t>();
        else if (v.is_number_float()) value = v.get<double>();
        else invalid("a parameter's value is text, a number or true or false");
      }
      parameters.push_back({cell_of(row, "kind"), cell_of(row, "name"), value, type, cell_of(row, "unit"),
                            cell_of(row, "path"), cell_of(row, "description")});
    }
    w.parameters(parameters);
    return json_answer(ojson::object());
  }

  if (what == "results/log") {
    std::vector<pbr::LogLine> lines;
    for (const auto& row : record_rows(r, limits, {"wall", "t", "level", "source", "text"}))
      lines.push_back({cell_of(row, "wall"), time_of(row, "t"), cell_of(row, "level"), cell_of(row, "source"),
                       cell_of(row, "text")});
    w.log(lines);
    return json_answer(ojson::object());
  }

  if (what == "finish") {
    ojson body = json_body(r, limits);
    if (body.contains("manifest")) {
      ojson& given = body["manifest"];
      if (given.is_object() && given.contains("results") && given["results"].is_object()) {
        ojson& results = given["results"];
        Value& section = *w.manifest().find("results");
        if (results.contains("table"))
          redeclare(section, results["table"], "table", {"kind", "part"}, [](const Value&) { return true; });
        if (results.contains("signal"))
          redeclare(section, results["signal"], "signal", {"table", "type", "shape"}, [&](const Value& s) {
            const auto t = write->tables.find(s.string_or("table"));
            const std::string signal = s.string_or("id");
            return t == write->tables.end() || std::none_of(t->second.ids.begin(), t->second.ids.end(), [&](const std::string& column) {
                     return column == signal || column.starts_with(signal + "[");
                   });
          });
        results.erase("table"), results.erase("signal");
      }
      merge_manifest(w.manifest(), given_manifest(given));
    }
    pbr::make_doubles(w.manifest());
    try {
      w.close(root.kept() ? pbr::Form::folder : pbr::Form::zip);  // a kept run is there at once, however large
    } catch (...) {
      write->w.reset();  // its folder stays, stopped, with everything it was fed
      drop(id);
      throw;
    }
    write->w.reset();
    drop(id);
    // the file is there: what goes now to keep the number is not this request's to fail for
    try {
      if (write->keep)
        retain_runs(root.dir, write->group, write->keep, write->path, [this](const fs::path& folder) { return writing(folder); }, going(root));
      else
        retain_auto(root, write->path, limits, going(root));
    } catch (const std::exception&) {
    }
    return json_answer(head_json(open_file(root, write->path, limits)));
  }

  missing("no route " + r.method + " " + r.route);
}

}  // namespace paperboat::pbrd
