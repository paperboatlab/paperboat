// A hub's history: Malachite's History (server/history.ts) in C++, so that `paperboat hub history` and `hub restore` can never do
// what Malachite's History would refuse. The comments say where each rule comes from. Nothing of the hub says how Git runs, and
// Git is never let into a folder of the hub that is a repository of its own (Malachite's server/git.ts).
#include "hub_history.hpp"

#include "../lib/posix.hpp"
#include "../lib/text_util.hpp"

#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"
#include "paperboat/sha256.hpp"

#include <httplib.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <sstream>

extern char** environ;

namespace paperboat::hub {

namespace {

constexpr std::size_t kBatchFiles = 200, kBatchBytes = 32u << 20;

using Env = std::vector<std::pair<std::string, std::string>>;

// Given to Git in the history's info/attributes, which comes before every .gitattributes in the hub: no filter, diff command,
// merge driver or change of a file's bytes is picked from there.
constexpr const char* kAttributes = "* !text !eol !crlf !ident !working-tree-encoding !filter !diff !merge\n";
// The empty tree, by the repository's kind of object id: where Git reads attributes from (2.41 and later), not the hub's files.
constexpr const char* kEmptyTree1 = "4b825dc642cb6eb9a060e54bf8d69288fbee4904";
constexpr const char* kEmptyTree256 = "6ef19b41225c5369f1c104d45d8d85efa9b057b53b14b4b9b939dd74decc5321";

using text::trim;

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::size_t at = 0;
  for (;;) {
    const std::size_t next = s.find(sep, at);
    out.push_back(s.substr(at, next == std::string::npos ? std::string::npos : next - at));
    if (next == std::string::npos) break;
    at = next + 1;
  }
  return out;
}

// Whether `p` is `dir` or lies in it, both as they really are.
bool within(const fs::path& p, const fs::path& dir) {
  std::error_code ec;
  fs::path a = fs::weakly_canonical(p, ec);
  if (ec) a = fs::absolute(p, ec).lexically_normal();
  fs::path b = fs::weakly_canonical(dir, ec);
  if (ec) b = fs::absolute(dir, ec).lexically_normal();
  const fs::path rel = a.lexically_relative(b);
  return !rel.empty() && *rel.begin() != "..";
}

// PATH without the folders a program may not come from: those that are relative or lead into the hub. Never empty: an empty
// PATH is the current folder, which is the hub.
std::string search_path(const fs::path& root) {
  const char* value = std::getenv("PATH");
  std::string out;
  for (const auto& d : split(value ? value : "/usr/bin:/bin", ':'))
    if (!d.empty() && d[0] == '/' && !within(d, root)) out += (out.empty() ? "" : ":") + d;
  return out.empty() ? "/usr/bin:/bin" : out;
}

// The git to run, by its full path: the first on PATH that is not in the hub, nor a link into it. "" without one.
std::string git_program(const fs::path& root) {
  for (const auto& d : split(search_path(root), ':')) {
    if (d.empty()) continue;
    const fs::path file = fs::path(d) / "git";
    std::error_code ec;
    if (::access(file.c_str(), X_OK) == 0 && fs::is_regular_file(file, ec) && !within(file, root)) return file.string();
  }
  return "";
}

// No GIT_ variable of the environment decides anything: they leave this process, which only runs the one command.
void forget_git_variables() {
  std::vector<std::string> names;
  for (char** e = environ; e && *e; ++e)
    if (const std::string one = *e; one.starts_with("GIT_")) names.push_back(one.substr(0, one.find('=')));
  for (const auto& n : names) ::unsetenv(n.c_str());
}

void put(Env& env, const std::string& name, const std::string& value) {
  for (auto& [k, v] : env)
    if (k == name) {
      v = value;
      return;
    }
  env.emplace_back(name, value);
}

// The user's settings a version depends on: what is left out of it, the line endings of its files, and how Git finds, names and
// writes them. None of them names a program. One from a file in the hub is not taken.
Env user_settings(const fs::path& root, const std::string& program) {
  static const std::set<std::string> kept = {"core.excludesfile", "core.autocrlf", "core.eol", "core.quotepath", "core.symlinks",
                                             "core.longpaths", "core.fscache", "core.checkstat", "core.trustctime"};
  const char* home_var = std::getenv("HOME");
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  const std::string home = home_var ? home_var : "";
  // where Git looks for the list of what it leaves out when no setting names one
  Env out = {{"core.excludesfile", ((xdg && *xdg ? fs::path(xdg) : fs::path(home) / ".config") / "git" / "ignore").string()}};
  std::error_code ec;
  const fs::path nowhere = fs::absolute(root, ec).root_path();
  const auto r = ProcessRunner::run_sync({program, "config", "-z", "--show-origin", "--list"}, nowhere,
                                         {{"GIT_DIR", (fs::temp_directory_path(ec) / "paperboat-no-repository").string()}, {"PATH", search_path(root)}, {"LC_ALL", "C"}},
                                         std::chrono::seconds(10));
  if (!r.ok()) return out;  // settings Git can't read: none of them
  const auto parts = split(r.stdout_text, '\0');  // "file:<path>", "<key>\n<value>", …
  for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
    if (!parts[i].starts_with("file:")) continue;
    const std::size_t at = parts[i + 1].find('\n');
    const std::string key = parts[i + 1].substr(0, at);
    std::string value = at == std::string::npos ? "true" : parts[i + 1].substr(at + 1);
    if (!kept.contains(key) || within(nowhere / parts[i].substr(5), root)) continue;
    if (value == "~" || value.starts_with("~/")) value = home + value.substr(1);
    put(out, key, value);
  }
  return out;
}

