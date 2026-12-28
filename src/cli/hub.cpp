#include "hub.hpp"

#include "../lib/text_util.hpp"
#include "hub_history.hpp"
#include "said.hpp"

#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <cwctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <fcntl.h>
#include <locale.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <copyfile.h>
#include <xlocale.h>
#elif defined(__linux__)
#include <sys/xattr.h>
#endif

namespace paperboat::hub {

using text::valid_utf8;

namespace {

std::string to_lower(std::string s) {
  std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string env_str(const char* key) {
  const char* v = std::getenv(key);
  return v ? v : "";
}

std::string home_dir() { return env_str("HOME"); }

std::string tilde(const std::string& p) {
  const std::string h = home_dir();
  if (h.empty()) return p;
  if (p == h) return "~";
  if (p.starts_with(h + "/")) return "~" + p.substr(h.size());
  return p;
}

std::string default_author() {
  const std::string user = env_str("USER");
  if (!user.empty()) return user;
  const std::string logname = env_str("LOGNAME");
  return logname.empty() ? "user" : logname;
}

std::string iso_utc_from_time(std::time_t t) {
  std::tm utc{};
  ::gmtime_r(&t, &utc);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return buf;
}

// What a JavaScript Date holds, in milliseconds either way from 1970: a time beyond it is no date (Malachite's overview, which
// this one answers as).
constexpr std::int64_t kDateMaxMs = 8640000000000000LL;
// A file dated more than this ahead of the clock says nothing about when it changed (a clock set wrong, an archive made with
// future times): it is counted, never listed as recent. Up to an hour ahead is clock skew between computers sharing a hub.
constexpr std::int64_t kFutureMs = 3600LL * 1000;

std::int64_t floor_div(std::int64_t a, std::int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

// `ms` since 1970 as JavaScript's Date#toISOString writes it: 2026-12-21T09:30:00.250Z, and +275760-09-13T00:00:00.000Z or
// -000001-01-01T00:00:00.000Z outside the years 0 to 9999. No locale, no time zone.
std::string iso_utc_from_ms(std::int64_t ms) {
  const std::int64_t secs = floor_div(ms, 1000), days = floor_div(secs, 86400), in_day = secs - days * 86400;
  // days since 1970-01-01 to a civil date (Howard Hinnant's algorithm)
  const std::int64_t z = days + 719468, era = floor_div(z, 146097), doe = z - era * 146097;
  const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const std::int64_t mp = (5 * doy + 2) / 153, day = doy - (153 * mp + 2) / 5 + 1, month = mp < 10 ? mp + 3 : mp - 9;
  const std::int64_t year = yoe + era * 400 + (month <= 2);
  std::ostringstream out;
  const auto two = [&](std::int64_t v) -> std::ostream& { return out << std::setw(2) << std::setfill('0') << v; };
  if (year >= 0 && year <= 9999) out << std::setw(4) << std::setfill('0') << year;
  else out << (year < 0 ? '-' : '+') << std::setw(6) << std::setfill('0') << (year < 0 ? -year : year);
  out << '-';
  two(month) << '-';
  two(day) << 'T';
  two(in_day / 3600) << ':';
  two(in_day / 60 % 60) << ':';
  two(in_day % 60) << '.' << std::setw(3) << std::setfill('0') << ms - secs * 1000 << 'Z';
  return out.str();
}

// 1536 as 1.5 KiB
std::string size_label(std::uint64_t bytes) {
  const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
  double v = static_cast<double>(bytes);
  int u = 0;
  while (v >= 1024 && u < 4) v /= 1024, ++u;
  std::ostringstream out;
  out << std::fixed << std::setprecision(u ? 1 : 0) << v << " " << units[u];
  return out.str();
}

std::string new_id(const std::string& prefix = "h") {
  static constexpr char kBase36[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  auto now = static_cast<unsigned long long>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
  std::string ts;
  do {
    ts.push_back(kBase36[now % 36]);
    now /= 36;
  } while (now > 0);
  std::ranges::reverse(ts);

  std::random_device rd;
  std::mt19937_64 rng(rd());
  std::ostringstream oss;
  oss << prefix << '_' << ts << std::hex << std::setw(8) << std::setfill('0') << (rng() & 0xffffffffull);
  return oss.str();
}

std::string read_text(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A TOML basic string holding exactly `s`: `"` and `\` escaped, and every control character and `#`, so a line break, a tab, an
// escape or a hash in a value is the value and never the file's own structure.
std::string toml_quote(const std::string& s) {
  std::string out = "\"";
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\b': out += "\\b"; break;
      case '\t': out += "\\t"; break;
      case '\n': out += "\\n"; break;
      case '\f': out += "\\f"; break;
      case '\r': out += "\\r"; break;
      // Malachite reads hub.toml line by line and cuts a ` # comment` off before it reads a quoted value: a `#` in a name is `\u0023`
      // there, which both it and TOML read as the character
      case '#': out += "\\u0023"; break;
      default:
        if (c < 0x20 || c == 0x7f) {
          char u[8];
          std::snprintf(u, sizeof(u), "\\u%04X", c);
          out += u;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out + "\"";
}

bool ends_with_any(const std::string& lower_path, std::initializer_list<const char*> exts) {
  for (const char* ext : exts)
    if (lower_path.ends_with(ext)) return true;
  return false;
}

// A name as Git has it: an accent that a Mac writes as a character of its own is one with its letter there (Malachite's `composed`).
#ifdef __APPLE__
std::string composed(const std::string& name) {
  if (std::ranges::all_of(name, [](unsigned char c) { return c < 0x80; })) return name;
  const CFStringRef raw = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(name.data()), static_cast<CFIndex>(name.size()), kCFStringEncodingUTF8, false);
  if (!raw) return name;  // not UTF-8
  const CFMutableStringRef text = CFStringCreateMutableCopy(nullptr, 0, raw);
  CFRelease(raw);
  if (!text) return name;
  CFStringNormalize(text, kCFStringNormalizationFormC);
  std::string out(static_cast<std::size_t>(CFStringGetMaximumSizeForEncoding(CFStringGetLength(text), kCFStringEncodingUTF8)) + 1, '\0');
  const bool ok = CFStringGetCString(text, out.data(), static_cast<CFIndex>(out.size()), kCFStringEncodingUTF8);
  CFRelease(text);
  if (!ok) return name;
  out.resize(out.find('\0'));
  return out;
}
#else
const std::string& composed(const std::string& name) { return name; }
#endif

// A name in small letters, for a disk that takes `A` and `a` for one name: those with an accent and of other alphabets too, where the
// system knows them. The Turkish i with a dot as a capital, and the one without, are letters of their own.
std::string small(const std::string& name) {
  static const locale_t letters = [] {
    for (const char* known : {"C.UTF-8", "UTF-8", "en_US.UTF-8"})
      if (const locale_t l = ::newlocale(LC_CTYPE_MASK, known, locale_t{})) return l;
    return locale_t{};
  }();
  if (!letters || std::ranges::all_of(name, [](unsigned char c) { return c < 0x80; })) return to_lower(name);
  const locale_t was = ::uselocale(letters);
  std::wstring wide(name.size() + 1, L'\0');
  std::string out(name.size() * static_cast<std::size_t>(MB_CUR_MAX) + 1, '\0');
  std::size_t n = std::mbstowcs(wide.data(), name.c_str(), wide.size());
  if (n != static_cast<std::size_t>(-1)) {
    for (wchar_t& c : wide)
      if (c != 0x130 && c != 0x131) c = static_cast<wchar_t>(std::towlower(std::towupper(static_cast<std::wint_t>(c))));
    n = std::wcstombs(out.data(), wide.c_str(), out.size());
  }
  ::uselocale(was);
  if (n == static_cast<std::size_t>(-1)) return to_lower(name);  // not UTF-8
  out.resize(n);
  return out;
}

std::string glob_to_regex(const std::string& pat) {
  std::string out;
  for (std::size_t i = 0; i < pat.size();) {
    if (pat.compare(i, 3, "**/") == 0) {
      out += "(?:.*/)?";
      i += 3;
    } else if (pat.compare(i, 3, "/**") == 0) {
      out += "(?:/.*)?";
      i += 3;
    } else if (pat.compare(i, 2, "**") == 0) {
      out += ".*";
      i += 2;
    } else if (pat[i] == '*') {
      out += "[^/]*";
      ++i;
    } else if (pat[i] == '?') {
      // one character of UTF-8: a byte that starts one, and all its continuation bytes
      out += "(?![\\x80-\\xbf])[^/][\\x80-\\xbf]*(?![\\x80-\\xbf])";
      ++i;
    } else {
      const char c = pat[i++];
      if (std::string(".+^${}()|[]\\").find(c) != std::string::npos) out += '\\';
      out += c;
    }
  }
  return out;
}

struct IgnoreRule {
  bool negated = false;
  bool dir_only = false;
  bool anchored = false;  // the pattern has a / (not the one that ends it): it names a path from the root
  bool simple = false;    // no **: a glob of * and ?, matched without a regex (a hub holds many files; std::regex is slow)
  std::string glob;       // simple: the pattern, as it is
  std::regex re;          // otherwise: the pattern as a regex, as Malachite's ignoreTest makes it
};

// The index past the character of UTF-8 text that starts at `i`.
std::size_t past_char(std::string_view s, std::size_t i) {
  do ++i;
  while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80);
  return i;
}

// All of `s` is matched by `glob`, where `*` is any run of characters but a / and `?` one character but a /.
bool wild(const std::string& glob, std::string_view s) {
  std::size_t g = 0, i = 0, star = std::string::npos, mark = 0;
  while (i < s.size()) {
    const bool more = g < glob.size();
    if (more && glob[g] == '*') {
      star = g++;
      mark = i;
    } else if (more && glob[g] == '?' && s[i] != '/') {
      ++g, i = past_char(s, i);
    } else if (more && glob[g] != '?' && glob[g] == s[i]) {
      ++g, ++i;
    } else if (star != std::string::npos && s[mark] != '/') {
      g = star + 1;
      i = mark = past_char(s, mark);
    } else {
      return false;
    }
  }
  while (g < glob.size() && glob[g] == '*') ++g;
  return g == glob.size();
}

struct IgnoreRules {
  std::vector<IgnoreRule> all;
  bool folding = false;  // `A` and `a` are one letter: the patterns are in small letters, and so is each path they are asked about
};

IgnoreRules compile_ignore(const std::string& patterns, bool folding = false) {
  IgnoreRules rules{{}, folding};
  std::istringstream in(folding ? small(composed(patterns)) : composed(patterns));
  for (std::string tok; in >> tok;) {
    if (tok.empty() || tok.starts_with('#')) continue;
    IgnoreRule r;
    if (tok.starts_with('!')) {
      r.negated = true;
      tok.erase(0, 1);
    }
    if (tok.ends_with('/')) {
      r.dir_only = true;
      while (tok.ends_with('/')) tok.pop_back();
    }
    if (tok.empty()) continue;
    r.anchored = tok.find('/') != std::string::npos;
    if (tok.starts_with('/')) tok.erase(0, 1);
    r.simple = tok.find("**") == std::string::npos;
    if (r.simple) r.glob = tok;
    else r.re = std::regex(r.anchored ? "^" + glob_to_regex(tok) + "$" : "^(?:.*/)?" + glob_to_regex(tok) + "$");
    rules.all.push_back(std::move(r));
  }
  return rules;
}

// The rules' word on one path, as Git says it: the last rule that matches wins, and `!` takes the path back.
bool match_one(const IgnoreRules& rules, const std::string& name, bool dir) {
  const std::string in_small = rules.folding ? small(composed(name)) : "";
  const std::string& path = rules.folding ? in_small : composed(name);
  bool ignored = false;
  for (const auto& r : rules.all) {
    if (r.dir_only && !dir) continue;
    // a pattern with no / names a file or folder anywhere: its last name; one with a / names the path from the root
    const bool hit = !r.simple    ? std::regex_search(path, r.re)
                     : r.anchored ? wild(r.glob, path)
                                  : wild(r.glob, std::string_view(path).substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1));
    if (hit) ignored = !r.negated;
  }
  return ignored;
}

// What leaves a path out: the highest folder above it that is ignored, or itself; "" when nothing does.
std::string ignored_by(const IgnoreRules& rules, const std::string& rel, bool is_dir) {
  if (rules.all.empty()) return "";
  for (std::size_t slash = rel.find('/'); slash != std::string::npos; slash = rel.find('/', slash + 1)) {
    if (std::string above = rel.substr(0, slash); match_one(rules, above, true)) return above;
  }
  return match_one(rules, rel, is_dir) ? rel : "";
}

// ── hub.toml read / write ──

std::string trimmed(const std::string& s) {
  const auto b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return "";
  return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

bool word_char(unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; }

// Malachite's readToml (server/hub.ts), which reads a hub.toml: the top-level `key = value` lines up to the first [table], a quoted
// value as JSON, a ` # comment` cut off. It reads a file that strict TOML refuses, and Malachite opens such a hub: so does this.
std::map<std::string, std::string> top_level_keys(const std::string& text) {
  std::map<std::string, std::string> out;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    std::size_t i = line.find_first_not_of(" \t\r\f\v");
    if (i == std::string::npos) continue;
    if (line[i] == '[') break;  // the top-level keys only
    const std::size_t k = i;
    while (i < line.size() && word_char(static_cast<unsigned char>(line[i]))) ++i;
    if (i == k) continue;
    const std::string key = line.substr(k, i - k);
    while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
    if (i >= line.size() || line[i] != '=') continue;
    ++i;
    while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
    std::string v = line.substr(i);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    if (v.empty()) continue;
    for (std::size_t c = 1; c < v.size(); ++c) {  // the first `#` after white space
      if (v[c] != '#' || !std::isspace(static_cast<unsigned char>(v[c - 1]))) continue;
      std::size_t cut = c;
      while (cut > 0 && std::isspace(static_cast<unsigned char>(v[cut - 1]))) --cut;
      v.erase(cut);
      break;
    }
    if (v.starts_with('"')) {
      try {
        v = json::parse(v).get<std::string>();
      } catch (const std::exception&) {  // kept as written
      }
    }
    out[key] = v;
  }
  return out;
}

std::optional<HubConfig> peek_hub(const fs::path& root) {
  const fs::path file = config_path(root);
  const auto read = hub_text(root);
  if (!read) return std::nullopt;
  const std::string& text = *read;
  HubConfig c;
  const auto keep_of = [](const std::string& k) { return k == "90d" || k == "1y" || k == "always" ? k : std::string(kDefaultKeep); };
  try {
    const toml::table t = toml::parse(text, file.string());
    c.id = t["id"].value_or(std::string());
    c.name = t["name"].value_or(std::string());
    c.author = t["author"].value_or(std::string());
    c.created = t["created"].value_or(std::string());
    c.keep = keep_of(t["keep"].value_or(std::string()));
    if (const auto ig = t["ignore"].value<std::string>()) c.ignore = *ig;
    c.schema = static_cast<int>(t["schema"].value_or(kSchema));
  } catch (const toml::parse_error& e) {
    // not strict TOML: what Malachite reads of it is read, and said
    const auto k = top_level_keys(text);
    const auto get = [&](const char* key) { return k.contains(key) ? k.at(key) : std::string(); };
    const std::string why = "line " + std::to_string(e.source().begin.line) + ": " + std::string(e.description());
    if (get("id").empty()) throw HubError("can't read " + file.string() + " (" + why + ")", 2);
    c.id = get("id");
    c.name = get("name");
    c.author = get("author");
    c.created = get("created");
    c.keep = keep_of(get("keep"));
    if (k.contains("ignore")) c.ignore = k.at("ignore");
    if (const std::string sc = get("schema"); !sc.empty()) c.schema = std::atoi(sc.c_str());
    c.notice = "hub.toml isn't valid TOML (" + why + "): its top-level settings are read as Malachite reads them, and changing one here rewrites them as valid TOML";
  }
  if (c.name.empty()) c.name = root.filename().string();
  if (c.author.empty()) c.author = default_author();
  // the id becomes a folder name under <home>/hubs/ and a Git directory: only what a hub's id is
  if (!c.id.empty() && !valid_hub_id(c.id)) throw HubError("invalid hub id in " + file.string(), 2);
  return c;
}

void write_new_hub_config(const fs::path& root, const HubConfig& c) {
  std::ostringstream oss;
  oss << "id = " << toml_quote(c.id) << "\n"
      << "name = " << toml_quote(c.name) << "\n"
      << "schema = " << c.schema << "\n"
      << "author = " << toml_quote(c.author) << "\n"
      << "created = " << toml_quote(c.created) << "\n"
      << "keep = " << toml_quote(c.keep) << "\n"
      << "ignore = " << toml_quote(c.ignore) << "\n";
  write_whole(config_path(root), oss.str());
}

// The text as lines, each with its line break.
std::vector<std::string> split_lines(const std::string& text) {
  std::vector<std::string> out;
  for (std::size_t at = 0; at < text.size();) {
    const std::size_t nl = text.find('\n', at), end = nl == std::string::npos ? text.size() : nl + 1;
    out.push_back(text.substr(at, end - at));
    at = end;
  }
  if (!out.empty() && !out.back().ends_with('\n')) out.back() += '\n';
  return out;
}

std::string joined(const std::vector<std::string>& lines) {
  std::string out;
  for (const auto& l : lines) out += l;
  return out;
}

bool is_table_line(const std::string& l) {
  const auto i = l.find_first_not_of(" \t");
  return i != std::string::npos && l[i] == '[';
}

// Whether the line sets `key` (`key = …`).
bool sets_key(const std::string& l, const std::string& key) {
  std::size_t i = l.find_first_not_of(" \t");
  if (i == std::string::npos || l.compare(i, key.size(), key) != 0) return false;
  i = l.find_first_not_of(" \t", i + key.size());
  return i != std::string::npos && l[i] == '=';
}

// The text with `key` set to `value_text` (TOML, already quoted): its line replaced where it is, else added after the last line of
// the top-level keys, the rest as it was written. Plain splicing: no part of a value is ever read as a pattern.
std::string spliced(const std::string& text, const std::string& key, const std::string& value_text) {
  auto lines = split_lines(text);
  const std::string line = key + " = " + value_text + "\n";
  std::size_t to = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i)  // up to the first table
    if (is_table_line(lines[i])) {
      to = i;
      break;
    }
  for (std::size_t i = 0; i < to; ++i)
    if (sets_key(lines[i], key)) {
      lines[i] = line;
      return joined(lines);
    }
  std::size_t at = to;
  while (at > 0 && trimmed(lines[at - 1]).empty()) --at;  // the blank line before the next table stays where it is
  lines.insert(lines.begin() + static_cast<long>(at), line);
  return joined(lines);
}

// hub.toml as Malachite writes it back (its save()): the settings it reads, as top-level keys, then the file's tables as written.
std::string normalised(const std::string& text, const HubConfig& c) {
  const auto lines = split_lines(text);
  std::size_t at = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i)
    if (is_table_line(lines[i])) {
      at = i;
      break;
    }
  std::ostringstream out;
  out << "id = " << toml_quote(c.id) << "\nname = " << toml_quote(c.name) << "\nschema = " << c.schema << "\nauthor = " << toml_quote(c.author)
      << "\ncreated = " << toml_quote(c.created) << "\nkeep = " << toml_quote(c.keep) << "\nignore = " << toml_quote(c.ignore) << "\n";
  if (at < lines.size()) out << "\n"
                             << joined({lines.begin() + static_cast<long>(at), lines.end()});
  return out.str();
}

// One setting of hub.toml set to `value` as it is. The text of the file is spliced (never a regex built from, or replacing with, what
// was typed); a file that isn't strict TOML is first rewritten as Malachite does when it saves; the result must parse and hold the value
// read back, else nothing is written.
void update_hub_key(const fs::path& root, const std::string& key, const std::string& value) {
  const fs::path file = config_path(root);
  if (!valid_utf8(value)) throw HubError(key + " must be text in UTF-8", 2);
  std::string text = read_text(file);
  const auto parses = [&](const std::string& t, std::string* why) {
    try {
      (void)toml::parse(t, file.string());
      return true;
    } catch (const toml::parse_error& e) {
      if (why) *why = "line " + std::to_string(e.source().begin.line) + ": " + std::string(e.description());
      return false;
    }
  };
  std::string why;
  if (!parses(text, &why)) {
    const auto cfg = peek_hub(root);
    if (!cfg) throw HubError(file.string() + " is not a hub", 2);
    text = normalised(text, *cfg);
    if (!parses(text, &why)) throw HubError("hub.toml isn't valid TOML (" + why + "): fix it, then change its settings", 2);
    why.clear();
  }
  text = spliced(text, key, toml_quote(value));
  const bool ok = parses(text, &why) && toml::parse(text, file.string())[key].value<std::string>() == std::optional<std::string>(value);
  if (!ok) throw HubError("hub.toml has " + key + " laid out in a way this can't change safely" + (why.empty() ? "" : " (" + why + ")") + ": edit it by hand", 2);
  write_whole(file, text);
}

// ── known hubs ($PAPERBOAT_HOME/hubs.toml) ──

fs::path hubs_list_file() { return paths::home() / "hubs.toml"; }

// The list of hubs and the list of trusted ones are each read, changed and written as one step, under this lock: two commands
// at once, or a command and a Malachite, would else each write the list without the other's change.
fs::path lists_lock() { return paths::home() / "hubs.lock"; }

std::vector<KnownHub> load_known() {
  const fs::path f = hubs_list_file();
  std::error_code ec;
  if (!fs::is_regular_file(f, ec)) return {};
  std::vector<KnownHub> out;
  try {
    const toml::table t = toml::parse_file(f.string());
    if (const auto* arr = t["hub"].as_array()) {
      for (const auto& node : *arr) {
        const auto* tbl = node.as_table();
        if (!tbl) continue;
        KnownHub k;
        k.id = (*tbl)["id"].value_or(std::string());
        k.path = (*tbl)["path"].value_or(std::string());
        k.place = (*tbl)["place"].value_or(std::string("local"));
        // an example is read-only and opens from where it is: never a hub of this list, whatever a file of an older version says
        if (!k.id.empty() && !k.path.empty() && example_at(k.path).empty()) out.push_back(std::move(k));
      }
    }
  } catch (const std::exception& e) {
    throw HubError("cannot read " + f.string() + ": " + e.what(), 1);
  }
  return out;
}

// The name each hub of the list goes by, by its id, so a hub whose folder is gone is still listed by it. A file of its own:
// the apps write hubs.toml with each hub's id, folder and place alone.
fs::path names_file() { return paths::home() / "hub-names.json"; }

json load_names() {
  std::ifstream in(names_file(), std::ios::binary);
  json j = json::parse(std::string(std::istreambuf_iterator<char>(in), {}), nullptr, false);
  return j.is_object() ? j : json::object();
}

// `change` to the kept names. A name that can't be kept fails no command.
void change_names(const std::function<void(json&)>& change) {
  try {
    json names = load_names();
    change(names);
    if (names == load_names()) return;  // nothing to write: no lock taken
    const DirLock lock(lists_lock());
    names = load_names();
    change(names);
    write_file(names_file(), dump_json(names, 2) + "\n");
  } catch (const std::exception&) {
  }
}

void keep_name(const std::string& id, const std::string& name) {
  if (!name.empty()) change_names([&](json& names) { names[id] = name; });
}

void save_known(const std::vector<KnownHub>& list, const std::function<void()>& before = {}) {
  std::ostringstream oss;
  oss << "# The hubs this machine knows: written by paperboat hub, read by every app and the Launcher.\n";
  for (const auto& k : list) {
    // TOML is UTF-8: a folder whose name isn't would make the whole file unreadable, and every hub with it
    if (!valid_utf8(k.path) || !valid_utf8(k.id)) throw HubError(k.path + " has a name that isn't UTF-8 text: give its folder another name first", 2);
    oss << "\n[[hub]]\n"
        << "id = " << toml_quote(k.id) << "\n"
        << "path = " << toml_quote(k.path) << "\n"
        << "place = " << toml_quote(k.place) << "\n";
  }
  write_file(hubs_list_file(), oss.str(), {std::nullopt, before});
}

void remember_hub(const std::string& id, const fs::path& root, const std::function<void()>& before = {}) {
  const DirLock lock(lists_lock());
  std::error_code ec;
  const fs::path canon = fs::weakly_canonical(fs::absolute(root), ec);
  const std::string path_str = ec ? fs::absolute(root).lexically_normal().string() : canon.string();
  std::vector<KnownHub> next;
  for (auto& k : load_known()) {
    if (k.id == id) continue;
    std::error_code kec;
    const fs::path kp = fs::weakly_canonical(fs::absolute(k.path), kec);
    if ((kec ? k.path : kp.string()) == path_str) continue;
    next.push_back(std::move(k));
  }
  next.push_back({id, path_str, place_of(path_str)});
  std::ranges::sort(next, [](const KnownHub& a, const KnownHub& b) { return a.path < b.path; });
  save_known(next, before);
  try {
    if (const auto cfg = peek_hub(path_str)) keep_name(id, cfg->name);
  } catch (const HubError&) {  // a hub.toml that can't be read keeps the name it had
  }
}

void forget_hub(const std::string& id) {
  const DirLock lock(lists_lock());
  std::vector<KnownHub> next;
  for (auto& k : load_known())
    if (k.id != id) next.push_back(std::move(k));
  save_known(next);
  change_names([&](json& names) { names.erase(id); });
}

// ── trust ($PAPERBOAT_HOME/trusted-hubs.json) ──
// `hubs`: the hubs whose own packages install without asking, and whose web pages read the hub's files, each by its id and its real
// folder together (a hub.toml can claim any id). A person at this computer puts one there, with `hub trust` or by making it (`hub
// new`); nothing in a hub does, nor anybody the hub is shared with. The apps read it by the kit's isTrustedHub, which goes by the same
// rule. `asked`: the versions of a hub's own packages somebody was asked about, which Malachite writes.

fs::path trust_file() { return paths::home() / "trusted-hubs.json"; }

// A folder as trust keys it: links resolved, no trailing separator; as it is when it doesn't exist (yet).
std::string canonical_folder(const std::string& p) {
  std::error_code ec;
  const fs::path c = fs::canonical(p, ec);
  std::string s = ec ? fs::absolute(p).lexically_normal().string() : c.string();
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
}

struct Trust {
  json hubs = json::array(), asked = json::array();
};

// A file that is there and can't be read trusts nothing. `to_write`: nor is it taken for an empty one, which written back would
// forget every hub in it.
Trust read_trust(bool to_write = false) {
  Trust t;
  if (std::error_code ec; !fs::exists(fs::symlink_status(trust_file(), ec))) return t;
  std::ifstream in(trust_file(), std::ios::binary);
  const json j = json::parse(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), nullptr, false);
  if (to_write && !j.is_object()) throw HubError(tilde(trust_file().string()) + ", the list of the hubs you trust, can't be read, so it stays as it is", 1);
  const auto keep = [&](const char* key, json& to) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_array()) return;
    for (const auto& x : j[key])
      if (x.is_object() && x.contains("id") && x["id"].is_string() && x.contains("path") && x["path"].is_string()) to.push_back(x);
  };
  keep("hubs", t.hubs);
  keep("asked", t.asked);
  return t;
}

