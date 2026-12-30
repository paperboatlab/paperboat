#include <paperboat/pbr/convert.hpp>

#include "internal.hpp"

#include <miniz.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <tuple>

namespace paperboat::pbr {
namespace {

constexpr std::size_t kPiece = std::size_t{64} << 10;  // of an export, handed on at once

std::string trimmed(std::string_view s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  return std::string(s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1));
}

bool reads_as_number(const std::string& text) {
  try {
    (void)parse_double(text);
    return true;
  } catch (const Error&) {
    return false;
  }
}

// ---- what an export reads ----

// A column asked for.
struct Wanted {
  std::string id, table, type;
  const Value* signal = nullptr;
};

// The columns of `ids`, or every one the file has, in the order of its signals.
std::vector<Wanted> wanted_of(const Results& r, const std::vector<std::string>& ids) {
  std::map<std::string, const Value*> known;
  std::vector<std::string> all;
  for (const auto* s : r.signals)
    for (const auto& id : element_ids(*s)) {
      known[id] = s;
      all.push_back(id);
    }
  std::vector<std::string> asked;
  for (const auto& id : ids.empty() ? all : ids) {
    if (known.contains(id)) asked.push_back(id);
    else if (const Value* whole = r.signal(id))  // a signal of a shape: its every element
      for (auto& e : element_ids(*whole)) asked.push_back(std::move(e));
    else throw Error("no signal " + id);
  }
  std::vector<Wanted> out;
  std::set<std::string> taken;
  for (const auto& id : asked) {
    if (!taken.insert(id).second) continue;
    const Value& signal = *known.at(id);
    out.push_back({id, signal.string_or("table"), signal_type(signal), &signal});
  }
  return out;
}

const Value& table_of(const Results& r, const Wanted& w) {
  const Value* t = r.table(w.table);
  if (!t) throw Error("signal " + w.id + " names no table of the file");
  return *t;
}

// A table's rows in the range, one after the other, with the columns asked of it.
class Reading {
 public:
  Reading(const Results& r, const Export& what, const Value& table, const std::vector<std::string>& columns)
      : what_(what), part_(table.string_or("part")), rows_(what.rows ? what.rows(part_) : r.container.csv(part_)) {
    const auto at = places(rows_.header());
    auto place = [&](const std::string& name) {
      const auto it = at.find(name);
      if (it == at.end()) throw Error("table " + table.string_or("id") + " has no column " + name);
      return it->second;
    };
    time_ = place("t");
    for (const auto& c : columns) places_.push_back(place(c));
  }
  bool next() {
    while (rows_.next(row_)) {
      if (!row_[time_]) throw Error(part_ + ", row " + std::to_string(rows_.row_number()) + ": t is missing");
      t = parse_double(*row_[time_]);
      if (std::isnan(t) || (what_.from && t < *what_.from)) continue;
      return !what_.to || t <= *what_.to;  // t never falls: nothing after is in the range
    }
    return false;
  }
  const Cell& cell(std::size_t k) const { return row_[places_[k]]; }
  double t = 0;

