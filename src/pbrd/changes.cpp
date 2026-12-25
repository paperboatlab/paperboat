// The pbr service's routes that change a saved file (docs/pbr/api.md 2.4, results.md "Edits").
#include "changes.hpp"

#include "shared.hpp"
#include "writes.hpp"

#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <cerrno>
#include <limits>
#include <map>

#include <unistd.h>

#include "../pbr/internal.hpp"  // now_utc

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using pbr::Value;

// A body or an op with a key it does not take is refused: a mistyped one would otherwise change nothing, silently.
void only(const ojson& body, std::initializer_list<std::string_view> keys, const std::string& what) {
  for (const auto& [k, v] : body.items())
    if (std::find(keys.begin(), keys.end(), k) == keys.end()) invalid(what + " takes no " + k);
}

const ojson& list_of(const ojson& j, const char* key) {
  if (!j.contains(key) || !j[key].is_array()) invalid(std::string(key) + " is a list");
  return j[key];
}

namespace {

// ---- what a caller sends ----

// Who asks and what they say of it; the service says who writes, when and for whom.
pbr::Change change_of(const ojson& body, const Stamp& stamp, const std::string& version) {
  pbr::Change c;
  c.app = text_of(body, "app");
  if (c.app.empty()) invalid("a change names the app that asks for it, as app");
  c.app_version = text_of(body, "app_version");
  c.note = text_of(body, "note");
  c.via = "paperboatd " + version;
  c.by = stamp.by;
  c.at = stamp.at;
  return c;
}

// A cell's value. A double that is not finite is a string in JSON (api.md 1.3).
pbr::Datum datum(const ojson& v, const std::string& type) {
  if (v.is_null()) return {};
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_unsigned() && v.get<std::uint64_t>() > std::uint64_t{std::numeric_limits<std::int64_t>::max()})
    invalid("a number past what a cell holds: " + v.dump());
  if (v.is_number_integer()) return v.get<std::int64_t>();
  if (v.is_number_float()) return v.get<double>();
  if (!v.is_string()) invalid("a value is a number, text, true, false or null");
  const std::string s = v.get<std::string>();
  if (type == "f64" && (s == "NaN" || s == "Inf" || s == "-Inf")) return pbr::parse_double(s);
  return s;
}

pbr::RowSelection selection(const ojson& op) {
  pbr::RowSelection at;
  if (op.contains("rows"))
    for (const auto& i : list_of(op, "rows")) {
      if (!i.is_number_unsigned()) invalid("rows are numbers from 0");
      at.rows.push_back(i.get<std::size_t>());
    }
  if (op.contains("from") || op.contains("to")) {
    if (!op.contains("from") || !op.contains("to") || !op["from"].is_number() || !op["to"].is_number())
      invalid("a time range is from and to, both numbers");
    at.range = std::pair{op["from"].get<double>(), op["to"].get<double>()};
  }
  return at;
}

// A column's type, so its values are read as it: empty when there is none, which the library then says.
std::string column_type(const pbr::Results& res, const std::string& table, const std::string& column) {
  for (const auto* s : res.signals)
    if (s->string_or("table") == table)
      for (const auto& e : pbr::element_ids(*s))
        if (e == column) return pbr::signal_type(*s);
  return {};
}

