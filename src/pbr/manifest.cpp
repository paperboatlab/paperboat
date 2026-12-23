// The manifest: its canonical text (container.md 2.7), and its TOML read by toml++ with every table's keys in the
// order they were read.
#include <paperboat/pbr/pbr.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>

#include <toml++/toml.hpp>

#include "internal.hpp"

namespace paperboat::pbr {

// ---- writing ----

namespace {

bool bare_key(std::string_view k) {
  if (k.empty()) return false;
  for (const char c : k)
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
      return false;
  return true;
}

std::string toml_string(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\t': out += "\\t"; break;
      case '\n': out += "\\n"; break;
      case '\f': out += "\\f"; break;
      case '\r': out += "\\r"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
          char b[8];
          std::snprintf(b, sizeof b, "\\u%04X", static_cast<unsigned>(static_cast<unsigned char>(c)));
          out += b;
        } else {
          out += c;
        }
    }
  }
  return out + '"';
}

std::string toml_key(std::string_view k) { return bare_key(k) ? std::string(k) : toml_string(k); }

using Order = std::map<KeyPath, std::vector<std::string>>;

KeyPath operator+(KeyPath p, const std::string& k) {
  p.push_back(k);
  return p;
}

// A table's keys: those the spec names in its order, then the others as read or given, then `last`.
std::vector<std::size_t> ordered(const Value& table, const KeyPath& path, const Order& order,
                                 const std::vector<std::string>& last = {}) {
  std::vector<std::size_t> out;
  const auto& keys = table.keys();
  const auto known_it = order.find(path);
  static const std::vector<std::string> none;
  const auto& known = known_it == order.end() ? none : known_it->second;
  auto index = [&](const std::string& k) -> std::optional<std::size_t> {
    for (std::size_t i = 0; i < keys.size(); ++i)
      if (keys[i] == k) return i;
    return std::nullopt;
  };
  auto in = [](const std::vector<std::string>& v, const std::string& k) {
    return std::find(v.begin(), v.end(), k) != v.end();
  };
  for (const auto& k : known)
    if (const auto i = index(k)) out.push_back(*i);
  for (std::size_t i = 0; i < keys.size(); ++i)
    if (!in(known, keys[i]) && !in(last, keys[i])) out.push_back(i);
  for (const auto& k : last)
    if (!in(known, k))
      if (const auto i = index(k)) out.push_back(*i);
  return out;
}

std::string value_text(const Value& v, const KeyPath& path, const Order& order) {
  switch (v.type()) {
    case Value::Type::boolean: return v.as_bool() ? "true" : "false";
    case Value::Type::integer: return std::to_string(v.as_int());
    case Value::Type::floating: return toml_double(v.as_double());
    case Value::Type::string: return toml_string(v.as_string());
    case Value::Type::datetime: return v.as_string();
    case Value::Type::array: {
      std::string out = "[";
      for (std::size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + value_text(v.items()[i], path, order);
      return out + "]";
    }
    case Value::Type::table: {
      if (v.size() == 0) return "{}";
      std::string out = "{ ";
      bool first = true;
      for (const auto i : ordered(v, path, order)) {
        out +=
            (first ? "" : ", ") + toml_key(v.keys()[i]) + " = " + value_text(v.items()[i], path + v.keys()[i], order);
        first = false;
      }
      return out + " }";
    }
  }
  return {};
}

struct Dumper {
  Order order;
  std::set<KeyPath> inline_paths;
  std::vector<std::string> lines;

  void header(const KeyPath& title, bool array) {
    if (!lines.empty()) lines.emplace_back();
    std::string t;
    for (std::size_t i = 0; i < title.size(); ++i) t += (i ? "." : "") + toml_key(title[i]);
    lines.push_back(array ? "[[" + t + "]]" : "[" + t + "]");
  }

  // A table, or an array of tables, at the top level or directly inside a top-level table gets a header.
  bool own_header(const Value& v, const KeyPath& path, int depth, bool headed) const {
    return depth < 2 && !headed && !inline_paths.contains(path) && (v.is_table() || v.is_tables());
  }

  // A table's key = value lines, then its sub-tables with their headers. depth 0 is the top level.
  void body(const Value& table, const KeyPath& path, int depth, bool headed) {
    std::vector<std::size_t> subs;
    static const std::vector<std::string> extensions = {"extensions"};
    for (const auto i : ordered(table, path, order, depth == 0 ? extensions : std::vector<std::string>{})) {
      const auto& k = table.keys()[i];
      const auto& v = table.items()[i];
      if (own_header(v, path + k, depth, headed)) subs.push_back(i);
      else lines.push_back(toml_key(k) + " = " + value_text(v, path + k, order));
    }
    for (const auto i : subs) {
      const auto& k = table.keys()[i];
      const auto& v = table.items()[i];
      const KeyPath sub = path + k;
      if (v.is_table()) {
        bool any_inline = v.size() == 0;
        for (std::size_t j = 0; j < v.size(); ++j)
          if (!own_header(v.items()[j], sub + v.keys()[j], depth + 1, false)) any_inline = true;
        if (any_inline) header(sub, false);
        body(v, sub, depth + 1, false);
      } else {
        std::vector<const Value*> items;
        for (const auto& x : v.items()) items.push_back(&x);
        if (sub == KeyPath{"part"})
          std::stable_sort(items.begin(), items.end(),
                           [](const Value* a, const Value* b) { return a->string_or("path") < b->string_or("path"); });
        for (const auto* item : items) {
          header(sub, true);
          body(*item, sub, depth + 1, true);
        }
      }
    }
  }
};

}  // namespace