// The settings of the history's Git folder, as a config file (the same text as Malachite writes): the user's that were kept, and
// no hook, file system monitor, attributes file, signature or walk into another repository.
std::string own_settings(Env set, const fs::path& git_dir) {
  const std::string none = (git_dir / "none").string();  // never there
  put(set, "core.hookspath", none);
  put(set, "core.attributesfile", none);
  put(set, "core.fsmonitor", "false");
  put(set, "commit.gpgsign", "false");
  put(set, "log.showsignature", "false");
  put(set, "submodule.recurse", "false");
  std::string out;
  for (const auto& [key, value] : set) {
    std::string quoted;
    for (const char c : value) {
      if (c == '\n') quoted += "\\n";
      else {
        if (c == '\\' || c == '"') quoted += '\\';
        quoted += c;
      }
    }
    const std::size_t dot = key.find('.');
    out += "[" + key.substr(0, dot) + "]\n\t" + key.substr(dot + 1) + " = \"" + quoted + "\"\n";
  }
  return out;
}

std::string read_whole(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

bool is_folder(const fs::path& p) {
  struct stat st{};
  return ::lstat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// A version Malachite 0.14 and before made went through the person's own Git LFS filter where the hub asked for it: the version
// holds a pointer, and the history's folder the bytes. They are read from there; no filter runs.
std::string from_pointer(const fs::path& git_dir, std::string bytes) {
  if (bytes.size() > 1024 || !bytes.starts_with("version https://git-lfs.github.com/spec/v1\n")) return bytes;
  static const std::regex line(R"re(\noid sha256:([0-9a-f]{64})\n)re");
  std::smatch m;
  if (!std::regex_search(bytes, m, line)) return bytes;
  const std::string oid = m[1];
  const fs::path kept = git_dir / "lfs" / "objects" / oid.substr(0, 2) / oid.substr(2, 2) / oid;
  std::error_code ec;
  return fs::is_regular_file(kept, ec) ? read_whole(kept) : bytes;  // none there: the file is a pointer in the hub too
}

// `"…"` or `'…'` alone but for a comment: what is between the quotes; anything else as it is written.
std::string unquoted(const std::string& value) {
  if (value.empty() || (value[0] != '"' && value[0] != '\'')) return value;
  const std::size_t end = value.find(value[0], 1);
  if (end == std::string::npos) return value;
  const std::string rest = trim(value.substr(end + 1));
  return rest.empty() || (rest[0] == '#' && std::isspace(static_cast<unsigned char>(value[end + 1]))) ? value.substr(1, end - 1) : value;
}

// What a seal needs of a note's front matter, read as Malachite reads it (shared/frontmatter.ts): `---` lines first, after a
// byte order mark if the file has one. A line may end in CR LF, and the body is what follows, byte for byte.
struct Front {
  std::string sealed, hash;  // "" none
  std::string_view body;
};
Front front_of(std::string_view text) {
  Front front{.sealed = "", .hash = "", .body = text};
  std::string_view s = text;
  if (s.starts_with("\xEF\xBB\xBF")) s.remove_prefix(3);
  const std::size_t start = s.starts_with("---\n") ? 4 : s.starts_with("---\r\n") ? 5
                                                                                  : 0;
  const std::size_t close = start ? s.find("\n---", start) : std::string_view::npos;
  if (close == std::string_view::npos) return front;
  std::size_t body = close + 4;
  if (body < s.size() && s[body] == '\r') ++body;
  if (body < s.size() && s[body] == '\n') ++body;
  front.body = s.substr(body);
  const auto lines = split(std::string(s.substr(start, close - start)), '\n');
  for (std::size_t i = 0; i < lines.size(); ++i)
    for (const auto& [key, into] : {std::pair{std::string_view("sealed:"), &front.sealed}, std::pair{std::string_view("hash:"), &front.hash}}) {
      if (!lines[i].starts_with(key)) continue;
      std::string value = trim(lines[i].substr(key.size()));
      // a value on the next line, indented, or a list
      if (value.empty() && i + 1 < lines.size() && (lines[i + 1].starts_with(' ') || lines[i + 1].starts_with('\t') || lines[i + 1].starts_with('-'))) value = trim(lines[i + 1]);
      *into = unquoted(value);
    }
  return front;
}

// NUL-ended, as `--stdin -z` reads paths.
std::string nul_ended(const std::vector<std::string>& paths) {
  std::string out;
  for (const auto& p : paths) out += p + '\0';
  return out;
}

// What macOS and HFS+ read past in a name: ".<U+200C>." is ".." there (Malachite's IGNORED).
std::string without_ignored(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size();) {
    const auto b = [&](std::size_t k) { return static_cast<unsigned char>(s[i + k]); };
    if (i + 2 < s.size() && b(0) == 0xE2 && b(1) == 0x80 && ((b(2) >= 0x8C && b(2) <= 0x8F) || (b(2) >= 0xAA && b(2) <= 0xAE))) i += 3;  // U+200C-200F, U+202A-202E
    else if (i + 2 < s.size() && b(0) == 0xE2 && b(1) == 0x81 && b(2) >= 0xAA && b(2) <= 0xAF) i += 3;                                       // U+206A-206F
    else if (i + 2 < s.size() && b(0) == 0xEF && b(1) == 0xBB && b(2) == 0xBF) i += 3;                                                        // U+FEFF
    else out += s[i++];
  }
  return out;
}

// Whether a version's path, which Git's own check let through, names the file it says: no part empty, `.` or `..` once the
// characters macOS ignores are gone.
bool safe_path(const std::string& rel) {
  for (const auto& part : split(rel, '/')) {
    const std::string seen = without_ignored(part);
    if (seen.empty() || seen == "." || seen == "..") return false;
  }
  return true;
}

HubError unsafe(const std::string& rel) {
  std::string shown;
  for (std::size_t i = 0; i < rel.size();) {
    const std::string one = rel.substr(i, 3);
    if (without_ignored(one).empty() && one.size() == 3) {
      const auto byte = [&](std::size_t k) { return static_cast<unsigned>(static_cast<unsigned char>(one[k])); };
      const unsigned cp = ((byte(0) & 0x0Fu) << 12) | ((byte(1) & 0x3Fu) << 6) | (byte(2) & 0x3Fu);
      char buf[12];
      std::snprintf(buf, sizeof(buf), "\\u%04x", cp);
      shown += buf;
      i += 3;
    } else {
      shown += rel[i++];
    }
  }
  return HubError("Nothing was restored: this version holds a path that can't safely be written: " + shown, 2);
}

// The file at `rel` of the folder, reached through real folders only (no link on the way, no file in a folder's place).
std::optional<fs::path> plain_file(const fs::path& root, const std::string& rel) {
  fs::path at = root;
  const auto parts = split(rel, '/');
  for (std::size_t i = 0; i < parts.size(); ++i) {
    at /= parts[i];
    struct stat st{};
    if (::lstat(at.c_str(), &st) != 0) return std::nullopt;
    if (i + 1 < parts.size() ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode)) return std::nullopt;
  }
  return at;
}