pbr::ResultsOp op_of(const ojson& op, const pbr::Results& res) {
  if (!op.is_object()) invalid("an op is an object");
  const std::string what = text_of(op, "op");
  if (what == "set") {
    only(op, {"op", "table", "column", "rows", "from", "to", "values", "value"}, what);
    pbr::SetCells set;
    set.table = text_of(op, "table");
    set.column = text_of(op, "column");
    set.at = selection(op);
    const std::string type = column_type(res, set.table, set.column);
    if (op.contains("values"))
      for (const auto& v : list_of(op, "values")) set.values.push_back(datum(v, type));
    if (op.contains("value")) set.value = datum(op["value"], type);
    return set;
  }
  if (what == "clear") {
    only(op, {"op", "table", "column", "rows", "from", "to"}, what);
    pbr::ClearCells clear;
    clear.table = text_of(op, "table");
    clear.column = text_of(op, "column");
    clear.at = selection(op);
    return clear;
  }
  if (what == "delete_rows") {
    only(op, {"op", "table", "rows", "from", "to"}, what);
    pbr::DeleteRows rows;
    rows.table = text_of(op, "table");
    rows.at = selection(op);
    return rows;
  }
  if (what == "add_signal") {
    only(op, {"op", "table", "signal", "values"}, what);
    if (!op.contains("signal") || !op["signal"].is_object()) invalid("add_signal takes the signal's entry");
    pbr::AddSignal add;
    add.table = text_of(op, "table");
    add.signal = from_json(op["signal"]);
    if (add.signal.contains("start_date")) make_time(add.signal, "start_date");
    const std::string type = text_of(op["signal"], "type", "f64");
    for (const auto& row : list_of(op, "values")) {
      std::vector<pbr::Datum> elements;
      if (row.is_array())
        for (const auto& v : row) elements.push_back(datum(v, type));
      else
        elements.push_back(datum(row, type));
      add.values.push_back(std::move(elements));
    }
    return add;
  }
  if (what == "remove_signal") {
    only(op, {"op", "signal"}, what);
    return pbr::RemoveSignal{text_of(op, "signal")};
  }
  if (what == "set_signal") {
    only(op, {"op", "signal", "name", "unit", "display_unit", "description"}, what);
    pbr::SetSignal set;
    set.signal = text_of(op, "signal");
    if (op.contains("name")) set.name = text_of(op, "name");
    if (op.contains("unit")) set.unit = text_of(op, "unit");
    if (op.contains("display_unit")) set.display_unit = text_of(op, "display_unit");
    if (op.contains("description")) set.description = text_of(op, "description");
    return set;
  }
  if (what == "set_parameter") {
    only(op, {"op", "name", "value"}, what);
    if (!op.contains("value")) invalid("set_parameter takes a value, or null");
    pbr::SetParameter set;
    set.name = text_of(op, "name");
    std::string type;
    for (const auto& p : res.parameters())
      if (p.name == set.name) type = p.type.value_or("");
    set.value = datum(op["value"], type);
    return set;
  }
  if (what == "put_part") {
    only(op, {"op", "path", "type", "role", "text"}, what);
    return pbr::PutPart{text_of(op, "path"), text_of(op, "type"), text_of(op, "role"), text_of(op, "text")};
  }
  if (what == "remove_part") {
    only(op, {"op", "path"}, what);
    return pbr::RemovePart{text_of(op, "path")};
  }
  invalid("there is no op \"" + what + "\"");
}

// ---- the file ----

// After a change: its mark's number and the mark, and the file's new ETag.
Response changed(const Root& root, const std::string& path, const Limits& limits, int n) {
  const File f = open_file(root, path, limits);
  ojson mark = nullptr;
  for (const auto& m : pbr::marks(f.c->manifest))
    if (m.n == n && m.entry) mark = value_json(*m.entry);
  Response out = json_answer({{"edit", n}, {"mark", mark}});
  add_etag(out, f);
  return out;
}

}  // namespace

bool is_there(const fs::path& p) {
  std::error_code ec;
  return fs::exists(fs::symlink_status(p, ec));
}

void check_match(const Request& r, const File& f) {
  const auto given = r.headers.find("if-match");
  if (given == r.headers.end()) return;
  const std::string now = etag(*f.c);
  if (given->second != "\"" + now + "\"" && given->second != now)
    throw ApiError(412, "hash", f.path + " changed since it was read");
}

void check_not_written(const Root& root, const std::string& path, const Writes& writes) {
  if (writes.writing(writing_folder(root.dir / fs::path(path))))
    throw ApiError(409, "conflict", path + " is being written");
}

void check_may_change(const Root& root, const std::string& path) {
  const fs::path file = root.dir / fs::path(path);  // a change goes in by a rename, which asks only the folder
  if (is_there(file) && ::access(file.c_str(), W_OK) != 0 && errno == EACCES)
    throw ApiError(403, "refused", path + " is read-only");
}

void not_written(const std::string& path, const std::error_code& why) {
  if (why == std::errc::permission_denied || why == std::errc::operation_not_permitted || why == std::errc::read_only_file_system)
    throw ApiError(403, "refused", path + ": this folder is read-only");
  if (why == std::errc::no_space_on_device || why.value() == EDQUOT) throw ApiError(500, "io", path + ": the disk is full");
  throw ApiError(500, "io", path + ": " + why.message());
}

File results_file(const Root& root, const std::string& path, const Limits& limits) {
  File f = open_file(root, path, limits);
  if (f.c->opens != pbr::Opens::kind || f.c->kind != "results") not_kind(*f.c);
  return f;
}

