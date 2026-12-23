// The edit operations on a results file (results.md "Edits"). Each table is read once for its rows' times, which says
// the rows every op means, then written row by row with the ops made, and what they replaced is kept in
// edits/<n>.ndjson (container.md 2.8).
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>

#include "internal.hpp"

namespace paperboat::pbr {

namespace fs = std::filesystem;

namespace {

const std::set<std::string> kColumnTypes = {"f64", "i64", "bool", "text"};

// ---- the records' JSON: compact, a cell as its text, null for a missing one ----

std::string json_string(std::string_view s) {
  std::string out = "\"";
  for (const char ch : s) {
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\t': out += "\\t"; break;
      case '\n': out += "\\n"; break;
      case '\f': out += "\\f"; break;
      case '\r': out += "\\r"; break;
      default:
        if (static_cast<unsigned char>(ch) < 0x20) {
          static const char hex[] = "0123456789abcdef";
          out += "\\u00";
          out += hex[(ch >> 4) & 0xF];
          out += hex[ch & 0xF];
        } else {
          out += ch;
        }
    }
  }
  return out + '"';
}

std::string json_cell(const Cell& c) { return c ? json_string(*c) : "null"; }

template <typename List, typename Text>
std::string json_list(const List& items, const Text& text) {
  std::string out = "[";
  for (const auto& x : items) out += (out.size() > 1 ? "," : "") + text(x);
  return out + "]";
}

// Ascending row numbers, three or more in a row written as [first,last].
std::string json_rows(const std::vector<std::size_t>& rows) {
  std::string out = "[";
  for (std::size_t i = 0; i < rows.size();) {
    std::size_t j = i + 1;
    while (j < rows.size() && rows[j] == rows[j - 1] + 1) ++j;
    if (j - i >= 3) {
      out += (i ? ",[" : "[") + std::to_string(rows[i]) + "," + std::to_string(rows[j - 1]) + "]";
      i = j;
    } else {
      out += (i ? "," : "") + std::to_string(rows[i]);
      ++i;
    }
  }
  return out + "]";
}

std::string record(const std::string& what, const std::string& part, const std::string& rest) {
  return "{\"do\":\"" + what + "\",\"part\":" + json_string(part) + rest + "}\n";
}

std::string counted(std::size_t n, const std::string& one) {
  return std::to_string(n) + " " + one + (n == 1 ? "" : "s");
}

std::string part_hash(const Container& c, const std::string& path) {
  Sha256 h;
  auto in = c.open_part(path);
  char buf[1 << 16];
  while (const std::size_t got = in->read(buf, sizeof buf)) h.add(buf, got);
  return "sha256:" + h.hex();
}

// ---- the plan: what each op does, worked out before anything is written ----

struct Step {
  enum class Kind { set,
                    delete_rows,
                    add,
                    remove };
  Kind kind = Kind::set;
  std::vector<std::size_t> rows = {};  // the rows it is made on, as their numbers in the part, ascending
  std::vector<std::size_t> at = {};    // their indices as the op sees them
  std::vector<std::string> columns = {};  // set: the column; add, remove: the signal's columns
  std::vector<std::size_t> position = {};  // set, remove: where those are as the op sees them
  std::vector<Cell> values = {};               // set: a new cell for each row
  std::vector<std::vector<Cell>> added = {};   // add: each new column's cells
  std::vector<std::vector<Cell>> was = {};     // as the rows go by: each row's cells that it replaced or removed
};

struct Table {
  std::string id = {}, part = {};
  std::vector<std::string> header = {};   // the part's columns, before the edit
  std::vector<double> t = {};             // each row's t, NaN when it has none
  std::vector<std::size_t> alive = {};    // the rows still there, as their numbers in the part
  std::vector<std::string> columns = {};  // the columns as the ops so far leave them
  std::vector<Step*> steps = {};          // in the ops' order
  std::map<std::string, std::vector<bool>> replaced = {};  // the cells set or cleared, by column
  bool deleted = false, reshaped = false;                  // rows deleted; columns added or removed
  bool whole = false, differs = false;                     // kept whole; its bytes changed
  std::string before = {}, after = {};
};

struct Op {
  std::string word = {};           // its words in the summary
  Table* table = nullptr;          // the table a step is made on
  std::unique_ptr<Step> step = {};
  std::string record = {};         // set_parameter's and an extra part's, known at once
  std::string of = {};             // the part that record is of
};

class Plan {
 public:
  Plan(const Results& r, std::size_t mark) : c_(r.container), mark_(mark) {
    const Value* section = c_.manifest.find("results");
    const Value* signals = section ? section->find("signal") : nullptr;
    signals_ = signals && signals->is_array() ? *signals : Value::array();
  }