void write_trust(const Trust& t, const std::function<void()>& before = {}) {
  write_file(trust_file(), dump_json({{"version", 1}, {"hubs", t.hubs}, {"asked", t.asked}}, 2) + "\n", {std::nullopt, before});
}

// Whether this runs for the guests of a hub shared from here: a command of the share gateway's, or of a server it started.
bool for_guests() { return env_str("PAPERBOAT_FROM") == "share" || !env_str("PAPERBOAT_SHARE_HOME").empty(); }

bool is_trusted(const std::string& id, const std::string& root) {
  const std::string at = canonical_folder(root);
  for (const auto& h : read_trust().hubs)
    if (h["id"] == id && h["path"] == at) return true;
  return false;
}

// Trust the hub in `root` claiming `id`. One that is trusted stays as it was written.
void trust_hub(const std::string& id, const std::string& root) {
  const DirLock lock(lists_lock());
  Trust t = read_trust(true);
  const std::string at = canonical_folder(root);
  if (std::ranges::any_of(t.hubs, [&](const json& h) { return h["id"] == id && h["path"] == at; })) return;
  t.hubs.push_back({{"id", id}, {"path", at}, {"at", static_cast<std::int64_t>(std::time(nullptr))}});
  write_trust(t);
}

// The hub in `root` trusted no more. One taken off the list, too, forgets what it was `asked` about its packages.
void untrust_hub(const std::string& root, bool asked = true) {
  const std::string at = canonical_folder(root);
  const auto drop = [&](Trust& t) {
    const auto from = [&](json& list) { return std::erase_if(list.get_ref<json::array_t&>(), [&](const json& x) { return x["path"] == at; }); };
    return from(t.hubs) + (asked ? from(t.asked) : 0);
  };
  if (Trust t = read_trust(); drop(t) == 0) return;  // nothing to write, or to wait for
  const DirLock lock(lists_lock());
  Trust t = read_trust(true);
  drop(t);
  write_trust(t);
}