 private:
  const Export& what_;
  std::string part_;
  Rows rows_;
  Row row_;
  std::size_t time_ = 0;
  std::vector<std::size_t> places_;
};

// ---- Export › MAT: MATLAB 7, level 5 with each variable compressed ----

constexpr std::uint32_t kInt8 = 1, kUint16 = 4, kInt32 = 5, kUint32 = 6, kDouble = 9, kMatrix = 14, kCompressed = 15, kUtf8 = 16;
constexpr std::uint32_t kStructClass = 2, kCharClass = 4, kDoubleClass = 6;
constexpr std::uint64_t kMatBytes = (std::uint64_t{1} << 31) - 1;  // what a variable may be
constexpr std::uint64_t kBatchBytes = std::uint64_t{256} << 20;    // the samples held at once

void put32(std::string& out, std::uint32_t x) {
  for (int k = 0; k < 4; ++k) out.push_back(static_cast<char>((x >> (8 * k)) & 0xFF));
}

std::string tag(std::uint32_t type, std::uint64_t bytes) {
  std::string out;
  put32(out, type);
  put32(out, static_cast<std::uint32_t>(bytes));
  return out;
}

// A data element: its tag, its data and the padding to 8 bytes; 4 bytes or fewer sit inside the tag.
std::string element(std::uint32_t type, std::string data) {
  if (data.size() <= 4) {
    std::string out;
    put32(out, type | (static_cast<std::uint32_t>(data.size()) << 16));
    data.resize(4, '\0');
    return out + data;
  }
  const std::size_t size = data.size();
  data.resize((size + 7) / 8 * 8, '\0');
  return tag(type, size) + data;
}

// A matrix's first three elements: its class, its size and its name.
std::string matrix_head(std::uint32_t kind, std::uint32_t rows, std::uint32_t cols, std::string_view name) {
  std::string flags, dims;
  put32(flags, kind);
  put32(flags, 0);
  put32(dims, rows);
  put32(dims, cols);
  return element(kUint32, flags) + element(kInt32, dims) + element(kInt8, std::string(name));
}

std::string matrix(const std::string& body) { return tag(kMatrix, body.size()) + body; }

// UTF-8 as the UTF-16 a MATLAB char holds, little-endian.
std::string utf16(std::string_view text) {
  std::string out;
  auto unit = [&](std::uint32_t u) {
    out.push_back(static_cast<char>(u & 0xFF));
    out.push_back(static_cast<char>((u >> 8) & 0xFF));
  };
  for (std::size_t i = 0; i < text.size();) {
    const auto b = static_cast<unsigned char>(text[i]);
    const std::size_t n = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2
                                     : (b & 0xF0) == 0xE0   ? 3
                                                            : 4;
    std::uint32_t c = n == 1 ? b : b & (0xFFu >> (n + 1));
    for (std::size_t k = 1; k < n && i + k < text.size(); ++k)
      c = (c << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
    i += n;
    if (c < 0x10000) {
      unit(c);
    } else {
      unit(0xD800 + ((c - 0x10000) >> 10));
      unit(0xDC00 + ((c - 0x10000) & 0x3FF));
    }
  }
  return out;
}

// A char row of `text`, its size in UTF-16 units. The data is those units, as MATLAB writes its own; past ASCII it is
// UTF-8, since SciPy keeps only the low byte of a unit (a character of two units stays as units, which only they count).
std::string char_matrix(std::string_view name, std::string_view text) {
  const std::string units = utf16(text);
  const auto n = static_cast<std::uint32_t>(units.size() / 2);
  bool ascii = true, pairs = false;
  for (const char c : text) {
    ascii = ascii && static_cast<unsigned char>(c) < 0x80;
    pairs = pairs || static_cast<unsigned char>(c) >= 0xF0;
  }
  return matrix(matrix_head(kCharClass, n ? 1 : 0, n, name) +
                (ascii || pairs ? element(kUint16, units) : element(kUtf8, std::string(text))));
}

// A variable's bytes, compressed as they come.
class Deflated {
 public:
  Deflated() {
    if (mz_deflateInit2(&z_, MZ_DEFAULT_LEVEL, MZ_DEFLATED, MZ_DEFAULT_WINDOW_BITS, 9, MZ_DEFAULT_STRATEGY) != MZ_OK)
      throw Error("cannot deflate");
  }
  Deflated(const Deflated&) = delete;
  Deflated& operator=(const Deflated&) = delete;
  ~Deflated() { mz_deflateEnd(&z_); }
  void add(std::string_view data) { run(data, MZ_NO_FLUSH); }
  // the compressed element whole, its tag first
  std::string finish() {
    run({}, MZ_FINISH);
    return tag(kCompressed, out_.size()) + out_;
  }

 private:
  void run(std::string_view data, int flush) {
    z_.next_in = reinterpret_cast<const unsigned char*>(data.data());
    z_.avail_in = static_cast<unsigned int>(data.size());
    unsigned char piece[1 << 15];
    for (;;) {
      z_.next_out = piece;
      z_.avail_out = sizeof piece;
      const int r = mz_deflate(&z_, flush);
      if (r != MZ_OK && r != MZ_STREAM_END && r != MZ_BUF_ERROR) throw Error("cannot deflate");
      out_.append(reinterpret_cast<const char*>(piece), sizeof piece - z_.avail_out);
      if (r == MZ_STREAM_END || (flush == MZ_NO_FLUSH && z_.avail_in == 0 && z_.avail_out > 0)) return;
    }
  }
  mz_stream z_{};
  std::string out_;
};

// The bytes of a column of `n` doubles as a matrix with no name, its tag included.
std::uint64_t column_bytes(std::uint64_t n) {
  return 8 + matrix_head(kDoubleClass, 0, 1, {}).size() + 8 + 8 * n;
}

void add_column(Deflated& into, const std::vector<double>& values) {
  const auto n = static_cast<std::uint32_t>(values.size());
  into.add(tag(kMatrix, column_bytes(n) - 8) + matrix_head(kDoubleClass, n, 1, {}));
  if (n == 0) {
    into.add(element(kDouble, {}));
    return;
  }
  into.add(tag(kDouble, 8 * std::uint64_t{n}));
  std::string piece;
  for (const double x : values) {
    const auto bits = std::bit_cast<std::uint64_t>(x);
    for (int k = 0; k < 8; ++k) piece.push_back(static_cast<char>((bits >> (8 * k)) & 0xFF));
    if (piece.size() >= kPiece) {
      into.add(piece);
      piece.clear();
    }
  }
  into.add(piece);
}

// A struct's first elements: itself of one, and its fields' names.
std::string struct_head(std::string_view name, const std::vector<std::string>& fields) {
  std::size_t width = 1;
  for (const auto& f : fields) width = std::max(width, f.size() + 1);
  std::string names(width * fields.size(), '\0'), each;
  for (std::size_t i = 0; i < fields.size(); ++i) names.replace(i * width, fields[i].size(), fields[i]);
  put32(each, static_cast<std::uint32_t>(width));
  return matrix_head(kStructClass, 1, 1, name) + element(kInt32, each) + element(kInt8, names);
}

// A MATLAB name of any text, as `matlab.lang.makeValidName` makes one: whitespace dropped (the letter after it
// capitalized), every other character that is no letter, digit or _ an _, an x before what starts with no letter, at
// most 63 characters; `taken` keeps them apart (_2, _3, …).
std::string mat_name(const std::string& text, std::set<std::string>& taken) {
  std::string base;
  bool gap = false;
  for (const char ch : trimmed(text)) {
    const auto c = static_cast<unsigned char>(ch);
    if (std::isspace(c)) {
      gap = true;
      continue;
    }
    if ((c & 0xC0) == 0x80) continue;  // the rest of a character that is not ASCII, already an _
    const bool word = c < 0x80 && (std::isalnum(c) || c == '_');
    base.push_back(!word ? '_' : gap ? static_cast<char>(std::toupper(c))
                                     : ch);
    gap = false;
  }
  if (base.empty() || !std::isalpha(static_cast<unsigned char>(base[0]))) base.insert(base.begin(), 'x');
  base.resize(std::min<std::size_t>(base.size(), 63));
  std::string name = base;
  for (int k = 2; !taken.insert(name).second; ++k) {
    const std::string end = "_" + std::to_string(k);
    name = base.substr(0, 63 - end.size()) + end;
  }
  return name;
}

double number_in(const Cell& cell, const std::string& type) {
  if (!cell) return std::nan("");
  if (type == "i64") return static_cast<double>(parse_i64(*cell));
  if (type == "bool") return parse_bool(*cell) ? 1.0 : 0.0;
  return parse_double(*cell);
}

// The parameters as one struct: a number where the value is one, else its text.
std::string parameters_variable(const Results& r) {
  std::set<std::string> taken;
  std::vector<std::string> fields, values;
  for (const auto& p : r.parameters()) {
    const auto* text = std::get_if<std::string>(&p.value);
    if (!p.name || !text) continue;
    fields.push_back(mat_name(*p.name, taken));
    if (p.type != "text" && reads_as_number(*text)) {
      std::string x;
      const auto bits = std::bit_cast<std::uint64_t>(p.type == "bool" ? (*text == "1" ? 1.0 : 0.0) : parse_double(*text));
      for (int k = 0; k < 8; ++k) x.push_back(static_cast<char>((bits >> (8 * k)) & 0xFF));
      values.push_back(matrix(matrix_head(kDoubleClass, 1, 1, {}) + element(kDouble, x)));
    } else {
      values.push_back(char_matrix({}, *text));
    }
  }
  if (fields.empty()) return {};
  std::string body = struct_head("parameters", fields);
  for (const auto& v : values) body += v;
  if (body.size() > kMatBytes) throw Error("the parameters are too many for a MAT v7 file");
  Deflated z;
  z.add(matrix(body));
  return z.finish();
}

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
    std::size_t take = 0;
    if (at_ == held_) {
      take = in_->read(out, n);
    } else {
      take = std::min(n, held_ - at_);
      std::memcpy(out, head_ + at_, take);
      at_ += take;
    }
    given_ += take;
    return take;
  }
  std::uint64_t given() const { return given_; }