  void add(const SetCells& op) {
    if (op.value ? !op.values.empty() : op.values.empty())
      throw Invalid("set takes a value for each row, or one value");
    Op& out = cells(op.table, op.column, op.at, [&](const std::string& type, std::size_t n, std::size_t i) {
      if (!op.value && op.values.size() != n)
        throw Invalid("set: " + std::to_string(op.values.size()) + " values for " + counted(n, "row"));
      return cell(op.value ? *op.value : op.values[i], type, op.column);
    });
    out.word = "Set " + counted(out.step->rows.size(), "value") + " of " + op.column;
  }
  void add(const ClearCells& op) {
    Op& out = cells(op.table, op.column, op.at, [](const std::string&, std::size_t, std::size_t) { return Cell(); });
    out.word = "Cleared " + counted(out.step->rows.size(), "value") + " of " + op.column;
  }
  void add(const DeleteRows& op) {
    Table& t = table(op.table);
    Op& out = step(t, Step::Kind::delete_rows);
    select(t, op.at, *out.step);
    std::vector<std::size_t> left;
    std::set_difference(t.alive.begin(), t.alive.end(), out.step->rows.begin(), out.step->rows.end(),
                        std::back_inserter(left));
    t.alive = std::move(left);
    t.deleted = true;
    out.word = "Deleted " + counted(out.step->rows.size(), "row") + " of " + op.table;
  }
  void add(const AddSignal& op) {
    Table& t = table(op.table);
    Value entry = op.signal;
    const Value* id = entry.is_table() ? entry.find("id") : nullptr;
    if (!id || !id->is_string() || id->as_string().empty() || id->as_string() == "t")
      throw Invalid("add_signal: a signal needs an id of its own");
    const std::string name = id->as_string();
    if (find_signal(name)) throw Invalid("add_signal: there is a signal " + name);
    if (const Value* in = entry.find("table"); in && !(*in == Value(op.table)))
      throw Invalid("add_signal: the entry of " + name + " names another table");
    entry.set("table", op.table);
    const std::string type = signal_type(entry);
    if (!kColumnTypes.contains(type)) throw Invalid("add_signal: " + name + " has an unknown type " + type);
    if (const Value* shape = entry.find("shape")) {
      const bool sound = shape->is_array() && std::all_of(shape->items().begin(), shape->items().end(),
                                                          [](const Value& d) { return d.is_integer() && d.as_int() > 0; });
      if (!sound) throw Invalid("add_signal: the shape of " + name + " is not a list of sizes");
    }
    if (const Value* labels = entry.find("labels")) {
      const bool sound = entry.contains("shape") && labels->is_array() && labels->size() == element_ids(entry).size() &&
                         std::all_of(labels->items().begin(), labels->items().end(),
                                     [](const Value& l) { return l.is_string() && !l.as_string().empty(); });
      if (!sound) throw Invalid("add_signal: " + name + " takes one label for each of its elements");
    }
    Op& out = step(t, Step::Kind::add);
    Step& s = *out.step;
    s.columns = element_ids(entry);
    for (const auto& column : s.columns)
      if (std::find(t.columns.begin(), t.columns.end(), column) != t.columns.end())
        throw Invalid("add_signal: " + op.table + " has a column " + column);
    every_row(t, s);
    if (op.values.size() != s.rows.size())
      throw Invalid("add_signal: " + std::to_string(op.values.size()) + " values for " + counted(s.rows.size(), "row"));
    s.added.assign(s.columns.size(), {});
    for (const auto& row : op.values) {
      if (row.size() != s.columns.size())
        throw Invalid("add_signal: a row of " + name + " takes " + counted(s.columns.size(), "value"));
      for (std::size_t i = 0; i < row.size(); ++i) s.added[i].push_back(cell(row[i], type, s.columns[i]));
    }
    t.columns.insert(t.columns.end(), s.columns.begin(), s.columns.end());
    t.reshaped = true;
    signals_.push_back(std::move(entry));
    out.word = "Added signal " + name;
  }
  void add(const RemoveSignal& op) {
    const Value* signal = find_signal(op.signal);
    if (!signal) throw Invalid("there is no signal " + op.signal);
    Table& t = table(signal->string_or("table"));
    Op& out = step(t, Step::Kind::remove);
    Step& s = *out.step;
    for (const auto& column : element_ids(*signal)) s.position.push_back(position(t, column));
    std::sort(s.position.begin(), s.position.end());
    for (const auto p : s.position) s.columns.push_back(t.columns[p]);
    every_row(t, s);
    for (auto p = s.position.rbegin(); p != s.position.rend(); ++p)
      t.columns.erase(t.columns.begin() + static_cast<std::ptrdiff_t>(*p));
    t.reshaped = true;
    std::erase_if(signals_.items(), [&](const Value& e) { return e.is_table() && e.string_or("id") == op.signal; });
    out.word = "Removed signal " + op.signal;
  }
  void add(const SetSignal& op) {
    Value* signal = find_signal(op.signal);
    if (!signal) throw Invalid("there is no signal " + op.signal);
    std::string keys;
    for (const auto& [key, text] : {std::pair{"name", op.name}, std::pair{"unit", op.unit},
                                    std::pair{"display_unit", op.display_unit},
                                    std::pair{"description", op.description}}) {
      if (!text) continue;
      const Value* old = signal->find(key);
      if (text->empty() ? !old : old && *old == Value(*text)) continue;
      if (text->empty()) signal->erase(key);
      else signal->set(key, *text);
      keys += (keys.empty() ? "" : ", ") + std::string(key);
      named_.push_back({{"results", "signal"}, std::string(key) + " of " + op.signal});
    }
    ops_.emplace_back();
    if (!keys.empty()) ops_.back().word = "Changed " + keys + " of " + op.signal;
  }
  void add(const SetParameter& op) {
    load_parameters();
    const auto column = [&](std::string_view name) {
      return static_cast<std::size_t>(std::find(header_.begin(), header_.end(), name) - header_.begin());
    };
    const std::size_t name = column("name"), value = column("value"), type = column("type");
    std::optional<std::size_t> found;
    for (std::size_t i = 0; i < parameters_.size(); ++i) {
      if (name >= parameters_[i].size() || parameters_[i][name] != Cell(op.name)) continue;
      if (found) throw Invalid("more than one parameter is named " + op.name);
      found = i;
    }
    if (!found || value >= header_.size()) throw Invalid("there is no parameter " + op.name);
    Row& row = parameters_[*found];
    const std::string is = type < row.size() && row[type] ? *row[type] : "text";
    ops_.emplace_back();
    ops_.back().word = "Set parameter " + op.name;
    ops_.back().of = "parameters.csv";
    ops_.back().record =
        record("cells", "parameters.csv",
               ",\"column\":\"value\",\"rows\":[" + std::to_string(*found) + "],\"was\":[" + json_cell(row[value]) + "]");
    row[value] = cell(op.value, is, op.name);
  }
  void add(const PutPart& op) {
    const Kind& kind = *c_.kind_spec;
    if (const auto problem = path_problem(op.path)) throw Invalid(op.path + ": " + *problem);
    if (op.path == kManifest || op.path.starts_with("edits/")) throw Invalid(op.path + " is not a part an edit puts");
    if (!kind.extra_roles.contains(op.role)) throw Invalid("put_part: a part's role is not " + op.role);
    if (op.type.empty()) throw Invalid("put_part: " + op.path + " needs a media type");
    const Part* old = extra_part(op.path, false);
    ops_.emplace_back();
    Op& out = ops_.back();
    if (old) {
      out.word = "Replaced part " + op.path;
      out.record = put_back(*old);
    } else {
      out.word = "Added part " + op.path;
      out.record = record("remove", op.path, "");
    }
    out.of = op.path;
    extras_[op.path] = NewPart{op.text, op.type, op.role};
  }
  void add(const RemovePart& op) {
    const Part* old = extra_part(op.path, true);
    ops_.emplace_back();
    ops_.back().word = "Removed part " + op.path;
    ops_.back().record = put_back(*old);
    ops_.back().of = op.path;
    extras_[op.path] = std::nullopt;
  }

