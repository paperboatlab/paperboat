#include <paperboat/pbr/convert.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace paperboat::pbr {
namespace {

constexpr std::size_t kPiece = std::size_t{64} << 10;  // of an export, handed on at once

std::string trimmed(std::string_view s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  return std::string(s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1));
}

// ---- Export › CSV ----

// A column asked for: its signal and its place in its table's rows.
struct Wanted {
  std::string id;
  const Value* signal = nullptr;
  std::size_t table = 0, column = 0;  // which of the tables read, and which of its CSV's columns
  bool f64 = false;
};

// A table read row by row, standing on its next row in the range.
struct Source {
  std::string id, part;
  std::unique_ptr<Rows> rows;
  std::size_t time = 0;  // t's column
  Row row;
  double t = 0;
  bool more = false;

  void next(const Export& what) {
    while ((more = rows->next(row))) {
      if (!row[time]) throw Error(part + ", row " + std::to_string(rows->row_number()) + ": t is missing");
      t = parse_double(*row[time]);
      if (std::isnan(t) || (what.from && t < *what.from)) continue;
      more = !what.to || t <= *what.to;  // t never falls: nothing after is in the range
      return;
    }
  }
};

// ---- Import › CSV ----

// The CSV's bytes, without the byte order mark it may begin with.
class Unmarked : public Stream {
 public:
  explicit Unmarked(std::unique_ptr<Stream> in) : in_(std::move(in)) {
    while (held_ < sizeof head_) {
      const std::size_t n = in_->read(head_ + held_, sizeof head_ - held_);
      if (n == 0) break;
      held_ += n;
    }
    if (held_ == sizeof head_ && std::memcmp(head_, "\xEF\xBB\xBF", sizeof head_) == 0) at_ = held_;
  }
  std::size_t read(char* out, std::size_t n) override {
    if (at_ == held_) return in_->read(out, n);
    const std::size_t take = std::min(n, held_ - at_);
    std::memcpy(out, head_ + at_, take);
    at_ += take;
    return take;
  }

 private:
  std::unique_ptr<Stream> in_;
  char head_[3] = {};
  std::size_t held_ = 0, at_ = 0;
};

struct Heading {
  std::string name, unit;
};

// `motor.w (rad/s)` is motor.w in rad/s; a header without `(…)` at its end has no unit.
Heading heading(const std::string& cell) {
  const std::string text = trimmed(cell);
  if (text.ends_with(')'))
    if (const auto open = text.rfind('('); open != std::string::npos) {
      const std::string inside = text.substr(open + 1, text.size() - open - 2);
      const std::string name = trimmed(std::string_view(text).substr(0, open));
      if (inside.find(')') == std::string::npos && !name.empty()) return {name, trimmed(inside)};
    }
  return {text, {}};
}

// Calls `take` with each row that holds anything, and the line it is on.
void each_row(const std::function<std::unique_ptr<Stream>()>& open,
              const std::function<void(const std::vector<std::string>& header)>& head,
              const std::function<void(const Row&, std::size_t line)>& take) {
  Rows rows("the CSV", std::make_unique<Unmarked>(open()));
  head(rows.header());
  Row row;
  while (rows.next_any(row))
    if (std::any_of(row.begin(), row.end(), [](const Cell& c) { return c && !c->empty(); }))
      take(row, rows.row_number());
}

bool reads_as_number(const std::string& text) {
  try {
    (void)parse_double(text);
    return true;
  } catch (const Error&) {
    return false;
  }
}

}  // namespace

void export_csv(const Results& r, const Export& what, const Sink& out) {
  // every column the file has, by its id
  std::map<std::string, const Value*> known;
  std::vector<std::string> all;
  for (const auto* s : r.signals)
    for (const auto& id : element_ids(*s)) {
      known[id] = s;
      all.push_back(id);
    }

  std::vector<Source> sources;
  std::vector<Wanted> wanted;
  std::string unit;
  for (const auto& id : what.signals.empty() ? all : what.signals) {
    const auto found = known.find(id);
    if (found == known.end()) throw Error("no signal " + id);
    Wanted w{id, found->second};
    w.f64 = signal_type(*w.signal) == "f64";
    const std::string table = w.signal->string_or("table");
    w.table = static_cast<std::size_t>(
        std::find_if(sources.begin(), sources.end(), [&](const Source& s) { return s.id == table; }) - sources.begin());
    if (w.table == sources.size()) {
      const Value* entry = r.table(table);
      if (!entry) throw Error("signal " + id + " names no table of the file");
      const std::string in = entry->string_or("unit", "s");
      if (!sources.empty() && in != unit) throw Error("t is in " + unit + " in one table and in " + in + " in another");
      unit = in;
      Source s;
      s.id = table;
      s.part = entry->string_or("part");
      s.rows = std::make_unique<Rows>(what.rows ? what.rows(s.part) : r.container.csv(s.part));
      sources.push_back(std::move(s));
    }
    Source& s = sources[w.table];
    const auto& header = s.rows->header();
    auto column = [&](const std::string& name) {
      const auto at = std::find(header.begin(), header.end(), name);
      if (at == header.end()) throw Error("table " + table + " has no column " + name);
      return static_cast<std::size_t>(at - header.begin());
    };
    w.column = column(id);
    s.time = column("t");
    wanted.push_back(std::move(w));
  }

  Row line = {Cell{"t (" + (unit.empty() ? "s" : unit) + ")"}};
  for (const auto& w : wanted) {
    const std::string id = w.signal->string_or("id");
    std::string label = w.signal->string_or("name", id) + w.id.substr(std::min(id.size(), w.id.size()));
    if (const std::string in = w.signal->string_or("unit"); !in.empty()) label += " (" + in + ")";
    line.push_back(label);
  }
  std::string piece = format_row(line);

  for (auto& s : sources) s.next(what);
  for (;;) {
    bool any = false;
    double t = 0;
    for (const auto& s : sources)
      if (s.more && (!any || s.t < t)) {
        t = s.t;
        any = true;
      }
    if (!any) break;
    line.assign(wanted.size() + 1, std::nullopt);
    line[0] = format_double(t);
    for (std::size_t k = 0; k < wanted.size(); ++k) {
      const Source& s = sources[wanted[k].table];
      if (!s.more || s.t != t) continue;
      const Cell& cell = s.row[wanted[k].column];
      if (cell) line[k + 1] = wanted[k].f64 ? format_double(parse_double(*cell)) : *cell;
    }
    for (auto& s : sources)
      if (s.more && s.t == t) s.next(what);
    piece += format_row(line);
    if (piece.size() >= kPiece) {
      if (!out(piece)) return;
      piece.clear();
    }
  }
  if (!piece.empty()) (void)out(piece);
}