 private:
  std::unique_ptr<Stream> in_;
  char head_[3] = {};
  std::size_t held_ = 0, at_ = 0;
  std::uint64_t given_ = 0;
};

struct Heading {
  std::string name, unit;
};

// The units Paperboat knows by name: those a plot converts between (the kit's src/plot/resultsplot/units.ts, whose
// CSV reader has this rule too).
constexpr std::string_view kUnits[] = {"rad/s", "rpm", "deg/s", "Hz", "rad", "deg", "m/s", "km/h", "m", "mm", "km", "s",
                                       "ms", "min", "h", "K", "degC", "Pa", "kPa", "bar", "W", "kW", "J", "kJ", "Wh",
                                       "A", "mA", "V", "mV", "kV", "N", "kN", "N.m", "kN.m", "kg", "g", "%"};

// Whether `in` of a heading's `[in]` is a unit: it has a letter, %, ° or Ω (so `x[1]` and `T [1]` are names), and it
// stands after a space or is one Paperboat knows (so `x[i]` is a name too).
bool bracket_unit(std::string_view in, bool spaced) {
  const bool worded = std::any_of(in.begin(), in.end(), [](unsigned char c) { return std::isalpha(c) || c == '%'; }) ||
                      std::ranges::any_of(std::array<std::string_view, 3>{"\u00B0", "\u03A9", "\u2126"},  // ° Ω and the ohm sign
                                          [&](std::string_view sign) { return in.find(sign) != std::string_view::npos; });
  return worded && (spaced || std::ranges::find(kUnits, in) != std::end(kUnits));
}