  // Writes the edit. 0 when nothing differs.
  int write(const fs::path& source, const fs::path& target, const ResultsEdit& edit, const Change& change, Form form);

 private:
  Table& table(const std::string& id) {
    if (const auto it = tables_.find(id); it != tables_.end()) return it->second;
    const Value* section = c_.manifest.find("results");
    const Value* list = section ? section->find("table") : nullptr;
    if (list && list->is_array())
      for (const auto& e : list->items()) {
        if (!e.is_table() || e.string_or("id") != id) continue;
        Table t;
        t.id = id;
        t.part = e.string_or("part");
        if (!c_.parts.contains(t.part)) break;
        Rows rows = c_.csv(t.part);
        t.header = rows.header();
        t.columns = t.header;
        const auto time = std::find(t.header.begin(), t.header.end(), "t");
        const auto ti = static_cast<std::size_t>(time - t.header.begin());
        Row row;
        while (rows.next(row)) {
          t.alive.push_back(t.t.size());
          t.t.push_back(ti < row.size() && row[ti] ? parse_double(*row[ti]) : std::nan(""));
        }
        return tables_.emplace(id, std::move(t)).first->second;
      }
    throw Invalid("there is no table " + id);
  }

  Value* find_signal(const std::string& id) {
    for (auto& e : signals_.items())
      if (e.is_table() && e.string_or("id") == id) return &e;
    return nullptr;
  }