enum class Folder {
  kMoved,  // the hub's own folder, moved here
  kNamed,  // a folder somebody says is the hub's now
};

// A hub is somewhere else: what it was asked goes with it from its old folder to its new one, and so does its trust when that is the
// folder moved here. A folder that is only named is as trusted as the list has it: a hub is trusted where a person trusted it.
void move_trust(const std::string& id, const std::string& from, const std::string& to, Folder folder, const std::function<void()>& before = {}) {
  const DirLock lock(lists_lock());
  Trust t = read_trust(true);
  const std::string was = canonical_folder(from), now = canonical_folder(to);
  const auto here = [&](const json& x) { return x["id"] == id && (x["path"] == was || x["path"] == fs::absolute(from).lexically_normal().string()); };
  bool any = false;
  json hubs = json::array(), asked = json::array();
  for (const auto& h : t.hubs) {
    if (here(h)) any = true;
    else hubs.push_back(h);
  }
  if (any && folder == Folder::kMoved) hubs.push_back({{"id", id}, {"path", now}, {"at", static_cast<std::int64_t>(std::time(nullptr))}});
  for (const auto& a : t.asked) {
    json b = a;
    if (here(a)) b["path"] = now, any = true;
    asked.push_back(b);
  }
  if (!any) {
    if (before) before();
    return;
  }
  t.hubs = hubs, t.asked = asked;
  write_trust(t, before);
}

struct HubInfo {
  std::string id;
  std::string path;
  std::string shown;
  std::string place;
  std::string name;
  bool missing = false;
  std::vector<std::string> conflicts;
  std::size_t notes = 0;
  bool counted = false;  // its files were read (count_files): notes and conflicts say what is there
  bool not_hub = false;  // the folder is there and has no .paperboat/hub.toml: it isn't a hub
  std::string problem;   // not empty: the folder is there but its hub.toml can't be read (why)
  std::string notice;   // not empty: hub.toml isn't strict TOML, and what is done with it
  bool trusted = false;
};

// What the hub counts as a person's own files: the overview and `hub list` read it, and the apps and the guests of a shared hub ask
// for it here (`hub show`). tests/data/hub-overview.json says what it must find. A file counts once, when it is a regular file (a
// link, to a file or a folder, is never followed and never counted) and none of these leaves it out:
//   - a name that starts with a dot (the .paperboat/ folder, with the hub's history and trash, .git, .DS_Store), node_modules,
//     or ends with .tmp (as typed: a write in progress; .TMP is an ordinary file), and a folder called deps (at any depth)
//   - the hub's `ignore`, and what it treats as minor: Malachite's NOT_IMPORTANT list, and the goldens of a root example.toml
//   - a folder it can't read (the files in it are not seen), a file it can't stat
// A file whose date is no date, or lies more than an hour ahead of the clock, is counted, and never listed as recent.
struct VisibleFile {
  std::string rel;
  std::string category;
  std::uint64_t size = 0;
  std::int64_t mtime_sec = 0, mtime_nsec = 0;  // as stat has it: nsec 0 to 999999999 after sec, which may be before 1970
  bool dated = false;                          // a date a recent list can show
  // as a JavaScript Date reads mtimeMs: whole milliseconds, a fraction cut off towards 1970
  std::int64_t ms() const {
    const std::int64_t ms = mtime_sec * 1000 + mtime_nsec / 1000000;
    return ms < 0 && mtime_nsec % 1000000 != 0 ? ms + 1 : ms;
  }
};

// Hub::NOT_IMPORTANT of Malachite's server/hub.ts, word for word: the settings, and what a build or a platform writes.
constexpr const char* kNotImportant =
    ".paperboat/ Project.toml Manifest.toml JuliaProject.toml JuliaManifest.toml station.toml descriptor.toml views/*.toml example.toml "
    "build/ out/ __pycache__/ *.pyc *.tmp *.lock package-lock.json";

// `golden = "<file>"` of the root example.toml: the files an example's harness makes, not the person's.
std::string example_goldens(const fs::path& root) {
  std::ifstream in(root / "example.toml");
  static const std::regex golden(R"re(^\s*golden\s*=\s*"([^"]+)")re");
  std::string out, line;
  while (std::getline(in, line))
    if (std::smatch m; std::regex_search(line, m, golden)) out += " /" + m[1].str();
  return out;
}

// The run a file is in, as the totals line always counted them: the folder (or single file) straight under runs/ at the root.
std::string run_of(const std::string& rel) {
  if (!rel.starts_with("runs/")) return "";
  return rel.substr(5, rel.find('/', 5) == std::string::npos ? std::string::npos : rel.find('/', 5) - 5);
}

std::vector<VisibleFile> scan_visible_files(const fs::path& root, const std::string& ignore_patterns, bool* ok = nullptr) {
  const auto ignored = compile_ignore(ignore_patterns, folds(root));
  const auto minor = compile_ignore(std::string(kNotImportant) + example_goldens(root));
  const std::int64_t latest = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count() + kFutureMs;
  std::vector<VisibleFile> out;
  std::error_code ec;
  if (!fs::is_directory(root, ec)) {
    if (ok) *ok = false;
    return out;
  }
  if (ok) *ok = true;
  const auto walk = [&](const auto& self, const fs::path& dir, const std::string& rel_dir) -> void {
    std::error_code it_ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, it_ec);
    if (it_ec) return;  // a folder it can't read: its files aren't seen
    for (const fs::directory_iterator end; it != end; it.increment(it_ec)) {
      if (it_ec) return;
      const std::string name = it->path().filename().string();
      if (name.starts_with('.') || name == "node_modules" || name.ends_with(".tmp")) continue;
      const std::string rel = rel_dir.empty() ? name : rel_dir + "/" + name;
      struct stat st{};
      if (::lstat(it->path().c_str(), &st) != 0) continue;
      const bool is_dir = S_ISDIR(st.st_mode);
      if (!is_dir && !S_ISREG(st.st_mode)) continue;  // a link, a socket, a pipe: not a person's file
      if (is_dir && name == "deps") continue;         // a dependency folder, at any depth
      // the folders above it were looked at on the way down: the path itself is all there is to ask
      if (match_one(ignored, rel, is_dir) || match_one(minor, rel, is_dir)) continue;
      if (is_dir) {
        self(self, it->path(), rel);
        continue;
      }
#ifdef __APPLE__
      const timespec& at = st.st_mtimespec;
#else
      const timespec& at = st.st_mtim;
#endif
      VisibleFile f{rel, classify_category(rel), static_cast<std::uint64_t>(st.st_size), static_cast<std::int64_t>(at.tv_sec), static_cast<std::int64_t>(at.tv_nsec), false};
      // no date a Date holds (and no overflow below it), or past an hour from now: counted, not listed
      f.dated = f.mtime_sec >= -kDateMaxMs / 1000 && f.mtime_sec <= kDateMaxMs / 1000 && f.ms() <= latest;
      out.push_back(std::move(f));
    }
  };
  walk(walk, root, "");
  return out;
}

// Malachite's filesIn (server/knownHubs.ts): every name under the hub but the dot folders and files, node_modules and what a link
// leads to, as hub-relative paths, whatever the hub's `ignore` says; and the files of .paperboat/views/, which a sync client's copy
// is a conflict in like any other.
std::vector<std::string> files_in(const fs::path& root) {
  std::vector<std::string> out;
  const auto walk = [&](const auto& self, const fs::path& dir, const std::string& rel) -> void {
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec) return;
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
      if (ec) return;
      const std::string name = it->path().filename().string();
      if (name.starts_with('.') || name == "node_modules") continue;
      const std::string r = rel.empty() ? name : rel + "/" + name;
      std::error_code sc;
      if (it->symlink_status(sc).type() == fs::file_type::directory) self(self, it->path(), r);
      else out.push_back(r);
    }
  };
  walk(walk, root, "");
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(root / kMetaDir / "views", ec)) {
    std::error_code sc;
    if (e.symlink_status(sc).type() == fs::file_type::regular) out.push_back(std::string(kMetaDir) + "/views/" + e.path().filename().string());
  }
  return out;
}

// The hub's notes and conflict copies. It reads the name of every file the hub has, which takes a while in a large one, so
// it is asked only for a hub whose counts are about to be shown: the list itself reads each hub's hub.toml and no more.
void count_files(HubInfo& h) {
  if (h.missing || h.not_hub || !h.problem.empty()) return;
  for (const auto& f : files_in(h.path)) {
    if (f.ends_with(".md")) ++h.notes;
    if (is_conflict_copy(fs::path(f).filename().string())) h.conflicts.push_back(f);
  }
  h.counted = true;
}