void import_csv(const std::function<std::unique_ptr<Stream>()>& open, const std::filesystem::path& target,
                const Import& options, Form form) {
  struct Column {
    std::string id, unit;
    bool number = true;
  };
  std::vector<Column> columns;
  std::optional<double> first, last;

  // one pass for what each column is and that the times are in order, so that nothing is written of a CSV that is not
  each_row(
      open,
      [&](const std::vector<std::string>& header) {
        if (header.size() < 2) throw Error("a CSV to import needs a time column and another");
        std::set<std::string> taken = {"t"};
        for (std::size_t k = 1; k < header.size(); ++k) {
          Heading h = heading(header[k]);
          if (h.name.empty()) h.name = "c" + std::to_string(k);
          const auto unit = options.units.find(h.name);
          std::string name = h.name;  // a signal's id holds no bracket (results.md)
          std::replace(name.begin(), name.end(), '[', '(');
          std::replace(name.begin(), name.end(), ']', ')');
          std::string id = name;
          for (int n = 2; !taken.insert(id).second; ++n) id = name + "_" + std::to_string(n);
          columns.push_back({id, unit == options.units.end() ? h.unit : unit->second});
        }
      },
      [&](const Row& row, std::size_t line) {
        const std::string at = "row " + std::to_string(line) + ": ";
        const std::string time = row.empty() || !row[0] ? std::string() : trimmed(*row[0]);
        const double t = reads_as_number(time) ? parse_double(time) : std::nan("");
        if (std::isnan(t)) throw Error(at + "the time is not a number");
        if (last && t < *last) throw Error(at + "the time " + format_double(t) + " comes before " + format_double(*last));
        if (!first) first = t;
        last = t;
        for (std::size_t k = 0; k < columns.size(); ++k) {
          const Cell cell = k + 1 < row.size() ? row[k + 1] : Cell{};
          if (columns[k].number && cell && !cell->empty()) columns[k].number = reads_as_number(trimmed(*cell));
        }
      });

  Value manifest, run, table, tables = Value::array(), signals = Value::array();
  if (!options.created.empty()) manifest.set("created", Value::datetime(options.created));
  if (!options.title.empty()) manifest.set("title", options.title);
  if (!options.app.empty()) {
    Value origin;
    origin.set("app", options.app);
    manifest.set("origin", std::move(origin));
  }
  run.set("status", "finished");
  if (first) {
    run.set("start", *first);
    run.set("stop", *last);
  }
  table.set("id", "main");
  table.set("kind", "variable");
  tables.push_back(std::move(table));
  std::vector<std::string> ids = {"t"};
  for (const auto& c : columns) {
    Value s;
    s.set("id", c.id);
    s.set("table", "main");
    if (!c.unit.empty()) s.set("unit", c.unit);
    if (!c.number) s.set("type", "text");
    signals.push_back(std::move(s));
    ids.push_back(c.id);
  }
  Value results;
  results.set("run", std::move(run));
  results.set("table", std::move(tables));
  results.set("signal", std::move(signals));
  manifest.set("results", std::move(results));

  ResultsWriter writer(target, std::move(manifest));
  try {
    auto& out = writer.open_table("main", ids);
    std::vector<Datum> values(ids.size());
    each_row(
        open, [](const std::vector<std::string>&) {},
        [&](const Row& row, std::size_t) {
          values[0] = parse_double(trimmed(*row[0]));
          for (std::size_t k = 0; k < columns.size(); ++k) {
            const Cell cell = k + 1 < row.size() ? row[k + 1] : Cell{};
            if (!cell || cell->empty()) values[k + 1] = std::monostate{};
            else if (columns[k].number) values[k + 1] = parse_double(trimmed(*cell));
            else values[k + 1] = *cell;
          }
          out.append(values);
        });
    writer.close(form);
  } catch (...) {
    writer.abort();
    throw;
  }
}

}  // namespace paperboat::pbr
