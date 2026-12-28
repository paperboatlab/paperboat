// The results kind (results.md): reading its tables, events, parameters and log, and writing them.
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>

#include "internal.hpp"

namespace paperboat::pbr {

namespace {

const std::set<std::string> kTableKinds = {"variable", "fixed", "changes"};
const std::set<std::string> kTypes = {"f64", "i64", "bool", "text"};
const std::vector<std::string> kEventsHeader = {"t", "kind", "name", "value", "note"};
const std::vector<std::string> kParametersHeader = {"kind", "name", "value", "type", "unit", "path", "description"};
const std::vector<std::string> kLogHeader = {"wall", "t", "level", "source", "text"};
constexpr std::size_t kLogFirst = 10'000, kLogLast = 1'000;  // the log's lines that are kept (container.md 4.5)

// A line the writer says itself, of no time of the run.
std::string log_row(const std::string& wall, const std::string& text) {
  return format_row({wall.empty() ? Cell() : Cell(wall), Cell(), Cell("info"), Cell("log"), Cell(text)});
}

std::vector<const Value*> items(const Value& manifest, std::string_view key) {
  std::vector<const Value*> out;
  const Value* section = manifest.find("results");
  const Value* v = section && section->is_table() ? section->find(key) : nullptr;
  if (v && v->is_array())
    for (const auto& x : v->items())
      if (x.is_table()) out.push_back(&x);
  return out;
}

bool contains(const std::vector<std::string>& v, const std::string& k) {
  return std::find(v.begin(), v.end(), k) != v.end();
}

}  // namespace

// What a reader of results 1.1 doesn't know (results.md, "Newer files"): keys, table kinds, signal types and columns
// no signal names.
std::vector<std::string> results_unknown(const Container& c) {
  std::vector<std::string> found;
  const Value* section = c.manifest.find("results");
  if (!section || !section->is_table()) return found;
  const auto& keys = results_kind().keys;
  for (const auto& k : section->keys())
    if (!contains(keys.at({"results"}), k)) found.push_back("key results." + k);
  if (const Value* run = section->find("run"); run && run->is_table())
    for (const auto& k : run->keys())
      if (!contains(keys.at({"results", "run"}), k)) found.push_back("key results.run." + k);
  for (const char* n : {"table", "signal", "view"}) {
    const std::string name = n;
    const auto list = items(c.manifest, name);
    for (std::size_t i = 0; i < list.size(); ++i)
      for (const auto& k : list[i]->keys())
        if (!contains(keys.at({"results", name}), k))
          found.push_back("key results." + name + "[" + std::to_string(i) + "]." + k);
  }
  const auto tables = items(c.manifest, "table");
  const auto signals = items(c.manifest, "signal");
  for (const auto* t : tables)
    if (!kTableKinds.contains(t->string_or("kind"))) found.push_back("table " + t->string_or("id"));
  for (const auto* s : signals)
    if (!kTypes.contains(signal_type(*s))) found.push_back("signal " + s->string_or("id"));
  for (const auto* t : tables) {
    const std::string part = t->string_or("part");
    if (!c.parts.contains(part)) continue;
    std::set<std::string> named = {"t"};
    for (const auto* s : signals)
      if (s->string_or("table") == t->string_or("id"))
        for (auto& e : element_ids(*s)) named.insert(std::move(e));
    try {
      const Rows rows = c.csv(part);
      for (const auto& h : rows.header())
        if (!named.contains(h)) found.push_back("column " + t->string_or("id") + "/" + h);
    } catch (const Error&) {
      // said when the table is read
    }
  }
  return found;
}

std::string signal_type(const Value& signal) {
  const Value* t = signal.find("type");
  return t && t->is_string() ? t->as_string() : "f64";
}

std::vector<std::string> element_ids(const Value& signal) {
  const std::string id = signal.string_or("id");
  const Value* shape = signal.find("shape");
  if (!shape || !shape->is_array() || shape->size() == 0) return {id};
  std::vector<std::int64_t> dims;
  for (const auto& d : shape->items()) dims.push_back(d.as_int());
  std::vector<std::string> out;
  std::vector<std::int64_t> idx(dims.size(), 1);
  for (const auto d : dims)
    if (d <= 0) return out;
  for (;;) {
    std::string e = id + "[";
    for (std::size_t i = 0; i < idx.size(); ++i) e += (i ? "," : "") + std::to_string(idx[i]);
    out.push_back(e + "]");
    std::size_t i = idx.size();
    while (i > 0 && idx[i - 1] == dims[i - 1]) idx[--i] = 1;
    if (i == 0) break;
    ++idx[i - 1];
  }
  return out;
}

Datum decode(const Cell& cell, std::string_view type) {
  if (!cell) return {};
  if (type == "f64") return parse_double(*cell);
  if (type == "i64") return parse_i64(*cell);
  if (type == "bool") return parse_bool(*cell);
  return *cell;
}

// ---- reading ----

Results::Results(Container c) : container(std::move(c)) {
  tables = items(container.manifest, "table");
  for (const auto* s : items(container.manifest, "signal"))
    if (kTypes.contains(signal_type(*s))) signals.push_back(s);
}

Results Results::open(const std::filesystem::path& source) { return of(Container::open(source)); }

Results Results::of(Container c) {
  if (c.opens != Opens::kind || c.kind != "results")
    throw Error(c.source.string() + ": a " + c.kind + " " + c.kind_version + " file, not results " +
                std::string(kResultsVersion) + ": it opens as a container only");
  return Results(std::move(c));
}

const Value* Results::table(std::string_view id) const {
  for (const auto* t : tables)
    if (t->string_or("id") == id) return t;
  return nullptr;
}

const Value* Results::signal(std::string_view id) const {
  for (const auto* s : signals)
    if (s->string_or("id") == id) return s;
  return nullptr;
}

const Value* Results::primary_source() const {
  if (const Value* sources = manifest().find("source"); sources && sources->is_array())
    for (const auto& s : sources->items())
      if (s.is_table() && results_kind().primary_roles.contains(s.string_or("role"))) return &s;
  return nullptr;
}

std::vector<std::pair<std::string, std::string>> Results::types(std::string_view table_id) const {
  std::vector<std::pair<std::string, std::string>> out = {{"t", "f64"}};
  for (const auto* s : signals)
    if (s->string_or("table") == table_id)
      for (auto& e : element_ids(*s)) out.emplace_back(std::move(e), signal_type(*s));
  return out;
}

Results::TableRows::TableRows(Rows rows, std::vector<std::pair<std::size_t, std::string>> keep,
                              std::vector<std::string> ids)
    : rows_(std::move(rows)), keep_(std::move(keep)), ids_(std::move(ids)) {}

bool Results::TableRows::next(std::vector<Datum>& row) {
  if (!rows_.next(cells_)) return false;
  row.clear();
  try {
    for (const auto& [i, type] : keep_) row.push_back(decode(cells_[i], type));
  } catch (const Error& e) {
    throw Error(rows_.path() + ", row " + std::to_string(rows_.row_number()) + ": " + e.what());
  }
  return true;
}

Results::TableRows Results::rows(std::string_view table_id) const {
  const Value* t = table(table_id);
  if (!t) throw Error("no table " + std::string(table_id));
  const auto known = types(table_id);
  Rows rows = container.csv(t->string_or("part"));
  std::vector<std::pair<std::size_t, std::string>> keep;
  std::vector<std::string> ids;
  std::map<std::string_view, std::string_view> type_of;  // a table may have 100 000 columns: not searched one by one
  for (const auto& [id, type] : known) type_of.try_emplace(id, type);
  for (std::size_t i = 0; i < rows.header().size(); ++i)
    if (const auto it = type_of.find(rows.header()[i]); it != type_of.end()) {
      keep.emplace_back(i, std::string(it->second));
      ids.emplace_back(it->first);
    }
  return TableRows(std::move(rows), std::move(keep), std::move(ids));
}

std::vector<Column> Results::columns(std::string_view table_id) const {
  auto r = rows(table_id);
  std::vector<Column> out;
  for (const auto& id : r.ids()) out.push_back({id, {}});
  std::vector<Datum> row;
  while (r.next(row))
    for (std::size_t i = 0; i < row.size(); ++i) out[i].values.push_back(std::move(row[i]));
  return out;
}

Series Results::series(std::string_view signal_id) const {
  const Value* s = signal(signal_id);
  if (!s) throw Error("no signal " + std::string(signal_id));
  const auto cols = columns(s->string_or("table"));
  Series out;
  out.signal = s;
  const auto ids = element_ids(*s);
  std::vector<const Column*> parts;
  const Column* t = nullptr;
  for (const auto& c : cols) {
    if (c.id == "t") t = &c;
  }
  for (const auto& id : ids)
    for (const auto& c : cols)
      if (c.id == id) parts.push_back(&c);
  if (!t || parts.size() != ids.size())
    throw Error("signal " + std::string(signal_id) + ": its columns are not in its table");
  for (std::size_t r = 0; r < t->values.size(); ++r) {
    const auto* tv = std::get_if<double>(&t->values[r]);
    out.t.push_back(tv ? *tv : 0.0);
    std::vector<Datum> v;
    for (const auto* p : parts) v.push_back(p->values[r]);
    out.value.push_back(std::move(v));
  }
  return out;
}

namespace {
template <typename F>
void each_row(const Container& c, const std::string& path, F&& f) {
  if (!c.parts.contains(path)) return;
  Rows rows = c.csv(path);
  const auto& header = rows.header();
  Row row;
  while (rows.next(row)) {
    auto cell = [&](std::string_view name) -> Cell {
      for (std::size_t i = 0; i < header.size(); ++i)
        if (header[i] == name) return row[i];
      return std::nullopt;
    };
    try {
      f(cell);
    } catch (const Error& e) {
      throw Error(path + ", row " + std::to_string(rows.row_number()) + ": " + e.what());
    }
  }
}

std::optional<double> double_cell(const Cell& c) {
  if (!c) return std::nullopt;
  return parse_double(*c);
}
}  // namespace

std::vector<Event> Results::events() const {
  std::vector<Event> out;
  each_row(container, "events.csv", [&](auto cell) {
    out.push_back({double_cell(cell("t")), cell("kind"), cell("name"), cell("value"), cell("note"), cell("signal")});
  });
  return out;
}

std::vector<Parameter> Results::parameters() const {
  std::vector<Parameter> out;
  each_row(container, "parameters.csv", [&](auto cell) {
    const Cell v = cell("value");
    out.push_back({cell("kind"), cell("name"), v ? Datum(*v) : Datum(), cell("type"), cell("unit"), cell("path"),
                   cell("description")});
  });
  return out;
}

std::vector<LogLine> Results::log() const {
  std::vector<LogLine> out;
  each_row(container, "log.csv", [&](auto cell) {
    out.push_back({cell("wall"), double_cell(cell("t")), cell("level"), cell("source"), cell("text")});
  });
  return out;
}

std::map<std::string, std::string> Results::check() const {
  std::map<std::string, std::string> out;
  for (const auto& [path, part] : container.parts) out[path] = container.check(path);
  return out;
}

// ---- writing ----

namespace {

// The keys results.md gives as doubles: a whole number given for one is written as a double (container.md 2.7).
void doubles(Value& v) {
  if (v.is_integer()) {
    v = Value(static_cast<double>(v.as_int()));
  } else if (v.is_array() || v.is_table()) {
    for (auto& x : v.items()) doubles(x);
  }
}

std::string cell_text(const Datum& given, const std::string& type) {
  Datum d = typed(given, type);
  if (const auto* x = std::get_if<double>(&d)) return format_double(*x);
  if (const auto* i = std::get_if<std::int64_t>(&d)) return std::to_string(*i);
  if (const auto* b = std::get_if<bool>(&d)) return *b ? "1" : "0";
  return std::get<std::string>(std::move(d));
}

std::string source_copy(const std::string& path) {
  std::string out = "sources/";
  std::size_t start = 0;
  for (;;) {
    const auto slash = path.find('/', start);
    std::string name = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    if (slash != std::string::npos) {
      if (name.size() > 4 && name.ends_with(".pst")) name.resize(name.size() - 4);
      out += name + "/";
      start = slash + 1;
    } else {
      return out + name;
    }
  }
}

bool uses_results_1_1(const Value& manifest) {
  for (const Value* s : items(manifest, "signal"))
    if (s->contains("start_date") || s->contains("labels")) return true;
  return false;
}

}  // namespace

Datum typed(Datum d, const std::string& type) {
  if (type == "f64") {
    if (const auto* i = std::get_if<std::int64_t>(&d)) return static_cast<double>(*i);
    if (std::holds_alternative<double>(d)) return d;
  } else if (type == "i64") {
    if (const auto* s = std::get_if<std::string>(&d)) return parse_i64(*s);
    if (std::holds_alternative<std::int64_t>(d)) return d;
  } else if (type == "bool") {
    if (std::holds_alternative<bool>(d)) return d;
  } else if (std::holds_alternative<std::string>(d)) {
    return d;
  }
  throw Error("a value that is not " + type);
}

Cell to_cell(const Datum& d, const std::string& type) {
  if (std::holds_alternative<std::monostate>(d)) return std::nullopt;
  return cell_text(d, type);
}

void make_doubles(Value& m) {
  Value* section = m.find("results");
  if (!section || !section->is_table()) return;
  static const std::vector<std::pair<std::string, std::string>> keys = {
      {"run", "start"}, {"run", "stop"}, {"table", "dt"}, {"view", "x"}, {"view", "cursors"}, {"view", "y"}, {"signal", "tolerance"}, {"solver", "rtol"}, {"solver", "atol"}, {"solver", "dt"}, {"solver", "max_step"}};
  if (Value* tol = section->find("tolerance"); tol && tol->is_table()) doubles(*tol);
  for (const auto& [sub, key] : keys) {
    Value* v = section->find(sub);
    if (!v) continue;
    std::vector<Value*> list;
    if (v->is_array())
      for (auto& x : v->items()) list.push_back(&x);
    else if (v->is_table()) list.push_back(v);
    for (auto* item : list)
      if (item->is_table())
        if (Value* x = item->find(key)) doubles(*x);
  }
}

std::string compiler() {
#if defined(__clang__)
  return "c++ clang " + std::to_string(__clang_major__) + "." + std::to_string(__clang_minor__) + "." +
         std::to_string(__clang_patchlevel__);
#elif defined(__GNUC__)
  return "c++ gcc " + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__) + "." +
         std::to_string(__GNUC_PATCHLEVEL__);
#elif defined(_MSC_VER)
  return "c++ msvc " + std::to_string(_MSC_VER);
#else
  return "c++";
#endif
}