// A file a restore may not replace: no write permission at all, or none for this user.
void check_writable(const fs::path& file) {
  struct stat st{};
  if (::lstat(file.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return;
  if (!(st.st_mode & 0222)) throw HubError(file.filename().string() + " is read-only", 2);
  if (::access(file.c_str(), W_OK) != 0) throw HubError(file.filename().string() + " couldn't be saved: " + plain_errno(errno), 2);
}

// A Git command's failure without the command: a full disk or a read-only one in plain words, else Git's last line.
[[noreturn]] void throw_git(int code, const std::string& err_text) {
  const std::string out = trim(err_text);
  if (out.empty()) throw HubError(code < 0 ? "git couldn't be started: is it installed?" : "git failed (exit " + std::to_string(code) + ")", 1);
  static const std::regex full("no space left|quota exceeded", std::regex::icase);
  static const std::regex denied("permission denied|insufficient permission|read-only file system", std::regex::icase);
  if (std::regex_search(out, full)) throw DiskFull("the disk is full");
  if (std::regex_search(out, denied)) throw HubError("permission is denied (" + out.substr(out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1) + ")", 1);
  std::string last = out.substr(out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1);
  for (const char* p : {"fatal: ", "error: "})
    if (last.starts_with(p)) last = last.substr(std::strlen(p));
  throw HubError(last, 1);
}

}  // namespace

std::string inside_hub(const std::string& rel) {
  if (rel.empty() || rel.find('\0') != std::string::npos) throw HubError("bad path", 2);
  std::size_t from = 0;
  while (from < rel.size() && rel[from] == '/') ++from;
  const std::string norm = from == rel.size() ? "." : fs::path(rel.substr(from)).lexically_normal().generic_string();
  if (norm == ".." || norm.starts_with("../")) throw HubError("outside the hub", 2);
  return norm.empty() ? "." : norm;
}

// ── Git ──

History::History(const fs::path& root, const HubConfig& cfg, bool example)
    : root_(root),
      git_dir_(paths::home() / "hubs" / cfg.id / "git"),
      lock_dir_(paths::home() / "hubs" / cfg.id / "git.lock"),
      id_(cfg.id),
      name_(cfg.name),
      author_(cfg.author.empty() ? "user" : cfg.author),
      ignore_(cfg.ignore),
      folding_(folds(root)),
      left_out_(left_out(cfg.ignore, folding_)) {
  if (example) return;
  forget_git_variables();
  program_ = git_program(root_);
  ok_ = !program_.empty() && ProcessRunner::run_sync({program_, "--version"}).ok();  // no Git: no history, the hub still works
  if (!ok_) return;
  Env kept = user_settings(root_, program_);
  put(kept, "core.ignorecase", folding_ ? "true" : "false");  // as the hub's disk has names, which may not be the disk this history is on
  DirLock lock(lock_dir_);
  std::error_code ec;
  const bool fresh = !fs::exists(git_dir_ / "HEAD", ec), there = fs::exists(git_dir_, ec);
  bool guarded = false;
  try {
    if (fresh) {
      fs::create_directories(git_dir_, ec);
      if (ec) throw HubError("can't make " + git_dir_.string() + ": " + plain_errno(ec.value()), 1);
      (void)git({"init", "-q", "-b", "main", "--template="});
    }
    guard(kept);
    guarded = true;
    excludes();
    (void)folders(false);  // the links it holds are marked before Git looks at the hub's files
  } catch (const DiskFull&) {
    // the history is there: the list of what it leaves out stays as it was; but Git never runs on it unguarded
    if (!fresh && guarded) return;
    if (!there) fs::remove_all(git_dir_, ec);  // half made by this open: the next one makes it
    ok_ = false;
  }
}

// What Git is given in place of the user's settings and the hub's. Written only where it changed: a full disk stops a history only
// when it would run without it.
void History::guard(const std::vector<std::pair<std::string, std::string>>& kept) {
  const fs::path config = git_dir_ / "config";
  const std::string was = read_whole(config);
  static const std::regex sha256(R"re(objectformat\s*=\s*sha256)re", std::regex::icase);
  empty_tree_ = std::regex_search(was, sha256) ? kEmptyTree256 : kEmptyTree1;
  for (const auto& [name, text] : std::initializer_list<std::pair<const char*, std::string>>{{"malachite.config", own_settings(kept, git_dir_)}, {"info/attributes", kAttributes}}) {
    const fs::path file = git_dir_ / name;
    std::error_code ec;
    if (!fs::exists(file, ec) || read_whole(file) != text) {
      fs::create_directories(file.parent_path(), ec);
      write_whole(file, text);
    }
  }
  // the repository's own settings take ours in, after what they say
  if (was.find("path = malachite.config") == std::string::npos) write_whole(config, was + "[include]\n\tpath = malachite.config\n");
}

History::Run History::exec(const std::vector<std::string>& args, const std::vector<std::pair<std::string, std::string>>& env,
                           const std::string* input) const {
  const std::string machine = machine_name();
  Env e = {
      {"LC_ALL", "C"},  // its reasons are read
      {"GIT_LITERAL_PATHSPECS", "1"},  // a path is a name, never a pattern: `*.md`, `:(a).md`
      {"GIT_DIR", git_dir_.string()},
      {"GIT_WORK_TREE", root_.string()},
      {"GIT_CONFIG_NOSYSTEM", "1"},
      {"GIT_CONFIG_GLOBAL", (git_dir_ / "none").string()},  // read in place of the user's own settings (Git 2.32 and later): never there
      {"GIT_ATTR_NOSYSTEM", "1"},
      {"GIT_AUTHOR_NAME", author_},
      {"GIT_AUTHOR_EMAIL", author_ + "@" + machine},
      {"GIT_COMMITTER_NAME", "Paperboat"},
      {"GIT_COMMITTER_EMAIL", "paperboat@" + machine},
      {"PATH", search_path(root_)},
  };
  if (!empty_tree_.empty()) e.emplace_back("GIT_ATTR_SOURCE", empty_tree_);  // Git 2.41 and later don't open the hub's .gitattributes at all
  for (const auto& [k, v] : env) put(e, k, v);
  std::vector<std::string> cmd;
  fs::path stdin_file;
  if (input) {  // stdin from a file: the runner has none of its own
    stdin_file = git_dir_ / ("stdin-" + std::to_string(::getpid()) + ".tmp");
    std::error_code ec;
    fs::create_directories(git_dir_, ec);
    std::ofstream(stdin_file, std::ios::binary | std::ios::trunc) << *input;
    cmd = {"/bin/sh", "-c", "exec \"$@\" < \"$PB_STDIN\"", "sh", program_};
    e.emplace_back("PB_STDIN", stdin_file.string());
  } else {
    cmd = {program_};
  }
  cmd.insert(cmd.end(), args.begin(), args.end());
  auto r = ProcessRunner::run_sync(cmd, root_, e);  // no time limit: a first version of a big hub takes what it takes
  if (input) {
    std::error_code ec;
    fs::remove(stdin_file, ec);
  }
  return {r.exit_code, std::move(r.stdout_text), std::move(r.stderr_text)};  // it may be a whole file: moved, never held twice
}

std::string History::git(const std::vector<std::string>& args, const std::vector<std::pair<std::string, std::string>>& env) const {
  DirLock lock(lock_dir_);
  Run r = exec(args, env, nullptr);
  if (r.code != 0) throw_git(r.code, r.err);
  return std::move(r.out);
}

std::string History::batch(const std::vector<std::string>& args, const std::string& input) const {
  DirLock lock(lock_dir_);
  Run r = exec(args, {}, &input);
  if (r.code != 0) throw_git(r.code, r.err);
  return std::move(r.out);
}

bool History::has_head() const {
  try {
    (void)git({"rev-parse", "-q", "--verify", "HEAD"});
    return true;
  } catch (const HubError&) {
    return false;
  }
}

// What is never versioned: what no file tree shows (dot files and folders: Malachite's own but hub.toml, reader.toml, icons.toml,
// views/*.toml and malachite/slides/*.toml, an app's own like `.julix/`) and the hub's `ignore`, as far as Git can say it
// (git_ignore). History, trash, log and serving.pid stay out.
void History::excludes() const {
  std::string text =
      ".*\n!/.paperboat/\n/.paperboat/*\n!/.paperboat/hub.toml\n!/.paperboat/reader.toml\n!/.paperboat/icons.toml\n"
      "!/.paperboat/views/\n/.paperboat/views/*\n!/.paperboat/views/*.toml\n"
      "!/.paperboat/malachite/\n/.paperboat/malachite/*\n!/.paperboat/malachite/slides/\n/.paperboat/malachite/slides/*\n"
      "!/.paperboat/malachite/slides/*.toml\n*.tmp\n";
  for (const auto& p : git_ignore(ignore_, folding_)) text += p + "\n";
  write_whole(git_dir_ / "info" / "exclude", text);  // whole or not at all: Git reads this file in another process meanwhile
}

// What is versioned whatever the hub's own .gitignore says: its settings, reader.toml, icons.toml, its view files and its notes'
// slides files.
std::vector<std::string> History::always() const {
  std::vector<std::string> out;
  const auto file = [&](const std::string& rel) {
    struct stat st{};
    if (::lstat((root_ / rel).c_str(), &st) == 0 && S_ISREG(st.st_mode)) out.push_back(rel);
  };
  for (const char* f : {"hub.toml", "reader.toml", "icons.toml"}) file(std::string(".paperboat/") + f);
  for (const char* dir : {".paperboat/views", "views", ".paperboat/malachite/slides"}) {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(root_ / dir, ec)) {
      const std::string n = e.path().filename().string();
      if (n.ends_with(".toml")) file(std::string(dir) + "/" + n);
    }
  }
  return out;
}