std::vector<HubInfo> list_infos() {
  std::vector<HubInfo> out;
  const json names = load_names();
  std::map<std::string, std::string> renamed;  // hubs read here whose name isn't the one kept
  for (const auto& k : load_known()) {
    HubInfo h;
    h.id = k.id;
    h.path = k.path;
    h.shown = tilde(k.path);
    h.place = place_of(k.path);
    const auto kept = names.find(k.id);
    const std::string was = kept != names.end() && kept->is_string() ? kept->get<std::string>() : "";
    h.name = was.empty() ? fs::path(k.path).filename().string() : was;  // its own, until its hub.toml is read
    std::error_code ec;
    if (!fs::is_directory(k.path, ec)) {
      h.missing = true;
      out.push_back(std::move(h));
      continue;
    }
    std::optional<HubConfig> cfg;
    try {
      cfg = peek_hub(k.path);
    } catch (const HubError& e) {
      // a hub.toml that is there and can't be read is not a folder that is gone: the reason is said, the hub is not opened
      h.problem = e.what();
      out.push_back(std::move(h));
      continue;
    }
    if (!cfg) {
      // the folder is there and has no hub settings (a hub made before the settings moved to .paperboat/): not a hub, and not a folder that is gone
      h.not_hub = true;
      out.push_back(std::move(h));
      continue;
    }
    if (!valid_hub_id(k.id)) {
      h.problem = "its id in hubs.toml isn't a hub's id";
      out.push_back(std::move(h));
      continue;
    }
    h.name = cfg->name.empty() ? fs::path(k.path).filename().string() : cfg->name;
    if (!cfg->name.empty() && cfg->name != was) renamed[k.id] = cfg->name;
    h.notice = cfg->notice;
    h.trusted = !cfg->id.empty() && is_trusted(cfg->id, k.path);  // with no id in hub.toml it is no hub to the apps either
    out.push_back(std::move(h));
  }
  for (const auto& [id, name] : renamed) keep_name(id, name);
  return out;
}

json info_json(const HubInfo& h) {
  json j = {
      {"id", h.id},
      {"path", h.path},
      {"shown", h.shown},
      {"place", h.place},
      {"name", h.name},
  };
  // `missing` says a hub can't be used, as every app reads it: its folder is gone (missing alone), or it is there and is no hub
  // (notHub), or its hub.toml can't be read (problem). Whoever says why reads notHub and problem first.
  if (h.missing || h.not_hub || !h.problem.empty()) j["missing"] = true;
  if (h.not_hub) j["notHub"] = true;
  else if (!h.problem.empty()) j["problem"] = h.problem;
  if (!h.missing && !h.not_hub && h.problem.empty()) j["trusted"] = h.trusted;
  if (h.counted) j["notes"] = h.notes;
  if (!h.notice.empty()) j["notice"] = h.notice;
  if (!h.conflicts.empty()) j["conflicts"] = h.conflicts;
  return j;
}

