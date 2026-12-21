#include "hub.hpp"

#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace paperboat::hub {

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

std::string machine_name() {
  std::string m = env_str("PAPERBOAT_MACHINE");
  if (m.empty()) {
    char buf[256] = {};
    if (::gethostname(buf, sizeof(buf) - 1) == 0) m = buf;
  }
  std::string out;
  for (char c : m) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-') out += c;
    else if (out.empty() || out.back() != '-') out += '-';
  }
  while (!out.empty() && out.back() == '-') out.pop_back();
  return out.empty() ? "machine" : out;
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

bool valid_hub_id(const std::string& id) {
  return !id.empty() && id.size() <= 64 &&
         std::ranges::all_of(id, [](unsigned char ch) { return std::isalnum(ch) || ch == '_' || ch == '-'; });
}

void write_atomic(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  const fs::path tmp = file.string() + "." + std::to_string(::getpid()) + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << text;
    if (!out) throw HubError("failed to write " + file.string());
  }
  fs::rename(tmp, file);
}

std::string read_text(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string toml_quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '\\') out += "\\\\";
    else if (c == '"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else out += c;
  }
  return out + "\"";
}

bool ends_with_any(const std::string& lower_path, std::initializer_list<const char*> exts) {
  for (const char* ext : exts)
    if (lower_path.ends_with(ext)) return true;
  return false;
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
      out += "[^/]";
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

// All of `s` is matched by `glob`, where `*` is any run of characters but a / and `?` one character but a /.
bool wild(const std::string& glob, std::string_view s) {
  std::size_t g = 0, i = 0, star = std::string::npos, mark = 0;
  while (i < s.size()) {
    const bool more = g < glob.size();
    if (more && glob[g] == '*') {
      star = g++;
      mark = i;
    } else if (more && (glob[g] == '?' ? s[i] != '/' : glob[g] == s[i])) {
      ++g, ++i;
    } else if (star != std::string::npos && s[mark] != '/') {
      g = star + 1;
      i = ++mark;
    } else {
      return false;
    }
  }
  while (g < glob.size() && glob[g] == '*') ++g;
  return g == glob.size();
}

std::vector<IgnoreRule> compile_ignore(const std::string& patterns) {
  std::vector<IgnoreRule> rules;
  std::istringstream in(patterns);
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
    rules.push_back(std::move(r));
  }
  return rules;
}

// The rules' word on one path, as Git says it: the last rule that matches wins, and `!` takes the path back.
bool match_one(const std::vector<IgnoreRule>& rules, const std::string& path, bool dir) {
  bool ignored = false;
  for (const auto& r : rules) {
    if (r.dir_only && !dir) continue;
    // a pattern with no / names a file or folder anywhere: its last name; one with a / names the path from the root
    const bool hit = !r.simple    ? std::regex_search(path, r.re)
                     : r.anchored ? wild(r.glob, path)
                                  : wild(r.glob, std::string_view(path).substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1));
    if (hit) ignored = !r.negated;
  }
  return ignored;
}

// A path is ignored when a folder above it is, or it is.
bool match_ignore_rules(const std::vector<IgnoreRule>& rules, const std::string& rel, bool is_dir) {
  if (rules.empty()) return false;
  for (std::size_t slash = rel.find('/'); slash != std::string::npos; slash = rel.find('/', slash + 1)) {
    if (match_one(rules, rel.substr(0, slash), true)) return true;
  }
  return match_one(rules, rel, is_dir);
}

// ── hub.toml read / write ──

std::optional<HubConfig> peek_hub(const fs::path& root) {
  const fs::path file = config_path(root);
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return std::nullopt;
  try {
    const toml::table t = toml::parse_file(file.string());
    HubConfig c;
    c.id = t["id"].value_or(std::string());
    c.name = t["name"].value_or(root.filename().string());
    c.author = t["author"].value_or(std::string());
    c.created = t["created"].value_or(std::string());
    c.keep = t["keep"].value_or(std::string("1y"));
    if (c.keep != "90d" && c.keep != "1y" && c.keep != "always") c.keep = "1y";
    c.ignore = t["ignore"].value_or(std::string());
    c.schema = static_cast<int>(t["schema"].value_or(kSchema));
    if (const auto* pk = t["packages"].as_table(); pk && pk->contains("inherit_user")) {
      if (const auto* node = pk->get("inherit_user"); node && node->is_boolean()) c.inherit_user = node->value_or(true);
    }
    return c;
  } catch (const std::exception& e) {
    throw HubError("cannot read " + file.string() + ": " + e.what(), 2);
  }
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
  write_atomic(config_path(root), oss.str());
}