// `paths` out of the index; the files stay.
void History::drop(const std::vector<std::string>& paths) const {
  if (!paths.empty()) (void)batch({"update-index", "--force-remove", "-z", "--stdin"}, nul_ended(paths));
}

// The folders of the hub that are repositories of their own, which Git is never let into, before it looks at the files. `links`:
// those the history holds one commit of, as Malachite 0.14 and before recorded one for each: they stay as they are, marked so Git
// never looks at the folder; one whose folder is gone leaves, as a removed file does. `others`, asked for with `untracked`: those
// it has nothing of, as Git finds them, for `add` to leave out; and `left`, the files and folders the hub leaves out that Git's own
// list missed.
History::Folders History::folders(bool untracked) const {
  std::vector<std::string> args = {"ls-files", "-z", "-t", "-s"};
  if (untracked) args.insert(args.end(), {"-o", "--exclude-standard"});
  Folders out;
  std::vector<std::string> unmarked, gone, files;
  std::set<std::string> left;
  for (const auto& l : split(git(args), '\0')) {
    // "<tag> <mode> <sha> <stage><TAB><path>", or "? <path>" for what the index lacks
    if (l.starts_with("? ")) {
      const bool dir = l.ends_with("/");
      const std::string rel = l.substr(2, l.size() - (dir ? 3 : 2)), by = left_out_(rel, dir);
      if (!by.empty()) left.insert(by);
      else if (dir) out.others.push_back(rel);
    } else if (l.size() > 2 && l.compare(2, 7, "160000 ") == 0) {
      const std::string rel = l.substr(l.find('\t') + 1);
      if (!is_folder(root_ / rel)) {
        gone.push_back(rel);
        continue;
      }
      out.links.push_back(rel);
      if (l[0] != 'S') unmarked.push_back(rel);
    } else if (const auto tab = l.find('\t'); tab != std::string::npos) files.push_back(l.substr(tab + 1));
  }
  // a file renamed only in case: Git finds it by its old name on such a disk, and would keep that
  if (untracked && folding_)
    for (auto& f : other_case(root_, files)) gone.push_back(std::move(f));
  drop(gone);
  if (!unmarked.empty()) (void)batch({"update-index", "--skip-worktree", "-z", "--stdin"}, nul_ended(unmarked));
  out.left.assign(left.begin(), left.end());
  return out;
}