// A word of a command that is typed again as it is printed: in quotes where the shell would read it as something else.
std::string typed(const std::string& s) {
  if (!s.empty() && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./:@%+=,") == std::string::npos) return s;
  std::string out = "'";
  for (const char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
  return out + "'";
}

HubInfo find_hub(const std::string& word) {
  const auto all = list_infos();
  std::error_code ec;
  const fs::path abs = fs::weakly_canonical(fs::absolute(word), ec);
  const std::string abs_str = ec ? fs::absolute(word).lexically_normal().string() : abs.string();

  std::vector<HubInfo> hits;
  for (const auto& h : all) {
    std::error_code hec;
    const fs::path hp = fs::weakly_canonical(fs::absolute(h.path), hec);
    const std::string hp_str = hec ? h.path : hp.string();
    if (h.id == word || hp_str == abs_str) hits.push_back(h);
  }
  if (hits.empty()) {
    for (const auto& h : all)
      if (h.name == word) hits.push_back(h);
  }
  if (hits.empty()) {  // one that can't be read is also found by its folder's name, as before its own was kept
    for (const auto& h : all)
      if ((h.missing || h.not_hub || !h.problem.empty()) && fs::path(h.path).filename().string() == word) hits.push_back(h);
  }
  if (hits.size() == 1) return hits[0];
  if (hits.size() > 1) {
    std::string paths;
    for (const auto& h : hits) paths += (paths.empty() ? "" : ", ") + h.path;
    throw HubError(std::to_string(hits.size()) + " hubs are called " + word + ": name one by its folder (" + paths + ")", 2);
  }
  // Also allow inspecting an unregistered folder containing `.paperboat/hub.toml` directly by path.
  if (std::error_code dec; fs::is_directory(abs_str, dec)) {
    if (const auto cfg = peek_hub(abs_str); cfg && !cfg->id.empty()) {
      HubInfo h;
      h.id = cfg->id, h.path = abs_str, h.shown = tilde(abs_str), h.place = place_of(abs_str), h.name = cfg->name, h.notice = cfg->notice;
      h.trusted = is_trusted(cfg->id, abs_str);
      return h;
    }
  }
  throw HubError("no hub '" + word + "' · paperboat hub list shows them", 2);
}

void print_table(const std::vector<std::string>& head, const std::vector<std::vector<std::string>>& rows) {
  std::vector<std::size_t> w(head.size(), 0);
  for (std::size_t i = 0; i < head.size(); ++i) w[i] = head[i].size();
  for (const auto& r : rows)
    for (std::size_t i = 0; i < r.size() && i < w.size(); ++i) w[i] = std::max(w[i], r[i].size());
  const auto emit = [&](const std::vector<std::string>& r) {
    for (std::size_t i = 0; i < r.size(); ++i) {
      if (i > 0) std::cout << "   ";
      if (i + 1 == r.size()) std::cout << r[i];
      else std::cout << std::left << std::setw(static_cast<int>(w[i])) << r[i];
    }
    std::cout << "\n";
  };
  emit(head);
  for (const auto& r : rows) emit(r);
}

std::string place_label(const std::string& place) {
  if (place == "google-drive") return "Google Drive";
  if (place == "onedrive") return "OneDrive";
  if (place == "dropbox") return "Dropbox";
  if (place == "icloud") return "iCloud Drive";
  return "Local";
}

std::string default_hub_folder(const std::string& name) {
  if (!valid_hub_name(name))
    throw HubError("\"" + name + "\" is a hub's name, not a folder: paperboat hub new <name> --in <folder>", 2);
  const std::string h = home_dir();
  return (fs::path(h.empty() ? "." : h) / "Documents" / "paperboat" / name).string();
}

// ── what a hub's verbs say when its folder or hub.toml can't be used ──

void need_hub(const HubInfo& h) {
  if (h.missing)
    throw HubError("can't find " + h.name + "'s folder (" + h.shown + ") · paperboat hub move " + typed(h.name) + " <folder> points to where it is now", 2,
                   json{{"missing", true}});
  if (h.not_hub)
    throw HubError(h.shown + " is not a hub (it has no " + std::string(kMetaDir) + "/" + kConfigFile + ") · paperboat hub new " + typed(h.name) + " --in " + h.shown +
                       " makes it one",
                   2, json{{"missing", true}, {"notHub", true}});
  if (!h.problem.empty()) throw HubError("can't read " + h.name + "'s hub.toml: " + h.problem, 2, json{{"missing", true}, {"problem", h.problem}});
}

// A hub's settings, read where its verbs need them.
HubConfig config_of(const HubInfo& h) {
  const auto cfg = peek_hub(h.path);
  if (!cfg) throw HubError(h.shown + " is not a hub", 2);
  return *cfg;
}

// The example `dir` is, or is in, refused as a hub: an example is read-only and opens where it is, so no hub is made in it, none
// is listed from it.
void not_example(const fs::path& dir) {
  if (const std::string x = example_above(dir); !x.empty())
    throw HubError(tilde(dir.string()) + " is the example " + x + ", read-only · paperboat example copy " + x + " --to <folder> makes a hub of it", 2);
}

// One setting as Malachite's Hub#set takes it (settings.ts of the page, `paperboat hub config`): the value trimmed; keep one of 90d,
// 1y, always; a name or an author never empty and never holding a quote or a line break; the ignore as typed. Written to the file as
// the text it is, and logged. Returns what it was.
std::string set_setting(const HubInfo& h, const std::string& key, const std::string& value) {
  const std::string v = trimmed(value);
  if (key == "keep" && v != "90d" && v != "1y" && v != "always") throw HubError("keep is one of 90d, 1y, always", 2);
  if ((key == "name" || key == "author") && (v.empty() || v.find_first_of("\n\"") != std::string::npos))
    throw HubError(key + " can't be empty or hold quotes", 2);
  if (!valid_utf8(v)) throw HubError(key + " must be text in UTF-8", 2);
  refuse_linked(h.path);
  const HubConfig cfg = config_of(h);
  const std::string from = key == "name" ? cfg.name : key == "author" ? cfg.author
                                                  : key == "keep"     ? cfg.keep
                                                                      : cfg.ignore;
  if (from == v) return from;
  update_hub_key(h.path, key, v);
  log_event(h.path, cfg, "hub.config", {{"key", key}, {"from", from}, {"to", v}});
  return from;
}

// ── moving a hub's folder ──

timespec mtime_of(const struct stat& st) {
#ifdef __APPLE__
  return st.st_mtimespec;
#else
  return st.st_mtim;
#endif
}
timespec atime_of(const struct stat& st) {
#ifdef __APPLE__
  return st.st_atimespec;
#else
  return st.st_atim;
#endif
}

[[noreturn]] void copy_failed(const fs::path& what, int e) { throw HubError(what.filename().string() + " couldn't be copied: " + plain_errno(e), 1); }

// The extended attributes (macOS: Finder's tags and comments; Linux: the `user.` ones, the others are the system's) of what is open
// as `in`, given to `out`. A disk that keeps none, or takes one less, still holds the files: it stops no move.
void copy_attributes(int in, int out) {
#if defined(__APPLE__)
  (void)::fcopyfile(in, out, nullptr, COPYFILE_XATTR);
#elif defined(__linux__)
  const ssize_t size = ::flistxattr(in, nullptr, 0);
  if (size <= 0) return;
  std::string names(static_cast<std::size_t>(size), '\0');
  const ssize_t got = ::flistxattr(in, names.data(), names.size());
  names.resize(got > 0 ? static_cast<std::size_t>(got) : 0);
  for (std::size_t at = 0; at < names.size();) {
    const std::string name = names.c_str() + at;
    at += name.size() + 1;
    if (!name.starts_with("user.")) continue;
    const ssize_t length = ::fgetxattr(in, name.c_str(), nullptr, 0);
    if (length < 0) continue;
    std::string value(static_cast<std::size_t>(length), '\0');
    if (::fgetxattr(in, name.c_str(), value.data(), value.size()) == length) (void)::fsetxattr(out, name.c_str(), value.data(), value.size(), 0);
  }
#else
  (void)in, (void)out;
#endif
}

// One regular file copied whole: every write checked, its mode, its dates and its extended attributes the original's, synced. The
// empty parts of a sparse file take no room in the copy either.
void copy_regular(const fs::path& from, const fs::path& to, const struct stat& st) {
  const int in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (in < 0) copy_failed(from, errno);
  const int out = ::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (out < 0) {
    const int e = errno;
    ::close(in);
    copy_failed(to, e);
  }
  int err = 0;
  std::vector<char> buf(1 << 20);
  const bool sparse = static_cast<long long>(st.st_blocks) * 512 < static_cast<long long>(st.st_size);
  const std::size_t step = sparse ? std::size_t{64} << 10 : buf.size();  // what is skipped, if it is all zeros, or written at once
  for (;;) {
    const ssize_t n = ::read(in, buf.data(), buf.size());
    if (n < 0) {
      if (errno == EINTR) continue;
      err = errno;
      break;
    }
    if (n == 0) break;
    for (std::size_t at = 0; at < static_cast<std::size_t>(n);) {
      const std::size_t part = std::min(step, static_cast<std::size_t>(n) - at);
      if (sparse && std::all_of(buf.data() + at, buf.data() + at + part, [](char c) { return c == '\0'; })) {
        if (::lseek(out, static_cast<off_t>(part), SEEK_CUR) < 0) {
          err = errno;
          break;
        }
        at += part;
        continue;
      }
      const ssize_t w = ::write(out, buf.data() + at, part);
      if (w < 0 && errno == EINTR) continue;
      if (w <= 0) {
        err = w < 0 ? errno : EIO;
        break;
      }
      at += static_cast<std::size_t>(w);
    }
    if (err) break;
  }
  if (!err && sparse) {  // it may end in a skipped part
    const off_t end = ::lseek(out, 0, SEEK_CUR);
    if (end < 0 || ::ftruncate(out, end) != 0) err = errno;
  }
  if (!err) copy_attributes(in, out);
  const timespec times[2] = {atime_of(st), mtime_of(st)};
  if (!err && ::fchmod(out, st.st_mode & 07777) != 0) err = errno;
  if (!err && ::futimens(out, times) != 0) err = errno;
  if (!err && ::fsync(out) != 0) err = errno;
  ::close(in);
  if (::close(out) != 0 && !err) err = errno;
  if (err) copy_failed(to, err);
}

// The tree at `from` made at `to` (which isn't there yet): files with their contents, modes, dates and extended attributes, folders
// the same, links as links. What it can't copy (a socket, a device) stops it, in words.
void copy_tree(const fs::path& from, const fs::path& to) {
  struct stat st{};
  if (::lstat(from.c_str(), &st) != 0) copy_failed(from, errno);
  if (S_ISDIR(st.st_mode)) {
    if (::mkdir(to.c_str(), 0700) != 0) copy_failed(to, errno);
    std::error_code ec;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) copy_tree(it->path(), to / it->path().filename());
    if (ec) copy_failed(from, ec.value());
    const int in = ::open(from.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW), out = ::open(to.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (in >= 0 && out >= 0) copy_attributes(in, out);
    if (in >= 0) ::close(in);
    if (out >= 0) ::close(out);
    const timespec times[2] = {atime_of(st), mtime_of(st)};
    if (::chmod(to.c_str(), st.st_mode & 07777) != 0) copy_failed(to, errno);
    if (::utimensat(AT_FDCWD, to.c_str(), times, 0) != 0) copy_failed(to, errno);
  } else if (S_ISLNK(st.st_mode)) {
    std::error_code ec;
    const fs::path target = fs::read_symlink(from, ec);
    if (ec) copy_failed(from, ec.value());
    if (::symlink(target.c_str(), to.c_str()) != 0) copy_failed(to, errno);
    const timespec times[2] = {atime_of(st), mtime_of(st)};
    ::utimensat(AT_FDCWD, to.c_str(), times, AT_SYMLINK_NOFOLLOW);  // a link's own date is not worth a stop
  } else if (S_ISREG(st.st_mode)) {
    copy_regular(from, to, st);
  } else {
    throw HubError(from.filename().string() + " is a socket, a pipe or a device: it can't be copied to another disk", 1);
  }
}

// The first way the copy `b` differs from the tree `a`, in words, or "": a name, a kind, a mode, a size, a date, the bytes of a file,
// a link's target. A move removes the original only when this is "". `bytes` false: all but the bytes, which is quick.
std::string differs(const fs::path& a, const fs::path& b, bool bytes = true) {
  struct stat sa{}, sb{};
  if (::lstat(a.c_str(), &sa) != 0) return a.filename().string() + " can't be read";
  if (::lstat(b.c_str(), &sb) != 0) return b.filename().string() + " is not in the copy";
  const std::string name = a.filename().string();
  if ((sa.st_mode & S_IFMT) != (sb.st_mode & S_IFMT)) return name + " is another kind of thing in the copy";
  if (S_ISLNK(sa.st_mode)) {
    std::error_code ec1, ec2;
    return fs::read_symlink(a, ec1) == fs::read_symlink(b, ec2) && !ec1 && !ec2 ? "" : name + " leads elsewhere in the copy";
  }
  if ((sa.st_mode & 07777) != (sb.st_mode & 07777)) return name + " has another mode in the copy";
  if (const timespec x = mtime_of(sa), y = mtime_of(sb); x.tv_sec != y.tv_sec || x.tv_nsec != y.tv_nsec) return name + " has another date in the copy";
  if (S_ISREG(sa.st_mode)) {
    if (sa.st_size != sb.st_size) return name + " has another size in the copy";
    if (!bytes) return "";
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return name + " can't be read back";
    std::vector<char> x(1 << 20), y(1 << 20);
    while (fa) {
      fa.read(x.data(), static_cast<std::streamsize>(x.size()));
      fb.read(y.data(), static_cast<std::streamsize>(y.size()));
      if (fa.gcount() != fb.gcount() || !std::equal(x.begin(), x.begin() + fa.gcount(), y.begin())) return name + " has other contents in the copy";
    }
    return "";
  }
  if (!S_ISDIR(sa.st_mode)) return "";
  std::error_code ec;
  std::vector<std::string> names_a, names_b;
  for (const auto& e : fs::directory_iterator(a, ec)) names_a.push_back(e.path().filename().string());
  if (ec) return name + " can't be listed";
  for (const auto& e : fs::directory_iterator(b, ec)) names_b.push_back(e.path().filename().string());
  if (ec) return name + " can't be listed in the copy";
  std::ranges::sort(names_a), std::ranges::sort(names_b);
  if (names_a != names_b) return name + " holds other names in the copy";
  for (const auto& n : names_a)
    if (const std::string d = differs(a / n, b / n, bytes); !d.empty()) return d;
  return "";
}

// The hidden folder beside `to` where a copy from another disk is made.
fs::path copy_beside(const fs::path& to) { return to.parent_path() / ("." + to.filename().string() + ".moving-" + std::to_string(::getpid())); }

// The folder `from` at `to`: renamed where both are one disk. A rename that finds another disk (EXDEV, and only that) copies the whole
// tree beside `to`, checks it against the original, and puts it in place: the original stays until the caller has done the rest.
// What a failed copy made is removed, and the original is as it was. True: a copy was made and the original is still there.
bool move_folder(const fs::path& from, const fs::path& to, const std::string& name) {
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  if (ec) throw HubError(name + " couldn't be moved: " + to.parent_path().string() + " can't be made (" + plain_errno(ec.value()) + ")", 1);
  int err = 0;
  if (std::getenv("PAPERBOAT_TEST_EXDEV")) err = EXDEV;  // the tests' other disk
  else if (::rename(from.c_str(), to.c_str()) != 0) err = errno;
  if (!err) return false;
  if (err != EXDEV) throw HubError(name + " couldn't be moved: " + plain_errno(err), 1);
  const fs::path beside = copy_beside(to);
  const auto undo = [&] {
    std::error_code rc;
    fs::remove_all(beside, rc);
  };
  try {
    copy_tree(from, beside);
    if (const std::string d = differs(from, beside); !d.empty()) throw HubError("the copy isn't the same as the original (" + d + "): nothing was moved", 1);
  } catch (const HubError& e) {
    undo();
    throw HubError(name + " couldn't be moved: " + e.what() + " · it stays where it was", 1);
  }
  if (::rename(beside.c_str(), to.c_str()) != 0) {
    const int e = errno;
    undo();
    throw HubError(name + " couldn't be moved: " + plain_errno(e) + " · it stays where it was", 1);
  }
  return true;
}

// The packages a hub installed remember the folder it was in (installed.toml's hub_path). A move holds the record from before
// the folder moves, under the write lock the package commands take: none of them writes it meanwhile, and a hub whose record
// is taken doesn't move.
class PackageRecords {
 public:
  explicit PackageRecords(const std::string& hub) : file_(paths::home() / "packages" / "installed.toml") {
    std::error_code ec;
    if (!fs::is_directory(file_.parent_path(), ec)) return;  // no package was ever installed, and none is now
    lock_ = ::open((file_.parent_path() / "write.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock_ < 0) throw HubError("the packages record can't be locked: " + plain_errno(errno), 1);
    if (::flock(lock_, LOCK_EX | LOCK_NB) != 0) {
      ::close(lock_);
      throw HubError(hub + " couldn't be moved: a package command is running · wait for it, then move it again", 1);
    }
    // a package command that is refused meanwhile says who holds it, in these words
    const std::string who = "paperboat hub move " + hub + "\n";
    if (::ftruncate(lock_, 0) == 0) [[maybe_unused]]
      const auto n = ::write(lock_, who.data(), who.size());
  }
  ~PackageRecords() {
    if (lock_ < 0) return;
    [[maybe_unused]] const int gone = ::ftruncate(lock_, 0);
    ::close(lock_);
  }
  PackageRecords(const PackageRecords&) = delete;
  PackageRecords& operator=(const PackageRecords&) = delete;

  // The records of what was installed from `from` say `to`.
  void follow(const std::string& from, const std::string& to) const {
    if (std::error_code ec; lock_ < 0 || !fs::is_regular_file(file_, ec)) return;  // nothing recorded
    toml::table t;
    try {
      t = toml::parse_file(file_.string());
    } catch (const toml::parse_error& e) {
      throw HubError(file_.string() + " can't be read: " + std::string(e.description()), 1);
    }
    bool changed = false;
    if (auto* pk = t["package"].as_array())
      for (auto& node : *pk)
        if (auto* row = node.as_table())
          if (const auto at = (*row)["hub_path"].value<std::string>(); at && (*at == from || canonical_folder(*at) == canonical_folder(from))) {
            row->insert_or_assign("hub_path", to);
            changed = true;
          }
    if (!changed) return;
    std::ostringstream out;
    out << "# What Paperboat packages and loose app packages installed, and where (pb#254). Written by paperboat: edit with\n"
           "# `paperboat addon` and `paperboat package`.\n\n"
        << t << "\n";
    write_whole(file_, out.str());
  }

 private:
  fs::path file_;
  int lock_ = -1;
};

// What is kept for a hub (the list of hubs, its trust, the packages' record) says its new folder, all of it or none: each
// file's new bytes are safe on disk before any of them takes the old one's place, so a full disk or a read-only file leaves
// all three as they were.
void follow_move(const std::string& listed_id, const std::string& hub_id, const std::string& from, const fs::path& to,
                 const PackageRecords& records, Folder folder) {
  remember_hub(listed_id, to, [&] { move_trust(hub_id, from, to.string(), folder, [&] { records.follow(from, to.string()); }); });
}

// The recent list every app shares (<home>/recent.json) names a hub and the files in it by their paths: those follow the hub
// too. Only a convenience: a list that can't be read or written stays as it is, and undoes no move.
void move_recent(const std::string& from, const std::string& to) {
  const fs::path file = paths::home() / "recent.json";
  try {
    std::ifstream in(file, std::ios::binary);
    json store = json::parse(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), nullptr, false);
    if (!store.is_object() || !store.contains("recent") || !store["recent"].is_array()) return;
    json kept = json::array();
    bool any = false;
    for (json e : store["recent"]) {
      if (e.is_object() && e.contains("path") && e["path"].is_string())
        if (const std::string at = e["path"]; at == from || at.starts_with(from + "/")) e["path"] = to + at.substr(from.size()), any = true;
      // one opened at the new place already: the list has each once, the newest first
      const auto same = [&](const json& x) { return x.is_object() && e.is_object() && x.value("kind", json()) == e.value("kind", json()) && x.value("path", json()) == e.value("path", json()); };
      if (std::ranges::none_of(kept, same)) kept.push_back(std::move(e));
    }
    if (!any) return;
    store["recent"] = kept;
    write_whole(file, dump_json(store, 2) + "\n");
  } catch (const std::exception&) {  // as it was
  }
}

// A move that what is kept for the hub couldn't follow is undone: the folder goes back, or the copy made on another disk goes,
// and what says the new folder already (of the three, only the last failed) says the old one again.
[[noreturn]] void undo_move(const std::string& name, const std::string& listed_id, const std::string& hub_id, const fs::path& from, const fs::path& to,
                            bool copied, const PackageRecords& records, const std::string& why) {
  const std::string stays = name + " couldn't be moved: " + why + " · it stays where it was";
  const auto attempt = [](const auto& write) {
    try {
      write();
    } catch (const std::exception&) {
      // it can't be written now: the move's own failure is what is said
    }
  };
  const auto say_old = [&] {
    attempt([&] {
      if (std::ranges::any_of(load_known(), [&](const KnownHub& k) { return k.id == listed_id && k.path == to.string(); })) remember_hub(listed_id, from);
    });
    attempt([&] { move_trust(hub_id, to.string(), from.string(), Folder::kMoved); });
    attempt([&] { records.follow(to.string(), from.string()); });
  };
  std::error_code ec;
  if (copied) {
    say_old();
    fs::remove_all(to, ec);
    throw HubError(ec ? stays + ", and a copy of it is left in " + tilde(to.string()) : stays, 1);
  }
  fs::rename(to, from, ec);
  if (!ec) {
    say_old();
    throw HubError(stays, 1);
  }
  // it can't go back: the list still names the old folder, so the hub is found again by pointing at it (by its id: a hub whose
  // folder is gone has that folder's name). Its trust goes there now, while it is known to be the folder that was moved
  attempt([&] { move_trust(hub_id, from.string(), to.string(), Folder::kMoved); });
  throw HubError(name + " is at " + tilde(to.string()) + " now, but " + why + " · paperboat hub move " + typed(listed_id) + " " + typed(to.string()) + " points to it", 1);
}

// ── a move or a restore that was stopped part way ──

bool is_there(const fs::path& p) {
  std::error_code ec;
  return fs::exists(fs::symlink_status(p, ec));
}

bool is_hub(const fs::path& p, const std::string& id) {
  try {
    const auto cfg = peek_hub(p);
    return cfg && cfg->id == id;
  } catch (const HubError&) {
    return false;
  }
}

// Whether `part` holds nothing but what a copy of `whole` holds that was stopped: names `whole` has, of the same kind, a link to
// the same place, and of each file its first bytes.
bool part_of(const fs::path& part, const fs::path& whole) {
  struct stat sp{}, sw{};
  if (::lstat(part.c_str(), &sp) != 0 || ::lstat(whole.c_str(), &sw) != 0 || (sp.st_mode & S_IFMT) != (sw.st_mode & S_IFMT)) return false;
  std::error_code ec, wc;
  if (S_ISLNK(sp.st_mode)) return fs::read_symlink(part, ec) == fs::read_symlink(whole, wc) && !ec && !wc;
  if (S_ISREG(sp.st_mode)) {
    std::ifstream p(part, std::ios::binary), w(whole, std::ios::binary);
    if (!p || !w || sp.st_size > sw.st_size) return false;
    std::vector<char> x(1 << 20), y(1 << 20);
    for (;;) {
      p.read(x.data(), static_cast<std::streamsize>(x.size()));
      const std::streamsize n = p.gcount();
      if (n == 0) return p.eof();
      w.read(y.data(), n);
      if (w.gcount() != n || !std::equal(x.begin(), x.begin() + n, y.begin())) return false;
    }
  }
  if (!S_ISDIR(sp.st_mode)) return false;
  fs::directory_iterator it(part, ec);
  for (const fs::directory_iterator end; !ec && it != end; it.increment(ec))
    if (!part_of(it->path(), whole / it->path().filename())) return false;
  return !ec;
}

// Where the list says a hub is, or "".
std::string listed_folder(const std::string& id) {
  for (const auto& k : load_known())
    if (k.id == id) return k.path;
  return "";
}

// A move that was stopped, by what is there now. The hub is where the list says; what the move made of it elsewhere goes only when
// it holds nothing the hub hasn't, and its old folder is never touched. False: it can't be told now, or there is still something to do.
bool settle_move(const json& n) {
  const std::string id = n.at("id"), hub_id = n.at("hub"), name = n.at("name");
  const fs::path from = n.at("from").get<std::string>(), to = n.at("to").get<std::string>(), copy = n.at("copy").get<std::string>();
  const std::string listed = listed_folder(id);
  const fs::path now = listed.empty() ? from : fs::path(listed);
  const auto say = [&](const std::string& what) { std::cerr << "paperboat: a move of " << name << " was stopped part way: " << what << "\n"; };
  const auto look = [&](const fs::path& at, const std::string& is) {
    say(name + " is in " + tilde(now.string()) + ", and " + tilde(at.string()) + " " + is + " · look into it, then remove it by hand");
  };
  const auto remove = [&](const fs::path& at) {
    std::error_code ec, sc;
    // the hub itself by another way (a link or a mount made since) is no copy of it
    if (fs::canonical(at, ec) != at || fs::equivalent(at, now, sc) || ec || sc) return look(at, "was to be a copy of it");
    fs::remove_all(at, ec);
    if (ec) look(at, "is a copy of it that couldn't be removed (" + plain_errno(ec.value()) + ")");
    else say(name + " is in " + tilde(now.string()) + ", and the copy that was being made is removed");
  };
  if (!is_there(to.parent_path())) return false;  // its disk isn't here
  if (is_there(now) && is_there(copy)) {
    if (part_of(copy, now)) remove(copy);
    else look(copy, "is an unfinished copy with something in it that isn't there");
    return true;
  }
  if (now == to) {
    std::optional<HubConfig> other;
    try {
      other = peek_hub(from);
    } catch (const HubError&) {  // it can't be told: looked at by hand
    }
    if (is_there(from) && (!other || other->id == hub_id)) look(from, "is its old folder, or what is left of it");
    return true;
  }
  if (!is_there(now)) {
    if (now != from || !is_hub(to, hub_id)) return false;
    say(name + " is in " + tilde(to.string()) + " now · paperboat hub move " + typed(id) + " " + typed(to.string()) + " points to it");
    move_trust(hub_id, from.string(), to.string(), Folder::kMoved);
    return false;  // said until it is done
  }
  if (now != from || !is_hub(to, hub_id)) return true;
  // the copy was in place, and what is kept for the hub may name it already: all of it says the hub's folder again
  PackageRecords(name).follow(to.string(), from.string());
  move_trust(hub_id, to.string(), from.string(), Folder::kMoved);
  if (differs(from, to).empty()) remove(to);
  else look(to, "is a copy that isn't the same");
  return true;
}

// A restore that was stopped: what it left behind goes, and how to finish it or go back is said.
bool settle_restore(const json& n) {
  const std::string id = n.at("id"), name = n.at("name"), version = n.at("version"), rel = n.at("path");
  const std::string listed = listed_folder(id);
  const fs::path root = listed.empty() ? fs::path(n.at("root").get<std::string>()) : fs::path(listed);
  if (!is_hub(root, id)) return false;  // its folder isn't here now
  const long long pid = n.at("pid");
  clear_stopped_git(id, pid);
  if (!n.contains("before")) return true;  // it had written nothing yet
  try {
    History(root, *peek_hub(root)).drop_stopped(version, rel, pid);
  } catch (const HubError&) {
    // a version Git can't read: what is left stays, and the rest is said
  }
  const auto again = [&](const std::string& v) {
    return "paperboat hub restore " + typed(listed.empty() ? root.string() : id) + " " + v + (rel.empty() ? "" : " " + typed(rel));
  };
  std::cerr << "paperboat: a restore of " << (rel.empty() ? name : name + " · " + rel) << " from " << version << " was stopped part way: some files may be that version's now · "
            << again(version) << " finishes it, " << again(n.at("before")) << " goes back\n";
  return true;
}

}  // namespace

std::string name_of(const fs::path& root) {
  const auto config = peek_hub(root);
  return config ? config->name : "";
}

std::string id_of(const fs::path& root) {
  const auto config = peek_hub(root);
  return config ? config->id : "";
}

bool valid_hub_name(const std::string& name) {
  return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\\"\n") == std::string::npos && valid_utf8(name);
}

std::string classify_category(const std::string& posix_rel) {
  const std::string lower = text::lower(posix_rel);
  // 1. runs: root or nested `runs/` folder, OR `.pbr` (runs wins over .md/media inside runs/)
  if (lower.starts_with("runs/") || lower.find("/runs/") != std::string::npos || lower.ends_with(".pbr")) return "runs";
  // 2. notes: .md
  if (lower.ends_with(".md")) return "notes";
  // 3. models: .mo, .psf, .pst, .pss
  if (ends_with_any(lower, {".mo", ".psf", ".pst", ".pss"})) return "models";
  // 4. media: images, video, audio (including .diagram.svg)
  if (ends_with_any(lower, {".png", ".webp", ".svg", ".jpg", ".jpeg", ".gif", ".avif", ".bmp",
                            ".mp4", ".m4v", ".webm", ".mov", ".ogv",
                            ".mp3", ".m4a", ".wav", ".ogg", ".oga", ".flac"})) {
    return "media";
  }
  // 5. others: all remaining visible files
  return "others";
}

bool folds(const fs::path& root) {
  std::error_code ec;
  return fs::exists(root / ".paperboat" / "HUB.TOML", ec);
}

std::vector<std::string> other_case(const fs::path& root, const std::vector<std::string>& files) {
  std::map<std::string, std::optional<std::set<std::string>>> folders;  // the names in each, read once; none: it can't be read
  const std::function<bool(const std::string&)> has = [&](const std::string& rel) {
    const std::size_t cut = rel.rfind('/');
    const std::string dir = cut == std::string::npos ? "" : rel.substr(0, cut);
    if (!dir.empty() && !has(dir)) return false;
    const auto [names, fresh] = folders.try_emplace(dir);
    if (fresh) {
      std::error_code failed;
      std::set<std::string> read;
      for (fs::directory_iterator it(root / dir, failed), end; !failed && it != end; it.increment(failed)) read.insert(composed(it->path().filename().string()));
      if (!failed) names->second = std::move(read);
    }
    return !names->second || names->second->contains(composed(cut == std::string::npos ? rel : rel.substr(cut + 1)));
  };
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& f : files)
    if (!has(f) && fs::exists(fs::symlink_status(root / f, ec))) out.push_back(f);  // one that is gone has no name
  return out;
}

