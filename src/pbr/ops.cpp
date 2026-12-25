// The edit operations on a results file, and their undo (results.md "Edits"). Each table is read once for its rows'
// times, which says the rows every op or undo record means, then written row by row with them made, and what they
// replaced is kept in edits/<n>.ndjson (container.md 2.8), so an undo is itself undone the same way.
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <nlohmann/json.hpp>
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

using Json = nlohmann::json;

Cell cell_of(const Json& x) { return x.is_null() ? Cell() : Cell(x.get<std::string>()); }

std::size_t number_of(const Json& x) {
  if (!x.is_number_unsigned()) throw Error("an undo record names a row or a column that is not a number");
  return x.get<std::size_t>();
}

// A record's list of rows, as json_rows writes it, each below `limit`.
std::vector<std::size_t> rows_of(const Json& list, std::size_t limit) {
  std::vector<std::size_t> out;
  for (const auto& x : list) {
    const std::size_t first = number_of(x.is_array() ? x.at(0) : x), last = number_of(x.is_array() ? x.at(1) : x);
    if (first > last || last >= limit || (!out.empty() && first <= out.back()))
      throw Error("an undo record names rows the table does not have");
    for (std::size_t i = first; i <= last; ++i) out.push_back(i);
  }
  return out;
}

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

// A row is numbered as it is in the part; one an undo puts back gets a number of its own after them.
struct Step {
  enum class Kind { set,
                    delete_rows,
                    insert,
                    add,
                    remove };
  Kind kind = Kind::set;
  std::vector<std::size_t> rows = {};  // the rows it is made on, by number, in the table's order
  std::vector<std::size_t> at = {};    // their indices as the op sees them (insert: once they are in)
  std::vector<std::string> columns = {};  // set: the column; add, remove: the columns
  std::vector<std::size_t> position = {};  // set, remove: where those are as the op sees them; add: where each goes
  std::vector<Cell> values = {};               // set: a new cell for each row
  std::vector<std::vector<Cell>> added = {};   // add: each new column's cells
  std::vector<std::vector<Cell>> was = {};     // as the rows go by: each row's cells that it replaced or removed
};

struct Table {
  std::string id = {}, part = {};
  std::vector<std::string> header = {};   // the part's columns, before the edit
  std::vector<double> t = {};             // each row's t, NaN when it has none
  std::size_t count = 0;                  // the part's rows
  std::vector<Row> back = {};             // the rows put back, numbered from count, as they go in
  std::vector<std::size_t> order = {};    // every row there is or was, in the table's order
  std::vector<std::size_t> alive = {};    // the rows still there, in the same order
  std::vector<std::string> columns = {};  // the columns as the ops so far leave them
  std::vector<Step*> steps = {};          // in the ops' order
  std::map<std::string, std::vector<bool>> replaced = {};  // the cells set or cleared, by column
  bool resized = false, reshaped = false;                  // rows deleted or put back; columns added or removed
  bool whole = false, differs = false;                     // kept whole; its bytes changed
  std::string from = {};                                   // the kept copy an undo puts back as it is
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
    t.resized = true;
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
    remove_secrets(entry, {});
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
    for (const auto& column : s.columns) {
      if (std::find(t.columns.begin(), t.columns.end(), column) != t.columns.end())
        throw Invalid("add_signal: " + op.table + " has a column " + column);
      s.position.push_back(t.columns.size() + s.position.size());
    }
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
    Renamed renamed{ops_.size(), op.signal, {}};
    for (const auto& [key, text] : {std::pair{"name", op.name}, std::pair{"unit", op.unit},
                                    std::pair{"display_unit", op.display_unit},
                                    std::pair{"description", op.description}}) {
      if (!text) continue;
      Value value(*text);
      remove_secrets(value, {});
      if (text->empty()) signal->erase(key);
      else signal->set(key, std::move(value));
      renamed.keys.emplace_back(key);
    }
    ops_.emplace_back();
    renamed_.push_back(std::move(renamed));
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
    const std::size_t path = column("path");
    row[value] = cell(op.value, is, secret_by(op.name, path < row.size() ? row[path] : Cell()));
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