// `git add`, past a file that can't be read (no permission): the version has the others, and that one as it last was.
void History::add(const std::vector<std::string>& args, const std::vector<std::pair<std::string, std::string>>& env, const std::string* input) const {
  std::vector<std::string> cmd = {"add", "--ignore-errors"};
  cmd.insert(cmd.end(), args.begin(), args.end());
  DirLock lock(lock_dir_);
  const Run r = exec(cmd, env, input);
  if (r.code == 0) return;
  static const std::regex unread(R"re(^error: (open\(".*"\): Permission denied|unable to index file '.*')$)re");
  bool any = false, all = true;
  for (const auto& l : split(r.err, '\n')) {
    if (!l.starts_with("error:") && !l.starts_with("fatal:")) continue;
    any = true;
    all = all && std::regex_match(l, unread);
  }
  // nothing but marked links is there to add (folders()): Git says they are outside its sparse checkout
  if (!any && r.err.find("outside of your sparse-checkout definition") != std::string::npos) return;
  if (!any || !all) throw_git(r.code, r.err);
}

// `git add -A` over the hub, but for what it leaves out and the folders that are repositories of their own: those are answered.
std::vector<std::string> History::add_all() const {
  Folders f = folders(true);
  if (f.others.empty() && f.left.empty()) add({"-A"});
  else {
    std::string specs = ".";
    for (const auto* some : {&f.others, &f.left})
      for (const auto& d : *some) specs += '\0' + (":(exclude,literal)" + d);
    add({"-A", "--pathspec-from-file=-", "--pathspec-file-nul"}, {{"GIT_LITERAL_PATHSPECS", "0"}}, &specs);
  }
  f.links.insert(f.links.end(), f.others.begin(), f.others.end());
  return f.links;
}

// Everything that is versioned, as it is on disk, for the next version.
void History::stage() const {
  const auto closed = add_all();
  const auto keep = always();
  std::vector<std::string> named;
  for (const auto& f : keep)
    if (std::ranges::none_of(closed, [&](const std::string& d) { return f.starts_with(d + "/"); })) named.push_back(f);
  for (std::size_t i = 0; i < named.size(); i += 200) {
    std::vector<std::string> args = {"-f", "--"};
    args.insert(args.end(), named.begin() + static_cast<long>(i), named.begin() + static_cast<long>(std::min(named.size(), i + 200)));
    add(args);
  }
  // files versioned before they were excluded (an older hub, a new `ignore`) leave the history from here on
  std::vector<std::string> stale;
  const auto leaves = [&](const std::string& f) {
    if (!f.empty() && std::ranges::find(keep, f) == keep.end()) stale.push_back(f);
  };
  for (const auto& f : split(git({"ls-files", "-z", "-c", "-i", "--exclude-standard"}), '\0')) leaves(f);
  for (const auto& f : split(git({"ls-files", "-z", "-c"}), '\0'))
    if (!left_out_(f, false).empty()) leaves(f);
  drop(stale);
}

bool History::commit(const std::string& what) const {
  // staged only: a file that couldn't be read is changed or unknown still, and nothing of it goes in
  std::vector<std::string> status;
  for (const auto& l : split(git({"status", "--porcelain", "--ignore-submodules=dirty"}), '\n'))
    if (!l.empty() && l[0] != ' ' && l[0] != '?') status.push_back(l);
  if (status.empty()) return false;
  (void)git({"commit", "-q", "--no-verify", "-m", what});
  return true;
}

std::string History::head_id() const { return trim(git({"rev-parse", "--short=12", "HEAD"})); }

std::string History::save_locked(const std::string& what) {
  stage();
  return commit(what) ? head_id() : "";
}

