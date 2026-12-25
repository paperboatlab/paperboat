// Import › MAT: the results file OpenModelica and Dymola write (`dsres`: MATLAB v4 with Aclass "Atrajectory"), and
// OpenModelica's `_init.xml` beside it, as a .pbr (docs/pbr/api.md 2.5). Both are a stranger's bytes: every size is
// checked before it is used.
#include <paperboat/pbr/convert.hpp>

#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <set>

namespace paperboat::pbr {
namespace {

// ---- MATLAB v4 ----

struct Matrix {
  std::uint64_t rows = 0, cols = 0;
  std::size_t at = 0;  // of its values, column by column
  int precision = 0;   // 0 double, 1 single, 2 int32, 3 int16, 4 uint16, 5 uint8
  bool big = false;
};

constexpr std::size_t kSize[] = {8, 4, 4, 2, 2, 1};

template <typename T>
T raw(std::string_view bytes, std::size_t at, bool big) {
  char b[sizeof(T)];
  std::memcpy(b, bytes.data() + at, sizeof(T));
  if (big != (std::endian::native == std::endian::big)) std::reverse(b, b + sizeof(T));
  T out;
  std::memcpy(&out, b, sizeof(T));
  return out;
}

// A single as the shortest decimal that reads back as it (0.1f is 0.1, not 0.10000000149…): what it meant.
double meant(float x) {
  if (!std::isfinite(x) || x == 0) return x;
  char buf[32];
  const auto r = std::to_chars(buf, buf + sizeof buf, x);
  return parse_double(std::string_view(buf, static_cast<std::size_t>(r.ptr - buf)));
}

class Mat {
 public:
  explicit Mat(std::string_view bytes) : bytes_(bytes) {
    std::size_t at = 0;
    while (at + 20 <= bytes.size()) {
      // the header's first word says the byte order by being too large in the other one
      auto type = raw<std::int32_t>(bytes, at, false);
      const bool big = type < 0 || type > 4052;
      if (big) type = raw<std::int32_t>(bytes, at, true);
      const auto rows = raw<std::int32_t>(bytes, at + 4, big), cols = raw<std::int32_t>(bytes, at + 8, big);
      const auto imaginary = raw<std::int32_t>(bytes, at + 12, big), length = raw<std::int32_t>(bytes, at + 16, big);
      const int precision = type / 10 % 10;
      const std::string where = "not a MATLAB v4 file at byte " + std::to_string(at);
      if (type < 0 || type / 100 % 10 != 0 || precision > 5 || type % 10 > 1 || rows < 0 || cols < 0 || length < 1 ||
          length > 1024)
        throw Error(where);
      at += 20;
      if (static_cast<std::size_t>(length) > bytes.size() - at) throw Error(where);
      const std::string name(bytes.substr(at, static_cast<std::size_t>(length) - 1));
      at += static_cast<std::size_t>(length);
      Matrix m{static_cast<std::uint64_t>(rows), static_cast<std::uint64_t>(cols), at, precision, big};
      const std::uint64_t each = kSize[precision] * (imaginary ? 2u : 1u);
      if (m.rows * m.cols > (bytes.size() - at) / each) throw Error(name + " is cut short");
      at += static_cast<std::size_t>(m.rows * m.cols * each);
      matrices_[name] = m;
    }
  }

  const Matrix* find(const std::string& name) const {
    const auto it = matrices_.find(name);
    return it == matrices_.end() ? nullptr : &it->second;
  }

  double get(const Matrix& m, std::uint64_t row, std::uint64_t col) const {
    const std::size_t at = m.at + static_cast<std::size_t>((col * m.rows + row) * kSize[m.precision]);
    switch (m.precision) {
      case 0: return raw<double>(bytes_, at, m.big);
      case 1: return meant(raw<float>(bytes_, at, m.big));
      case 2: return raw<std::int32_t>(bytes_, at, m.big);
      case 3: return raw<std::int16_t>(bytes_, at, m.big);
      case 4: return raw<std::uint16_t>(bytes_, at, m.big);
      default: return static_cast<unsigned char>(bytes_[at]);
    }
  }