  // One undo record (container.md 2.8, results.md "Edits"), made as an op is.
  void undo(const Json& r) {
    const std::string what = r.at("do").get<std::string>();
    if (what == "manifest") return put_keys_back(kept(r.at("from").get<std::string>()));
    const std::string part = r.at("part").get<std::string>();
    if (what == "remove") return add(RemovePart{part});
    if (what == "put")
      return add(PutPart{part, r.at("type").get<std::string>(), r.at("role").get<std::string>(),
                         c_.read(kept(r.at("from").get<std::string>()))});
    Table& t = table_of(part);
    if (what == "restore") return restore(t, kept(r.at("from").get<std::string>()));
    if ((what == "cells" || what == "drop") && r.at("column").get<std::string>() == "t")
      throw Error("an undo record changes a t column");
    if (what == "cells") {
      const std::string column = r.at("column").get<std::string>();
      Step& s = *step(t, Step::Kind::set).step;
      s.columns = {column};
      s.position = {position(t, column)};
      s.at = rows_of(r.at("rows"), t.alive.size());
      for (const auto i : s.at) s.rows.push_back(t.alive[i]);
      for (const auto& x : r.at("was")) s.values.push_back(cell_of(x));
      if (s.values.size() != s.rows.size()) throw Error("an undo record has not a value for each row");
    } else if (what == "rows") {
      put_rows_back(t, r.at("at"), r.at("rows"));
    } else if (what == "delete") {
      Step& s = *step(t, Step::Kind::delete_rows).step;
      s.at = rows_of(r.at("rows"), t.alive.size());
      std::vector<std::size_t> left;
      for (std::size_t i = 0, k = 0; i < t.alive.size(); ++i) {
        if (k < s.at.size() && s.at[k] == i) s.rows.push_back(t.alive[i]), ++k;
        else left.push_back(t.alive[i]);
      }
      t.alive = std::move(left);
      t.resized = true;
    } else if (what == "column") {
      const std::string column = r.at("column").get<std::string>();
      const std::size_t k = number_of(r.at("at"));
      if (k == 0 || k > t.columns.size() || std::find(t.columns.begin(), t.columns.end(), column) != t.columns.end())
        throw Error("an undo record puts back a column the table can't take: " + column);
      Step& s = *step(t, Step::Kind::add).step;
      s.columns = {column};
      s.position = {k};
      every_row(t, s);
      s.added.assign(1, {});
      for (const auto& x : r.at("was")) s.added[0].push_back(cell_of(x));
      if (s.added[0].size() != s.rows.size()) throw Error("an undo record has not a value for each row");
      t.columns.insert(t.columns.begin() + static_cast<std::ptrdiff_t>(k), column);
      t.reshaped = true;
    } else if (what == "drop") {
      const std::string column = r.at("column").get<std::string>();
      const std::size_t k = position(t, column);
      Step& s = *step(t, Step::Kind::remove).step;
      s.columns = {column};
      s.position = {k};
      every_row(t, s);
      t.columns.erase(t.columns.begin() + static_cast<std::ptrdiff_t>(k));
      t.reshaped = true;
    } else {
      throw Conflict("this writer can't undo a " + what + " record");
    }
  }

  // Writes what was planned, one mark with it: an edit's, or with `undoes` that undo's. Returns the mark's number,
  // 0 for an edit that changes nothing.
  int write(const fs::path& source, const fs::path& target, const std::string& words, int undoes, const Change& change,
            Form form);

 private:
  const Value* table_list() const {
    const Value* section = c_.manifest.find("results");
    const Value* list = section ? section->find("table") : nullptr;
    return list && list->is_array() ? list : nullptr;
  }

  Table& table(const std::string& id) {
    if (const auto it = tables_.find(id); it != tables_.end()) return it->second;
    if (const Value* list = table_list())
      for (const auto& e : list->items()) {
        if (!e.is_table() || e.string_or("id") != id) continue;
        if (!c_.parts.contains(e.string_or("part"))) break;
        return load(id, e.string_or("part"));
      }
    throw Invalid("there is no table " + id);
  }

  // The table an undo record names by its part; parameters.csv is one here too, with no id and no t.
  Table& table_of(const std::string& part) {
    if (c_.parts.contains(part)) {
      if (part == "parameters.csv") return load("", part);
      if (const Value* list = table_list())
        for (const auto& e : list->items())
          if (e.is_table() && e.string_or("part") == part) return table(e.string_or("id"));
    }
    throw Error("an undo record names a table that is not there: " + part);
  }

  Table& load(const std::string& id, const std::string& part) {
    if (const auto it = tables_.find(id); it != tables_.end()) return it->second;
    Table t;
    t.id = id;
    t.part = part;
    Rows rows = c_.csv(t.part);
    t.header = rows.header();
    t.columns = t.header;
    Row row;
    while (rows.next(row)) {
      t.alive.push_back(t.count++);
      t.t.push_back(time_of(t.columns, row));
    }
    t.order = t.alive;
    return tables_.emplace(id, std::move(t)).first->second;
  }