json History::versions(const std::string& rel_in, int limit) {
  if (!ok_) return json::array();  // no Git, or an example: nothing to wait for, and nothing made in the data folder
  DirLock lock(lock_dir_);         // once for all of it: a wait that ends without the lock is said, not read as "no versions"
  if (!has_head()) return json::array();
  const std::string rel = rel_in.empty() || rel_in == "." ? rel_in : inside_hub(rel_in);
  std::error_code ec;
  const bool one = !rel.empty() && rel != "." && fs::is_regular_file(root_ / rel, ec);
  std::vector<std::string> args = {
      "log", "-n" + std::to_string(limit),
      // every side of a merge: one that takes in another machine's past keeps this one's files, and Git would else follow
      // that side alone and leave the other's versions out (malachite#543)
      "--full-history", "--ignore-submodules=none", "--format=%x1e%h%x09%aI%x09%an%x09%s", "--abbrev=12"};  // the hub's .gitmodules is not asked
  if (one) args.emplace_back("--name-status");
  args.emplace_back("--");
  args.emplace_back(rel.empty() ? "." : rel);
  const std::string raw = git(args);
  static const std::map<char, std::string> said = {{'A', "Added"}, {'M', "Edited"}, {'D', "Removed"}, {'R', "Moved here"}, {'C', "Copied here"}, {'T', "Edited"}};
  json out = json::array();
  for (const auto& chunk : split(raw, '\x1e')) {
    if (trim(chunk).empty()) continue;
    std::vector<std::string> lines;
    for (auto& l : split(chunk, '\n'))
      if (!l.empty()) lines.push_back(std::move(l));
    if (lines.empty()) continue;
    const auto cols = split(lines[0], '\t');
    if (cols.size() < 4) continue;
    const std::string& subject = cols[3];
    std::string what = subject;
    if (one) {
      const std::string* mine = nullptr;
      for (std::size_t i = 1; i < lines.size() && !mine; ++i)
        if (lines[i].substr(lines[i].rfind('\t') == std::string::npos ? 0 : lines[i].rfind('\t') + 1) == rel) mine = &lines[i];
      if (subject.starts_with("Restored ")) {
        const auto at = subject.rfind(" from ");
        what = "Restored from " + (at == std::string::npos ? subject : subject.substr(at + 6));
      } else if (mine && !subject.starts_with("History from") && !subject.starts_with("Before a restore")) {
        const auto it = said.find((*mine)[0]);
        what = it == said.end() ? "Edited" : it->second;
      }
    }
    out.push_back({{"id", cols[0]}, {"time", cols[1]}, {"author", cols[2]}, {"what", what}});
  }
  return out;
}

// ── restore ──

// Refuses a version that holds a path not to be written to, anywhere in it: a version can come with another machine's bundle, and
// the checkout writes the files itself.
void History::check_paths(const std::string& id) const {
  const fs::path index = git_dir_ / ("restore-" + std::to_string(::getpid()) + ".index");
  const auto drop = [&] {
    std::error_code ec;
    fs::remove(index, ec);
    fs::remove(index.string() + ".lock", ec);
  };
  {
    // Git's own refusals, asked for as on every system: an empty, `.` or `..` part, an absolute path, and `.git` however it is
    // spelt, or however Windows or macOS would read it
    DirLock lock(lock_dir_);
    const Run r = exec({"-c", "core.protectNTFS=true", "-c", "core.protectHFS=true", "read-tree", id}, {{"GIT_INDEX_FILE", index.string()}}, nullptr);
    drop();
    if (r.code != 0) {
      static const std::regex why(R"re(invalid path '(.*)'|empty filename)re");
      if (std::smatch m; std::regex_search(r.err, m, why)) throw unsafe(m[1].matched ? m[1].str() : "");
      throw_git(r.code, r.err);
    }
  }
  // and what Git lets through (safe_path); and a link in Paperboat's own folder, where it makes none: the trash, the log and
  // the history bundles are written (and cleared) through it
  for (const auto& entry : split(git({"ls-tree", "-r", "-z", "--full-tree", id}), '\0')) {
    if (entry.empty()) continue;
    const std::string rel = entry.substr(entry.find('\t') == std::string::npos ? 0 : entry.find('\t') + 1);  // "<mode> <type> <sha><TAB><path>"
    std::string lower = without_ignored(rel);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!safe_path(rel) || (entry.starts_with("120000") && (lower == ".paperboat" || lower.starts_with(".paperboat/")))) throw unsafe(rel);
  }
}