  // The texts of a char matrix, one for each variable; `transposed` (binTrans): each text a column.
  std::vector<std::string> texts(const std::string& name, bool transposed) const {
    std::vector<std::string> out;
    const Matrix* m = find(name);
    if (!m) return out;
    const std::uint64_t count = transposed ? m->cols : m->rows, length = transposed ? m->rows : m->cols;
    for (std::uint64_t i = 0; i < count; ++i) {
      std::string s;
      for (std::uint64_t k = 0; k < length; ++k) {
        const double c = transposed ? get(*m, k, i) : get(*m, i, k);
        if (c > 0 && c < 256) s.push_back(static_cast<char>(static_cast<unsigned char>(c)));
      }
      s.erase(s.find_last_not_of(' ') + 1);
      if (!is_utf8(s)) {  // bytes of another encoding: each as its Latin-1 character
        std::string latin;
        for (const char ch : s) {
          const auto c = static_cast<unsigned char>(ch);
          if (c < 0x80) {
            latin.push_back(ch);
          } else {
            latin.push_back(static_cast<char>(0xC0 | (c >> 6)));
            latin.push_back(static_cast<char>(0x80 | (c & 0x3F)));
          }
        }
        s = latin;
      }
      out.push_back(std::move(s));
    }
    return out;
  }

 private:
  std::string_view bytes_;
  std::map<std::string, Matrix> matrices_;
};

std::string trimmed(std::string_view s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  return std::string(s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1));
}

// ---- the dsres file ----

struct Variable {
  std::string name, description, unit, display;
  int matrix = 0;            // 1 data_1 (constants), 2 data_2 (over time), 0 the time itself
  std::uint64_t column = 0;  // in that matrix
  bool negated = false;      // stored as the negation of that column: an alias
};

// A description's unit, in brackets at its end: `Speed [rad/s]`, `[V|mV]` with a display unit after the unit.
void unit_of(const std::string& text, Variable& v) {
  v.description = text;
  const std::string s = trimmed(text);
  if (!s.ends_with(']')) return;
  const std::size_t close = s.size() - 1;
  const auto before = close == 0 ? std::string::npos : s.rfind(']', close - 1);
  const auto open = s.find('[', before == std::string::npos ? 0 : before + 1);
  if (open == std::string::npos || open >= close) return;
  const std::string inside = s.substr(open + 1, close - open - 1);
  const auto bar = inside.find('|');
  v.unit = trimmed(std::string_view(inside).substr(0, bar));
  if (bar != std::string::npos) v.display = trimmed(std::string_view(inside).substr(bar + 1));
  v.description = trimmed(std::string_view(s).substr(0, open));
}

struct Dsres {
  std::vector<Variable> variables;
  Matrix data1, data2;
  bool transposed = false;
  std::uint64_t times = 0;
};

Dsres read_dsres(const Mat& mat) {
  const auto aclass = mat.texts("Aclass", false);
  if (aclass.empty() || aclass[0] != "Atrajectory") throw Error("not a dsres results file (no Atrajectory in Aclass)");
  Dsres out;
  out.transposed = aclass.size() > 3 && aclass[3] == "binTrans";
  const auto names = mat.texts("name", out.transposed);
  const auto descriptions = mat.texts("description", out.transposed);
  const Matrix* info = mat.find("dataInfo");
  if (!info) throw Error("a dsres file without dataInfo");
  if (const Matrix* m = mat.find("data_1")) out.data1 = *m;
  const Matrix* data2 = mat.find("data_2");
  if (!data2) throw Error("a dsres file without data_2");
  out.data2 = *data2;
  const std::uint64_t over_time = out.transposed ? data2->rows : data2->cols;
  const std::uint64_t constant = out.transposed ? out.data1.rows : out.data1.cols;
  const std::uint64_t ends = out.transposed ? out.data1.cols : out.data1.rows;
  out.times = out.transposed ? data2->cols : data2->rows;
  if (over_time == 0) throw Error("a dsres file whose data_2 has no time");
  const std::uint64_t described = out.transposed ? info->cols : info->rows, per = out.transposed ? info->rows : info->cols;
  if (described < names.size() || per < 2) throw Error("dataInfo does not say where every variable is");
  for (std::size_t i = 0; i < names.size(); ++i) {
    Variable v;
    v.name = names[i];
    unit_of(i < descriptions.size() ? descriptions[i] : std::string(), v);
    const double matrix = out.transposed ? mat.get(*info, 0, i) : mat.get(*info, i, 0);
    const double index = out.transposed ? mat.get(*info, 1, i) : mat.get(*info, i, 1);
    v.matrix = matrix == 1 ? 1 : matrix == 2 ? 2
                                             : 0;
    if (v.matrix != 0) {
      const std::uint64_t columns = v.matrix == 1 ? constant : over_time;
      if (!(std::fabs(index) >= 1 && std::fabs(index) <= static_cast<double>(columns)) || (v.matrix == 1 && ends == 0))
        throw Error(v.name + ": dataInfo points past data_" + std::to_string(v.matrix));
      v.column = static_cast<std::uint64_t>(std::fabs(index)) - 1;
      v.negated = index < 0;
    }
    out.variables.push_back(std::move(v));
  }
  return out;
}

// ---- OpenModelica's _init.xml ----

using Attributes = std::map<std::string, std::string>;

std::string unescaped(std::string_view text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const auto end = text[i] == '&' ? text.find(';', i) : std::string_view::npos;
    if (end == std::string_view::npos || end - i > 10) {
      out.push_back(text[i]);
      continue;
    }
    const std::string_view name = text.substr(i + 1, end - i - 1);
    std::uint32_t c = 0;
    if (name == "lt") c = '<';
    else if (name == "gt") c = '>';
    else if (name == "amp") c = '&';
    else if (name == "quot") c = '"';
    else if (name == "apos") c = '\'';
    else if (name.size() > 1 && name[0] == '#') {
      const bool hex = name[1] == 'x';
      const char* from = name.data() + (hex ? 2 : 1);
      std::from_chars(from, name.data() + name.size(), c, hex ? 16 : 10);
    }
    if (c == 0 || c > 0x10FFFF) {
      out.push_back('&');
      continue;
    }
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else {
      const int more = c < 0x800 ? 1 : c < 0x10000 ? 2
                                                   : 3;
      out.push_back(static_cast<char>((0xFF00u >> (more + 1) | (c >> (6 * more))) & 0xFF));
      for (int k = more - 1; k >= 0; --k) out.push_back(static_cast<char>(0x80 | ((c >> (6 * k)) & 0x3F)));
    }
    i = end;
  }
  return out;
}