void add_etag(Response& out, const File& f) { out.headers.emplace_back("ETag", "\"" + etag(*f.c) + "\""); }

std::shared_ptr<std::mutex> lock_of(const fs::path& file) {
  static std::mutex guard;
  static std::map<fs::path, std::weak_ptr<std::mutex>> files;
  const std::lock_guard lock(guard);
  std::erase_if(files, [](const auto& e) { return e.second.expired(); });
  std::weak_ptr<std::mutex>& slot = files[file];
  std::shared_ptr<std::mutex> one = slot.lock();
  if (!one) slot = one = std::make_shared<std::mutex>();
  return one;
}

Response Changes::handle(const Root& root, const Request& r, const Limits& limits, const Stamp& stamp,
                         const std::string& version, Writes& writes, const Spools& spools) {
  if (r.route == "subset") return subset(root, r, limits, stamp, version, writes, spools);
  const std::string path = required(r, "path");
  const ojson body = json_body(r, limits);
  if (r.route == "file")
    only(body, {"app", "app_version", "title", "description", "views", "extensions", "note"}, "PATCH file");
  else if (r.route == "edit")
    only(body, {"app", "app_version", "note", "summary", "ops"}, "edit");
  else
    only(body, {"app", "app_version", "note"}, "undo");
  const pbr::Change change = change_of(body, stamp, version);

  const std::shared_ptr<std::mutex> one = lock_of(root.dir / fs::path(path));
  const std::lock_guard held(*one);
  const File f = results_file(root, path, limits);
  check_not_written(root, path, writes);
  if (f.c->stopped) throw ApiError(409, "conflict", path + ": a write that stopped left it, which is not changed");
  check_match(r, f);
  check_may_change(root, path);
  if (before_) before_(root, path, false);
  const pbr::Form form = f.c->form == "folder" ? pbr::Form::folder : pbr::Form::zip;

  if (r.route == "file") {
    pbr::ResultsPatch patch;
    if (body.contains("title")) patch.title = text_of(body, "title");
    if (body.contains("description")) patch.description = text_of(body, "description");
    if (body.contains("views")) {
      std::vector<Value> views;
      for (const auto& v : list_of(body, "views")) {
        if (!v.is_object()) invalid("a view is an object");
        views.push_back(from_json(v));
      }
      patch.views = std::move(views);
    }
    if (body.contains("extensions")) {
      if (!body["extensions"].is_object()) invalid("extensions is an object, a table for each app");
      for (const auto& [app, table] : body["extensions"].items()) {
        if (!table.is_object()) invalid("extensions." + app + " is an object");
        patch.extensions[app] = from_json(table);
      }
    }
    return changed(root, path, limits, writing_to(path, [&] { return pbr::patch_results(f.at, f.at, patch, change, form); }));
  }

  if (r.route == "edit") {
    pbr::ResultsEdit edit;
    edit.summary = text_of(body, "summary");
    const pbr::Results res = pbr::Results::open(f.at);
    for (const auto& op : list_of(body, "ops")) edit.ops.push_back(op_of(op, res));
    return changed(root, path, limits, writing_to(path, [&] { return pbr::edit_results(f.at, f.at, edit, change, form); }));
  }

  int mark = 0;
  if (const std::string n = query(r, "edit"); !n.empty()) {
    for (const auto& m : pbr::marks(f.c->manifest))
      if (std::to_string(m.n) == n) mark = m.n;
    if (mark == 0) missing("no edit " + n + " in " + path);
  }
  return changed(root, path, limits, writing_to(path, [&] { return pbr::undo_results(f.at, f.at, mark, change, form); }));
}