// `motor.w (rad/s)` and `motor.w [rad/s]` are motor.w in rad/s; a header with neither at its end has no unit.
Heading heading(const std::string& cell) {
  const std::string text = trimmed(cell);
  const bool square = text.ends_with(']');
  if (square || text.ends_with(')'))
    if (const auto open = text.rfind(square ? '[' : '('); open != std::string::npos) {
      const std::string inside = text.substr(open + 1, text.size() - open - 2), unit = trimmed(inside);
      const std::string name = trimmed(std::string_view(text).substr(0, open));
      if (inside.find(square ? ']' : ')') == std::string::npos && !name.empty() &&
          (!square || bracket_unit(unit, name.size() < open)))
        return {name, unit};
    }
  return {text, {}};
}

// Calls `take` with each row that holds anything, and the line it is on.
std::uint64_t each_row(const std::function<std::unique_ptr<Stream>()>& open,
                       const std::function<void(const std::vector<std::string>& header)>& head,
                       const std::function<void(const Row&, std::size_t line)>& take) {
  auto bytes = std::make_unique<Unmarked>(open());
  const Unmarked& file = *bytes;
  Rows rows("the CSV", std::move(bytes));
  head(rows.header());
  Row row;
  while (rows.next_any(row))
    if (std::any_of(row.begin(), row.end(), [](const Cell& c) { return c && !c->empty(); }))
      take(row, rows.row_number());
  return file.given();
}

// `R[2,3]` as its base and indices; none for a name without a trailing index.
std::optional<std::pair<std::string, std::vector<std::int64_t>>> indexed(const std::string& name) {
  if (!name.ends_with(']')) return std::nullopt;
  const auto open = name.rfind('[');
  if (open == std::string::npos || open == 0) return std::nullopt;
  std::string_view inside = std::string_view(name).substr(open + 1, name.size() - open - 2);
  std::vector<std::int64_t> at;
  for (;;) {
    const auto comma = inside.find(',');
    const std::string part = trimmed(inside.substr(0, comma));
    std::int64_t i = 0;
    const auto r = std::from_chars(part.data(), part.data() + part.size(), i);
    if (r.ec != std::errc() || r.ptr != part.data() + part.size() || i < 1) return std::nullopt;
    at.push_back(i);
    if (comma == std::string_view::npos) break;
    inside.remove_prefix(comma + 1);
  }
  return std::pair{name.substr(0, open), at};
}

}  // namespace