std::string now_utc() {
  const auto t = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
  const auto d = std::chrono::floor<std::chrono::days>(t);
  const std::chrono::year_month_day ymd{d};
  const std::chrono::hh_mm_ss hms{t - d};
  char b[32];
  std::snprintf(b, sizeof b, "%04d-%02u-%02uT%02d:%02d:%02dZ", static_cast<int>(ymd.year()),
                static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()),
                static_cast<int>(hms.hours().count()), static_cast<int>(hms.minutes().count()),
                static_cast<int>(hms.seconds().count()));
  return b;
}

void ResultsWriter::TableRows::append(const std::vector<Datum>& row) {
  if (row.size() != ids_.size())
    throw Error("table " + id_ + ": " + std::to_string(row.size()) + " values for " + std::to_string(ids_.size()) +
                " columns");
  Row cells;
  for (std::size_t i = 0; i < row.size(); ++i) {
    try {
      cells.push_back(to_cell(row[i], types_[i]));
    } catch (const Error& e) {
      throw Error("table " + id_ + ", column " + ids_[i] + ": " + e.what());
    }
  }
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (!cells[i] || types_[i] != "text") continue;
    Text& text = texts_[i];
    const bool changed = *cells[i] != text.given;
    if (changed || text.followed != writer_->followed_.count) {
      std::string kept = *cells[i];
      const int n = remove_secrets(kept, ids_[i], &writer_->followed_);
      if (changed || kept != text.kept) writer_->removed_ += n;
      text = {*cells[i], std::move(kept), writer_->followed_.count};
    }
    cells[i] = text.kept;
  }
  *out_ << format_row(cells);
  ++rows_;
}