// Calls `tag` with each start tag of an XML document and its attributes; comments, declarations and text are passed
// over.
void start_tags(std::string_view xml, const std::function<void(std::string_view name, const Attributes&)>& tag) {
  const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  std::size_t i = 0;
  auto past = [&](std::string_view end) {
    const auto at = xml.find(end, i);
    i = at == std::string_view::npos ? xml.size() : at + end.size();
  };
  while ((i = xml.find('<', i)) != std::string_view::npos) {
    if (xml.compare(i, 4, "<!--") == 0) {
      past("-->");
    } else if (xml.compare(i, 9, "<![CDATA[") == 0) {
      past("]]>");
    } else if (xml.compare(i, 2, "<?") == 0 || xml.compare(i, 2, "<!") == 0 || xml.compare(i, 2, "</") == 0) {
      past(">");
    } else {
      std::size_t end = ++i;
      while (end < xml.size() && !space(xml[end]) && xml[end] != '>' && xml[end] != '/') ++end;
      const std::string_view name = xml.substr(i, end - i);
      i = end;
      Attributes attributes;
      for (;;) {
        while (i < xml.size() && (space(xml[i]) || xml[i] == '/')) ++i;
        if (i >= xml.size() || xml[i] == '>') break;
        const auto equals = xml.find('=', i);
        if (equals == std::string_view::npos) throw Error("the _init.xml is cut short");
        const std::string key = trimmed(xml.substr(i, equals - i));
        i = equals + 1;
        while (i < xml.size() && space(xml[i])) ++i;
        if (i >= xml.size() || (xml[i] != '"' && xml[i] != '\'')) throw Error("the _init.xml has a value with no quotes");
        const auto close = xml.find(xml[i], i + 1);
        if (close == std::string_view::npos) throw Error("the _init.xml is cut short");
        attributes[key] = unescaped(xml.substr(i + 1, close - i - 1));
        i = close + 1;
      }
      tag(name, attributes);
    }
  }
}

struct Initial {
  std::string type, unit, display, description, variability, start;  // type: "Real", "Integer", "Boolean", "String", …
  bool fixed = false;
};

struct Init {
  std::string model;
  std::map<std::string, Initial> variables;
  std::vector<std::string> order;  // their names as the file has them
};