  static std::size_t position(const Table& t, const std::string& column) {
    const auto it = std::find(t.columns.begin(), t.columns.end(), column);
    if (it == t.columns.end()) throw Invalid(t.id + " has no column " + column);
    return static_cast<std::size_t>(it - t.columns.begin());
  }

  // The type of the signal a column is of; a t column, or one no signal names, is not changed.
  std::string column_type(const Table& t, const std::string& column) const {
    if (column != "t")
      for (const auto& e : signals_.items()) {
        if (!e.is_table() || e.string_or("table") != t.id) continue;
        const auto ids = element_ids(e);
        if (std::find(ids.begin(), ids.end(), column) == ids.end()) continue;
        const std::string type = signal_type(e);
        if (!kColumnTypes.contains(type)) throw Invalid(column + " has a type this writer doesn't know: " + type);
        return type;
      }
    throw Invalid(column == "t" ? "an edit never changes a t column" : "no signal of " + t.id + " has a column " + column);
  }

  static Cell cell(const Datum& d, const std::string& type, const std::string& of) {
    try {
      return to_cell(d, type);
    } catch (const Error&) {
      throw Invalid("a value of " + of + " is not " + type);
    }
  }

  Op& step(Table& t, Step::Kind kind) {
    ops_.emplace_back();
    Op& op = ops_.back();
    op.table = &t;
    op.step = std::make_unique<Step>();
    op.step->kind = kind;
    t.steps.push_back(op.step.get());
    return op;
  }

  static void every_row(const Table& t, Step& s) {
    s.rows = t.alive;
    s.at.resize(t.alive.size());
    std::iota(s.at.begin(), s.at.end(), std::size_t{0});
  }