void ResultsWriter::TableRows::flush() {
  out_->flush();
  if (!*out_) cannot_write("tables/" + id_ + ".csv");
}

void ResultsWriter::set_version() {
  const bool needs_1_1 = event_signals_ || uses_results_1_1(manifest_);
  if (!caller_kind_version_)
    manifest_.set("kind_version", needs_1_1 ? std::string(kResultsVersion) : std::string("1.0"));
  else if (needs_1_1 && major_minor(manifest_.find("kind_version"), "kind_version") < std::pair{1, 1})
    throw Error("signal labels, start_date or per-signal events require kind_version >= 1.1");
}

void begin_results(Value& m) {
  if (!m.contains("created")) m.set("created", Value::datetime(now_utc()));
  if (!m.contains("origin")) {
    Value origin;
    origin.set("app", "script");
    origin.set("engine_version", compiler());
    m.set("origin", origin);
  }
  Value& section = m.get_or_add("results", Value::table());
  section.get_or_add("table", Value::array());
  section.get_or_add("signal", Value::array());
  make_doubles(m);
}

ResultsWriter::ResultsWriter(const std::filesystem::path& target, Value manifest, std::size_t copy_limit)
    : manifest_(std::move(manifest)), caller_kind_version_(manifest_.contains("kind_version")), copy_limit_(copy_limit) {
  manifest_.set("kind", "results");
  set_version();
  begin_results(manifest_);
  w_ = std::make_unique<Writer>(target, manifest_to_write(), &results_kind());
}