Response Changes::subset(const Root& root, const Request& r, const Limits& limits, const Stamp& stamp,
                         const std::string& version, Writes& writes, const Spools& spools) {
  const ojson body = json_body(r, limits);
  only(body, {"app", "app_version", "note", "source", "to", "signals", "range", "parameters", "drop_parameters", "saved"}, "subset");
  pbr::ResultsSubset subset;
  subset.change = change_of(body, stamp, version);
  if (subset.change.at.empty()) subset.change.at = pbr::now_utc();  // the file's time and its name's are one

  // the source is a file of this root, or one of an app's kept runs
  if (!body.contains("source") || !body["source"].is_object()) invalid("subset takes source: { path } or { spool, run }");
  const ojson& source_of = body["source"];
  std::optional<Root> spool;
  if (source_of.contains("spool")) {
    only(source_of, {"spool", "run"}, "source");
    spool = spools(text_of(source_of, "spool"));
    if (!spool) invalid("spool is an app's name");
  } else {
    only(source_of, {"path"}, "source");
  }
  const std::string from = text_of(source_of, spool ? "run" : "path");
  const Root& in = spool ? *spool : root;
  subset.from = from;
  if (!body.contains("to") || !body["to"].is_object()) invalid("subset takes to: { path } or { name, dir }");
  only(body["to"], {"path", "name", "dir", "over"}, "to");
  std::string to = text_of(body["to"], "path");
  const std::string name = text_of(body["to"], "name");
  if (to.empty() == name.empty()) invalid("to is a path, or a name");
  if (const ojson over = body["to"].value("over", ojson(true)); over.is_boolean()) subset.over = over.get<bool>();
  else invalid("over is true or false");

  if (body.contains("range")) {
    const ojson& range = body["range"];
    if (!range.is_array() || range.size() != 2 || !range[0].is_number() || !range[1].is_number() ||
        !(range[0].get<double>() <= range[1].get<double>()))
      invalid("range is [from, to], the first not after the second");
    subset.range = std::pair{range[0].get<double>(), range[1].get<double>()};
  }
  if (body.contains("parameters")) {
    if (!body["parameters"].is_boolean()) invalid("parameters is true or false");
    subset.parameters = body["parameters"].get<bool>();
  }
  if (body.contains("drop_parameters"))
    for (const auto& kind : list_of(body, "drop_parameters")) {
      if (!kind.is_string()) invalid("drop_parameters is a list of parameters' kinds");
      subset.drop_parameters.insert(kind.get<std::string>());
    }
  subset.saved = text_of(body, "saved");
  if (!subset.saved.empty() && subset.saved != "user" && subset.saved != "auto") invalid("saved is user or auto");

  NameHeld held_name(writes, root);
  if (!name.empty()) to = held_name.take(text_of(body["to"], "dir", "runs"), name, subset.change.at);
  if (!to.ends_with(".pbr")) throw ApiError(400, "path", to + ": a results file ends .pbr");
  (void)resolve(root, to, limits.path_bytes, false);
  if (under(to, root.readonly_paths)) throw ApiError(403, "refused", to + " is in a read-only path");
  const fs::path target = root.dir / fs::path(to);
  (void)resolve(in, from, limits.path_bytes);  // a path by the rules, so two that differ are two locks
  // Nor the same file by another spelling: a volume that ignores case (macOS) has many.
  std::error_code ec;
  const fs::path read = in.dir / fs::path(from);
  if (read == target || fs::equivalent(read, target, ec)) invalid("a subset is a new file: to is not its source");

  const std::shared_ptr<std::mutex> one = lock_of(read), other = lock_of(target);
  const std::scoped_lock held(*one, *other);
  const File source = results_file(in, from, limits);
  if (body.contains("signals")) {
    const pbr::Results res = pbr::Results::open(source.at);
    std::vector<std::string> signals;
    for (const auto& s : list_of(body, "signals")) {
      if (!s.is_string()) invalid("signals are ids");
      signals.push_back(s.get<std::string>());
      if (!res.signal(signals.back())) missing("no signal " + signals.back() + " in " + from);
    }
    subset.signals = std::move(signals);
  }
  check_not_written(root, to, writes);
  if (is_there(writing_folder(target))) throw ApiError(409, "conflict", to + ": a write that stopped left it");
  if (fs::is_directory(target)) throw ApiError(409, "conflict", to + " is a folder: it is not written over");
  if (r.headers.contains("if-match")) {
    if (!is_there(target)) throw ApiError(412, "hash", to + " is not there");
    check_match(r, open_file(root, to, limits));
  }
  check_may_change(root, to);
  if (!subset.over && is_there(target)) throw ApiError(409, "exists", to + " is there already");
  if (before_) before_(root, to, false);
  try {
    writing_to(to, [&] { pbr::subset_results(source.at, target, subset); });
  } catch (const pbr::Exists&) {  // it came since
    throw ApiError(409, "exists", to + " is there already");
  }

  const File made = open_file(root, to, limits);
  Response out = json_answer(head_json(made));
  add_etag(out, made);
  return out;
}

}  // namespace paperboat::pbrd