// `git checkout <id> -- <under>` by hand: Git writes in place, so a full disk would cut a file short (malachite#534). The files
// that differ from now (just saved as a version) are written as the version has them; one added since stays.
void History::checkout(const std::string& id, const std::string& under, const std::set<std::string>& stays) const {
  if (under != "." && trim(git({"ls-tree", "--name-only", id, "--", under})).empty())
    throw HubError(under + " is not in that version", 2);
  // ":<mode> <mode> <sha> <sha> <status>", then the path, each ended by a NUL
  const auto diff = split(git({"diff", "--ignore-submodules=none", "--raw", "-z", "--no-renames", "--no-abbrev", "HEAD", id, "--", under}), '\0');
  struct Blob {
    std::string mode, sha, rel;
  };
  std::vector<Blob> files;
  for (std::size_t i = 0; i + 1 < diff.size(); i += 2) {
    const auto f = split(diff[i], ' ');
    if (f.size() < 4) continue;
    const std::string& mode = f[1];
    const std::string& rel = diff[i + 1];
    if (mode == "000000" || mode == "160000") continue;  // not in the version; a repository of its own
    if (inside_hub(rel) != rel) throw unsafe(rel);       // check_paths again, by our own rule, before the first write
    files.push_back({mode, f[3], rel});
  }
  // a read-only file is never replaced: each is asked before the first write, so none of the version is half there
  for (const auto& f : files)
    if (const auto own = plain_file(root_, f.rel)) check_writable(*own);
  std::erase_if(files, [&](const Blob& f) { return stays.contains(f.rel); });
  if (files.empty()) return;

  // sizes, so that a big hub's files are never all in memory at once
  std::string shas;
  for (const auto& f : files) shas += f.sha + "\n";
  std::vector<std::size_t> sizes;
  {
    const auto lines = split(batch({"cat-file", "--batch-check"}, shas), '\n');
    for (std::size_t i = 0; i < files.size(); ++i) {
      const auto cols = i < lines.size() ? split(lines[i], ' ') : std::vector<std::string>{};
      if (cols.size() < 3 || !std::ranges::all_of(cols[2], [](unsigned char c) { return std::isdigit(c); }) || cols[2].empty())
        throw HubError("a file of the version is missing: " + (i < lines.size() ? lines[i] : files[i].sha), 1);
      sizes.push_back(std::stoull(cols[2]));
    }
  }
  const auto contents = [&](const std::vector<Blob>& part, bool filters) {
    std::vector<std::string> parts;
    if (part.empty()) return parts;
    std::random_device rd;
    std::ostringstream m;
    for (int i = 0; i < 4; ++i) m << std::hex << std::setw(8) << std::setfill('0') << rd();
    const std::string mark = m.str() + "\n";  // each file's bytes follow a line of a mark no file can hold
    std::string input;
    for (const auto& f : part) input += (filters ? f.sha + " " + f.rel : f.sha) + "\n";
    std::vector<std::string> args = {"cat-file", "--buffer", "--batch=" + mark.substr(0, mark.size() - 1)};
    if (filters) args.emplace_back("--filters");
    std::string out = batch(args, input);
    for (std::size_t at = out.find(mark); at != std::string::npos;) {
      const std::size_t start = at + mark.size(), next = out.find(mark, start);
      if (next == std::string::npos) {  // the last one, which a big file always is, is cut out where it is: no second copy of it
        out.pop_back();                 // the line break Git puts after each
        out.erase(0, start);
        parts.push_back(std::move(out));
        break;
      }
      parts.push_back(out.substr(start, next - 1 - start));
      at = next;
    }
    if (parts.size() != part.size()) throw HubError("a file of the version is missing", 1);
    return parts;
  };

  const auto write = [&](const Blob& f, const std::string& bytes) {
    const fs::path abs = root_ / f.rel;
    const bool link = f.mode == "120000";
    // as Git does: a file or a link where the version has a folder makes way, and a folder where it has a file. So every folder
    // on the way is a real one, and no link (one there before, or one just written) leads out of the hub
    fs::path dir = root_;
    const auto parts = split(f.rel, '/');
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
      dir /= parts[i];
      struct stat st{};
      if (::lstat(dir.c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) ::unlink(dir.c_str());
    }
    std::error_code ec;
    fs::create_directories(abs.parent_path(), ec);
    if (ec) throw HubError(f.rel + " couldn't be saved: " + plain_errno(ec.value()), 1);
    const auto clear = [&] {
      struct stat st{};
      std::error_code rc;
      if (::lstat(abs.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) fs::remove_all(abs, rc);
    };
    if (link) {
      const std::string tmp = abs.string() + "." + std::to_string(::getpid()) + ".tmp";
      ::unlink(tmp.c_str());
      if (::symlink(bytes.c_str(), tmp.c_str()) != 0) throw HubError(f.rel + " couldn't be saved: " + plain_errno(errno), 1);
      clear();
      if (::rename(tmp.c_str(), abs.c_str()) != 0) {
        const int e = errno;
        ::unlink(tmp.c_str());
        throw HubError(f.rel + " couldn't be saved: " + plain_errno(e), 1);
      }
      return;
    }
    // the version's: runnable or not; else the file keeps the mode it has
    const auto own = plain_file(root_, f.rel);
    struct stat st{};
    const bool runs = own && ::stat(own->c_str(), &st) == 0 && (st.st_mode & 0111) != 0;
    WriteOptions o;
    o.mode = f.mode == "100755" ? std::optional<mode_t>(0777) : runs ? std::optional<mode_t>(0666)
                                                                     : std::nullopt;
    o.before_rename = clear;
    write_file(abs, bytes, o);
  };

  for (std::size_t from = 0, to = 0; from < files.size(); from = to) {
    std::size_t bytes = 0;
    do bytes += sizes[to++];
    while (to < files.size() && to - from < kBatchFiles && bytes + sizes[to] <= kBatchBytes);
    const std::vector<Blob> part(files.begin() + static_cast<long>(from), files.begin() + static_cast<long>(to));
    // a name with a line break can't be a line of the batch's input
    std::vector<Blob> plain, links;
    for (const auto& f : part) {
      if (f.mode == "120000") links.push_back(f);
      else if (f.rel.find('\n') == std::string::npos) plain.push_back(f);
    }
    auto plain_bytes = contents(plain, true), link_bytes = contents(links, false);
    std::size_t pi = 0, li = 0;
    for (const auto& f : part) {
      std::string data;
      if (f.mode == "120000") data = std::move(link_bytes[li++]);
      else if (f.rel.find('\n') != std::string::npos) data = git({"cat-file", "--filters", "--path=" + f.rel, f.sha});
      else data = std::move(plain_bytes[pi++]);
      write(f, f.mode == "120000" ? std::move(data) : from_pointer(git_dir_, std::move(data)));
    }
  }
}

void clear_stopped_git(const std::string& hub_id, long long pid) {
  const fs::path home = paths::home() / "hubs" / hub_id, git = home / "git";
  const std::string p = std::to_string(pid);
  DirLock lock(home / "git.lock");
  for (const std::string& left : {std::string("index.lock"), std::string("HEAD.lock"), std::string("refs/heads/main.lock"),
                                  "restore-" + p + ".index", "restore-" + p + ".index.lock", "stdin-" + p + ".tmp"})
    ::unlink((git / left).c_str());
}

void History::drop_stopped(const std::string& id, const std::string& rel, long long pid) const {
  if (!ok_) return;
  for (const auto& entry : split(git({"ls-tree", "-r", "-z", id, "--", rel.empty() ? "." : rel}), '\0')) {
    const std::size_t tab = entry.find('\t');  // "<mode> <type> <sha><TAB><path>"
    if (tab == std::string::npos) continue;
    const auto cols = split(entry.substr(0, tab), ' ');
    const std::string file = entry.substr(tab + 1);
    if (cols.size() != 3 || inside_hub(file) != file) continue;
    const fs::path tmp = root_ / (file + "." + std::to_string(pid) + ".tmp");  // as write_file and checkout name it
    struct stat st{};
    if (::lstat(tmp.c_str(), &st) != 0) continue;
    std::error_code ec;
    const bool ours = cols[0] == "120000" ? S_ISLNK(st.st_mode) && fs::read_symlink(tmp, ec).string() == git({"cat-file", "blob", cols[2]})
                                          : S_ISREG(st.st_mode) && from_pointer(git_dir_, git({"cat-file", "--filters", "--path=" + file, cols[2]})).starts_with(read_whole(tmp));
    if (ours) ::unlink(tmp.c_str());
  }
}

namespace {

// Who wrote what in a shared hub is known only to the Malachite that shares it, until it has made their versions: a version of this
// program would put all of it under the hub's author, and then it stands there twice (malachite#687). Its server says where it is in
// `sharing.json` (Malachite's server/sharing.ts: the two change together), and is asked for them. One that was killed, stands still or
// can't make them holds nothing up.
void versions_of_who_wrote(const std::string& hub_id, const fs::path& root) {
  const json at = json::parse(read_whole(paths::home() / "hubs" / hub_id / "sharing.json"), nullptr, false);
  if (!at.is_object()) return;
  const json pid = at.value("pid", json()), port = at.value("port", json()), key = at.value("key", json()), shared = at.value("root", json());
  std::error_code ec;
  if (!pid.is_number_integer() || !port.is_number_integer() || !key.is_string() || !shared.is_string() || !ProcessRunner::is_alive(pid.get<int>()) ||
      !fs::equivalent(shared.get<std::string>(), root, ec))  // a copy of the hub has its id too
    return;
  httplib::Client http("127.0.0.1", port.get<int>());
  http.set_socket_options([](socket_t s) { posix::cloexec_nosigpipe(s); });  // a Malachite that went: no SIGPIPE
  http.set_connection_timeout(std::chrono::seconds(5));
  http.set_read_timeout(std::chrono::seconds(15));
  (void)http.Post("/api/versions/checkpoint", httplib::Headers{{"x-paperboat-versions", key.get<std::string>()}});
}

}  // namespace

// Malachite's sealed() (server/history.ts): a sealed note stays as it is. Only the text that was sealed comes back, over what
// another program made of it: the version has the same hash, and its body still has that hash.
bool History::stays_sealed(const std::string& id, const std::string& rel) const {
  if (!rel.ends_with(".md")) return false;
  const auto own = plain_file(root_, rel);
  if (!own) return false;
  const std::string now = read_whole(*own);
  const Front is = front_of(now);
  if (is.sealed.empty()) return false;
  const std::string text = git({"cat-file", "blob", id + ":" + rel});
  const Front was = front_of(text);
  return was.hash != is.hash || was.hash != "sha256:" + sha256_hex(was.body);
}

History::Restored History::restore(const std::string& id, const std::string& rel_in) {
  if (!ok_) throw HubError("this hub keeps no versions", 2);
  static const std::regex ver("^[0-9a-f]{7,40}$");
  if (!std::regex_match(id, ver)) throw HubError("no version " + id, 2);
  const std::string named = rel_in.empty() ? "" : inside_hub(rel_in);
  const std::string rel = named == "." ? "" : named;  // "." is the whole hub
  const std::string under = rel.empty() ? "." : rel;
  {
    DirLock lock(lock_dir_);
    const Run known = exec({"rev-parse", "-q", "--verify", id + "^{commit}"}, {}, nullptr);
    if (known.code != 0) throw HubError("no version " + id, 2);  // before a version is made of what is there now
  }
  check_paths(id);  // before anything is written
  versions_of_who_wrote(id_, root_);  // before the lock: the other program needs it
  DirLock lock(lock_dir_);
  json note = {{"id", id_}, {"name", name_}, {"root", root_.string()}, {"version", id}, {"path", rel}};
  UnderWay under_way(id_, "restore", note);
  // the sealed notes among what differs from that version stay. Asked before any version is made: a restore of one of them,
  // or of nothing else, makes none.
  stage();
  std::set<std::string> stays;
  std::size_t differ = 0;
  for (const auto& f : split(git({"diff", "--cached", "-R", "--name-only", "-z", "--no-renames", "--ignore-submodules=all", "--diff-filter=d", id, "--", under}), '\0')) {
    if (f.empty()) continue;
    ++differ;
    if (stays_sealed(id, f)) stays.insert(f);
  }
  if (stays.contains(under)) throw HubError(under + " is sealed: it stays as it is", 2);
  Restored done{.version = "", .stays = {stays.begin(), stays.end()}, .nothing = differ && stays.size() == differ};
  if (done.nothing) return done;
  (void)save_locked("Before a restore");
  note["before"] = head_id();
  under_way.say(note);
  try {
    checkout(id, under, stays);
  } catch (const HubError& e) {
    // a failure said as one that stopped part way when files are already as the version has them: each is written whole, one
    // after the other, and those before the one that failed stay (malachite#541)
    bool changed = false;
    try {
      // a folder that is a repository of its own shows as one unknown folder: it is none of the history's, and neither is what
      // the hub leaves out
      for (const auto& l : split(git({"--no-optional-locks", "status", "--porcelain", "-z", "--no-renames", "--untracked-files=all", "--ignore-submodules=dirty", "--", under}), '\0'))
        changed = changed || (!l.empty() && !(l.starts_with("??") && (l.ends_with("/") || !left_out_(l.substr(3), false).empty())));
    } catch (const HubError&) {
      changed = false;  // Git can't tell: the failure as it is
    }
    if (!changed) throw;
    const std::string why = dynamic_cast<const DiskFull*>(&e) ? "the disk is full" : e.what();
    const std::string said = "Restore stopped part way: " + why + ". Some files are the version's now; how all were before is a version too";
    if (dynamic_cast<const DiskFull*>(&e)) throw DiskFull(said);
    throw HubError(said, 1);
  }
  std::string when = trim(git({"log", "-1", "--format=%aI", id}));
  when = when.substr(0, 16);
  std::ranges::replace(when, 'T', ' ');
  try {
    done.version = save_locked("Restored " + (rel.empty() ? std::string("the hub") : rel) + " from " + when);
  } catch (const HubError& e) {
    std::cerr << "paperboat: history: " << e.what() << "\n";  // the files are back: the next version has them
  }
  return done;
}

}  // namespace paperboat::hub