void update_hub_key(const fs::path& root, const std::string& key, const std::string& raw_value, bool is_bool = false) {
  const fs::path file = config_path(root);
  std::string text = read_text(file);
  const std::string line = key + " = " + (is_bool ? raw_value : toml_quote(raw_value)) + "\n";
  if (key == "inherit_user") {
    static const std::regex header(R"((^|\n)\[packages\][ \t]*(#[^\n]*)?\n)");
    std::smatch m;
    if (std::regex_search(text, m, header)) {
      const std::size_t body_start = static_cast<std::size_t>(m.position(0) + m.length(0));
      const std::size_t next_section = text.find("\n[", body_start);
      const std::size_t body_end = next_section == std::string::npos ? text.size() : next_section + 1;
      std::string body = text.substr(body_start, body_end - body_start);
      static const std::regex key_re(R"((^|\n)[ \t]*inherit_user[ \t]*=[^\n]*\n?)");
      if (std::regex_search(body, key_re)) {
        body = std::regex_replace(body, key_re, "$1" + line);
        text.replace(body_start, body_end - body_start, body);
      } else {
        text.insert(body_start, line);
      }
    } else {
      text += std::string(text.empty() || text.ends_with('\n') ? "" : "\n") + "\n[packages]\n" + line;
    }
  } else {
    const std::size_t first_section = text.find("\n[");
    const std::size_t head_end = first_section == std::string::npos ? text.size() : first_section + 1;
    std::string head = text.substr(0, head_end);
    const std::regex key_re("(^|\\n)[ \\t]*" + key + "[ \\t]*=[^\\n]*\\n?");
    if (std::regex_search(head, key_re)) {
      head = std::regex_replace(head, key_re, "$1" + line);
      text.replace(0, head_end, head);
    } else {
      text.insert(0, line);
    }
  }
  try {
    (void)toml::parse(text);
  } catch (const toml::parse_error& e) {
    throw HubError("failed to update " + file.string() + ": " + std::string(e.description()), 2);
  }
  write_atomic(file, text);
}

// ── known hubs ($PAPERBOAT_HOME/hubs.toml) ──

fs::path hubs_list_file() { return paths::home() / "hubs.toml"; }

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
        if (!k.id.empty() && !k.path.empty()) out.push_back(std::move(k));
      }
    }
  } catch (const std::exception& e) {
    throw HubError("cannot read " + f.string() + ": " + e.what(), 1);
  }
  return out;
}

void save_known(const std::vector<KnownHub>& list) {
  std::ostringstream oss;
  oss << "# The hubs this machine knows: written by paperboat hub, read by every app and the Launcher.\n";
  for (const auto& k : list) {
    oss << "\n[[hub]]\n"
        << "id = " << toml_quote(k.id) << "\n"
        << "path = " << toml_quote(k.path) << "\n"
        << "place = " << toml_quote(k.place) << "\n";
  }
  write_atomic(hubs_list_file(), oss.str());
}

void remember_hub(const std::string& id, const fs::path& root) {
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
  save_known(next);
}

void forget_hub(const std::string& id) {
  std::vector<KnownHub> next;
  for (auto& k : load_known())
    if (k.id != id) next.push_back(std::move(k));
  save_known(next);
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
};

// What the hub counts as a person's own files: the overview and `hub list` read it, and so does Malachite's overview, which
// the fixture tests/data/hub-overview.json holds all three to. A file counts once, when it is a regular file (a link, to a
// file or a folder, is never followed and never counted) and none of these leaves it out:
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
  const auto ignored = compile_ignore(ignore_patterns);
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