Init read_init(std::string_view xml) {
  Init out;
  Initial* current = nullptr;
  auto at = [](const Attributes& a, const char* key) {
    const auto it = a.find(key);
    return it == a.end() ? std::string() : it->second;
  };
  start_tags(xml, [&](std::string_view name, const Attributes& a) {
    if (name == "fmiModelDescription") {
      out.model = at(a, "modelName");
    } else if (name == "ScalarVariable") {
      const std::string id = at(a, "name");
      if (!out.variables.contains(id)) out.order.push_back(id);
      current = &out.variables[id];
      current->description = at(a, "description");
      current->variability = at(a, "variability");
    } else if (current && (name == "Real" || name == "Integer" || name == "Boolean" || name == "String" ||
                           name == "Enumeration")) {
      current->type = std::string(name);
      current->unit = at(a, "unit");
      current->display = at(a, "displayUnit");
      current->start = at(a, "start");
      current->fixed = at(a, "fixed") == "true";
      current = nullptr;
    }
  });
  if (out.variables.empty()) throw Error("not an _init.xml of OpenModelica: it has no ScalarVariable");
  return out;
}

// ---- the import ----

std::string type_of(const Initial* init) {
  if (!init) return {};
  if (init->type == "Integer" || init->type == "Enumeration") return "i64";
  if (init->type == "Boolean") return "bool";
  if (init->type == "String") return "text";
  return {};
}

// A stored number as a value of `type`; a negated alias of a Boolean is its opposite.
Datum value_of(double x, bool negated, const std::string& type) {
  if (type == "bool") return (x != 0) != negated;
  if (negated) x = -x;
  if (type == "i64") {
    if (!(std::fabs(x) < 9.2e18)) return std::monostate{};
    return static_cast<std::int64_t>(std::llround(x));
  }
  return x;
}

// An `_init.xml`'s start value as `type`, none when it is not one.
std::optional<Datum> start_of(const std::string& text, const std::string& type) {
  if (text.empty()) return std::nullopt;
  if (type == "text") return Datum(text);
  if (type == "bool") {
    if (text == "true" || text == "1") return Datum(true);
    if (text == "false" || text == "0") return Datum(false);
    return std::nullopt;
  }
  try {
    return value_of(parse_double(text), false, type);
  } catch (const Error&) {
    return std::nullopt;
  }
}

}  // namespace