Value ResultsWriter::manifest_to_write() {
  Value m = manifest_, all = manifest_;
  remove_secrets(all, {}, &followed_);  // first: what any of it names is followed in all of it
  manifest_removed_ = remove_secrets(m, {}, &followed_);
  return m;
}

Value& table_entry(Value& manifest, const std::string& id) {
  Value& list = manifest.find("results")->get_or_add("table", Value::array());
  for (auto& t : list.items())
    if (t.string_or("id") == id) return t;
  Value t;
  t.set("id", id);
  t.set("kind", "variable");
  list.push_back(std::move(t));
  return list.items().back();
}

std::vector<std::string> column_types(Value& manifest, const std::string& table_id, const std::vector<std::string>& ids,
                                      const std::vector<Column>* columns) {
  Value& signals = manifest.find("results")->get_or_add("signal", Value::array());
  std::map<std::string, std::string> by_column;
  for (const auto& s : signals.items())
    if (s.string_or("table") == table_id)
      for (const auto& e : element_ids(s)) by_column[e] = signal_type(s);
  if (ids.empty() || ids[0] != "t") throw Error("table " + table_id + ": its first column is t");
  std::vector<std::string> types = {"f64"};
  for (std::size_t i = 1; i < ids.size(); ++i) {
    const auto& id = ids[i];
    if (!by_column.contains(id)) {
      if (id.find('[') != std::string::npos)
        throw Error("table " + table_id + ": column " + id + " has no signal (an element of one with a shape?)");
      std::string type = "f64";
      if (columns) {
        bool any = false, all_bool = true, all_text = true;
        for (const auto& c : *columns)
          if (c.id == id)
            for (const auto& v : c.values) {
              if (std::holds_alternative<std::monostate>(v)) continue;
              any = true;
              all_bool = all_bool && std::holds_alternative<bool>(v);
              all_text = all_text && std::holds_alternative<std::string>(v);
            }
        if (any && all_bool) type = "bool";
        else if (any && all_text) type = "text";
      }
      Value s;
      s.set("id", id);
      s.set("table", table_id);
      if (type != "f64") s.set("type", type);
      signals.push_back(std::move(s));
      by_column[id] = type;
    }
    types.push_back(by_column[id]);
  }
  return types;
}

std::vector<std::string> column_ids(const std::string& table_id, const std::vector<Column>& columns) {
  std::vector<std::string> ids;
  for (const auto& c : columns) {
    ids.push_back(c.id);
    if (c.values.size() != columns.front().values.size())
      throw Error("table " + table_id + ": columns of different lengths");
  }
  return ids;
}

void append_columns(RunWriter::TableRows& rows, const std::vector<Column>& columns) {
  const std::size_t n = columns.empty() ? 0 : columns.front().values.size();
  std::vector<Datum> row(columns.size());
  for (std::size_t r = 0; r < n; ++r) {
    for (std::size_t i = 0; i < columns.size(); ++i) row[i] = columns[i].values[r];
    rows.append(row);
  }
}