  static double time_of(const std::vector<std::string>& columns, const Row& row) {
    const auto i = static_cast<std::size_t>(std::find(columns.begin(), columns.end(), "t") - columns.begin());
    return i < row.size() && row[i] ? parse_double(*row[i]) : std::nan("");
  }

  // Deleted rows, each back so that it has the index `at` says.
  void put_rows_back(Table& t, const Json& at, const Json& rows) {
    Step& s = *step(t, Step::Kind::insert).step;
    const std::size_t total = t.alive.size() + rows.size();
    s.at = rows_of(at, total);
    if (s.at.size() != rows.size()) throw Error("an undo record has not a row for each place");
    std::vector<bool> there(t.count + t.back.size() + rows.size());
    for (const auto row : t.alive) there[row] = true;
    std::vector<std::size_t> alive;
    alive.reserve(total);
    for (std::size_t i = 0, old = 0, k = 0; i < total; ++i) {
      if (k == s.at.size() || s.at[k] != i) {
        alive.push_back(t.alive[old++]);
        continue;
      }
      Row row;
      for (const auto& x : rows.at(k)) row.push_back(cell_of(x));
      if (row.size() != t.columns.size()) throw Error("an undo record has a row of another width than the table");
      ++k;
      s.rows.push_back(t.count + t.back.size());
      alive.push_back(s.rows.back());
      t.t.push_back(time_of(t.columns, row));
      t.back.push_back(std::move(row));
    }
    // in every row there is or was, a row put back goes before the row still there that follows it
    std::vector<std::size_t> order;
    order.reserve(t.order.size() + rows.size());
    std::size_t next = 0;
    for (const auto row : t.order) {
      if (there[row]) {
        while (alive[next] != row) order.push_back(alive[next++]);
        ++next;
      }
      order.push_back(row);
    }
    order.insert(order.end(), alive.begin() + static_cast<std::ptrdiff_t>(next), alive.end());
    t.order = std::move(order);
    t.alive = std::move(alive);
    t.resized = true;
  }

  // The kept copy goes back as it is; the cells it changes are what the redo keeps.
  void restore(Table& t, const std::string& from) {
    if (!t.steps.empty()) throw Error("an undo record restores a table another record changes: " + t.part);
    Rows now = c_.csv(t.part), kept_rows = c_.csv(from);
    if (now.header() != kept_rows.header()) throw Error(from + " is not " + t.part + " as it was");
    std::vector<Step> changes(t.header.size());
    Row is, was;
    for (std::size_t i = 0;; ++i) {
      const bool more = now.next(is), kept_more = kept_rows.next(was);
      if (more != kept_more || (more && (is.size() != t.header.size() || was.size() != t.header.size())))
        throw Error(from + " is not " + t.part + " as it was");
      if (!more) break;
      for (std::size_t c = 0; c < t.header.size(); ++c) {
        if (is[c] == was[c]) continue;
        changes[c].rows.push_back(i);
        changes[c].values.push_back(was[c]);
        changes[c].was.push_back({is[c]});
      }
    }
    for (std::size_t c = 0; c < changes.size(); ++c) {
      if (changes[c].rows.empty()) continue;
      Step& s = *step(t, Step::Kind::set).step;
      s = std::move(changes[c]);
      s.at = s.rows;
      s.columns = {t.header[c]};
      s.position = {c};
    }
    t.from = from;
  }

  // A kept copy a record takes.
  std::string kept(const std::string& from) const {
    if (!from.starts_with("edits/") || !c_.parts.contains(from))
      throw Error("an undo record takes a kept copy that is not there: " + from);
    return from;
  }