std::vector<ImportedSignal> imported_signals(const std::vector<Imported>& columns) {
  // the columns that may be elements, by what their signal would be: each one's index to its column, row-major
  using Key = std::tuple<std::string, std::string, std::string, std::string, std::size_t>;
  std::map<Key, std::map<std::vector<std::int64_t>, std::size_t>> blocks;
  std::vector<const Key*> block_of(columns.size(), nullptr);
  std::set<Key> twice;
  for (std::size_t i = 0; i < columns.size(); ++i)
    if (const auto x = indexed(columns[i].name)) {
      const auto block =
          blocks.try_emplace({x->first, columns[i].unit, columns[i].type, columns[i].table, x->second.size()}).first;
      if (!block->second.emplace(x->second, i).second) twice.insert(block->first);
      block_of[i] = &block->first;
    }

  std::vector<ImportedSignal> out;
  std::set<std::string> taken = {"t"};
  std::vector<bool> done(columns.size(), false);
  for (std::size_t i = 0; i < columns.size(); ++i) {
    if (done[i]) continue;
    ImportedSignal s;
    std::string source = columns[i].name;
    s.columns = {i};
    if (block_of[i] && !twice.contains(*block_of[i])) {
      const auto& block = blocks.at(*block_of[i]);
      std::vector<std::int64_t> shape(std::get<4>(*block_of[i]), 0);
      for (const auto& [at, column] : block)
        for (std::size_t d = 0; d < shape.size(); ++d) shape[d] = std::max(shape[d], at[d]);
      // whole: as many elements as its shape says (their indices being different, that is each of them)
      std::uint64_t elements = 1;
      for (const auto n : shape)
        elements = static_cast<std::uint64_t>(n) > block.size() ? block.size() + 1 : elements * static_cast<std::uint64_t>(n);
      if (elements == block.size()) {
        source = std::get<0>(*block_of[i]);
        s.shape = shape;
        s.columns.clear();
        for (const auto& [at, column] : block) s.columns.push_back(column);
      }
    }
    for (const auto column : s.columns) done[column] = true;
    std::string id = source;  // a signal's id holds no bracket (results.md)
    std::replace(id.begin(), id.end(), '[', '(');
    std::replace(id.begin(), id.end(), ']', ')');
    if (id != source) s.name = source;
    s.id = id;
    for (int n = 2; !taken.insert(s.id).second; ++n) s.id = id + "_" + std::to_string(n);
    out.push_back(std::move(s));
  }
  return out;
}

Value signal_entry(const ImportedSignal& signal, const Imported& of) {
  Value out;
  out.set("id", signal.id);
  out.set("table", of.table);
  if (!signal.name.empty()) out.set("name", signal.name);
  if (!of.unit.empty()) out.set("unit", of.unit);
  if (!of.type.empty()) out.set("type", of.type);
  if (!signal.shape.empty()) {
    std::vector<Value> shape(signal.shape.begin(), signal.shape.end());
    out.set("shape", Value::array(std::move(shape)));
  }
  return out;
}