// A table begun: its part, with its header.
std::unique_ptr<ResultsWriter::TableRows> ResultsWriter::rows_of(const std::string& table_id, const std::vector<std::string>& ids,
                                                                 std::vector<std::string> types) {
  Value& entry = table_entry(manifest_, table_id);
  if (entry.string_or("part").empty()) entry.set("part", "tables/" + table_id + ".csv");
  auto rows = std::make_unique<TableRows>();
  rows->writer_ = this;
  rows->id_ = table_id;
  rows->ids_ = ids;
  rows->types_ = std::move(types);
  rows->texts_.resize(ids.size());
  rows->out_ = &w_->append(entry.string_or("part"), "text/csv", "table");
  *rows->out_ << format_row(Row(ids.begin(), ids.end()));
  return rows;
}

ResultsWriter::TableRows& ResultsWriter::open_table(const std::string& table_id, const std::vector<std::string>& ids) {
  auto rows = rows_of(table_id, ids, column_types(manifest_, table_id, ids, nullptr));
  rows->out_->flush();
  auto& out = *(tables_[table_id] = std::move(rows));
  set_version();  // A stopped run must declare what its signals need.
  w_->manifest = manifest_to_write();
  w_->write_manifest();
  return out;
}

void ResultsWriter::table(const std::string& table_id, const std::vector<Column>& columns) {
  const auto ids = column_ids(table_id, columns);
  auto rows = rows_of(table_id, ids, column_types(manifest_, table_id, ids, &columns));
  append_columns(*rows, columns);
  tables_[table_id] = std::move(rows);
}

Value& source_entry(Value& manifest, const std::string& path, const std::string& role) {
  Value& sources = manifest.get_or_add("source", Value::array());
  Value* entry = nullptr;
  for (auto& s : sources.items())
    if (s.string_or("path") == path) entry = &s;
  if (!entry) {
    Value s;
    s.set("path", path);
    if (!role.empty()) s.set("role", role);
    sources.push_back(std::move(s));
    entry = &sources.items().back();
  }
  return *entry;
}

void ResultsWriter::source(const std::string& path, std::string_view data, const std::string& copied,
                           const std::string& role) {
  const bool fits = is_utf8(data) && copied_ + data.size() <= copy_limit_;
  const bool secret = fits && holds_secret(data, path, &followed_), copy = fits && !secret;
  const std::string to = copied.empty() ? source_copy(path) : copied;
  if (secret) not_copied_.push_back(path);
  if (copy) {  // first: a path the container can't hold leaves no entry behind
    w_->add(to, data, media_type(path), "source");
    copied_ += data.size();
  }
  Value& entry = source_entry(manifest_, path, role);
  entry.set("sha256", "sha256:" + sha256_hex(data));
  entry.set("bytes", static_cast<std::int64_t>(data.size()));
  if (copy) entry.set("copied", to);
  else entry.erase("copied");
}

void ResultsWriter::source_file(const std::string& path, const std::filesystem::path& file, const std::string& role) {
  const Beneath at = Beneath::to_read(file);
  if (at.bytes() <= copy_limit_) return source(path, open_file(at)->read_all(), {}, role);
  Sha256 h;
  std::int64_t n = 0;
  auto in = open_file(at);
  char buf[1 << 16];
  while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got), n += static_cast<std::int64_t>(got);
  Value& entry = source_entry(manifest_, path, role);
  entry.set("sha256", "sha256:" + h.hex());
  entry.set("bytes", n);
  entry.erase("copied");
}

void ResultsWriter::add(const std::string& path, std::string_view data, const std::string& type,
                        const std::string& role) {
  if (role == "source" && holds_secret(data, path, &followed_)) {
    not_copied_.push_back(path);
    return;
  }
  if (role == "source" || !is_text(type)) return w_->add(path, data, type, role);
  std::string text(data);
  bool open = false;
  removed_ += remove_secrets_of_part(text, open, &followed_);
  w_->add(path, text, type, role);
}

void ResultsWriter::append(const std::string& path, std::string_view data) {
  auto& f = w_->append(path, media_type(path), {});
  std::string text(data);
  removed_ += remove_secrets_of_part(text, part_key_open_[path], &followed_);
  f << text;
  f.flush();
  if (!f) cannot_write(path);
}

void ResultsWriter::events(const std::vector<Event>& rows) {
  const bool named = std::any_of(rows.begin(), rows.end(), [](const Event& e) { return e.signal.has_value(); });
  const bool column_added = named && !event_signals_;
  if (column_added) {
    event_signals_ = true;
    set_version();
    w_->manifest = manifest_to_write();
    w_->write_manifest();  // A stopped run must declare 1.1 before the signal column appears.
  }
  auto& f = w_->append("events.csv", "text/csv", "events");
  auto put = [&](const Event& e) {
    Row row = {e.t ? Cell(format_double(*e.t)) : Cell(), e.kind, e.name, e.value, e.note};
    for (std::size_t i = 1; i < row.size(); ++i)  // the value by the event's name
      if (row[i])
        removed_ += remove_secrets(*row[i], i == 3 ? e.name.value_or("") : std::string(), i >= 3 ? &followed_ : nullptr);
    if (event_signals_) row.push_back(e.signal);
    f << format_row(row);
  };
  const bool begun = std::exchange(events_begun_, true);
  Row header(kEventsHeader.begin(), kEventsHeader.end());
  if (event_signals_) header.emplace_back("signal");
  if (!begun) {
    f << format_row(header);
  } else if (column_added) {
    // The column comes to the rows written before it, read back one at a time.
    w_->again("events.csv", [&](std::unique_ptr<Stream> was, std::ostream& out) {
      out << format_row(header);
      Rows rows_before("events.csv", std::move(was));
      for (Row row; rows_before.next(row);) {
        row.emplace_back();
        out << format_row(row);
      }
    });
  }
  for (const auto& e : rows) put(e);
  f.flush();
}