std::string toml_double(double x) {
  std::string s = format_double(x);
  if (s == "NaN") return "nan";
  if (s == "Inf") return "inf";
  if (s == "-Inf") return "-inf";
  if (s.find_first_of(".e") == std::string::npos) s += ".0";
  return s;
}

namespace {

// A manifest's text, the top level's keys `first` before every other.
std::string dump(const Value& manifest, const Kind* kind, const std::vector<std::string>& first) {
  Dumper d;
  d.order = container_keys();
  auto& top = d.order[{}];
  top.insert(top.begin(), first.begin(), first.end());
  // the kind's own section: a manifest names it, a fragment of one is told by `kind`
  if (const Value* name = manifest.find("kind"); name && name->is_string()) top.push_back(name->as_string());
  else if (kind) top.push_back(kind->name);
  if (kind) {
    for (const auto& [path, keys] : kind->keys) d.order[path] = keys;
    for (const auto& k : kind->inline_keys) d.inline_paths.insert({kind->name, k});
  }
  d.body(manifest, {}, 0, false);
  std::string out;
  for (const auto& l : d.lines) out += l + '\n';
  return out;
}

}  // namespace

std::string dump_manifest(const Value& manifest, const Kind* kind) { return dump(manifest, kind, {}); }

std::string dump_fragment(const Value& fragment, const Kind* kind) { return dump(fragment, kind, {"absent"}); }

// ---- reading ----

namespace {

std::string two(int v, int width = 2) {
  char b[16];
  std::snprintf(b, sizeof b, "%0*d", width, v);
  return b;
}

std::string time_text(const toml::time& t) {
  std::string s = two(t.hour) + ":" + two(t.minute) + ":" + two(t.second);
  if (t.nanosecond) {
    std::string frac = two(static_cast<int>(t.nanosecond), 9);
    while (frac.back() == '0') frac.pop_back();
    s += "." + frac;
  }
  return s;
}

std::string date_text(const toml::date& d) { return two(d.year, 4) + "-" + two(d.month) + "-" + two(d.day); }

// A date and time as RFC 3339: with an offset, in UTC with Z (as the other libraries give it); local, as it is.
std::string datetime_text(toml::date_time dt) {
  if (dt.offset && dt.offset->minutes != 0) {
    using namespace std::chrono;
    const sys_days day{year{dt.date.year} / month{dt.date.month} / std::chrono::day{dt.date.day}};
    const auto t = day + hours{dt.time.hour} + minutes{dt.time.minute} - minutes{dt.offset->minutes};
    const auto d = floor<days>(t);
    const year_month_day ymd{d};
    const hh_mm_ss hms{t - d};
    dt.date = {static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day())};
    dt.time.hour = static_cast<std::uint8_t>(hms.hours().count());
    dt.time.minute = static_cast<std::uint8_t>(hms.minutes().count());
  }
  return date_text(dt.date) + "T" + time_text(dt.time) + (dt.offset ? "Z" : "");
}

Value convert(const toml::node& n);

std::uint64_t position(const toml::source_region& r) {
  return (static_cast<std::uint64_t>(r.begin.line) << 32) | r.begin.column;
}

// Where a value first shows in the file: its key's place, or, for a table made by a header, the header's.
Value convert_table(const toml::table& t) {
  struct Entry {
    std::uint64_t at;
    const toml::key* key;
    const toml::node* node;
  };
  std::vector<Entry> entries;
  for (auto&& [k, v] : t) entries.push_back({position(k.source()), &k, &v});
  std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.at < b.at; });
  Value out = Value::table();
  for (const auto& e : entries) out.set(std::string(e.key->str()), convert(*e.node));
  return out;
}