std::vector<HubInfo> list_infos() {
  std::vector<HubInfo> out;
  for (const auto& k : load_known()) {
    HubInfo h;
    h.id = k.id;
    h.path = k.path;
    h.shown = tilde(k.path);
    h.place = place_of(k.path);
    std::error_code ec;
    if (!fs::is_directory(k.path, ec)) {
      h.name = fs::path(k.path).filename().string();
      h.missing = true;
      out.push_back(std::move(h));
      continue;
    }
    std::optional<HubConfig> cfg;
    try {
      cfg = peek_hub(k.path);
    } catch (const std::exception&) {
      cfg = std::nullopt;
    }
    if (!cfg) {
      h.name = fs::path(k.path).filename().string();
      h.missing = true;
      out.push_back(std::move(h));
      continue;
    }
    h.name = cfg->name.empty() ? fs::path(k.path).filename().string() : cfg->name;
    for (const auto& f : scan_visible_files(k.path, cfg->ignore)) {
      if (f.category == "notes") ++h.notes;
      if (is_conflict_copy(fs::path(f.rel).filename().string())) h.conflicts.push_back(f.rel);
    }
    out.push_back(std::move(h));
  }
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
  if (h.missing) j["missing"] = true;
  else j["notes"] = h.notes;
  if (!h.conflicts.empty()) j["conflicts"] = h.conflicts;
  return j;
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
  if (hits.size() == 1) return hits[0];
  if (hits.size() > 1) {
    std::string paths;
    for (const auto& h : hits) paths += (paths.empty() ? "" : ", ") + h.path;
    throw HubError(std::to_string(hits.size()) + " hubs are called " + word + ": name one by its folder (" + paths + ")", 2);
  }
  // Also allow inspecting an unregistered folder containing `.paperboat/hub.toml` directly by path.
  if (std::error_code dec; fs::is_directory(abs_str, dec)) {
    if (const auto cfg = peek_hub(abs_str); cfg && !cfg->id.empty()) {
      return HubInfo{cfg->id, abs_str, tilde(abs_str), place_of(abs_str), cfg->name, false, {}, 0};
    }
  }
  throw HubError("no hub '" + word + "' · paperboat hub list shows them", 2);
}

// ── history ($PAPERBOAT_HOME/hubs/<id>/git) ──

fs::path hub_git_dir(const std::string& id) { return paths::home() / "hubs" / id / "git"; }

std::string run_git(const fs::path& root, const HubConfig& cfg, const std::vector<std::string>& args) {
  const fs::path git_dir = hub_git_dir(cfg.id);
  const std::string m = machine_name();
  const std::string author = cfg.author.empty() ? default_author() : cfg.author;
  std::vector<std::string> cmd = {"git"};
  cmd.insert(cmd.end(), args.begin(), args.end());
  const std::vector<std::pair<std::string, std::string>> env = {
      {"GIT_DIR", git_dir.string()},
      {"GIT_WORK_TREE", root.string()},
      {"GIT_AUTHOR_NAME", author},
      {"GIT_AUTHOR_EMAIL", author + "@" + m},
      {"GIT_COMMITTER_NAME", "Paperboat"},
      {"GIT_COMMITTER_EMAIL", "paperboat@" + m},
  };
  const auto res = ProcessRunner::run_sync(cmd, root, env, std::chrono::seconds(30));
  if (!res.ok()) throw HubError("git failed: " + (res.stderr_text.empty() ? res.stdout_text : res.stderr_text), 1);
  return res.stdout_text;
}

void write_git_excludes(const HubConfig& cfg) {
  const fs::path info = hub_git_dir(cfg.id) / "info";
  fs::create_directories(info);
  std::ostringstream oss;
  oss << ".*\n!/." << "paperboat/\n/." << "paperboat/*\n!/." << "paperboat/hub.toml\n*.tmp\n";
  std::istringstream in(cfg.ignore);
  for (std::string tok; in >> tok;) oss << tok << "\n";
  write_atomic(info / "exclude", oss.str());
}

void ensure_git_init(const fs::path& root, const HubConfig& cfg) {
  const fs::path git_dir = hub_git_dir(cfg.id);
  if (!fs::exists(git_dir / "HEAD")) {
    fs::create_directories(git_dir);
    (void)run_git(root, cfg, {"init", "-q", "-b", "main"});
  }
  write_git_excludes(cfg);
}