std::function<std::string(const std::string&, bool)> left_out(const std::string& patterns, bool folding) {
  return [rules = compile_ignore(patterns, folding)](const std::string& rel, bool is_dir) { return ignored_by(rules, rel, is_dir); };
}

std::vector<std::string> git_ignore(const std::string& patterns, bool folding) {
  const auto unsaid = [&](const std::string& tok) {
    return tok.find('?') != std::string::npos || tok.find("**") != std::string::npos ||
           (folding && std::ranges::any_of(tok, [](unsigned char c) { return c >= 0x80; }));
  };
  std::vector<std::string> out;
  std::istringstream in(composed(patterns));
  for (std::string tok; in >> tok;) {
    if (tok.starts_with('#')) continue;
    if (tok.starts_with('!') && unsaid(tok)) {
      out.clear();
      continue;
    }
    while (tok.ends_with("//")) tok.pop_back();
    std::string line;
    for (const char c : tok) {
      if (c == '[' || c == '\\') line += '\\';
      line += c == '?' ? "[ -~]" : std::string(1, c);
    }
    out.push_back(line);
  }
  return out;
}

std::string place_of(const std::string& path) {
  std::string s = path;
  std::replace(s.begin(), s.end(), '\\', '/');
  const std::string l = text::lower(s);
  if (l.find("/library/mobile documents/com~apple~clouddocs") != std::string::npos || l.find("/icloud drive") != std::string::npos ||
      l.find("/iclouddrive") != std::string::npos)
    return "icloud";
  if (l.find("/dropbox") != std::string::npos || l.find("/library/cloudstorage/dropbox") != std::string::npos) return "dropbox";
  if (l.find("/onedrive") != std::string::npos || l.find("/library/cloudstorage/onedrive-") != std::string::npos) return "onedrive";
  if (l.find("/google drive") != std::string::npos || l.find("/googledrive") != std::string::npos || l.find("/my drive") != std::string::npos)
    return "google-drive";
  return "local";
}

std::optional<std::string> hub_text(const fs::path& root) {
  const fs::path file = config_path(root);
  const auto unread = [&](const std::string& why) {
    HubError e("can't read " + file.string() + ": " + why, 2);
    e.reason = why;
    return e;
  };
  std::error_code ec;
  const fs::file_status is = fs::status(file, ec);
  if (is.type() == fs::file_type::not_found) return std::nullopt;
  if (ec) throw unread(plain_errno(ec.value()));  // .paperboat/ itself may be closed: what is in it isn't known
  if (!fs::is_regular_file(is)) throw unread("it isn't a file");
  std::string text;
  try {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw unread(plain_errno(errno));
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  } catch (const std::ios_base::failure&) {  // the drive fails as it is read
    throw unread(plain_errno(errno));
  }
  if (trimmed(text).empty()) throw unread("the file is empty");
  return text;
}

void refuse_linked(const fs::path& root, bool packages) {
  std::vector<fs::path> own = {root / kMetaDir, config_path(root)};
  if (packages) own.push_back(root / "packages");
  for (const auto& at : own) {
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(at, ec)))
      throw HubError(said::words("paperboat.msg.hub-link", {{"path", at.string()}}), 2, {{"msg", "paperboat.msg.hub-link"}});
  }
}

bool valid_hub_id(const std::string& id) {
  return !id.empty() && id.size() <= 64 && std::ranges::all_of(id, [](unsigned char ch) { return std::isalnum(ch) || ch == '_' || ch == '-'; });
}

std::string example_at(const fs::path& folder) {
  std::error_code ec;
  if (folder.empty() || !fs::is_regular_file(folder / "example.toml", ec)) return "";
  const fs::path here = fs::weakly_canonical(fs::absolute(folder), ec);
  if (ec) return "";
  const fs::path group = here.parent_path(), in = fs::weakly_canonical(group.parent_path(), ec);
  if (ec) return "";
  std::vector<fs::path> roots{paths::home() / "examples", paths::home() / "cache" / "examples",
                              paths::exe_dir().parent_path().parent_path() / "paperboat-examples"};
  if (const char* d = std::getenv("PAPERBOAT_EXAMPLES_DIR"); d && *d) roots.emplace_back(d);
  for (const auto& r : roots) {
    std::error_code rc;
    if (const fs::path c = fs::weakly_canonical(r, rc); !rc && c == in) return group.filename().string() + "/" + here.filename().string();
  }
  return "";
}

std::string example_above(const fs::path& folder) {
  std::error_code ec;
  fs::path d = fs::weakly_canonical(fs::absolute(folder), ec);
  if (ec) return "";
  for (;; d = d.parent_path()) {
    if (const std::string x = example_at(d); !x.empty()) return x;
    if (!d.has_parent_path() || d.parent_path() == d) return "";
  }
}