void export_csv(const Results& r, const Export& what, const Sink& out) {
  const std::vector<Wanted> wanted = wanted_of(r, what.signals);
  // the tables they are on, each read once: its columns asked, and each one's place in the row
  struct Source {
    std::string id;
    std::vector<std::string> columns;
    std::vector<std::size_t> into;
    std::unique_ptr<Reading> rows;
    bool more = false;
  };
  std::vector<Source> sources;
  std::string unit;
  for (std::size_t k = 0; k < wanted.size(); ++k) {
    const std::string in = table_of(r, wanted[k]).string_or("unit", "s");
    if (k > 0 && in != unit) throw Error("t is in " + unit + " in one table and in " + in + " in another");
    unit = in;
    auto s = std::find_if(sources.begin(), sources.end(), [&](const Source& x) { return x.id == wanted[k].table; });
    if (s == sources.end()) {
      sources.push_back({});
      s = std::prev(sources.end());
      s->id = wanted[k].table;
    }
    s->columns.push_back(wanted[k].id);
    s->into.push_back(k + 1);
  }
  for (auto& s : sources) {
    s.rows = std::make_unique<Reading>(r, what, *r.table(s.id), s.columns);
    s.more = s.rows->next();
  }

  Row line = {Cell{"t (" + (unit.empty() ? "s" : unit) + ")"}};
  for (const auto& w : wanted) {
    const std::string id = w.signal->string_or("id");
    std::string label = w.signal->string_or("name", id) + w.id.substr(std::min(id.size(), w.id.size()));
    if (const std::string in = w.signal->string_or("unit"); !in.empty()) label += " (" + in + ")";
    line.push_back(label);
  }
  // the header goes by itself: a sink that stops there knows the signals and their tables are right
  if (!out(format_row(line))) return;
  std::string piece;

  for (;;) {
    bool any = false;
    double t = 0;
    for (const auto& s : sources)
      if (s.more && (!any || s.rows->t < t)) {
        t = s.rows->t;
        any = true;
      }
    if (!any) break;
    line.assign(wanted.size() + 1, std::nullopt);
    line[0] = format_double(t);
    for (auto& s : sources) {
      if (!s.more || s.rows->t != t) continue;
      for (std::size_t k = 0; k < s.into.size(); ++k)
        if (const Cell& cell = s.rows->cell(k); cell)
          line[s.into[k]] = wanted[s.into[k] - 1].type == "f64" ? format_double(parse_double(*cell)) : *cell;
      s.more = s.rows->next();
    }
    piece += format_row(line);
    if (piece.size() >= kPiece) {
      if (!out(piece)) return;
      piece.clear();
    }
  }
  if (!piece.empty()) (void)out(piece);
}

void export_mat(const Results& r, const Export& what, const Sink& out) {
  std::vector<Wanted> wanted = wanted_of(r, what.signals);
  if (what.signals.empty()) std::erase_if(wanted, [](const Wanted& w) { return w.type == "text"; });
  for (const auto& w : wanted)
    if (w.type == "text") throw Error(w.id + " is text: a MAT file's signals are numbers");

  const std::string when = what.created.empty() ? now_utc() : what.created;
  std::string head = "MATLAB 5.0 MAT-file, Platform: paperboat, Created on: " + when;
  head.resize(116, ' ');
  head.append(8, '\0');                    // no subsystem data
  head += std::string("\x00\x01IM", 4);  // version 0x0100, little-endian
  if (!out(head)) return;

  std::set<std::string> taken = {"parameters"};
  // Each table's rows once it was read: one being written, or left so, doesn't say them, and 8 columns at a time would
  // read a table of 100 000 columns 12 500 times (#1157).
  std::map<std::string, std::uint64_t> counted;
  for (std::size_t i = 0; i < wanted.size();) {
    // the columns of one table that follow one another, as many as are held at once
    const Value& table = table_of(r, wanted[i]);
    const Value* rows = table.find("rows");
    std::uint64_t each = rows && rows->is_integer() ? static_cast<std::uint64_t>(std::max<std::int64_t>(rows->as_int(), 0)) : 0;
    if (const auto it = counted.find(wanted[i].table); it != counted.end()) each = it->second;
    const std::size_t most = each ? static_cast<std::size_t>(std::max<std::uint64_t>(kBatchBytes / (8 * each), 2) - 1) : 8;
    std::vector<std::string> columns;
    for (std::size_t k = i; k < wanted.size() && columns.size() < most && wanted[k].table == wanted[i].table; ++k)
      columns.push_back(wanted[k].id);

    std::vector<double> time;
    std::vector<std::vector<double>> values(columns.size());
    Reading reading(r, what, table, columns);
    while (reading.next()) {
      time.push_back(reading.t);
      for (std::size_t k = 0; k < columns.size(); ++k) values[k].push_back(number_in(reading.cell(k), wanted[i + k].type));
      if (16 * std::uint64_t{time.size()} > kMatBytes - 1024)
        throw Error("table " + wanted[i].table + " is too long for a MAT v7 file: ask for a shorter range");
    }
    counted[wanted[i].table] = std::max<std::uint64_t>(time.size(), 1);
    for (std::size_t k = 0; k < columns.size(); ++k) {
      const Wanted& w = wanted[i + k];
      const std::string unit = char_matrix({}, w.signal->string_or("unit"));
      const std::string start = struct_head(mat_name(w.id, taken), {"time", "values", "unit"});
      Deflated z;
      z.add(tag(kMatrix, start.size() + 2 * column_bytes(time.size()) + unit.size()) + start);
      add_column(z, time);
      add_column(z, values[k]);
      z.add(unit);
      if (!out(z.finish())) return;
      std::vector<double>().swap(values[k]);
    }
    i += columns.size();
  }
  if (const std::string p = parameters_variable(r); !p.empty()) (void)out(p);
}