void import_dsres(std::string_view mat_bytes, std::string_view init_xml, const std::filesystem::path& target,
                  const Import& options, Form form) {
  const Mat mat(mat_bytes);
  const Dsres d = read_dsres(mat);
  const Init init = init_xml.empty() ? Init{} : read_init(init_xml);

  // ---- which variable is what ----
  struct Origin {
    const Variable* variable;
    bool discrete;
  };
  std::vector<Imported> given;  // the signals' columns, and beside them where each is from
  std::vector<Origin> from;
  std::vector<std::string> descriptions, displays;
  std::vector<Parameter> parameters, initials;
  std::set<std::string> seen = {"time"};
  auto initial_of = [&](const std::string& name) -> const Initial* {
    const auto it = init.variables.find(name);
    return it == init.variables.end() ? nullptr : &it->second;
  };
  auto text_or_none = [](const std::string& s) { return s.empty() ? std::optional<std::string>() : std::optional(s); };
  // signals first, so that a name both over time and constant is a signal
  for (const bool constants : {false, true})
    for (const auto& v : d.variables) {
      if (v.matrix == 0 || (v.matrix == 1) != constants) continue;
      const Initial* x = initial_of(v.name);
      const std::string variability = x && !x->variability.empty() ? x->variability : constants ? "parameter"
                                                                                                : "continuous";
      if (!seen.insert(v.name).second) continue;
      const std::string type = type_of(x);
      const std::string unit = x && !x->unit.empty() ? x->unit : v.unit;
      const std::string description = x && !x->description.empty() ? x->description : v.description;
      if (variability == "parameter" || variability == "constant") {
        const bool one = v.matrix == 1;
        const double stored = one            ? (d.transposed ? mat.get(d.data1, v.column, 0) : mat.get(d.data1, 0, v.column))
                              : d.times == 0 ? std::nan("")
                              : d.transposed ? mat.get(d.data2, v.column, 0)
                                             : mat.get(d.data2, 0, v.column);
        parameters.push_back({.kind = "parameter", .name = v.name, .value = value_of(stored, v.negated, type), .type = type.empty() ? "f64" : type, .unit = text_or_none(unit), .description = text_or_none(description)});
        continue;
      }
      if (type == "text") continue;  // no matrix holds a String's values
      const bool discrete = variability == "discrete";
      given.push_back({v.name, unit, type, discrete ? "changes" : "main"});
      from.push_back({&v, discrete});
      descriptions.push_back(description);
      const std::string display = x && !x->display.empty() ? x->display : v.display;
      displays.push_back(display == unit ? std::string() : display);
      if (x && x->fixed)
        if (auto start = start_of(x->start, type))
          initials.push_back({.kind = "initial", .name = v.name, .value = std::move(*start), .type = type.empty() ? "f64" : type, .unit = text_or_none(unit), .description = text_or_none(description)});
    }
  // the parameters no matrix holds: Strings
  for (const auto& name : init.order) {
    const Initial& x = init.variables.at(name);
    if (x.type == "String" && x.variability == "parameter" && !seen.contains(name) && !x.start.empty())
      parameters.push_back({.kind = "parameter", .name = name, .value = Datum(x.start), .type = "text", .description = text_or_none(x.description)});
  }
  if (given.empty()) throw Error("the file has no variable over time");

  // ---- the manifest ----
  const auto time = [&](std::uint64_t k) { return d.transposed ? mat.get(d.data2, 0, k) : mat.get(d.data2, k, 0); };
  Value manifest, results, run, tables = Value::array(), signals = Value::array();
  if (!options.created.empty()) manifest.set("created", Value::datetime(options.created));
  if (!options.title.empty()) manifest.set("title", options.title);
  if (!options.app.empty()) {
    Value origin;
    origin.set("app", options.app);
    manifest.set("origin", std::move(origin));
  }
  run.set("status", "finished");
  if (d.times > 0) {
    run.set("start", time(0));
    run.set("stop", time(d.times - 1));
  }
  std::vector<std::string> ids[2] = {{"t"}, {"t"}};       // main's and changes'
  std::vector<std::size_t> order[2];                      // the columns of `from`, as each table has them
  for (const auto& made : imported_signals(given)) {
    const std::size_t first = made.columns.front();
    Value s = signal_entry(made, given[first]);
    if (!displays[first].empty()) s.set("display_unit", displays[first]);
    if (!descriptions[first].empty()) s.set("description", descriptions[first]);
    const std::size_t table = from[first].discrete ? 1 : 0;
    for (auto& id : element_ids(s)) ids[table].push_back(std::move(id));
    order[table].insert(order[table].end(), made.columns.begin(), made.columns.end());
    signals.push_back(std::move(s));
  }
  const char* names[2] = {"main", "changes"};
  for (std::size_t i = 0; i < 2; ++i) {
    if (order[i].empty()) continue;
    Value table;
    table.set("id", names[i]);
    table.set("kind", i == 0 ? "variable" : "changes");
    tables.push_back(std::move(table));
  }
  if (!init.model.empty()) results.set("model", init.model);
  results.set("run", std::move(run));
  results.set("table", std::move(tables));
  results.set("signal", std::move(signals));
  manifest.set("results", std::move(results));

  // ---- the rows ----
  ResultsWriter writer(target, std::move(manifest));
  try {
    for (std::size_t i = 0; i < 2; ++i) {
      if (order[i].empty()) continue;
      auto& out = writer.open_table(names[i], ids[i]);
      std::vector<Datum> row(ids[i].size()), last;
      for (std::uint64_t k = 0; k < d.times; ++k) {
        row[0] = time(k);
        for (std::size_t c = 0; c < order[i].size(); ++c) {
          const Variable& v = *from[order[i][c]].variable;
          const Matrix& data = v.matrix == 1 ? d.data1 : d.data2;
          const std::uint64_t when = v.matrix == 1 ? 0 : k;
          const double stored = d.transposed ? mat.get(data, v.column, when) : mat.get(data, when, v.column);
          row[c + 1] = value_of(stored, v.negated, given[order[i][c]].type);
        }
        // a changes table has a row only when a value changes
        if (i == 1) {
          const auto same = [](const Datum& a, const Datum& b) {
            const auto *x = std::get_if<double>(&a), *y = std::get_if<double>(&b);
            return x && y ? std::bit_cast<std::uint64_t>(*x) == std::bit_cast<std::uint64_t>(*y) : a == b;
          };
          if (!last.empty() && std::equal(row.begin() + 1, row.end(), last.begin() + 1, same)) continue;
          last = row;
        }
        out.append(row);
      }
    }
    parameters.insert(parameters.end(), initials.begin(), initials.end());
    if (!parameters.empty()) writer.parameters(parameters);
    writer.close(form);
  } catch (...) {
    writer.abort();
    throw;
  }
}

}  // namespace paperboat::pbr