// Malachite's activity log (Hub#log): one JSON line a step in .paperboat/log/<machine>/<year-month>.jsonl, the file per machine and
// month so two machines never write the same file. A log that can't be written (a link in its way, a full disk) doesn't undo the step it
// records: it says so on stderr.
void log_event(const fs::path& root, const HubConfig& cfg, const std::string& action, const json& details) {
  if (!example_above(root).empty()) return;  // an example is never written to
  try {
    struct timeval tv{};
    ::gettimeofday(&tv, nullptr);
    const std::string time = iso_utc_from_ms(static_cast<std::int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000);
    nlohmann::ordered_json e = {{"time", time}, {"actor", cfg.author.empty() ? default_author() : cfg.author}, {"action", action}};
    if (!details.is_null()) e["details"] = details;
    const fs::path dir = root / kMetaDir / "log" / machine_name(), file = dir / (time.substr(0, 7) + ".jsonl");
    // nothing of it written through a link: not the folders on the way, not the file
    for (const fs::path& at : {root / kMetaDir, root / kMetaDir / "log", dir, file}) {
      struct stat st{};
      if (::lstat(at.c_str(), &st) == 0 && S_ISLNK(st.st_mode)) throw std::runtime_error(at.string() + " is a link");
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) throw std::runtime_error(plain_errno(ec.value()));
    const std::string line = e.dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
    const int fd = ::open(file.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0666);
    if (fd < 0) throw std::runtime_error(plain_errno(errno));
    const ssize_t n = ::write(fd, line.data(), line.size());
    const int err = n == static_cast<ssize_t>(line.size()) ? 0 : (n < 0 ? errno : EIO);
    ::close(fd);
    if (err) throw std::runtime_error(plain_errno(err));
  } catch (const std::exception& e) {
    std::cerr << "paperboat: " << action << " not logged: " << e.what() << "\n";
  }
}

// What was thrown away in a folder before it was a hub stays there to put back: each entry of its apps' own trash goes into the hub's,
// the one every app shows in a hub (one format: paperboat/trash/trash.hpp). An entry is renamed, never over another (where its id is
// taken, its own gets a number) nor through a link, and nothing is deleted. Returns what stays where it is: [{ path, why }].
json take_old_trash(const fs::path& dir) {
  const auto type = [](const fs::path& p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type();
  };
  const auto folder = [&](const fs::path& p) { return type(p) == fs::file_type::directory; };
  const fs::path to = dir / kMetaDir / "trash";
  json left = json::array();
  const auto stays = [&](const fs::path& p, const std::string& why) { left.push_back({{"path", p.lexically_relative(dir).generic_string()}, {"why", why}}); };
  for (const char* app : {".simplicial", ".articula", ".julix"}) {
    const fs::path from = dir / app / "trash";
    if (!folder(dir / app) || !folder(from)) continue;
    std::error_code ec;
    std::vector<std::string> ids;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
      const std::string id = it->path().filename().string();
      const bool named = std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
      if (named && folder(it->path())) ids.push_back(id);  // anything else is no entry: the app doesn't show it
    }
    if (ec) stays(from, plain_errno(ec.value()));
    if (ids.empty()) continue;
    if (folder(dir / kMetaDir)) fs::create_directory(to, ec);
    if (!folder(dir / kMetaDir) || !folder(to)) {
      stays(from, ec ? plain_errno(ec.value()) : std::string(kMetaDir) + "/trash isn't a folder of the hub's own");
      continue;
    }
    std::sort(ids.begin(), ids.end());
    for (const std::string& id : ids) {
      fs::path at = to / id;
      for (int n = 2; fs::exists(fs::file_status(type(at))); ++n) at = to / (id + "-" + std::to_string(n));
      fs::rename(from / id, at, ec);
      if (ec) stays(from / id, plain_errno(ec.value()));
    }
  }
  return left;
}

bool is_conflict_copy(const std::string& filename) {
  static const std::regex r1(R"(\([^)]*conflicted copy[^)]*\))", std::regex::icase);
  static const std::regex r2(R"(\.sync-conflict-\d{8}-\d{6})");
  static const std::regex r3(R"(\.conflict\d+$)");
  return std::regex_search(filename, r1) || std::regex_search(filename, r2) || std::regex_search(filename, r3);
}

json compute_overview(const fs::path& root, std::size_t recent_limit) {
  std::error_code ec;
  const fs::path canon = fs::weakly_canonical(fs::absolute(root), ec);
  if (ec || !fs::is_directory(canon, ec)) throw HubError("can't find hub folder: " + root.string(), 2);
  const auto cfg = peek_hub(canon);
  if (!cfg || cfg->id.empty()) throw HubError(canon.string() + " is not a hub: no .paperboat/hub.toml", 2);

  const std::size_t limit = std::clamp<std::size_t>(recent_limit, 1, 100);
  bool ok = false;
  auto files = scan_visible_files(canon, cfg->ignore, &ok);
  if (!ok) throw HubError("hub folder is unavailable: " + canon.string(), 2);

  OverviewStats stats;
  std::set<std::string> runs;  // each run once: the folder (or single file) straight under runs/
  std::size_t md = 0, mo = 0;  // the totals line's own counts: the .md files and the .mo, .psf and .pst files, by name as typed
  const auto ends = [](const std::string& s, const char* tail) { return s.ends_with(tail); };
  std::vector<const VisibleFile*> dated;
  for (const auto& f : files) {
    ++stats.files;
    stats.bytes += f.size;
    if (f.category == "notes") ++stats.notes;
    else if (f.category == "models") ++stats.models;
    else if (f.category == "runs") ++stats.runs;
    else if (f.category == "media") ++stats.media;
    else ++stats.others;
    md += ends(f.rel, ".md");
    mo += ends(f.rel, ".mo") || ends(f.rel, ".psf") || ends(f.rel, ".pst");
    if (const std::string run = run_of(f.rel); !run.empty()) runs.insert(run);
    if (f.dated) dated.push_back(&f);
  }

  // the newest first, one row a file; the same instant by path, in byte order
  std::ranges::sort(dated, [](const VisibleFile* a, const VisibleFile* b) {
    if (a->mtime_sec != b->mtime_sec) return a->mtime_sec > b->mtime_sec;
    if (a->mtime_nsec != b->mtime_nsec) return a->mtime_nsec > b->mtime_nsec;
    return a->rel < b->rel;
  });

  json recent = json::array();
  const std::size_t take = std::min(limit, dated.size());
  for (std::size_t i = 0; i < take; ++i) {
    recent.push_back({
        {"path", dated[i]->rel},
        {"category", dated[i]->category},
        {"modifiedAt", iso_utc_from_ms(dated[i]->ms())},
        {"size", dated[i]->size},
    });
  }

  return {
      {"id", cfg->id},
      {"name", cfg->name},
      {"author", cfg->author},
      {"created", cfg->created},
      {"keep", cfg->keep},
      {"ignore", cfg->ignore},
      {"schema", cfg->schema},
      {"place", place_of(canon.string())},
      // the totals line, as it always was: .md files, the runs straight under runs/ (a run of 30 files is one run), the .mo, .psf and
      // .pst files, and the overview's own files and bytes. The five categories are fileTypes, and are not repeated here.
      {"holds", {
                    {"notes", md},
                    {"runs", runs.size()},
                    {"models", mo},
                    {"files", stats.files},
                    {"bytes", stats.bytes},
                }},
      {"fileTypes", {
                        {"notes", stats.notes},
                        {"models", stats.models},
                        {"runs", stats.runs},
                        {"media", stats.media},
                        {"others", stats.others},
                    }},
      {"recent", recent},
  };
}