bool git_has_head(const fs::path& root, const HubConfig& cfg) {
  const fs::path git_dir = hub_git_dir(cfg.id);
  if (!fs::exists(git_dir / "HEAD")) return false;
  try {
    (void)run_git(root, cfg, {"rev-parse", "-q", "--verify", "HEAD"});
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

std::string describe_status(const std::vector<std::string>& lines) {
  auto verb = [](char c) -> std::string {
    if (c == 'A') return "Added";
    if (c == 'D') return "Removed";
    if (c == 'R') return "Moved";
    if (c == 'C') return "Copied";
    return "Edited";
  };
  if (lines.size() == 1) {
    std::string p = lines[0].size() > 3 ? lines[0].substr(3) : lines[0];
    return verb(lines[0][0]) + " " + p;
  }
  std::set<std::string> verbs;
  std::string names;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    verbs.insert(verb(lines[i][0]));
    if (i < 3) {
      const std::string p = lines[i].size() > 3 ? lines[i].substr(3) : lines[i];
      names += (names.empty() ? "" : ", ") + fs::path(p).filename().string();
    }
  }
  return (verbs.size() == 1 ? *verbs.begin() : "Changed") + " " + std::to_string(lines.size()) + " files: " + names +
         (lines.size() > 3 ? ", …" : "");
}

std::string git_save(const fs::path& root, const HubConfig& cfg, const std::string& msg = "") {
  ensure_git_init(root, cfg);
  (void)run_git(root, cfg, {"add", "-A"});
  const std::string status_out = run_git(root, cfg, {"status", "--porcelain"});
  std::vector<std::string> lines;
  std::istringstream in(status_out);
  for (std::string l; std::getline(in, l);)
    if (!l.empty()) lines.push_back(l);
  if (lines.empty()) return "";
  const std::string message = msg.empty() ? describe_status(lines) : msg;
  (void)run_git(root, cfg, {"commit", "-q", "--no-verify", "-m", message});
  std::string sha = run_git(root, cfg, {"rev-parse", "--short=12", "HEAD"});
  while (!sha.empty() && (sha.back() == '\n' || sha.back() == '\r' || sha.back() == ' ')) sha.pop_back();
  return sha;
}

json git_versions(const fs::path& root, const HubConfig& cfg, const std::string& rel = "", int limit = 200) {
  if (!git_has_head(root, cfg)) return json::array();
  const bool one = !rel.empty() && rel != "." && fs::is_regular_file(root / rel);
  std::vector<std::string> args = {"log", "-n" + std::to_string(limit), "--format=%x1e%h%x09%aI%x09%an%x09%s", "--abbrev=12"};
  if (one) args.emplace_back("--name-status");
  args.emplace_back("--");
  args.emplace_back(rel.empty() ? "." : rel);
  const std::string raw = run_git(root, cfg, args);
  json out = json::array();
  std::size_t pos = 0;
  while (pos < raw.size()) {
    const std::size_t sep = raw.find('\x1e', pos);
    const std::string chunk = raw.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos);
    pos = sep == std::string::npos ? raw.size() : sep + 1;
    std::istringstream in(chunk);
    std::string head;
    if (!std::getline(in, head) || head.empty()) continue;
    std::vector<std::string> cols;
    std::istringstream hs(head);
    for (std::string c; std::getline(hs, c, '\t');) cols.push_back(c);
    if (cols.size() < 4) continue;
    std::string what = cols[3];
    if (one) {
      for (std::string fl; std::getline(in, fl);) {
        if (fl.empty()) continue;
        const auto tab = fl.rfind('\t');
        if (tab != std::string::npos && fl.substr(tab + 1) == rel) {
          if (cols[3].starts_with("Restored ")) what = cols[3];
          else if (!cols[3].starts_with("Before a restore") && !cols[3].starts_with("History from")) {
            if (fl[0] == 'A') what = "Added";
            else if (fl[0] == 'D') what = "Removed";
            else if (fl[0] == 'R') what = "Moved here";
            else if (fl[0] == 'C') what = "Copied here";
            else what = "Edited";
          }
          break;
        }
      }
    }
    out.push_back({{"id", cols[0]}, {"time", cols[1]}, {"author", cols[2]}, {"what", what}});
  }
  return out;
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

bool valid_hub_name(const std::string& name) {
  return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\\"") == std::string::npos;
}