std::pair<Cell, std::string> spelt_value(const Parameter& p) {
  std::string type = p.type.value_or("");
  if (std::holds_alternative<std::monostate>(p.value)) return {std::nullopt, type.empty() ? "text" : type};
  if (const auto* s = std::get_if<std::string>(&p.value)) return {*s, type.empty() ? "text" : type};
  if (type.empty())
    type = std::holds_alternative<bool>(p.value) ? "bool" : std::holds_alternative<std::int64_t>(p.value) ? "i64"
                                                                                                          : "f64";
  return {cell_text(p.value, type), type};
}

void ResultsWriter::parameters(const std::vector<Parameter>& rows) {
  auto& f = w_->append("parameters.csv", "text/csv", "parameters");
  if (!std::exchange(parameters_begun_, true))
    f << format_row(Row(kParametersHeader.begin(), kParametersHeader.end()));
  for (const auto& p : rows) {
    auto [value, type] = spelt_value(p);
    Cell description = p.description;
    if (value && type == "text")
      removed_ += remove_secrets(*value, secret_by(p.name.value_or(""), p.path), &followed_);
    if (description) removed_ += remove_secrets(*description, std::string(), &followed_);
    f << format_row({p.kind, p.name, value, type, p.unit, p.path, description});
  }
  f.flush();
}

std::ofstream& ResultsWriter::log_out() {
  if (!log_.out) {
    log_.out = &w_->append("log.csv", "text/csv", "log");
    *log_.out << format_row(Row(kLogHeader.begin(), kLogHeader.end()));
  }
  return *log_.out;
}

void ResultsWriter::log_line(const std::string& wall, const std::string& line) {
  std::ofstream& out = log_out();
  out << line;
  if (++log_.lines <= kLogFirst) {
    if (log_.lines == kLogFirst) log_.head = static_cast<std::uint64_t>(out.tellp());
    return;
  }
  ++log_.after;
  log_.last.emplace_back(wall, line);
  if (log_.last.size() > kLogLast) {
    if (log_.left_out++ == 0) log_.left_out_wall = log_.last.front().first;
    log_.last.pop_front();
  }
  // the file on disk stays near its final size while a program goes on writing
  if (log_.after > 2 * kLogLast) cut_log();
}

void ResultsWriter::cut_log() {
  std::ofstream& out = log_out();
  out.flush();
  std::filesystem::resize_file(w_->folder() / "log.csv", log_.head);
  out.seekp(static_cast<std::streamoff>(log_.head));
  out << log_row(log_.left_out_wall, std::to_string(log_.left_out) + " lines left out");
  for (const auto& [wall, line] : log_.last) out << line;
  log_.after = log_.last.size() + 1;
}

void ResultsWriter::log(const std::vector<LogLine>& rows) {
  log_out();
  for (const auto& l : rows) {
    Cell source = l.source, text = l.text;
    const Cell wall = l.wall ? Cell(spelt_time(*l.wall)) : Cell();
    bool open = false;
    int n = source ? remove_secrets(*source, open) : 0;
    if (text) n += remove_secrets(*text, key_open_, &followed_);
    if (n && removed_wall_.empty()) removed_wall_ = wall.value_or("");
    removed_ += n;
    log_line(wall.value_or(""),
             format_row({wall, l.t ? Cell(format_double(*l.t)) : Cell(), l.level, source, text}));
  }
  log_out().flush();
}

void ResultsWriter::close(Form form) {
  for (const auto& [id, rows] : tables_) table_entry(manifest_, id).set("rows", rows->rows());
  set_version();
  // a source whose copy was left out says no longer that it has one
  if (Value* sources = manifest_.find("source"); sources && sources->is_array())
    for (auto& s : sources->items())
      if (s.is_table() && std::ranges::find(not_copied_, s.string_or("copied")) != not_copied_.end()) s.erase("copied");
  w_->manifest = manifest_to_write();
  if (log_.left_out) cut_log();
  // the log says what was left out
  const std::string created = manifest_.at("created").as_string();
  for (const auto& path : not_copied_)
    log_out() << log_row(created, path + " not copied: it holds what looks like a secret");
  if (const int n = removed_ + manifest_removed_)
    log_out() << log_row(removed_wall_.empty() ? created : removed_wall_,
                         std::to_string(n) + (n == 1 ? " secret removed" : " secrets removed"));
  w_->close(form);
}

void ResultsWriter::abort() { w_->abort(); }

namespace {

std::optional<double> time_of(const Row& row, std::size_t at) {
  if (at >= row.size() || !row[at]) return std::nullopt;
  try {
    return parse_double(*row[at]);
  } catch (const Error&) {
    return std::nullopt;
  }
}

std::size_t column_of(const std::vector<std::string>& header, std::string_view name) {
  return static_cast<std::size_t>(std::find(header.begin(), header.end(), name) - header.begin());
}

}  // namespace