int run_command(const std::string& id, const std::vector<std::string>& pos, const std::string& in_dir,
                const std::string& limit_str, bool json_out, bool no_counts) {
  auto need = [&](std::size_t i, const std::string& what) -> std::string {
    if (i >= pos.size() || pos[i].empty()) throw HubError("which " + what + "? paperboat hub --help", 2);
    return pos[i];
  };
  if ((id == "hub.trust" || id == "hub.untrust" || id == "hub.new") && for_guests())
    throw HubError("which hubs you trust can't be changed from a shared hub: only by you, on this computer", 2);
  const auto sync_state = [](const HubInfo& h) { return h.place == "local" ? std::string("on this computer") : place_label(h.place) + "'s app syncs it"; };

  // --json is read by an app, which shows none of it: what was stopped waits for a command somebody reads
  if (!json_out) each_stopped([](const json& n) { return n["what"] == "move" ? settle_move(n) : settle_restore(n); });

  if (id == "hub.list") {
    auto all = list_infos();
    // --no-counts: for a list that shows none (the Launcher's)
    if (!no_counts)
      for (auto& h : all) count_files(h);
    if (json_out) {
      json out = json::array();
      for (const auto& h : all) out.push_back(info_json(h));
      std::cout << dump_json(out) << "\n";
      return 0;
    }
    if (all.empty()) {
      std::cout << "No hubs yet · paperboat hub new <name> makes one\n";
      return 0;
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& h : all) {
      const std::string st = h.missing              ? "can't find the folder"
                             : h.not_hub            ? "isn't a hub: no " + std::string(kMetaDir) + "/" + kConfigFile
                             : !h.problem.empty()   ? "can't read its hub.toml: " + h.problem
                             : !h.conflicts.empty() ? std::to_string(h.conflicts.size()) + " conflict cop" + (h.conflicts.size() == 1 ? "y" : "ies")
                             : !h.notice.empty()    ? "its hub.toml isn't valid TOML: read as Malachite reads it"
                                                    : sync_state(h);
      rows.push_back({h.name, place_label(h.place) + " · " + h.shown, st});
    }
    print_table({"HUB", "WHERE", "STATE"}, rows);
    return 0;
  }

  if (id == "hub.show") {
    HubInfo h = find_hub(need(0, "hub"));
    need_hub(h);
    count_files(h);
    std::size_t limit = 20;
    if (!limit_str.empty()) {
      try {
        limit = static_cast<std::size_t>(std::clamp<long long>(std::stoll(limit_str), 1, 100));
      } catch (const std::exception&) {
        throw HubError("--limit must be a number: at most 100 files are listed", 2);
      }
    }
    json out = compute_overview(h.path, limit);
    out["path"] = h.path;
    out["shown"] = h.shown;
    out["locationLabel"] = fs::path(h.path).filename().string();
    out["trusted"] = h.trusted;
    if (!h.notice.empty()) out["notice"] = h.notice;
    if (!h.conflicts.empty()) out["conflicts"] = h.conflicts;
    if (json_out) {
      std::cout << dump_json(out) << "\n";
      return 0;
    }
    const auto& holds = out["holds"];
    std::cout << h.name << "   " << place_label(h.place) << " · " << h.shown << "\n"
              << "holds       " << holds["notes"].get<std::size_t>() << " notes · " << holds["runs"].get<std::size_t>() << " runs · "
              << holds["models"].get<std::size_t>() << " models · " << holds["files"].get<std::size_t>() << " files · "
              << size_label(holds["bytes"].get<std::uint64_t>()) << "\n"
              << "made        " << out["created"].get<std::string>().substr(0, 10) << " by " << out["author"].get<std::string>()
              << " · hub format " << out["schema"].get<int>() << "\n";
    if (h.place != "local") std::cout << "sync        " << sync_state(h) << " (Paperboat syncs nothing itself)\n";
    std::cout << (h.trusted ? "trust       yours: its own packages install when it opens\n"
                            : "trust       not yet: its own packages ask before they install · paperboat hub trust " + typed(h.name) + "\n");
    for (const auto& f : h.conflicts) std::cout << "conflict    " << f << ": a sync client's copy; keep what you want, trash the other\n";
    if (!h.notice.empty()) std::cout << "notice      " << h.notice << "\n";
    return 0;
  }

  if (id == "hub.new") {
    const std::string name = trimmed(need(0, "name"));
    if (!valid_hub_name(name))
      throw HubError("\"" + name + "\" is a hub's name, not a folder: paperboat hub new <name> --in <folder>", 2);
    const fs::path dir = fs::weakly_canonical(fs::absolute(in_dir.empty() ? default_hub_folder(name) : in_dir));
    // --in names the folder that becomes the hub: never one that holds all a person has
    std::error_code other;
    const bool root = fs::equivalent(dir, dir.root_path(), other);
    if (!in_dir.empty() && (root || fs::equivalent(dir, home_dir(), other)))
      throw HubError(tilde(dir.string()) + " is " + (root ? "a disk's root" : "your home folder") + ", which is never a hub itself · without --in, paperboat hub new makes it in ~/Documents/paperboat", 2);
    refuse_linked(dir);
    if (hub_text(dir)) throw HubError(tilde(dir.string()) + " is a hub already · paperboat hub add " + tilde(dir.string()), 2);
    not_example(dir);
    (void)read_trust(true);  // refused before anything is made
    std::error_code ec;
    fs::create_directories(dir / kMetaDir, ec);
    if (ec) throw HubError(name + " couldn't be made in " + tilde(dir.string()) + ": " + plain_errno(ec.value()), 1);
    HubConfig cfg;
    cfg.id = new_id("h");
    cfg.name = name;
    cfg.schema = kSchema;
    cfg.author = default_author();
    cfg.created = iso_utc_from_time(std::time(nullptr));
    cfg.keep = kDefaultKeep;      // as Malachite makes a hub: versions and trash for ever,
    cfg.ignore = kDefaultIgnore;  // and what apps export (made again from the hub) out of the history
    write_new_hub_config(dir, cfg);
    const json left = take_old_trash(dir);
    std::string stays;
    for (const auto& t : left) stays += (stays.empty() ? "" : ", ") + t["path"].get<std::string>() + " (" + t["why"].get<std::string>() + ")";
    if (!stays.empty()) std::cerr << "paperboat: thrown away here before, and not in the hub's Trash because it couldn't be moved there: " << stays << "\n";
    log_event(dir, cfg, "hub.created");
    remember_hub(cfg.id, dir);
    trust_hub(cfg.id, dir.string());  // made on this computer: yours
    if (json_out) {
      json made{{"id", cfg.id}, {"name", cfg.name}, {"path", dir.string()}};
      if (!left.empty()) made["trashLeft"] = left;  // for an app, which shows no stderr
      std::cout << dump_json(made) << "\n";
      return 0;
    }
    std::cout << "made " << name << " in " << tilde(dir.string()) << " · paperboat app open malachite " << tilde(dir.string()) << "\n";
    return 0;
  }

  if (id == "hub.add") {
    const fs::path dir = fs::weakly_canonical(fs::absolute(need(0, "folder")));
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) throw HubError(tilde(dir.string()) + " is not a folder", 2);
    const auto cfg = peek_hub(dir);
    if (!cfg || cfg->id.empty()) {
      throw HubError(tilde(dir.string()) + " is not a hub · paperboat hub new <name> --in " + tilde(dir.string()) + " makes it one", 2);
    }
    not_example(dir);
    remember_hub(cfg->id, dir);
    if (json_out) {
      std::cout << dump_json(json{{"id", cfg->id}, {"name", cfg->name}, {"path", dir.string()}}) << "\n";
      return 0;
    }
    std::cout << "added " << cfg->name << " (" << tilde(dir.string()) << ")\n";
    return 0;
  }

  if (id == "hub.rename") {
    HubInfo h = find_hub(need(0, "hub"));
    const std::string name = need(1, "name");
    need_hub(h);
    (void)set_setting(h, "name", name);
    const std::string now = trimmed(name);
    keep_name(h.id, now);
    if (json_out) {
      count_files(h);
      json out = info_json(h);
      out["name"] = now;
      std::cout << dump_json(out) << "\n";
      return 0;
    }
    std::cout << h.name << " → " << now << " (the folder keeps its name)\n";
    return 0;
  }

  if (id == "hub.config") {
    const HubInfo h = find_hub(need(0, "hub"));
    need_hub(h);
    const HubConfig cfg = config_of(h);
    if (pos.size() < 2) {
      json out = {{"author", cfg.author}, {"keep", cfg.keep}, {"ignore", cfg.ignore}};
      if (json_out) std::cout << dump_json(out) << "\n";
      else print_table({"KEY", "VALUE"}, {{"author", cfg.author}, {"keep", cfg.keep}, {"ignore", cfg.ignore}});
      return 0;
    }
    const std::string key = pos[1];
    if (key != "author" && key != "keep" && key != "ignore")
      throw HubError(key + " is not a hub setting: author, keep, ignore (keep: 90d | 1y | always)", 2);
    const std::string from = key == "author" ? cfg.author : key == "keep" ? cfg.keep
                                                                          : cfg.ignore;
    if (pos.size() < 3) {
      if (json_out) std::cout << dump_json(json{{key, from}}) << "\n";
      else std::cout << from << "\n";
      return 0;
    }
    const std::string value = trimmed(pos[2]);
    (void)set_setting(h, key, value);
    if (json_out) {
      std::cout << dump_json(json{{key, value}}) << "\n";
      return 0;
    }
    std::cout << key << "   " << from << " → " << value << "\n";
    return 0;
  }

  if (id == "hub.move") {
    HubInfo h = find_hub(need(0, "hub"));
    const fs::path to = fs::weakly_canonical(fs::absolute(need(1, "folder")));
    if (!valid_utf8(to.string())) throw HubError(to.string() + " has a name that isn't UTF-8 text: name another folder", 2);  // the list can't hold it
    if (json_out) count_files(h);  // before the folder moves
    if (h.missing) {
      // the folder was moved by hand: point the hub at where it is now
      const auto cfg = peek_hub(to);
      if (!cfg || cfg->id != h.id) throw HubError(tilde(to.string()) + " is not " + h.name + " (its id differs)", 2);
      not_example(to);
      const PackageRecords records(h.name);
      const bool was_trusted = is_trusted(h.id, h.path);
      follow_move(h.id, h.id, h.path, to, records, Folder::kNamed);
      move_recent(h.path, to.string());
      const bool trusted = is_trusted(h.id, to.string());
      if (json_out) {
        json out = info_json(h);
        out["path"] = to.string();
        out["shown"] = tilde(to.string());
        out["trusted"] = trusted;
        out.erase("missing");
        std::cout << dump_json(out) << "\n";
        return 0;
      }
      std::cout << h.name << " is at " << tilde(to.string()) << " now\n";
      if (was_trusted && !trusted) std::cout << "It isn't trusted in its new folder yet · paperboat hub trust " << typed(h.id) << " trusts it\n";
      return 0;
    }
    const fs::path from = fs::weakly_canonical(fs::absolute(h.path));
    const std::string target = to.generic_string(), root = from.generic_string();
    // a hub moved into itself would be copied into what it is removing; the same folder is no move
    if (target == root || target.starts_with(root + "/"))
      throw HubError(tilde(to.string()) + " is " + (target == root ? "the folder " + h.name + " is in already" : "inside " + h.name + ": name a folder outside it"), 2);
    if (std::error_code ee; fs::exists(fs::symlink_status(to, ee))) {
      // an empty folder is a place to put it; anything else is somebody's
      std::error_code de;
      const bool empty_dir = fs::symlink_status(to).type() == fs::file_type::directory && fs::is_empty(to, de) && !de;
      if (!empty_dir) throw HubError(tilde(to.string()) + " exists: name a new folder", 2);
    }
    if (const fs::path pid_file = from / kMetaDir / "serving.pid"; fs::is_regular_file(pid_file)) {
      const int pid = std::atoi(read_text(pid_file).c_str());
      if (pid > 0 && pid != ::getpid() && ::kill(pid, 0) == 0)
        throw HubError("Malachite has " + h.name + " open: close it first (paperboat app stop malachite)", 2);
    }
    std::string hub_id = h.id;
    if (h.problem.empty())
      if (const auto cfg = peek_hub(from); cfg && !cfg->id.empty()) hub_id = cfg->id;
    const PackageRecords records(h.name);  // before anything moves
    const UnderWay under_way(valid_hub_id(hub_id) ? hub_id : "_", "move", {{"id", h.id}, {"hub", hub_id}, {"name", h.name}, {"from", from.string()}, {"to", to.string()}, {"copy", copy_beside(to).string()}});
    try {
      untrust_hub(to.string());  // nothing is there yet: what the list has of that place is of another folder
    } catch (const HubError& e) {
      throw HubError(h.name + " couldn't be moved: " + e.what() + " · it stays where it was", 1);
    }
    const bool copied = move_folder(from, to, h.name);
    try {
      follow_move(h.id, hub_id, from.string(), to, records, Folder::kMoved);
    } catch (const std::exception& e) {
      undo_move(h.name, h.id, hub_id, from, to, copied, records, e.what());
    }
    for (const std::string& was : {from.string(), h.path}) move_recent(was, to.string());  // h.path: through a link, as an app may have opened it
    if (copied) {
      // what an app saved in it after the copy was checked is nowhere else
      const std::string since = differs(from, to, false);
      std::error_code rc;
      if (since.empty()) fs::remove_all(from, rc);
      else std::cerr << "paperboat: " << tilde(from.string()) << " changed while it was copied (" << since << "), so it stays: the hub is in " << tilde(to.string()) << " now; look into the old folder, then remove it by hand\n";
      if (rc) std::cerr << "paperboat: " << tilde(from.string()) << " couldn't be removed (" << plain_errno(rc.value()) << "): the hub is in " << tilde(to.string()) << " now; remove the old folder by hand\n";
    }
    if (json_out) {
      json out = info_json(h);
      out["path"] = to.string();
      out["shown"] = tilde(to.string());
      std::cout << dump_json(out) << "\n";
      return 0;
    }
    std::cout << "moved " << h.name << ": " << h.shown << " → " << tilde(to.string()) << "\n";
    return 0;
  }

  if (id == "hub.trust" || id == "hub.untrust") {
    const std::string word = need(0, "hub");
    HubInfo h = find_hub(word);
    h.trusted = id == "hub.trust";
    if (h.trusted) {
      // a hub says its own name and id: one that took another's name for its id isn't trusted in that one's place
      if (word.find('/') == std::string::npos)
        for (const auto& other : list_infos())
          if (other.path != h.path && (other.id == word || other.name == word))
            throw HubError("2 hubs go by " + word + ": name one by its folder (" + h.path + ", " + other.path + ")", 2);
      need_hub(h);
      not_example(h.path);
      const std::string its = config_of(h).id;
      if (!valid_hub_id(its)) throw HubError(h.shown + " can't be trusted: its hub.toml has no id of a hub", 2);
      trust_hub(its, h.path);
    } else {
      untrust_hub(h.path, false);  // also one whose folder is gone, or whose hub.toml can't be read
    }
    if (json_out) {
      json out = info_json(h);
      out["trusted"] = h.trusted;
      std::cout << dump_json(out) << "\n";
      return 0;
    }
    std::cout << (h.trusted ? "trusted " + h.name + " (" + h.shown + "): its own packages install when it opens, without asking, and its web pages can read the hub's files\n"
                            : h.name + " (" + h.shown + ") isn't trusted now: its own packages ask before they install, and its web pages can't read the hub's files\n");
    return 0;
  }

  if (id == "hub.history") {
    const HubInfo h = find_hub(need(0, "hub"));
    need_hub(h);
    const HubConfig cfg = config_of(h);
    const std::string rel = pos.size() >= 2 ? pos[1] : "";
    History history(h.path, cfg, !example_above(h.path).empty());
    const json vs = history.versions(rel);
    if (json_out) {
      std::cout << dump_json(vs) << "\n";
      return 0;
    }
    if (vs.empty()) {
      std::cout << h.name << (rel.empty() ? "" : " · " + rel) << " has no versions yet\n";
      return 0;
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& v : vs) {
      std::string when = v["time"].get<std::string>().substr(0, 16);
      std::replace(when.begin(), when.end(), 'T', ' ');
      rows.push_back({v["id"].get<std::string>(), when, v["author"].get<std::string>(), v["what"].get<std::string>()});
    }
    print_table({"VERSION", "WHEN", "WHO", "WHAT"}, rows);
    return 0;
  }

  if (id == "hub.restore") {
    const HubInfo h = find_hub(need(0, "hub"));
    const std::string ver = need(1, "version");
    const std::string rel = pos.size() >= 3 ? pos[2] : "";
    need_hub(h);
    const HubConfig cfg = config_of(h);
    // what Malachite's Hub#writable refuses before a restore: an example, which is read as it is; the hub's own .paperboat/ (its id and
    // settings: put back, a hub would have another id); a path that leaves the hub, through a link too
    if (!example_above(h.path).empty()) throw HubError(h.name + " is an example: copy it to change it", 2);
    if (!rel.empty()) {
      const std::string named = inside_hub(rel);
      if (named == ".paperboat" || named.starts_with(".paperboat/"))
        throw HubError(rel + " is the hub's own (.paperboat/: its id and settings), read-only here: change the settings with paperboat hub config", 2);
      std::error_code ec;
      const std::string root = fs::weakly_canonical(h.path, ec).generic_string(), real = fs::weakly_canonical(fs::path(h.path) / named, ec).generic_string();
      if (ec || (real != root && !real.starts_with(root + "/"))) throw HubError("outside the hub", 2);
    }
    History history(h.path, cfg, false);
    const History::Restored done = history.restore(ver, rel);
    if (json_out) {
      std::cout << dump_json(json{{"restored", rel.empty() ? "." : rel}, {"from", ver}, {"version", done.version}, {"stays", done.stays}}) << "\n";
      return 0;
    }
    if (done.nothing) std::cout << "nothing restored from " << ver << "\n";
    else std::cout << "restored " << (rel.empty() ? h.name : rel) << " from " << ver << "; the version before is kept\n";
    for (const auto& note : done.stays) std::cout << note << " is sealed: it stays as it is\n";
    return 0;
  }

  throw HubError("unknown hub command: " + id, 2);
}

std::vector<Listed> listed_hubs() {
  std::vector<Listed> out;
  for (const auto& h : list_infos()) out.push_back({h.id, h.name, h.path, h.shown, info_json(h)});
  return out;
}

Listed listed_hub(const std::string& word, bool counted) {
  HubInfo h = find_hub(word);
  if (counted) count_files(h);
  return {h.id, h.name, h.path, h.shown, info_json(h)};
}

void forget_listed(const Listed& hub) {
  untrust_hub(hub.path);  // first: what stops here leaves no hub trusted that is off the list
  forget_hub(hub.id);
}

}  // namespace paperboat::hub