  // The manifest keys of a kept fragment (container.md 2.8): every `absent` one removed, the others set.
  void put_keys_back(const std::string& from) {
    const Value fragment = parse_manifest(c_.read(from));
    const auto back = [&](const KeyPath& path, std::optional<Value> value) {
      if (path == KeyPath{"results", "signal"}) signals_ = value ? *value : Value::array();
      keys_back_.emplace_back(path, std::move(value));
    };
    for (std::size_t i = 0; i < fragment.size(); ++i) {
      const std::string& key = fragment.keys()[i];
      const Value& value = fragment.items()[i];
      if (key == "absent") {
        for (const auto& name : value.items()) {
          const std::string& dotted = name.as_string();
          const auto dot = dotted.find('.');
          const std::string head = dotted.substr(0, dot);
          if (dot != std::string::npos && (head == "results" || head == "extensions"))
            back({head, dotted.substr(dot + 1)}, std::nullopt);
          else
            back({dotted}, std::nullopt);
        }
      } else if ((key == "results" || key == "extensions") && value.is_table()) {
        for (std::size_t j = 0; j < value.size(); ++j) back({key, value.keys()[j]}, value.items()[j]);
      } else {
        back({key}, value);
      }
    }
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

  // set_signal's words wait for the last op: only the keys that differ then are named, each once.
  void name_renamed() {
    const Value* section = c_.manifest.find("results");
    const Value* was = section ? section->find("signal") : nullptr;
    const auto entry = [](const Value* signals, const std::string& id) -> const Value* {
      if (signals && signals->is_array())
        for (const auto& e : signals->items())
          if (e.is_table() && e.string_or("id") == id) return &e;
      return nullptr;
    };
    std::set<std::string> said;
    for (const auto& r : renamed_) {
      const Value* before = entry(was, r.signal);
      const Value* after = entry(&signals_, r.signal);
      if (!after) continue;  // a later op removed it
      std::string keys;
      for (const auto& key : r.keys) {
        const Value* a = before ? before->find(key) : nullptr;
        const Value* b = after->find(key);
        if (a && b ? *a == *b : !a && !b) continue;
        if (!said.insert(key + " of " + r.signal).second) continue;
        keys += (keys.empty() ? "" : ", ") + key;
        named_.push_back({{"results", "signal"}, key + " of " + r.signal});
      }
      if (!keys.empty()) ops_[r.op].word = "Changed " + keys + " of " + r.signal;
    }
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
    Cell c;
    try {
      c = to_cell(d, type);
    } catch (const Error&) {
      throw Invalid("a value of " + of + " is not " + type);
    }
    if (c && type == "text") remove_secrets(*c, of);
    return c;
  }

  Op& step(Table& t, Step::Kind kind) {
    if (!t.from.empty()) throw Error("an undo record changes a table another record restores: " + t.part);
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
  // a set_signal: the op it is, and the keys it set
  struct Renamed {
    std::size_t op;
    std::string signal;
    std::vector<std::string> keys;
  };
  std::vector<Renamed> renamed_;
  std::vector<Changed> named_;                            // set_signal's keys, as a meta mark names them
  std::vector<std::pair<KeyPath, std::optional<Value>>> keys_back_;  // an undo's; nullopt: removed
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
  for (const auto i : t.order) {
    if (i >= t.count) row = t.back[i - t.count];
    else if (!rows.next(row)) throw Error(t.part + " is shorter than it was");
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
        case Step::Kind::insert:
          break;
        case Step::Kind::add:
          for (std::size_t a = 0; a < s.added.size(); ++a)
            row.insert(row.begin() + static_cast<std::ptrdiff_t>(s.position[a]), s.added[a][p]);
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
    case Step::Kind::insert:
      out = record("delete", part, ",\"rows\":" + json_rows(s.at));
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

int Plan::write(const fs::path& source, const fs::path& target, const std::string& words, int undoes,
                const Change& change, Form form) {
  name_renamed();
  const Value was = again_manifest(c_);
  Value manifest = was;
  const auto listed = listed_parts(c_);
  for (const auto& [path, value] : keys_back_) {
    if (value) set_at(manifest, path, *value);
    else erase_at(manifest, path);
  }

  // more than half of a table's cells replaced, with its rows and columns as they were: it is kept whole, once. An
  // undo keeps values only.
  for (auto& [id, t] : tables_) {
    if (undoes) break;
    std::size_t replaced = 0;
    for (const auto& [column, rows] : t.replaced) replaced += static_cast<std::size_t>(std::ranges::count(rows, true));
    const std::string kept = "/" + t.part;
    const bool already = std::ranges::any_of(
        c_.parts, [&](const auto& p) { return p.first.starts_with("edits/") && p.first.ends_with(kept); });
    t.whole = !t.resized && !t.reshaped && !already && !t.header.empty() &&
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
      if (t.from.empty()) {
        write_table(c_, w, t, listed);
      } else {
        const auto it = listed.find(t.part);
        const Value entry = it == listed.end() ? Value() : it->second;
        const std::string text = c_.read(t.from);
        t.after = "sha256:" + sha256_hex(text);
        new_parts[t.part] = {text, "text/csv", entry.string_or("role"), entry_extra(entry)};
      }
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
        if (it->second.resized) e.set("rows", static_cast<std::int64_t>(it->second.alive.size()));
        if (auto span = span_of(it->second)) spans.push_back(std::move(*span));
      }
    make_doubles(manifest);

    std::vector<Changed> keys;  // of the fragment
    std::vector<KeyPath> touched = {{"results", "table"}, {"results", "signal"}};
    for (const auto& [path, value] : keys_back_)
      if (std::find(touched.begin(), touched.end(), path) == touched.end()) touched.push_back(path);
    for (const auto& path : touched) {
      const Value* before = find_at(was, path);
      const Value* after = find_at(manifest, path);
      if (before ? !after || !(*before == *after) : after != nullptr) keys.push_back({path, {}});
    }

    // an undo leaves its mark whatever it changes: the mark it names is no longer in force
    if (!undoes && changed_parts.empty() && keys.empty()) {
      w.abort();
      std::error_code ec;
      if (!fs::equivalent(source, target, ec)) write_again(c_, target, was, {}, form);
      return 0;
    }

    bool tables_differ = false;
    for (const auto& [id, t] : tables_) tables_differ = tables_differ || t.differs;
    const bool data = tables_differ || parameters_differ || data_differs(old_signals, signals_);
    const std::string what = undoes ? "undo" : data        ? "data"
                                           : extras_differ ? "parts"
                                                           : "meta";

    std::string summary = words;
    if (summary.empty())
      for (const auto& op : ops_)
        if (!op.word.empty()) summary += (summary.empty() ? "" : "; ") + op.word;

    int number = static_cast<int>(mark_);
    if (what == "meta" && words.empty()) {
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
      if (undoes) mark.set("undoes", static_cast<std::int64_t>(undoes));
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
  for (const auto& op : edit.ops) {
    if (const auto* put = std::get_if<PutPart>(&op); put && is_text(put->type)) {  // an undo's comes back as it was
      PutPart part = *put;
      bool open = false;
      remove_secrets_of_part(part.text, open);
      plan.add(part);
    } else {
      std::visit([&](const auto& o) { plan.add(o); }, op);
    }
  }
  std::string summary = edit.summary;
  remove_secrets(summary, std::string());
  return plan.write(source, target, summary, 0, filled(change), form);
}

int undo_results(const fs::path& source, const fs::path& target, int mark, const Change& change, Form form) {
  const Results r = Results::open(source);
  const Container& c = r.container;
  if (c.stopped) throw Error(source.string() + " is still being written, or stopped: it can't be changed");
  const std::vector<Mark> all = marks(r.manifest());
  if (mark == 0) {
    const auto newest = std::find_if(all.rbegin(), all.rend(),
                                     [](const Mark& m) { return m.in_force && m.what != "undo"; });
    if (newest == all.rend()) throw Conflict("there is nothing to undo");
    mark = newest->n;
  }
  const std::string named = "edit " + std::to_string(mark);
  if (mark < 1 || static_cast<std::size_t>(mark) > all.size()) throw Invalid("there is no " + named);
  const Mark& m = all[static_cast<std::size_t>(mark - 1)];
  if (!m.undoable) {
    if (!m.in_force) throw Conflict(named + " is undone already");
    if (m.what == "subset") throw Conflict("a subset can't be undone: " + named);
    if (!m.entry->is_table() || !m.entry->find("undo")) throw Conflict(named + " kept nothing to undo it with");
    throw Conflict(named + " can't be undone before the edits after it are");
  }
  // every part is as the edit left it
  const Value* parts = m.entry->find("parts");
  const Value* after = m.entry->find("after");
  if (parts) {
    if (!parts->is_array() || !after || !after->is_array() || after->size() != parts->size())
      throw Error(named + " does not say what its parts became");
    for (std::size_t i = 0; i < parts->size(); ++i) {
      const std::string& path = parts->items()[i].as_string();
      const std::string has = c.parts.contains(path) ? part_hash(c, path) : "";
      if (has != after->items()[i].as_string()) throw Conflict(path + " has changed since " + named);
    }
  }

  const std::string records = c.read(m.entry->string_or("undo"));
  Plan plan(r, all.size() + 1);
  for (std::size_t start = 0; start < records.size();) {
    const std::size_t end = std::min(records.find('\n', start), records.size());
    try {
      plan.undo(Json::parse(records.begin() + static_cast<std::ptrdiff_t>(start),
                            records.begin() + static_cast<std::ptrdiff_t>(end)));
    } catch (const Json::exception&) {
      throw Error(m.entry->string_or("undo") + " is not the records of an undo");
    }
    start = end + 1;
  }
  return plan.write(source, target, "Undid " + named, mark, filled(change), form);
}

}  // namespace paperboat::pbr