void import_csv(const std::function<std::unique_ptr<Stream>()>& open, const std::filesystem::path& target,
                const Import& options, Form form) {
  struct Read {
    std::string id, unit;  // id: its header's name
    bool number = true;
  };
  std::vector<Read> columns;
  std::optional<double> first, last;
  std::size_t end = 0;  // the line of the first pass's last row
  // A row's time: a number, and not before the row above. Asked in both passes, as a file that is read where it is may
  // change between them.
  std::optional<double> above;
  const auto time_of = [&above](const Row& row, std::size_t line) {
    const std::string at = "row " + std::to_string(line) + ": ";
    const std::string time = row.empty() || !row[0] ? std::string() : trimmed(*row[0]);
    const double t = reads_as_number(time) ? parse_double(time) : std::nan("");
    if (std::isnan(t)) throw Error(at + "the time is not a number");
    if (above && t < *above) throw Error(at + "the time " + format_double(t) + " comes before " + format_double(*above));
    above = t;
    return t;
  };

  // one pass for what each column is and that the times are in order, so that nothing is written of a CSV that is not
  const std::uint64_t size = each_row(
      open,
      [&](const std::vector<std::string>& header) {
        if (header.size() < 2) throw Error("a CSV to import needs a time column and another");
        for (std::size_t k = 1; k < header.size(); ++k) {
          Heading h = heading(header[k]);
          if (h.name.empty()) h.name = "c" + std::to_string(k);
          const auto unit = options.units.find(h.name);
          columns.push_back({h.name, unit == options.units.end() ? h.unit : unit->second});
        }
      },
      [&](const Row& row, std::size_t line) {
        const double t = time_of(row, line);
        if (!first) first = t;
        last = t;
        end = line;
        for (std::size_t k = 0; k < columns.size(); ++k) {
          const Cell cell = k + 1 < row.size() ? row[k + 1] : Cell{};
          if (columns[k].number && cell && !cell->empty()) columns[k].number = reads_as_number(trimmed(*cell));
        }
      });

  std::vector<Imported> given;
  for (const auto& col : columns) given.push_back({col.id, col.unit, col.number ? "" : "text", "main"});
  std::vector<std::size_t> order;  // the CSV's columns as the table has them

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
  for (const auto& made : imported_signals(given)) {
    Value s = signal_entry(made, given[made.columns.front()]);
    for (auto& id : element_ids(s)) ids.push_back(std::move(id));
    order.insert(order.end(), made.columns.begin(), made.columns.end());
    signals.push_back(std::move(s));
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
    above.reset();
    const std::uint64_t again = each_row(
        open, [](const std::vector<std::string>&) {},
        [&](const Row& row, std::size_t line) {
          if (line > end) return;  // added since the first pass
          values[0] = time_of(row, line);
          for (std::size_t k = 0; k < order.size(); ++k) {
            const std::size_t from = order[k];
            const Cell cell = from + 1 < row.size() ? row[from + 1] : Cell{};
            if (!cell || cell->empty()) values[k + 1] = std::monostate{};
            else if (columns[from].number) values[k + 1] = parse_double(trimmed(*cell));
            else values[k + 1] = *cell;
          }
          out.append(values);
        });
    // shorter now, so rows are missing or the last one is cut
    if (again < size) throw Error("the file changed while it was read");
    writer.close(form);
  } catch (...) {
    writer.abort();
    throw;
  }
}

}  // namespace paperboat::pbr