Value convert(const toml::node& n) {
  switch (n.type()) {
    case toml::node_type::table: return convert_table(*n.as_table());
    case toml::node_type::array: {
      Value a = Value::array();
      for (const auto& x : *n.as_array()) a.push_back(convert(x));
      return a;
    }
    case toml::node_type::string: return Value(std::string(n.as_string()->get()));
    case toml::node_type::integer: return Value(n.as_integer()->get());
    case toml::node_type::floating_point: return Value(n.as_floating_point()->get());
    case toml::node_type::boolean: return Value(n.as_boolean()->get());
    case toml::node_type::date: return Value::datetime(date_text(n.as_date()->get()));
    case toml::node_type::time: return Value::datetime(time_text(n.as_time()->get()));
    case toml::node_type::date_time: return Value::datetime(datetime_text(n.as_date_time()->get()));
    default: break;
  }
  throw Error("a TOML value of no known type");
}

bool digit(char c) { return c >= '0' && c <= '9'; }

// A manifest is TOML 1.0 (container.md 2). toml++ reads 1.1, so what it read is looked over for the four forms only
// 1.1 has: a line break or a trailing comma in an inline table, a time without seconds, and the \e and \x escapes.
// The text is valid TOML by now, so a token's first characters tell it.
void refuse_toml_1_1(std::string_view t) {
  std::vector<char> open;  // the brackets the reader is inside: '[' an array or a header, '{' an inline table
  std::size_t line = 1;
  auto refuse = [&](const std::string& what) {
    throw Error(what + " on line " + std::to_string(line) + ": TOML 1.1, and a manifest is TOML 1.0");
  };
  for (std::size_t i = 0; i < t.size(); ++i) {
    const char c = t[i];
    if (c == '\n') {
      if (!open.empty() && open.back() == '{') refuse("a line break in an inline table");
      ++line;
    } else if (c == '#') {
      while (i + 1 < t.size() && t[i + 1] != '\n') ++i;
    } else if (c == '"' || c == '\'') {
      const bool multi = t.substr(i, 3) == std::string(3, c);
      i += multi ? 3 : 1;
      for (; i < t.size(); ++i) {
        if (t[i] == '\n') ++line;
        if (c == '"' && t[i] == '\\') {
          if (i + 1 < t.size() && (t[i + 1] == 'e' || t[i + 1] == 'x')) refuse(std::string("the escape \\") + t[i + 1]);
          if (i + 1 < t.size() && t[i + 1] == '\n') ++line;
          ++i;
        } else if (t[i] == c && (!multi || t.substr(i, 3) == std::string(3, c))) {
          if (multi) {
            i += 2;
            while (i + 1 < t.size() && t[i + 1] == c) ++i;  // up to two quotes may end the string's text
          }
          break;
        }
      }
    } else if (c == '[' || c == '{') {
      open.push_back(c);
    } else if (c == ']' || c == '}') {
      if (!open.empty()) open.pop_back();
    } else if (c == ',' && !open.empty() && open.back() == '{') {
      std::size_t j = i + 1;
      while (j < t.size() && (t[j] == ' ' || t[j] == '\t')) ++j;
      if (j < t.size() && t[j] == '}') refuse("a trailing comma in an inline table");
    } else if (digit(c) && i + 4 < t.size() && digit(t[i + 1]) && t[i + 2] == ':' && digit(t[i + 3]) && digit(t[i + 4])) {
      // hh:mm starts a time unless it is an offset's (+01:00) or a time's minutes and seconds
      const char before = i ? t[i - 1] : ' ';
      const bool offset = before == '+' || before == '-';
      if (!offset && before != ':' && !digit(before) && (i + 5 >= t.size() || t[i + 5] != ':'))
        refuse("a time without seconds");
      i += 4;
    }
  }
}

}  // namespace

Value parse_manifest(std::string_view text) {
#if TOML_EXCEPTIONS
  Value out;
  try {
    out = convert_table(toml::parse(text));
  } catch (const toml::parse_error& e) {
    throw Error(std::string(e.description()));
  }
#else
  auto r = toml::parse(text);
  if (!r) throw Error(std::string(r.error().description()));
  Value out = convert_table(r.table());
#endif
  refuse_toml_1_1(text);
  return out;
}

}  // namespace paperboat::pbr