  // The rows `at` means, into the step; returns, for each, its place in the caller's list.
  static std::vector<std::size_t> select(const Table& t, const RowSelection& at, Step& s) {
    if (at.range && !at.rows.empty()) throw Invalid("an op names rows or a time range, not both");
    std::vector<std::size_t> place;
    if (at.range) {
      for (std::size_t i = 0; i < t.alive.size(); ++i) {
        const double x = t.t[t.alive[i]];
        if (!(x >= at.range->first && x <= at.range->second)) continue;
        place.push_back(s.rows.size());
        s.rows.push_back(t.alive[i]);
        s.at.push_back(i);
      }
    } else {
      place.resize(at.rows.size());
      std::iota(place.begin(), place.end(), std::size_t{0});
      std::sort(place.begin(), place.end(), [&](std::size_t a, std::size_t b) { return at.rows[a] < at.rows[b]; });
      for (const auto p : place) {
        const std::size_t i = at.rows[p];
        if (i >= t.alive.size()) throw Invalid(t.id + " has no row " + std::to_string(i));
        if (!s.at.empty() && s.at.back() == i) throw Invalid("row " + std::to_string(i) + " is named twice");
        s.rows.push_back(t.alive[i]);
        s.at.push_back(i);
      }
    }
    if (s.rows.empty()) throw Invalid("no row of " + t.id + " is selected");
    return place;
  }

  // set and clear: `value(type, rows, i)` is the new cell of the caller's i-th row.
  template <typename New>
  Op& cells(const std::string& table_id, const std::string& column, const RowSelection& at, const New& value) {
    Table& t = table(table_id);
    const std::string type = column_type(t, column);
    Op& out = step(t, Step::Kind::set);
    Step& s = *out.step;
    s.columns = {column};
    s.position = {position(t, column)};
    const auto place = select(t, at, s);
    for (const auto p : place) s.values.push_back(value(type, s.rows.size(), p));
    auto& replaced = t.replaced[column];
    replaced.resize(t.t.size());
    for (const auto row : s.rows) replaced[row] = true;
    return out;
  }

  void load_parameters() {
    if (!header_.empty()) return;
    if (!c_.parts.contains("parameters.csv")) throw Invalid("the file has no parameters");
    Rows rows = c_.csv("parameters.csv");
    header_ = rows.header();
    Row row;
    while (rows.next(row)) parameters_.push_back(row);
  }

  // The extra part at `path` as the file has it, which an edit may replace or remove; nullptr when there is none and
  // there need not be.
  const Part* extra_part(const std::string& path, bool needed) const {
    if (extras_.contains(path)) throw Invalid(path + " is changed twice in one edit");
    const auto it = c_.parts.find(path);
    if (it == c_.parts.end()) {
      if (needed) throw Invalid("there is no part " + path);
      return nullptr;
    }
    if (!c_.kind_spec->extra_roles.contains(it->second.role))
      throw Invalid(path + " is not a part an edit may replace or remove");
    return &it->second;
  }

  std::string kept_copy(const std::string& path) const { return "edits/" + std::to_string(mark_) + "/" + path; }

  std::string put_back(const Part& old) {
    copies_[kept_copy(old.path)] = {c_.read(old.path), old.type, "undo"};
    return record("put", old.path,
                  ",\"from\":" + json_string(kept_copy(old.path)) + ",\"type\":" + json_string(old.type) +
                      ",\"role\":" + json_string(old.role));
  }