std::string default_hub_folder(const std::string& name) {
  if (!valid_hub_name(name))
    throw HubError("\"" + name + "\" is a hub's name, not a folder: paperboat hub new <name> --in <folder>", 2);
  const std::string h = home_dir();
  return (fs::path(h.empty() ? "." : h) / "Documents" / "paperboat" / name).string();
}

}  // namespace

std::string classify_category(const std::string& posix_rel) {
  const std::string lower = to_lower(posix_rel);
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

bool is_ignored(const std::string& patterns, const std::string& posix_rel, bool is_dir) {
  return match_ignore_rules(compile_ignore(patterns), posix_rel, is_dir);
}

std::string place_of(const std::string& path) {
  std::string s = path;
  std::replace(s.begin(), s.end(), '\\', '/');
  const std::string l = to_lower(s);
  if (l.find("/library/mobile documents/com~apple~clouddocs") != std::string::npos || l.find("/icloud drive") != std::string::npos ||
      l.find("/iclouddrive") != std::string::npos)
    return "icloud";
  if (l.find("/dropbox") != std::string::npos || l.find("/library/cloudstorage/dropbox") != std::string::npos) return "dropbox";
  if (l.find("/onedrive") != std::string::npos || l.find("/library/cloudstorage/onedrive-") != std::string::npos) return "onedrive";
  if (l.find("/google drive") != std::string::npos || l.find("/googledrive") != std::string::npos || l.find("/my drive") != std::string::npos)
    return "google-drive";
  return "local";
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
      {"inheritUser", cfg->inherit_user},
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
                const std::string& limit_str, bool json_out) {
  auto need = [&](std::size_t i, const std::string& what) -> std::string {
    if (i >= pos.size() || pos[i].empty()) throw HubError("which " + what + "? paperboat hub --help", 2);
    return pos[i];
  };

  if (id == "hub.list") {
    const auto all = list_infos();
    if (json_out) {
      json out = json::array();
      for (const auto& h : all) out.push_back(info_json(h));
      std::cout << out.dump(2) << "\n";
      return 0;
    }
    if (all.empty()) {
      std::cout << "No hubs yet · paperboat hub new <name> makes one\n";
      return 0;
    }
    std::vector<std::vector<std::string>> rows;
    for (const auto& h : all) {
      const std::string st = h.missing ? "can't find the folder"
                             : !h.conflicts.empty()
                                 ? std::to_string(h.conflicts.size()) + " conflict cop" + (h.conflicts.size() == 1 ? "y" : "ies")
                             : h.place == "local" ? "on this computer"
                                                  : place_label(h.place) + "'s app syncs it";
      rows.push_back({h.name, place_label(h.place) + " · " + h.shown, st});
    }
    print_table({"HUB", "WHERE", "STATE"}, rows);
    return 0;
  }

  if (id == "hub.show") {
    const HubInfo h = find_hub(need(0, "hub"));
    if (h.missing) {
      throw HubError("can't find " + h.name + "'s folder (" + h.shown + ") · paperboat hub move " + h.name + " <folder> points to where it is now", 2);
    }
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
    if (!h.conflicts.empty()) out["conflicts"] = h.conflicts;
    if (json_out) {
      std::cout << out.dump(2) << "\n";
      return 0;
    }
    const auto& holds = out["holds"];
    std::cout << h.name << "   " << place_label(h.place) << " · " << h.shown << "\n"
              << "holds       " << holds["notes"].get<std::size_t>() << " notes · " << holds["runs"].get<std::size_t>() << " runs · "
              << holds["models"].get<std::size_t>() << " models · " << holds["files"].get<std::size_t>() << " files · "
              << size_label(holds["bytes"].get<std::uint64_t>()) << "\n"
              << "made        " << out["created"].get<std::string>().substr(0, 10) << " by " << out["author"].get<std::string>()
              << " · hub format " << out["schema"].get<int>() << "\n";
    return 0;
  }

  if (id == "hub.new") {
    const std::string name = need(0, "name");
    if (!valid_hub_name(name))
      throw HubError("\"" + name + "\" is a hub's name, not a folder: paperboat hub new <name> --in <folder>", 2);
    const fs::path dir = fs::weakly_canonical(fs::absolute(in_dir.empty() ? default_hub_folder(name) : in_dir));
    if (fs::exists(config_path(dir))) throw HubError(tilde(dir.string()) + " is a hub already · paperboat hub add " + tilde(dir.string()), 2);
    fs::create_directories(dir / kMetaDir);
    HubConfig cfg;
    cfg.id = new_id("h");
    cfg.name = name;
    cfg.schema = kSchema;
    cfg.author = default_author();
    cfg.created = iso_utc_from_time(std::time(nullptr));
    cfg.keep = "1y";
    cfg.ignore = "";
    write_new_hub_config(dir, cfg);
    remember_hub(cfg.id, dir);
    if (json_out) {
      std::cout << json{{"id", cfg.id}, {"name", cfg.name}, {"path", dir.string()}}.dump(2) << "\n";
      return 0;
    }
    std::cout << "made " << name << " in " << tilde(dir.string()) << "\n";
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
    if (!valid_hub_id(cfg->id)) throw HubError("invalid hub id in " + config_path(dir).string(), 2);
    remember_hub(cfg->id, dir);
    if (json_out) {
      std::cout << json{{"id", cfg->id}, {"name", cfg->name}, {"path", dir.string()}}.dump(2) << "\n";
      return 0;
    }
    std::cout << "added " << cfg->name << " (" << tilde(dir.string()) << ")\n";
    return 0;
  }

  if (id == "hub.rename") {
    const HubInfo h = find_hub(need(0, "hub"));
    const std::string name = need(1, "name");
    if (h.missing) throw HubError("can't find " + h.name + "'s folder (" + h.shown + ")", 2);
    update_hub_key(h.path, "name", name);
    if (json_out) {
      json out = info_json(h);
      out["name"] = name;
      std::cout << out.dump(2) << "\n";
      return 0;
    }
    std::cout << h.name << " → " << name << " (the folder keeps its name)\n";
    return 0;
  }

  if (id == "hub.config") {
    const HubInfo h = find_hub(need(0, "hub"));
    if (h.missing) throw HubError("can't find " + h.name + "'s folder (" + h.shown + ")", 2);
    const auto cfg = peek_hub(h.path);
    if (!cfg) throw HubError(h.shown + " is not a hub", 2);
    if (pos.size() < 2) {
      json out = {{"author", cfg->author}, {"keep", cfg->keep}, {"ignore", cfg->ignore}, {"inherit_user", cfg->inherit_user}};
      if (json_out) std::cout << out.dump(2) << "\n";
      else print_table({"KEY", "VALUE"}, {{"author", cfg->author}, {"keep", cfg->keep}, {"ignore", cfg->ignore}, {"inherit_user", cfg->inherit_user ? "true" : "false"}});
      return 0;
    }
    const std::string key = pos[1];
    if (key != "author" && key != "keep" && key != "ignore" && key != "inherit_user")
      throw HubError(key + " is not a hub setting: author, keep, ignore, inherit_user (keep: 90d | 1y | always)", 2);
    const auto current_val = [&]() -> std::string {
      if (key == "author") return cfg->author;
      if (key == "keep") return cfg->keep;
      if (key == "ignore") return cfg->ignore;
      return cfg->inherit_user ? "true" : "false";
    };
    if (pos.size() < 3) {
      if (json_out) {
        if (key == "inherit_user") std::cout << json{{key, cfg->inherit_user}}.dump(2) << "\n";
        else std::cout << json{{key, current_val()}}.dump(2) << "\n";
      } else {
        std::cout << current_val() << "\n";
      }
      return 0;
    }
    const std::string value = pos[2];
    if (key == "keep" && value != "90d" && value != "1y" && value != "always")
      throw HubError("keep must be 90d, 1y or always", 2);
    if (key == "inherit_user" && value != "true" && value != "false")
      throw HubError("inherit_user must be true or false", 2);
    const std::string from = current_val();
    update_hub_key(h.path, key, value, key == "inherit_user");
    if (json_out) {
      if (key == "inherit_user") std::cout << json{{key, value == "true"}}.dump(2) << "\n";
      else std::cout << json{{key, value}}.dump(2) << "\n";
      return 0;
    }
    std::cout << key << "   " << from << " → " << value << "\n";
    return 0;
  }

  if (id == "hub.move") {
    const HubInfo h = find_hub(need(0, "hub"));
    const fs::path to = fs::weakly_canonical(fs::absolute(need(1, "folder")));
    if (h.missing) {
      const auto cfg = peek_hub(to);
      if (!cfg || cfg->id != h.id) throw HubError(tilde(to.string()) + " is not " + h.name + " (its id differs)", 2);
      remember_hub(h.id, to);
      if (json_out) {
        json out = info_json(h);
        out["path"] = to.string();
        out["shown"] = tilde(to.string());
        out["missing"] = false;
        std::cout << out.dump(2) << "\n";
        return 0;
      }
      std::cout << h.name << " is at " << tilde(to.string()) << " now\n";
      return 0;
    }
    if (fs::exists(to)) throw HubError(tilde(to.string()) + " exists: name a new folder", 2);
    const fs::path pid_file = fs::path(h.path) / kMetaDir / "serving.pid";
    if (fs::is_regular_file(pid_file)) {
      const int pid = std::atoi(read_text(pid_file).c_str());
      if (pid > 0 && ::kill(pid, 0) == 0)
        throw HubError("a server has " + h.name + " open: close it first", 2);
    }
    fs::create_directories(to.parent_path());
    std::error_code ec;
    fs::rename(h.path, to, ec);
    if (ec) {
      fs::copy(h.path, to, fs::copy_options::recursive | fs::copy_options::copy_symlinks);
      fs::remove_all(h.path);
    }
    remember_hub(h.id, to);
    if (json_out) {
      json out = info_json(h);
      out["path"] = to.string();
      out["shown"] = tilde(to.string());
      std::cout << out.dump(2) << "\n";
      return 0;
    }
    std::cout << "moved " << h.name << ": " << h.shown << " → " << tilde(to.string()) << "\n";
    return 0;
  }

  if (id == "hub.history") {
    const HubInfo h = find_hub(need(0, "hub"));
    if (h.missing) throw HubError("can't find " + h.name + "'s folder (" + h.shown + ")", 2);
    const auto cfg = peek_hub(h.path);
    if (!cfg) throw HubError(h.shown + " is not a hub", 2);
    const std::string rel = pos.size() >= 2 ? pos[1] : "";
    const json vs = git_versions(h.path, *cfg, rel);
    if (json_out) {
      std::cout << vs.dump(2) << "\n";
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
    if (h.missing) throw HubError("can't find " + h.name + "'s folder (" + h.shown + ")", 2);
    static const std::regex ver_re("^[0-9a-f]{7,40}$");
    if (!std::regex_match(ver, ver_re)) throw HubError("no version " + ver, 2);
    const auto cfg = peek_hub(h.path);
    if (!cfg) throw HubError(h.shown + " is not a hub", 2);
    (void)git_save(h.path, *cfg, "Before a restore");
    (void)run_git(h.path, *cfg, {"checkout", ver, "--", rel.empty() ? "." : rel});
    std::string when = run_git(h.path, *cfg, {"log", "-1", "--format=%aI", ver});
    if (when.size() >= 16) {
      when = when.substr(0, 16);
      std::replace(when.begin(), when.end(), 'T', ' ');
    }
    const std::string made = git_save(h.path, *cfg, "Restored " + (rel.empty() ? "the hub" : rel) + " from " + when);
    if (json_out) {
      std::cout << json{{"restored", rel.empty() ? "." : rel}, {"from", ver}, {"version", made}}.dump(2) << "\n";
      return 0;
    }
    std::cout << "restored " << (rel.empty() ? h.name : rel) << " from " << ver << "; the version before is kept\n";
    return 0;
  }

  if (id == "hub.remove") {
    const HubInfo h = find_hub(need(0, "hub"));
    forget_hub(h.id);
    if (json_out) {
      std::cout << json{{"removed", info_json(h)}}.dump(2) << "\n";
      return 0;
    }
    std::cout << h.name << " is off the list; its files stay in " << h.shown << "\n";
    return 0;
  }

  throw HubError("unknown hub command: " + id, 2);
}

}  // namespace paperboat::hub