void subset_results(const std::filesystem::path& source, const std::filesystem::path& target,
                    const ResultsSubset& subset, Form form) {
  const Results r = Results::open(source);
  const Container& c = r.container;
  const auto& range = subset.range;

  std::set<std::string> dropped;  // the signals left out, by id
  if (subset.signals) {
    const std::set<std::string> keep(subset.signals->begin(), subset.signals->end());
    for (const Value* s : items(c.manifest, "signal"))
      if (const std::string id = s->string_or("id"); !keep.contains(id)) dropped.insert(id);
  }
  // each table: its part, whether it stays, and the columns it drops
  struct Table {
    std::string id = {}, part = {}, kind = {};
    bool kept = true;
    std::set<std::string> drop = {};
  };
  std::vector<Table> tables;
  for (const Value* t : items(c.manifest, "table")) {
    Table table{t->string_or("id"), t->string_or("part"), t->string_or("kind")};
    bool any = false, kept = false;
    for (const Value* s : items(c.manifest, "signal")) {
      if (s->string_or("table") != table.id) continue;
      any = true;
      if (dropped.contains(s->string_or("id"))) {
        for (const auto& col : element_ids(*s)) table.drop.insert(col);
      } else {
        kept = true;
      }
    }
    table.kept = !any || kept;
    tables.push_back(std::move(table));
  }

  Value manifest = again_manifest(c);
  const auto listed = listed_parts(c);
  if (Value* section = manifest.find("results"); section && section->is_table()) {
    const auto filtered = [&](std::string_view key, const auto& keep) {
      Value* list = section->find(key);
      if (!list || !list->is_array()) return;
      Value out = Value::array();
      for (const auto& e : list->items())
        if (!e.is_table() || keep(e)) out.push_back(e);
      section->set(key, std::move(out));
    };
    filtered("table", [&](const Value& e) {
      const std::string id = e.string_or("id");
      return std::ranges::any_of(tables, [&](const Table& t) { return t.id == id && t.kept; });
    });
    filtered("signal", [&](const Value& e) { return !dropped.contains(e.string_or("id")); });
    if (Value* views = section->find("view"); views && views->is_array() && !dropped.empty()) {
      Value out = Value::array();
      for (const auto& v : views->items()) {
        if (!v.is_table()) {
          out.push_back(v);
          continue;
        }
        Value view = v;
        const auto without = [&](std::string_view key) {
          Value* list = view.find(key);
          if (!list || !list->is_array()) return;
          Value kept = Value::array();
          for (const auto& x : list->items())
            if (!x.is_string() || !dropped.contains(x.as_string())) kept.push_back(x);
          view.set(key, std::move(kept));
        };
        const Value* had = v.find("signals");
        without("signals");
        if (had && had->is_array() && had->size() > 0 && view.at("signals").size() == 0) continue;
        without("hidden");
        if (Value* units = view.find("display_units"); units && units->is_table()) {
          Value kept;
          for (std::size_t i = 0; i < units->size(); ++i)
            if (!dropped.contains(units->keys()[i])) kept.set(units->keys()[i], units->items()[i]);
          view.set("display_units", kept.size() ? kept : Value::table());
        }
        out.push_back(std::move(view));
      }
      if (out.size() > 0) section->set("view", std::move(out));
      else section->erase("view");
    }
    if (Value* run = section->find("run"); range && run && run->is_table()) {
      run->set("start", range->first);
      run->set("stop", range->second);
    }
  }
  make_doubles(manifest);
  if (!subset.saved.empty()) manifest.get_or_add("origin", Value::table()).set("saved", subset.saved);

  // what is written anew: the kept tables that lose a column or rows, events.csv in a range, parameters.csv's rows
  std::set<std::string> anew, gone;
  for (const auto& t : tables) {
    if (!t.kept) gone.insert(t.part);
    else if (!t.drop.empty() || range) anew.insert(t.part);
  }
  if (c.parts.contains("events.csv")) {
    if (range) {
      anew.insert("events.csv");
    } else if (!dropped.empty()) {
      const auto header = c.csv("events.csv").header();
      if (column_of(header, "signal") < header.size()) anew.insert("events.csv");
    }
  }
  const bool no_parameters = !subset.parameters && c.parts.contains("parameters.csv");
  bool fewer_parameters = false;  // a row of a kind to drop is there
  if (!no_parameters && !subset.drop_parameters.empty() && c.parts.contains("parameters.csv")) {
    Rows rows = c.csv("parameters.csv");
    const std::size_t ki = column_of(rows.header(), "kind");
    Row row;
    while (!fewer_parameters && rows.next(row))
      fewer_parameters = ki < row.size() && row[ki] && subset.drop_parameters.contains(*row[ki]);
  }
  if (no_parameters) gone.insert("parameters.csv");
  else if (fewer_parameters) anew.insert("parameters.csv");
  // whether anything is left out: a subset that keeps everything is a copy, its marks and their undo parts with it
  const bool cuts = !dropped.empty() || range || no_parameters || fewer_parameters;
  if (cuts)
    for (const auto& [path, part] : c.parts)
      if (path.starts_with("edits/")) gone.insert(path);

  Writer w(target, manifest, c.kind_spec, Writing::again);
  w.over = subset.over;
  try {
    for (const auto& [path, part] : c.parts) {
      if (gone.contains(path) || anew.contains(path)) continue;
      const auto it = listed.find(path);
      w.keep(path, c.read(path), it == listed.end() ? std::nullopt : std::optional<Value>(it->second));
    }
    const auto open = [&](const std::string& path) -> std::ofstream& {
      const auto it = listed.find(path);
      const Value entry = it == listed.end() ? Value() : it->second;
      const std::string type = entry.string_or("type");
      return w.append(path, type.empty() ? media_type(path) : type, entry.string_or("role"), entry_extra(entry));
    };
    std::map<std::string, std::int64_t> counted;  // a table's rows, by its id
    for (const auto& t : tables) {
      if (!anew.contains(t.part) || !c.parts.contains(t.part)) continue;
      std::ofstream& out = open(t.part);
      Rows rows = c.csv(t.part);
      const auto& header = rows.header();
      std::vector<std::size_t> at;
      for (std::size_t i = 0; i < header.size(); ++i)
        if (!t.drop.contains(header[i])) at.push_back(i);
      const auto pick = [&](const Row& row) {
        Row cells;
        for (const auto i : at) cells.push_back(i < row.size() ? row[i] : Cell());
        return cells;
      };
      out << format_row(pick(Row(header.begin(), header.end())));
      const std::size_t ti = column_of(header, "t");
      std::int64_t n = 0;
      std::optional<Row> before;  // a changes table's last row before the range: its value at the start
      Row row;
      while (rows.next(row)) {
        if (range) {
          const auto x = time_of(row, ti);
          if (!x || *x < range->first) {
            if (t.kind == "changes") before = pick(row);
            continue;
          }
          if (*x > range->second) break;
          if (before) {
            out << format_row(*before);
            ++n;
            before.reset();
          }
        }
        out << format_row(pick(row));
        ++n;
      }
      if (before) {
        out << format_row(*before);
        ++n;
      }
      counted[t.id] = n;
    }
    if (anew.contains("events.csv")) {
      std::ofstream& out = open("events.csv");
      Rows rows = c.csv("events.csv");
      const auto& header = rows.header();
      out << format_row(Row(header.begin(), header.end()));
      const std::size_t ti = column_of(header, "t"), ki = column_of(header, "kind"), si = column_of(header, "signal");
      Row row;
      while (rows.next(row)) {
        if (si < row.size() && row[si] && dropped.contains(*row[si])) continue;
        if (range) {
          // the run's stop stays wherever it falls: it says how the run ended
          const bool stop = ki < row.size() && row[ki] && *row[ki] == "stop";
          const bool timed = ti < row.size() && row[ti];
          const auto x = time_of(row, ti);
          if (!(stop || !timed || (x && *x >= range->first && *x <= range->second))) continue;
        }
        out << format_row(row);
      }
    }
    if (anew.contains("parameters.csv")) {
      std::ofstream& out = open("parameters.csv");
      Rows rows = c.csv("parameters.csv");
      const auto& header = rows.header();
      out << format_row(Row(header.begin(), header.end()));
      const std::size_t ki = column_of(header, "kind");
      Row row;
      while (rows.next(row))
        if (ki >= row.size() || !row[ki] || !subset.drop_parameters.contains(*row[ki])) out << format_row(row);
    }
    if (Value* section = w.manifest.find("results"); section && section->is_table())
      if (Value* list = section->find("table"); list && list->is_array())
        for (auto& e : list->items())
          if (e.is_table() && e.find("rows"))
            if (const auto it = counted.find(e.string_or("id")); it != counted.end()) e.set("rows", it->second);
    if (cuts) {
      // a new file, made from part of another (container.md 5.7): the source's marks without what they replaced,
      // which was in rows this one may not have, and its own
      if (Value* edits = w.manifest.find("edit"); edits && edits->is_array())
        for (auto& e : edits->items())
          if (e.is_table()) e.erase("undo");
      const Change change = filled(subset.change);
      w.manifest.set("created", Value::datetime(change.at));
      const auto name = source.filename().u8string();
      const std::string from = subset.from.empty() ? std::string(name.begin(), name.end()) : subset.from;
      std::string summary = "Subset of " + from + ": ";
      bool first = true;
      for (const Value* s : items(c.manifest, "signal"))
        if (const std::string id = s->string_or("id"); !dropped.contains(id)) {
          summary += (first ? "" : ", ") + id;
          first = false;
        }
      if (range) summary += "; t " + format_double(range->first) + " to " + format_double(range->second);
      if (no_parameters) summary += "; no parameters";
      else if (fewer_parameters) summary += "; fewer parameters";
      Value made_from;
      made_from.set("path", from);
      made_from.set("manifest", "sha256:" + sha256_hex(c.read(std::string(kManifest))));
      Value mark;
      mark.set("what", "subset");
      mark.set("summary", summary);
      mark.set("from", std::move(made_from));
      Value spans = Value::array();
      for (const auto& t : tables)
        if (const auto it = counted.find(t.id); range && it != counted.end() && it->second > 0) {
          Value span;
          span.set("table", t.id);
          span.set("from", range->first);
          span.set("to", range->second);
          spans.push_back(std::move(span));
        }
      if (spans.size() > 0) mark.set("spans", std::move(spans));
      add_mark(w.manifest, change, std::move(mark));
    }
  } catch (...) {
    w.abort();
    throw;
  }
  w.close(form);
}

}  // namespace paperboat::pbr