  const Container& c_;
  std::size_t mark_;
  std::vector<Op> ops_;
  std::map<std::string, Table> tables_;
  Value signals_;
  std::vector<std::string> header_;  // parameters.csv's, once an op needs it
  std::vector<Row> parameters_;
  std::map<std::string, std::optional<NewPart>> extras_;  // nullopt: removed
  std::map<std::string, NewPart> copies_;                 // the kept copies of extra parts
  std::vector<Changed> named_;                            // set_signal's keys, as a meta mark names them
};

// A table written again with its steps made, its new hash worked out as it goes.
void write_table(const Container& c, Writer& w, Table& t, const std::map<std::string, Value>& listed) {
  const auto it = listed.find(t.part);
  const Value entry = it == listed.end() ? Value() : it->second;
  const std::string type = entry.string_or("type");
  std::ofstream& out = w.append(t.part, type.empty() ? media_type(t.part) : type, entry.string_or("role"),
                                entry_extra(entry));
  Sha256 hash;
  const auto emit = [&](const Row& cells) {
    const std::string line = format_row(cells);
    hash.add(line);
    out << line;
  };
  emit(Row(t.columns.begin(), t.columns.end()));
  Rows rows = c.csv(t.part);
  std::vector<std::size_t> next(t.steps.size(), 0);  // each step's next row
  Row row;
  for (std::size_t i = 0; rows.next(row); ++i) {
    bool alive = true;
    for (std::size_t k = 0; alive && k < t.steps.size(); ++k) {
      Step& s = *t.steps[k];
      if (next[k] >= s.rows.size() || s.rows[next[k]] != i) continue;
      const std::size_t p = next[k]++;
      switch (s.kind) {
        case Step::Kind::set:
          if (!t.whole) s.was.push_back({row[s.position[0]]});
          row[s.position[0]] = s.values[p];
          break;
        case Step::Kind::delete_rows:
          s.was.push_back(row);
          alive = false;
          break;
        case Step::Kind::add:
          for (const auto& column : s.added) row.push_back(column[p]);
          break;
        case Step::Kind::remove: {
          std::vector<Cell> gone;
          for (const auto at : s.position) gone.push_back(row[at]);
          s.was.push_back(std::move(gone));
          for (auto at = s.position.rbegin(); at != s.position.rend(); ++at)
            row.erase(row.begin() + static_cast<std::ptrdiff_t>(*at));
          break;
        }
      }
    }
    if (alive) emit(row);
  }
  t.after = "sha256:" + hash.hex();
}

// The undo records of one step, which puts back what it did.
std::string step_records(const Step& s, const std::string& part) {
  const auto column_of_was = [&](std::size_t i) {
    return json_list(s.was, [i](const std::vector<Cell>& row) { return json_cell(row[i]); });
  };
  std::string out;
  switch (s.kind) {
    case Step::Kind::set:
      out = record("cells", part,
                   ",\"column\":" + json_string(s.columns[0]) + ",\"rows\":" + json_rows(s.at) +
                       ",\"was\":" + column_of_was(0));
      break;
    case Step::Kind::delete_rows:
      out = record("rows", part, ",\"at\":" + json_rows(s.at) + ",\"rows\":" + json_list(s.was, [](const auto& row) {
                                   return json_list(row, json_cell);
                                 }));
      break;
    case Step::Kind::add:
      for (auto column = s.columns.rbegin(); column != s.columns.rend(); ++column)
        out += record("drop", part, ",\"column\":" + json_string(*column));
      break;
    case Step::Kind::remove:
      for (std::size_t i = 0; i < s.columns.size(); ++i)  // ascending: each goes back to where it was
        out += record("column", part,
                      ",\"column\":" + json_string(s.columns[i]) + ",\"at\":" + std::to_string(s.position[i]) +
                          ",\"was\":" + column_of_was(i));
      break;
  }
  return out;
}

// From the smallest to the largest t of the rows a table's steps were made on; none for a table left with no rows.
std::optional<Value> span_of(const Table& t) {
  double from = INFINITY, to = -INFINITY;
  for (const Step* s : t.steps)
    for (const auto row : s->rows)
      if (std::isfinite(t.t[row])) from = std::min(from, t.t[row]), to = std::max(to, t.t[row]);
  if (t.alive.empty() || from > to) return std::nullopt;
  Value span;
  span.set("table", t.id);
  span.set("from", from);
  span.set("to", to);
  return span;
}

// Whether a signal was added or removed, or a unit changed: what makes a change of the entries a change of the data.
bool data_differs(const Value& was, const Value& now) {
  const auto units = [](const Value& signals) {
    std::map<std::string, std::string> out;
    if (signals.is_array())
      for (const auto& e : signals.items())
        if (e.is_table()) out[e.string_or("id")] = e.string_or("unit");
    return out;
  };
  return units(was) != units(now);
}

int Plan::write(const fs::path& source, const fs::path& target, const ResultsEdit& edit, const Change& change,
                Form form) {
  const Value was = again_manifest(c_);
  Value manifest = was;
  const auto listed = listed_parts(c_);

  // more than half of a table's cells replaced, with its rows and columns as they were: it is kept whole, once
  for (auto& [id, t] : tables_) {
    std::size_t replaced = 0;
    for (const auto& [column, rows] : t.replaced) replaced += static_cast<std::size_t>(std::ranges::count(rows, true));
    const std::string kept = "/" + t.part;
    const bool already = std::ranges::any_of(
        c_.parts, [&](const auto& p) { return p.first.starts_with("edits/") && p.first.ends_with(kept); });
    t.whole = !t.deleted && !t.reshaped && !already && !t.header.empty() &&
              replaced * 2 > t.t.size() * (t.header.size() - 1);
  }

  Writer w(target, manifest, c_.kind_spec, Writing::again);
  std::map<std::string, std::pair<std::string, std::string>> changed_parts;  // path -> its hash before and after
  std::map<std::string, NewPart> new_parts = copies_;
  std::set<std::string> written;  // not to be kept as they were
  std::set<std::string> same;     // parts an op wrote as they already were
  try {
    for (auto& [id, t] : tables_) {
      if (t.steps.empty()) continue;
      t.before = part_hash(c_, t.part);
      write_table(c_, w, t, listed);
      written.insert(t.part);
      t.differs = t.before != t.after;
      if (!t.differs) {
        same.insert(t.part);
        continue;
      }
      changed_parts[t.part] = {t.before, t.after};
      if (t.whole) new_parts[kept_copy(t.part)] = {c_.read(t.part), "text/csv", "undo"};
    }

    bool parameters_differ = false;
    if (!header_.empty()) {
      std::string text = format_row(Row(header_.begin(), header_.end()));
      for (const auto& row : parameters_) text += format_row(row);
      const std::string before = part_hash(c_, "parameters.csv"), after = "sha256:" + sha256_hex(text);
      if (before == after) {
        same.insert("parameters.csv");
      } else {
        const auto it = listed.find("parameters.csv");
        const Value entry = it == listed.end() ? Value() : it->second;
        new_parts["parameters.csv"] = {text, "text/csv", entry.string_or("role", "parameters"), entry_extra(entry)};
        changed_parts["parameters.csv"] = {before, after};
        parameters_differ = true;
      }
    }

    bool extras_differ = false;
    for (const auto& [path, part] : extras_) {
      const auto old = c_.parts.find(path);
      const std::string before = old == c_.parts.end() ? "" : part_hash(c_, path);
      const std::string after = part ? "sha256:" + sha256_hex(part->data) : "";
      if (part && before == after && old->second.type == part->type && old->second.role == part->role) {
        same.insert(path);
        new_parts.erase(kept_copy(path));
        continue;
      }
      written.insert(path);
      if (part) {
        NewPart p = *part;
        if (const auto it = listed.find(path); it != listed.end()) p.extra = entry_extra(it->second);
        new_parts[path] = std::move(p);
      }
      changed_parts[path] = {before, after};
      extras_differ = true;
    }

    // the manifest: the signals' entries, and the rows of a table that lost some
    Value& section = manifest.get_or_add("results", Value::table());
    const Value old_signals = section.find("signal") ? *section.find("signal") : Value::array();
    if (!(old_signals == signals_)) {
      if (signals_.size() > 0) section.set("signal", signals_);
      else section.erase("signal");
    }
    std::vector<Value> spans;
    if (Value* list = section.find("table"); list && list->is_array())
      for (auto& e : list->items()) {
        const auto it = e.is_table() ? tables_.find(e.string_or("id")) : tables_.end();
        if (it == tables_.end() || !it->second.differs) continue;
        if (it->second.deleted) e.set("rows", static_cast<std::int64_t>(it->second.alive.size()));
        if (auto span = span_of(it->second)) spans.push_back(std::move(*span));
      }
    make_doubles(manifest);

    std::vector<Changed> keys;  // of the fragment
    for (const char* key : {"table", "signal"}) {
      const Value* before = find_at(was, {"results", key});
      const Value* after = find_at(manifest, {"results", key});
      if (before ? !after || !(*before == *after) : after != nullptr) keys.push_back({{"results", key}, {}});
    }

    if (changed_parts.empty() && keys.empty()) {
      w.abort();
      std::error_code ec;
      if (!fs::equivalent(source, target, ec)) write_again(c_, target, was, {}, form);
      return 0;
    }

    bool tables_differ = false;
    for (const auto& [id, t] : tables_) tables_differ = tables_differ || t.differs;
    const bool data = tables_differ || parameters_differ || data_differs(old_signals, signals_);
    const std::string what = data ? "data" : extras_differ ? "parts"
                                                           : "meta";

    std::string summary = edit.summary;
    if (summary.empty())
      for (const auto& op : ops_)
        if (!op.word.empty()) summary += (summary.empty() ? "" : "; ") + op.word;

    int number = static_cast<int>(mark_);
    if (what == "meta" && edit.summary.empty()) {
      number = meta_mark(c_, manifest, was, named_, change, new_parts);
    } else {
      // the records in the order they are applied: the last op's first, then each whole table, then the manifest
      std::string records;
      for (auto op = ops_.rbegin(); op != ops_.rend(); ++op) {
        if (op->step && op->table->differs && !op->table->whole) records += step_records(*op->step, op->table->part);
        else if (!op->step && !same.contains(op->of)) records += op->record;
      }
      for (const auto& [id, t] : tables_)
        if (t.differs && t.whole)
          records += record("restore", t.part, ",\"from\":" + json_string(kept_copy(t.part)));
      if (!keys.empty()) {
        const std::string fragment = kept_copy("manifest.toml");
        new_parts[fragment] = {fragment_of(Value(), was, keys, c_.kind_spec), "application/toml", "undo"};
        records += "{\"do\":\"manifest\",\"from\":" + json_string(fragment) + "}\n";
      }
      const std::string undo = "edits/" + std::to_string(mark_) + ".ndjson";
      new_parts[undo] = {records, "application/x-ndjson", "undo"};

      Value mark;
      mark.set("what", what);
      mark.set("summary", summary);
      if (!changed_parts.empty()) {
        Value paths = Value::array(), before = Value::array(), after = Value::array();
        for (const auto& [path, hashes] : changed_parts) {
          paths.push_back(path);
          before.push_back(hashes.first);
          after.push_back(hashes.second);
        }
        mark.set("parts", std::move(paths));
        mark.set("before", std::move(before));
        mark.set("after", std::move(after));
      }
      if (!spans.empty()) mark.set("spans", Value::array(std::move(spans)));
      mark.set("undo", undo);
      add_mark(manifest, change, std::move(mark));
    }

    // results 1.1's signal keys make the file results 1.1
    for (const auto& e : signals_.items())
      if (e.is_table() && (e.contains("start_date") || e.contains("labels"))) manifest.set("kind_version", "1.1");

    w.manifest = manifest;
    for (const auto& [path, part] : c_.parts) {
      if (written.contains(path) || new_parts.contains(path)) continue;
      const auto it = listed.find(path);
      w.keep(path, c_.read(path), it == listed.end() ? std::nullopt : std::optional<Value>(it->second));
    }
    for (const auto& [path, p] : new_parts) w.add(path, p.data, p.type, p.role, p.extra);
    w.close(form);
    return number;
  } catch (...) {
    w.abort();
    throw;
  }
}

}  // namespace

int edit_results(const fs::path& source, const fs::path& target, const ResultsEdit& edit, const Change& change,
                 Form form) {
  const Results r = Results::open(source);
  if (r.container.stopped)
    throw Error(source.string() + " is still being written, or stopped: it can't be changed");
  Plan plan(r, marks(r.manifest()).size() + 1);
  for (const auto& op : edit.ops) std::visit([&](const auto& o) { plan.add(o); }, op);
  return plan.write(source, target, edit, filled(change), form);
}

}  // namespace paperboat::pbr
