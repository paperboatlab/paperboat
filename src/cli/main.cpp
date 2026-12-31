// paperboat: the CLI. Every command is an entry in the registry (commands.toml, embedded at build
// time): dispatch, usage and `help` all read it, and so do the Launcher and the TUI (through
// @paperboat/client). Runtime commands are paperboat-control/0 requests to paperboatd (started on
// demand); with --json the CLI prints the daemon's objects unchanged, for scripts and the front ends.

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <cstring>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include "paperboat/backend.hpp"
#include "paperboat/catalog.hpp"
#include "paperboat/control.hpp"
#include "paperboat/manifest.hpp"
#include "paperboat/module_cache.hpp"
#include "paperboat/network.hpp"
#include "paperboat/fetch.hpp"
#include "paperboat/index.hpp"
#include "paperboat/package.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"
#include "paperboat/session/session.hpp"
#include "paperboat/version.hpp"
#include "said.hpp"
#include "secrets.hpp"
#include "text.hpp"
#include "channel.hpp"
#include "module_builds.hpp"
#include "share.hpp"
#include "hub.hpp"
#include "update.hpp"
#include "pbr.hpp"
#include "console.hpp"
#include "../lib/text_util.hpp"

#include <nlohmann/json.hpp>
#include <toml++/toml.hpp>

#include <algorithm>
#include <future>
#include <mutex>
#include <cctype>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

extern char** environ;

#ifndef PAPERBOAT_VERSION
#define PAPERBOAT_VERSION "0.0.0-dev"
#endif
// the commit this was built from; "" when not built from a Git checkout (cmake/commit.cmake writes it at each build)
const char* paperboat_commit();

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace paperboat;
using paperboat::text::last_lines;
using paperboat::text::lower;

extern const char* const kCommandsToml;  // commands.toml, generated into the build

namespace {

// ── the registry ──

struct Command {
  std::string id, name, args, desc, group;
  std::string app;  // the installed app it came with ("" for the platform's own)
  fs::path exec;    // that app's CLI, run with the words as typed
  std::vector<std::string> alias, flags, also;
  bool tui = false;
  std::string console;            // what the Console shows of a run: "no", "run" or "output" (commands.toml)
  std::vector<std::string> told;  // the arguments it may show
};

std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> out;
  std::istringstream in(s);
  for (std::string w; in >> w;) out.push_back(w);
  return out;
}

void add_commands(std::vector<Command>& out, const toml::table& t, const std::string& app = {}, const fs::path& exec = {}) {
  const auto* list = t["command"].as_array();
  if (!list) return;
  for (const auto& node : *list) {
    const auto& c = *node.as_table();
    Command cmd;
    cmd.id = c["id"].value_or(std::string());
    cmd.name = c["name"].value_or(std::string());
    cmd.args = c["args"].value_or(std::string());
    cmd.desc = c["desc"].value_or(std::string());
    cmd.group = c["group"].value_or(std::string());
    cmd.tui = c["tui"].value_or(false);
    cmd.console = c["console"].value_or(std::string());
    if (const auto* a = c["told"].as_array())
      for (const auto& x : *a) cmd.told.push_back(x.value_or(std::string()));
    cmd.app = app;
    cmd.exec = exec;
    if (const auto* a = c["alias"].as_array())
      for (const auto& x : *a) cmd.alias.push_back(*x.value<std::string>());
    if (const auto* a = c["flags"].as_array())
      for (const auto& x : *a) cmd.flags.push_back(*x.value<std::string>());
    if (const auto* a = c["also"].as_array())
      for (const auto& x : *a) cmd.also.push_back(*x.value<std::string>());
    out.push_back(std::move(cmd));
  }
}

// The platform's commands, then each installed app's (<home>/apps/<app>/commands.toml, its `cli` the
// program that runs them). The platform's code names no app: an app brings its own commands, under a word of the
// platform's too (`hub site` beside `hub list`) when the platform has no command of that name.
const std::vector<Command>& registry() {
  static const std::vector<Command> reg = [] {
    std::vector<Command> out;
    add_commands(out, toml::parse(kCommandsToml));
    std::error_code ec;
    for (const auto& app : fs::directory_iterator(paths::home() / "apps", ec)) {
      const fs::path file = app.path() / "commands.toml";
      if (!fs::exists(file)) continue;
      try {
        const toml::table t = toml::parse_file(file.string());
        std::vector<Command> its;
        add_commands(its, t, app.path().filename().string(), app.path() / t["cli"].value_or(std::string()));
        // A name paperboat has is paperboat's: an app that still lists one (Malachite before 0.14 lists every hub command) is
        // neither run for it nor listed twice, and keeps the rest it adds under the same word (`hub site`).
        for (auto& c : its)
          if (std::ranges::none_of(out, [&](const Command& own) { return own.app.empty() && own.name == c.name; })) out.push_back(std::move(c));
      } catch (const std::exception& e) {
        std::cerr << "paperboat: skipping " << file.string() << ": " << e.what() << "\n";
      }
    }
    return out;
  }();
  return reg;
}

const Command* find_id(const std::string& id) {
  for (const auto& c : registry())
    if (c.id == id) return &c;
  return nullptr;
}

// ── arguments ──

struct Args {
  const Command* cmd = nullptr;
  std::vector<std::string> raw;              // every word as typed (an app's command gets them all)
  std::vector<std::string> pos;              // after the command's words
  std::map<std::string, std::string> opt;    // --flag value, or "1"
  bool json_out = false;
  std::chrono::milliseconds within{0};  // how long a runtime has to answer (run_in); 0: as long as it takes
  fs::path socket_path;  // --socket, else paths::control_socket() when a command needs it: that can refuse (pb#176)
  const fs::path& socket() {
    if (socket_path.empty()) socket_path = paths::control_socket();
    return socket_path;
  }
  bool has(const std::string& k) const { return opt.contains(k); }
  std::string get(const std::string& k, const std::string& d = "") const {
    const auto it = opt.find(k);
    return it == opt.end() ? d : it->second;
  }
  std::string arg(std::size_t i) const { return i < pos.size() ? pos[i] : ""; }
};

Args* g_command = nullptr;  // the running command's, for what a plan has to ask paperboatd

const std::vector<std::string> kValued = {"--app", "--from", "--name", "--license", "--index", "--key", "--backend", "--socket", "--tail", "--source", "--kind", "--port", "--time", "--var", "--page", "--runtime", "--to", "--needs", "--hub", "--package", "--in", "--limit", "--title", "--description", "--note", "--summary", "--ops", "--since", "--until", "--state", "--as", "--signals", "--out", "--init", "--guest", "--example"};

// Whether the flag `s` takes `next` as its value, after the plain words `plain`: a valued flag takes the next word, never
// another flag (`example search lqr --index --json`); `share <hub folder> --open <who>` takes any word, so that a wrong
// one is told what it takes, and `example copy … --open` takes none.
bool takes_value(const std::string& s, const std::vector<std::string>& plain, std::string_view next) {
  if (next.starts_with("--")) return false;
  return std::ranges::find(kValued, s) != kValued.end() || (s == "--open" && !plain.empty() && plain.front() == "share");
}

// The longest registered name (or alias) the words start with; the rest are its arguments.
Args parse(int argc, char** argv) {
  Args a;
  std::vector<std::string> plain;
  a.raw.assign(argv + 1, argv + argc);
  for (int i = 1; i < argc; ++i) {
    const std::string s = argv[i];
    if (s == "--json") a.json_out = true;
    else if (i + 1 < argc && takes_value(s, plain, argv[i + 1])) a.opt[s] = argv[++i];
    else if (s.starts_with("--") && s.size() > 2) a.opt[s] = "1";
    else plain.push_back(s);
  }
  if (a.has("--socket")) a.socket_path = a.get("--socket");
  std::size_t best = 0;
  for (const auto& c : registry()) {
    if (c.tui) continue;
    std::vector<std::vector<std::string>> names = {words(c.name)};
    for (const auto& al : c.alias) names.push_back(words(al));
    for (const auto& n : names)
      if (n.size() > best && n.size() <= plain.size() && std::equal(n.begin(), n.end(), plain.begin())) {
        best = n.size();
        a.cmd = &c;
      }
  }
  a.pos.assign(plain.begin() + static_cast<long>(best), plain.end());
  return a;
}

// ── output ──

// A refusal: its words, its exit code, and what --json prints beside them (`msg`: its id in the catalogue, said.hpp).
struct Failure : std::runtime_error {
  Failure(const std::string& m, int c = 1, json x = json::object()) : std::runtime_error(m), code(c), extra(std::move(x)) {}
  int code;
  json extra;
};

/** A message of the catalogue (src/cli/messages.toml) as a refusal: `throw say("paperboat.msg.no-session", {{"session",
 *  id}}, 2)`. Its words are the catalogue's; --json prints its id as `msg`. */
Failure say(std::string_view id, said::Values values = {}, int code = 1, json extra = json::object()) {
  extra["msg"] = std::string(id);
  return Failure(said::words(id, values), code, std::move(extra));
}

void print_json(const json& j) { std::cout << j.dump(2) << "\n"; }

// A file written over another goes through the one checked writer (hub_io.cpp write_file): whole, or the old one stays as it
// was, on a full disk too, and it is said.
void write_whole(const fs::path& to, const std::string& text, const paperboat::hub::WriteOptions& options = {}) {
  try {
    paperboat::hub::write_file(to, text, options);
  } catch (const paperboat::hub::HubError& e) {
    throw say("paperboat.msg.cant-write-kept", {{"path", to.string()}, {"error", e.reason.empty() ? std::string(e.what()) : e.reason}});
  }
}

std::size_t columns_of(const std::string& s) { return paperboat::text::columns(s); }

// A plain table: columns padded to their widest cell.
void print_table(const std::vector<std::string>& head, const std::vector<std::vector<std::string>>& rows) {
  std::vector<std::size_t> w(head.size());
  for (std::size_t i = 0; i < head.size(); ++i) w[i] = columns_of(head[i]);
  for (const auto& r : rows)
    for (std::size_t i = 0; i < r.size() && i < w.size(); ++i) w[i] = std::max(w[i], columns_of(r[i]));
  auto line = [&](const std::vector<std::string>& r) {
    for (std::size_t i = 0; i < r.size(); ++i)
      std::cout << (i ? "  " : "") << (i + 1 < r.size() ? std::string(r[i]).append(w[i] - columns_of(r[i]), ' ') : r[i]);
    std::cout << "\n";
  };
  line(head);
  for (const auto& r : rows) line(r);
}

std::string fmt_bytes(long long b) {
  if (b < 0) return "-";
  const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
  double v = static_cast<double>(b);
  int u = 0;
  while (v >= 1024 && u < 4) v /= 1024, ++u;
  std::ostringstream o;
  o << std::fixed << std::setprecision(u ? 1 : 0) << v << " " << units[u];
  return o.str();
}

std::string fmt_secs(double s) {
  std::ostringstream o;
  if (s < 60) o << static_cast<int>(s) << "s";
  else if (s < 3600) o << static_cast<int>(s / 60) << "m";
  else o << static_cast<int>(s / 3600) << "h" << static_cast<int>(s / 60) % 60 << "m";
  return o.str();
}

// ── shipped data: the registries beside the binary (installed: share/paperboat; a build: the build dir) ──

// $PAPERBOAT_DATA_DIR first: tests (and a private registry) put their own apps.toml there.
fs::path data_file(const std::string& name) {
  std::vector<fs::path> dirs = {paths::exe_dir().parent_path() / "share" / "paperboat", paths::exe_dir()};
  if (const char* d = std::getenv("PAPERBOAT_DATA_DIR"); d && *d) dirs.insert(dirs.begin(), d);
  for (const fs::path& d : dirs)
    if (fs::exists(d / name)) return d / name;
  throw say("paperboat.msg.missing-file", {{"file", name}});
}

toml::table load_toml(const std::string& name) { return toml::parse_file(data_file(name).string()); }

// The [[key]] tables of a registry file; anything else under `key` is an error, never read as a table.
std::vector<toml::table> entries(const toml::table& t, const char* key) {
  std::vector<toml::table> out;
  const auto* node = t.get(key);
  if (!node) return out;
  const auto* a = node->as_array();
  if (!a) throw std::runtime_error(std::string(key) + " must be a list of [[" + key + "]] tables");
  for (const auto& n : *a) {
    if (!n.is_table()) throw std::runtime_error(std::string(key) + " must be a list of [[" + key + "]] tables");
    out.push_back(*n.as_table());
  }
  return out;
}

// ── installed apps: <home>/apps/<app> (the release, or a link to a checkout) and <home>/apps/<app>.toml ──

// Whether this command wrote something `paperboat list` is made of; each place that writes one calls list_touched(), and
// report_list() tells the open apps at the command's end.
std::atomic<bool> g_list_touched = false;  // several asks of GitHub at once write it
void list_touched() { g_list_touched = true; }

fs::path app_dir(const std::string& app) { return paths::home() / "apps" / app; }
fs::path app_marker(const std::string& app) { return paths::home() / "apps" / (app + ".toml"); }

// {version, from} of an installed app, or null.
json installed(const std::string& app) {
  std::error_code ec;
  if (!fs::exists(app_marker(app), ec)) return nullptr;
  const toml::table t = toml::parse_file(app_marker(app).string());
  return {{"version", t["version"].value_or(std::string())}, {"from", t["from"].value_or(std::string())}};
}

std::string app_of(const Command& c) { return c.app; }

// An app's command runs its own CLI with every word as typed (`paperboat run x` → `<app>/bin/… run x`).
int run_app_command(const Command& c, const std::vector<std::string>& raw) {
  std::vector<std::string> argv{c.exec.string()};
  argv.insert(argv.end(), raw.begin(), raw.end());
  std::vector<char*> p;
  for (auto& s : argv) p.push_back(s.data());
  p.push_back(nullptr);
  // the app's folder, for what it starts: paperboat-station reads the hello its engine takes there (QA of 0.6.0, N2)
  if (!c.app.empty()) ::setenv("PAPERBOAT_APP_DIR", app_dir(c.app).c_str(), 1);
  ::execv(p[0], p.data());
  throw say("paperboat.msg.app-command-not-started", {{"app", app_of(c)}, {"program", c.exec.string()}, {"error", std::strerror(errno)}});
}

std::vector<toml::table> app_entries(bool say_broken = false);
bool no_build_here(const toml::table& e);
std::string platform_words();

// How many letters to add, drop or change to make one word the other (Levenshtein's distance).
std::size_t letters_apart(std::string_view from, std::string_view to) {
  std::vector<std::size_t> row(to.size() + 1);
  std::iota(row.begin(), row.end(), std::size_t{0});
  for (std::size_t i = 1; i <= from.size(); ++i) {
    std::size_t diagonal = std::exchange(row[0], i);
    for (std::size_t j = 1; j <= to.size(); ++j)
      diagonal = std::exchange(row[j], std::min({row[j] + 1, row[j - 1] + 1, diagonal + std::size_t{from[i - 1] != to[j - 1]}}));
  }
  return row.back();
}

// A flag the command doesn't take is refused before anything is done, with the nearest it takes (pb#684: ignored, a
// mistyped --dry-run installed for real). commands.toml says what it takes: its usage (`args`) and `also`; --json and
// --socket are every command's. An app's command gets its words as typed.
void refuse_unknown_flags(const Args& a) {
  if (!a.cmd->exec.empty()) return;
  std::set<std::string> takes(a.cmd->also.begin(), a.cmd->also.end());
  takes.insert("--json");
  static const std::regex kFlag("--[a-z][a-z-]*");
  for (std::sregex_iterator it(a.cmd->args.begin(), a.cmd->args.end(), kFlag), end; it != end; ++it) takes.insert(it->str());
  for (const auto& [flag, value] : a.opt) {
    if (flag == "--socket" || takes.contains(flag)) continue;
    const std::string typed = flag.substr(0, flag.find('=')), near = std::ranges::min(takes, {}, [&](const std::string& t) { return letters_apart(typed, t); });
    throw say("paperboat.msg.unknown-flag", {{"command", a.cmd->name}, {"flag", flag}, {"near", near}}, 2);
  }
}

// A word no command has: if an app in the registry adds it (apps.toml `commands`), say which to install.
Failure unknown_command(const std::vector<std::string>& pos) {
  const std::string w = pos.empty() ? "" : pos[0];
  try {
    for (const auto& e : app_entries()) {  // apps.toml's and the indexes' (P9), before they are installed
      if (const auto* cmds = e["commands"].as_array())
        for (const auto& c : *cmds)
          if (c.value_or(std::string()) == w) {
            const std::string app = e["name"].value_or(std::string());
            // an installed app has its commands: the words that follow this one, not an install it has (QA of 0.6.0, NB6)
            if (!installed(app).is_null()) break;
            // its newest release has no archive for this machine, by the releases already kept: the install would fail (#636)
            if (no_build_here(e)) return say("paperboat.msg.no-command-no-build", {{"command", w}, {"app", app}, {"platform", platform_words()}}, 2, {{"app", app}});
            return say("paperboat.msg.no-command-install-app", {{"command", w}, {"app", app}}, 2, {{"app", app}});
          }
    }
  } catch (const std::exception&) {  // no registry beside this build: just the plain answer
  }
  // a word that starts commands (`package install`, …): the words as typed, and what follows it (pb#329)
  std::vector<std::string> next;
  for (const auto& c : registry())
    if (c.name.starts_with(w + " ")) {
      const std::string rest = c.name.substr(w.size() + 1), word = rest.substr(0, rest.find(' '));
      if (std::ranges::find(next, word) == next.end()) next.push_back(word);
    }
  if (!w.empty() && !next.empty() && pos.size() > 1) {
    std::string typed = w, has;
    for (std::size_t i = 1; i < pos.size() && i < 3; ++i) typed += " " + pos[i];
    for (std::size_t i = 0; i < next.size() && i < 6; ++i) has += (i ? ", " : "") + next[i];
    return say("paperboat.msg.no-command-in-group", {{"command", typed}, {"group", w}, {"commands", has + (next.size() > 6 ? ", …" : "")}}, 2);
  }
  return say("paperboat.msg.no-command", {{"command", w}}, 2);
}

// ── the daemon ──

// The leases in paperboatd's ps that hold someone's work: running or starting. A warm one idling, or one that ended,
// holds nobody's (the Launcher's restart counts the same: apps/launcher/src/update.ts).
std::size_t running_in(const json& ps) {
  std::size_t n = 0;
  if (ps.is_array())
    for (const auto& l : ps)
      if (const std::string st = l.value("state", std::string()); st == "running" || st == "starting") ++n;
  return n;
}

// After a paperboatd's version in words: nothing when it is this paperboat's
std::string other_version(const json& v) {
  return v == PAPERBOAT_VERSION ? "" : std::string(" · not this paperboat's ") + PAPERBOAT_VERSION + ": paperboat daemon stop restarts it";
}

std::string runtimes_words(std::size_t n) { return std::to_string(n) + (n == 1 ? " runtime runs" : " runtimes run"); }

// Wait, a minute at most, until paperboatd `pid` is gone, or has let go of its lock (exited, not yet reaped).
bool paperboatd_went(Args& a, pid_t pid) {
  bool went = true;
  if (const int fd = ::open((a.socket().string() + ".lock").c_str(), O_RDWR | O_CLOEXEC); fd >= 0) {
    went = false;
    for (int i = 0; i < 600 && !went; ++i) {
      went = ::kill(pid, 0) != 0 || ::flock(fd, LOCK_EX | LOCK_NB) == 0;
      if (!went) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    ::close(fd);
  }
  return went;
}

// Stop paperboatd and wait until it is gone, so that the next client starts a new one. if_idle: only when nothing runs
// in it. restart: the next one starts at once, so a podman machine the old one started stays up for it. Returns how many
// runtimes run in the one it left running (0: it stopped, or none was running). still: the pid of one that was asked and
// runs on.
std::size_t stop_paperboatd(Args& a, bool if_idle, bool restart = false, pid_t* still = nullptr) {
  pid_t pid = 0;
  try {
    ControlClient c(a.socket(), false);
    pid = c.call("hello")["pid"].get<pid_t>();
    // paperboatd refuses the stop itself when a runtime runs in it
    json args = json::object();
    if (if_idle) args["if_idle"] = true;
    if (restart) args["keep_machine"] = true;
    try {
      c.call("shutdown", args);
    } catch (const ControlError&) {
      if (!if_idle) throw;
      return std::max<std::size_t>(1, running_in(c.call("ps")));
    }
  } catch (const ControlError&) {
  }
  // it answers before it stops (its runtimes first): a client of the old one may already have started the next one
  if (pid > 0 && !paperboatd_went(a, pid) && still) *still = pid;
  return 0;
}

std::string unreachable_words(int pid) {
  return "paperboatd runs (pid " + std::to_string(pid) + "), but no command can reach it · `paperboat daemon stop` ends it\n";
}

// The lock of a paperboatd nobody can reach: held, though nobody answers on the socket for three seconds, as one that
// starts or stops does within them (#946).
DaemonLock unreachable_daemon(Args& a) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  for (;;) {
    try {
      ControlClient(a.socket(), false);
      return {};
    } catch (const ControlError&) {
    }
    const DaemonLock lock = daemon_lock(a.socket());
    if (!lock.held || std::chrono::steady_clock::now() >= until) return lock;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

// paperboatd, started when nobody listens. One of another version (an upgrade leaves the one before running: it
// served on with its own runtime registry, so modules were built with the old build image, QA of 0.5.0 B1) is
// restarted when nothing runs in it; else it serves this command, and one line says what to do.
std::unique_ptr<ControlClient> current_daemon(Args& a) {
  auto c = std::make_unique<ControlClient>(a.socket());
  std::string v;
  try {
    v = c->call("hello").value("version", std::string());
  } catch (const ControlError&) {
    return c;  // the command's own request says what is wrong
  }
  if (v.empty() || v == PAPERBOAT_VERSION) return c;
  c.reset();
  if (const auto n = stop_paperboatd(a, true, true))
    std::cerr << "paperboatd " << v << " still runs, not " << PAPERBOAT_VERSION << " as this paperboat: " << runtimes_words(n)
              << " in it; paperboat daemon stop restarts it and ends " << (n == 1 ? "that runtime" : "them") << "\n";
  return std::make_unique<ControlClient>(a.socket());
}

ControlClient& daemon(Args& a) {
  static std::unique_ptr<ControlClient> c;
  if (!c) c = current_daemon(a);
  return *c;
}

// What paperboatd does to an engine before a lease (paperboat#1): said, so a command isn't silent for the 10 s a
// podman machine takes to start
void say_engine(const json& e, const Args& a) {
  if (a.json_out || !e.contains("event")) return;
  const std::string ev = e["event"];
  if (ev == "engine.starting") std::cerr << "starting " << e.value("engine", "") << "'s machine " << e.value("machine", "") << "…\n";
  else if (ev == "engine.start_failed")
    std::cerr << e.value("engine", "") << "'s machine " << e.value("machine", "") << " didn't start: " << e.value("error", "") << "\n";
  else if (ev == "engine.machine_missing")
    std::cerr << e.value("engine", "") << " has no machine yet: `" << e.value("command", "") << "` makes one (" << e.value("download", "") << " to download)\n";
}

// Run a command in a short-lived exec runtime and wait for it: {exit code, output}.
std::pair<int, std::string> run_in(Args& a, const json& args, json* acquired = nullptr) {
  // one with a time limit has a connection of its own: closing it lets the lease go, and paperboatd ends what still runs
  std::unique_ptr<ControlClient> limited;
  if (a.within.count() > 0) limited = current_daemon(a);
  ControlClient& c = limited ? *limited : daemon(a);
  if (limited) c.deadline(std::chrono::steady_clock::now() + a.within);
  const auto silent = [&] {
    return say("paperboat.msg.runtime-silent", {{"time", network::time_words(std::chrono::duration_cast<std::chrono::seconds>(a.within))}});
  };
  try {
    c.call("subscribe");
    std::string lease;
    int code = -1;
    bool ended = false;
    std::map<std::string, int> exits;  // by lease: a command this short can end before acquire answers
    c.on_event = [&](const json& e) {
      if (e["event"] == "runtime.pulling" && !a.json_out) std::cerr << "pulling " << e["runtime"].get<std::string>() << "…\n";
      say_engine(e, a);
      if (e["event"] == "runtime.exited") {
        exits[e["lease"].get<std::string>()] = e["exit_code"].get<int>();
        if (e["lease"] == lease) {
          code = e["exit_code"].get<int>();
          ended = true;
          return false;
        }
      }
      return true;
    };
    json req = args;
    req["mode"] = "exec";
    req["owner"] = "cli";
    const json got = c.call("acquire", req);
    lease = got["id"].get<std::string>();
    if (acquired) *acquired = got;
    if (const auto it = exits.find(lease); it != exits.end()) {
      code = it->second;
      ended = true;
    } else {
      c.listen();
    }
    if (!ended) throw c.late() ? silent() : say("paperboat.msg.daemon-gone");
    const std::string out = c.call("logs", {{"lease", lease}, {"tail", 2000}})["text"].get<std::string>();
    c.call("release", {{"lease", lease}});
    c.on_event = {};  // it holds this call's variables
    return {code, out};
  } catch (const ControlError&) {
    if (c.late()) throw silent();
    throw;
  }
}

// How long doctor waits for a runtime to say what it has; the tests' PAPERBOAT_TEST_ANSWER_MS shortens it.
std::chrono::milliseconds answer_wait() {
  const char* v = std::getenv("PAPERBOAT_TEST_ANSWER_MS");
  return std::chrono::milliseconds(v && *v ? std::stoll(v) : 60'000);
}

// ── handlers ──

using Handler = std::function<int(Args&)>;

fs::path config_file() { return paths::home() / "config.toml"; }

std::string channel() {
  std::error_code ec;
  if (!fs::exists(config_file(), ec)) return "release";
  try {
    return toml::parse_file(config_file().string())["channel"].value_or(std::string("release"));
  } catch (...) {
    return "release";
  }
}

// ── apps and sessions ──

// Where an app's entry came from, for its messages: "apps.toml: <app>'s", or "<folder>/app.toml:" for an app's own.
std::string entry_of(const toml::table& e) {
  if (const auto f = e["_from"].value<std::string>()) return *f + ":";
  return "apps.toml: " + e["name"].value_or(std::string()) + "'s";
}

// The add-on kinds an app uses (`uses = ["julia-package"]`, pb#258): an app hears packages.changed for these. The
// kinds it declares itself (addons.toml) it uses too; a runtime's kind (julia-package) only when it says so.
json app_uses(const toml::table& e) {
  json out = json::array();
  if (e["uses"] && !e["uses"].as_array()) throw say("paperboat.msg.app-entry-uses-list", {{"entry", entry_of(e)}});
  if (const auto* u = e["uses"].as_array())
    for (const auto& x : *u) {
      const auto kind = x.value<std::string>();
      if (!kind || !valid_addon_name(*kind)) throw say("paperboat.msg.app-entry-uses-kind", {{"entry", entry_of(e)}});
      out.push_back(*kind);
    }
  return out;
}

// The packages that come with an app (RFC §8, pb#258): its entry's [packages], each at an exact version
// (`packages = { julixplot = "0.4.1" }`). The app pins them: they install and go with it.
json app_pins(const toml::table& e) {
  json out = json::object();
  if (e["packages"] && !e["packages"].as_table()) throw say("paperboat.msg.app-entry-packages-table", {{"entry", entry_of(e)}});
  if (const auto* t = e["packages"].as_table())
    for (const auto& [name, v] : *t) {
      const auto version = v.value<std::string>();
      if (!version || !valid_version(*version))
        throw say("paperboat.msg.app-entry-pin", {{"entry", entry_of(e)}, {"package", std::string(name.str())}});
      out[std::string(name.str())] = *version;
    }
  return out;
}

// An entry's list of file types (`key`: opens or views): bare extensions, lower case, without the dot; `list` and `value`
// the messages for one that isn't a list and a value that isn't one.
json app_extensions(const toml::table& e, std::string_view key, std::string_view list, std::string_view value) {
  json out = json::array();
  if (e[key] && !e[key].as_array()) throw say(list, {{"entry", entry_of(e)}});
  if (const auto* o = e[key].as_array())
    for (const auto& x : *o) {
      const auto ext = x.value<std::string>();
      if (!ext || ext->empty() || !std::ranges::all_of(*ext, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }))
        throw say(value, {{"entry", entry_of(e)}, {"value", ext ? "\"" + *ext + "\"" : std::string("a value that isn't a string")}});
      out.push_back(*ext);
    }
  return out;
}

// The file types an app opens (paperboat-ui#116): it owns them, and another app opens such a file in it.
json app_opens(const toml::table& e) {
  return app_extensions(e, "opens", "paperboat.msg.app-entry-opens-list", "paperboat.msg.app-entry-opens-value");
}

// The file types an app opens but doesn't own (the results format, stage 9): every app views "pbr", and a .pbr opens in
// the app that wrote it (its manifest's origin.app). A type can't be both an app's own and one it only views.
json app_views(const toml::table& e) {
  const json views = app_extensions(e, "views", "paperboat.msg.app-entry-views-list", "paperboat.msg.app-entry-views-value"),
             opens = app_opens(e);
  for (const auto& v : views)
    if (std::ranges::find(opens, v) != opens.end())
      throw say("paperboat.msg.app-entry-views-opens", {{"entry", entry_of(e)}, {"ext", v.get<std::string>()}});
  return views;
}

// The first words an app's commands add (its entry's `commands`), as listed; a value that isn't a string is skipped.
std::vector<std::string> app_words(const toml::table& e) {
  std::vector<std::string> out;
  if (const auto* c = e["commands"].as_array())
    for (const auto& x : *c)
      if (const auto w = x.value<std::string>()) out.push_back(*w);
  return out;
}

bool app_extension(std::string_view ext) {
  return !ext.empty() && std::ranges::all_of(ext, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
}

std::vector<std::string> strings_of(const toml::node* n) {
  std::vector<std::string> out;
  if (const auto* list = n ? n->as_array() : nullptr)
    for (const auto& x : *list)
      if (const auto text = x.value<std::string>()) out.push_back(*text);
  return out;
}

// Text that is shown as it is: a name of a menu, say. No longer than a sentence, and no line break in it.
bool short_text(const std::string& s) {
  std::vector<std::string> odd;
  return !s.empty() && !sentence(s, "", odd).empty() && odd.empty();
}

// What a search finds an app's action by (sentence(), aliases()); `odd` gets what doesn't count, and why.
json app_words_json(const toml::table& e, const std::string& at, std::vector<std::string>& odd) {
  return {{"description", sentence(e["description"].value_or(std::string()), at + "description", odd)}, {"alias", aliases(strings_of(e.get("alias")), at + "alias", odd)}};
}

// What is wrong with an app.toml's `[types]` and `[[actions]]`: what `app check` says. `unread`, when given, gets the
// place of each action that can't be read here. It is left out where the app is listed, and the app opens all the same:
// a newer Paperboat may read it. A key alone that isn't known leaves none out, unless it decides something (decides()).
std::vector<std::string> app_action_problems(const toml::table& t, const std::string& file, std::set<std::size_t>* unread = nullptr) {
  std::vector<std::string> out;
  std::optional<std::size_t> at;  // the action it reads
  const auto bad = [&](const std::string& key, const std::string& what) {
    out.push_back(file + ": " + key + " " + what);
    if (at && unread) unread->insert(*at);
  };
  const std::string kShortText = "must be one line of at most " + std::to_string(kSentenceLength) + " characters";
  std::set<std::string> opened;
  if (const auto* opens = t["opens"].as_array())
    for (const auto& x : *opens)
      if (const auto ext = x.value<std::string>()) opened.insert(*ext);

  if (const auto* types = t["types"].as_table()) {
    for (const auto& [key, node] : *types) {
      const std::string ext(key.str()), path = "types." + ext;
      const auto* type = node.as_table();
      if (!app_extension(ext)) bad(path, "isn't a file extension: lower case letters and digits, without a dot");
      if (!opened.contains(ext)) bad(path, "names a type the app doesn't open");
      if (!type) {
        bad(path, "must be a table");
        continue;
      }
      for (const auto& [field, value] : *type) {
        const std::string field_name(field.str());
        if (field_name != "label" && field_name != "icon" && field_name != "new") bad(path + "." + field_name, "is unknown");
        else if (!value.is_string() || value.value<std::string>()->empty()) bad(path + "." + field_name, "must be a string, not empty");
        else if (!short_text(*value.value<std::string>())) bad(path + "." + field_name, kShortText);
      }
      if (!type->contains("label")) bad(path + ".label", "is missing");
    }
  } else if (t["types"]) {
    bad("types", "must be a table of file types");
  }

  const auto* actions = t["actions"].as_array();
  if (!actions && t["actions"]) {
    bad("actions", "must be a list of tables");
    return out;
  }
  if (!actions) return out;

  const std::set<std::string> allowed_keys = {"id", "label", "description", "alias", "icon", "types", "on", "run", "cli", "key", "where", "primary"};
  const std::set<std::string> allowed_places = {"@hub", "@station"};
  const std::set<std::string> allowed_where = {"menu", "search", "card", "notch"};
  const std::set<std::string> allowed_placeholders = {"file", "hub", "port"};
  std::set<std::string> ids;
  std::map<std::string, std::size_t> primary_at;
  const auto commands = app_words(t);
  for (std::size_t i = 0; i < actions->size(); ++i) {
    const std::string path = "actions[" + std::to_string(i) + "]";
    at = i;
    const auto* action = (*actions)[i].as_table();
    if (!action) {
      bad(path, "must be a table");
      continue;
    }
    for (const auto& [key, _] : *action)
      if (const std::string k(key.str()); !allowed_keys.contains(k)) {
        if (decides(k)) bad(path + "." + k, "is unknown");
        else out.push_back(file + ": " + path + "." + k + " is unknown");
      }

    if (const auto* n = action->get("id")) {
      const auto id = n->value<std::string>();
      if (!id || !std::regex_match(*id, std::regex("[a-z][a-z0-9-]*"))) bad(path + ".id", "must be lower case letters, digits and -, a letter first");
      else if (!ids.insert(*id).second) bad(path + ".id", "duplicates action " + *id);
    } else bad(path + ".id", "is missing");

    for (const std::string key : {"label", "icon", "key"}) {
      if (key != "label" && !action->contains(key)) continue;
      const auto* n = action->get(key);
      if (!n) bad(path + "." + key, "is missing");
      else if (!n->is_string() || n->value<std::string>()->empty()) bad(path + "." + key, "must be a string, not empty");
      else if (!short_text(*n->value<std::string>())) bad(path + "." + key, kShortText);
    }

    if (const auto* n = action->get("description"); n && !n->is_string()) bad(path + ".description", "must be a string: one short sentence");
    for (const std::string key : {"alias", "on"})
      if (const auto* n = action->get(key); n && (!n->is_array() || strings_of(n).size() != n->as_array()->size())) bad(path + "." + key, "must be a list of strings");
    static const std::regex kPicked("[a-z][a-z0-9-]{0,23}(\\.[a-z0-9]{1,12})?");
    if (const auto* n = action->get("on"); n && n->is_array() && (n->as_array()->empty() || n->as_array()->size() > kAliases))
      bad(path + ".on", "must name at least one kind of thing to pick, and at most " + std::to_string(kAliases));
    for (const auto& kind : strings_of(action->get("on")))
      if (!std::regex_match(kind, kPicked)) bad(path + ".on", "has '" + kind + "', which isn't a kind of thing to pick: \"block\", \"face\", \"file.mo\"");

    std::vector<std::string> types;
    if (const auto* list = action->get("types"); !list && action->contains("on")) {  // for what is picked in the app itself
    } else if (!list || !list->as_array()) bad(path + ".types", "must be a list of file types or places");
    else {
      std::set<std::string> unique;
      for (const auto& item : *list->as_array()) {
        const auto value = item.value<std::string>();
        if (!value) {
          bad(path + ".types", "has a value that isn't a string");
          continue;
        }
        if (value->starts_with('@')) {
          if (!allowed_places.contains(*value)) bad(path + ".types", "has unknown place '" + *value + "' (use @hub or @station)");
        } else if (!app_extension(*value)) bad(path + ".types", "has '" + *value + "', not a file extension: lower case letters and digits, without a dot");
        if (!unique.insert(*value).second) bad(path + ".types", "repeats '" + *value + "'");
        types.push_back(*value);
      }
      if (list->as_array()->empty()) bad(path + ".types", "must name at least one file type or place");
    }

    const auto run = action->get("run") ? action->get("run")->value<std::string>() : std::optional<std::string>("page");
    if (!run) bad(path + ".run", "must be a string");
    else if (*run != "page" && *run != "cli") bad(path + ".run", "must be page or cli");

    if (const auto* cli = action->get("cli")) {
      const auto command = cli->value<std::string>();
      if (!command || command->empty()) bad(path + ".cli", "must be a string, not empty");
      else {
        if (!run || *run != "cli") bad(path + ".cli", "is only allowed when run is cli");
        const auto cli_words = words(*command);
        if (cli_words.empty()) bad(path + ".cli", "must start with one of the app's commands");
        else if (std::ranges::find(commands, cli_words.front()) == commands.end())
          bad(path + ".cli", "starts with '" + cli_words.front() + "', which isn't one of the app's commands");
        std::size_t cursor = 0;
        while (cursor < command->size()) {
          const auto open = command->find('{', cursor), close = command->find('}', cursor);
          if (open == std::string::npos && close == std::string::npos) break;
          if (open == std::string::npos || (close != std::string::npos && close < open)) {
            bad(path + ".cli", "has an invalid placeholder");
            break;
          }
          const auto end = command->find('}', open + 1);
          if (end == std::string::npos || (command->find('{', open + 1) != std::string::npos && command->find('{', open + 1) < end)) {
            bad(path + ".cli", "has an invalid placeholder");
            break;
          }
          const std::string placeholder = command->substr(open + 1, end - open - 1);
          if (!allowed_placeholders.contains(placeholder)) bad(path + ".cli", "has unsupported placeholder {" + placeholder + "}");
          cursor = end + 1;
        }
      }
    } else if (run && *run == "cli") bad(path + ".cli", "is required when run is cli");

    if (const auto* where = action->get("where")) {
      if (!where->as_array()) bad(path + ".where", "must be a list of menu, search, card or notch");
      else {
        std::set<std::string> seen;
        for (const auto& item : *where->as_array()) {
          const auto value = item.value<std::string>();
          if (!value || !allowed_where.contains(*value)) bad(path + ".where", "has an unknown place '" + (value ? *value : std::string("?")) + "' (use menu, search, card or notch)");
          else if (!seen.insert(*value).second) bad(path + ".where", "repeats '" + *value + "'");
        }
      }
    }
    bool primary = false;
    if (const auto* value = action->get("primary")) {
      if (const auto flag = value->value<bool>()) primary = *flag;
      else bad(path + ".primary", "must be true or false");
    }
    if (primary)
      for (const auto& type : types)
        if (!type.starts_with('@')) {
          const auto [it, fresh] = primary_at.emplace(type, i);
          if (!fresh) bad(path + ".primary", "conflicts with actions[" + std::to_string(it->second) + "] for ." + type);
        }
  }
  return out;
}

json app_types_json(const toml::table& e) {
  json out = json::object();
  const json opens = app_opens(e);
  if (const auto* types = e["types"].as_table())
    for (const auto& [key, node] : *types) {
      if (std::none_of(opens.begin(), opens.end(), [&](const json& x) { return x == std::string(key.str()); }) || !node.is_table() || !short_text((*node.as_table())["label"].value_or(std::string()))) continue;
      json value = json::object();
      if (const auto* type = node.as_table())
        for (const auto& [field, v] : *type)
          if (const auto text = v.value<std::string>(); text && short_text(*text) && (field.str() == "label" || field.str() == "icon" || field.str() == "new"))
            value[std::string(field.str())] = *text;
      out[std::string(key.str())] = std::move(value);
    }
  return out;
}

json app_actions_json(const toml::table& e) {
  json out = json::array();
  const std::string app = e["name"].value_or(std::string());
  std::set<std::size_t> unread;
  app_action_problems(e, "", &unread);
  if (const auto* actions = e["actions"].as_array())
    for (std::size_t i = 0; i < actions->size(); ++i)
      if (const auto* action = (*actions)[i].as_table(); action && !unread.contains(i)) {
        json value = json::object();
        if (const auto id = (*action)["id"].value<std::string>()) {
          value["id"] = *id;
          value["name"] = app + "." + *id;
        }
        value["run"] = "page";
        for (const std::string key : {"label", "icon", "run", "cli", "key"})
          if (const auto text = (*action)[key].value<std::string>()) value[key] = *text;
        std::vector<std::string> odd;
        value.update(app_words_json(*action, "", odd));
        if (action->contains("on")) value["on"] = strings_of(action->get("on"));
        if (const auto* types = (*action)["types"].as_array()) {
          json list = json::array();
          for (const auto& item : *types)
            if (const auto text = item.value<std::string>()) list.push_back(*text);
          value["types"] = std::move(list);
        }
        if (const auto* where = (*action)["where"].as_array()) {
          json list = json::array();
          for (const auto& item : *where)
            if (const auto text = item.value<std::string>()) list.push_back(*text);
          value["where"] = std::move(list);
        }
        if (const auto primary = (*action)["primary"].value<bool>()) value["primary"] = *primary;
        out.push_back(std::move(value));
      }
  return out;
}

// ── an app's own manifest, app.toml at the top of its folder (P9, pb#261) ──
// It says what the app is, as its apps.toml entry did: an installed app's own app.toml wins over that entry, and an app
// with one needs none. It has no version and no repo: the version is its package's, and so is where it comes from.

const std::vector<std::string_view> kAppKeys = {"name", "label", "description", "launch", "port", "icon",
                                                "runtimes", "commands", "opens", "views", "uses", "packages", "hosts", "needs",
                                                "types", "actions", "alias"};

// `e` with the keys of an app.toml alone: one that was passed over (a `repo`, say) is read by nothing further on.
toml::table app_keys(const toml::table& e) {
  toml::table t;
  for (const auto k : kAppKeys)
    if (const auto* n = e.get(k)) t.insert(k, *n);
  return t;
}

// The programs an app's server runs from this computer rather than from a runtime (its `needs`, QA of 0.6.0, N15): each
// on PATH at its version or newer. app install says when one is missing, app open refuses to start without it, and both
// name the command that installs it here.
struct HostTool {
  std::string_view name, label, min, dnf, apt, brew, url;
};
constexpr HostTool kHostTools[] = {{"node", "Node.js", "22.18", "nodejs", "nodejs", "node", "https://nodejs.org/en/download"}};
const HostTool* host_tool(std::string_view name) {
  const auto it = std::ranges::find(kHostTools, name, &HostTool::name);
  return it == std::end(kHostTools) ? nullptr : &*it;
}

// The add-on kinds an app hosts (its `hosts`): the ones its addons.toml declares, as listed; a value that isn't a string
// is skipped.
std::vector<std::string> app_hosts(const toml::table& e) {
  std::vector<std::string> out;
  if (const auto* h = e["hosts"].as_array())
    for (const auto& x : *h)
      if (const auto k = x.value<std::string>()) out.push_back(*k);
  return out;
}

// A path an app.toml names in its folder (`launch`, `icon`): relative, and inside it once its links are followed.
std::string inside_folder(const fs::path& folder, const std::string& rel) {
  const fs::path p(rel);
  if (rel.empty() || p.is_absolute() || p.has_root_name()) return "'" + rel + "' isn't a path inside the app's folder";
  const fs::path normal = p.lexically_normal();
  if (normal.empty() || *normal.begin() == "..") return "'" + rel + "' isn't a path inside the app's folder";
  if (folder.empty()) return "";  // an index's app.toml (P9): no folder yet, the path's form alone
  std::error_code ec;
  const fs::path base = fs::canonical(folder, ec), real = fs::canonical(folder / normal, ec);
  if (ec) return "'" + rel + "' isn't in the folder";  // "launch 'bin/x' isn't in the folder" (QA N12)
  const auto [end, _] = std::ranges::mismatch(base, real);
  if (end != base.end() || real == base) return "'" + rel + "' leads out of the app's folder";
  return "";
}

// Every problem of a folder's app.toml `t` (already parsed), each as "<file>: <key> …"; none: it is good. With no
// folder (an index's app.toml beside its entry, P9) its paths are checked for their form only, said as `shown`. A key
// this Paperboat doesn't know is a problem where the manifest is checked (`every`); where the app is opened or
// installed, only one that decides something (decides(), manifest.hpp).
std::vector<std::string> app_manifest_problems(toml::table t, const fs::path& folder, const std::string& shown = "", bool every = false) {
  const std::string file = folder.empty() ? shown : (folder / "app.toml").string();
  std::vector<std::string> out;
  const auto bad = [&](const std::string& key, const std::string& what) { out.push_back(file + ": " + key + " " + what); };
  for (const auto& [k, v] : t) {
    if (k.str() == "version") bad("version", "isn't for app.toml: the app's version is its package's");
    else if (k.str() == "paperboat") bad("paperboat", "isn't for app.toml: the Paperboat the app needs is its package's");
    else if (std::ranges::find(kAppKeys, k.str()) == kAppKeys.end() && (every || decides(k.str()))) bad(std::string(k.str()), "is unknown (a typo, or a newer format?)");
  }
  t.insert_or_assign("_from", file);
  const auto text = [&](const char* key, bool required) -> std::optional<std::string> {
    const auto* n = t.get(key);
    if (!n) {
      if (required) bad(key, "is missing");
      return std::nullopt;
    }
    if (!n->is_string() || n->value<std::string>()->empty()) return bad(key, "must be a string, not empty"), std::nullopt;
    return *n->value<std::string>();
  };
  if (const auto name = text("name", true); name && !std::regex_match(*name, std::regex("[a-z][a-z0-9-]*")))
    bad("name", "'" + *name + "' isn't an app's name: lower case letters, digits and -, a letter first");
  text("label", true);
  text("description", false);
  if (const auto* n = t.get("alias"); n && (!n->is_array() || strings_of(n).size() != n->as_array()->size())) bad("alias", "is a list of other words for the app: alias = [\"notebook\"]");
  if (const auto launch = text("launch", true))
    if (const std::string why = inside_folder(folder, *launch); !why.empty()) bad("launch", why);
  if (const auto* port = t.get("port"); !port) bad("port", "is missing: its home port");
  else if (const auto p = port->value<std::int64_t>(); !port->is_integer() || !p || *p < 1024 || *p > 65535)
    bad("port", "must be a port number, 1024 to 65535 (an app's home port is 30471 to 30499)");
  if (const auto icon = text("icon", false)) {
    if (const std::string why = inside_folder(folder, *icon); !why.empty()) bad("icon", why);
    else if (const std::string ext = fs::path(*icon).extension().string(); ext != ".png" && ext != ".svg") bad("icon", "must be a .png or an .svg");
  }
  if (const auto* r = t.get("runtimes")) {
    const auto* rs = r->as_array();
    if (!rs || !std::ranges::all_of(*rs, [](const toml::node& x) {
          const auto v = x.value<std::string>();
          return v && std::regex_match(*v, std::regex("[a-z][a-z0-9-]*@[0-9][0-9.]*"));
        }))
      bad("runtimes", "is a list of runtimes, each <runtime>@<version>: [\"julia@1.11\"]");
  }
  if (const auto* n = t.get("needs")) {
    if (!n->as_array()) bad("needs", "is a list of programs it runs: needs = [\"node\"]");
    else
      for (const auto& x : *n->as_array())
        if (const auto w = x.value<std::string>(); !w || !host_tool(*w)) bad("needs", "has '" + (w ? *w : std::string("?")) + "', which paperboat doesn't know: it knows node");
  }
  // the add-on kinds it hosts (QA of 0.6.0, N3): never one of the platform's own (kinds.toml)
  std::set<std::string> own_kinds;
  try {
    for (const auto& h : entries(load_toml("kinds.toml"), "handles")) own_kinds.insert(h["kind"].value_or(std::string()));
  } catch (const std::exception&) {  // no kinds.toml beside this build: app, runtime, example and tool, as it ships
    own_kinds = {"app", "runtime", "example", "tool"};
  }
  if (const auto* h = t.get("hosts")) {
    if (!h->as_array()) bad("hosts", "is a list of app package kinds: hosts = [\"toolkit\"]");
    else
      for (const auto& x : *h->as_array()) {
        const auto k = x.value<std::string>();
        if (!k || !std::regex_match(*k, std::regex("[a-z][a-z0-9-]*"))) bad("hosts", "has a kind that isn't one: lower case letters, digits and -");
        else if (own_kinds.contains(*k)) bad("hosts", "has '" + *k + "', a kind paperboat installs itself");
      }
  }
  const auto hosts = app_hosts(t);
  std::set<std::string> platform;  // the platform's own first words: an app can't take one, but the name of a kind it hosts
  for (const auto& c : registry())
    if (c.app.empty()) platform.insert(words(c.name).front());
  if (const auto* c = t.get("commands")) {
    if (!c->as_array()) bad("commands", "is a list of words: commands = [\"station\"]");
    else
      for (const auto& x : *c->as_array()) {
        const auto w = x.value<std::string>();
        if (!w || !std::regex_match(*w, std::regex("[a-z][a-z0-9-]*"))) bad("commands", "has a word that isn't one: lower case letters, digits and -");
        else if (platform.contains(*w) && std::ranges::find(hosts, *w) == hosts.end())
          bad("commands", "has '" + *w + "', a word of paperboat's own (an app adds to it only for a kind it hosts: hosts = [\"" + *w + "\"])");
      }
  }
  // given, hosts lists the kinds its addons.toml declares, no more and no less; an app without it (every one before
  // 0.6.0) hosts its kinds as before, but adds to none of paperboat's words
  if (std::error_code ec; !t.contains("hosts")) {
  } else if (!folder.empty() && fs::is_regular_file(folder / "addons.toml", ec)) {
    try {
      std::set<std::string> declared;
      for (const auto& h : entries(toml::parse_file((folder / "addons.toml").string()), "handles"))
        if (const auto k = h["kind"].value<std::string>()) declared.insert(*k);
      for (const auto& k : declared)
        if (std::ranges::find(hosts, k) == hosts.end()) bad("hosts", "lacks '" + k + "', a kind its addons.toml declares");
      for (const auto& k : hosts)
        if (!declared.contains(k)) bad("hosts", "has '" + k + "', which its addons.toml doesn't declare");
    } catch (const std::exception& e) {
      out.push_back((folder / "addons.toml").string() + ": " + e.what());
    }
  } else if (!folder.empty() && !hosts.empty()) {
    bad("hosts", "names kinds, but the folder has no addons.toml declaring them");
  }
  // what its commands.toml adds must be listed, so that before it is installed `paperboat <word>` says to install it.
  // Not a command under a word of paperboat's own (Malachite's `hub site`): the word stays paperboat's
  if (std::error_code ec; !folder.empty() && fs::is_regular_file(folder / "commands.toml", ec)) {
    try {
      std::vector<Command> its;
      add_commands(its, toml::parse_file((folder / "commands.toml").string()));
      const auto listed = app_words(t);
      std::set<std::string> said;
      for (const auto& cmd : its)
        if (const auto ws = words(cmd.name); !ws.empty() && std::ranges::find(listed, ws.front()) == listed.end() &&
                                             !(ws.size() > 1 && platform.contains(ws.front()) && std::ranges::find(hosts, ws.front()) == hosts.end()) &&
                                             said.insert(ws.front()).second)
          bad("commands", "lacks '" + ws.front() + "', a word its commands.toml adds");
    } catch (const std::exception& e) {
      out.push_back((folder / "commands.toml").string() + ": " + e.what());
    }
  }
  for (const auto& check : {app_uses, app_pins, app_opens, app_views}) {
    try {
      check(t);
    } catch (const Failure& f) {
      out.emplace_back(f.what());
    }
  }
  if (every)
    for (const auto& problem : app_action_problems(t, file)) out.push_back(problem);
  return out;
}

// A folder's own app.toml, checked, with `_from` its file; none when the folder has none.
std::optional<toml::table> app_manifest(const fs::path& folder) {
  const fs::path file = folder / "app.toml";
  if (std::error_code ec; !fs::is_regular_file(file, ec)) return std::nullopt;
  toml::table t;
  try {
    t = toml::parse_file(file.string());
  } catch (const toml::parse_error& e) {
    throw say("paperboat.msg.app-toml-unreadable", {{"file", file.string()}, {"error", std::string(e.description())}}, 2);
  }
  if (const auto problems = app_manifest_problems(t, folder); !problems.empty())
    throw say("paperboat.msg.app-toml-problems", {{"problem", problems.front()}, {"more", problems.size() > 1 ? " (and " + std::to_string(problems.size() - 1) + " more: paperboat app check " + folder.string() + ")" : ""}}, 2);
  t = app_keys(t);
  t.insert_or_assign("_from", file.string());
  return t;
}

// apps.toml's entry for an app, if it has one; none when it hasn't, or no apps.toml ships here.
std::optional<toml::table> listed_entry(const std::string& app) {
  try {
    for (auto& e : entries(load_toml("apps.toml"), "apps"))
      if (e["name"].value_or(std::string()) == app) return e;
  } catch (const Failure&) {  // no apps.toml beside this build
  }
  return std::nullopt;
}

// One sentence for a version that waits for a newer Paperboat: said beside the version that is taken instead, and in
// place of an install that can't be.
std::string waits_words(const PackageManifest& p) {
  return (p.label.empty() ? p.name : p.label) + " " + p.version + " needs Paperboat " + paperboat::needed(PAPERBOAT_VERSION, p.paperboat) + ": update Paperboat first";
}

// The same for a --json row: {version, paperboat, words, instead}, `instead` the version that is taken meanwhile (null:
// none in the index fits this Paperboat); null when no version waits.
json waits_json(const std::optional<PackageManifest>& p, const std::string& instead) {
  if (!p) return nullptr;
  return {{"version", p->version}, {"paperboat", paperboat::needed(PAPERBOAT_VERSION, p->paperboat)}, {"words", waits_words(*p)}, {"instead", instead == p->version ? json(nullptr) : json(instead)}};
}

// An app the indexes have (P9, pb#261): the package that holds it (its newest version this computer can install,
// preferred(); not a pre-release, with an app add-on and an app.toml beside its entry), and that app.toml, checked, with
// `_from` its file.
struct IndexApp {
  std::string package, version, index;
  bool is_signed = false;  // its index is signed, and the app.toml matched the signature
  toml::table entry;
  std::optional<PackageManifest> held;  // its newest version past `version` that waits for a newer Paperboat, if any
};
// The indexes' apps, read once per command: from the copies here, or (`fetch`) refreshed first as package install does.
const std::vector<IndexApp>& index_apps(bool fetch = false);
// Whether indexes are configured but none could be read by index_apps (offline, never fetched): app list says so.
bool no_index_read();
// Whether an index's fetch found git not installed: said in place of "offline" (QA of 0.7.0, P2).
bool& git_found_missing();
// Said when no index could be read (app list, toolkit list): why, and what is shown all the same.
void say_no_index(const char* shown) {
  std::cerr << "paperboat: no index could be read (" << (git_found_missing() ? "git is not installed" : "offline, or never fetched") << "): " << shown << "\n";
}
std::string app_package(const std::string& app);
std::optional<toml::table> package_record(const std::string& name);
bool index_signed(const std::string& index);  // a key is recorded for it
std::optional<IndexApp> index_app(const std::string& app) {
  for (const auto& x : index_apps())
    if (x.entry["name"].value_or(std::string()) == app) return x;
  return std::nullopt;
}

// The first line of an app.toml paperboat wrote: it is not the release's own, so doctor doesn't hold it to the index's
constexpr std::string_view kWrittenAppToml = "# Written by Paperboat: this release came with no app.toml.\n";

// An installed app whose release came with no app.toml gets one, from `e` (the entry that stands for it now): what it is
// stays known with no apps.toml and no index. Never into a checkout, which is yours; an entry this release can't bear (a
// kind its addons.toml lacks) is left unwritten.
void keep_app_toml(const std::string& app, const toml::table& e) {
  const json inst = installed(app);
  const fs::path dir = app_dir(app), file = dir / "app.toml";
  std::error_code ec;
  if (inst.is_null() || !inst["from"].get<std::string>().empty() || !fs::is_directory(fs::symlink_status(dir, ec)) ||
      fs::exists(fs::symlink_status(file, ec)))
    return;
  const toml::table t = app_keys(e);
  try {
    if (!app_manifest_problems(t, dir).empty()) return;
  } catch (const std::exception&) {
    return;
  }
  std::ostringstream out;
  out << kWrittenAppToml << t << "\n";
  try {
    write_whole(file, out.str());  // whole or not at all: others read it
  } catch (const Failure&) {}
}

// What an app is: an installed app's own app.toml, else its index's app.toml (P9), else its apps.toml entry. An
// app.toml has no repo: while releases come from GitHub, its entry's stays.
toml::table registry_entry(const std::string& app) {
  std::optional<toml::table> listed = listed_entry(app);
  const bool here = valid_addon_name(app) && !installed(app).is_null();
  if (here)
    if (auto own = app_manifest(app_dir(app))) {
      if (listed && (*listed)["repo"].is_string()) own->insert_or_assign("repo", *(*listed)["repo"].value<std::string>());
      return *own;
    }
  std::optional<toml::table> e;
  if (auto from_index = index_app(app)) {
    e = std::move(from_index->entry);
    if (listed && (*listed)["repo"].is_string()) e->insert_or_assign("repo", *(*listed)["repo"].value<std::string>());  // as above
  } else {
    e = std::move(listed);
  }
  if (!e) throw say("paperboat.msg.no-app", {{"app", app}}, 2);
  if (here) keep_app_toml(app, *e);
  return *e;
}

// Every app: apps.toml's, each installed one's own app.toml winning, then the installed apps no entry lists. An app.toml
// that is broken has its entry (if any) stand for it, and is said only by `app list` (`say_broken`): `app check` and the
// commands that start the app read it themselves, and the others are about something else.
std::vector<toml::table> app_entries(bool say_broken) {
  std::vector<toml::table> out;
  std::set<std::string> names;
  std::error_code ec;
  for (const auto& e : entries(load_toml("apps.toml"), "apps")) names.insert(e["name"].value_or(std::string()));
  for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec))
    if (f.path().extension() == ".toml") names.insert(f.path().stem().string());
  std::vector<std::string> order;  // apps.toml's order first, then the indexes', then the others by name
  for (const auto& e : entries(load_toml("apps.toml"), "apps")) order.push_back(e["name"].value_or(std::string()));
  for (const auto& x : index_apps())
    if (const std::string n = x.entry["name"].value_or(std::string()); std::ranges::find(order, n) == order.end()) order.push_back(n);
  for (const auto& n : names)
    if (std::ranges::find(order, n) == order.end()) order.push_back(n);
  for (const auto& n : order) {
    try {
      out.push_back(registry_entry(n));
    } catch (const Failure& f) {
      if (auto listed = listed_entry(n)) {
        out.push_back(*listed);
      } else if (const json inst = installed(n); !inst.is_null() && !inst["from"].get<std::string>().empty() && !fs::exists(app_dir(n), ec)) {
        // a linked checkout that is gone (moved or deleted): listed as it is, and doctor says what is wrong with it
        toml::table gone;
        gone.insert("name", n);
        gone.insert("label", n);
        gone.insert("description", "");
        out.push_back(gone);
        continue;
      }
      if (say_broken) std::cerr << "paperboat: " << f.what() << "\n";
    }
  }
  return out;
}

std::string need_arg(Args& a, const char* what) {
  if (a.arg(0).empty()) throw say("paperboat.msg.which", {{"what", what}, {"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  return a.arg(0);
}

// An app's or a session's name, which becomes a file name under <home>/apps or the sessions folder: never a path.
std::string need_name(Args& a, const char* what) {
  const std::string n = need_arg(a, what);
  if (n.find('/') != std::string::npos || n == "." || n == "..") throw say("paperboat.msg.no-named", {{"what", what}, {"name", n}}, 2);
  return n;
}

// owner/name of a GitHub URL (or owner/name itself).
std::string github_slug(std::string repo) {
  for (const std::string p : {"https://github.com/", "http://github.com/"})
    if (repo.starts_with(p)) repo.erase(0, p.size());
  if (repo.ends_with(".git")) repo.resize(repo.size() - 4);
  return repo;
}

// A GitHub token, when there is one ($GITHUB_TOKEN, $GH_TOKEN, else the GitHub CLI's: `gh auth token`; never required),
// as the header line curl reads on its stdin (-H @-): in its argv, ps would show it to anyone here, and a file of it
// stayed behind a command killed while it asked (pb#206). Empty: no token. Looked up once.
const std::string& github_auth_header() {
  static const std::string header = [] {
    std::string token;
    for (const char* v : {"GITHUB_TOKEN", "GH_TOKEN"})
      if (const char* t = std::getenv(v); t && *t) {
        token = t;
        break;
      }
    if (token.empty()) {
      const auto r = network::run({"gh", "auth", "token"}, network::kToken.whole, "gh", network::kToken.say, {{"GH_PROMPT_DISABLED", "1"}, {"GH_NO_UPDATE_NOTIFIER", "1"}});
      if (r.ok()) token = r.stdout_text.substr(0, r.stdout_text.find_first_of("\r\n"));
    }
    return token.empty() ? token : "Authorization: Bearer " + token + "\n";
  }();
  return header;
}

struct Curl {
  std::vector<std::string> args;
  std::string input;  // its stdin: the token's header, or nothing
  network::Wait wait;
};

// curl asking GitHub's API for <api>/repos/<path> (`accept` picks the media type); $PAPERBOAT_GITHUB_API replaces the
// API, a folder (file://) or a stub server in the tests. GitHub allows 60 anonymous asks an hour per address; a token
// lifts it, sent only to GitHub's API (https only, redirects too) or the Enterprise one $PAPERBOAT_GITHUB_TOKEN_API names.
Curl github_curl(const std::string& path, const std::string& accept, const network::Wait& wait) {
  const char* env = std::getenv("PAPERBOAT_GITHUB_API");
  const char* allowed = std::getenv("PAPERBOAT_GITHUB_TOKEN_API");
  const std::string github = "https://api.github.com", api = env && *env ? env : github;
  Curl curl{.args = {"-sSL", "-H", "Accept: " + accept}, .input = {}, .wait = wait};
  if (api == github) curl.args.insert(curl.args.end(), {"--proto", "=https", "--proto-redir", "=https"});
  if (api == github || (allowed && *allowed && api == allowed)) curl.input = github_auth_header();
  if (!curl.input.empty()) curl.args.insert(curl.args.end(), {"-H", "@-"});
  curl.args.push_back(api + "/repos/" + path);
  return curl;
}

// A time of today as the clock shows it ("14:05"), of another day with its date ("Dec 17 14:05").
std::string when_words(std::time_t t) {
  std::tm local{}, today{};
  const std::time_t now = std::time(nullptr);
  ::localtime_r(&t, &local);
  ::localtime_r(&now, &today);
  char out[32];
  std::strftime(out, sizeof out, local.tm_yday == today.tm_yday && local.tm_year == today.tm_year ? "%H:%M" : "%b %e %H:%M", &local);
  return out;
}

// ── GitHub's back-off: a marker file says when to ask again, and why. Of one thing asked (<key>.ask, github_kept's), or of
// the address (<releases>/.github.ask).

json read_json(const fs::path& f) {
  try {
    return json::parse(std::ifstream(f));
  } catch (...) { return nullptr; }
}

// Whole or not at all: another paperboat reading it at that moment (the Launcher polls app list from two places) reads the old
// one or the new one, never an empty one it would take for no back-off. A cache: what can't be kept is asked for again.
void put_json(const fs::path& f, const json& j) {
  static std::mutex one;  // one write at a time: the temporary file is named by the process (several asks of GitHub at once)
  const std::lock_guard lock(one);
  try {
    write_whole(f, j.dump());
  } catch (const Failure&) {}
}

json sane_marker(json a) {  // a torn or hand-edited one is no state at all
  if (!a.is_object() || (a.contains("etag") && !a["etag"].is_string()) || (a.contains("retry") && !a["retry"].is_number_integer()) ||
      (a.contains("limit") && !a["limit"].is_boolean()))
    return json::object();
  return a;
}

fs::path address_marker() { return paths::home() / "cache" / "releases" / ".github.ask"; }

std::string github_api() {
  const char* env = std::getenv("PAPERBOAT_GITHUB_API");
  return env && *env ? env : "https://api.github.com";
}

// The address's back-off, of the API asked: a stand-in's, or GitHub's, so another API's is none of this one's.
json address_back_off() {
  json all = sane_marker(read_json(address_marker()));
  return all.value("api", std::string()) == github_api() ? all : json::object();
}

std::atomic<int> g_github_asks = 0;  // how many this command has made

// One ask of GitHub: what it answered. `ran`: curl got an answer. `again`: GitHub's limit, asked again then.
struct GithubAnswer {
  bool ran = false;
  int status = 200;  // a file:// answer has headers but no status line
  std::string body, etag;
  std::time_t again = 0;
};

GithubAnswer github_ask(Curl curl) {
  ++g_github_asks;
  const std::time_t now = std::time(nullptr);
  curl.args.insert(curl.args.end() - 1, {"-D", "-"});  // the headers before the body: one block each answer, redirects too
  const auto r = network::curl(curl.args, curl.wait, curl.input);
  GithubAnswer a;
  if (!r.ok()) return a;
  a.ran = true;
  a.body = r.stdout_text;
  long remaining = -1, reset = 0, retry_after = 0;
  for (bool first = true; first || a.body.starts_with("HTTP/"); first = false) {
    const auto end = a.body.find("\r\n\r\n");
    if (end == std::string::npos) break;
    std::istringstream head(a.body.substr(0, end));
    a.body.erase(0, end + 4);
    a.etag.clear();
    for (std::string l; std::getline(head, l);) {
      if (!l.empty() && l.back() == '\r') l.pop_back();
      if (l.starts_with("HTTP/")) {
        a.status = std::atoi(l.c_str() + l.find(' '));
        continue;
      }
      const auto colon = l.find(':');
      if (colon == std::string::npos) continue;
      const auto v = l.find_first_not_of(' ', colon + 1);  // `X-Foo:` has no value
      std::string name = l.substr(0, colon), value = v == std::string::npos ? "" : l.substr(v);
      std::ranges::transform(name, name.begin(), [](unsigned char c) { return std::tolower(c); });
      if (name == "etag") a.etag = value;
      else if (name == "x-ratelimit-remaining") remaining = std::atol(value.c_str());
      else if (name == "x-ratelimit-reset") reset = std::atol(value.c_str());
      else if (name == "retry-after") retry_after = std::atol(value.c_str());  // seconds; a date (HTTP's other form) reads as 0
    }
  }
  // GitHub's limit: the hourly one (none left, until `reset`) or its secondary one (a 403 with asks left and a Retry-After, or a 429),
  // each said as it says: ask again then, never sooner than a minute, never later than the hour (#625 R1)
  if ((a.status == 403 || a.status == 429) && (remaining == 0 || retry_after > 0 || a.status == 429))
    a.again = retry_after > 0 ? now + std::clamp<long>(retry_after, 60, 3600) : reset > now ? std::min<std::time_t>(reset, now + 3600)
                                                                                            : now + 300;
  return a;
}

// github_kept's `max_age` for what is kept alone, however old: GitHub is never asked (paperboat#994)
constexpr std::chrono::seconds kKeptOnly{-1};
thread_local bool t_ask_quietly = false;  // one of several asks at once: another says that they wait

// GitHub's releases of `repo` (a GitHub URL or owner/name), kept in <home>/cache/releases: `app list` asks on every
// Launcher poll, so it takes what is younger than `max_age` (0: always ask). The kept file's time is when GitHub last
// answered: a 304 to its ETag renews it (with a token, a 304 doesn't count against GitHub's limit; without one it does), a failed ask never touches it (#104) but waits
// before the next one (<key>.ask: the ETag, and when to ask again: when the limit resets, else in five minutes).
// GitHub out of reach: what was kept, else null; `stale` (when asked for) says why and when it asks again.
// `path` is what is asked of the API (repos/<path>), `key` the kept file's name; an answer that isn't JSON of the kind
// `array` says is not kept (a 404 is, as null). main's newest commit is kept the same way (main_commit).
json github_kept(const std::string& path, const std::string& key, bool array, std::chrono::seconds max_age, json* stale) {
  const fs::path kept = paths::home() / "cache" / "releases" / (key + ".json"), ask_file = kept.parent_path() / (key + ".ask");
  std::error_code ec;
  const auto at = fs::last_write_time(kept, ec);
  const bool have = !ec;
  json ask = sane_marker(read_json(ask_file));
  // GitHub's limit, and GitHub out of reach, are of the address, not of one repository: the first repository to find
  // either keeps it for all of them, so fifty repositories cost one ask, not fifty (#625 R2, R3)
  const fs::path all_file = address_marker();
  const std::string api = github_api();
  json all = address_back_off();
  static std::atomic<bool> down = false;  // this run found GitHub out of reach: the repositories after the first aren't each waited for
  const std::time_t now = std::time(nullptr);
  const auto failed = [&](bool limit, std::time_t retry, bool asked = true, bool everyone = true) {
    if (asked) ask["retry"] = retry, ask["limit"] = limit, put_json(ask_file, ask);  // backing off, nothing new to keep
    if (asked && everyone) put_json(all_file, json{{"retry", retry}, {"limit", limit}, {"api", api}});
    if (stale) *stale = {{"reason", limit ? "limit" : "offline"}, {"retry", retry}};
    return have ? read_json(kept) : json(nullptr);
  };
  const auto backing = [&](const json& b) { return b.value("retry", std::time_t{0}) > now && (max_age.count() > 0 || b.value("limit", false)); };
  const auto still_late = [&] {
    if (stale)
      for (const json* b : std::initializer_list<const json*>{&ask, &all})
        if (b->value("retry", std::time_t{0}) > now) *stale = {{"reason", b->value("limit", false) ? "limit" : "offline"}, {"retry", (*b)["retry"]}};
  };
  // what is kept alone, or fresh enough: taken as it is, and still said to be late while a back-off stands, so a poll doesn't undo what a refused check said (#623)
  if (max_age == kKeptOnly || (have && max_age.count() > 0 && fs::file_time_type::clock::now() - at < max_age)) {
    still_late();
    return have ? read_json(kept) : json(nullptr);
  }
  // backing off: a poll doesn't ask again, nor does --refresh while GitHub's limit is known to be hit (it asks again when the limit ends)
  for (const json* b : std::initializer_list<const json*>{&ask, &all})
    if (backing(*b)) return failed(b->value("limit", false), (*b)["retry"].get<std::time_t>(), false);
  if (down) return failed(false, now + 300, false);

  // a poll shows what it has without it, as one with a list kept does
  auto curl = github_curl(path, "application/vnd.github+json", have || max_age.count() > 0 ? network::with_copy() : network::without_copy());
  if (have && ask.contains("etag")) curl.args.insert(curl.args.end() - 1, {"-H", "If-None-Match: " + ask["etag"].get<std::string>()});
  if (t_ask_quietly) curl.wait.say = false;
  const GithubAnswer r = github_ask(curl);
  if (!r.ran) return down = true, failed(false, now + 300);
  const int status = r.status;
  if (status == 304 && have) {
    fs::last_write_time(kept, fs::file_time_type::clock::now(), ec);
    ask.erase("retry");
    put_json(ask_file, ask);
    if (!all.empty()) fs::remove(all_file, ec);  // GitHub answered: the back-off found before this ask goes, not one found beside it
    return read_json(kept);
  }
  if (r.again) return failed(true, r.again);
  json out = nullptr;
  if (status == 200) try {
      out = json::parse(r.body);
    } catch (...) {}
  // what is kept is of the shape the callers read: a list of releases is a list of objects (#625 R4)
  const bool shaped = array ? out.is_array() && std::ranges::all_of(out, [](const json& x) { return x.is_object(); }) : out.is_object();
  if (!shaped && status != 404) return failed(false, now + 300, true, false);
  put_json(kept, out);  // a 404 is kept too ("null"): the repo has no releases
  list_touched();       // an app that isn't here may have its first release for this computer
  ask = r.etag.empty() ? json::object() : json{{"etag", r.etag}};
  put_json(ask_file, ask);
  if (!all.empty()) fs::remove(all_file, ec);  // as above
  return out;
}

// GitHub not asked, or not answering, with nothing kept to read: its limit or out of reach, and when it is asked again, as
// github_kept's `stale` says it (null: it answered, with nothing to read).
Failure github_unanswered(const std::string& what, const json& stale) {
  if (stale.is_null()) return say("paperboat.msg.github-unreachable", {{"what", what}});
  return say(stale["reason"] == "limit" ? "paperboat.msg.github-limit-until" : "paperboat.msg.github-offline-until",
             {{"what", what}, {"when", when_words(stale["retry"].get<std::time_t>())}}, 1, {{"stale", stale}});
}

// What of `repos/<path>` github_kept doesn't keep. A failure for GitHub's limit, or for GitHub out of reach, carries
// `stale`; both are kept for the address, and until then not asked again: the limit never, out of reach only on a `poll`
// (a command without --refresh). `have`: the caller has a copy to use when nothing comes.
std::string github_get(const std::string& path, const std::string& accept = "application/vnd.github+json", bool poll = false, bool have = false) {
  const json all = address_back_off();
  if (const std::time_t retry = all.value("retry", std::time_t{0}); retry > std::time(nullptr) && (poll || all.value("limit", false)))
    throw github_unanswered(path, {{"reason", all.value("limit", false) ? "limit" : "offline"}, {"retry", retry}});
  const GithubAnswer r = github_ask(github_curl(path, accept, have ? network::with_copy() : network::without_copy()));
  if (!r.ran || r.again) {
    const bool limit = r.again != 0;
    const std::time_t retry = limit ? r.again : std::time(nullptr) + 300;
    put_json(address_marker(), {{"retry", retry}, {"limit", limit}, {"api", github_api()}});
    throw github_unanswered(path, {{"reason", limit ? "limit" : "offline"}, {"retry", retry}});
  }
  if (r.status >= 400) throw say("paperboat.msg.github-unreachable-why", {{"what", path}, {"error", "HTTP " + std::to_string(r.status)}});
  std::error_code ec;
  fs::remove(address_marker(), ec);  // GitHub answered
  return r.body;
}

// The `stale` of a failure to get something from GitHub: its own; else (an answer that can't be read) as out of reach.
json stale_of(const std::exception& e) {
  if (const auto* f = dynamic_cast<const Failure*>(&e); f && f->extra.contains("stale")) return f->extra["stale"];
  return {{"reason", "offline"}, {"retry", std::time(nullptr) + 300}};
}

// What the terminal says of `stale`, after what is shown in its place.
std::string stale_words(const json& stale) {
  return (stale["reason"] == "limit" ? "GitHub's limit for this address is used up · asks again at " : "GitHub is out of reach · tries again at ") +
         when_words(stale["retry"].get<std::time_t>());
}

json releases_of(const std::string& repo, std::chrono::seconds max_age, json* stale = nullptr) {
  std::string key = github_slug(repo);
  std::ranges::replace(key, '/', '_');
  return github_kept(github_slug(repo) + "/releases?per_page=30", key, true, max_age, stale);
}

// main's newest commit of `repo` as GitHub gives it ({sha, html_url, commit: {committer: {date}}}), kept and backed off as
// its releases are (P7 of the channels' QA): GitHub out of reach, the kept one; none kept, a readable error.
json main_commit(const std::string& repo, std::chrono::seconds max_age = {}, json* stale = nullptr) {
  json unasked = nullptr;
  json& late = stale ? *stale : unasked;
  std::string key = github_slug(repo) + "/main";
  std::ranges::replace(key, '/', '_');
  json c = github_kept(github_slug(repo) + "/commits/main", key, false, max_age, &late);
  if (!c.is_object()) throw github_unanswered("main's newest commit of " + github_slug(repo), late);
  return c;
}

// A member of GitHub's answer as the type the CLI reads, whatever the answer holds: a wrong shape is no member (`json::value` throws
// type_error.302 on it, which reached the user as it was, #625 R4).
std::string text_of(const json& j, const char* key) { return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string(); }
bool flag_of(const json& j, const char* key) { return j.is_object() && j.contains(key) && j[key].is_boolean() && j[key].get<bool>(); }

// A GitHub release as the CLI uses it: {version, tag, prerelease, url, assets: {name: download url}, files: [{name,
// url, digest, size}]}. A nightly's tag is always `nightly`: its version is its name's (channel.hpp).
json release_json(const json& rel) {
  std::string tag = text_of(rel, "tag_name"), version = tag;
  if (version.starts_with('v')) version.erase(0, 1);
  if (tag == "nightly") {
    version = text_of(rel, "name");
    if (version.starts_with('v')) version.erase(0, 1);
  }
  json assets = json::object(), files = json::array();
  if (rel.is_object() && rel.contains("assets") && rel["assets"].is_array())
    for (const auto& x : rel["assets"]) {
      if (!x.is_object()) continue;
      assets[text_of(x, "name")] = text_of(x, "browser_download_url");
      files.push_back({{"name", text_of(x, "name")}, {"url", text_of(x, "browser_download_url")}, {"digest", x.contains("digest") && x["digest"].is_string() ? x["digest"] : json("")}, {"size", x.contains("size") && x["size"].is_number() ? x["size"] : json(0)}});
    }
  return {{"version", version}, {"tag", tag}, {"prerelease", flag_of(rel, "prerelease")}, {"url", text_of(rel, "html_url")}, {"assets", assets}, {"files", files}};
}

// GitHub's releases as release_json makes them, drafts left out.
std::vector<json> listed(const json& all) {
  std::vector<json> out;
  if (all.is_array())
    for (const auto& rel : all)
      if (rel.is_object() && !flag_of(rel, "draft")) out.push_back(release_json(rel));
  return out;
}

// GitHub's releases of `repo` that aren't drafts, as release_json makes them; throws when GitHub can't be reached.
std::vector<json> releases_list(const std::string& repo, std::chrono::seconds max_age = {}, json* stale = nullptr) {
  json unasked = nullptr;
  json& late = stale ? *stale : unasked;
  const json all = releases_of(repo, max_age, &late);
  if (!all.is_array()) throw github_unanswered("the releases of " + github_slug(repo), late);
  return listed(all);
}

// The releases of `repo` an earlier ask kept, with no request to GitHub: nullopt when none is kept (never asked, or the
// repo has none), so a caller keeps the words it had.
std::optional<std::vector<json>> kept_releases(const std::string& repo) {
  std::string key = github_slug(repo);
  std::ranges::replace(key, '/', '_');
  try {
    const json all = json::parse(std::ifstream(paths::home() / "cache" / "releases" / (key + ".json")));
    if (all.is_array()) return listed(all);
  } catch (const std::exception&) {
  }
  return std::nullopt;
}

std::vector<channels::Release> as_releases(const std::vector<json>& list) {
  std::vector<channels::Release> out;
  for (const auto& r : list) out.push_back({r["version"].get<std::string>(), r["tag"].get<std::string>(), r["prerelease"].get<bool>()});
  return out;
}

// The release of `list` with this version, or null.
json release_of(const std::vector<json>& list, const std::optional<channels::Release>& r) {
  if (r)
    for (const auto& x : list)
      if (x["version"] == r->version) return x;
  return nullptr;
}

// The pages on GitHub of those of `list`'s releases whose version is one of `versions`, {version: url}: the Launcher's
// Release notes (#750). A version the list doesn't hold has none, so no link leads nowhere.
json release_pages(const std::vector<json>& list, const std::vector<json>& versions) {
  json out = json::object();
  for (const auto& r : list)
    if (std::ranges::find(versions, r["version"]) != versions.end() && !r["url"].get<std::string>().empty()) out[r["version"].get<std::string>()] = r["url"];
  return out;
}

// GitHub's newest release of `repo` on `ch` (channel.hpp: release, beta's betas and releases, dev's all three), or the one tagged
// v<want>, as release_json makes it; or null. Throws when GitHub can't be reached.
json newest_release(const std::string& repo, const std::string& want = "", std::chrono::seconds max_age = {}, json* stale = nullptr,
                    const std::string& ch = channel()) {
  const auto list = releases_list(repo, max_age, stale);
  if (!want.empty()) {
    for (const auto& r : list)
      if (r["version"] == want) return r;
    return nullptr;
  }
  return release_of(list, channels::newest(ch, as_releases(list)));
}

// Each channel's newest version of `repo` ({release, beta, dev}: a version, or null when it has none; beta's is the newest
// of beta and release, dev's of all three): what the Launcher's one rule (apps/launcher/src/channel.ts offerOf) picks
// from.
json newest_by_channel(const std::vector<json>& list) {
  json out = json::object();
  const auto rs = as_releases(list);
  for (const char* ch : {"release", "beta", "dev"}) {
    const auto n = channels::newest(ch, rs);
    out[ch] = n ? json(n->version) : json(nullptr);
  }
  return out;
}

// What installing takes (not updating): the channel's newest (channel.hpp), the pick an update would offer, so beta never
// installs a beta older than the newest release.
json newest_to_install(const std::string& repo, std::chrono::seconds max_age = {}, json* stale = nullptr) {
  const auto list = releases_list(repo, max_age, stale);
  return release_of(list, channels::newest(channel(), as_releases(list)));
}

std::vector<update::Asset> release_files(const json& rel);

// An app's archive among a release's files for `platform`: `<app>-<version>-<os>-<cpu>.tar.gz`, or for Linux x86_64 the plain
// `<app>-<version>.tar.gz` of the releases before per-platform names (pb#415); files.end() when it has none.
std::vector<update::Asset>::const_iterator find_archive(const std::vector<update::Asset>& files, const std::string& app, const std::string& version,
                                                        const std::string& platform) {
  auto it = std::ranges::find(files, app + "-" + version + "-" + platform + ".tar.gz", &update::Asset::name);
  if (it == files.end() && platform == "linux-x86_64") it = std::ranges::find(files, app + "-" + version + ".tar.gz", &update::Asset::name);
  return it;
}

// Whether `rel` has the archive of `app` for `platform`.
bool has_archive(const std::string& app, const json& rel, const std::string& platform) {
  const auto files = release_files(rel);
  return find_archive(files, app, rel["version"].get<std::string>(), platform) != files.end();
}

// This computer in the words a person has for it, as the refusals say it: "macOS on Apple silicon", not `darwin-arm64`, the
// name of an archive (#624). A system it has no words for is said as it is.
std::string platform_words(const std::string& platform) {
  static const std::map<std::string, std::string> names = {{"darwin-arm64", "macOS on Apple silicon"}, {"darwin-x86_64", "macOS on Intel"}, {"linux-x86_64", "Linux on x86-64"}, {"linux-arm64", "Linux on ARM"}, {"linux-aarch64", "Linux on ARM"}, {"windows-x86_64", "Windows on x86-64"}};
  const auto it = names.find(platform);
  return it == names.end() ? platform : it->second;
}
std::string platform_words() { return platform_words(host_platform()); }

// The releases among `list` that have an archive of `app` for this machine, which `app install` and `app update` choose from:
// the newest release with a build, not a newer one with none (#624). Every release when none has one, so what is said is
// that there is no build for this computer, not that there is no release.
std::vector<json> with_build(const std::string& app, const std::vector<json>& list) {
  std::vector<json> out;
  for (const auto& r : list)
    if (has_archive(app, r, host_platform())) out.push_back(r);
  return out.empty() ? list : out;
}

// The release of this registry app that `app install` would take on the user's channel, by the release list already kept
// (no request to GitHub): null when the channel has none; nullopt when no list is kept, or the app installs from its
// package in an index, not from a release.
std::optional<json> kept_newest(const toml::table& e) {
  const std::string app = e["name"].value_or(std::string()), repo = e["repo"].value_or(std::string());
  if (repo.empty() || (index_app(app) && channel() == "release")) return std::nullopt;
  const auto kept = kept_releases(repo);
  if (!kept) return std::nullopt;
  const auto list = with_build(app, *kept);
  return release_of(list, channels::newest(channel(), as_releases(list)));
}

// Whether that release has no archive for this machine: false when it isn't known, or there is none (today's words then).
bool no_build_here(const toml::table& e) {
  const auto rel = kept_newest(e);
  return rel && !rel->is_null() && !has_archive(e["name"].value_or(std::string()), *rel, host_platform());
}
// Whether `app install` can put it here, as far as is known: yes when no list is kept.
bool app_on_offer(const toml::table& e) {
  const auto rel = kept_newest(e);
  return !rel || (!rel->is_null() && has_archive(e["name"].value_or(std::string()), *rel, host_platform()));
}

// An app that isn't installed, said as app open and app update say it: with the install to run, unless the newest release
// has nothing for this machine, and then that (#637).
[[noreturn]] void app_missing(const std::string& app) {
  bool no_build = false;
  try {
    no_build = no_build_here(registry_entry(app));
  } catch (const std::exception&) {
  }
  if (no_build) throw say("paperboat.msg.app-no-build", {{"app", app}, {"platform", platform_words()}}, 2);
  throw say("paperboat.msg.app-not-installed", {{"app", app}}, 2);
}

// A session: an app server, held in paperboatd's list while it runs (docs/control.md, "What runs"). One paperboat
// started has a record in <runtime dir>/sessions too, for a server that doesn't hold its entry.
fs::path sessions_dir() { return paths::runtime_dir() / "sessions"; }

fs::path control_socket_here() { return g_command ? g_command->socket() : paths::control_socket(); }

// What a running paperboatd answers to a request that only reads or says something; none is started for it. Null when
// none runs, or an older one doesn't know `op`.
json ask_daemon(const std::string& op, const json& args = json::object()) {
  try {
    ControlClient c(control_socket_here(), false);
    c.timeout(2000);
    return c.call(op, args);
  } catch (const std::exception&) {
    return nullptr;
  }
}

// The sessions still running; the record of one that ended is dropped (its log stays).
std::vector<json> sessions() {
  std::vector<json> out;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(sessions_dir(), ec)) {
    if (f.path().extension() != ".json") continue;
    json s;
    try {
      s = json::parse(std::ifstream(f.path()));
    } catch (const std::exception&) {
      continue;
    }
    if (ProcessRunner::is_alive(s["pid"].get<int>())) out.push_back(std::move(s));
    else fs::remove(f.path(), ec);
  }
  if (json held = ask_daemon("session.list"); held.is_array())
    for (json& h : held) {
      if (!h.is_object() || !h.contains("id") || !h.contains("app")) continue;
      for (const auto& [key, unsaid] : {std::pair<const char*, json>{"project", ""}, {"example", ""}, {"port", 0}, {"url", ""}, {"log", ""}, {"tag", ""}, {"started", std::time(nullptr)}})
        h.emplace(key, unsaid);
      const auto it = std::ranges::find_if(out, [&](const json& s) { return s["id"] == h["id"]; });
      if (it == out.end()) out.push_back(std::move(h));
      else if (it->value("tag", "") != h.value("tag", "")) *it = std::move(h);  // a record an earlier server on that port left
      else
        for (const char* key : {"windows", "for_window", "ending"})  // its pid stays the record's: the group's leader
          if (h.contains(key)) (*it)[key] = h[key];
    }
  std::ranges::sort(out, {}, [](const json& s) { return s["id"].get<std::string>(); });
  return out;
}

// The stations running or starting now, each with the session it is in: "" for one a person started by hand. An entry
// carries its session's tag, and the process of one is what it says it was said for, else who holds it.
std::vector<json> stations() {
  std::vector<json> out;
  const json held = ask_daemon("station.list");
  if (!held.is_array()) return out;
  const auto ss = sessions();
  for (const auto& h : held) {
    if (!h.is_object() || h.value("state", "") == "failed") continue;
    const int port = h.value("port", 0), pid = h.value("pid", 0);
    const bool running = h.value("state", "") == "running";
    const std::string tag = h.value("tag", ""), package = h.value("package", ""), dir = h.value("dir", "");
    const std::string folder = !package.empty() ? package : !dir.empty() ? dir
                                                                         : h.value("cwd", "");
    const auto in = std::ranges::find_if(ss, [&](const json& s) { return !tag.empty() && s.value("tag", "") == tag; });
    out.push_back({{"id", "station-" + std::to_string(port)},
                   {"name", h.value("name", "")},
                   {"port", port},
                   {"state", h.value("state", "")},
                   {"folder", folder},
                   {"session", in == ss.end() ? "" : (*in)["id"].get<std::string>()},
                   {"started", h.value("started_at_ms", int64_t{0}) / 1000},
                   {"pid", h.value(running ? "for_pid" : "start_pid", pid)},
                   {"tag", tag},
                   {"own", h.value("own", false)}});
  }
  std::ranges::sort(out, {}, [](const json& s) { return s["port"].get<int>(); });
  return out;
}

// By its id, or by its key: an id is an app and a port, which the next session takes, so who means to end the one it saw
// (the Launcher, when its window closes) names its key, which no other has and a restart keeps.
json find_session(const std::string& id) {
  for (auto& s : sessions())
    if (s["id"] == id || s.value("key", "") == id) return s;
  throw say("paperboat.msg.no-session", {{"session", id}}, 2);
}

sockaddr_in loopback(int port) {
  sockaddr_in sa{};
  sa.sin_family = AF_INET;
  sa.sin_port = htons(static_cast<uint16_t>(port));
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return sa;
}

bool listening(int port) {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  const sockaddr_in sa = loopback(port);
  const bool ok = ::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) == 0;
  ::close(fd);
  return ok;
}

bool port_free(int port) {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  const int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  const sockaddr_in sa = loopback(port);
  const bool ok = ::bind(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) == 0;
  ::close(fd);
  return ok;
}

// Every app has a home port in the registry (30471 up; 30470 is Paperboat's); further folders of any
// app share the overflow range.
constexpr int kOverflowFirst = 30500, kOverflowLast = 30599;

// What a session's server is started with, PAPERBOAT_SESSION=<its tag>, and so all it starts: stop_session ends each
// process started with it, as well as the server's process group, which one in a session of its own (setsid) has left
// (Simplicial's scratchpad and stations: QA of 0.5.0, S1). The tag is new for each start, never an earlier one's.
constexpr const char* kSessionVar = "PAPERBOAT_SESSION";
std::string session_tag(const std::string& id) {
  std::random_device rd;
  std::ostringstream tag;
  tag << id << '-' << std::hex << rd() << rd();
  return tag.str();
}

// What a session's server marks what it starts with, besides its tag (paperboat::session).
constexpr const char* kOwnedVar = "PAPERBOAT_OWNED";

// A Launcher or a browser the CLI starts for a session's server outlives that session: never started with its tag.
// (A paperboatd drops it itself: an app may start it without the CLI.)
void not_the_sessions() {
  ::unsetenv(kSessionVar);
  ::unsetenv(kOwnedVar);
}

// The first program of an app's `needs` that isn't here, or is older than it needs: its words after "{app} needs …"
// ({why}, {install}), for app-needs-tool and app-installed-needs-tool; none when everything it needs is here.
struct ToolMissing {
  std::string tool, why, install;
};
std::optional<ToolMissing> tool_missing(const toml::table& e) {
  const auto* n = e["needs"].as_array();
  if (!n) return std::nullopt;
  for (const auto& x : *n) {
    const HostTool* t = host_tool(x.value_or(std::string()));
    if (!t) continue;  // app check refuses it; an entry of a newer Paperboat's asks for nothing here
    const std::string name(t->name), min(t->min);
    std::string why;
    if (const std::string exe = which(name); exe.empty()) {
      why = name + " isn't on PATH";
    } else {
      const auto r = ProcessRunner::run_sync({exe, "--version"}, {}, {}, std::chrono::seconds(10));
      std::string have = r.stdout_text;
      have.erase(0, have.find_first_of("0123456789"));
      have = have.substr(0, have.find_first_not_of("0123456789."));
      if (r.ok() && !have.empty() && compare_versions(have, min) >= 0) continue;
      why = name + " here is " + (have.empty() ? "a version it can't tell" : have);
    }
    // how to install it on this system: its package manager's command, else the download page
    std::string install;
#ifdef __APPLE__
    if (!which("brew").empty()) install = "brew install " + std::string(t->brew);
#else
    if (!which("dnf").empty()) install = "sudo dnf install " + std::string(t->dnf);
    else if (!which("apt-get").empty()) install = "sudo apt install " + std::string(t->apt) + " (if apt's is older than " + min + ": " + std::string(t->url) + ")";
#endif
    if (install.empty()) install = "install it from " + std::string(t->url);
    return ToolMissing{std::string(t->label) + " " + min + " or newer", why, install};
  }
  return std::nullopt;
}

// Start <app>'s server on a folder: `<launch> <folder> --port <port>`, detached, its output in a log.
// Its home port (or the one asked for, waited on for up to 5 s), else the first free one in the overflow range;
// ready once it listens. `example`: the folder is that example (its id), told to the server as
// PAPERBOAT_EXAMPLE=<id> (pb#85) and kept in the record; any other session has no PAPERBOAT_EXAMPLE.
std::set<std::string> kinds_used(const toml::table& e, const std::string& app);

// `key`: the name of the session a restart is of (find_session), else a new one of its own.
json start_session(const std::string& app, const fs::path& project, int port = 0, const std::string& example = "",
                   bool for_window = false, const std::string& key = "") {
  const toml::table e = registry_entry(app);
  const int home = port ? port : e["port"].value_or(0);
  if (home <= 0) throw say("paperboat.msg.app-no-port", {{"app", app}});
  if (const auto m = tool_missing(e)) throw say("paperboat.msg.app-needs-tool", {{"app", app}, {"tool", m->tool}, {"why", m->why}, {"install", m->install}});
  std::vector<int> taken;
  for (const auto& s : sessions()) taken.push_back(s["port"].get<int>());
  auto free = [&](int p) { return std::ranges::find(taken, p) == taken.end() && port_free(p); };
  int p = home;
  // the port asked for (a restart's own): the old server may still be letting go of it (macOS: a moment after exit)
  for (int i = 0; port && i < 50 && !free(p); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  if (!free(p))
    for (p = kOverflowFirst; !free(p);)
      if (++p > kOverflowLast)
        throw say("paperboat.msg.no-free-port", {{"port", std::to_string(home)}, {"first", std::to_string(kOverflowFirst)}, {"last", std::to_string(kOverflowLast)}});
  const std::string id = app + "-" + std::to_string(p);
  const fs::path log = sessions_dir() / (id + ".log");
  std::error_code ec;
  fs::create_directories(sessions_dir());
  fs::remove(log, ec);
  const fs::path exe = app_dir(app) / e["launch"].value_or(std::string());
  std::vector<std::string> argv{exe.string(), "--port", std::to_string(p)};
  if (!project.empty()) argv.insert(argv.begin() + 1, project.string());  // none: the app's Start page
  const char* h = std::getenv("HOME");
  ::unsetenv("PAPERBOAT_EXAMPLE");  // ours, if paperboat was run by an example's server: never handed on
  ::unsetenv("PAPERBOAT_ACTIVE_HUB");  // the Launcher's hub for this one command: the server outlives a move or another choice (#752)
  const std::string tag = session_tag(id);
  ::unsetenv(kOwnedVar);  // the server marks what it starts itself
  // for_window: it ends when its last window has closed; else a person started it, and it stays
  std::vector<std::pair<std::string, std::string>> env{{kSessionVar, tag}, {"PAPERBOAT_SESSION_WINDOW", for_window ? "1" : ""}};
  if (!example.empty()) env.emplace_back("PAPERBOAT_EXAMPLE", example);
  // the package changes it starts are "from" it in the bell, and it acts on the changes to the kinds it uses (pb#258)
  env.emplace_back("PAPERBOAT_FROM", app);
  env.emplace_back("PAPERBOAT_APP_DIR", app_dir(app).string());  // its folder: paperboat-station reads its engine's schema there
  std::string uses;
  for (const auto& k : kinds_used(e, app)) uses += (uses.empty() ? "" : ",") + k;
  env.emplace_back("PAPERBOAT_USES", uses);
  // the CLI that started it, never another one on PATH (a checkout's build, a test or a sandbox beside an installed
  // paperboat: that one starts its own paperboatd, QA of 0.7.0, P3): the app's server runs `paperboat` as PAPERBOAT_BIN,
  // else as found on its PATH, whose first folder is this one's
  const fs::path here = paths::exe_dir();
  env.emplace_back("PAPERBOAT_BIN", (here / "paperboat").string());
  const std::string path_now = std::getenv("PATH") ? std::getenv("PATH") : "";
  if (!(path_now == here.string() || path_now.starts_with(here.string() + ":"))) env.emplace_back("PATH", here.string() + (path_now.empty() ? "" : ":" + path_now));
  const int pid = ProcessRunner::run_detached(argv, project.empty() ? fs::path(h ? h : "/") : project, env, log);
  if (pid < 0) throw say("paperboat.msg.could-not-start", {{"program", exe.string()}});
  for (int i = 0; i < 300 && !listening(p); ++i) {
    int st = 0;
    if (::waitpid(pid, &st, WNOHANG) == pid) throw say("paperboat.msg.app-ended-starting", {{"app", app}, {"log", last_lines(log, 20)}});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (!listening(p)) {
    ProcessRunner::kill_pgid(pid);
    throw say("paperboat.msg.app-not-listening", {{"app", app}, {"port", std::to_string(p)}, {"log", last_lines(log, 20)}});
  }
  const json s = {{"id", id}, {"app", app}, {"project", project.string()}, {"example", example}, {"port", p}, {"pid", pid}, {"url", "http://127.0.0.1:" + std::to_string(p) + "/"}, {"log", log.string()}, {"started", std::time(nullptr)}, {"tag", tag}, {"key", key.empty() ? tag : key}, {"for_window", for_window}};
  std::ofstream(sessions_dir() / (id + ".json")) << s.dump(2);
  return s;
}

// One look-up-and-start of an app at a time (pb#110): two `app open`s at once (a double click on Open) both took its
// free port, and the one whose server couldn't bind wrote the record, hiding the other's server. Held until scope end:
// a slow start holds every open of that app (any folder) for up to its 30 s to listen.
// One holder at a time, across processes: an flock on `lock`, held until scope end.
// `op` LOCK_SH: one of many readers, while no one holds it LOCK_EX.
struct FileLock {
  int fd;
  explicit FileLock(const fs::path& lock, int op = LOCK_EX) {
    std::error_code ec;
    fs::create_directories(lock.parent_path(), ec);
    fd = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0 || ::flock(fd, op) != 0) {   // unlocked, two writers would lose each other's work
      const std::string why = std::strerror(errno);
      if (fd >= 0) ::close(fd);
      throw say("paperboat.msg.cant-lock", {{"file", lock.string()}, {"error", why}});
    }
  }
  ~FileLock() {
    if (fd >= 0) ::close(fd);
  }
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;
};
// An update holds <name>.lock for its whole life, from its journal's first step until the journal goes (pb#342): an flock,
// which goes when its process dies, so a journal whose lock can be taken is one cut short, and one whose lock is held is
// an update still running, which another package command leaves be. Never unlinked: a healer holding the old file's
// lock would take a new update's journal for its own.
// A hub's settings file: <hub>/.paperboat/hub.toml
fs::path hub_toml_path(const fs::path& root) { return paperboat::hub::config_path(root); }
// What is said of a hub whose hub.toml can't be read: the file, and why.
Failure hub_unreadable(const fs::path& root, const std::string& why) {
  return say("paperboat.msg.hub-unreadable", {{"file", hub_toml_path(root).string()}, {"error", why}}, 2);
}

// A hub (paperboat#259, P7.2): a folder with .paperboat/hub.toml, its id and name.
struct HubInfo {
  fs::path root;
  std::string id, name;
};
std::optional<HubInfo> active_hub(const Args& a);

fs::path packages_root() { return paths::home() / "packages"; }

bool valid_hub_id_chars(const std::string& id) {
  return !id.empty() && id.size() <= 64 &&
         std::ranges::all_of(id, [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-'; });
}

fs::path update_lock(const std::string& name) { return packages_root() / "updating" / (name + ".lock"); }
// The lock if no one holds it (fd >= 0), else nothing (fd < 0): an update is running.
struct TryLock {
  int fd = -1;
  explicit TryLock(const fs::path& lock) {
    std::error_code ec;
    fs::create_directories(lock.parent_path(), ec);
    fd = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) != 0) ::close(fd), fd = -1;
  }
  ~TryLock() {
    if (fd >= 0) ::close(fd);
  }
  TryLock(const TryLock&) = delete;
  TryLock& operator=(const TryLock&) = delete;
};
// An update, and a pin move, hold the package's update lock for their life, beside their journal (pb#342): a heal takes
// a journal whose lock it can take for one cut short, and leaves one still running be. Within one process it is taken
// once (an update removes and installs the package itself; a heal installs it back): held names are counted. `must`
// false only tries. What keeps two commands from changing packages at once is the write lock below.
std::map<std::string, int>& package_locks() {
  static std::map<std::string, int> held;
  return held;
}
Failure command_running();
struct PackageLock {
  std::string name;
  int fd = -1;
  bool held = false;
  explicit PackageLock(const std::string& n, bool must = true) : name(n) {
    auto& locks = package_locks();
    if (const auto it = locks.find(n); it != locks.end()) {
      ++it->second, held = true;
      return;
    }
    TryLock t(update_lock(n));
    if (t.fd < 0) {
      if (must) throw command_running();
      return;
    }
    std::swap(fd, t.fd);
    locks[n] = 1, held = true;
  }
  ~PackageLock() {
    if (!held) return;
    auto& locks = package_locks();
    if (--locks[name] == 0) locks.erase(name);
    if (fd >= 0) ::close(fd);  // only the first taker has it, and it is the last to go
  }
  PackageLock(const PackageLock&) = delete;
  PackageLock& operator=(const PackageLock&) = delete;
};

// The packages write lock (QA's NEW-3, before 0.3.0): every command that changes packages or add-ons (anything that writes
// installed.toml or runs a heal) holds <home>/packages/write.lock for its whole life; one that only reads takes none.
// Per-package locks kept leaking through windows (an update's installing step has neither the package nor its add-ons
// recorded, so an add-on add found nothing to wait for), so the whole class is closed: one writer at a time. Another
// process's changing command is refused (exit 2) in the holder's own words, which it writes in the file while it holds
// it ("paperboat package update qa-crayons is running; …"), and clears as it lets go. An flock: it goes when its process
// dies, so a file no one holds blocks nothing. Within one process it is taken once (doctor --fix adds add-ons; an
// update installs): holders are counted. `must` false only tries: a read that heals on the way leaves it be.
fs::path write_lock_file() { return packages_root() / "write.lock"; }
int& writes_held() {
  static int n = 0;
  return n;
}
// The refusal while another command changes packages, in that command's own words: whoever holds a package's update lock
// holds the write lock as well.
Failure command_running() {
  std::string who;  // empty for the moment between its taking and its writing
  if (writes_held() == 0) {  // else the words there are this command's own
    std::ifstream in(write_lock_file());
    std::getline(in, who);
  }
  return say("paperboat.msg.command-running", {{"who", who.empty() ? "another package command" : who}}, 2);
}
// What a command is, as its holder says it: `paperboat` and the words as typed (--json aside).
std::string command_words(const Args& a) {
  std::string w = "paperboat";
  for (const auto& x : a.raw)
    if (x != "--json") w += " " + x;
  return w.size() > 300 ? w.substr(0, 299) + "…" : w;
}
struct WriteLock {
  int fd = -1;
  bool held = false;
  WriteLock(const std::string& what, bool must) {
    if (writes_held() > 0) {
      ++writes_held(), held = true;
      return;
    }
    TryLock t(write_lock_file());
    if (t.fd < 0) {
      if (!must) return;
      throw command_running();
    }
    if (::ftruncate(t.fd, 0) == 0) {
      const std::string line = what + "\n";
      [[maybe_unused]] const auto n = ::write(t.fd, line.data(), line.size());
    }
    std::swap(fd, t.fd);
    writes_held() = 1, held = true;
  }
  ~WriteLock() {
    if (!held || --writes_held() > 0) return;
    if (fd < 0) return;
    if (::ftruncate(fd, 0) != 0) {}  // its words go with it; a file left with them blocks nothing once closed
    ::close(fd);
  }
  WriteLock(const WriteLock&) = delete;
  WriteLock& operator=(const WriteLock&) = delete;
};

struct AppLock : FileLock {
  explicit AppLock(const std::string& app) : FileLock(sessions_dir() / (app + ".lock")) {}
};

// How long a session's processes have after SIGTERM, while they live: one still writing a file gets to finish it (27 MB
// on a busy computer took over 3 s), and after 3 s the command says what it waits for. One that ends at once costs
// nothing.
constexpr int kStopGraceMs = 15000;
constexpr std::chrono::seconds kStopSaidAfter{3};
std::string app_label(const std::string& app);

// A session's whole process group and every process started with its tag, then its record. A record from before
// tags has only its group.
void stop_session(const json& s) {
  auto ended = std::async(std::launch::async, [&s] {
    // one a shell script or a person started may share its group with what isn't the session's
    if (const int pid = s["pid"].get<int>(); pid > 1 && ::getpgid(pid) == pid) ProcessRunner::kill_pgid(pid, SIGTERM, kStopGraceMs);
    else if (pid > 1 && pid != ::getpid()) ProcessRunner::kill_pid(pid, SIGTERM, kStopGraceMs);
    if (const std::string tag = s.value("tag", ""); !tag.empty())
      ProcessRunner::kill_started_with(std::string(kSessionVar) + "=" + tag, SIGTERM, kStopGraceMs);
  });
  if (ended.wait_for(kStopSaidAfter) != std::future_status::ready)
    std::cerr << "paperboat: waiting for " << app_label(s["app"].get<std::string>()) << " to finish writing\n";
  ended.get();
  std::error_code ec;
  fs::remove(sessions_dir() / (s["id"].get<std::string>() + ".json"), ec);
}

// One station's process (its group when it leads one). Its session goes on; what a station started by hand started
// goes with it.
void stop_station(const json& s) {
  if (const int pid = s["pid"].get<int>(); pid > 1 && pid != ::getpid()) {
    if (::getpgid(pid) == pid) ProcessRunner::kill_pgid(pid, SIGTERM, kStopGraceMs);
    else ProcessRunner::kill_pid(pid, SIGTERM, kStopGraceMs);
  }
  if (const std::string tag = s.value("tag", ""); !tag.empty() && s.value("own", false))
    ProcessRunner::kill_started_with(std::string(kSessionVar) + "=" + tag, SIGTERM, kStopGraceMs);
}

std::vector<json> sessions_of(const std::string& app) {
  std::vector<json> out;
  for (auto& s : sessions())
    if (s["app"] == app) out.push_back(s);
  return out;
}

// The Launcher's `run` (a station, a flow) is a session while it runs: listed, and ended by `session stop` and
// `daemon stop`. This process stays beside the app's and writes the run's output to the session's log, and to its own
// pipes while the Launcher reads them, so a Launcher that closes leaves it running.
int run_as_session(const Command& c, const std::vector<std::string>& raw) {
  std::string run;  // the words after `run`, by which the Launcher finds the session again
  for (std::size_t i = 1; i < raw.size(); ++i)
    if (raw[i] != "--json") run += (run.empty() ? "" : " ") + raw[i];
  const std::string id = c.app + "-run-" + std::to_string(::getpid()), tag = session_tag(id);
  const fs::path log = sessions_dir() / (id + ".log"), record = sessions_dir() / (id + ".json");
  fs::create_directories(sessions_dir());
  std::ofstream out(log);
  ::setpgid(0, 0);            // stop_session ends a session by its process group
  ::signal(SIGPIPE, SIG_IGN);  // nobody reads once the Launcher has closed
  const char* hub = std::getenv("PAPERBOAT_ACTIVE_HUB");  // a hub in use lists the sessions of its folders
  json session = {{"id", id}, {"app", c.app}, {"run", run}, {"project", hub ? hub : ""}, {"port", 0}, {"url", ""}, {"log", log.string()}, {"started", std::time(nullptr)}};
  json recorded = session;
  recorded["pid"] = ::getpid();
  recorded["tag"] = tag;
  std::ofstream(record) << recorded.dump(2);
  // held while this process lives: killed, paperboatd ends what the run started
  ::setenv(kSessionVar, tag.c_str(), 1);
  const fs::path socket = control_socket_here();
  paperboat::session::Holder holder({socket, [socket] {
                                       try {
                                         const ControlClient start(socket, true);
                                       } catch (const std::exception&) {
                                       }
                                     }});
  session["for_window"] = false;  // it ends when its run does
  holder.session(session);
  std::vector<std::string> argv{c.exec.string()};
  argv.insert(argv.end(), raw.begin(), raw.end());
  const auto say_line = [&](std::string_view stream, std::string_view line) {
    out << line << std::endl;
    (stream == "stderr" ? std::cerr : std::cout) << line << std::endl;
  };
  const int code = ProcessRunner::run_stream(argv, {}, {{kSessionVar, tag}, {"PAPERBOAT_APP_DIR", app_dir(c.app).string()}},
                                             say_line, {}, true);
  const bool stopped = code == 128 + SIGTERM || code == 128 + SIGINT;
  // what it started in a group of its own (a station's process) didn't get the signal
  if (stopped) ProcessRunner::kill_started_with(std::string(kSessionVar) + "=" + tag, SIGTERM, kStopGraceMs);
  std::error_code ec;
  fs::remove(record, ec);
  return stopped ? 0 : code;
}

// The Launcher that opens an app's page in a Paperboat window (plans/2026-11-26_11-05_one_file_workflow.md):
// $PAPERBOAT_LAUNCHER (a program; "browser" for none), paperboat-launcher on PATH, the dmg's app in /Applications or
// ~/Applications on a Mac, or the dev checkout's apps/launcher beside build/ with its Electron. Empty: the browser.
std::vector<std::string> launcher() {
  if (const char* v = std::getenv("PAPERBOAT_LAUNCHER"); v && *v)
    return std::string(v) == "browser" ? std::vector<std::string>{} : std::vector<std::string>{v};
  if (const auto w = which("paperboat-launcher"); !w.empty()) return {w};
#ifdef __APPLE__
  std::vector<fs::path> apps = {"/Applications"};
  if (const char* home = std::getenv("HOME"); home && *home) apps.push_back(fs::path(home) / "Applications");
  for (const auto& dir : apps)
    if (const fs::path exe = dir / "paperboat-launcher.app" / "Contents" / "MacOS" / "paperboat-launcher"; ::access(exe.c_str(), X_OK) == 0)
      return {exe.string()};
#endif
  const fs::path repo = paths::exe_dir().parent_path(), electron = repo / "node_modules" / ".bin" / "electron";
  if (fs::exists(repo / "apps" / "launcher" / "dist" / "main.cjs") && fs::exists(electron)) return {electron.string(), (repo / "apps" / "launcher").string()};
  return {};
}

// Where a running Launcher listens (apps/launcher/electron/main.ts): its userData, which is <home>/launcher when
// PAPERBOAT_HOME is set (a second home is a second Launcher), else the platform's.
fs::path launcher_socket() {
  if (const char* s = std::getenv("PAPERBOAT_LAUNCHER_SOCKET"); s && *s) return s;
  if (const char* h = std::getenv("PAPERBOAT_HOME"); h && *h) return fs::path(h) / "launcher" / "launcher.sock";
  const char* home = std::getenv("HOME");
  if (!home || !*home) return {};
#ifdef __APPLE__
  return fs::path(home) / "Library" / "Application Support" / "Paperboat Launcher" / "launcher.sock";
#else
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  return (xdg && *xdg ? fs::path(xdg) : fs::path(home) / ".config") / "Paperboat Launcher" / "launcher.sock";
#endif
}

// A socket of this user's own, never a link or another's one left where a Launcher's is looked for (pb#103).
bool own_socket(const fs::path& p) {
  struct stat st{};
  return ::lstat(p.c_str(), &st) == 0 && S_ISSOCK(st.st_mode) && st.st_uid == ::getuid();
}

// An app's page: a Paperboat window when the Launcher is here, else the browser, said on stderr. A running Launcher is
// asked on its socket, with no second Chromium to start (one with no usable sandbox dies before it hands --open
// over). Else the Launcher runs with --open and starts; one that dies at once (that sandbox): the browser.
void open_url(const std::string& url, const std::string& title = "") {
  not_the_sessions();
  const char* forced = std::getenv("PAPERBOAT_LAUNCHER");
  const bool browser = forced && std::string(forced) == "browser";
  if (const fs::path sock = launcher_socket(); !browser && own_socket(sock)) try {
      ControlClient c(sock, false);
      c.timeout(5000);  // a Launcher behind a modal dialog: as one gone
      c.call("open", {{"url", url}, {"title", title}});
      return;
    } catch (const std::exception&) {}  // that Launcher is gone: start one
  std::string why = "no Launcher here";
  if (auto cmd = launcher(); !cmd.empty()) {
    cmd.insert(cmd.end(), {"--open", url});
    if (!title.empty()) cmd.insert(cmd.end(), {"--title", title});
    const int pid = ProcessRunner::run_detached(cmd);
    // a second start hands over and exits 0; a first start keeps running. Watched for 2 s
    int st = 0;
    bool exited = false;
    for (int i = 0; i < 20 && pid > 0 && !(exited = ::waitpid(pid, &st, WNOHANG) == pid); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (pid > 0 && (!exited || (WIFEXITED(st) && WEXITSTATUS(st) == 0))) return;
    why = "the Launcher (" + cmd[0] + ") could not start";
  }
  std::cerr << "paperboat: " << why << ", so " << url << " opens in the browser"
            << (why == "no Launcher here" ? " (install paperboat-launcher for a Paperboat window)" : "") << "\n";
#ifdef __APPLE__
  ProcessRunner::run_detached({"open", url});
#else
  ProcessRunner::run_detached({"xdg-open", url});
#endif
}

// `launcher [--page <page>] [--runtime <name>]`: the Launcher started, or the running one focused, on that page
// (pb#69: an app's Manage runtimes… runs `launcher --page runtimes --runtime julia`). No Launcher: a failure.
int paperboat_launcher(Args& a) {
  auto cmd = launcher();
  if (cmd.empty()) throw say("paperboat.msg.no-launcher", {}, 2);
  // Packages took Toolkits' place (pb#258); an app's old `--page toolkits` still goes, and the Launcher opens Packages.
  // Hub is no longer a sidebar page: `--hubs` opens the Launcher with the Hub Manager visible.
  // `--update`: where an app's offer sends a person when Paperboat has to be updated first.
  static const std::vector<std::string> pages = {"apps", "stations", "packages", "toolkits", "runtimes", "console"};
  if (a.has("--page") && std::ranges::find(pages, a.get("--page")) == pages.end())
    throw say("paperboat.msg.no-page", {{"page", a.get("--page")}}, 2);
  for (const std::string k : {"--page", "--runtime"})
    if (a.has(k)) cmd.insert(cmd.end(), {k, a.get(k)});
  if (a.has("--hubs")) cmd.emplace_back("--hubs");
  if (a.has("--update")) cmd.emplace_back("--update");
  not_the_sessions();
  ProcessRunner::run_detached(cmd);
  if (a.json_out) {
    json out = {{"page", a.get("--page", "apps")}, {"runtime", a.get("--runtime")}};
    if (a.has("--hubs")) out["hubs"] = true;
    if (a.has("--update")) out["update"] = true;
    return print_json(out), 0;
  }
  return 0;
}

// What this machine is as a runtime's `native.cannot` says it: macos, linux or windows (host_platform's os, so a test can name one).
std::string cannot_system() {
  const std::string os = host_platform().substr(0, host_platform().find('-'));
  return os == "darwin" ? "macos" : os;
}

// Where the daemon runs a runtime's sessions, of runtimes.list: the first backend of its order that can (podman's
// stopped machine is started for it; natively only with its program on PATH), "" when none can.
std::string where_it_runs(const json& listed, const json& rt) {
  std::vector<std::string> order;
  for (const auto& b : listed.value("order", json::array())) order.push_back(b.get<std::string>());
  if (order.empty())
    for (const auto& [b, s] : rt["backends"].items()) order.push_back(b);
  for (const auto& b : order) {
    if (!rt["backends"].contains(b)) continue;
    const json& s = rt["backends"][b];
    if (!s.value("usable", false) || (b == "native" && !s.value("ready", false))) continue;  // natively: its tool isn't on PATH
    return b;
  }
  return "";
}

// Why an app's runtimes can't run on this machine, one line each: a session or station runtime whose manifest says
// its program can't be had here (`native.cannot`, omc on a Mac), and that no backend of the daemon's can run now (#635).
// A Mac's podman runs its sessions since paperboat#1, and an omc on PATH runs natively: then nothing is said. A podman
// with no machine yet, or one that didn't start, is said as paperboatd says it. With no daemon to ask, the manifest's
// word is said.
std::vector<std::pair<std::string, std::string>> runtimes_that_cannot(Args& a, const toml::table& e) {
  std::vector<std::pair<std::string, std::string>> cannot;  // id, why
  const Catalog catalog = default_catalog();
  if (const auto* rts = e["runtimes"].as_array())
    for (const auto& r : *rts)
      if (const Manifest* m = catalog.resolve(r.value_or(std::string())); m && (m->has_mode("session") || m->has_mode("station")))
        if (const auto it = m->native_cannot.find(cannot_system()); it != m->native_cannot.end()) cannot.emplace_back(m->id(), it->second);
  if (cannot.empty()) return {};
  json listed = json::object();  // none to ask: the manifest's word
  try {
    listed = daemon(a).call("runtimes.list");
  } catch (const std::exception&) {
  }
  const json rts = listed.value("runtimes", json::array());
  std::erase_if(cannot, [&](const auto& c) {
    const auto rt = std::ranges::find_if(rts, [&](const json& r) { return r.value("id", "") == c.first; });
    return rt != rts.end() && !where_it_runs(listed, *rt).empty();
  });
  // podman in the daemon's order is here, but its machine isn't made yet or didn't start: that, with what to run, not
  // "install podman"
  for (const auto& name : listed.value("order", json::array()))
    for (const auto& b : listed.value("backends", json::array()))
      if (b.value("name", "") == name.get<std::string>() && b.value("installed", false) && !b.value("available", false) && b.value("vm", "") == "podman machine" &&
          !b.value("reason", "").empty()) {
        for (auto& c : cannot) c.second = b["reason"].get<std::string>();
        return cannot;
      }
  return cannot;
}

// Said when such an app is installed or opened (stderr, so --json stays one document).
void say_cannot_run(const toml::table& e, const std::vector<std::pair<std::string, std::string>>& cannot) {
  for (const auto& [id, why] : cannot)
    std::cerr << "paperboat: " << e["label"].value_or(e["name"].value_or(std::string("the app"))) << " opens here, but can't check or simulate yet, as " << why << "\n";
}

// The runtimes an app uses, pulled now so its first cell doesn't wait; they would be pulled when needed anyway.
// One the catalog doesn't offer (none by that name, or enabled = false) is skipped, said so.
void pull_runtimes(Args& a, const toml::table& e, const std::vector<std::pair<std::string, std::string>>& cannot) {
  const Catalog catalog = default_catalog();
  if (const auto* rts = e["runtimes"].as_array())
    for (const auto& r : *rts) {
      const std::string rt = r.value_or(std::string());
      if (!catalog.resolve(rt)) {
        std::cerr << "paperboat: " << rt << " skipped: this Paperboat doesn't offer it\n";
        continue;
      }
      // one that can't run here is said once, by say_cannot_run; a Mac's podman pulls omc's image as Linux's does
      if (std::ranges::any_of(cannot, [&](const auto& c) { return c.first == catalog.resolve(rt)->id(); })) continue;
      try {
        if (!a.json_out) std::cerr << "pulling " << rt << "…\n";
        ControlClient& c = daemon(a);
        c.on_event = [key = "pull " + rt](const json& ev) {  // podman's lines, not printed: one changing line in the Console
          if (ev.value("event", std::string()) == "pull.progress") console::progress(key, ev.value("line", std::string()));
          return true;
        };
        c.call("pull", {{"runtime", rt}});
        c.on_event = {};
      } catch (const std::exception& ex) {
        std::cerr << "paperboat: " << rt << " not pulled (" << ex.what() << "); it is pulled when first used\n";
      }
    }
}

std::vector<update::Asset> release_files(const json& rel) {
  std::vector<update::Asset> files;
  for (const auto& f : rel["files"]) files.push_back({f["name"], f["url"], f["digest"], f["size"].get<std::int64_t>()});
  return files;
}
std::vector<std::string> release_curl(std::initializer_list<std::string> args);
std::string megabytes(std::int64_t n);

// The size the server's last answer gives (curl -D keeps every answer, a redirect's first); 0: none, or none yet.
std::int64_t answered_size(const fs::path& headers) {
  std::ifstream in(headers);
  std::int64_t size = 0;
  bool there = false;  // the answer that is the file
  for (std::string line; std::getline(in, line);) {
    constexpr std::string_view kLength = "content-length:";
    if (line.starts_with("HTTP/")) there = line.find(" 200") != std::string::npos, size = 0;
    else if (there && line.size() > kLength.size() &&
             std::ranges::equal(std::string_view(line).substr(0, kLength.size()), kLength, {}, [](unsigned char c) { return std::tolower(c); }))
      size = std::atoll(line.c_str() + kLength.size());
  }
  return size;
}

// While a file comes, its line in the Console says how far it is, as `paperboat update` does: "downloading <name>: 12.0 of
// 40.0 MB". The size is the release's, else the server's (in `headers`); where neither says, nothing is added.
class HowFar {
 public:
  HowFar(const std::string& name, const fs::path& file, std::int64_t size, const fs::path& headers = {})
      : thread_([this, name, file, size, headers] {
          std::unique_lock lock(mutex_);
          std::int64_t total = size, said = -1;
          for (bool over = false; !over;) {
            over = ended_.wait_for(lock, std::chrono::milliseconds(200), [this] { return done_; });
            if (total <= 0) total = answered_size(headers);
            std::error_code ec;
            const auto got = std::min(static_cast<std::int64_t>(fs::file_size(file, ec)), total);
            // at the end only what was begun is finished: a file that came at once says nothing of how far
            if (ec || total <= 0 || got == said || (over && said < 0)) continue;
            said = got;
            console::progress("download " + name, "downloading " + name + ": " + megabytes(got) + " of " + megabytes(total) + " MB");
          }
        }) {}
  ~HowFar() {
    {
      const std::lock_guard lock(mutex_);
      done_ = true;
    }
    ended_.notify_one();
    thread_.join();
  }
  HowFar(const HowFar&) = delete;
  HowFar& operator=(const HowFar&) = delete;

 private:
  std::mutex mutex_;
  std::condition_variable ended_;
  bool done_ = false;
  std::thread thread_;  // last: it reads the others
};

std::map<std::string, std::string> release_sums(const std::vector<update::Asset>& files, const std::vector<update::Asset>& want);
std::optional<std::uint64_t> stdout_bytes(const std::vector<std::string>& argv, std::uint64_t cap, bool& over);

// A disk with no room left: an install says that, and how much it needs, not tar's or curl's words. A write that failed
// there leaves next to nothing free; tar's own words tell a quota too, where the disk itself has room.
bool out_of_room(const fs::path& where, const std::string& said = "") {
  if (said.find("No space left on device") != std::string::npos || said.find("Disk quota exceeded") != std::string::npos) return true;
  std::error_code ec;
  const auto space = fs::space(where, ec);
  return !ec && space.available < (1U << 20);
}

Failure no_room(const std::string& file, std::uintmax_t bytes, const std::string& about = "about ") {
  return say("paperboat.msg.disk-full", {{"file", file}, {"size", about + std::to_string(bytes / 1000000 + 1) + " MB"}, {"folder", paths::home().string()}});
}

// what the files of a .tar.gz take, streamed out of it and counted
std::uintmax_t unpacked_bytes(const std::string& tgz) {
  bool over = false;
  return stdout_bytes({"tar", "-xzOf", tgz}, std::numeric_limits<std::uint64_t>::max(), over).value_or(0);
}

// The same for one there is no room to download: the last four bytes of its gzip say it, and are asked for alone. 0: not said.
std::uintmax_t unpacked_bytes(const update::Asset& f) {
  if (f.size < 4) return 0;
  const auto r = network::curl(release_curl({"-r", std::to_string(f.size - 4) + "-" + std::to_string(f.size - 1), f.url}), network::kInstallSums);
  if (!r.ok() || r.stdout_text.size() != 4) return 0;
  std::uintmax_t n = 0;
  for (int i = 3; i >= 0; --i) n = n << 8 | static_cast<unsigned char>(r.stdout_text[static_cast<std::size_t>(i)]);
  return n;
}

// A downloaded .tar.gz unpacked into `into` without its one top folder, and removed; `file` is what a person calls it.
void unpack(const fs::path& tgz, const fs::path& into, const std::string& file) {
  const auto x = ProcessRunner::run_sync({"tar", "-xzf", tgz.string(), "-C", into.string(), "--strip-components=1"});
  std::error_code ec;
  if (!x.ok() && out_of_room(into, x.stderr_text)) {
    const std::uintmax_t need = fs::file_size(tgz, ec) + unpacked_bytes(tgz.string());  // both are there at once
    fs::remove(tgz, ec);
    throw no_room(file, need);
  }
  fs::remove(tgz, ec);
  if (!x.ok()) throw say("paperboat.msg.unpack-failed", {{"file", file}, {"error", paperboat::text::one_line(x.stderr_text)}});
}

fs::path put_aside(const std::string& app);
void drop_aside(const std::string& app);
void test_die(const std::string& step);
bool reopening();                                     // this command was given --reopen (below)
void before_app_changes(const std::string& app);      // with --reopen: its windows close and its sessions end, once
json ended_by(const std::set<std::string>& apps);     // what --reopen ends and doesn't start again, in words
void reopen_left(Args& a);                            // the windows of a --reopen that was killed

// Before an app is changed: refused while it runs, unless the command was given --reopen, which closes it at the change.
void refuse_running(const std::string& app) {
  if (!reopening() && !sessions_of(app).empty()) throw say("paperboat.msg.app-running", {{"app", app}}, 2);
}

// Unpack a release's archive for this machine (host_platform()), `<app>-<version>-<os>-<cpu>.tar.gz` (one top folder), over
// <home>/apps/<app>, once its SHA-256 matches the release's (as `paperboat update` checks its packages). The plain
// `<app>-<version>.tar.gz` of the releases before per-platform names is Linux x86_64's only (pb#415): a release with no
// archive for this machine is refused before anything is downloaded, never another machine's binaries unpacked.
void install_release(const std::string& app, const json& rel) {
  const std::string version = rel["version"].get<std::string>(), platform = host_platform();
  const auto files = release_files(rel);
  std::string asset = app + "-" + version + "-" + platform + ".tar.gz";
  const auto it = find_archive(files, app, version, platform);
  if (it == files.end()) throw say("paperboat.msg.release-no-asset", {{"app", app}, {"version", version}, {"platform", platform_words()}, {"url", rel["url"].get<std::string>()}});
  asset = it->name;
  const std::string sha = update::expected_sha256(*it, release_sums(files, {*it}));
  if (sha.empty()) throw say("paperboat.msg.release-no-sha", {{"asset", asset}, {"url", rel["url"].get<std::string>()}});
  const fs::path tgz = paths::home() / "apps" / ("." + asset), fresh = paths::home() / "apps" / ("." + app + ".new");
  std::error_code ec;
  // whatever way it ends, a failed or cut download leaves neither the archive nor the folder it was to unpack in (#625 A2)
  const struct Leftovers {
    fs::path archive, folder;
    ~Leftovers() {
      std::error_code gone;
      fs::remove(archive, gone);
      fs::remove_all(folder, gone);
    }
  } leftovers{tgz, fresh};
  fs::remove_all(fresh, ec);
  fs::create_directories(fresh);
  ProcessResult got;
  {
    const HowFar far(asset, tgz, it->size);
    got = network::curl(release_curl({"-o", tgz.string(), it->url}), network::kInstall);
  }
  if (!got.ok()) {
    // curl's 23: a write that failed
    if (got.exit_code == 23 && out_of_room(tgz.parent_path())) {
      const std::uintmax_t unpacked = unpacked_bytes(*it);
      throw no_room(asset, static_cast<std::uintmax_t>(it->size) + unpacked, unpacked ? "about " : "more than ");
    }
    throw say("paperboat.msg.download-failed", {{"file", asset}});
  }
  if (update::sha256_file(tgz) != sha) {
    fs::remove(tgz, ec);
    fs::remove_all(fresh, ec);
    throw say("paperboat.msg.sha-mismatch", {{"asset", asset}});
  }
  unpack(tgz, fresh, asset);
  before_app_changes(app);
  // the one there waits aside until the new one is recorded (drop_aside): a command cut short leaves one of the two whole
  drop_aside(app);
  const bool there = fs::exists(fs::symlink_status(app_dir(app), ec));
  ec.clear();  // one not there yet is no error
  if (there) fs::rename(app_dir(app), put_aside(app), ec);
  if (ec) throw say("paperboat.msg.app-aside-failed", {{"folder", app_dir(app).string()}, {"error", ec.message()}}, 1);
  test_die("release-aside");
  fs::rename(fresh, app_dir(app), ec);
  if (ec) {
    std::error_code back;
    if (there) fs::rename(put_aside(app), app_dir(app), back);
    throw say("paperboat.msg.app-in-place-failed", {{"app", app}, {"error", ec.message()}}, 1);
  }
  test_die("release-swapped");
}

void write_marker(const std::string& app, const std::string& version, const std::string& from) {
  toml::table t{{"version", version}};
  if (!from.empty()) t.insert("from", from);
  std::ostringstream out;
  out << t << "\n";
  write_whole(app_marker(app), out.str());
  list_touched();
}

// Where an installed app came from (P9; the Launcher's line under its card): `source` is index (its package from an
// index: `index` names it), file (a .pbpkg), folder (a package's folder), checkout (linked, app install --from) or
// release (a GitHub release the app was installed from, apps.toml's or one no package holds yet); an app not installed is index or apps.toml. `package` is its package's.
json app_origin(const std::string& app, const json& inst) {
  json o = {{"package", nullptr}, {"source", nullptr}, {"index", nullptr}, {"signed", false}};
  if (inst.is_null()) {
    if (const auto x = index_app(app)) o.update({{"package", x->package}, {"source", "index"}, {"index", x->index}, {"signed", x->is_signed}});
    else o["source"] = "apps.toml";
    return o;
  }
  if (!inst["from"].get<std::string>().empty()) return o["source"] = "checkout", o;
  const std::string package = app_package(app);
  if (package.empty()) return o["source"] = "release", o;
  o["package"] = package;
  const auto rec = package_record(package);
  const std::string src = rec ? (*rec)["source"].value_or(std::string()) : "";
  if (src.starts_with("index:")) {
    const std::string index = src.substr(6, src.find(' ') - 6);
    o.update({{"source", "index"}, {"index", index}, {"signed", index_signed(index)}});
  } else {
    o["source"] = src.ends_with(".pbpkg") ? "file" : "folder";
  }
  return o;
}

// An installed app's icon file: its app.toml's `icon`, else its icon.png; null when it has none (the Paperboat mark)
json app_icon(const std::string& app, const toml::table& e, const json& inst) {
  if (inst.is_null()) return nullptr;
  std::error_code ec;
  for (const fs::path& f : {e["icon"].value_or(std::string()).empty() ? fs::path() : app_dir(app) / e["icon"].value_or(std::string()), app_dir(app) / "icon.png"})
    if (!f.empty() && fs::is_regular_file(f, ec)) return f.string();
  return nullptr;
}

// The releases of each of `repos` ({releases or null, stale or null}), asked at the same time, not one after the other. The
// first that has to ask goes alone: at GitHub's limit, or with the address out of reach, it keeps that for all of them and
// the others don't ask (#625 R2, R3).
std::map<std::string, std::pair<json, json>> releases_together(const std::vector<std::string>& repos, std::chrono::seconds max_age) {
  const auto one = [max_age](const std::string& repo, bool quietly) {
    t_ask_quietly = quietly;
    std::pair<json, json> got{nullptr, nullptr};
    try {
      got.first = releases_of(repo, max_age, &got.second);
    } catch (const Failure&) {
    }
    t_ask_quietly = false;
    return got;
  };
  std::map<std::string, std::pair<json, json>> out;
  std::size_t i = 0;
  for (const int before = g_github_asks; i < repos.size() && g_github_asks == before; ++i) out[repos[i]] = one(repos[i], false);
  std::vector<std::pair<std::string, std::future<std::pair<json, json>>>> rest;
  for (; i < repos.size(); ++i)
    if (!out.contains(repos[i])) rest.emplace_back(repos[i], std::async(std::launch::async, one, repos[i], !rest.empty()));
  for (auto& [repo, got] : rest) out[repo] = got.get();  // a signal ends each curl, and is thrown on here
  return out;
}

// `--refresh`: the Launcher on open, and its Check for update, ask GitHub again (a 304 to the kept ETag keeps the list);
// a poll takes what is under an hour old. GitHub out of reach or at its limit: the kept list, as `stale` says.
// What an update of `app` to `next` would switch off (a part whose package's `host` doesn't take it), said for a person:
// one line for each package; "" when it takes them all, or nothing says.
std::string left_waiting_by(const std::string& app, const std::string& label, const std::string& next);

// what a command that was cut short had left (finish_unfinished): a read looks, and heals on the way
bool may_be_cut_short();
void heal_on_the_way(Args& a, bool untried_only = false, bool say = false);

// `--kept`: what this computer has, however old, never the network (paperboat#994): what is shown before anything is
// asked, and the answer to what is installed.
int app_list(Args& a) {
  const bool kept = a.has("--kept");
  if (!kept && may_be_cut_short()) heal_on_the_way(a, true);  // not the read the Launcher shows its first page from
  if (const char* from = std::getenv("PAPERBOAT_FROM"); !kept && from && std::string_view(from) == "launcher") reopen_left(a);
  const auto max_age = kept ? kKeptOnly : a.has("--refresh") ? std::chrono::seconds(0)
                                                             : std::chrono::seconds(std::chrono::hours(1));
  json out = json::array();
  const auto running = sessions();
  std::map<std::string, std::string> owner;  // extension → the app that opens it: one app each
  index_apps(!kept);  // the indexes refreshed first, as package install does: each app's newest version is its index's
  if (no_index_read()) say_no_index("only the apps installed and this Paperboat's own list are shown");
  const std::vector<toml::table> entries_here = app_entries(true);
  std::vector<std::string> repos;
  for (const auto& e : entries_here)
    if (const std::string repo = e["repo"].value_or(std::string()); !repo.empty()) repos.push_back(repo);
  const auto releases = releases_together(repos, max_age);
  for (const auto& e : entries_here) {
    const std::string name = e["name"].value_or(std::string()), repo = e["repo"].value_or(std::string());
    const json inst = installed(name), origin = app_origin(name, inst);
    const auto from_index = index_app(name);
    // what `app install` takes (newest_to_install): the channel's newest (beta: of beta and release; dev: of nightly,
    // beta and release); false: no release of any kind yet (planned); null: GitHub out of reach, or an app with no repo
    // (one of your own, from its folder). On release, an index's app: its package's newest version
    // there. `newest`: each channel's newest, for the Launcher's one rule (channel.ts offerOf).
    // no_build: the versions of its releases that have no archive for this machine (platform), by the releases it just read;
    // the newest of the channel among them is no install that can succeed here (#637), nor an update (#624)
    json available = nullptr, stale = nullptr, newest = nullptr, no_build = json::array();  // stale: GitHub didn't answer, {reason: "limit" or "offline", retry: when}
    const std::string ch = channel();
    std::vector<json> list;  // its releases, as GitHub last gave them
    if (!repo.empty()) {
      const auto& [all, late] = releases.at(repo);
      stale = late;
      if (all.is_array()) {  // else never answered, with nothing kept: null
        list = listed(all);
        newest = newest_by_channel(with_build(name, list));  // a newer release with no build for this machine isn't the newest here (#624)
        for (const auto& r : list)
          if (!has_archive(name, r, host_platform())) no_build.push_back(r["version"]);
        available = newest[ch].is_null() ? json(false) : newest[ch];
      }
    }
    // the index's newer version that waits for a newer Paperboat, past what is installed: never of a checkout
    std::optional<PackageManifest> waiting;
    if (from_index && from_index->held &&
        (inst.is_null() || (inst["from"].get<std::string>().empty() && compare_versions(from_index->held->version, inst["version"].get<std::string>()) > 0)))
      waiting = from_index->held;
    if (from_index && ch == "release") {
      available = from_index->version;
      if (!newest.is_object()) newest = {{"release", nullptr}, {"beta", nullptr}, {"dev", nullptr}};
      newest["release"] = from_index->version;
      no_build = json::array();  // it installs from its package, not from a release
    }
    // the releases a card may name: what is installed, and each channel's newest
    std::vector<json> named;
    if (!inst.is_null()) named.push_back(inst["version"]);
    if (newest.is_object())
      for (const auto& v : newest) named.push_back(v);
    // what an update to the newest would leave waiting, in the words said before it
    json leaves = nullptr;
    if (!inst.is_null() && inst["from"].get<std::string>().empty() && available.is_string() &&
        compare_versions(available.get<std::string>(), inst["version"].get<std::string>()) > 0)
      if (const std::string words = left_waiting_by(name, e["label"].value_or(name), available.get<std::string>()); !words.empty())
        leaves = {{"version", available}, {"words", words}};
    json rts = json::array();
    const json uses = app_uses(e), pins = app_pins(e), opens = app_opens(e), views = app_views(e);
    const json types = app_types_json(e), actions = app_actions_json(e);
    std::vector<std::string> odd;
    const json alias = aliases(strings_of(e.get("alias")), "alias", odd);
    if (const auto* r = e["runtimes"].as_array())
      for (const auto& x : *r) rts.push_back(x.value_or(std::string()));
    // the file types it owns (paperboat-ui#116): each in one app's only
    for (const auto& ext : opens)
      if (const auto [it, fresh] = owner.emplace(ext.get<std::string>(), name); !fresh)
        throw say("paperboat.msg.apps-toml-opens-twice", {{"ext", ext.get<std::string>()}, {"first", it->second}, {"second", name}});
    out.push_back({{"name", name}, {"label", e["label"].value_or(std::string())}, {"description", e["description"].value_or(std::string())}, {"installed", inst}, {"sessions", std::ranges::count_if(running, [&](const json& s) { return s["app"] == name; })}, {"runtimes", rts}, {"opens", opens}, {"views", views}, {"types", types}, {"actions", actions}, {"alias", alias}, {"uses", uses}, {"packages", pins}, {"repo", repo}, {"available", available}, {"newest", newest}, {"no_build", no_build}, {"release_pages", release_pages(list, named)}, {"platform", host_platform()}, {"platform_name", platform_words()}, {"stale", stale}, {"package", origin["package"]}, {"source", origin["source"]}, {"index", origin["index"]}, {"signed", origin["signed"]}, {"icon", app_icon(name, e, inst)}, {"waits", waits_json(waiting, waiting ? from_index->version : "")}, {"leaves", leaves}});
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "No apps in the registry yet.\n", 0;
  // where each came from, in the words of the Launcher's From line: its index, signed or not; your checkout; a file or
  // folder, unverified; else its repository's address, without the scheme
  // nothing in the index fits this Paperboat: no install that can succeed until it is updated
  const auto only_later = [](const json& x) { return !x["waits"].is_null() && x["waits"]["instead"].is_null(); };
  const auto from = [&only_later](const json& x) -> std::string {
    const json& i = x["installed"];
    const std::string source = x["source"].is_string() ? x["source"].get<std::string>() : "", index = x["index"].is_string() ? x["index"].get<std::string>() : "";
    std::string address = x["repo"].get<std::string>();  // with no scheme it is GitHub's owner/name (github_slug)
    if (const auto at = address.find("://"); at != std::string::npos) address.erase(0, at + 3);
    else if (!address.empty()) address.insert(0, "github.com/");
    if (source == "index") return i.is_null() ? "in the index " + index + (only_later(x) ? "" : " · paperboat app install " + x["name"].get<std::string>())
                                              : index + (x["signed"] == true ? " · signed" : " · unsigned");
    if (source == "checkout") return "your checkout " + i["from"].get<std::string>();
    if (source == "file" || source == "folder") return "from a " + source + " · unverified";
    if (source == "release") return address.empty() ? "a GitHub release" : address;
    if (i.is_null() && x["available"].is_string() && std::ranges::find(x["no_build"], x["available"]) != x["no_build"].end())
      return x["name"].get<std::string>() + " has no release for " + x["platform_name"].get<std::string>() + " yet";
    return address.empty() ? "GitHub releases" : address;
  };
  std::vector<std::vector<std::string>> rows;
  for (const auto& x : out) {
    const json& i = x["installed"];
    // the channel's newest has no archive for this machine: no install that can succeed (#637)
    const bool no_build = x["available"].is_string() && std::ranges::find(x["no_build"], x["available"]) != x["no_build"].end();
    const std::string state = x["sessions"].get<int>() ? "running" : !i.is_null()          ? "installed"
                                                                 : x["available"] == false ? "not on " + channel()
                                                                 : no_build                ? "no build"
                                                                 : only_later(x)           ? "needs Paperboat " + x["waits"]["paperboat"].get<std::string>()
                                                                                           : "available";
    std::string ver = i.is_null()                                                                        ? (x["available"].is_string() ? x["available"].get<std::string>() : "")
                      : i["version"].get<std::string>().empty() && !i["from"].get<std::string>().empty() ? "checkout"
                                                                                                         : i["version"].get<std::string>();
    if (!i.is_null() && i["from"].get<std::string>().empty() && x["available"].is_string() && compare_versions(x["available"].get<std::string>(), ver) > 0)
      ver += " → " + x["available"].get<std::string>();
    rows.push_back({x["name"], state, ver, from(x)});
  }
  print_table({"APP", "STATE", "VERSION", "FROM"}, rows);
  for (const auto& x : out)  // an installed one updates from its releases on beta and dev, which say no Paperboat
    if (!x["waits"].is_null() && (x["installed"].is_null() || channel() == "release")) std::cout << x["waits"]["words"].get<std::string>() << "\n";
  return 0;
}

// Linux: each installed app is an app of the desktop (user, 2026-11-26): `paperboat-<app>.desktop` in the user's
// applications folder, so it is found, pinned and shown with its own icon; it opens with `app open <app> --start`
// (its window in the one Launcher). The icon is the app's own file: no icon cache to refresh.
fs::path desktop_data() {
  const char* x = std::getenv("XDG_DATA_HOME");
  const char* h = std::getenv("HOME");
  return x && *x ? fs::path(x) : fs::path(h ? h : "") / ".local" / "share";
}

fs::path desktop_entry(const std::string& app) { return desktop_data() / "applications" / ("paperboat-" + app + ".desktop"); }

// The menu is the user's, and an entry in it starts their own Paperboat: only the home Paperboat has by itself writes or
// removes one. A home of its own ($PAPERBOAT_HOME elsewhere: a test, a trial) leaves the menu as it is.
bool home_in_menu() {
  std::error_code ec;
  return fs::equivalent(paths::home(), desktop_data() / "paperboat", ec);
}

void write_desktop_entry(const std::string& app, const toml::table& e, bool checkout) {
#ifdef __linux__
  if (!home_in_menu()) return;
  std::string icon = "paperboat-launcher";
  std::vector<fs::path> icons = {app_dir(app) / "icon.png", app_dir(app) / "node_modules/@paperboatlab/ui/src/marks" / app / "icon.png"};
  if (const auto own = e["icon"].value<std::string>()) icons.insert(icons.begin(), app_dir(app) / *own);  // its app.toml's
  for (const fs::path& f : icons)
    if (fs::exists(f)) {
      icon = fs::canonical(f).string();
      break;
    }
  const std::string label = e["label"].value_or(app);
  std::ostringstream out;
  out << "[Desktop Entry]\nType=Application\nName=" << label << (checkout ? " (checkout)" : "")
      << "\nComment=" << e["description"].value_or(std::string()) << "\nExec=\"" << (paths::exe_dir() / "paperboat").string()
      << "\" app open " << app << " --start\nIcon=" << icon << "\nTerminal=false\nCategories=Development;\nStartupWMClass=paperboat-" << app << "\n";
  try {
    paperboat::hub::write_file(desktop_entry(app), out.str());
  } catch (const paperboat::hub::HubError&) {  // a menu entry that can't be written stays as it was: no reason to fail an install
  }
#else
  (void)app, (void)e, (void)checkout;
#endif
}

// One app opens a type, and one app adds a first word (P9: the index is the referee for its apps, and an app installed
// from a folder or a file is refused on a clash with an installed one, the owner's choice of 2026-12-08).
void refuse_clashes(const std::string& app, const toml::table& e) {
  const json opens = app_opens(e);
  const auto said = app_words(e);
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec)) {
    const std::string other = f.path().stem().string();
    if (f.path().extension() != ".toml" || other == app) continue;
    toml::table theirs;
    try {
      theirs = registry_entry(other);
    } catch (const std::exception&) {  // one broken or unknown: doctor's to say
      continue;
    }
    for (const auto& ext : app_opens(theirs))
      if (std::ranges::find(opens, ext) != opens.end())
        throw say("paperboat.msg.app-opens-taken", {{"app", app}, {"ext", ext.get<std::string>()}, {"other", other}}, 2);
    auto words_of = app_words(theirs);
    for (const auto& c : registry())
      if (c.app == other) words_of.push_back(words(c.name).front());
    for (const auto& w : said)
      if (std::ranges::find(words_of, w) != words_of.end())
        throw say("paperboat.msg.app-command-taken", {{"app", app}, {"word", w}, {"other", other}}, 2);
  }
}

void install_waiting(Args& a);
// A waiting add-on install_waiting tried: installed (error empty), or why it still waits
struct WaitedFor {
  std::string kind, name, owner, label, error;
};
std::vector<WaitedFor> try_waiting(Args& a, bool loud = true);
std::string addon_version(const Addon& x, const PackageManifest& m);
std::vector<std::string> sync_pins(Args& a, const std::string& app);
// the packages that came with an app go; those it pins still (`keep`, its pins as now) stay
void drop_pins(Args& a, const std::string& app, const json& keep = json::object());
json pins_of(const std::string& app);
std::vector<std::string> pins_missing(const std::string& app);
std::string app_label(const std::string& app);
void reinstall_hosted_by(Args& a, const std::string& app);  // the add-ons of its kinds, for its new version (QA NB4)

// What every install of an app ends with, once its folder is in place: its record, its desktop entry, its runtimes,
// the add-ons that waited for its kinds, and the packages that come with it.
void finish_app_install(Args& a, const std::string& app, const toml::table& e, const std::string& version, const std::string& from) {
  write_marker(app, version, from);
  write_desktop_entry(app, e, !from.empty());
  const auto cannot = runtimes_that_cannot(a, e);
  pull_runtimes(a, e, cannot);
  say_cannot_run(e, cannot);
  install_waiting(a);  // the kinds it declares may be what packages' add-ons wait for
  sync_pins(a, app);   // the packages that come with it
  if (const auto m = tool_missing(e))  // installed all the same: it opens once that is here
    std::cerr << "paperboat: " << said::words("paperboat.msg.app-installed-needs-tool", {{"app", app}, {"tool", m->tool}, {"why", m->why}, {"install", m->install}}) << "\n";
}

// An app a package's install put in place (P9): what was there before waits in <home>/apps/.<app>.was until the package
// is installed (then it goes), or is put back if the package fails.
struct AppSwap {
  std::string app;
  bool had = false;    // an app was there before
  std::string marker;  // its <app>.toml
};
std::vector<AppSwap> g_app_swaps;
fs::path put_aside(const std::string& app) { return paths::home() / "apps" / ("." + app + ".was"); }
void drop_aside(const std::string& app) {
  std::error_code ec;
  fs::remove_all(put_aside(app), ec);
}

// ── an app's update, or add-ons installed again, that is cut short ──
// Both take packages out and put them back, and an app's update goes on once its app is in. What there is to do is written
// down first, in <home>/packages/unfinished/, and the note goes when the command is over. One that is left is of a command
// that was killed, or whose computer went off: the next package command finishes it (finish_unfinished).
struct Unfinished {
  std::string app, to;                                  // the app being updated ("": doctor --fix), and the release going into its place
  std::vector<toml::table> out;                         // the packages taken out, and the one going out, in that order
  std::map<std::string, std::set<std::string>> taken;   // what each had taken over from you (TakeOver)
  bool installing = false;                              // all that go out are out: they are going back in
  bool failed = false;                                  // finishing it failed once: a package command tries again
  std::int64_t pid = ::getpid();                        // its command, in
  std::string boot = paths::boot_id();                  // this boot
  fs::path at;                                          // its file

  static fs::path folder() { return packages_root() / "unfinished"; }
  bool running() const { return pid > 0 && boot == paths::boot_id() && (::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH); }
  void write() const {
    toml::table t{{"app", app}, {"to", to}, {"installing", installing}, {"pid", pid}, {"boot", boot}};
    if (failed) t.insert("failed", true);
    toml::array rows;
    for (const auto& r : out) rows.push_back(r);
    if (!rows.empty()) t.insert("out", std::move(rows));
    toml::table over;
    for (const auto& [package, addons] : taken) {
      toml::array list;
      for (const auto& x : addons) list.push_back(x);
      if (!list.empty()) over.insert(package, std::move(list));
    }
    if (!over.empty()) t.insert("taken", std::move(over));
    std::ostringstream text;
    text << "# An app's update, or add-ons installed again, under way. Left behind, it was cut short: the next paperboat package command finishes it.\n"
         << t << "\n";
    fs::create_directories(folder());
    write_whole(at, text.str());
  }
  static Unfinished read(const fs::path& from) {
    const toml::table t = toml::parse_file(from.string());
    Unfinished u;
    u.at = from, u.app = t["app"].value_or(std::string()), u.to = t["to"].value_or(std::string()), u.installing = t["installing"].value_or(false);
    u.pid = t["pid"].value_or(std::int64_t{0}), u.boot = t["boot"].value_or(std::string()), u.out = entries(t, "out");
    u.failed = t["failed"].value_or(false);
    if (const auto* over = t["taken"].as_table())
      for (const auto& [package, list] : *over)
        if (const auto* a = list.as_array())
          for (const auto& x : *a)
            if (const auto v = x.value<std::string>()) u.taken[std::string(package.str())].insert(*v);
    return u;
  }
};
Unfinished* g_unfinished = nullptr;  // what this command has to finish

// The note of what this command does, while this lives, unless it has one already. A command that ends by itself takes it
// away, done or failed (drop_own_notes): not one a signal ends, which unwinds with its work half done.
class UnfinishedNote {
  std::optional<Unfinished> own_;
  const int unwinding_ = std::uncaught_exceptions();

 public:
  explicit UnfinishedNote(const std::string& app = "", const std::string& to = "") {
    if (g_unfinished) return;
    own_.emplace();
    own_->app = app, own_->to = to;
    const std::string name = app.empty() ? "add-ons" : app;
    std::error_code ec;
    own_->at = Unfinished::folder() / (name + ".toml");
    for (int i = 2; fs::exists(own_->at, ec); ++i) own_->at = Unfinished::folder() / (name + "~" + std::to_string(i) + ".toml");
    own_->write();
    g_unfinished = &*own_;
  }
  ~UnfinishedNote() {
    if (!own_) return;
    g_unfinished = nullptr;
    std::error_code ec;
    if (std::uncaught_exceptions() == unwinding_) fs::remove(own_->at, ec);
  }
  UnfinishedNote(const UnfinishedNote&) = delete;
  UnfinishedNote& operator=(const UnfinishedNote&) = delete;
};

// A command that fails has said so and ended by itself: what it left unwinding goes. A signal's Interrupted is no
// std::exception, so its notes stay.
void drop_own_notes() {
  std::error_code ec;
  std::vector<fs::path> mine;
  for (const auto& f : fs::directory_iterator(Unfinished::folder(), ec)) try {
      if (const Unfinished u = Unfinished::read(f.path()); u.pid == ::getpid() && u.boot == paths::boot_id()) mine.push_back(f.path());
    } catch (const std::exception&) {  // half written, or gone
    }
  for (const auto& f : mine) fs::remove(f, ec);
}

// The version of the copy of `app` in <home>/apps: "" when none is installed, or what is there is a link to your checkout.
std::string app_copy_version(const std::string& app) {
  const json i = installed(app);
  return i.is_null() || !i["from"].get<std::string>().empty() ? "" : i["version"].get<std::string>();
}

// An app from an archive (P9): copied, never linked, from `from` (the archive's folder in the cache) to <home>/apps/<app>.
// As `app install --from` it needs an app.toml naming it (or an apps.toml entry), and no clash with an installed app.
void refuse_links_out(const fs::path& dir, const std::string& what);

// The copy takes only the app's folder (review of #489): a link in it is kept as a link, so one that leaves that folder
// would lead into <home>/apps, and one by its full path to the folder unpacked or fetched for the install, which goes.
// The folder itself must not be a link either: its link, not the app, would be copied.
void refuse_app_links_out(const std::string& app, const fs::path& from) {
  const auto refuse = [&](const std::string& what) {
    throw say("paperboat.msg.app-folder-links-out", {{"app", app}, {"why", what}}, 2);
  };
  std::error_code ec;
  if (fs::is_symlink(from, ec)) refuse("is a link (" + fs::read_symlink(from, ec).string() + ")");
  refuse_links_out(from, "app's folder");
  for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    if (it->is_symlink(ec))
      if (const fs::path to = fs::read_symlink(it->path(), ec); to.is_absolute())
        refuse("has a link by its full path (" + it->path().lexically_relative(from).string() + " → " + to.string() + ")");
}

void note_app(const AppSwap& swap);  // in the note of the install under way

// The tests' kill: PAPERBOAT_TEST_DIE_AFTER=<step>[:<n>] ends the command at that step, the nth time it gets there; with
// "?" each step is only named.
void test_die(const std::string& step) {
  static std::map<std::string, int> times;
  const char* v = std::getenv("PAPERBOAT_TEST_DIE_AFTER");
  if (!v || !*v) return;
  const std::string_view at = v;
  if (at == "?") return void(std::cerr << "test step " << step << "\n");
  const auto colon = at.find(':');
  if (at.substr(0, colon) != step) return;
  if (++times[step] >= (colon == std::string_view::npos ? 1 : std::atoi(v + colon + 1))) std::_Exit(137);
}

void install_app_copy(Args& a, const std::string& app, const fs::path& from, const std::string& version) {
  const auto own = app_manifest(from);
  if (own && (*own)["name"].value_or(std::string()) != app)
    throw say("paperboat.msg.app-addon-not-its", {{"app", app}, {"name", (*own)["name"].value_or(std::string())}}, 2);
  const auto listed = own ? own : listed_entry(app);
  if (!listed) throw say("paperboat.msg.app-addon-no-toml", {{"app", app}}, 2);
  const toml::table& e = *listed;
  if (std::error_code ec; !fs::is_regular_file(from / e["launch"].value_or(std::string()), ec))
    throw say("paperboat.msg.app-addon-no-launch", {{"app", app}, {"launch", e["launch"].value_or(std::string())}}, 2);
  refuse_running(app);
  refuse_clashes(app, e);
  refuse_app_links_out(app, from);
  const fs::path apps = paths::home() / "apps", fresh = apps / ("." + app + ".new");
  std::error_code ec;
  fs::create_directories(apps);
  fs::remove_all(fresh, ec);
  fs::copy(from, fresh, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
  if (ec) {
    fs::remove_all(fresh, ec);
    throw say("paperboat.msg.app-copy-failed", {{"app", app}, {"folder", apps.string()}}, 1);
  }
  AppSwap swap{app, fs::exists(fs::symlink_status(app_dir(app), ec)), ""};
  if (swap.had) {
    std::ifstream in(app_marker(app));
    swap.marker.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  before_app_changes(app);
  fs::remove_all(put_aside(app), ec);
  note_app(swap);
  if (swap.had) {  // a release, or a link to a checkout: only the link moves
    fs::rename(app_dir(app), put_aside(app), ec);
    if (ec) throw say("paperboat.msg.app-aside-failed", {{"folder", app_dir(app).string()}, {"error", ec.message()}}, 1);
  }
  g_app_swaps.push_back(swap);
  test_die("install-aside");
  fs::rename(fresh, app_dir(app), ec);
  if (ec) throw say("paperboat.msg.app-in-place-failed", {{"app", app}, {"error", ec.message()}}, 1);
  finish_app_install(a, app, e, version, "");
}

void remove_app(const std::string& app);

// A package that failed: each app it put in place goes, and what was there comes back. Says what it put back. The
// packages the app it put in place pinned go with it, and an app put back has its own pins again (review of #463).
std::string put_back_apps(Args& a, std::size_t mark) {
  std::string said;
  while (g_app_swaps.size() > mark) {
    const AppSwap s = g_app_swaps.back();
    g_app_swaps.pop_back();
    if (!s.had) drop_pins(a, s.app);
    remove_app(s.app);
    if (!s.had) continue;
    std::error_code ec;
    if (!s.marker.empty()) try {
        write_whole(app_marker(s.app), s.marker);  // first: with its folder back, it is as it was
      } catch (const Failure& e) {                 // the rest is put back all the same
        std::cerr << "paperboat: " << e.what() << "\n";
      }
    fs::rename(put_aside(s.app), app_dir(s.app), ec);
    try {
      write_desktop_entry(s.app, registry_entry(s.app), !installed(s.app)["from"].get<std::string>().empty());
    } catch (const std::exception&) {
    }
    if (!ec) {  // its own pins: the ones the rolled-back app added go, the versions it moved come back
      drop_pins(a, s.app, pins_of(s.app));
      sync_pins(a, s.app);
    }
    said += ec ? " app " + s.app + " (could not be put back: " + ec.message() + ");" : " app " + s.app + " as it was;";
  }
  return said;
}

// A package that installed: what its apps took the place of goes.
void drop_put_aside(std::size_t mark) {
  while (g_app_swaps.size() > mark) {
    std::error_code ec;
    fs::remove_all(put_aside(g_app_swaps.back().app), ec);
    g_app_swaps.pop_back();
  }
}

struct AppAdoption {
  std::string what;
  bool done = false;  // adopted or recorded; else a problem, and `fix` what to do
  std::string fix;
  bool note = false;  // news, not a problem (an update to have): doctor says it and still ends 0
};
std::vector<AppAdoption> adopt_release_apps(Args& a, bool fix);
inline bool g_adopting = false;  // adopt_release_apps under way, or held off (app update installing an app's package in its place)
std::vector<AppAdoption> apps_off_their_index();
std::vector<AppAdoption> apps_behind_their_package(Args& a, bool fix);
std::string app_behind_package(const std::string& app, const std::string& package);
void repair_app(Args& a, const std::string& app, const std::string& package);
std::vector<toml::table> load_state();
void save_state(const std::vector<toml::table>& rows);

// The add-ons an app builds (a toolkit) that a package took over from you: what runs is built from what you added until the
// package builds its own, so whatever installs the package again (`package update`, an app's pin moving it, a new version of
// the app) puts its own in their place. Set around that one install, never around the restore of a failed one.
struct TakeOver {
  std::string package;
  std::set<std::string> addons;  // "<kind>/<name>"
  bool has(const std::string& p, const std::string& kind, const std::string& name) const { return p == package && addons.contains(kind + "/" + name); }
};
inline TakeOver g_take_over;
struct TakingOver {
  TakeOver around;  // what it is set within: a package that goes out and back inside another's update has its own
  explicit TakingOver(TakeOver t) : around(std::exchange(g_take_over, std::move(t))) {}
  ~TakingOver() { g_take_over = std::move(around); }
  TakingOver(const TakingOver&) = delete;
  TakingOver& operator=(const TakingOver&) = delete;
};
TakeOver taken_over(const std::string& package);

// stdout to stderr while handlers and `addon add` speak, so a command's own output (and --json) stays whole.
struct StdoutToStderr {
  std::streambuf* old = std::cout.rdbuf(std::cerr.rdbuf());
  ~StdoutToStderr() { std::cout.rdbuf(old); }
};

int package_install(Args& a);
int package_update(Args& a);
int package_remove(Args& a);

// `a` as another command (package install, update, remove) with these words: its options kept, its output its own
Args as_command(const Args& a, const std::string& id, std::vector<std::string> pos) {
  Args sub = a;
  sub.pos = std::move(pos);
  sub.opt.clear();  // none of this command's own (package install --from, doctor --fix)
  sub.json_out = false;
  for (const auto& c : registry())
    if (c.id == id) sub.cmd = &c;
  return sub;
}

void say_what_waits(const Args& a, const std::string& app, const std::string& next);  // below, with app update

// beta and dev: the channel's offer (channel.hpp), the newest of the app's GitHub releases on it when that is newer than
// the one installed; a package from an index has only releases. False: there is nothing newer there.
bool install_channel_offer(Args& a, const std::string& app, const toml::table& e, const std::string& ch) {
  json stale = nullptr;  // GitHub didn't answer: the list kept before has nothing newer, which says nothing of today (as update --check, #623)
  const std::string repo = e["repo"].value_or(std::string());
  const auto list = with_build(app, releases_list(repo, {}, &stale));
  const json rel = release_of(list, channels::offer(ch, installed(app)["version"].get<std::string>(), as_releases(list)));
  if (rel.is_null() && !stale.is_null()) throw github_unanswered("the releases of " + github_slug(repo), stale);
  if (rel.is_null()) return false;
  refuse_running(app);
  say_what_waits(a, app, rel["version"].get<std::string>());
  const UnfinishedNote note(app, rel["version"].get<std::string>());
  install_release(app, rel);
  write_marker(app, rel["version"].get<std::string>(), "");
  test_die("release-recorded");
  drop_aside(app);
  write_desktop_entry(app, e, false);
  reinstall_hosted_by(a, app);
  sync_pins(a, app);
  return true;
}

int app_install(Args& a) {
  const std::string spec = need_arg(a, "app");
  const std::string app = spec.substr(0, spec.find('@'));
  const std::string want = spec.find('@') == std::string::npos ? "" : spec.substr(spec.find('@') + 1);
  if (!valid_addon_name(app)) throw say("paperboat.msg.app-bad-name", {{"app", app}}, 2);
  // a folder's own app.toml says what it is (P9): it needs no apps.toml entry, and it is the app it names
  std::optional<toml::table> own;
  std::error_code ec;
  const fs::path dir = a.has("--from") ? fs::canonical(a.get("--from"), ec) : fs::path();
  if (a.has("--from") && !ec) own = app_manifest(dir);
  if (own && (*own)["name"].value_or(std::string()) != app)
    throw say("paperboat.msg.app-toml-not-its", {{"file", (dir / "app.toml").string()}, {"name", (*own)["name"].value_or(std::string())}, {"app", app}}, 2);
  // an app the indexes have is its package (P9, pb#261): installed by name, as package install does, with its add-ons
  if (!a.has("--from"))
    for (const auto& x : index_apps(true))
      if (x.entry["name"].value_or(std::string()) == app) {
        if (!installed(app).is_null())
          throw app_package(app).empty() ? say("paperboat.msg.app-installed-update", {{"app", app}}, 2)
                                         : say("paperboat.msg.app-package-installed-update", {{"app", app}, {"package", app_package(app)}}, 2);
        Args sub = as_command(a, "package.install", {x.package + (want.empty() ? "" : "@" + want)});
        if (!a.json_out) sub.opt["caller-says"] = "1";  // what waits for a newer Paperboat is said below, after the app's line
        {
          StdoutToStderr quiet;
          if (const int code = package_install(sub); code != 0) return code;
        }
        // beta and dev: a fresh install takes what the channel offers, as one from a release does (owner, 2026-12-13)
        if (const std::string ch = channel(); want.empty() && ch != "release")
          try {
            StdoutToStderr quiet;
            if (const toml::table e = registry_entry(app); !e["repo"].value_or(std::string()).empty()) install_channel_offer(a, app, e, ch);
          } catch (const Failure& f) {  // the package's release is installed all the same; app update takes it further
            drop_own_notes();
            std::cerr << "paperboat: " << f.what() << "\n";
          }
        if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}, {"package", x.package}, {"index", x.index}}), 0;
        std::cout << "installed " << app << " " << installed(app)["version"].get<std::string>() << " (package " << x.package << ", index " << x.index
                  << ") · paperboat app open " << app << "\n";
        if (want.empty() && x.held) std::cout << waits_words(*x.held) << "\n";
        return 0;
      }
  const toml::table e = own ? *own : registry_entry(app);
  refuse_running(app);
  refuse_clashes(app, e);
  fs::create_directories(paths::home() / "apps");
  std::string version, from;
  if (a.has("--from")) {  // a checkout, linked: what you build there is what runs
    const std::string launch = e["launch"].value_or(std::string());
    if (ec || !fs::exists(dir / launch)) throw say("paperboat.msg.checkout-missing", {{"folder", a.get("--from")}, {"launch", launch}, {"app", app}}, 2);
    fs::remove_all(app_dir(app), ec);
    fs::create_directory_symlink(dir, app_dir(app));
    from = dir.string();
  } else {
    json rel = nullptr;
    if (want.empty()) {
      const auto list = with_build(app, releases_list(e["repo"].value_or(std::string())));
      rel = release_of(list, channels::newest(channel(), as_releases(list)));
    } else {
      rel = newest_release(e["repo"].value_or(std::string()), want);
    }
    if (rel.is_null())
      throw want.empty() ? say("paperboat.msg.no-release-yet", {{"app", app}}, 2)
                         : say("paperboat.msg.no-release", {{"version", want}, {"app", app}}, 2);
    // an installed one that is newer than what the channel has (a nightly, on a release channel) isn't replaced by it unasked: `app install <app>@<version>` does
    if (const json have = installed(app); want.empty() && !have.is_null() && have["from"].get<std::string>().empty() && compare_versions(rel["version"].get<std::string>(), have["version"].get<std::string>()) < 0)
      throw say("paperboat.msg.app-install-older", {{"app", app}, {"have", have["version"]}, {"version", rel["version"]}, {"channel", channel()}}, 2);
    install_release(app, rel);
    version = rel["version"].get<std::string>();
  }
  finish_app_install(a, app, e, version, from);
  drop_aside(app);
  if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}}), 0;
  std::cout << "installed " << app << (from.empty() ? " " + version : " from " + from) << " · paperboat app open " << app << "\n";
  return 0;
}

// `app update qapp@1.1.0`, `package update qapp@1.1.0`: an update goes to the newest version, so a version is said to
// be no part of it (QA N13: "no app named qapp@1.1.0 in the registry")
void refuse_update_version(const Args& a) {
  for (const auto& w : a.pos)
    if (const auto at = w.find('@'); at != std::string::npos)
      throw say("paperboat.msg.update-takes-no-version", {{"command", a.cmd ? a.cmd->name : std::string("update")}, {"name", w.substr(0, at)}, {"version", w.substr(at + 1)}}, 2);
}

// What `app update` says before it goes to `next`, and on a terminal asks: an app update never takes a package away, but
// a part its new version doesn't take waits. Throws when you say no.
void say_what_waits(const Args& a, const std::string& app, const std::string& next) {
  const std::string words = left_waiting_by(app, app_label(app), next);
  if (words.empty() || a.has("asked")) return;  // asked: said and agreed to already (get_app_for)
  std::cerr << "paperboat: " << words << "\n";
  if (a.json_out || !::isatty(0) || !::isatty(1)) return;
  std::cout << "Update " << app_label(app) << " to " << next << "? [y/N] " << std::flush;
  std::string yes;
  std::getline(std::cin, yes);
  if (yes != "y" && yes != "Y" && yes != "yes") throw say("paperboat.msg.app-update-declined", {}, 1, {{"cancelled", true}});
}

// `app update` of an app newer than its index's newest: it stays, since an update never puts an app back.
int app_newer_than_index(Args& a, const std::string& app, const IndexApp& x) {
  if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}, {"updated", false}, {"package", x.package}}), 0;
  std::cout << app << " " << installed(app)["version"].get<std::string>() << " is newer than the " << x.version << " in index " << x.index << ": it stays\n";
  return 0;
}

int app_update(Args& a) {
  refuse_update_version(a);
  const std::string app = need_arg(a, "app");
  const toml::table e = registry_entry(app);
  const json i = installed(app);
  if (i.is_null()) app_missing(app);
  json stale = nullptr;  // GitHub didn't answer: the list kept before has nothing newer, which says nothing of today (as update --check, #623)
  // beta and dev: the channel's offer (channel.hpp), the newest of the app's GitHub releases on it when that is newer
  // than this one; its package from an index has only releases
  if (const std::string ch = channel(); ch != "release" && i["from"].get<std::string>().empty() && !e["repo"].value_or(std::string()).empty()) {
    const bool newer = install_channel_offer(a, app, e, ch);
    if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}, {"updated", newer}}), 0;
    std::cout << app << " " << installed(app)["version"].get<std::string>() << (newer ? " installed\n" : ": nothing newer on " + ch + "\n");
    return 0;
  }
  // installed from its GitHub release, and an index has its package by now (P9): adopted at its version if the package
  // has it, else the package installed in its place (the app as it was comes back if that fails)
  if (app_package(app).empty() && i["from"].get<std::string>().empty())
    if (const auto x = index_app(app)) {
      for (const auto& d : adopt_release_apps(a, true))
        if (d.done) std::cerr << "paperboat: " << d.what << "\n";
      if (app_package(app).empty()) {
        if (compare_versions(i["version"].get<std::string>(), x->version) > 0) return app_newer_than_index(a, app, *x);
        refuse_running(app);
        say_what_waits(a, app, x->version);
        auto rows = load_state();
        const auto rec = std::ranges::find_if(rows, [&](const toml::table& r) { return r["kind"].value_or(std::string()) == "app" && r["name"].value_or(std::string()) == app; });
        std::optional<toml::table> loose;
        const UnfinishedNote note(app);
        if (rec != rows.end()) loose = *rec, rows.erase(rec), save_state(rows);  // the package's install takes its place
        Args sub = as_command(a, "package.install", {x->package});
        g_adopting = true;  // its record is gone on purpose: not recorded again on the way
        try {
          StdoutToStderr quiet;
          const int code = package_install(sub);
          g_adopting = false;
          if (code != 0) throw say("paperboat.msg.package-not-installed", {{"package", x->package}}, code);
        } catch (...) {
          g_adopting = false;
          if (loose) {
            auto back = load_state();
            back.push_back(*loose);
            save_state(back);
          }
          throw;
        }
        reinstall_hosted_by(a, app);
        if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}, {"updated", true}, {"package", x->package}}), 0;
        std::cout << app << " " << installed(app)["version"].get<std::string>() << " installed (package " << x->package << ", index " << x->index << ")\n";
        return 0;
      }
    }
  if (const std::string package = app_package(app); !package.empty() && i["from"].get<std::string>().empty()) {  // its package's update (P9)
    const std::string was = i["version"].get<std::string>();
    // said here for an index's package, which would else call a newer app the newest
    if (const auto x = index_app(app); x && x->package == package && compare_versions(was, x->version) > 0)
      if (const auto rec = package_record(package); rec && (*rec)["source"].value_or(std::string()).starts_with("index:"))
        return app_newer_than_index(a, app, *x);
    refuse_running(app);
    if (const auto x = index_app(app); x && x->package == package && compare_versions(x->version, was) > 0) say_what_waits(a, app, x->version);
    Args sub = as_command(a, "package.update", {package});
    sub.opt["caller-says"] = "1";  // what waits for a newer Paperboat is said here, with the app
    const UnfinishedNote note(app);
    {
      StdoutToStderr quiet;
      if (const int code = package_update(sub); code != 0) return code;
    }
    if (!app_behind_package(app, package).empty()) repair_app(a, app, package);  // the package is the newest, its app isn't
    const std::string now = installed(app)["version"].get<std::string>();
    if (now != was) reinstall_hosted_by(a, app);
    std::optional<PackageManifest> waiting;
    if (const auto x = index_app(app); x && x->package == package && x->held && compare_versions(x->held->version, now) > 0) waiting = x->held;
    if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}, {"updated", now != was}, {"package", package}, {"waits", waits_json(waiting, now)}}), 0;
    if (now != was) std::cout << app << " " << now << " installed (package " << package << ")\n";
    else if (!waiting) std::cout << app << " " << now << " is the newest (package " << package << ")\n";
    if (waiting) std::cout << waits_words(*waiting) << "\n";
    return 0;
  }
  if (!i["from"].get<std::string>().empty()) {
    if (a.json_out) return print_json({{"name", app}, {"installed", i}, {"updated", false}}), 0;
    return std::cout << app << " runs your checkout " << i["from"].get<std::string>() << ": update it there\n", 0;
  }
  const std::string repo = e["repo"].value_or(std::string());
  const auto list = with_build(app, releases_list(repo, {}, &stale));
  const json rel = release_of(list, channels::offer(channel(), i["version"].get<std::string>(), as_releases(list)));
  const bool newer = !rel.is_null();
  std::optional<UnfinishedNote> note;  // until the packages that come with it are in too
  if (newer) {
    refuse_running(app);
    say_what_waits(a, app, rel["version"].get<std::string>());
    note.emplace(app, rel["version"].get<std::string>());
    install_release(app, rel);
    write_marker(app, rel["version"].get<std::string>(), "");
    test_die("release-recorded");
    drop_aside(app);
    write_desktop_entry(app, e, false);
    reinstall_hosted_by(a, app);
  }
  sync_pins(a, app);  // a release that changes a pin updates the package
  if (!newer && !stale.is_null()) throw github_unanswered("the releases of " + github_slug(repo), stale);
  if (a.json_out) return print_json({{"name", app}, {"installed", installed(app)}, {"updated", newer}}), 0;
  std::cout << app << " " << installed(app)["version"].get<std::string>() << (newer ? " installed\n" : ": nothing newer on " + channel() + "\n");
  return 0;
}

void remove_app(const std::string& app) {
  before_app_changes(app);
  for (const auto& s : sessions_of(app)) stop_session(s);
  std::error_code ec;
  fs::remove_all(app_dir(app), ec);  // a link to a checkout: only the link goes
  fs::remove(app_marker(app), ec);
  list_touched();
  if (home_in_menu()) fs::remove(desktop_entry(app), ec);
}

// `--all`: every installed app (what removing the paperboat-cli package runs for each user)
int app_uninstall(Args& a) {
  std::vector<std::string> apps;
  std::error_code ec;
  if (a.has("--all")) {
    for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec))
      if (f.path().extension() == ".toml") apps.push_back(f.path().stem().string());
  } else {
    apps.push_back(need_name(a, "app"));
    if (installed(apps[0]).is_null()) throw say("paperboat.msg.app-not-installed", {{"app", apps[0]}}, 2);
  }
  for (const auto& app : apps) {
    if (const std::string package = app_package(app); !package.empty()) {  // the app is its package's: the package goes (P9)
      if (installed(app).is_null()) continue;  // gone with another app's package already
      Args sub = as_command(a, "package.remove", {package});
      std::ostringstream removed;  // package remove's own "removed <app>": this command says it once, below
      struct Quiet {
        std::streambuf* old;
        ~Quiet() { std::cout.rdbuf(old); }
      } quiet{std::cout.rdbuf(removed.rdbuf())};
      if (const int code = package_remove(sub); code != 0) return code;
      continue;
    }
    drop_pins(a, app);
    remove_app(app);
    auto rows = load_state();  // its record as a loose app add-on (a checkout, or one adopt_release_apps recorded)
    if (std::erase_if(rows, [&](const toml::table& r) { return r["kind"].value_or(std::string()) == "app" && r["name"].value_or(std::string()) == app; }) > 0)
      save_state(rows);
  }
  if (a.json_out) return print_json({{"removed", apps}}), 0;
  if (apps.empty()) std::cout << "No apps are installed.\n";
  for (const auto& app : apps) std::cout << "removed " << app << "; your projects stay\n";
  return 0;
}

// An app's session on a folder (none: the window it has, else its Start page): the one running there, or a new one
// (`fresh`); its window opens unless --no-open.
// `query`: what the page is told besides (an example's ?example=…, pb#75). `example`: the folder is that example
// (its id); a session on the folder is reused only when it was opened as the same example, or both as none (pb#85).
json open_app(Args& a, const std::string& app, const fs::path& project, bool& fresh, const std::string& query = "",
              const std::string& example = "") {
  registry_entry(app);
  if (installed(app).is_null()) app_missing(app);
  // opened for a window (ours, the Launcher's or another app's), not by a person who asked for no window
  const bool for_window = !a.has("--no-open") || std::getenv("PAPERBOAT_FROM");
  json s = nullptr;
  {
    const AppLock lock(app);
    for (const auto& x : sessions_of(app))
      if (!x.contains("run") && (project.empty() || (x["project"] == project.string() && x.value("example", "") == example))) s = x;
    // a window is coming to the one that runs; one that paperboatd is just ending is waited out
    if (!s.is_null() && s.contains("windows"))
      if (const json expected = ask_daemon("session.expect", {{"id", s["id"]}}); expected.is_object() && expected.value("ending", false)) {
        const auto running = [&] { return std::ranges::any_of(sessions_of(app), [&](const json& x) { return x["id"] == s["id"]; }); };
        for (int i = 0; i < 300 && running(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        s = nullptr;
      }
    fresh = s.is_null();
    if (fresh) s = start_session(app, project, a.has("--port") ? std::stoi(a.get("--port")) : 0, example, for_window);
  }
  if (!a.has("--no-open")) open_url(s["url"].get<std::string>() + query, registry_entry(app)["label"].value_or(app));
  return s;
}

std::string example_at(const fs::path& folder);

void get_app_for_folder(Args& a, const std::string& example, const std::string& app);  // (below)
std::string wait_for_update(Args& a, const std::string& app);                          // (below, with what finishes one)

// Open an app on a folder (the current one by default): its running session, or a new one. An example's folder opens
// as that example (example_at): another app's server morphing into this app on its example (`app open <app> <the
// example's folder> --no-open`) keeps it one, read-only with its banner, never a plain folder (QA of Morph mode, X3).
int app_open(Args& a) {
  const std::string app = need_arg(a, "app");
  const std::string without = wait_for_update(a, app);  // and what a command cut short had still to do is done
  reopen_left(a);
  // --start (the desktop's entry): the window it has, else its Start page, on no folder
  // a folder given with it is kept (QA of 0.7.0, P9): the folder's session, not the Start page
  const bool start = a.has("--start") && a.arg(1).empty();
  const fs::path project = start ? fs::path() : fs::absolute(a.arg(1).empty() ? fs::current_path() : fs::path(a.arg(1))).lexically_normal();
  if (!start && !fs::is_directory(project)) throw say("paperboat.msg.not-a-folder", {{"path", project.string()}}, 2);
  bool fresh = false;
  const std::string example = start ? "" : example_at(project);
  if (!example.empty()) get_app_for_folder(a, example, app);
  json s = open_app(a, app, project, fresh, "", example);
  if (!without.empty()) s["warning"] = without;
  say_cannot_run(registry_entry(app), runtimes_that_cannot(a, registry_entry(app)));
  if (a.json_out) return print_json(s), 0;
  std::cout << (fresh ? "started " : "running ") << s["id"].get<std::string>() << " on " << (s["project"].get<std::string>().empty() ? "its Start page" : s["project"].get<std::string>()) << " · "
            << s["url"].get<std::string>() << "\n";
  return 0;
}

// ── update and open again: --reopen (#1254) ──
//
// `app update`, `app install` and `package install` with --reopen change an app while it is open. Every file is
// downloaded and checked first. Then, before the first change, the app's windows close as their × closes them (the
// Launcher, on its socket: Save, Don't save, Cancel, and "is still working") and its sessions end, and once the command
// is over each window opens again where it was, whether the new version went in or not. What closed is written down in
// <home>/reopen until then, so that a command that is killed, or a computer that goes off, doesn't lose it.

int example_open(Args& a);
int with_report(Args& a, const Handler& run);
void take_back_installs(Args& a);
json heal_updates(Args& a, bool fix);

// One request on the Launcher's socket; null: no Launcher of this user is there. Throws where it says no.
json launcher_ask(const std::string& op, const json& args, int timeout_ms) {
  const fs::path sock = launcher_socket();
  if (!own_socket(sock)) return nullptr;
  ControlClient c(sock, false);
  if (timeout_ms > 0) c.timeout(timeout_ms);  // 0: as long as the person takes to answer
  return c.call(op, args);
}

struct Reopen {
  std::vector<json> windows;  // {app, project, example, at}: closed, to open again
  std::set<std::string> done;
  fs::path note;

  static fs::path folder() { return paths::home() / "reopen"; }
  void write() {
    if (note.empty()) note = folder() / (std::to_string(::getpid()) + ".json");
    fs::create_directories(folder());
    write_whole(note, json{{"pid", ::getpid()}, {"boot", paths::boot_id()}, {"windows", windows}}.dump() + "\n");
  }
  void close(const std::string& app) {
    if (!done.insert(app).second) return;
    const auto before = sessions_of(app);
    if (std::ranges::any_of(before, [](const json& s) { return s.value("for_window", false) || s.value("windows", 0) > 0; })) {
      json said;
      try {
        said = launcher_ask("close", {{"app", app}}, 0);
      } catch (const std::exception&) {  // an older Launcher
      }
      // no Launcher that can close them: the app runs, as far as this command can tell
      if (said.is_null()) throw say("paperboat.msg.app-running", {{"app", app}}, 2);
      for (const auto& w : said.value("windows", json::array())) {
        const std::string url = w.get<std::string>();
        for (const auto& s : before)
          if (const std::string base = s.value("url", ""); !base.empty() && url.starts_with(base)) {
            windows.push_back({{"app", app}, {"project", s.value("project", "")}, {"example", s.value("example", "")}, {"at", url.substr(base.size())}});
            break;
          }
      }
      if (!windows.empty()) write();
      if (!said.value("closed", false)) throw say("paperboat.msg.reopen-kept", {{"app", app_label(app)}}, 2);
      // a window the Launcher doesn't have, a browser's tab: its session isn't ended under it
      const auto watched = [&] { return std::ranges::any_of(sessions_of(app), [](const json& s) { return s.value("windows", 0) > 0; }); };
      for (int i = 0; watched(); ++i) {
        if (i == 50) throw say("paperboat.msg.reopen-browser", {{"app", app_label(app)}}, 2);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    }
    for (const auto& s : sessions_of(app)) stop_session(s);
  }
  void open_again(const Args& a) {
    for (const auto& w : std::exchange(windows, {})) try {
        Args open = as_command(a, "app.open", {w.value("app", "")});
        bool fresh = false;
        const std::string project = w.value("project", "");
        open_app(open, w.value("app", ""), project, fresh, w.value("at", ""), w.value("example", ""));
      } catch (const std::exception& e) {
        std::cerr << "paperboat: " << e.what() << "\n";
      }
    std::error_code ec;
    if (!note.empty()) fs::remove(note, ec);
  }
};
Reopen* g_reopen = nullptr;

bool reopening() { return g_reopen != nullptr; }
void before_app_changes(const std::string& app) {
  if (g_reopen) g_reopen->close(app);
}

json ended_by(const std::set<std::string>& apps) {
  json out = json::array();
  for (const auto& app : apps)
    for (const auto& s : sessions_of(app)) {
      const said::Values v = {{"app", app_label(app)}, {"run", s.value("run", "")}, {"folder", s.value("project", "")}};
      if (s.contains("run"))
        out.push_back({{"kind", "run"}, {"app", app}, {"words", said::words("paperboat.msg.reopen-ends-run", v)}});
      else if (!s.value("for_window", false) && s.value("windows", 0) == 0)
        out.push_back({{"kind", "server"}, {"app", app}, {"words", said::words("paperboat.msg.reopen-ends-server", v)}});
    }
  // the share's service starts again with an app's new version: whoever is in a hub of it is interrupted
  for (const auto& [hub, count] : share::people_here())
    out.push_back({{"kind", "people"}, {"words", said::words(count == 1 ? "paperboat.msg.reopen-ends-person" : "paperboat.msg.reopen-ends-people", {{"hub", hub}, {"count", std::to_string(count)}})}});
  return out;
}

// A --reopen that was killed, or whose computer went off: what it was putting in is taken back or finished, and the
// windows it had closed open again. One whose command still runs isn't touched.
void reopen_left(Args& a) {
  std::error_code ec;
  std::vector<fs::path> notes;
  for (const auto& f : fs::directory_iterator(Reopen::folder(), ec))
    if (f.path().extension() == ".json") notes.push_back(f.path());
  for (const auto& f : notes) {
    Reopen left;
    try {
      const json n = json::parse(std::ifstream(f));
      const auto pid = n.at("pid").get<pid_t>();
      if (n.at("boot") == paths::boot_id() && (::kill(pid, 0) == 0 || errno != ESRCH)) continue;
      const WriteLock writing(command_words(a), false);
      if (!writing.held) return;  // another command changes packages: at the next start
      take_back_installs(a);
      heal_updates(a, true);
      if (!fs::exists(f)) continue;  // another command took it meanwhile
      for (const auto& w : n.at("windows")) left.windows.push_back(w);
      left.note = f;
    } catch (const std::exception&) {
      continue;
    }
    left.open_again(a);
  }
}

// --reopen inside a session can't end that session and go on: the Launcher runs the command instead, outside every
// session, as one of its jobs.
int hand_to_launcher(const Args& a) {
  json args = json::array();
  for (const auto& w : a.raw)
    if (w != "--json") args.push_back(w);
  json said;
  try {
    said = launcher_ask("job", {{"args", args}}, 5000);
  } catch (const std::exception&) {  // an older Launcher
  }
  if (said.is_null()) throw say("paperboat.msg.reopen-no-launcher", {}, 2);
  if (a.json_out) return print_json({{"handed", true}}), 0;
  std::cout << said::words("paperboat.msg.reopen-handed", {}) << "\n";
  return 0;
}

int with_reopen(Args& a, const Handler& run) {
  if (a.has("--dry-run") && a.cmd->id != "package.install") {  // an app's: what would end (a package's plan says it)
    const std::string spec = need_arg(a, "app"), app = spec.substr(0, spec.find('@'));
    const json ends = ended_by({app});
    if (a.json_out) return print_json({{"app", app}, {"ends", ends}}), 0;
    for (const auto& e : ends) std::cout << e["words"].get<std::string>() << "\n";
    return 0;
  }
  if (a.has("--dry-run")) return with_report(a, run);
  if (const char* s = std::getenv("PAPERBOAT_SESSION"); s && *s) return hand_to_launcher(a);
  Reopen reopen;
  g_reopen = &reopen;
  int code = 0;
  try {
    code = with_report(a, run);
  } catch (const network::Interrupted&) {
    g_reopen = nullptr;
    throw;
  } catch (...) {
    g_reopen = nullptr;
    reopen.open_again(a);
    throw;
  }
  g_reopen = nullptr;
  reopen.open_again(a);
  if (code != 0 || !a.has("--example")) return code;
  std::optional<StdoutToStderr> quiet;  // --json: the update's answer only
  if (a.json_out) quiet.emplace();
  Args open = as_command(a, "example.open", {a.get("--example")});
  return example_open(open);
}

// An app's folder against the app.toml format (P9): what its CI runs, and what `app install --from` refuses on.
// The add-on kinds anything here declares (QA of 0.6.0, N12): the platform's (kinds.toml), the runtimes' packages, the
// installed apps', the folder's own addons.toml, and the `hosts` of every app the registry and the indexes' copies know:
// an app can use a kind another app, that isn't installed here, declares.
std::set<std::string> known_kinds(const fs::path& folder);
std::map<std::string, std::string> names_known(const std::set<std::string>& own);
std::string as_typed(const std::string& name);

// One thing a search finds: where its manifest says it, its name, and what helps to find it.
struct Findable {
  std::string at, name;
  bool said = false;  // it has a sentence
  std::vector<std::string> alias;
};

// What makes `rows` hard to find: a row without a sentence, one without other words, and a word that is another row's
// name, of this manifest or of anything this Paperboat knows, which would stand beside it. Only advice: warnings.
std::vector<std::string> word_warnings(const std::vector<Findable>& rows, const std::set<std::string>& own) {
  std::vector<std::string> out;
  const auto known = names_known(own);
  for (const auto& r : rows) {
    if (!r.said) out.push_back(r.at + "description: missing: one sentence that says what it is for");
    if (r.alias.empty()) out.push_back(r.at + "alias: missing: four to eight other words people use for it, for the search (a Paperboat up to 0.15.0 refuses a manifest with them)");
    for (const auto& w : r.alias) {
      const std::string typed = as_typed(w);
      if (typed == as_typed(r.name)) continue;
      const auto mine = std::ranges::find_if(rows, [&](const Findable& x) { return &x != &r && as_typed(x.name) == typed; });
      const auto it = known.find(typed);
      if (mine != rows.end() || it != known.end()) out.push_back(r.at + "alias: '" + w + "' is the name of " + (mine != rows.end() ? "another one here, " + mine->name : it->second) + ": who types it looks for that");
    }
  }
  return out;
}

// The same for an app.toml: the app, and each action that is offered in a search. First the words that don't count.
std::vector<std::string> app_word_warnings(const toml::table& t) {
  std::vector<std::string> odd;
  const std::string name = t["name"].value_or(std::string());
  std::vector<Findable> rows = {{"", t["label"].value_or(name), !t["description"].value_or(std::string()).empty(), aliases(strings_of(t.get("alias")), "alias", odd)}};
  std::set<std::size_t> unread;
  app_action_problems(t, "", &unread);
  if (const auto* actions = t["actions"].as_array())
    for (std::size_t i = 0; i < actions->size(); ++i) {
      const auto* action = (*actions)[i].as_table();
      if (!action || unread.contains(i)) continue;
      const std::string at = "actions[" + std::to_string(i) + "].";
      const json said = app_words_json(*action, at, odd);
      const auto where = strings_of(action->get("where"));
      if (!action->contains("where") || std::ranges::find(where, "search") != where.end())
        rows.push_back({at, (*action)["label"].value_or(std::string()), !said["description"].get<std::string>().empty(), said["alias"].get<std::vector<std::string>>()});
    }
  std::ranges::copy(word_warnings(rows, {name}), std::back_inserter(odd));
  return odd;
}

// What a check found: each problem and warning on its line, else that the manifest is good. Exit 1 with a problem.
int say_checked(Args& a, const fs::path& file, const std::string& name, const std::vector<std::string>& problems, const std::vector<std::string>& warnings) {
  if (a.json_out) return print_json({{"folder", file.parent_path().string()}, {"name", name}, {"ok", problems.empty()}, {"problems", problems}, {"warnings", warnings}}), problems.empty() ? 0 : 1;
  for (const auto& p : problems) std::cout << p << "\n";
  for (const auto& w : warnings) std::cout << "warning: " << w << "\n";
  if (problems.empty()) std::cout << file.string() << ": " << name << " is a good " << file.filename().string() << "\n";
  return problems.empty() ? 0 : 1;
}

int app_check(Args& a) {
  const fs::path folder = fs::absolute(a.arg(0).empty() ? fs::current_path() : fs::path(a.arg(0))).lexically_normal();
  const fs::path file = folder / "app.toml";
  if (std::error_code ec; !fs::is_directory(folder, ec))  // a path that isn't there is said so, not as a folder without an app.toml (QA N12)
    throw say(fs::exists(folder, ec) ? "paperboat.msg.not-a-folder" : "paperboat.msg.no-folder", {{"path", folder.string()}}, 2);
  if (std::error_code ec; !fs::is_regular_file(file, ec)) throw say("paperboat.msg.no-app-toml", {{"folder", folder.string()}}, 2);
  std::vector<std::string> problems;
  toml::table t;
  try {
    t = toml::parse_file(file.string());
    problems = app_manifest_problems(t, folder, "", true);
  } catch (const toml::parse_error& e) {
    problems.push_back(file.string() + ": " + std::string(e.description()));
  }
  const std::string name = t["name"].value_or(std::string());
  // a kind it uses that nobody declares: a typo (`julia-pakage`) hears nothing, ever. With no index read, only what is
  // here counts, so the kind may be an index app's: a warning then
  std::vector<std::string> warnings;
  for (const auto& w : app_word_warnings(t)) warnings.push_back(file.string() + ": " + w);
  if (const auto* u = t["uses"].as_array(); u && problems.empty()) {
    const auto known = known_kinds(folder);
    for (const auto& x : *u)
      if (const auto k = x.value<std::string>(); k && !known.contains(*k)) {
        const std::string why = file.string() + ": uses has '" + *k + "', a kind no runtime, app or index declares";
        if (no_index_read()) warnings.push_back(why + " (no index could be read, so an index app's kinds are not counted)");
        else problems.push_back(why);
      }
  }
  return say_checked(a, file, name, problems, warnings);
}

int app_stop(Args& a) {
  const std::string app = need_arg(a, "app");
  // held while it stops: an `app open` meanwhile waits and starts anew, never handed the server that is going
  std::optional<AppLock> lock;
  if (valid_addon_name(app)) lock.emplace(app);
  const auto ss = sessions_of(app);
  for (const auto& s : ss) stop_session(s);
  if (a.json_out) return print_json({{"stopped", ss}}), 0;
  std::cout << (ss.empty() ? app + " is not running\n" : "stopped " + app + "\n");
  return 0;
}

int session_list(Args& a) {
  const auto ss = sessions();
  if (a.json_out) return print_json(ss), 0;
  const auto held = stations();
  if (ss.empty() && held.empty()) return std::cout << "Nothing is running.\n", 0;
  const auto up = [](std::time_t since) { return since ? fmt_secs(static_cast<double>(std::time(nullptr) - since)) : std::string(); };
  std::vector<std::vector<std::string>> rows;
  // each session's stations under it, then those a person started
  const auto its = [&](const std::string& session) {
    for (const auto& s : held)
      if (s["session"] == session)
        rows.push_back({s["id"], "station " + s["name"].get<std::string>(), "ws://127.0.0.1:" + std::to_string(s["port"].get<int>()),
                        up(s["started"].get<std::time_t>()), s["folder"]});
  };
  for (const auto& s : ss) {
    rows.push_back({s["id"], s["app"], s.contains("run") ? "run " + s["run"].get<std::string>() : s["url"].get<std::string>(),
                    up(s["started"].get<std::time_t>()), s["project"]});
    its(s["id"]);
  }
  its("");
  print_table({"SESSION", "APP", "URL", "UP", "FOLDER"}, rows);
  return 0;
}

// What the Launcher's Stations page shows beside `session list`.
int session_stations(Args& a) {
  const auto held = stations();
  if (a.json_out) return print_json(held), 0;
  if (held.empty()) return std::cout << "No stations running.\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& s : held)
    rows.push_back({s["id"], s["name"], s["state"], s["session"], s["folder"]});
  print_table({"STATION", "NAME", "STATE", "SESSION", "FOLDER"}, rows);
  return 0;
}

// The last lines, then follows (tail -F); --json: the last lines only.
int session_logs(Args& a) {
  const std::string id = need_name(a, "session");
  const fs::path log = sessions_dir() / (id + ".log");
  if (!fs::exists(log)) throw say("paperboat.msg.no-session", {{"session", id}}, 2);
  const std::string n = a.get("--tail", "200");
  if (a.json_out) return print_json({{"id", id}, {"text", last_lines(log, std::stoul(n))}}), 0;
  // the Launcher's Console shows what a command says once it ends, and a log is followed in its Logs window and in a
  // terminal: typed there, the last lines and done
  if (const char* from = std::getenv("PAPERBOAT_FROM"); from && std::string_view(from) == "launcher")
    return std::cout << last_lines(log, std::stoul(n)), 0;
  ::execlp("tail", "tail", "-n", n.c_str(), "-F", log.c_str(), static_cast<char*>(nullptr));
  throw say("paperboat.msg.program-not-started", {{"program", "tail"}, {"error", std::strerror(errno)}});
}

int session_restart(Args& a) {
  const std::string id = need_arg(a, "session");
  const AppLock lock(find_session(id)["app"].get<std::string>());
  const json old = find_session(id);  // under the lock: a restart that just finished has replaced it
  if (old.contains("run")) throw say("paperboat.msg.run-not-restarted", {{"session", id}}, 2);
  stop_session(old);
  const json s = start_session(old["app"], old["project"].get<std::string>(), old["port"].get<int>(), old.value("example", ""),
                               old.value("for_window", false), old.value("key", ""));
  if (a.json_out) return print_json(s), 0;
  std::cout << "restarted " << s["id"].get<std::string>() << " · " << s["url"].get<std::string>() << "\n";
  return 0;
}

int session_stop(Args& a) {
  std::vector<json> ss;
  if (a.has("--all")) ss = sessions();
  else {
    const std::string id = need_arg(a, "session");
    // a station is stopped alone, its session goes on
    std::vector<json> named;
    for (auto& s : stations())
      if (s["id"] == id) named.push_back(std::move(s));
    if (!named.empty()) {
      for (const auto& s : named) stop_station(s);
      if (a.json_out) return print_json({{"stopped", named}}), 0;
      return std::cout << "stopped " << id << "\n", 0;
    }
    ss.push_back(find_session(id));
  }
  for (const auto& s : ss) {
    const AppLock lock(s["app"].get<std::string>());  // as app stop
    stop_session(s);
  }
  if (a.json_out) return print_json({{"stopped", ss}}), 0;
  if (ss.empty()) std::cout << "Nothing is running.\n";
  for (const auto& s : ss) std::cout << "stopped " << s["id"].get<std::string>() << "\n";
  return 0;
}

// Also says whether indexes are configured and none could be read.
json index_toolkits(bool fetch = true, bool* none_read = nullptr);

// The toolkits Simplicial's `toolkit install` put in <home>/toolkits/<name>; .build and the other hidden folders are
// Simplicial's own.
std::vector<std::string> installed_toolkits() {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& d : fs::directory_iterator(paths::home() / "toolkits", ec))
    if (const std::string n = d.path().filename().string(); !n.starts_with(".") && d.is_directory(ec)) names.push_back(n);
  std::ranges::sort(names);
  return names;
}

// The base toolkit is built into Simplicial, so no index has it; listed all the same (Simplicial 0.8.0 takes only a list
// that isn't empty).
json base_toolkit() {
  return {{"name", "base"}, {"kind", "base"}, {"repo", "https://github.com/paperboatlab/simplicial.git"}, {"description", "The eight packages every station can use: base, signal, math, board, step, string, group and list. Built into Simplicial (engine/toolkit/src)."}, {"needs", json::array()}, {"blocks", json::array()}, {"commits", json::object()}};
}

int toolkit_list(Args& a) {
  // base, then the indexes' toolkit packages (pb#256): the plugins Simplicial's `toolkit install` puts in
  // <home>/toolkits/<name>. Simplicial reads this JSON, and takes only entries with their commits.
  std::string host;  // the app they go into: the one whose entry hosts the kind
  for (const auto& e : app_entries())
    if (const auto kinds = app_hosts(e); std::ranges::find(kinds, "toolkit") != kinds.end()) host = e["name"].value_or(std::string());
  const bool hosted = !host.empty() && !installed(host).is_null();
  bool none_read = false;
  json listed = index_toolkits(true, &none_read);
  listed.erase("base");
  if (none_read) {  // what is installed, as app list does
    say_no_index("only the toolkits installed are listed");
    for (const auto& n : installed_toolkits())
      listed[n] = {{"name", n}, {"kind", "optional"}, {"repo", ""}, {"description", ""}, {"needs", json::array()}, {"blocks", json::array()}, {"commits", json::object()}};
  }
  json out = json::array({base_toolkit()});
  for (const auto& [name, t] : listed.items()) out.push_back(t);
  for (auto& t : out) {
    std::error_code ec;
    t["installed"] = hosted && (t["kind"] == "base" || fs::is_directory(paths::home() / "toolkits" / t["name"].get<std::string>(), ec));
  }
  if (a.json_out) return print_json(out), 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& x : out) rows.push_back({x["name"], x["kind"], x["installed"].get<bool>() ? "installed" : "available", x["description"]});
  print_table({"TOOLKIT", "KIND", "STATE", "DESCRIPTION"}, rows);
  if (!hosted && !host.empty()) std::cout << "\nToolkits install into " << app_label(host) << ", which isn't installed yet.\n";
  return 0;
}

// A toolkit's details from its repository: its manifest's version, the licence GitHub detects, the blocks (one folder
// each: src/<package>/<block>/<block>.cpp, and the types a package's blocks.toml defines), the README as GitHub
// renders it, and the newest release on the channel. base is Simplicial's engine/toolkit. Cached an hour in
// <home>/cache/toolkits; GitHub at its limit or out of reach, the last copy (`stale`) or an error.
json fetch_toolkit(const json& e, bool have) {
  const auto get = [&](const std::string& path, const std::string& accept = "application/vnd.github+json") { return github_get(path, accept, false, have); };
  const std::string name = e["name"], kind = e["kind"], repo = e["repo"];
  const std::string slug = github_slug(repo), dir = kind == "base" ? "engine/toolkit" : "engine/toolkit/" + name, root = dir + "/src/";
  const std::string readme_path = kind == "base" ? "engine/toolkit/README.md" : "README.md";
  // the releases first, through their cache and back-off: GitHub not answering them, none of the rest is asked
  json stale = nullptr;
  const json release = newest_to_install(repo, std::chrono::hours(1), &stale);
  if (!stale.is_null()) throw say(stale["reason"] == "limit" ? "paperboat.msg.github-limit" : "paperboat.msg.github-out-of-reach", {}, 1, {{"stale", stale}});
  std::vector<std::string> blocks;
  const json tree = json::parse(get(slug + "/git/trees/HEAD?recursive=1"));
  for (const auto& f : tree["tree"]) {
    const std::string p = f.value("path", std::string());
    if (f.value("type", std::string()) != "blob" || !p.starts_with(root)) continue;
    const std::vector<std::string> part = [&] {
      std::vector<std::string> v;
      std::istringstream in(p.substr(root.size()));
      for (std::string w; std::getline(in, w, '/');) v.push_back(w);
      return v;
    }();
    if (part.size() == 3 && part[2] == part[1] + ".cpp") blocks.push_back(part[0] + "/" + part[1]);
    else if (part.size() == 2 && part[1] == "blocks.toml")  // ponytail: the file name signal uses; read toolkit.toml's `definitions` if another package names it otherwise
      for (const auto& b : entries(toml::parse(get(slug + "/contents/" + p, "application/vnd.github.raw")), "blocks"))
        blocks.push_back(part[0] + "/" + b["type"].value_or(std::string()));
  }
  // a toolkit always has blocks: none (or a cut tree) is a bad read, never kept as the toolkit's details
  if (tree.value("truncated", false) || blocks.empty()) throw say("paperboat.msg.no-blocks", {{"folder", root}, {"repo", slug}});
  std::ranges::sort(blocks);
  std::string version = release.is_null() ? "" : release["version"].get<std::string>();
  if (kind != "base") version = toml::parse(get(slug + "/contents/" + dir + "/toolkit.toml", "application/vnd.github.raw"))["version"].value_or(version);
  const std::string url = "https://github.com/" + slug;
  return {{"name", name}, {"kind", kind}, {"repo", repo}, {"url", url}, {"version", version}, {"licence", json::parse(get(slug + "/license"))["license"].value("spdx_id", "")}, {"release", release.is_null() ? json(nullptr) : json{{"version", release["version"]}, {"url", release["url"]}}}, {"blocks", blocks}, {"readme", get(slug + "/readme" + (kind == "base" ? "/engine/toolkit" : ""), "application/vnd.github.html")}, {"readme_url", url + "/blob/HEAD/" + readme_path}, {"channel", channel()}, {"fetched", std::time(nullptr)}, {"stale", nullptr}};
}

int toolkit_info(Args& a) {
  const std::string name = need_arg(a, "toolkit");
  bool none_read = false;
  const json entry = name == "base" ? base_toolkit() : index_toolkits(true, &none_read).value(name, json());
  if (none_read) say_no_index("only base is known");
  if (entry.is_null()) throw say("paperboat.msg.no-toolkit", {{"toolkit", name}}, 2);
  const fs::path cache = paths::home() / "cache" / "toolkits" / (name + ".json");
  json t;
  std::error_code ec;
  if (fs::exists(cache, ec)) try {
      t = json::parse(std::ifstream(cache));
    } catch (...) {
    }
  const bool fresh = t.is_object() && t.value("channel", "") == channel() && std::time(nullptr) - t.value("fetched", 0L) < 3600;
  if (!fresh || a.has("--refresh")) try {
      t = fetch_toolkit(entry, t.is_object());
      fs::create_directories(cache.parent_path());
      std::ofstream(cache) << t.dump();
    } catch (const std::exception& e) {
      if (!t.is_object()) throw say("paperboat.msg.toolkit-unread", {{"toolkit", name}, {"error", e.what()}});
      t["stale"] = stale_of(e);
    }
  else
    t["stale"] = nullptr;
  if (a.json_out) return print_json(t), 0;
  const json& rel = t["release"];
  const std::string version = t["version"];
  std::cout << name << (version.empty() ? "" : " " + version) << " · " << t["licence"].get<std::string>() << " · "
            << (rel.is_null() ? "no release on " + t["channel"].get<std::string>() : "newest on " + t["channel"].get<std::string>() + ": " + rel["version"].get<std::string>())
            << (t["stale"].is_null() ? "" : " (the last copy: " + stale_words(t["stale"]) + ")") << "\n"
            << t["url"].get<std::string>() << "\n\n"
            << t["blocks"].size() << " blocks:";
  for (const auto& b : t["blocks"]) std::cout << " " << b.get<std::string>();
  std::cout << "\n\nREADME: " << t["readme_url"].get<std::string>() << "\n";
  return 0;
}

// ── examples: paperboat-examples, one folder each with an example.toml (kind, app, name, description; its docs/golden.md) ──

// The examples: $PAPERBOAT_EXAMPLES_DIR, a paperboat-examples checkout beside this one (a dev build), else GitHub's
// copy of the default branch, kept in <home>/cache/examples and asked for again after a day (--refresh: now).
// GitHub out of reach: the last copy, said with its time, and asked for again when GitHub's back-off ends.
void test_hold(const std::string& step);
fs::path examples_root(bool refresh, bool fetch = true) {
  if (const char* d = std::getenv("PAPERBOAT_EXAMPLES_DIR"); d && *d) return d;
  std::error_code ec;
  if (const fs::path s = paths::exe_dir().parent_path().parent_path() / "paperboat-examples"; fs::exists(s / "golden.py", ec)) return s;
  const fs::path cache = paths::home() / "cache", kept = cache / "examples", fresh = cache / ".examples.new", tgz = cache / ".examples.tar.gz";
  const auto current = [&] {
    const auto at = fs::last_write_time(kept, ec);
    return !ec && fs::file_time_type::clock::now() - at < std::chrono::hours(24);
  };
  if (!fetch || (!refresh && current())) return kept;
  try {
    // one fetch at a time, across processes: they share the download and the folder it unpacks into (pb#814). A call
    // that waited takes what the other fetched.
    const FileLock fetching(cache / "examples.lock");
    if (!refresh && current()) return kept;
    const std::string body = github_get("paperboatlab/paperboat-examples/tarball", "application/vnd.github+json", !refresh, fs::is_directory(kept, ec));
    fs::remove_all(fresh, ec);
    fs::create_directories(fresh);
    std::ofstream(tgz, std::ios::binary) << body;
    unpack(tgz, fresh, "the examples");
    test_hold("examples-unpacked");
    fs::remove_all(kept, ec);
    fs::rename(fresh, kept);
    list_touched();
  } catch (const std::exception& e) {
    if (!fs::is_directory(kept, ec))
      throw say("paperboat.msg.examples-unfetched", {{"error", e.what()}});
    const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - fs::last_write_time(kept, ec));
    std::cerr << "paperboat: examples: using the copy from " << when_words(std::time(nullptr) - age.count()) << " (" << paperboat::text::one_line(e.what()) << ")\n";
    const auto* f = dynamic_cast<const Failure*>(&e);
    if (!f || !f->extra.contains("stale")) fs::last_write_time(kept, fs::file_time_type::clock::now(), ec);  // GitHub answered, with nothing to use: the next day
  }
  return kept;
}

// The example a folder is, by id, when it is one where examples open from (`<root>/<group>/<example>` with its
// example.toml, under <home>/examples, the GitHub copy in <home>/cache/examples, $PAPERBOAT_EXAMPLES_DIR or a checkout
// beside this one), else "". Asks nothing of GitHub: `app open` runs on every morph. A copy is the user's: none.
std::string example_at(const fs::path& folder) { return paperboat::hub::example_at(folder); }

// Every example, <group>/<example>/example.toml, by id (that path). A pending one (not
// ready yet: `pending` says why) only when asked for.
std::vector<json> examples(const fs::path& root, bool pending) {
  std::vector<json> out;
  std::error_code ec;
  for (const auto& g : fs::directory_iterator(root, ec))
    for (const auto& x : fs::directory_iterator(g.path(), ec)) {
      const fs::path m = x.path() / "example.toml";
      if (x.path().filename().string().starts_with(".") || !fs::is_regular_file(m, ec)) continue;  // an install's .x.in or .x.old
      try {
        const toml::table t = toml::parse_file(m.string());
        if (!pending && t.contains("pending")) continue;
        const std::string kind = t["kind"].value_or(std::string());
        out.push_back({{"id", g.path().filename().string() + "/" + x.path().filename().string()},
                       {"app", t["app"].value_or(std::string())},
                       {"kind", kind},
                       {"name", t["name"].value_or(std::string())},
                       {"description", t["description"].value_or(std::string())},
                       {"path", x.path().string()}});
      } catch (const std::exception& e) {
        std::cerr << "paperboat: skipping " << m.string() << ": " << e.what() << "\n";
      }
    }
  std::ranges::sort(out, {}, [](const json& x) { return x["id"].get<std::string>(); });
  return out;
}

void set_writable(const fs::path& dir, bool writable);
std::vector<json> package_examples(bool pending);  // the installed packages' (below, by the record)
std::optional<json> index_example(const std::string& id);
int package_install(Args& a);

// Every example: the installed packages' and the loose ones' (<home>/examples, pb#296), then paperboat-examples' (until
// it is retired, P9) whose id no package's has: a group moved into its app's package wins. Each entry has `source`
// (package, local or examples), `package` and `version` (null but a package's), `root` and `cache`. paperboat-examples
// out of reach is said, not fatal, when packages have examples. Without `fetch`, the copy of it that is here, however old.
std::vector<json> every_example(bool refresh, bool pending, bool fetch = true) {
  std::vector<json> out = package_examples(pending);
  std::set<std::string> ids;
  for (const auto& x : out) ids.insert(x["id"].get<std::string>());
  try {
    const fs::path root = examples_root(refresh, fetch);
    for (auto& x : examples(root, pending))
      if (!ids.contains(x["id"].get<std::string>())) {
        x["source"] = "examples", x["package"] = nullptr, x["version"] = nullptr;
        x["root"] = root.string();
        out.push_back(std::move(x));
      }
  } catch (const Failure& e) {
    if (out.empty()) throw;
    std::cerr << "paperboat: " << e.what() << "\n";
  }
  std::ranges::sort(out, {}, [](const json& x) { return x["id"].get<std::string>(); });
  return out;
}

void print_examples(const json& out) {
  std::vector<std::vector<std::string>> rows;
  for (const auto& x : out)
    rows.push_back({x["id"], x["app"], x["name"],
                    x["source"] == "index" ? "(install " + x["package"].get<std::string>() + " " + x["version"].get<std::string>() + ") " + x["description"].get<std::string>()
                                           : x["description"].get<std::string>()});
  print_table({"EXAMPLE", "APP", "NAME", "DESCRIPTION"}, rows);
}

std::vector<json> index_examples();  // the examples of packages you don't have, from the indexes (below)

// --json: each with `root`, the folder its group is in (an app knows an example's folder by it, pb#85): for a package's,
// <home>/examples, so <root>/<package>/<example> is its folder and <package>/<example> its id, as for paperboat-examples.
// --index: then the examples of packages you don't have, as `example search --index` gives them (an app's Ctrl+K reads
// them all at once, pb#296).
int example_list(Args& a) {
  const std::string app = a.get("--app"), package = a.get("--package");
  json out = json::array();
  std::vector<json> all = every_example(a.has("--refresh"), false);
  if (a.has("--index"))
    for (auto& x : index_examples()) all.push_back(std::move(x));
  for (auto& x : all)
    if ((app.empty() || x["app"] == app) && (package.empty() || x["package"] == package)) out.push_back(std::move(x));
  if (a.json_out) return print_json(out), 0;
  if (out.empty())
    return std::cout << "No examples" << (app.empty() ? "" : " for " + app) << (package.empty() ? "" : " in package " + package) << " yet.\n", 0;
  print_examples(out);
  return 0;
}

// `example search <text> [--app <app>]`: the examples with every word of the text in their id, name, description, app or
// package, as `example list` gives them.

int example_search(Args& a) {
  // `--index` takes no value here: `example search --index lqr` is the text after it
  if (a.has("--index") && a.get("--index") != "1" && a.pos.empty()) a.pos = {a.get("--index")}, a.opt["--index"] = "1";
  const std::string text = lower(need_arg(a, "text to search for")), app = a.get("--app");
  std::vector<std::string> words;
  std::istringstream in(text);
  for (std::string w; in >> w;) words.push_back(w);
  json out = json::array();
  std::vector<json> all = every_example(false, false);
  if (a.has("--index"))
    for (auto& x : index_examples()) all.push_back(std::move(x));
  for (auto& x : all) {
    if (!app.empty() && x["app"] != app) continue;
    const std::string hay = lower(x["id"].get<std::string>() + " " + x["name"].get<std::string>() + " " + x["description"].get<std::string>() + " " +
                                  x["app"].get<std::string>() + " " + (x["package"].is_string() ? x["package"].get<std::string>() : ""));
    if (std::ranges::all_of(words, [&](const std::string& w) { return hay.find(w) != std::string::npos; })) out.push_back(std::move(x));
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "No example matches \"" << a.arg(0) << "\"\n", 0;
  std::vector<std::vector<std::string>> rows;
  print_examples(out);
  return 0;
}

// A copy of an example for the user to change; what a build or a run leaves (the examples' .gitignore folders)
// stays behind.
void copy_example(const fs::path& from, const fs::path& to) {
  const fs::path tmp = to.parent_path() / ("." + to.filename().string() + ".new");
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp);
  try {  // a copy that fails (a file it can't read) leaves no half of itself (review of #398)
    for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it) {
      const fs::path dest = tmp / fs::relative(it->path(), from);
      const std::string n = it->path().filename().string();
      if (it->is_symlink()) fs::copy_symlink(it->path(), dest);
      else if (!it->is_directory()) fs::copy_file(it->path(), dest);
      else if (n == "build" || n == "__pycache__" || n == ".venv" || n == ".git") it.disable_recursion_pending();
      else fs::create_directory(dest);
    }
    fs::rename(tmp, to);
  } catch (...) {
    fs::remove_all(tmp, ec);
    throw;
  }
}

// An example by id. One of a package you don't have, found in the indexes, is offered (pb#296, the owner's choice): in
// a terminal it asks, installs the package and goes on; with --json or no terminal it fails with the install command,
// for an app to offer (its `install`).
json find_example(Args& a, const std::string& id) {
  for (auto& x : every_example(false, true))
    if (x["id"] == id) return x;
  if (const auto offer = index_example(id)) {
    const std::string package = (*offer)["package"], version = (*offer)["version"], command = "paperboat package install " + package;
    const std::string what = id + " is an example in package " + package + " " + version + ", which isn't installed";
    if (a.json_out || !::isatty(0) || !::isatty(1)) {
      throw say("paperboat.msg.example-not-installed", {{"example", id}, {"package", package}, {"version", version}, {"command", command}}, 2,
                {{"install", {{"package", package}, {"version", version}, {"command", command}}}});
    }
    std::cout << what << ". Install it (" << (*offer)["addons"].get<int>() << " app packages) and open the example? [y/N] " << std::flush;
    std::string answer;
    if (!std::getline(std::cin, answer) || (answer != "y" && answer != "Y" && answer != "yes")) throw say("paperboat.msg.not-installed-install", {{"command", command}});
    Args install = a;
    install.pos = {package};
    install.opt.clear();
    for (const auto& c : registry())
      if (c.id == "package.install") install.cmd = &c;
    if (const int code = package_install(install); code != 0) throw say("paperboat.msg.package-not-installed", {{"package", package}}, code);
    for (auto& x : every_example(false, true))
      if (x["id"] == id) return x;
  }
  throw say("paperboat.msg.no-example", {{"example", id}}, 2);
}

std::set<std::string> example_kinds();  // (below)

// The versions of its app an installed example opens with (`host` on its [[addon]]); "" when it names none.
std::string example_host(const std::string& id) {
  const auto kinds = example_kinds();
  for (const auto& r : load_state())
    if (kinds.contains(r["kind"].value_or(std::string())) && r["name"].value_or(std::string()) == id) return r["host"].value_or(std::string());
  return "";
}

int with_report(Args& a, const Handler& run);  // (below)
const std::map<std::string, Handler>& handlers();  // (below)

// An example may name the versions of its app it opens with (`host`, pb#1254): looked at here, when it is opened, and
// nowhere else. When the app here isn't one of them it is got: on a terminal this asks and goes on; else it fails with
// what gets it (`needs_app`), for the Launcher or an app to offer.
void get_app_for(Args& a, const std::string& id, const std::string& name, const std::string& app) {
  const std::string host = example_host(id);
  if (host.empty()) return;
  const json i = installed(app);
  const std::string have = i.is_null() ? "" : i["version"].get<std::string>();
  if (!have.empty() && fits(have, host)) return;
  const std::string label = app_label(app), wanted = paperboat::needed(have.empty() ? "0.0.0" : have, host),
                    needs = wanted.empty() ? label : label + " " + wanted;
  if (!have.empty() && wanted.empty())  // newer than the range: never a step back
    throw say("paperboat.msg.example-app-newer", {{"example", id}, {"app", label}, {"range", host}, {"have", have}}, 2);
  if (!have.empty() && !i["from"].get<std::string>().empty())
    throw say("paperboat.msg.example-app-checkout", {{"example", id}, {"app", needs}, {"have", have}, {"folder", i["from"].get<std::string>()}}, 2);
  const auto next = index_app(app);
  const std::string action = have.empty() ? "install" : "update", command = "paperboat app " + action + " " + app;
  json offer = {{"app", app}, {"label", label}, {"needed", wanted}, {"have", have}, {"action", action}, {"example", name}, {"command", command}};
  if (next && !fits(next->version, host)) {
    if (next->held && fits(next->held->version, host)) {  // out, but it wants a newer Paperboat: that is named first
      offer["paperboat"] = paperboat::needed(PAPERBOAT_VERSION, next->held->paperboat);
      throw say("paperboat.msg.example-app-after-paperboat",
                {{"example", id}, {"app", needs}, {"paperboat", offer["paperboat"].get<std::string>()}, {"command", command}}, 2, {{"needs_app", offer}});
    }
    throw say("paperboat.msg.example-app-not-out", {{"example", id}, {"app", needs}}, 2);
  }
  if (a.json_out || !::isatty(0) || !::isatty(1)) {
    if (have.empty()) throw say("paperboat.msg.example-app-missing", {{"example", id}, {"app", needs}, {"command", command}}, 2, {{"needs_app", offer}});
    throw say("paperboat.msg.example-app-old", {{"example", id}, {"app", needs}, {"have", have}, {"command", command}}, 2, {{"needs_app", offer}});
  }
  // what the update would leave waiting is part of what is decided, so it is said before the question, and once
  const std::string leaves = have.empty() || !next ? "" : left_waiting_by(app, label, next->version);
  if (!leaves.empty()) std::cerr << "paperboat: " << leaves << "\n";
  std::cout << id << " opens with " << needs << (have.empty() ? ", which isn't installed. Install it" : ", and " + label + " " + have + " is installed. Update it")
            << " and open the example? [y/N] " << std::flush;
  std::string answer;
  if (!std::getline(std::cin, answer) || (answer != "y" && answer != "Y" && answer != "yes"))
    throw say(have.empty() ? "paperboat.msg.not-installed-install" : "paperboat.msg.not-updated-app", {{"command", command}});
  Args get = as_command(a, "app." + action, {app});
  if (!leaves.empty()) get.opt["asked"] = "1";
  {
    StdoutToStderr quiet;  // as the command itself: `example open` holds no lock and reports no change of its own
    if (const int code = with_report(get, handlers().at("app." + action)); code != 0) throw say("paperboat.msg.package-not-installed", {{"package", app}}, code);
  }
  if (const json now = installed(app); now.is_null() || !fits(now["version"].get<std::string>(), host))
    throw say("paperboat.msg.example-app-not-out", {{"example", id}, {"app", needs}}, 2);
}

// An installed example's folder opened as a folder (`app open`, and another app morphing onto it) is the example
// opened: the same, for its own app.
void get_app_for_folder(Args& a, const std::string& example, const std::string& app) {
  for (const auto& x : package_examples(false))
    if (x["id"] == example && x["app"] == app) get_app_for(a, example, x["name"], app);
}

// A folder named by --to, absolute.
fs::path to_folder(Args& a) {
  if (!a.has("--to")) throw say("paperboat.msg.to-missing", {}, 2);
  const fs::path to = fs::absolute(a.get("--to")).lexically_normal();
  if (!fs::is_directory(to)) throw say("paperboat.msg.not-a-folder", {{"path", to.string()}}, 2);
  return to;
}

std::string url_escape(const std::string& v) {
  std::string out;
  for (const char ch : v)
    if (const auto c = static_cast<unsigned char>(ch); std::isalnum(c) || std::strchr("-_.~/", c)) out += static_cast<char>(c);
    else out += '%', out += "0123456789ABCDEF"[c >> 4], out += "0123456789ABCDEF"[c & 15];
  return out;
}

// Open an example where it is (its checkout, or the cache) in its app. The page is told it is one, by its URL:
// ?example=<id>&name=<name> and &to=<folder> (where its Copy puts it: --to, the folder the user opened it from), so it
// shows the kit's ExampleBanner (pb#75).
int example_open(Args& a) {
  json ex = find_example(a, need_arg(a, "example"));
  const std::string without = wait_for_update(a, ex["app"].get<std::string>());
  get_app_for(a, ex["id"], ex["name"], ex["app"]);
  std::string query = "?example=" + url_escape(ex["id"]) + "&name=" + url_escape(ex["name"]);
  if (a.has("--to")) query += "&to=" + url_escape(to_folder(a).string());
  bool fresh = false;
  ex["session"] = open_app(a, ex["app"], ex["path"].get<std::string>(), fresh, query, ex["id"].get<std::string>());
  ex["url"] = ex["session"]["url"].get<std::string>() + query;
  if (!without.empty()) ex["warning"] = without;
  if (a.json_out) return print_json(ex), 0;
  std::cout << ex["path"].get<std::string>() << "\n";
  return 0;
}

// Copy an example into <folder>/<its folder's name> (never over a folder there), printing that path; --open: then
// open the copy in its app.
int example_copy(Args& a) {
  json ex = find_example(a, need_arg(a, "example"));
  const fs::path from = ex["path"].get<std::string>(), to = to_folder(a) / from.filename();
  if (fs::exists(to)) throw say("paperboat.msg.folder-taken", {{"folder", to.string()}}, 2);
  std::string without;
  if (a.has("--open")) {  // before the copy: one that can't open leaves nothing
    without = wait_for_update(a, ex["app"].get<std::string>());
    get_app_for(a, ex["id"], ex["name"], ex["app"]);
  }
  copy_example(from, to);
  set_writable(to, true);  // yours to change, though a package's installed example is read-only (pb#296)
  ex["path"] = to.string();
  bool fresh = false;
  if (a.has("--open")) ex["session"] = open_app(a, ex["app"], to, fresh);
  if (!without.empty()) ex["warning"] = without;
  if (a.json_out) return print_json(ex), 0;
  std::cout << to.string() << "\n";
  return 0;
}

// ── `example check` (pb#296): paperboat-examples' golden harness (its golden.py and docs/golden.md), moved into
// paperboat with example.toml. Each [[check]] runs an example headless and compares its results with the golden file
// beside it, within tolerances: ok, FAIL, skip (a tool or an app it names is missing here) or pending. ──

using ojson = nlohmann::ordered_json;  // a golden file keeps its results in their order, so a diff shows which one moved

struct CheckSkip : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// A command's words: {dir} is the check's folder, {example} the example's, {repo} the folder its group is in (where
// paperboat-examples' tools/ are); any other {<app>} is that app's folder: $<APP>_DIR, else the installed app's.
// A folder cmake can take: a project (CMakeLists.txt) or a package's config (<Name>Config.cmake, <name>-config.cmake).
bool cmake_reads(const fs::path& dir) {
  std::error_code ec;
  if (fs::is_regular_file(dir / "CMakeLists.txt", ec)) return true;
  for (const auto& f : fs::directory_iterator(dir, ec))
    if (const std::string n = f.path().filename().string(); n.ends_with("Config.cmake") || n.ends_with("-config.cmake")) return true;
  return false;
}

std::vector<std::string> fill_words(const toml::array& words, const fs::path& cwd, const fs::path& example, const fs::path& repo) {
  std::vector<std::string> out;
  static const std::regex kPlace(R"(\{([a-z][a-z0-9-]*)\})");
  // the program the words run: a folder of an app's given to cmake must be what cmake reads (QA of 0.6.0, N7)
  const bool cmake = words.size() > 0 && fs::path(words[0].value_or(std::string())).filename() == "cmake";
  for (const auto& w : words) {
    std::string word = w.value_or(std::string()), done;
    std::smatch m;
    while (std::regex_search(word, m, kPlace)) {
      const std::string name = m[1].str();
      std::string place;
      if (name == "dir") place = cwd.string();
      else if (name == "example") place = example.string();
      else if (name == "repo") place = repo.string();
      else {
        std::string env = name;
        for (auto& c : env) c = c == '-' ? '_' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const char* d = std::getenv((env + "_DIR").c_str());
        std::error_code ec;
        place = d && *d ? d : fs::is_directory(app_dir(name), ec) ? fs::canonical(app_dir(name), ec).string()
                                                                  : "";
        if (place.empty() || !fs::is_directory(place, ec)) throw CheckSkip("no " + name + " here (install it, or set $" + env + "_DIR to a checkout)");
        // a path in it that this one hasn't (QA of 0.6.0, N7: a checkout's engine/, which a release leaves out): said, never
        // a build against a folder that isn't there
        if (const std::string rest = m.suffix().str(); rest.starts_with('/')) {
          const auto end = rest.find_first_of("{ ;:,", 1);
          const std::string sub = rest.substr(1, end == std::string::npos ? std::string::npos : end - 1);
          if (!sub.empty() && !fs::exists(fs::path(place) / sub, ec))
            throw CheckSkip(place + " has no " + sub + " (a checkout of " + name + " has: set $" + env + "_DIR to one)");
          // there, but not what cmake reads: a release's engine/ holds only toolkit/, a checkout's is the engine's CMake
          // project (QA of 0.6.0, N7, the recheck). A project has a CMakeLists.txt, a package a <Name>Config.cmake
          if (const fs::path dir = fs::path(place) / sub; cmake && !sub.empty() && fs::is_directory(dir, ec) && !cmake_reads(dir))
            throw CheckSkip(dir.string() + " isn't a CMake project (no CMakeLists.txt; a checkout of " + name + " has one: set $" + env + "_DIR to it)");
        }
      }
      done += m.prefix().str() + place;
      word = m.suffix().str();
    }
    out.push_back(done + word);
  }
  return out;
}

ProcessResult run_step(const std::vector<std::string>& cmd, const fs::path& cwd, double timeout) {
  const auto r = ProcessRunner::run_sync(cmd, cwd, {}, std::chrono::milliseconds(static_cast<long long>(timeout * 1000)));
  if (!r.ok()) {
    std::string words, tail = r.stderr_text.empty() ? r.stdout_text : r.stderr_text;
    for (const auto& w : cmd) words += (words.empty() ? "" : " ") + w;
    while (!tail.empty() && std::isspace(static_cast<unsigned char>(tail.back()))) tail.pop_back();
    if (tail.size() > 600) tail = tail.substr(tail.size() - 600);
    throw std::runtime_error(words + (r.timed_out ? " timed out" : " exited " + std::to_string(r.exit_code)) + (tail.empty() ? "" : "\n" + tail));
  }
  return r;
}

// A station's --run: protocol messages as JSON lines, ending with run.finished.
ojson read_simplicial(const std::string& out) {
  std::vector<ojson> msgs;
  std::istringstream in(out);
  for (std::string line; std::getline(in, line);)
    if (line.starts_with("{")) msgs.push_back(ojson::parse(line, nullptr, false));
  if (msgs.empty() || !msgs.back().is_object() || msgs.back().value("type", "") != "run.finished") throw std::runtime_error("no run.finished in the output");
  ojson signals = ojson::object(), logs = ojson::array();
  for (const auto& m : msgs) {
    if (!m.is_object()) continue;
    if (m.value("type", "") == "signal" && m.contains("v") && m["v"].is_number() && m.contains("node")) signals[m["node"].get<std::string>()] = m["v"];
    if (m.value("type", "") == "log" && m.contains("text")) logs.push_back(m["text"]);
  }
  return {{"status", msgs.back().value("status", ojson())}, {"signals", signals}, {"logs", logs}};
}

// One CSV row's fields: a field may be "quoted", with "" for a quote.
std::vector<std::string> csv_fields(const std::string& line) {
  std::vector<std::string> out(1);
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted && c == '"' && i + 1 < line.size() && line[i + 1] == '"') out.back() += '"', ++i;
    else if (c == '"') quoted = !quoted;
    else if (c == ',' && !quoted) out.emplace_back();
    else if (c != '\r') out.back() += c;
  }
  return out;
}

// A CSV with a header row (OpenModelica's <Model>_res.csv): the named columns, each a list of numbers.
ojson read_table(const fs::path& file, std::vector<std::string> names) {
  std::ifstream in(file);
  std::string line;
  if (!in || !std::getline(in, line)) throw std::runtime_error(file.filename().string() + " has no rows");
  const auto head = csv_fields(line);
  std::vector<std::vector<std::string>> rows;
  while (std::getline(in, line))
    if (!line.empty()) rows.push_back(csv_fields(line));
  if (rows.empty()) throw std::runtime_error(file.filename().string() + " has no rows");
  if (names.empty()) names = head;
  std::string missing;
  for (const auto& n : names)
    if (std::ranges::find(head, n) == head.end()) missing += (missing.empty() ? "" : ", ") + n;
  if (!missing.empty()) throw std::runtime_error(file.filename().string() + " has no column " + missing);
  ojson out = ojson::object();
  for (const auto& n : names) {
    const auto col = static_cast<std::size_t>(std::ranges::find(head, n) - head.begin());
    ojson values = ojson::array();
    for (const auto& r : rows) values.push_back(col < r.size() ? std::stod(r[col]) : 0.0);
    out[n] = values;
  }
  return out;
}

ojson toml_json(const toml::table& t) {
  std::ostringstream o;
  o << toml::json_formatter{t};
  return ojson::parse(o.str());
}

// JSON or TOML of named results (a script's saved results, a hub's results.toml, what a --json command prints).
ojson read_data(const std::string& text, bool is_toml, const std::vector<std::string>& names) {
  const ojson data = is_toml ? toml_json(toml::parse(text)) : ojson::parse(text);
  if (names.empty()) return data;
  ojson out = ojson::object();
  for (const auto& n : names) {
    if (!data.contains(n)) throw std::runtime_error("no result " + n + " in what the run wrote");
    out[n] = data[n];
  }
  return out;
}

// Python's math.isclose: within atol, or rtol of the larger.
bool close_to(const ojson& got, const ojson& want, double atol, double rtol) {
  if (want.is_array()) {
    if (!got.is_array() || got.size() != want.size()) return false;
    for (std::size_t i = 0; i < want.size(); ++i)
      if (!close_to(got[i], want[i], atol, rtol)) return false;
    return true;
  }
  if (want.is_number() && !want.is_boolean()) {
    if (!got.is_number() || got.is_boolean()) return false;
    const double g = got.get<double>(), w = want.get<double>();
    return g == w || std::abs(g - w) <= std::max(rtol * std::max(std::abs(g), std::abs(w)), atol);
  }
  return got == want;
}

std::string shown(const ojson& v) { return v.is_string() ? v.get<std::string>() : v.dump(); }

std::vector<std::string> compare_results(const ojson& got, const ojson& want, const toml::table& check) {
  const double atol = check["atol"].value_or(1e-9), rtol = check["rtol"].value_or(0.0);
  std::vector<std::string> problems;
  for (const auto& [name, value] : want.items()) {
    if (!got.contains(name)) {
      problems.push_back("no result " + name);
      continue;
    }
    const double t = check["tol"][name].value_or(atol);
    const ojson& g = got[name];
    if (close_to(g, value, t, rtol)) continue;
    if (value.is_array() && g.is_array() && g.size() == value.size()) {
      for (std::size_t i = 0; i < value.size(); ++i)
        if (!close_to(g[i], value[i], t, rtol)) {
          problems.push_back(name + "[" + std::to_string(i) + "] = " + shown(g[i]) + ", expected " + shown(value[i]));
          break;
        }
    } else if (value.is_array()) {
      problems.push_back(name + " = " + std::to_string(g.is_array() ? g.size() : 1) + " values, expected " + std::to_string(value.size()));
    } else {
      problems.push_back(name + " = " + shown(g) + ", expected " + shown(value));
    }
  }
  return problems;
}

std::string fmt_g(double v, int digits = 6) {
  std::ostringstream o;
  o << std::setprecision(digits) << v;
  return o.str();
}

// expected.json, as Simplicial's own `check` reads it: {"status", "signals": {node: value | [value, tolerance]},
// "logs": [a substring of a log line]}.
std::vector<std::string> compare_simplicial(const ojson& got, const ojson& want) {
  std::vector<std::string> problems;
  const ojson status = want.value("status", ojson("done"));
  if (got["status"] != status) problems.push_back("status " + shown(got["status"]) + ", expected " + shown(status));
  const ojson signals = want.value("signals", ojson::object());
  for (const auto& [node, w] : signals.items()) {
    const double value = w.is_array() ? w[0].get<double>() : w.get<double>(), tol = w.is_array() ? w[1].get<double>() : 1e-9;
    if (!got["signals"].contains(node)) problems.push_back("no signal from " + node);
    else if (const double g = got["signals"][node].get<double>(); std::abs(g - value) > tol)
      problems.push_back(node + " = " + fmt_g(g) + ", expected " + fmt_g(value) + " ± " + fmt_g(tol));
  }
  for (const auto& text : want.value("logs", ojson::array()))
    if (std::ranges::none_of(got["logs"], [&](const ojson& l) { return l.get<std::string>().find(text.get<std::string>()) != std::string::npos; }))
      problems.push_back("no log line contains '" + text.get<std::string>() + "'");
  return problems;
}

// --update of an expected.json: the new values, each signal keeping its tolerance; status and log lines as written.
ojson update_simplicial(const ojson& got, ojson want) {
  if (want.contains("signals"))
    for (auto& [node, w] : want["signals"].items())
      if (got["signals"].contains(node)) {  // as the run gave it: a rounded one could miss its own tolerance
        const ojson& v = got["signals"][node];
        w = w.is_array() ? ojson::array({v, w[1]}) : v;
      }
  return want;
}

// JSON with one result per line (a list stays on its line), so a diff shows which one moved.
// One value on one line as Python's json.dumps writes it (", " and ": "), so a file golden.py wrote doesn't churn.
std::string dump_line(const ojson& v) {
  std::string out;
  if (v.is_array()) {
    for (const auto& x : v) out += (out.empty() ? "" : ", ") + dump_line(x);
    return "[" + out + "]";
  }
  if (v.is_object()) {
    for (const auto& [k, x] : v.items()) out += (out.empty() ? "" : ", ") + ojson(k).dump(-1, ' ', false) + ": " + dump_line(x);
    return "{" + out + "}";
  }
  return v.dump(-1, ' ', false);
}

std::string dump_results(const ojson& v, const std::string& indent = "") {
  if (!v.is_object() || v.empty()) return dump_line(v);
  const std::string inner = indent + "  ";
  std::string out = "{\n";
  bool first = true;
  for (const auto& [k, x] : v.items()) out += (first ? "" : ",\n") + inner + ojson(k).dump() + ": " + dump_results(x, inner), first = false;
  return out + "\n" + indent + "}";
}

// A check's dir, file and golden: a path inside the example, never absolute, from ~, with a \ or with a .. part, so
// neither a run nor --update reaches outside it (review of #401)
std::string confined(const toml::table& check, const char* key, const std::string& fallback) {
  const std::string v = check[key].value_or(fallback);
  const fs::path p(v);
  bool bad = p.has_root_name() || p.has_root_directory() || v.starts_with('~') || v.find('\\') != std::string::npos;
  for (const auto& part : p) bad = bad || part == "..";
  if (bad) throw std::runtime_error(std::string(key) + " = \"" + v + "\" isn't a path inside the example (relative, no ..)");
  return v;
}

std::vector<std::string> run_golden_check(const fs::path& example, const fs::path& repo, const toml::table& check, bool update) {
  if (const auto* req = check["requires"].as_array())
    for (const auto& t : *req)
      if (paperboat::which(t.value_or(std::string())).empty()) throw CheckSkip("needs " + t.value_or(std::string()));
  const fs::path cwd = example / confined(check, "dir", ".");
  const std::string file = confined(check, "file", ""), golden_name = confined(check, "golden", "");
  const double timeout = check["timeout"].value_or(600.0);
  if (const auto* build = check["build"].as_array())
    for (const auto& step : *build)
      if (const auto* words = step.as_array()) run_step(fill_words(*words, cwd, example, repo), cwd, timeout);
  const auto* run = check["run"].as_array();
  if (!run) throw std::runtime_error("no run = [command …]");
  const auto r = run_step(fill_words(*run, cwd, example, repo), cwd, timeout);
  const std::string kind = check["output"].value_or(std::string());
  std::vector<std::string> names;
  if (const auto* v = check["vars"].as_array())
    for (const auto& n : *v) names.push_back(n.value_or(std::string()));
  if (kind == "exit") return {};
  ojson got;
  const auto slurp_file = [&](const std::string& f) {
    std::ifstream in(cwd / f);
    if (!in) throw std::runtime_error("the run wrote no " + f);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  if (kind == "simplicial") got = read_simplicial(r.stdout_text);
  else if (kind == "csv") got = read_table(cwd / file, names);
  else if (kind == "json" || kind == "toml") got = read_data(check.contains("file") ? slurp_file(file) : r.stdout_text, kind == "toml", names);
  else throw std::runtime_error("unknown output '" + kind + "' (simplicial, csv, json, toml, exit)");
  const fs::path golden = example / golden_name;
  if (update) {
    if (kind == "simplicial") {
      if (std::error_code no; fs::is_regular_file(golden, no)) {
        std::ifstream in(golden);
        got = update_simplicial(got, ojson::parse(std::string(std::istreambuf_iterator<char>(in), {})));
      } else {
        got.erase("logs");  // a new one: the status and every signal; which log lines matter is for its author to say
      }
    }
    write_whole(golden, dump_results(got) + "\n");
    return {};
  }
  std::error_code ec;
  if (!fs::is_regular_file(golden, ec)) return {"no golden file " + golden_name + " (run with --update)"};
  std::ifstream in(golden);
  const ojson want = ojson::parse(std::string(std::istreambuf_iterator<char>(in), {}));
  return kind == "simplicial" ? compare_simplicial(got, want) : compare_results(got, want, check);
}

// The examples a word names: an example's folder, a folder of them (build/ and node_modules/ left out), or an id.
struct NamedExample {
  std::string name;
  fs::path dir;
  bool source = false;  // a folder given by its path (a checkout: run in place, --update writes there); else an installed or cached one
  bool operator==(const NamedExample&) const = default;
};

std::vector<NamedExample> examples_named(Args& a) {
  std::vector<NamedExample> out;
  std::optional<std::vector<json>> all;
  const auto every = [&]() -> std::vector<json>& {
    if (!all) all = every_example(false, true);
    return *all;
  };
  std::error_code ec;
  for (const auto& w : a.pos) {
    const fs::path p = fs::absolute(w).lexically_normal();
    if (fs::is_regular_file(p / "example.toml", ec)) {
      out.push_back({p.string(), p, true});
    } else if (fs::is_directory(p, ec)) {
      for (auto it = fs::recursive_directory_iterator(p, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const std::string n = it->path().filename().string();
        if (it->is_directory() && (n == "build" || n == "node_modules" || n.starts_with("."))) it.disable_recursion_pending();
        else if (n == "example.toml" && it->is_regular_file()) out.push_back({it->path().parent_path().lexically_relative(p).generic_string(), it->path().parent_path(), true});
      }
    } else {
      const auto x = std::ranges::find_if(every(), [&](const json& e) { return e["id"] == w; });
      if (x == every().end()) throw say("paperboat.msg.no-example-where", {{"example", w}}, 2);
      out.push_back({w, fs::path((*x)["path"].get<std::string>()), false});
    }
  }
  if (a.has("--package")) {
    std::size_t n = 0;
    for (const auto& x : every())
      if (x["package"] == a.get("--package")) out.push_back({x["id"].get<std::string>(), fs::path(x["path"].get<std::string>()), false}), ++n;
    if (n == 0) throw say("paperboat.msg.package-no-examples", {{"package", a.get("--package")}}, 2);
  }
  if (out.empty() && a.pos.empty() && !a.has("--package")) throw say("paperboat.msg.which", {{"what", "examples"}, {"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  std::ranges::sort(out, {}, [](const NamedExample& x) { return x.name; });
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

// `example check <id>|<folder>… [--list] [--update] [--strict] [--package <name>]`: each check prints ok, FAIL, skip
// or pending; a skip fails too with --strict (a CI with its tools). Exit 1 when one failed.
int example_check(Args& a) {
  const bool update = a.has("--update"), strict = a.has("--strict"), listing = a.has("--list");
  std::map<std::string, int> counts;
  json rows = json::array();
  const auto report = [&](const std::string& status, const std::string& label, const std::vector<std::string>& problems, const std::string& note = "") {
    ++counts[status];
    rows.push_back({{"example", label}, {"status", status}, {"problems", problems}});
    if (a.json_out) return;
    std::cout << std::left << std::setw(7) << status << " " << label << note;
    for (const auto& p : problems) std::cout << "\n        " << p;
    std::cout << std::endl;
  };
  for (const auto& named : examples_named(a)) {
    const std::string& name = named.name;
    // an installed or cached example is read-only and never changed: its checks run in a scratch copy, and its golden
    // files are updated where it comes from (its package's source), never here
    if (update && !named.source) {
      report("FAIL", name, {"--update writes golden files: name the example's own folder (its package's source), not its id"});
      continue;
    }
    struct Scratch {
      fs::path p;
      ~Scratch() {
        std::error_code e;
        if (!p.empty()) fs::remove_all(p, e);
      }
    } scratch;
    fs::path dir = named.dir;
    if (!named.source && !listing) {
      // always a new folder of our own, never one (or a link) someone made first at a name they could guess (review of #401)
      std::string made = (fs::temp_directory_path() / "paperboat-check-XXXXXX").string();
      if (!::mkdtemp(made.data())) throw say("paperboat.msg.no-scratch", {{"error", std::strerror(errno)}});
      scratch.p = made;
      copy_example(named.dir, scratch.p / named.dir.filename());
      dir = scratch.p / named.dir.filename();
      set_writable(dir, true);
    }
    toml::table m;
    try {
      m = toml::parse_file((dir / "example.toml").string());
    } catch (const std::exception& e) {
      report("FAIL", name, {std::string("example.toml: ") + e.what()});
      continue;
    }
    std::vector<std::string> missing;
    for (const char* k : {"kind", "app", "name", "description"})
      if (!m.contains(k)) missing.emplace_back(k);
    if (!missing.empty()) {
      std::string list;
      for (const auto& k : missing) list += (list.empty() ? "" : ", ") + k;
      report("FAIL", name, {"example.toml needs " + list});
      continue;
    }
    if (listing) {
      if (a.json_out) rows.push_back({{"example", name}, {"app", m["app"].value_or(std::string())}, {"name", m["name"].value_or(std::string())}, {"description", m["description"].value_or(std::string())}, {"pending", m.contains("pending")}});
      else std::cout << std::left << std::setw(10) << m["app"].value_or(std::string()) << " " << name << ": " << m["name"].value_or(std::string()) << " · "
                     << m["description"].value_or(std::string()) << (m.contains("pending") ? " (pending)" : "") << "\n";
      continue;
    }
    if (m.contains("pending")) {
      report("pending", name, {m["pending"].value_or(std::string())});
      continue;
    }
    const auto* checks = m["check"].as_array();
    if (!checks || checks->empty()) {
      report("FAIL", name, {"no [[check]] and not pending"});
      continue;
    }
    for (const auto& c : *checks) {
      const auto* check = c.as_table();
      if (!check) continue;
      const std::string label = checks->size() > 1 ? name + " " + (*check)["name"].value_or(std::string()) : name;
      if (check->contains("pending")) {
        report("pending", label, {(*check)["pending"].value_or(std::string())});
        continue;
      }
      std::string status = "ok";
      std::vector<std::string> problems;
      try {
        problems = run_golden_check(dir, named.dir.parent_path().parent_path(), *check, update);
        if (!problems.empty()) status = "FAIL";
      } catch (const CheckSkip& e) {
        status = strict ? "FAIL" : "skip", problems = {e.what()};
      } catch (const std::exception& e) {
        status = "FAIL", problems = {e.what()};
      }
      report(status, label, problems, update && status == "ok" ? " (golden updated)" : "");
    }
  }
  if (listing) return a.json_out ? (print_json(rows), 0) : 0;
  if (a.json_out) {
    print_json({{"checks", rows}, {"counts", counts}});
  } else {
    std::string sum;
    for (const char* k : {"ok", "FAIL", "skip", "pending"})
      if (counts[k]) sum += (sum.empty() ? "" : ", ") + std::to_string(counts[k]) + " " + k;
    std::cout << (sum.empty() ? "no examples" : sum) << "\n";
  }
  return counts["FAIL"] ? 1 : 0;
}

int runtime_list(Args& a) {
  ControlClient& c = daemon(a);
  const json r = c.call("runtimes.list");
  if (a.json_out) return print_json(r), 0;
  const json ps = c.call("ps");
  std::vector<std::vector<std::string>> rows;
  for (const auto& rt : r["runtimes"]) {
    std::string modes, where;
    for (const auto& m : rt["modes"]) modes += (modes.empty() ? "" : ",") + m.get<std::string>();
    // where a session runs it: the first in the order that can (podman's stopped machine is started for it), not every
    // one that could
    if (const std::string b = where_it_runs(r, rt); !b.empty()) {
      const json& s = rt["backends"][b];
      where = b;
      if (s.value("starts_machine", false)) where += " (starts its machine" + std::string(s.value("ready", false) ? ")" : ", pulls when needed)");
      else if (!s.value("ready", false)) where += " (pulls when needed)";
    }
    const auto running = std::ranges::count_if(ps, [&](const json& l) { return l["runtime"] == rt["id"]; });
    rows.push_back({rt["id"], modes, where.empty() ? "-" : where, running ? std::to_string(running) + " running" : ""});
  }
  print_table({"RUNTIME", "MODES", "WHERE", "RUNNING"}, rows);
  std::cout << "\n";
  for (const auto& b : r["backends"]) {
    std::cout << (b["available"].get<bool>() ? "✓ " : "  ") << b["name"].get<std::string>() << "  " << b["detail"].get<std::string>()
              << (b.value("vm", "").empty() ? "" : ", in " + b.value("vm", "")) << (b["rootless"].get<bool>() ? ", rootless" : "")
              << (b["selinux"].get<bool>() ? ", SELinux" : "") << "\n";
    // an engine that is installed but can't run is named with its error, never skipped silently (paperboat#1)
    if (!b.value("reason", "").empty()) std::cout << "     " << b.value("reason", "") << "\n";
    if (b.contains("machine"))
      std::cout << "     its machine " << b["machine"].value("name", "") << " was started by paperboatd; it stops when paperboatd exits idle\n";
  }
  for (const auto& e : r["errors"]) std::cerr << "skipped: " << e.get<std::string>() << "\n";
  return 0;
}

// paperboat runtime machine init: podman's machine, made when the user asks (paperboat#1): its download shown as it goes
int runtime_machine(Args& a) {
  if (a.arg(0) != "init") throw say("paperboat.msg.which", {{"what", "machine command"}, {"command", "runtime machine"}, {"args", "init"}}, 2);
  ControlClient& c = daemon(a);
  c.on_event = [&a](const json& e) {
    if (e["event"] != "machine.progress") return true;
    if (a.json_out) console::progress("machine", e["line"].get<std::string>());
    else {
      const console::Progress one("machine");
      std::cerr << e["line"].get<std::string>() << "\n";
    }
    return true;
  };
  const json r = c.call("machine.init", json::object());
  if (a.json_out) return print_json(r), 0;
  std::cout << (r.value("made", false) ? "made " : "already made: ") << r.value("engine", "") << "'s machine " << r.value("machine", "") << "\n";
  return 0;
}

int runtime_pull(Args& a) {
  if (a.arg(0).empty()) throw say("paperboat.msg.which", {{"what", "runtime"}, {"command", "runtime pull"}, {"args", "<runtime>"}}, 2);
  ControlClient& c = daemon(a);
  if (!a.json_out) c.call("subscribe");  // the machine's start, before the pull
  c.on_event = [&a](const json& e) {
    if (e["event"] == "pull.progress") {
      if (a.json_out) console::progress("pull", e["line"].get<std::string>());
      else {
        const console::Progress one("pull");
        std::cerr << e["line"].get<std::string>() << "\n";
      }
    }
    say_engine(e, a);
    return true;
  };
  json args = {{"runtime", a.arg(0)}};
  if (a.has("--backend")) args["backend"] = a.get("--backend");
  const json r = c.call("pull", args);
  if (a.json_out) return print_json(r), 0;
  if (r.value("backend", "") == "native")  // natively nothing is pulled: its program is the host's (a Mac's sessions, pb#1)
    std::cout << r["runtime"].get<std::string>() << " runs natively here: no image to pull\n";
  else std::cout << "pulled " << r["runtime"].get<std::string>() << " (" << r["image"].get<std::string>() << ")\n";
  return 0;
}

// A C++ station's module (pb#300): station.wasm and station.wasm.json, built from the station's sources as they are in
// an exec lease of the build image (runtimes/wasm-build): a copy of main.cpp and domain/ read-only, the output folder
// its work, no network, and no other host folder (its [mounts] only).
// Container only: with no podman or docker it refuses, saying so (the owner, 2026-12-06: never a .pst without one).
constexpr const char* kBuildRuntime = "wasm-build";
std::string tail_of(const std::string& out);

// The optional toolkits a C++ station's module links (pb#392), as the build image carries them ([toolkits] in its
// runtime.toml): those its station.toml (`toolkits` or `toolkit`, a name or a list), toolkit_requirements.toml
// (`toolkits`, as names or {name}, and `required`) and descriptor (`import`, a block's or object's `use = "<toolkit>/…"`)
// name, as Simplicial reads them, with the toolkits they need, sorted by name. A name the image doesn't carry is
// missing if the toolkit registry has it, and the station can't have a module until the image carries it (Simplicial
// starts it natively meanwhile, saying why). Else, in the descriptor, it is a built-in package (board, signal, …); in
// station.toml or toolkit_requirements.toml, which name toolkits, it is no toolkit at all: refused, with those known.
struct StationToolkit {
  std::string name;
  Manifest::Toolkit kit;
};
struct StationToolkits {
  std::vector<StationToolkit> linked;
  std::vector<std::string> missing;  // optional toolkits it names that the image doesn't carry
  std::string carried;               // what the image carries, for the message
  std::string digest;                // the image's digest (pinned), "" when not
};
bool path_within(const fs::path& inner, const fs::path& outer);
StationToolkits station_toolkits(const fs::path& station) {
  const Catalog catalog = default_catalog();
  const Manifest* image = catalog.resolve(kBuildRuntime);
  const std::map<std::string, Manifest::Toolkit> none;
  const auto& carried = image ? image->toolkits : none;
  std::vector<std::string> named, declared;  // declared: those station.toml and toolkit_requirements.toml name
  bool declaring = false;
  const auto add = [&](const std::string& n) {
    // __all__ (Simplicial's: every installed toolkit's blocks in the palette) and the base toolkit link nothing
    if (n.empty() || n == "__all__" || n == "builtin" || n == "base") return;
    if (std::ranges::find(named, n) == named.end()) named.push_back(n);
    if (declaring && std::ranges::find(declared, n) == declared.end()) declared.push_back(n);
  };
  // the station's own files, never one outside its folder: not through a link out of it, nor by a name that leaves it
  const auto read = [&](const fs::path& rel) -> toml::table {
    if (const fs::path link = paths::link_out(station, rel); !link.empty())
      throw say("paperboat.msg.source-leads-out", {{"file", link.generic_string()}}, 2);
    const fs::path f = station / rel;
    std::error_code ec, own_ec;
    const fs::path real = fs::weakly_canonical(f, ec), own = fs::canonical(station, own_ec);
    if (!ec && !own_ec && !path_within(real, own)) throw say("paperboat.msg.outside-station", {{"file", rel.generic_string()}}, 2);
    if (!fs::is_regular_file(f, ec)) return {};
    try {
      return toml::parse_file(f.string());
    } catch (const toml::parse_error& e) {
      throw say("paperboat.msg.bad-toml", {{"file", f.string()}, {"error", std::string(e.description())}}, 2);
    }
  };
  const auto names = [&](const toml::node* n) {
    if (const auto* arr = n ? n->as_array() : nullptr) {
      for (const auto& x : *arr) {
        if (const auto v = x.value<std::string>()) add(*v);
        else if (const auto* t = x.as_table()) add((*t)["name"].value_or(std::string()));
      }
    } else if (const auto v = n ? n->value<std::string>() : std::nullopt) {
      add(*v);
    }
  };
  declaring = true;
  const toml::table manifest = read("station.toml");
  names(manifest["station"]["toolkits"].node());
  names(manifest["station"]["toolkit"].node());
  const toml::table reqs = read("toolkit_requirements.toml");
  names(reqs.get("toolkits"));
  names(reqs.get("required"));
  declaring = false;
  const toml::table descriptor = read(manifest["station"]["descriptor"].value_or(std::string("descriptor.toml")));
  names(descriptor.get("import"));
  for (const char* section : {"blocks", "objects"})
    if (const auto* arr = descriptor[section].as_array())
      for (const auto& x : *arr)
        if (const auto* t = x.as_table()) {
          const std::string use = (*t)["use"].value_or(std::string());
          if (const auto slash = use.find('/'); slash != std::string::npos) add(use.substr(0, slash));
        }
  StationToolkits result;
  if (image) result.digest = image->image_digest;
  for (const auto& [k, v] : carried) result.carried += (result.carried.empty() ? "" : ", ") + k;
  std::vector<std::string> todo, other;
  for (const auto& n : named) (carried.contains(n) ? todo : other).push_back(n);
  // A name the image doesn't carry: an optional toolkit (missing) if an index lists it, else built in (a block's `use`)
  // or, named by the station, a typo. The indexes only as their copies here: Simplicial asks at every Start, which never
  // waits on a fetch. With no copy to read, an installed or named toolkit counts as missing, never as a typo.
  if (!other.empty()) {
    bool none_read = false;
    const json index = index_toolkits(false, &none_read);
    const std::vector<std::string> here = none_read ? installed_toolkits() : std::vector<std::string>{};
    for (const auto& n : other) {
      const bool by_name = std::ranges::find(declared, n) != declared.end();
      if (index.contains(n) || (none_read && (by_name || std::ranges::find(here, n) != here.end()))) result.missing.push_back(n);
      else if (by_name) {
        std::set<std::string> all = {"base"};
        for (const auto& [k, v] : carried) all.insert(k);
        for (const auto& [k, v] : index.items()) all.insert(k);
        std::string list;
        for (const auto& k : all) list += (list.empty() ? "" : ", ") + k;
        throw say("paperboat.msg.unknown-toolkit", {{"station", station.filename().string()}, {"toolkit", n}, {"known", list}}, 2);
      }
    }
  }
  std::ranges::sort(result.missing);
  std::map<std::string, Manifest::Toolkit> out;
  while (!todo.empty()) {
    const std::string n = todo.back();
    todo.pop_back();
    if (out.contains(n)) continue;
    const auto& kit = carried.at(n);
    out.emplace(n, kit);
    for (const auto& need : kit.needs) todo.push_back(need);
  }
  for (const auto& [n, kit] : out) result.linked.push_back({n, kit});
  return result;
}

Failure missing_toolkits(const fs::path& station, const StationToolkits& kits) {
  std::string names;
  for (const auto& n : kits.missing) names += (names.empty() ? "the " : ", ") + n;
  return say("paperboat.msg.toolkits-missing", {{"station", station.filename().string()}, {"toolkits", names + (kits.missing.size() == 1 ? " toolkit" : " toolkits")}, {"carried", kits.carried.empty() ? "" : " (it carries " + kits.carried + ")"}}, 2);
}

json toolkits_json(const std::vector<StationToolkit>& kits) {
  json out = json::array();
  for (const auto& k : kits) out.push_back({{"name", k.name}, {"version", k.kit.version}, {"sources", k.kit.sources}, {"from", "image"}});
  return out;
}

// What a station's module links (pb#392): Simplicial's pack and start put these in the module's sources hash, so a
// build image carrying another version makes the module stale.
fs::path station_folder(Args& a);
int module_toolkits(Args& a) {
  const fs::path station = station_folder(a);
  if (!fs::is_directory(station)) throw say("paperboat.msg.no-folder", {{"path", station.string()}}, 2);
  const auto all = station_toolkits(station);
  if (a.json_out) {
    // the digest of the image a build uses now: a module another image built is stale (Simplicial's QA B2)
    json out = {{"toolkits", toolkits_json(all.linked)}, {"missing", all.missing}};
    if (!all.digest.empty()) out["build_digest"] = all.digest;
    return print_json(out), 0;
  }
  if (!all.missing.empty()) std::cerr << missing_toolkits(station, all).what() << "\n";
  if (all.linked.empty()) return std::cout << "It links no optional toolkit.\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& k : all.linked) rows.push_back({k.name, k.kit.version, "the build image"});
  print_table({"TOOLKIT", "VERSION", "FROM"}, rows);
  return 0;
}

// The web parts of the toolkits a module links (paperboat#452): the build image bundles each beside the toolkit's
// library and its build-module.sh leaves it in <work>/web-parts/<name>/. Each goes to the paperboat home as
// web-parts/<name>@<version>/ (index.js, and index.css when it has styles), in place of an earlier one of that version,
// where the app that runs the module (Simplicial's page server) lists it as an installed toolkit's. What it put there.
json install_web_parts(const fs::path& work, const std::vector<StationToolkit>& kits) {
  json done = json::array();
  const auto plain = [](const std::string& t) {
    return !t.empty() && t.front() != '.' && std::ranges::all_of(t, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '+'; });
  };
  // what the container wrote: a link (to a file of the host's, say) is never followed, nor a linked folder
  const auto file = [](const fs::path& p) { std::error_code e; return fs::is_regular_file(fs::symlink_status(p, e)); };
  const auto folder = [](const fs::path& p) { std::error_code e; return fs::is_directory(fs::symlink_status(p, e)); };
  if (!folder(work / "web-parts")) return done;
  for (const auto& k : kits) {
    std::error_code ec;
    const fs::path from = work / "web-parts" / k.name;
    if (!plain(k.name) || !plain(k.kit.version) || !folder(from) || !file(from / "index.js")) continue;
    const fs::path dest = paths::home() / "web-parts" / (k.name + "@" + k.kit.version);
    const fs::path next = dest.parent_path() / ("." + dest.filename().string() + "-" + std::to_string(::getpid()));
    fs::remove_all(next, ec);
    fs::create_directories(next, ec);
    for (const char* f : {"index.js", "index.css"})
      if (!ec && file(from / f)) fs::copy_file(from / f, next / f, fs::copy_options::overwrite_existing, ec);
    if (!ec) fs::remove_all(dest, ec);
    if (!ec) fs::rename(next, dest, ec);
    if (ec) {
      const std::string why = ec.message();
      fs::remove_all(next, ec);
      throw say("paperboat.msg.web-part-not-put", {{"toolkit", k.name}, {"dest", dest.string()}, {"error", why}});
    }
    done.push_back({{"name", k.name}, {"version", k.kit.version}, {"dir", dest.string()}});
  }
  return done;
}

// A station folder as given, absolute and normal, never ending in a separator: "." and "lab/opt-01/" have their name
// (QA of P8, B8: "building 's module")
fs::path station_folder(Args& a) {
  fs::path p = fs::absolute(need_arg(a, "station folder")).lexically_normal();
  if (!p.has_filename() && p.has_parent_path() && p.parent_path() != p) p = p.parent_path();
  return p;
}

// A module build takes files of the station's folder alone: `rel` in `station` copied to `to`, each link followed to a
// place in the folder (`own`, its real path; the folder itself may be reached through a link) and to no other. `above`
// holds the folders being copied, so that a link back to one of them ends.
void copy_station_source(const fs::path& station, const fs::path& own, const fs::path& rel, const fs::path& to, std::set<fs::path>& above, std::error_code& ec) {
  const fs::path real = fs::canonical(station / rel, ec);
  if (ec) return;
  if (!path_within(real, own)) throw say("paperboat.msg.source-leads-out", {{"file", rel.generic_string()}}, 2);
  if (!fs::is_directory(real, ec)) {
    if (!ec) fs::copy_file(real, to, ec);
    return;
  }
  if (!above.insert(real).second) {
    ec = std::make_error_code(std::errc::too_many_symbolic_link_levels);
    return;
  }
  fs::create_directory(to, ec);
  for (fs::directory_iterator it(real, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path name = it->path().filename();
    copy_station_source(station, own, rel / name, to / name, above, ec);
  }
  above.erase(real);
}

int module_build(Args& a) {
  const fs::path station = station_folder(a);
  if (!fs::is_directory(station)) throw say("paperboat.msg.no-folder", {{"path", station.string()}}, 2);
  if (!fs::is_regular_file(station / "main.cpp"))
    throw say("paperboat.msg.no-main-cpp", {{"station", station.string()}}, 2);
  const auto all = station_toolkits(station);
  if (!all.missing.empty()) throw missing_toolkits(station, all);
  const auto& kits = all.linked;
  const fs::path out = fs::absolute(a.has("--to") ? fs::path(a.get("--to")) : station / "build-wasm").lexically_normal();
  // In the station's folder, the module is written through no link out of it (--to may name a folder of the caller's own)
  const auto stays_in = [&] {
    const fs::path rel = out.lexically_relative(station);
    if (rel.empty() || *rel.begin() == "..") return;
    for (const char* f : {"station.wasm", "station.wasm.json"})
      if (const fs::path link = paths::link_out(station, (rel / f).lexically_normal()); !link.empty())
        throw say("paperboat.msg.output-leads-out", {{"file", link.generic_string()}}, 2);
  };
  stays_in();
  // The lease builds a copy of what the module is made of, main.cpp and domain/ (what the sources hash reads; never
  // build-wasm/), in Paperboat's own folder: a station in a FUSE-mounted cloud folder would lose podman's keep-id and
  // build as root. It writes into a folder of its own beside it (a read-only project's work folder can't be inside
  // it, and the default out, build-wasm/, is), then the two files move to out.
  std::error_code ec;
  const fs::path root = paths::home() / "tmp" / ("module-" + std::to_string(::getpid()));
  const fs::path sources = root / "station", work = root / "out";
  fs::remove_all(root, ec);
  fs::create_directories(work, ec);
  if (ec) throw say("paperboat.msg.cant-make", {{"path", work.string()}, {"error", ec.message()}});
  struct Gone {
    fs::path p;
    ~Gone() {
      std::error_code e;
      fs::remove_all(p, e);
    }
  } gone{root};
  fs::create_directories(sources, ec);
  const fs::path own = ec ? fs::path() : fs::canonical(station, ec);
  std::set<fs::path> above;
  if (!ec) copy_station_source(station, own, "main.cpp", sources / "main.cpp", above, ec);
  if (!ec && fs::is_directory(station / "domain")) copy_station_source(station, own, "domain", sources / "domain", above, ec);
  if (ec) throw say("paperboat.msg.cant-copy-sources", {{"path", sources.string()}, {"error", ec.message()}});
  // the toolkits it links, by name: the image's station_module finds them in its SDK (STATION_TOOLKITS). The station
  // sees PAPERBOAT_HAS_<TOOLKIT> for each, as its native CMakeLists.txt gives it (example 08 takes its OpenCV path by
  // it); CMake's first configure reads CXXFLAGS, so images whose station_module doesn't define them yet (0.4.0-dev-r2)
  // define them too.
  json command = json::array({"sh", "/opt/pb/build-module.sh"});
  if (!kits.empty()) {
    std::string names, defines;
    for (const auto& k : kits) {
      names += (names.empty() ? "" : ";") + k.name;
      std::string upper = k.name;
      std::ranges::transform(upper, upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
      defines += (defines.empty() ? "" : " ") + ("-DPAPERBOAT_HAS_" + upper + "=1");
    }
    command = json::array({"env", "STATION_TOOLKITS=" + names, "CXXFLAGS=" + defines, "sh", "/opt/pb/build-module.sh"});
  }
  // the same sources in the same image give the same module (pb#300): built before, it is taken from the cache, and
  // nothing runs. Only for an image pinned by digest: another's content can change under its name.
  const Catalog catalog = default_catalog();
  const Manifest* image = catalog.resolve(kBuildRuntime);
  const std::string build = image && image->pinned() ? module_builds::key(image->image(), command, toolkits_json(kits), sources) : "";
  const bool built = !build.empty() && module_builds::take(module_builds::root(), build, work);
  json lease;
  if (!built) {
    ControlClient& c = daemon(a);
    const json listed = c.call("runtimes.list");
    if (std::ranges::none_of(listed["runtimes"], [](const json& r) { return r["name"] == kBuildRuntime; }))
      throw say("paperboat.msg.no-build-image", {{"image", std::string(kBuildRuntime)}});
    // whether an engine can run it is the lease's to say: it starts a podman machine that is stopped (pb#712)
    if (!a.json_out) std::cerr << "building " << station.filename().string() << "'s module in the build image…\n";
    json args = {{"runtime", kBuildRuntime}, {"command", command}, {"project", sources.string()}, {"readonly", true}, {"work", work.string()}};
    if (a.has("--backend")) args["backend"] = a.get("--backend");
    int code = -1;
    std::string log;
    try {
      std::tie(code, log) = run_in(a, args, &lease);
    } catch (const ControlError& e) {  // the daemon's own order of backends (PAPERBOAT_BACKENDS) has none that can
      if (e.msg == "paperboat.msg.no-backend") throw say("paperboat.msg.no-container-why", {{"error", e.what()}});
      throw;
    }
    if (code != 0) throw say("paperboat.msg.module-build-failed", {{"code", std::to_string(code)}, {"log", tail_of(log)}});
  }
  json about;
  try {
    std::ifstream in(work / "station.wasm.json");
    about = json::parse(in);
  } catch (const std::exception& e) {
    throw say("paperboat.msg.build-no-json", {{"error", e.what()}});
  }
  if (!fs::is_regular_file(work / "station.wasm")) throw say("paperboat.msg.build-no-wasm");
  // what it linked is what this Paperboat says it links (module toolkits), or Simplicial would find the module stale
  json linked = json::array();
  for (const auto& t : about.value("toolkits", json::array()))
    if (t.is_object()) linked.push_back({{"name", t.value("name", "")}, {"version", t.value("version", "")}, {"sources", t.value("sources", "")}, {"from", "image"}});
  if (linked != toolkits_json(kits))
    throw say("paperboat.msg.build-toolkits-differ", {{"linked", linked.dump()}, {"listed", toolkits_json(kits).dump()}});
  // the digest of the image it was built in (the lease's), in its record: Simplicial builds a module another image built
  // again, so an upgrade's image reaches it (its QA B2)
  // (one from the cache has its record as it was kept)
  if (lease.is_object() && lease.value("digest", json()).is_string() && !lease["digest"].get<std::string>().empty()) {
    about["build_digest"] = lease["digest"];
    std::ofstream record(work / "station.wasm.json", std::ios::trunc);
    record << about.dump() << "\n";
    if (!record) throw say("paperboat.msg.cant-write", {{"path", (work / "station.wasm.json").string()}, {"error", "write failed"}});
  }
  const std::string digest = about.value("build_digest", "");
  // kept when it ran in the image it was looked up for
  if (!built && !build.empty() && digest == image->image_digest) {
    std::vector<std::string> names;
    for (const auto& k : kits) names.push_back(k.name);
    module_builds::keep(module_builds::root(), build, work, names);
  }
  stays_in();  // again: a synced folder may have changed while it built
  fs::create_directories(out, ec);
  if (ec) throw say("paperboat.msg.cant-make", {{"path", out.string()}, {"error", ec.message()}});
  for (const char* f : {"station.wasm", "station.wasm.json"}) {
    fs::copy_file(work / f, out / f, fs::copy_options::overwrite_existing, ec);
    if (ec) throw say("paperboat.msg.cant-write", {{"path", (out / f).string()}, {"error", ec.message()}});
  }
  const json parts = install_web_parts(work, kits);
  const fs::path module = out / "station.wasm";
  const std::string sha = update::sha256_file(module);
  if (a.json_out)
    return print_json({{"module", module.string()}, {"sha256", sha}, {"abi", about.value("abi", 0)}, {"build_image", about.value("build_image", "")}, {"build_digest", digest}, {"sources", about.value("sources", "")}, {"toolkits", toolkits_json(kits)}, {"web_parts", parts}}),
           0;
  std::cout << module.string() << "\n";
  std::cerr << "sha256 " << sha << " · ABI " << about.value("abi", 0) << " · " << about.value("build_image", "") << "\n";
  for (const auto& p : parts) std::cerr << "web part " << p["name"].get<std::string>() << " " << p["version"].get<std::string>() << " in " << p["dir"].get<std::string>() << "\n";
  return 0;
}

bool path_within(const fs::path& inner, const fs::path& outer) {
  const fs::path r = inner.lexically_relative(outer);
  return r == "." || (!r.empty() && r.begin()->string() != "..");
}
int runtime_ps(Args& a) {
  json r = daemon(a).call("ps");
  if (const auto hub = active_hub(a); hub) {
    json filtered = json::array();
    for (const auto& l : r) {
      const std::string proj = l.value("project", std::string());
      if (proj.empty()) continue;
      std::error_code ec;
      const fs::path canonical = fs::weakly_canonical(fs::absolute(proj), ec);
      if (!ec && path_within(canonical, hub->root)) filtered.push_back(l);
    }
    r = std::move(filtered);
  }
  if (a.json_out) return print_json(r), 0;
  if (r.empty()) return std::cout << "Nothing is running.\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& l : r)
    rows.push_back({l["id"], l["runtime"], l["mode"] == "session" ? "kernel" : l["mode"].get<std::string>(), l["backend"], l["state"],
                    l["owner"], fmt_secs(l["uptime_s"].get<double>())});
  print_table({"INSTANCE", "RUNTIME", "KIND", "BACKEND", "STATE", "HELD BY", "UP"}, rows);
  return 0;
}

int runtime_stats(Args& a) {
  const json r = daemon(a).call("stats", {{"lease", a.arg(0)}});
  if (a.json_out) return print_json(r), 0;
  const auto& s = r["stats"];
  std::printf("cpu %.1f%%  memory %s  processes %lld\n", s["cpu_percent"].get<double>(), fmt_bytes(s["memory_bytes"].get<long long>()).c_str(),
              s["pids"].get<long long>());
  return 0;
}

int runtime_logs(Args& a) {
  const json r = daemon(a).call("logs", {{"lease", a.arg(0)}, {"tail", std::stoi(a.get("--tail", "200"))}});
  if (a.json_out) return print_json(r), 0;
  std::cout << r["text"].get<std::string>();
  return 0;
}

int runtime_interrupt(Args& a) {
  if (a.arg(0).empty()) throw say("paperboat.msg.which-kernel", {}, 2);
  const json r = daemon(a).call("interrupt", {{"lease", a.arg(0)}});
  if (a.json_out) return print_json(r), 0;
  if (!r.value("delivered", false)) throw say("paperboat.msg.not-running", {{"kernel", a.arg(0)}});
  std::cout << "interrupted " << a.arg(0) << "\n";
  return 0;
}

// The package volumes of deleted projects (paperboatd's), and the station modules unused for 30 days: the precompiled
// ones (the precompile cache, pb#300: whatever their Wasmtime, as JulixBase's may be another) and the built ones kept by
// `module build`. Each says why (pb#373).
int runtime_prune(Args& a) {
  const bool dry = a.has("--dry-run");
  json r = daemon(a).call("prune", {{"dry_run", dry}});
  r["modules"] = json::array();
  for (const auto& m : module_cache::prune(module_cache::root(), std::chrono::hours(24 * 30), dry))
    r["modules"].push_back({{"path", m.path.string()}, {"bytes", m.bytes}, {"reason", m.temp ? "a temp file left by a run that stopped" : "unused for 30 days"}});
  for (const auto& m : module_builds::prune(module_builds::root(), std::chrono::hours(24 * 30), dry))
    r["modules"].push_back({{"path", m.path.string()}, {"bytes", m.bytes}, {"reason", "a module no build used for 30 days"}});
  if (a.json_out) return print_json(r), 0;
  const char* verb = dry ? "would remove " : "removed ";
  for (const auto& x : r["removed"]) {
    const std::string why = x.value("reason", "gone");  // a paperboatd from before says none
    std::cout << verb << x["path"].get<std::string>() << " (" << (why == "gone" ? x["project"].get<std::string>() + " is gone" : why) << ")\n";
  }
  for (const auto& x : r["modules"]) {
    const std::string why = x.value("reason", "");
    std::cout << verb << x["path"].get<std::string>() << " (" << (why == "unused for 30 days" ? "a module no run used for 30 days" : why) << ")\n";
  }
  if (r["removed"].empty() && r["modules"].empty()) std::cout << "Nothing to remove.\n";
  return 0;
}

int runtime_events(Args& a) {
  ControlClient& c = daemon(a);
  c.on_event = [&](const json& e) {
    if (a.json_out) std::cout << e.dump() << std::endl;
    else std::cout << e["event"].get<std::string>() << "  " << e.dump() << std::endl;
    return true;
  };
  // --console: the Console's lines only, those paperboatd kept first (they come before its answer)
  c.call("subscribe", a.has("--console") ? json{{"console", true}} : json::object());
  c.listen();
  return 0;
}

// ── packages: each runtime's [packages] scripts (its runtime.toml), run in the project's package volume ──

// The runtime's manifest, when it has [packages]; else what does.
Manifest with_packages(const std::string& runtime) {
  const Catalog catalog = default_catalog();
  if (const Manifest* m = catalog.resolve(runtime); m && m->packages) return *m;
  std::string names;
  for (const auto& m : catalog.all())
    if (m.packages) names += (names.empty() ? "" : ", ") + m.name;
  throw say("paperboat.msg.packages-wrong-runtime", {{"runtimes", names}, {"runtime", runtime.substr(0, runtime.find('@'))}}, 2);
}

// Whether `runtime` installs a repository at a commit (its [packages] add_url_rev): a package's git source of its kind
// (pb#260). The user scope's own part counts too, as package_command reads it.
bool runtime_takes_git(const std::string& runtime) {
  const Catalog catalog = default_catalog();
  const Manifest* m = catalog.resolve(runtime);
  return m && m->packages && (m->packages->scripts.contains("add_url_rev") || m->packages->scripts.contains("user_add_url_rev"));
}

// "Plots@1.40" -> ("Plots", "1.40")
std::pair<std::string, std::string> spec(const std::string& s) {
  const auto at = s.find('@');
  return at == std::string::npos ? std::pair{s, std::string()} : std::pair{s.substr(0, at), s.substr(at + 1)};
}

// Package names and versions go into a script: allow only what package names use.
bool safe_name(const std::string& s) {
  return !s.empty() && std::ranges::all_of(s, [](char ch) {
    return std::isalnum(static_cast<unsigned char>(ch)) || std::string("._-+").find(ch) != std::string::npos;
  });
}

std::string tail_of(const std::string& out) { return paperboat::text::tail_of(out); }

// A resolver's words that say it couldn't reach a server (offline, no DNS): the host where they name it, else "the
// network"; nullopt when they say nothing of the kind (QA of P8, B7: offline, a git package read as a conflict).
std::optional<std::string> unreachable(const std::string& out) {
  const auto word_after = [&](const std::string& lead, const std::string& stops) -> std::optional<std::string> {
    const auto at = out.find(lead);
    if (at == std::string::npos) return std::nullopt;
    const auto from = at + lead.size();
    return out.substr(from, out.find_first_of(stops, from) - from);
  };
  for (const auto& lead : {std::string("failed to resolve address for "), std::string("Could not resolve host: "), std::string("Could not resolve host ")})
    if (auto host = word_after(lead, ": \n'\")"); host && !host->empty()) return host;
  // pip: HTTPSConnectionPool(host='pypi.org', port=443): Max retries exceeded … NameResolutionError / Failed to establish
  if (out.find("Failed to establish a new connection") != std::string::npos || out.find("NameResolutionError") != std::string::npos)
    if (auto host = word_after("host='", "'"); host && !host->empty()) return host;
  for (const char* s : {"Temporary failure in name resolution", "Name or service not known", "Network is unreachable", "nodename nor servname provided"})
    if (out.find(s) != std::string::npos) return std::string("the network");
  return std::nullopt;
}

// The RFC's check (§7; the owner, 2026-12-05): what goes in for every folder is added to a scratch copy first (the
// runtime's user_check), all of a package's together, so a conflict refuses them all and changes nothing.
void check_for_every_folder(Args& a, const Manifest& m, const std::vector<PackageAdd>& adds) {
  const auto check = check_command(*m.packages, adds);
  if (!check || adds.empty()) return;
  std::string names;
  for (const auto& x : adds) names += (names.empty() ? "" : ", ") + x.name;
  if (!a.json_out) std::cerr << "checking " << names << " against your packages (" << m.name << ")…\n";
  json args = {{"runtime", m.name}, {"command", check->first}, {"policy", check->second}, {"scope", "user"}};
  if (a.has("--backend")) args["backend"] = a.get("--backend");
  const auto [code, out] = run_in(a, args);
  if (code == 0) return;
  std::string why;  // the runtime's own words where it gives them (CONFLICT lines), else the end of its output
  std::istringstream in(out);
  for (std::string line; std::getline(in, line);)
    if (line.starts_with("CONFLICT ")) why += line.substr(9) + "\n";
  // offline: that first, whichever way the check ended (a resolver may exit 1 on it, or call it a conflict)
  if (const auto host = unreachable(out))
    throw say("paperboat.msg.check-offline", {{"packages", names}, {"host", *host}, {"why", why.empty() ? tail_of(out) : why}});
  // a check that ended without its words and not with the conflict's exit (3, user_check_end's): it stopped (killed,
  // say), so nothing is known about a conflict (QA on 0.4.0, pb#410)
  if (why.empty() && code != 3)
    throw say("paperboat.msg.check-stopped", {{"packages", names}, {"code", std::to_string(code)}, {"signal", code > 128 ? ", signal " + std::to_string(code - 128) : ""}, {"log", out.empty() ? "" : "\n" + tail_of(out)}});
  throw say("paperboat.msg.conflicts", {{"packages", names}, {"why", why.empty() ? tail_of(out) : why}});
}

// A runtime whose [packages] has no user_start (someone else's): with user scope only, its kind can't be installed.
Failure no_user_scope(const std::string& runtime) { return say("paperboat.msg.no-user-scope", {{"runtime", runtime}}, 2); }

json last_packages = json::array();  // what the last packages() listed: {name, version}, for the record of an add
std::vector<std::string> last_half;  // what it said was half in (HALF lines): a change it made has taken those out
std::vector<std::string> last_gone;  // what it still lists whose files were deleted by hand (GONE lines)
bool last_broken = false;            // its environment for every folder can't run any more (a BROKEN line)
json last_lease = json::object();    // what it ran in: {backend, deps}

// Where a runtime's packages came from by Paperboat's own record: name -> {kind: "folder"|"git", where}, for the kinds
// the runtime takes (defined with the record, below).
json recorded_origins(const std::string& runtime);

// The user scope (pb#257), once for every folder: the only one (the owner, 2026-12-06).
int packages(Args& a, const std::string& op) {
  const std::string runtime = a.arg(0);
  if (runtime.empty()) throw say("paperboat.msg.usage", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  const Manifest m = with_packages(runtime);
  const Packages& pk = *m.packages;
  if (!pk.user()) throw no_user_scope(m.name);
  std::string name, version;
  // a git URL too where the runtime adds from one, as Pkg does; it goes into the script, so only a URL's characters
  const bool url = pk.scripts.contains("add_url") && op == "add" && a.arg(1).find("://") != std::string::npos;
  // a made package's folder (paperboat#259): read-only in the lease as its source, installed by add_path as --name at
  // the package's version. Only when given as a path
  // (./Foo, ../x, an absolute one): a bare name is the registry's, whatever folder happens to be here (review of #336).
  std::error_code fec;
  const bool path = op == "add" && !url && a.arg(1).find('/') != std::string::npos;
  if (path && !fs::is_directory(a.arg(1), fec)) throw say("paperboat.msg.no-folder", {{"path", a.arg(1)}}, 2);
  if (path) {
    fs::path dir = fs::absolute(a.arg(1)).lexically_normal();
    if (dir.filename().empty()) dir = dir.parent_path();
    name = a.get("--name", dir.filename().string());  // a made package names it; else the folder's own name
    version = a.get("made-version", "0.1.0");
    if (!safe_name(name) || !safe_name(version)) throw say("paperboat.msg.bad-package-spec", {{"name", name}}, 2);
  } else if (url) {
    name = a.arg(1);
    if (!std::ranges::all_of(name, [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || std::string("._-+~:/%@").find(ch) != std::string::npos; }))
      throw say("paperboat.msg.not-a-pkg-url", {{"name", name}}, 2);
    // a package's git source (pb#260): the repository at its pinned commit (add_url_rev); it goes into the script too
    version = a.get("rev");
    static const std::regex kCommit("[0-9a-f]{40}");
    if (!version.empty() && !std::regex_match(version, kCommit)) throw say("paperboat.msg.not-a-commit", {{"version", version}}, 2);
  } else if (op != "list" && op != "mend") {
    std::tie(name, version) = spec(a.arg(1));
    if (!safe_name(name) || (!version.empty() && !safe_name(version))) throw say("paperboat.msg.which", {{"what", "package"}, {"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  }
  if (op == "add" && !path && !a.has("checked")) check_for_every_folder(a, m, {{name, version, url}});
  if (op == "add" && a.has("--dry-run")) {  // the check alone (pb#411): nothing is added or written
    const bool checked = !path;
    if (a.json_out) {
      print_json({{"dry_run", true}, {"runtime", m.name}, {"name", name}, {"version", version}, {"for", "every folder"}, {"checked", checked}});
    } else std::cout << a.arg(1) << ": " << (checked ? "the check against your packages passed" : "nothing to check") << "; nothing was added (--dry-run)\n";
    return 0;
  }
  std::vector<std::string> cmd;
  json policy;
  // put back as it was asked for (doctor --fix): at its version, without the pin a version asked for gets
  const bool restore = op == "add" && a.has("unpinned") && !path && !url && !version.empty() &&
                       (pk.scripts.contains("restore_version") || pk.scripts.contains("user_restore_version"));
  try {
    std::tie(cmd, policy) = package_command(pk, restore ? "restore" : op, name, version, url, true, path);
  } catch (const std::runtime_error& e) {
    throw say("paperboat.msg.runtime-refused", {{"runtime", m.name}, {"error", e.what()}}, 2);
  }
  if (!a.json_out && op != "list")
    std::cerr << (op == "add" ? "adding " : "removing ") << a.arg(1) << (op == "add" ? " for " : " from ") << "every folder (" << runtime
              << (op == "add" ? ", network allowed for this step" : "") << ")…\n";
  json args = {{"runtime", runtime}, {"command", cmd}, {"policy", policy}, {"scope", "user"}};
  if (path) args["source"] = fs::canonical(a.arg(1)).string();
  if (a.has("--backend")) args["backend"] = a.get("--backend");
  const auto [code, out] = run_in(a, args, &last_lease);
  // said even to a caller that reads JSON, and before a failure: the environment was made again before the add ran in it
  if (("\n" + out).find("\nREMADE\n") != std::string::npos)
    std::cerr << "paperboat: " << said::words("paperboat.msg.environment-remade", {{"runtime", m.label}}) << "\n";
  if (code != 0) throw say("paperboat.msg.command-failed", {{"command", a.cmd->name}, {"code", std::to_string(code)}, {"log", paperboat::text::tail_with_error(out)}});
  json pkgs = json::array(), told = json::object();
  last_half.clear();
  last_gone.clear();
  last_broken = false;
  std::istringstream in(out);
  for (std::string line; std::getline(in, line);)
    if (line.starts_with("PKG ")) {
      std::istringstream l(line.substr(4));
      std::string n, v;
      l >> n >> v;
      pkgs.push_back({{"name", n}, {"version", v}});
    } else if (line.starts_with("FROM ")) {  // "FROM <name> <folder|git> <where>": a package not from the registry
      std::istringstream l(line.substr(5));
      std::string n, kind, origin;
      l >> n >> kind;
      std::getline(l >> std::ws, origin);
      if ((kind == "folder" || kind == "git") && !n.empty()) told[n] = {{"kind", kind}, {"where", origin}};
    } else if (line.starts_with("HALF ")) {
      last_half.push_back(line.substr(5));
    } else if (line.starts_with("GONE ")) {
      last_gone.push_back(line.substr(5));
    } else if (line == "BROKEN") {
      last_broken = true;
    }
  if (!a.json_out && op != "list")
    for (const auto& n : last_half) std::cerr << "paperboat: " << said::words("paperboat.msg.half-package-out", {{"runtime", m.label}, {"package", n}}) << "\n";
  if (op == "list") {  // `from`: only a package that is not the registry's has one (folder, git); the rest are left out
    const json recorded = recorded_origins(runtime);
    for (auto& p : pkgs) {
      const std::string n = p["name"];
      if (told.contains(n)) p["from"] = told[n];
      else if (recorded.contains(n)) p["from"] = recorded[n];
    }
  }
  last_packages = pkgs;
  const std::string note = op == "add" ? pk.note : "";
  if (a.json_out) {
    return print_json({{"runtime", runtime}, {"scope", "user"}, {"packages", pkgs}, {"note", note}}), 0;
  }
  if (!note.empty()) std::cerr << note << "\n";
  if (pkgs.empty()) return std::cout << "No packages for every folder.\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& p : pkgs) rows.push_back({p["name"], p["version"]});
  print_table({"PACKAGE", "VERSION"}, rows);
  return 0;
}

// ── the Julia General registry: the names from its Registry.toml, a package's versions and repository from its
// folder (Versions.toml, Package.toml), the repository's description, stars and topics from GitHub. Each is kept a
// day in <home>/cache/registries/julia (--refresh); GitHub at its limit or out of reach, the last copy and `stale`, else
// an error that says which.

const std::string kGeneral = "JuliaRegistries/General";
const std::string kRaw = "application/vnd.github.raw";

std::string read_file(const fs::path& f) {
  std::stringstream s;
  s << std::ifstream(f).rdbuf();
  return s.str();
}

// `file` younger than a day: its text; else what fetch() gives, kept; fetch() failing: the kept text, and `stale` why.
// `have`, given to fetch(): a kept text is here.
std::pair<std::string, json> kept_a_day(const fs::path& file, bool refresh, const std::function<std::string(bool have)>& fetch) {
  std::error_code ec;
  const auto at = fs::last_write_time(file, ec);
  if (!ec && !refresh && fs::file_time_type::clock::now() - at < std::chrono::hours(24)) return {read_file(file), nullptr};
  try {
    std::string text = fetch(!ec);
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
    return {text, nullptr};
  } catch (const std::exception& e) {
    const json stale = stale_of(e);
    if (!ec) return {read_file(file), stale};
    const auto* f = dynamic_cast<const Failure*>(&e);
    if (!f || !f->extra.contains("stale")) throw;  // GitHub answered: its own words
    throw say(stale["reason"] == "limit" ? "paperboat.msg.registry-limit" : "paperboat.msg.registry-offline",
              {{"when", when_words(stale["retry"].get<std::time_t>())}}, 1, {{"stale", stale}});
  }
}

fs::path registry_cache() { return paths::home() / "cache" / "registries" / "julia"; }

// {name: {uuid, path}} of General; `stale` why when it is the last copy, else null.
std::map<std::string, std::pair<std::string, std::string>> general(bool refresh, json& stale) {
  const auto [text, old] = kept_a_day(registry_cache() / "Registry.toml", refresh, [refresh](bool have) {
    std::string t = github_get(kGeneral + "/contents/Registry.toml", kRaw, !refresh, have);
    if (!toml::parse(t)["packages"].is_table()) throw say("paperboat.msg.registry-empty");  // a bad read is never kept
    return t;
  });
  stale = old;
  std::map<std::string, std::pair<std::string, std::string>> out;
  const toml::table reg = toml::parse(text);
  for (const auto& [uuid, e] : *reg["packages"].as_table())
    if (const auto* t = e.as_table()) out[(*t)["name"].value_or(std::string())] = {std::string(uuid.str()), (*t)["path"].value_or(std::string())};
  return out;
}

// search and info: the runtimes whose [packages] search is Julia's General (the only registry client here)
Manifest searched(const std::string& runtime) {
  Manifest m = with_packages(runtime);
  if (m.packages->search != "julia-general") throw say("paperboat.msg.registry-general", {{"runtime", m.name}, {"kind", m.packages->kind.empty() ? "<kind>" : m.packages->kind}}, 2);
  return m;
}

// Names that hold the query: those that start with it first, then the shorter; the first 50.
int package_search(Args& a) {
  const Manifest m = searched(need_arg(a, "runtime"));
  const std::string q = a.arg(1), needle = lower(q);
  if (needle.empty()) throw say("paperboat.msg.search-what", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  json stale;
  std::vector<std::tuple<bool, std::size_t, std::string, std::string>> hits;  // (not a prefix, length, name, uuid)
  for (const auto& [name, e] : general(a.has("--refresh"), stale))
    if (const auto at = lower(name).find(needle); at != std::string::npos) hits.emplace_back(at != 0, name.size(), name, e.first);
  std::ranges::sort(hits);
  json results = json::array();
  for (std::size_t i = 0; i < hits.size() && i < 50; ++i) results.push_back({{"name", std::get<2>(hits[i])}, {"uuid", std::get<3>(hits[i])}});
  const json out = {{"runtime", m.name}, {"registry", "General"}, {"query", q}, {"total", hits.size()}, {"results", results}, {"stale", stale}};
  if (a.json_out) return print_json(out), 0;
  if (!stale.is_null()) std::cout << "(the last copy of General: " << stale_words(stale) << ")\n";
  for (const auto& r : results) std::cout << r["name"].get<std::string>() << "\n";
  if (hits.size() > 50) std::cout << "… " << hits.size() - 50 << " more; narrow the search\n";
  return 0;
}

json fetch_julia_package(const std::string& name, const std::string& uuid, const std::string& path, bool poll, bool have) {
  const std::string dir = kGeneral + "/contents/" + path + "/";
  const toml::table pkg = toml::parse(github_get(dir + "Package.toml", kRaw, poll, have)), vers = toml::parse(github_get(dir + "Versions.toml", kRaw, poll, have));
  std::vector<std::string> versions;
  for (const auto& [v, t] : vers)
    if (!t.as_table() || !(*t.as_table())["yanked"].value_or(false)) versions.emplace_back(v.str());
  std::ranges::sort(versions, [](const std::string& x, const std::string& y) { return compare_versions(x, y) > 0; });
  const std::string repo = pkg["repo"].value_or(std::string());
  std::string url = repo.ends_with(".git") ? repo.substr(0, repo.size() - 4) : repo;
  json out = {{"name", name}, {"uuid", uuid}, {"repo", repo}, {"url", url}, {"latest", versions.empty() ? "" : versions[0]}, {"versions", std::vector(versions.begin(), versions.begin() + static_cast<long>(std::min<std::size_t>(versions.size(), 10)))}, {"version_count", versions.size()}, {"description", ""}, {"stars", nullptr}, {"topics", json::array()}, {"fetched", std::time(nullptr)}};
  if (repo.find("github.com/") != std::string::npos) try {
      const json gh = json::parse(github_get(github_slug(url), "application/vnd.github+json", poll, have));
      if (gh["description"].is_string()) out["description"] = gh["description"];
      out["stars"] = gh.value("stargazers_count", 0);
      if (gh["topics"].is_array()) out["topics"] = gh["topics"];
    } catch (const std::exception& e) {
      out["github_error"] = e.what();  // the registry's part stays; the next info asks GitHub again
    }
  return out;
}

// ── Paperboat packages (pb#252; P1 pb#253): a package's manifest, and the plan of its install. Each add-on goes to
// the one installed thing that declares its kind: the platform's kinds.toml, a runtime's [packages] kind, an installed
// app's addons.toml. Nothing here names a kind or an app. Installing comes with pb#255: this only plans (--dry-run). ──

struct KindHandler {
  std::string kind, label, by, version;
  std::string where;  // a runtime's kind: where it goes ("julia 1.11.9 runtime"); its label says what it is ("Julia package")
  const std::string& goes() const { return where.empty() ? label : where; }
  std::string scope = "user";  // user: one install for every folder; none: a runtime with no user scope, which can't take it
  std::string after;           // what the user does for it to take effect
  std::string runtime;         // a runtime's kind: that runtime, whose [packages] scripts add to a project
  std::string via;             // the platform's own (kinds.toml): app, runtime, example or tool
  fs::path cli;                // an app's kind: the program its install, remove and list run
  std::vector<std::string> install, remove, list;
  std::vector<std::string> make;    // the file name endings `package make` turns into this kind's add-ons (".kit")
  std::vector<std::string> builds;  // an app's kind: what its install builds an add-on with on this computer when that brings no plugin ("cmake", "c++")
};

std::vector<std::string> argv_of(const toml::table& h, const char* key) {
  std::vector<std::string> out;
  const auto* node = h.get(key);
  if (!node) return out;
  const auto* arr = node->as_array();
  if (!arr) throw std::runtime_error(std::string("a [[handles]] ") + key + " must be a list of words");
  for (const auto& w : *arr) {
    if (!w.is_string()) throw std::runtime_error(std::string("a [[handles]] ") + key + " must be a list of words");
    out.emplace_back(*w.value<std::string>());
  }
  return out;
}

// `skipped` collects the files a bad shape skipped, {who ("app <name>"), why} (doctor lists them and leaves their
// records alone); without it they are said on stderr.
std::vector<KindHandler> declared_kinds(std::vector<std::pair<std::string, std::string>>* skipped = nullptr) {
  std::vector<KindHandler> out;
  const auto add = [&](KindHandler h) {
    if (std::ranges::none_of(out, [&](const KindHandler& o) { return o.kind == h.kind && o.by == h.by; })) out.push_back(std::move(h));
  };
  // a platform file may say `via`; an app's may name the commands its cli runs
  const auto handles = [&](const toml::table& t, const std::string& by, const std::string& version, const std::string& label, const fs::path& cli,
                           bool platform) {
    std::vector<KindHandler> file;  // all of a file's, or none: a bad entry skips the whole file
    for (const auto& h : entries(t, "handles")) {
      const auto* kind = h.get("kind");
      if (!kind || !kind->is_string() || !valid_addon_name(*kind->value<std::string>()))
        throw std::runtime_error("each [[handles]] needs a kind: letters, digits, . _ -");
      for (const char* key : {"label", "scope", "after", "via"})
        if (const auto* v = h.get(key); v && !v->is_string()) throw std::runtime_error(std::string("a [[handles]] ") + key + " must be text");
      KindHandler k;
      k.kind = *kind->value<std::string>(), k.label = h["label"].value_or(label), k.by = by, k.version = version;
      k.scope = h["scope"].value_or(std::string("user"));
      if (k.scope != "user")  // user scope only (the owner, 2026-12-06)
        throw std::runtime_error("a [[handles]] scope is user: app packages are installed for the user, in every folder");
      k.after = h["after"].value_or(std::string());
      k.via = h["via"].value_or(std::string());
      if (!k.via.empty() && (!platform || (k.via != "app" && k.via != "runtime" && k.via != "example" && k.via != "tool")))
        throw std::runtime_error("via is the platform's own: app, runtime, example or tool");
      k.cli = cli, k.install = argv_of(h, "install"), k.remove = argv_of(h, "remove"), k.list = argv_of(h, "list"), k.make = argv_of(h, "make");
      k.builds = argv_of(h, "builds");
      file.push_back(std::move(k));
    }
    for (auto& h : file) add(std::move(h));
  };
  handles(load_toml("kinds.toml"), "paperboat", PAPERBOAT_VERSION, "Paperboat", {}, true);
  const Catalog catalog = default_catalog();
  for (const Manifest& m : catalog.all())  // one entry per runtime: its newest manifest
    if (m.packages && !m.packages->kind.empty() && catalog.resolve(m.name) == &m) {
      KindHandler k;
      k.kind = m.packages->kind, k.where = m.name + " " + m.version + " runtime", k.by = "runtime " + m.name, k.version = m.version;
      // what it is, in the kind's own words ("julia-package" is a "Julia package"), the runtime kept apart in `by` (#371)
      k.label = k.kind;
      std::ranges::replace(k.label, '-', ' ');
      if (!k.label.empty()) k.label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(k.label[0])));
      k.scope = m.packages->user() ? "user" : "none", k.runtime = m.name;  // user: @paperboat and the like (pb#257)
      k.make = m.packages->make;  // the files it takes into a made package (paperboat#259): its runtime.toml says
      add(std::move(k));
    }
  std::error_code ec;
  std::vector<fs::path> apps;  // by name: the directory's order differs between filesystems, and a conflict names both
  for (const auto& d : fs::directory_iterator(paths::home() / "apps", ec)) apps.push_back(d.path());
  std::ranges::sort(apps);
  for (const fs::path& dir : apps) {
    const fs::path file = dir / "addons.toml";
    if (!fs::is_regular_file(file, ec)) continue;
    const std::string app = dir.filename().string();
    const json i = installed(app);
    if (i.is_null()) continue;  // no install marker: a half-removed app declares nothing
    try {
      fs::path cli;
      if (fs::is_regular_file(dir / "commands.toml", ec))
        if (const auto c = toml::parse_file((dir / "commands.toml").string())["cli"].value<std::string>(); c && !c->empty()) cli = dir / *c;
      handles(toml::parse_file(file.string()), "app " + app, i["version"].get<std::string>(), app, cli, false);
    } catch (const std::exception& e) {
      const std::string why = "skipping " + file.string() + ": " + e.what();
      if (skipped) skipped->emplace_back("app " + app, why);
      else std::cerr << "paperboat: " << why << "\n";
    }
  }
  return out;
}

// The kinds an app uses: its apps.toml `uses`, and the kinds it declares itself (pb#258).
std::set<std::string> kinds_used(const toml::table& e, const std::string& app) {
  std::set<std::string> used;
  for (const auto& k : app_uses(e)) used.insert(k.get<std::string>());
  std::vector<std::pair<std::string, std::string>> skipped;  // a bad file is doctor's to say, not every open's
  for (const auto& k : declared_kinds(&skipped))
    if (k.by == "app " + app) used.insert(k.kind);
  return used;
}

// The kinds kinds.toml gives the platform's example install (via = "example", pb#296).
std::set<std::string> example_kinds() {
  std::set<std::string> out;
  for (const auto& h : entries(load_toml("kinds.toml"), "handles"))
    if (h["via"].value_or(std::string()) == "example") out.insert(h["kind"].value_or(std::string()));
  return out;
}

// An example's id is <package>/<example> (pb#296): two packages may each have an example of one name, so its record,
// its plan row and its folder (<home>/examples/<package>/<example>) all go by the id, never the bare name.
std::string example_id(const std::string& package, const std::string& name) { return package + "/" + name; }
// An add-on's name as one folder name: an example's id has a /, which would nest a folder that its cleanup leaves behind
// (review of #398).
std::string flat_name(std::string name) {
  std::ranges::replace(name, '/', '-');
  return name;
}

// What an app's install may build an add-on with (its kind's `builds`): the programs of which any will do, and the packages
// that bring them. A name this Paperboat doesn't know asks for nothing here, as one in an app's `needs`.
struct BuildTool {
  std::string_view name, label;
  std::vector<std::string> programs;
  std::string_view dnf, apt, mac;
};
// What building with `builds` needs ("CMake and a C++ compiler"), what of it isn't on PATH ("CMake isn't here"), and the command
// that installs that ("" where there is none to say).
struct BuildNeeds {
  std::string all, missing, install;
};
BuildNeeds build_needs(const std::vector<std::string>& builds) {
  const char* cxx = std::getenv("CXX");
  const std::string named = cxx ? cxx : "";  // the compiler asked for, with its flags: that one, and no other
  const BuildTool tools[] = {
      {"cmake", "CMake", {"cmake"}, "cmake", "cmake", "brew install cmake"},
      {"c++", "a C++ compiler", named.empty() ? std::vector<std::string>{"c++", "g++", "clang++"} : std::vector<std::string>{named.substr(0, named.find(' '))}, "gcc-c++", "g++", "xcode-select --install"},
  };
  BuildNeeds out;
  std::string dnf, apt, mac;
  for (const auto& t : tools) {
    if (std::ranges::find(builds, t.name) == builds.end()) continue;
    out.all += (out.all.empty() ? "" : " and ") + std::string(t.label);
    if (std::ranges::any_of(t.programs, [](const std::string& p) { return !which(p).empty(); })) continue;
    out.missing += (out.missing.empty() ? "" : " and ") + std::string(t.label);
    dnf += " " + std::string(t.dnf), apt += " " + std::string(t.apt), mac += (mac.empty() ? "" : " && ") + std::string(t.mac);
  }
  if (out.missing.empty()) return out;
  out.missing += out.missing.find(" and ") == std::string::npos ? " isn't here" : " aren't here";
#ifdef __APPLE__
  out.install = mac;
#else
  if (!which("dnf").empty()) out.install = "sudo dnf install" + dnf;
  else if (!which("apt-get").empty()) out.install = "sudo apt install" + apt;
#endif
  return out;
}

PackageManifest package_from(const std::string& from) {
  const fs::path file = fs::path(from).filename() == "paperboat-package.toml" ? fs::path(from) : fs::path(from) / "paperboat-package.toml";
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) throw say("paperboat.msg.no-package-toml", {{"folder", from}}, 2);
  PackageManifest p;
  try {
    p = load_package(file);
  } catch (const PackageError& e) {
    throw say("paperboat.msg.package-invalid", {{"error", e.what()}}, 2);
  }
  const auto examples = example_kinds();
  for (Addon& x : p.addons)
    if (examples.contains(x.kind)) x.name = example_id(p.name, x.name);
  return p;
}

// What installing would do, add-on by add-on: install (to its handler), pending (no installed app or runtime takes its
// kind, or it does at a version out of the add-on's host range: it waits), conflict (two declare the
// kind) or unlicensed (a paid add-on: not switched on until pb#262). `ok`: nothing stops the rest from installing.
std::vector<toml::table> load_state();
bool same_addon(const toml::table& r, const std::string& kind, const std::string& name);
std::vector<std::string> owners_of(const toml::table& r);
std::string shell_word(const std::string& w);

// What a part's files are made from: an archive's checksum or a repository's commit, with the folder in it. None for a
// folder, whose files nothing names. A tool's record keeps it.
std::string made_from(const std::string& type, const std::string& sha256, const std::string& commit, const std::string& subdir) {
  std::string what;
  if (type == "url") what = sha256;
  if (type == "git") what = commit;
  return what.empty() || subdir.empty() ? what : what + "#" + subdir;
}

// The runtimes whose parts are in as this command first asks, before it takes anything out: an update takes a package's
// parts out and puts the new version's in, and the language is still theirs.
const std::set<std::string>& runtimes_in() {
  static const std::set<std::string> in = [] {
    std::set<std::string> out;
    for (const auto& r : load_state())
      if (const std::string by = r["by"].value_or(std::string()); by.starts_with("runtime ") && r["state"].value_or(std::string()) != "pending")
        out.insert(by.substr(8));
    return out;
  }();
  return in;
}

// Whether `runtime`'s language is here: an installed app uses it (its runtimes), a part of its kind is in, or it runs with
// nothing to fetch (its image is here, or natively its program). Else a package's part of its kind waits, so nobody is
// given a language that nothing they use would run (paperboat#1254). `paperboat addon add` by hand still fetches it.
bool runtime_here(const std::string& runtime) {
  if (runtimes_in().contains(runtime)) return true;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec)) {
    if (f.path().extension() != ".toml") continue;
    try {
      const toml::table app = registry_entry(f.path().stem().string());
      if (const auto* rts = app["runtimes"].as_array())
        for (const auto& r : *rts)
          if (const std::string id = r.value_or(std::string()); id.substr(0, id.find('@')) == runtime) return true;
    } catch (const std::exception&) {  // an app nothing says anything of uses no language
    }
  }
  try {  // where paperboatd would run it, and whether that has to pull first
    const Catalog catalog = default_catalog();
    const Manifest* m = catalog.resolve(runtime);
    if (!m) return false;
    const json listed = daemon(*g_command).call("runtimes.list", {{"runtime", m->id()}});  // this one's images alone
    for (const auto& rt : listed.at("runtimes"))
      if (rt.value("id", "") == m->id())
        if (const std::string b = where_it_runs(listed, rt); !b.empty()) return rt["backends"][b].value("ready", false);
  } catch (const std::exception&) {  // nothing to ask: it isn't known to be here
  }
  return false;
}

std::string waits_for_runtime(const std::string& runtime) {
  const Catalog catalog = default_catalog();
  const Manifest* m = catalog.resolve(runtime);
  return "waits for an app that uses " + (m ? m->label : runtime);
}

// A package put back as it was (restore_package): a part that no longer fits waits with it, instead of the package not
// going back. Put back after its app changed (reinstall_packages), one that fails to go in waits too: an app update
// never takes a package away.
bool g_restoring = false, g_failures_wait = false;
bool in_update = false;  // an update's own installs never put right the update they are part of
struct Holding {
  bool& flag;
  const bool was;
  explicit Holding(bool& f) : flag(f), was(f) { flag = true; }
  Holding(const Holding&) = delete;
  ~Holding() { flag = was; }
};

// Whether a `host` range takes what would take the add-on. An example's names versions of its app, not of what takes it
// (Paperboat): that is looked at when the example is opened (get_app_for), and nowhere else (pb#1254).
bool host_takes(const KindHandler& h, const std::string& host) { return h.via == "example" || fits(h.version, host); }

// Why a part waits whose app or runtime is here at a version its `host` doesn't take
std::string waits_for_fit(const KindHandler& h, const std::string& host) {
  const std::string label = h.by.starts_with("app ") ? app_label(h.by.substr(4)) : h.by.substr(h.by.find(' ') + 1);
  const std::string wanted = paperboat::needed(h.version, host);
  return wanted.empty() ? "waits for a version made for " + label + " " + h.version : "waits for " + label + " " + wanted;
}

// What a plan is made against: the kinds taken here and the record. Read once for many plans in a row.
struct Here {
  std::vector<KindHandler> kinds = declared_kinds();
  std::vector<toml::table> rows = load_state();
  mutable std::map<std::string, bool> runtimes;  // runtime_here, each asked once
  bool has_runtime(const std::string& runtime) const {
    const auto [at, first] = runtimes.try_emplace(runtime, false);
    if (first) at->second = runtime_here(runtime);
    return at->second;
  }
};

// `again`: the command that tries this package again, said after a conflict's way out.
json package_plan(const PackageManifest& p, const std::string& again = "", bool replace = false, const Here& here = {}) {
  const auto& kinds = here.kinds;
  const auto& rows = here.rows;
  json addons = json::array(), problems = json::array(), deps = json::array();
  if (!fits(PAPERBOAT_VERSION, p.paperboat))  // too old for it, in the words it is said in everywhere; else what it asks for
    problems.push_back(paperboat::needed(PAPERBOAT_VERSION, p.paperboat).empty() ? p.name + " needs Paperboat " + p.paperboat + "; this is " + PAPERBOAT_VERSION : waits_words(p));
  for (const Addon& a : p.addons) {
    std::vector<const KindHandler*> by;
    for (const auto& k : kinds)
      if (k.kind == a.kind) by.push_back(&k);
    json x = {{"kind", a.kind}, {"name", a.name}, {"source", a.source.type}, {"optional", a.optional}, {"handler", nullptr}};
    if (by.size() == 1) x["handler"] = {{"by", by[0]->by}, {"label", by[0]->label}, {"version", by[0]->version}};
    std::string state, why;
    if (a.source.type == "store" || !a.edition.empty()) state = "unlicensed", why = "a paid app package: paid packages aren't switched on yet (pb#262)";
    else if (!a.built_here) {  // refused before anything is downloaded: never another machine's binaries (pb#415)
      std::string offered;
      for (const auto& src : a.sources)
        for (const auto& plat : platforms_of(src)) offered += (offered.empty() ? "" : ", ") + plat;
      state = "no-build", why = "no build for " + host_platform() + "; it is built for " + offered;
    } else if (by.size() > 1) state = g_restoring ? "pending" : "conflict", why = a.kind + " is declared by both " + by[0]->by + " and " + by[1]->by + ": one of them must go";
    else if (by.empty()) state = "pending", why = "waits for an app or runtime that takes " + a.kind;
    else if (!host_takes(*by[0], a.host)) state = "pending", why = waits_for_fit(*by[0], a.host);  // until its app is updated
    else if (!by[0]->runtime.empty() && by[0]->scope != "user") state = "skipped", why = no_user_scope(by[0]->runtime).what();
    // a runtime adds by name or URL, and a folder through add_path, which a runtime that takes files (`make`) has: a
    // made package's (#379), and a repository's subdir or an archive's folder, which paperboat fetches (P9, pb#261); a
    // whole repository at its pinned commit, where the runtime has add_url_rev (pb#260); not a folder for one that takes none
    else if (!by[0]->runtime.empty() && a.source.type == "git" && a.source.subdir.empty() && !runtime_takes_git(by[0]->runtime))
      state = "skipped", why = by[0]->runtime + " doesn't install a repository at a commit (no [packages] add_url_rev)";
    else if (!by[0]->runtime.empty() && (a.source.type == "path" || a.source.type == "url" || a.source.type == "git") && by[0]->make.empty())
      state = "skipped", why = "a runtime's " + a.kind + " from " + (a.source.type == "path" ? "a folder" : a.source.type == "url" ? "an archive"
                                                                                                                                   : "a repository's subdir") +
                               " isn't installed: " + by[0]->runtime + " takes no folder (no [packages] add_path); add it yourself, paperboat addon add " + a.kind;
    else if (a.source.type == "registry" && by[0]->runtime.empty()) state = "unsupported", why = "a registry source is for a runtime's kind";
    else if (!by[0]->runtime.empty() && !here.has_runtime(by[0]->runtime)) state = "pending", why = waits_for_runtime(by[0]->runtime);
    else state = "install", why = "→ " + by[0]->goes();
    if (state == "install" && g_take_over.has(p.name, a.kind, a.name)) why += ", in place of the one you added";
    else if (state == "install") {
      for (const auto& r : rows)
        if (same_addon(r, a.kind, a.name)) {
          const std::string owner = r["owner"].value_or(std::string("loose"));
          // a registry source is that version only: one you have at another, or at one nobody recorded, doesn't satisfy it
          // (pb#321). The package's own record isn't in the way: an update replaces it (review of pb#334).
          const std::string have = r["version"].value_or(r["there_before"].value_or(std::string()));
          std::vector<std::string> others;
          for (const auto& o : owners_of(r))
            if (o != p.name) others.push_back(o);
          const bool yours = owner == "loose" || r["yours"].value_or(false);
          const bool in_way = yours || !others.empty();
          std::string from, remove;  // the other packages that have it, and how they go
          for (std::size_t k = 0; k < others.size(); ++k) {
            from += (k ? ", " : "") + others[k];
            remove += (k ? ", then " : "") + std::string("paperboat package remove ") + others[k];
          }
          // a tool is one folder, by its name: packages share it only when it is made of the same files
          const std::string made = made_from(a.source.type, a.source.sha256, a.source.commit, a.source.subdir);
          if (by[0]->via == "tool" && !yours && !others.empty() && (made.empty() || r["made_from"].value_or(std::string()) != made)) {
            state = "conflict", why = p.name + " has another " + a.name + " than " + from + ", and a tool's name is one folder: " + remove +
                                      ", then " + (again.empty() ? "paperboat package install " + p.name : again);
          } else if (a.source.type == "registry" && !a.source.version.empty() && in_way && have != a.source.version && replace && others.empty() &&
                     !have.empty()) {
            // --replace (QA of P8, B4: Articula 0.3.0 added Modelica 4.1.0 loose, and the index's MSL 4.0.0 was refused):
            // yours goes and the package's version takes its place, in one install; a failed install puts yours back
            state = "replace", why = "replaces your " + a.name + " " + have + " with " + a.source.version + " → " + by[0]->goes();
          } else if (a.source.type == "registry" && !a.source.version.empty() && in_way && have != a.source.version) {
            state = "conflict", why = p.name + " needs " + a.name + " " + a.source.version + ", and you have " +
                                      (have.empty() ? a.name + " at a version Paperboat didn't record" : have) +
                                      (others.empty() ? " (added by you)" : " (from " + from + ")") + ": " +
                                      (others.empty() ? "paperboat addon remove " + shell_word(a.kind) + " " + shell_word(a.name) : remove) +
                                      ", then " + (again.empty() ? "paperboat package install " + p.name : again) +
                                      // yours, at a version Paperboat recorded: one install can put the package's in its place
                                      (others.empty() && !have.empty() && !again.starts_with("paperboat package update")
                                           ? "; or " + (again.empty() ? "paperboat package install " + p.name : again) + " --replace, which puts " +
                                                 a.source.version + " in its place"
                                           : "");
          } else if (owner == "loose") state = "adopt", why = "already added: it becomes the package's too";
          else state = "share", why = "came with package " + owner + ": shared, removed with the last package that needs it";
        }
    }
    // An app's folder holds one version. A copy at another one that no package put there is never adopted, which would
    // record a version that isn't on disk: an older one gives way to the package's, a newer one stays unless --replace.
    if (const std::string have = (state == "install" || state == "adopt") && by[0]->via == "app" ? app_copy_version(a.name) : ""; !have.empty()) {
      const std::string wants = addon_version(a, p);
      if (const int cmp = compare_versions(have, wants); cmp < 0 || (cmp > 0 && replace))
        state = "replace", why = "replaces your " + a.name + " " + have + " with " + wants + " → " + by[0]->goes();
      else if (cmp > 0)
        state = "conflict", why = p.name + " has " + a.name + " " + wants + ", and you have " + have + ", which is newer: it stays; " +
                                  (again.empty() ? "paperboat package install " + p.name : again) + " --replace puts " + wants + " in its place";
    }
    // an app that builds an add-on here says so before anything is fetched, and what of it this computer lacks (pb#444)
    // one that provides nothing, a toolkit with no blocks, has nothing to build
    if (const bool goes_in = state == "install" || state == "replace"; goes_in && a.plugin.url.empty() && !a.provides.empty())
      if (const BuildNeeds needs = build_needs(by[0]->builds); !needs.all.empty()) {
        why += ", built on this computer with " + needs.all;
        if (!needs.missing.empty()) why += "; " + needs.missing;
        if (!needs.missing.empty() && !a.optional && !g_failures_wait)
          problems.push_back(a.kind + " " + a.name + " is built on this computer, and " + needs.missing + (needs.install.empty() ? "" : ": " + needs.install));
      }
    if (!a.optional && state == "unsupported") problems.push_back(a.kind + " " + a.name + ": " + why);
    if (!a.optional && state == "conflict") problems.push_back(a.kind + " " + a.name + ": " + why);
    x["state"] = state, x["why"] = why;
    addons.push_back(std::move(x));
  }
  // a part with no build for this computer isn't offered here; it stops the package only when nothing else of it is for
  // this computer
  if (std::ranges::none_of(addons, [](const json& x) {
        const std::string state = x["state"];
        return state == "install" || state == "adopt" || state == "share" || state == "replace" || state == "pending";
      }))
    for (std::size_t i = 0; i < p.addons.size(); ++i)
      if (const Addon& x = p.addons[i]; !x.optional && addons[i]["state"] == "no-build")
        problems.push_back(x.kind + " " + x.name + ": " + addons[i]["why"].get<std::string>());
  for (const auto& [name, range] : p.dependencies) deps.push_back({{"name", name}, {"range", range}});
  return {{"dry_run", true}, {"ok", problems.empty()}, {"package", to_json(p)}, {"addons", addons}, {"dependencies", deps}, {"problems", problems}};
}

int package_manifest_info(Args& a) {
  const PackageManifest p = package_from(a.get("--from"));
  if (a.json_out) return print_json(to_json(p)), 0;
  std::cout << p.name << " " << p.version << (p.label.empty() ? "" : "  " + p.label) << "\n";
  if (!p.description.empty()) std::cout << p.description << "\n";
  std::cout << "licence " << (p.license.empty() ? "(none)" : p.license) << (p.publisher.empty() ? "" : " · publisher " + p.publisher)
            << (p.paperboat.empty() ? "" : " · Paperboat " + p.paperboat) << "\n";
  std::cout << (p.addons.empty() ? "no app packages" : "app packages:") << "\n";
  // columns as wide as the longest kind and name (at least 16), two spaces apart (QA of P8, B10)
  std::size_t kind_w = 16, name_w = 16;
  for (const Addon& x : p.addons) kind_w = std::max(kind_w, x.kind.size()), name_w = std::max(name_w, x.name.size());
  for (const Addon& x : p.addons) {
    const auto& s = x.source;
    const std::string where = s.type == "git" ? "git " + (s.tag.empty() ? s.commit.substr(0, 7) : s.tag) : s.type == "url"    ? "archive"
                                                                                                       : s.type == "path"     ? s.path
                                                                                                       : s.type == "registry" ? s.registry + " " + s.version
                                                                                                                              : "store";
    std::cout << "  " << std::left << std::setw(int(kind_w + 2)) << x.kind << std::setw(int(name_w + 2)) << x.name << where << (x.optional ? " · optional" : "")
              << (x.edition.empty() ? "" : " · " + x.edition + " edition") << "\n";
  }
  for (const auto& [name, range] : p.dependencies) std::cout << "needs " << name << " " << range << "\n";
  if (p.paid()) std::cout << "paid: " << p.entitlement[0] << " (not switched on yet, pb#262)\n";
  std::cout << "\nplan it: paperboat package install --from " << a.get("--from") << " --dry-run\n";
  return 0;
}

// ── loose add-ons (pb#254): `paperboat addon` sends one add-on to the one that declares its kind, with no package
// around it, and records it in <home>/packages/installed.toml, the one record of what packages and loose add-ons put
// where (owner: a package's name, or "loose"). ──

std::set<std::string> known_kinds(const fs::path& folder) {
  std::set<std::string> out;
  try {
    for (const auto& k : declared_kinds()) out.insert(k.kind);
  } catch (const std::exception&) {  // a registry that can't be read: what else is here
  }
  std::error_code ec;
  if (fs::is_regular_file(folder / "addons.toml", ec)) try {
      for (const auto& h : entries(toml::parse_file((folder / "addons.toml").string()), "handles"))
        if (const auto k = h["kind"].value<std::string>()) out.insert(*k);
    } catch (const std::exception&) {
    }
  try {
    for (const auto& e : app_entries())
      for (const auto& k : app_hosts(e)) out.insert(k);
  } catch (const std::exception&) {
  }
  return out;
}

const KindHandler& the_handler(const std::vector<KindHandler>& kinds, const std::string& kind) {
  std::vector<const KindHandler*> by;
  for (const auto& k : kinds)
    if (k.kind == kind) by.push_back(&k);
  if (by.empty()) throw say("paperboat.msg.no-kind-taker", {{"kind", kind}}, 2);
  if (by.size() > 1) throw say("paperboat.msg.kind-twice", {{"kind", kind}, {"first", by[0]->by}, {"second", by[1]->by}}, 2);
  return *by[0];
}

const KindHandler* taker_now(const std::vector<KindHandler>& kinds, const std::string& kind);
// What a waiting add-on (`row`) can go into now: taker_now, at a version its `host` takes; a runtime's only where its
// language is here.
const KindHandler* takes_waiting(const std::vector<KindHandler>& kinds, const toml::table& row) {
  const KindHandler* h = taker_now(kinds, row["kind"].value_or(std::string()));
  return h && host_takes(*h, row["host"].value_or(std::string())) && (h->runtime.empty() || runtime_here(h->runtime)) ? h : nullptr;
}
fs::path state_file() { return packages_root() / "installed.toml"; }

// The record: [[addon]] (what is where, and whose) and [[package]] (the packages installed: name, version, source,
// commit, dependencies).
struct State {
  std::vector<toml::table> addons, packages;
};

std::vector<std::string> owners_of(const toml::table& r);
void set_owners(toml::table& r, const std::vector<std::string>& owners);

// ── an install that is cut short ──
// What an install does is written down before its first change, in <home>/packages/installing/<name>.toml, and the note
// goes when the install is over. One that is left is of an install that was killed, or whose computer went off: the next
// command that changes packages takes back what had gone in (take_back_installs), and until then a command that only
// reads is given the record as it was (as_it_was).
struct InstallNote {
  std::string name, version;          // what was asked for
  std::int64_t pid = ::getpid();      // its command, in
  std::string boot = paths::boot_id();  // this boot
  std::vector<std::string> packages;  // what it puts in: that, and each package that comes with it
  std::vector<toml::table> replaced;  // your records it takes the place of
  std::vector<AppSwap> apps;          // the apps it puts in place
  std::vector<toml::table> was;       // the records an update in it took out, as they were, in the order they went
  // the app package it is adding, in no record until it is in: whether it is new to the app that takes it, or what the
  // runtime that takes it had ("<name>@<version>")
  std::string kind, adding;
  bool runtime = false, fresh = false;
  std::vector<std::string> had;
  bool left = false;  // something of it couldn't be taken back
  bool step = false;  // a step of an update, or of installing add-ons again: taking it back isn't said
  fs::path at;        // its file

  static fs::path folder() { return packages_root() / "installing"; }
  bool has(const std::string& package) const { return std::ranges::find(packages, package) != packages.end(); }
  void write() const {
    const auto list = [](const std::vector<std::string>& from) {
      toml::array out;
      for (const auto& x : from) out.push_back(x);
      return out;
    };
    toml::table t{{"name", name}, {"version", version}, {"pid", pid}, {"boot", boot}, {"packages", list(packages)}};
    if (step) t.insert("step", true);
    if (!adding.empty()) t.insert("adding", toml::table{{"kind", kind}, {"name", adding}, {"runtime", runtime}, {"fresh", fresh}, {"had", list(had)}});
    toml::array yours, swaps;
    for (const auto& r : replaced) yours.push_back(r);
    for (const auto& x : apps) swaps.push_back(toml::table{{"name", x.app}, {"had", x.had}, {"marker", x.marker}});
    if (!yours.empty()) t.insert("replaced", std::move(yours));
    if (!swaps.empty()) t.insert("app", std::move(swaps));
    toml::array before;
    for (const auto& r : was) before.push_back(r);
    if (!before.empty()) t.insert("was", std::move(before));
    std::ostringstream out;
    out << "# An install under way. Left behind, it was cut short: the next paperboat command that changes packages takes it back.\n"
        << t << "\n";
    fs::create_directories(folder());
    write_whole(at, out.str());
  }
  static InstallNote read(const fs::path& from) {
    const toml::table t = toml::parse_file(from.string());
    InstallNote n;
    n.at = from, n.name = t["name"].value_or(from.stem().string()), n.version = t["version"].value_or(std::string()), n.pid = t["pid"].value_or(std::int64_t{0}), n.boot = t["boot"].value_or(std::string());
    n.packages = strings_of(t.get("packages")), n.replaced = entries(t, "replaced"), n.was = entries(t, "was"), n.step = t["step"].value_or(false);
    for (const auto& x : entries(t, "app")) n.apps.push_back({x["name"].value_or(std::string()), x["had"].value_or(false), x["marker"].value_or(std::string())});
    if (const auto* x = t["adding"].as_table()) {
      n.kind = (*x)["kind"].value_or(std::string()), n.adding = (*x)["name"].value_or(std::string());
      n.runtime = (*x)["runtime"].value_or(false), n.fresh = (*x)["fresh"].value_or(false), n.had = strings_of(x->get("had"));
    }
    return n;
  }
};
InstallNote* g_note = nullptr;  // the one of the install this command is in the middle of

std::vector<fs::path> install_notes() {
  std::vector<fs::path> out;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(InstallNote::folder(), ec))
    if (f.path().extension() == ".toml") out.push_back(f.path());
  std::ranges::sort(out);
  return out;
}

// The installs that were cut short, for a command that only reads: one whose command still runs isn't.
std::vector<InstallNote> installs_cut_short() {
  std::vector<InstallNote> out;
  for (const auto& f : install_notes()) try {
      InstallNote n = InstallNote::read(f);
      if (n.pid <= 0 || n.boot != paths::boot_id() || (::kill(static_cast<pid_t>(n.pid), 0) != 0 && errno == ESRCH)) out.push_back(std::move(n));
    } catch (const std::exception&) {  // it ended meanwhile
    }
  return out;
}

// The record without what an install that was cut short had put in, for a command that only reads: said, once.
State as_it_was(State s) {
  static std::set<std::string> told;
  for (const InstallNote& n : installs_cut_short()) {
    if (!n.step && told.insert(n.name).second)
      std::cerr << "paperboat: " << said::words("paperboat.msg.install-cut-short", {{"package", n.name}, {"version", n.version}}) << "\n";
    std::erase_if(s.packages, [&](const toml::table& r) { return n.has(r["name"].value_or(std::string())); });
    std::vector<toml::table> rows;
    for (auto& r : s.addons) {
      auto owners = owners_of(r);
      const bool its = std::erase_if(owners, [&](const std::string& o) { return n.has(o); }) > 0;
      if (owners.empty() && (its ? !r["yours"].value_or(false) : n.has(r["pending_owner"].value_or(std::string())))) continue;
      if (its) set_owners(r, owners);
      rows.push_back(std::move(r));
    }
    s.addons = std::move(rows);
    for (const auto& r : n.replaced) {
      std::erase_if(s.addons, [&](const toml::table& x) { return same_addon(x, r["kind"].value_or(std::string()), r["name"].value_or(std::string())); });
      s.addons.push_back(r);
    }
    for (const auto& r : n.was) {  // one it was updating is as it was
      std::erase_if(s.packages, [&](const toml::table& x) { return x["name"].value_or(std::string()) == r["name"].value_or(std::string()); });
      s.packages.push_back(r);
    }
  }
  return s;
}

State record_on_disk() {
  const fs::path file = state_file();
  std::error_code ec;
  if (!fs::exists(file, ec)) return {};
  try {
    const toml::table t = toml::parse_file(file.string());
    return {entries(t, "addon"), entries(t, "package")};
  } catch (const std::exception& e) {
    throw say("paperboat.msg.unreadable-fix", {{"file", file.string()}, {"error", e.what()}});
  }
}
State load_all() { return writes_held() > 0 ? record_on_disk() : as_it_was(record_on_disk()); }

// shortcut: two `addon` commands at once can lose one's record (the last write wins); add a lock when packages
// install in the background (pb#258)
void save_all(const State& s) {
  // the class closed (NEW-3): a command that writes the record without the write lock is this build's mistake
  if (writes_held() == 0) throw std::logic_error("installed.toml written without the packages write lock");
  toml::array addons, packages;
  for (const auto& r : s.addons) addons.push_back(r);
  for (const auto& r : s.packages) packages.push_back(r);
  std::ostringstream out;
  out << "# What Paperboat packages and loose app packages installed, and where (pb#254). Written by paperboat: edit with\n"
         "# `paperboat addon` and `paperboat package`.\n\n"
      << [&] {  // an empty list is left out, so the file is [[package]] and [[addon]] tables only
           toml::table t;
           if (!packages.empty()) t.insert("package", packages);
           if (!addons.empty()) t.insert("addon", addons);
           return t;
         }()
      << "\n";
  write_whole(state_file(), out.str());
  list_touched();
}

std::vector<toml::table> load_state() { return load_all().addons; }

json recorded_origins(const std::string& runtime) {
  json out = json::object();
  std::set<std::string> kinds;
  for (const auto& k : declared_kinds())
    if (k.runtime == runtime) kinds.insert(k.kind);
  if (kinds.empty()) return out;
  for (const auto& r : load_all().addons) {
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string()), src = r["source"].value_or(std::string());
    if (!kinds.contains(kind) || name.empty() || src.empty()) continue;
    // what was typed: an absolute folder, a git address (url@tag), else the registry's name (or a doctor's note)
    const bool folder = src.front() == '/' || (src.size() > 2 && src[1] == ':' && (src[2] == '\\' || src[2] == '/'));
    const bool git = src.find("://") != std::string::npos || src.starts_with("git@");
    if (folder || git) out[name] = {{"kind", folder ? "folder" : "git"}, {"where", src}};
  }
  return out;
}

void save_state(const std::vector<toml::table>& rows) {
  State s = load_all();
  s.addons = rows;
  save_all(s);
}

bool same_addon(const toml::table& r, const std::string& kind, const std::string& name) {
  return r["kind"].value_or(std::string()) == kind && r["name"].value_or(std::string()) == name;
}

// The packages an add-on came with (review of pb#273, pb#274): `owners`, every package that needs it, and `owner`, the
// first of them or "loose". `yours`: you had added it before a package adopted it, so it stays when they go.
std::vector<std::string> owners_of(const toml::table& r) {
  std::vector<std::string> out;
  if (const auto* o = r["owners"].as_array()) {
    for (const auto& v : *o)
      if (v.is_string()) out.push_back(*v.value<std::string>());
  } else if (const std::string owner = r["owner"].value_or(std::string("loose")); owner != "loose" && !owner.empty()) {
    out.push_back(owner);
  }
  return out;
}

void set_owners(toml::table& r, const std::vector<std::string>& owners) {
  toml::array arr;
  for (const auto& o : owners) arr.push_back(o);
  r.insert_or_assign("owner", owners.empty() ? std::string("loose") : owners[0]);
  if (owners.empty()) r.erase("owners");
  else r.insert_or_assign("owners", arr);
}

bool owned_by(const toml::table& r, const std::string& package) {
  const auto owners = owners_of(r);
  return std::ranges::find(owners, package) != owners.end();
}

json addon_json(const toml::table& r) {
  json j = json::object();
  for (const char* k : {"kind", "name", "owner", "by", "source", "commit", "version", "there_before", "added", "why"}) j[k] = r[k].value_or(std::string());
  j["state"] = r["state"].value_or(std::string("installed"));
  j["owners"] = owners_of(r);
  if (const auto failed = r["failed"].value<std::string>()) j["failed"] = *failed;  // a waiting one's last try (pb#444)
  return j;
}

// `<url>@<tag>`: the tag is after the last / or : (so git@host:org/x.git has none)
std::pair<std::string, std::string> git_tag(const std::string& s) {
  const auto at = s.rfind('@'), cut = s.find_last_of("/:");
  if (at == std::string::npos || (cut != std::string::npos && at < cut)) return {s, ""};
  return {s.substr(0, at), s.substr(at + 1)};
}

// The library's fetch (paperboat/fetch.hpp), its errors as the CLI's.
std::string fetch_git(const std::string& url, const std::string& tag, const fs::path& dir, const std::string& pin = "", const std::string& only = "",
                      const network::Wait& wait = network::kInstall) {
  try {
    return paperboat::fetch_git(url, tag, dir, pin, only, wait);
  } catch (const FetchError& e) {
    throw Failure(e.what(), e.code);
  }
}
std::string tag_commit(const std::string& url, const std::string& tag) {
  try {
    return paperboat::tag_commit(url, tag);
  } catch (const FetchError& e) {
    throw Failure(e.what(), e.code);
  }
}

void refuse_links_out(const fs::path& dir, const std::string& what) {
  try {
    paperboat::refuse_links_out(dir, what);
  } catch (const FetchError& e) {
    throw Failure(e.what(), e.code);
  }
}

// An add-on's prebuilt plugin (simplicial#412) in the cache, by its sha256: <home>/cache/plugins/<sha256>/<its file's name>,
// fetched when it isn't there or isn't those bytes, and checked. Bytes that aren't the pinned ones are never kept and
// never reach the app: Failure, naming the file.
fs::path fetch_plugin(const std::string& url, const std::string& sha256) {
  // its folder is named by it: only a SHA-256 names one (a waiting add-on's comes back from the state file)
  if (sha256.size() != 64 || sha256.find_first_not_of("0123456789abcdef") != std::string::npos)
    throw say("paperboat.msg.plugin-bad-sha256", {{"sha256", sha256}});
  std::string file = url.substr(url.find_last_of('/') + 1);
  file = file.substr(0, file.find_first_of("?#"));
  if (file.empty() || !valid_addon_name(file)) file = "plugin";
  const fs::path to = paths::home() / "cache" / "plugins" / sha256 / file;
  std::error_code ec;
  if (fs::is_regular_file(to, ec) && update::sha256_file(to) == sha256) return to;
  fs::remove(to, ec);
  fs::create_directories(to.parent_path(), ec);
  fs::path part = to;
  part += ".part";
  const console::Progress line("download " + file);
  std::cerr << "downloading " << file << "\n";
  fs::path headers = part;
  headers += ".headers";
  ProcessResult r;
  {
    const HowFar far(file, part, 0, headers);
    r = network::curl(release_curl({"--retry", "2", "-D", headers.string(), "-o", part.string(), url}), network::kInstall);
  }
  fs::remove(headers, ec);
  if (!r.ok()) {
    fs::remove(part, ec);
    throw say("paperboat.msg.plugin-not-fetched", {{"file", file}, {"url", url}, {"error", r.stderr_text.substr(0, r.stderr_text.find('\n'))}});
  }
  if (const std::string got = update::sha256_file(part); got != sha256) {
    fs::remove(part, ec);
    throw say("paperboat.msg.plugin-sha256-differs", {{"file", file}, {"url", url}, {"got", got}, {"sha256", sha256}});
  }
  fs::rename(part, to, ec);
  if (ec) throw say("paperboat.msg.plugin-not-kept", {{"file", file}, {"folder", to.parent_path().string()}, {"error", ec.message()}});
  return to;
}

// An app's install/remove/list words, {name} and {dir} filled in, run by its cli; its output goes to stderr as it runs.
// `version`: the version the add-on has in its package, told the app in PAPERBOAT_ADDON_VERSION (QA's N2: Simplicial
// recorded a toolkit installed from a folder as "local"); none for a loose add-on, which an app takes as it is.
std::optional<std::set<std::string>> installed_by(const KindHandler& h, std::string& error);  // below, with the list
std::vector<std::string> handler_said;  // run_handler's last lines
// `plugin`: the add-on's prebuilt plugin, fetched and checked (fetch_plugin), told the app in PAPERBOAT_ADDON_PLUGIN
// (simplicial#412: a toolkit's <name>.plugin.wasm, so Simplicial builds nothing); an app that doesn't read it builds as before.
// `quiet`: what it says isn't shown, only kept (handler_why).
int run_handler(const KindHandler& h, const std::vector<std::string>& words, const std::string& name, const fs::path& dir, const std::string& version = "",
                const std::string& plugin = "", bool quiet = false) {
  std::vector<std::string> argv{h.cli.string()};
  for (std::string w : words) {
    for (const auto& [key, value] : {std::pair<std::string, std::string>{"{name}", name}, {"{dir}", dir.string()}})
      for (auto i = w.find(key); i != std::string::npos; i = w.find(key, i + value.size())) w.replace(i, key.size(), value);
    argv.push_back(w);
  }
  std::vector<std::pair<std::string, std::string>> env;
  if (!version.empty()) env.emplace_back("PAPERBOAT_ADDON_VERSION", version);
  if (!plugin.empty()) env.emplace_back("PAPERBOAT_ADDON_PLUGIN", plugin);
  handler_said.clear();
  return ProcessRunner::run_stream(argv, {}, env, [quiet](std::string_view, std::string_view line) {
    if (!quiet) std::cerr << line << "\n";
    if (line.find_first_not_of(" \t\r") == std::string_view::npos) return;
    handler_said.emplace_back(line);
    if (handler_said.size() > 2) handler_said.erase(handler_said.begin()); }, {}, /*forward_signals=*/true);
}

// What the handler said last (its last two lines), for a failure's why: the app's own error, not only its exit code
std::string handler_why() {
  std::string out;
  for (const auto& l : handler_said) out += (out.empty() ? "" : " ") + l;
  return out;
}

int addon_kinds(Args& a) {
  json out = json::array();
  for (const auto& k : declared_kinds())
    // make: the file endings `package make` turns into this kind's add-ons (an app's Make a package… lists the files
    // something takes from them; malachite#204)
    out.push_back({{"kind", k.kind}, {"by", k.by}, {"label", k.label}, {"scope", k.scope}, {"version", k.version}, {"make", k.make}});
  if (a.json_out) return print_json(out), 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& k : out) rows.push_back({k["kind"], k["by"], k["label"], k["scope"]});
  print_table({"KIND", "BY", "WHERE IT GOES", "SCOPE"}, rows);
  return 0;
}

// A word as a shell takes it back: as it is when it can be, else in single quotes (a command said to type instead).
std::string shell_word(const std::string& w) {
  if (!w.empty() && std::ranges::all_of(w, [](char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) || std::string("_./:@%+=,-").find(ch) != std::string::npos;
      }))
    return w;
  std::string q = "'";
  for (const char ch : w) q += ch == '\'' ? std::string("'\\''") : std::string(1, ch);
  return q + "'";
}

// ── folders of a package's that Paperboat copies for itself, read-only on disk and replaced whole on update: an
// `example` add-on at <home>/examples/<package>/<example> (pb#296: it opens read-only; Copy makes the user's own), and
// a `tool`, programs that apps run, at <home>/tools/<name>. ──

fs::path example_folder(const std::string& id) {
  const auto slash = id.find('/');
  return paths::home() / "examples" / id.substr(0, slash) / id.substr(slash + 1);
}

fs::path tool_folder(const std::string& name) { return paths::home() / "tools" / name; }

// Write bits off (an installed folder) or back on (before it is replaced or removed); links are left as they are.
void set_writable(const fs::path& dir, bool writable) {
  std::error_code ec;
  if (!fs::exists(dir, ec)) return;
  const auto bits = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
  const auto set = [&](const fs::path& p) {
    if (fs::is_symlink(p, ec)) return;
    if (writable) fs::permissions(p, fs::perms::owner_write, fs::perm_options::add, ec);
    else fs::permissions(p, bits, fs::perm_options::remove, ec);
  };
  if (writable) set(dir);  // a folder first, so what is in it can be listed and changed
  for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) set(it->path());
  if (!writable) set(dir);
}

// A read-only folder goes. Only its folders get write bits back, which is all that takes: a file's bits may be the
// cache's too (a tool's file is a hard link to it).
void remove_read_only(const fs::path& dir, std::error_code& ec) {
  const auto open = [](const fs::path& p) {
    std::error_code e;
    if (fs::is_directory(fs::symlink_status(p, e))) fs::permissions(p, fs::perms::owner_write, fs::perm_options::add, e);
  };
  open(dir);
  for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) open(it->path());
  fs::remove_all(dir, ec);
}
void remove_read_only(const fs::path& dir) {
  std::error_code ec;
  remove_read_only(dir, ec);
  if (ec) throw say("paperboat.msg.cant-remove", {{"path", dir.string()}, {"error", ec.message()}});
}

// A tool's files in `to`: hard links where `from` is in Paperboat's own cache (an archive stays unpacked there, and a
// compiler is hundreds of MB), else copies. A link stays a link, and must say its place from where it stands: a full
// path would lead back to a folder that may go when the install ends.
void copy_tool(const fs::path& from, const fs::path& to) {
  const fs::path cache = fs::weakly_canonical(paths::home() / "cache"), in_cache = fs::weakly_canonical(from).lexically_relative(cache);
  const bool cached = !in_cache.empty() && *in_cache.begin() != "..";
  fs::create_directory(to);
  for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it) {  // never into a link
    const fs::path below = it->path().lexically_relative(from), at = to / below;
    if (it->is_symlink()) {
      if (const fs::path target = fs::read_symlink(it->path()); target.is_absolute())
        throw say("paperboat.msg.tool-link-full-path", {{"link", below.string()}, {"to", target.string()}}, 2);
      fs::copy_symlink(it->path(), at);
    } else if (it->is_directory()) {
      fs::create_directory(at);
    } else {
      std::error_code ec;
      if (cached) fs::create_hard_link(it->path(), at, ec);
      if (!cached || ec) fs::copy_file(it->path(), at);
    }
  }
}

// `from` as <to>, by `copy` (an example's leaves what a build or a run left, as `example copy` does): written beside it
// and swapped in, so a session open on the old one never sees half a folder. A failure on the way leaves nothing of its
// own: the half-copied folder goes, the one before is put back, and the folder around goes again when this made it
// (review of #398).
void install_folder(const fs::path& from, const fs::path& to, void (*copy)(const fs::path&, const fs::path&)) {
  const fs::path incoming = to.parent_path() / ("." + to.filename().string() + ".in"), old = to.parent_path() / ("." + to.filename().string() + ".old");
  std::error_code ec;
  const bool made = !fs::exists(to.parent_path(), ec);
  fs::create_directories(to.parent_path());
  try {
    remove_read_only(incoming);
    remove_read_only(old);
    copy(from, incoming);
    if (fs::exists(to, ec)) {
      // a folder without its write bit can't be renamed (macOS). Only the folder: a tool's files are the cache's too
      if (fs::is_directory(fs::symlink_status(to, ec))) fs::permissions(to, fs::perms::owner_write, fs::perm_options::add, ec);
      fs::rename(to, old);
    }
    fs::rename(incoming, to);
  } catch (...) {
    std::error_code e;
    if (!fs::exists(to, e) && fs::exists(old, e)) {
      fs::rename(old, to, e);
      set_writable(to, false);
    }
    remove_read_only(incoming, e);
    if (made && fs::is_empty(to.parent_path(), e)) fs::remove(to.parent_path(), e);
    throw;
  }
  set_writable(to, false);
  remove_read_only(old);
}

// An installed folder goes, and what a killed copy left beside it.
void remove_installed(const fs::path& dir) {
  const std::string beside = (dir.parent_path() / ("." + dir.filename().string())).string();
  for (const auto& d : {dir, fs::path(beside + ".in"), fs::path(beside + ".old")}) remove_read_only(d);
}

// Only a valid add-on name: a hand-edited or broken record never reaches outside <home>/tools.
void remove_tool(const std::string& name) {
  if (!valid_addon_name(name)) {
    std::cerr << "paperboat: '" << name << "' isn't a tool's name: no folder is removed for it\n";
    return;
  }
  remove_installed(tool_folder(name));
}

// An installed example's folder goes; its package's folder too once it is empty.
// Only an id of two names, each one a valid add-on name: a hand-edited or broken record never reaches outside
// <home>/examples (review of #398).
void remove_example(const std::string& id) {
  const auto slash = id.find('/');
  if (slash == std::string::npos || !valid_addon_name(id.substr(0, slash)) || !valid_addon_name(id.substr(slash + 1))) {
    std::cerr << "paperboat: '" << id << "' isn't an example's id: no folder is removed for it\n";
    return;
  }
  const fs::path dir = example_folder(id);
  remove_installed(dir);
  std::error_code ec;
  if (fs::is_empty(dir.parent_path(), ec)) fs::remove(dir.parent_path(), ec);
}

// The installed examples (<home>/examples/<package>/<example>), each as `examples` gives it, with whose it is from its
// record: a package's (`source` package, its `package` and `version`), or a loose one's (`local`). A folder no record
// names isn't listed (package doctor says so).
std::vector<json> package_examples(bool pending) {
  const fs::path root = paths::home() / "examples";
  std::error_code ec;
  if (!fs::is_directory(root, ec)) return {};
  const auto kinds = example_kinds();
  const State s = load_all();
  std::vector<json> out;
  for (auto& x : examples(root, pending)) {
    const auto r = std::ranges::find_if(s.addons, [&](const toml::table& t) {
      return kinds.contains(t["kind"].value_or(std::string())) && t["name"].value_or(std::string()) == x["id"].get<std::string>();
    });
    if (r == s.addons.end()) continue;
    const auto owners = owners_of(*r);
    x["source"] = owners.empty() ? "local" : "package", x["package"] = nullptr, x["version"] = nullptr;
    if (!owners.empty()) {
      x["package"] = owners[0];
      for (const auto& p : s.packages)
        if (p["name"].value_or(std::string()) == owners[0]) x["version"] = p["version"].value_or(std::string());
    }
    x["root"] = root.string();
    out.push_back(std::move(x));
  }
  return out;
}

std::string provided_by(const std::string& kind, const std::string& name);
std::optional<std::pair<std::string, std::string>> component_name(const std::string& source);
std::vector<std::string> package_owners_of_component(const std::string& kind, const std::string& name);

// packages() for a runtime's kind with nothing printed: what it lists afterwards.
json packages_quietly(Args a, const std::string& op, const std::vector<std::string>& pos) {
  a.pos = pos, a.json_out = true;
  std::ostringstream quiet;
  auto* const out = std::cout.rdbuf(quiet.rdbuf());
  try {
    packages(a, op);
  } catch (...) {
    std::cout.rdbuf(out);
    throw;
  }
  std::cout.rdbuf(out);
  return last_packages;
}

// The same package, by its name as a runtime's list may write it: pip takes PyYAML and pyyaml, py_yaml and py-yaml for one.
bool same_package(std::string_view a, std::string_view b) {
  const auto plain = [](char ch) { return ch == '_' || ch == '.' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); };
  return std::ranges::equal(a, b, {}, plain, plain);
}

// The version a record has: the one its add put in, else the one it found there. "" where it noted neither.
std::string recorded_version(const toml::table& r) {
  const std::string v = r["version"].value_or(std::string());
  return v.empty() ? r["there_before"].value_or(std::string()) : v;
}

// What came with a runtime's add, on its record as "name@version" (pb#477: omc installs a library's dependencies, and
// keeps a folder per version, so only the record says what to take out with it).
std::vector<std::string> brought_of(const toml::table& r) {
  std::vector<std::string> out;
  if (const auto* list = r["brought"].as_array())
    for (const auto& e : *list)
      if (const auto v = e.value<std::string>()) out.push_back(*v);
  return out;
}

// What came with `gone`'s add goes on to the last one added of its kind since, which found it there and may use it: only
// that one's going takes it out then. False when none was added since, or that one is what came.
bool pass_on(std::vector<toml::table>& rows, const toml::table& gone, const std::string& entry) {
  const std::string kind = gone["kind"].value_or(std::string());
  const auto last = std::find_if(rows.rbegin(), rows.rend(), [&](const toml::table& r) { return r["kind"].value_or(std::string()) == kind; });
  const std::string name = last == rows.rend() ? "" : (*last)["name"].value_or(std::string());
  if (name.empty() || name == gone["name"].value_or(std::string()) || entry.starts_with(name + "@")) return false;
  if (!last->contains("brought")) last->insert("brought", toml::array{});
  if (std::ranges::count(brought_of(*last), entry) == 0) (*last)["brought"].as_array()->push_back(entry);
  return true;
}

// Takes out what came with `gone`'s add, as that version of it goes. What another record names stays: one added since
// (it "was there before") takes it over, so that removing it takes it out.
void remove_brought(const Args& a, const std::string& runtime, const toml::table& gone, std::vector<toml::table>& rows) {
  const auto brought = brought_of(gone);
  if (brought.empty()) return;
  const std::string kind = gone["kind"].value_or(std::string()), by = gone["name"].value_or(std::string());
  const json listed = packages_quietly(a, "list", {runtime});
  for (const auto& entry : brought) {
    const auto at = entry.rfind('@');
    const std::string name = entry.substr(0, at), version = entry.substr(at + 1);
    bool held = false;
    for (auto& r : rows) {
      if (r["kind"].value_or(std::string()) != kind || same_addon(r, kind, by)) continue;
      if (std::ranges::count(brought_of(r), entry)) held = true;
      if (!same_addon(r, kind, name)) continue;
      if (r["there_before"].value_or(std::string()) == version) r.erase("there_before"), r.insert_or_assign("version", version);
      if (r["version"].value_or(std::string()) == version) held = true;
    }
    if (held || std::ranges::none_of(listed, [&](const json& p) { return p["name"] == name && p["version"] == version; }) ||
        pass_on(rows, gone, entry)) continue;
    try {
      packages_quietly(a, "remove", {runtime, entry});
      std::cerr << "removed " << name << " " << version << ": it came with " << by << "\n";
    } catch (const std::exception& e) {
      std::cerr << "paperboat: " << name << " " << version << " stays on disk: " << e.what() << "\n";
    }
  }
}

// One package of a runtime's list, as `package add` takes it.
std::string listed_as(const json& p) { return p["name"].get<std::string>() + "@" + p["version"].get<std::string>(); }

// What the install under way adds next, in its note: written before anything of it changes.
void note_adding(const std::string& kind, const std::string& name, bool runtime, bool fresh, std::vector<std::string> had) {
  if (!g_note) return;
  g_note->kind = kind, g_note->adding = name, g_note->runtime = runtime, g_note->fresh = fresh, g_note->had = std::move(had);
  g_note->write();
}
void note_app(const AppSwap& swap) {
  if (g_note) g_note->apps.push_back(swap), g_note->write();
}
// An app the install under way had put aside, and that isn't back in its place.
bool app_still_aside() {
  std::error_code ec;
  return g_note && std::ranges::any_of(g_note->apps, [&](const AppSwap& x) { return x.had && fs::exists(fs::symlink_status(put_aside(x.app), ec)); });
}

// An install from before its first change until it is over: written down, with each package that comes with it. One
// inside another's (what a package needs, what comes with an app) is in that one's note; an update's own and a pin
// move's are in the journal they have already.
fs::path update_journal(const std::string& name);
class Installing {
  std::optional<InstallNote> own_;
  bool in_ = false;
  std::size_t swaps_ = g_app_swaps.size();

 public:
  // `updates`: it updates a package on the way, which no journal of `name`'s keeps
  Installing(const std::string& name, const std::string& version, bool updates = false) {
    std::error_code ec;
    if (!updates && fs::exists(update_journal(name), ec)) return;
    if (!g_note) {
      own_.emplace();
      own_->name = name, own_->version = version, own_->step = g_restoring || in_update || g_unfinished;
      own_->at = InstallNote::folder() / (name + ".toml");
      for (int i = 2; fs::exists(own_->at, ec); ++i) own_->at = InstallNote::folder() / (name + "~" + std::to_string(i) + ".toml");
      g_note = &*own_;
    }
    in_ = true;
    if (!g_note->has(name)) g_note->packages.push_back(name);
    g_note->write();
  }
  ~Installing() {
    if (own_ && g_note == &*own_) g_note = nullptr;
  }
  Installing(const Installing&) = delete;
  Installing& operator=(const Installing&) = delete;
  // Done: the outermost's note goes, then what its apps took the place of. One from before that couldn't be taken back
  // whole asks for none of its packages any more, and goes when it has no other.
  void done() {
    if (own_)
      for (const auto& f : install_notes()) try {
          InstallNote old = InstallNote::read(f);
          if (f == own_->at || std::erase_if(old.packages, [&](const std::string& p) { return own_->has(p); }) == 0) continue;
          if (std::error_code ec; old.packages.empty()) fs::remove(f, ec);
          else old.write();
        } catch (const std::exception&) {  // unreadable: said by the command that tries to take it back
        }
    over();
  }
  // Taken back whole.
  void over() {
    if (!own_) return;
    test_die("install-over");
    std::error_code ec;
    fs::remove(own_->at, ec);
    g_note = nullptr;
    drop_put_aside(swaps_);
  }
  // Something is left that couldn't be taken back: the note stays for the next command that changes packages.
  void leave() {
    if (in_ && g_note) g_note->left = true;
  }
  bool left() const { return own_ && own_->left; }
};

// Whether the last add or list ran on this computer itself, for a runtime that keeps its packages in another place there
// than in a container (`[packages] folder`).
bool ran_natively(const std::string& runtime) {
  return last_lease.value("backend", std::string()) == "native" && !with_packages(runtime).packages->folder.empty();
}

void restore_environment(const Args& a, const std::string& runtime);  // below, with what --fix puts back

int addon_add(Args& a) {
  const std::string kind = need_arg(a, "kind"), source = a.arg(1);
  if (source.empty()) throw say("paperboat.msg.from-where", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  const auto kinds = declared_kinds();
  const KindHandler& h = the_handler(kinds, kind);
  if (!a.has("from-package"))
    if (const auto named = component_name(source))
      if (const auto owners = package_owners_of_component(kind, named->first); !owners.empty()) {
        std::string packages;
        for (const auto& owner : owners) packages += (packages.empty() ? "" : ", ") + owner;
        if (a.json_out) print_json({{"already_installed", true}, {"installed_by", owners}, {"offers", json::array()}});
        else std::cerr << "paperboat: "
                       << said::words("paperboat.msg.component-already-in-package", {{"kind", kind}, {"name", named->first}, {"packages", packages}})
                       << "\n";
        return 0;
      }
  std::error_code ec;
  const bool folder = fs::is_directory(source, ec), file = !folder && fs::is_regular_file(source, ec);
  const auto [url, tag] = git_tag(source);
  const bool git = !folder && !file && (valid_git_url(url) || (url.starts_with("file:///") && url.find_first_of(" \t\n") == std::string::npos));
  std::string name = a.get("--name"), commit, version, there_before;  // there_before: added nothing new
  std::vector<std::string> brought;                                   // what came with a runtime's add (pb#477)
  bool runtime_added = false;
  const auto base = [](std::string s) {
    while (!s.empty() && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    s = s.substr(s.find_last_of("/:\\") + 1);
    return s.ends_with(".git") ? s.substr(0, s.size() - 4) : s;
  };

  if (!h.runtime.empty()) {  // a runtime's kind: for every folder (pb#257), through its [packages] scripts
    if (h.scope != "user") throw no_user_scope(h.runtime);
    // <git url>@<tag>: the runtime fetches the repository itself (add_url_rev), so it is given the URL and the tag's
    // commit, never the tag, which can move; <git url>@<commit> is that commit. A package's git add-on comes with its
    // pinned commit (rev) already.
    if (git && !tag.empty() && !a.has("rev")) {
      static const std::regex kCommit("[0-9a-f]{40}");
      commit = std::regex_match(tag, kCommit) ? tag : tag_commit(url, tag);
      a.opt["rev"] = commit;
    }
    // a URL or a folder given as a path (./Foo) by its last part, as packages() names it; else name[@version]
    const bool named = !name.empty();
    if (name.empty()) name = git ? base(url) : source.find('/') != std::string::npos ? base(source)
                                                                                     : spec(source).first;
    // The versions there before: natively omc's user scope is the host's ~/.openmodelica, shared with OMEdit, so the
    // version recorded (what remove takes out again, and only that) is the one the add put in, never one it found.
    Args before = a;
    before.pos = {h.runtime};
    before.json_out = true;
    std::set<std::string> had;
    {
      std::ostringstream quiet;
      auto* const out = std::cout.rdbuf(quiet.rdbuf());
      try {
        packages(before, "list");
      } catch (...) {
        std::cout.rdbuf(out);
        throw;
      }
      std::cout.rdbuf(out);
    }
    // before the list the add is measured against: what comes back is not new, nor what a restored one pulls in
    if (last_broken && !a.has("--dry-run")) {
      restore_environment(a, h.runtime);
      packages_quietly(before, "list", {h.runtime});
    }
    const json listed_before = last_packages;
    if (g_note) {
      std::vector<std::string> there;
      for (const auto& p : listed_before) there.push_back(listed_as(p));
      note_adding(kind, name, true, false, there);
    }
    test_die("install-adding");
    a.pos = {h.runtime, git ? url : source};
    // what the add prints (the runtime's list) is kept until the old version is gone, so it never lists the one this
    // add removes (QA, pb#343's nit)
    std::ostringstream shown;
    bool replaced = false;
    {
      auto* const out = std::cout.rdbuf(shown.rdbuf());
      try {
        if (const int code = packages(a, "add"); code != 0) return std::cout.rdbuf(out), std::cout << shown.str(), code;
      } catch (const Failure& e) {  // by name: an index's package may bring what the runtime's registry hasn't
        std::cout.rdbuf(out);
        if (git || folder || file || a.has("from-package") || e.code == 2) throw;
        const std::string hint = provided_by(kind, spec(source).first);
        if (hint.empty()) throw;
        throw say("paperboat.msg.with-hint", {{"error", e.what()}, {"hint", hint}}, e.code, e.extra);
      } catch (...) {
        std::cout.rdbuf(out);
        throw;
      }
      std::cout.rdbuf(out);
    }
    if (a.has("--dry-run")) return std::cout << shown.str(), 0;  // checked, nothing added: no record (pb#411)
    // named from its URL: as the runtime lists it, which may leave out the repository's suffix (Julia: TagLib.jl is
    // TagLib), so that remove finds it
    const auto lists = [&](const std::string& n) { return std::ranges::any_of(last_packages, [&](const json& p) { return p["name"] == n; }); };
    if (const auto dot = name.find('.'); git && !named && !lists(name) && dot != std::string::npos && dot > 0 && lists(name.substr(0, dot)))
      name = name.substr(0, dot);
    for (const auto& p : listed_before)
      if (same_package(p["name"].get<std::string>(), name)) had.insert(p["version"].get<std::string>());
    const std::string asked = git ? std::string() : spec(source).second;  // a URL's @ is its tag or commit
    for (const auto& p : last_packages)
      if (same_package(p["name"].get<std::string>(), name) && !had.contains(p["version"].get<std::string>()) && (version.empty() || p["version"] == asked))
        version = p["version"].get<std::string>();
    if (version.empty() && !had.empty()) there_before = asked.empty() || !had.contains(asked) ? *had.rbegin() : asked;
    // what the add put in besides it; only a runtime that removes one version of one (others keep their own books)
    if (with_packages(h.runtime).packages->scripts.contains("remove_version"))
      for (const auto& p : last_packages)
        if (p["name"] != name && !p["version"].get<std::string>().empty() &&
            std::ranges::none_of(listed_before, [&](const json& q) { return q["name"] == p["name"] && q["version"] == p["version"]; }))
          brought.push_back(p["name"].get<std::string>() + "@" + p["version"].get<std::string>());
    // The record this add replaces (review of articula#206). The same version again is still the one Paperboat put in,
    // never "there before". Another one that the old record had put in, still listed beside the new (omc keeps a folder
    // per version; Pkg and pip have replaced it already), goes from the disk as remove would take it, so nothing is
    // left that no record names. One that was there before stays.
    const auto rows = load_state();
    if (const auto old = std::ranges::find_if(rows, [&](const toml::table& r) { return same_addon(r, kind, name); }); old != rows.end()) {
      const std::string was = (*old)["version"].value_or(std::string());
      if (!was.empty() && (*old)["there_before"].value_or(std::string()).empty()) {
        if (version.empty() && there_before == was) version = was, there_before.clear();
        const bool listed = std::ranges::any_of(last_packages, [&](const json& p) { return p["name"] == name && p["version"] == was; });
        // the version this add switches to: one it put in, or one already on disk (a dependency's) it now names (pb#343)
        const std::string now = version.empty() ? there_before : version;
        if (!now.empty() && now != was && listed && with_packages(h.runtime).packages->scripts.contains("remove_version")) {
          Args off = a;
          off.pos = {h.runtime, name + "@" + was};
          off.json_out = true;
          std::ostringstream quiet;
          auto* const out = std::cout.rdbuf(quiet.rdbuf());
          try {
            packages(off, "remove");
            replaced = true;
            std::cerr << "removed " << name << " " << was << ": " << now << " replaces it\n";
          } catch (const std::exception& e) {  // the new one is in and recorded: the old one is said, not fatal
            std::cerr << "paperboat: " << name << " " << was << " stays on disk: " << e.what() << "\n";
          }
          std::cout.rdbuf(out);
        }
      }
    }
    if (!replaced) {
      std::cout << shown.str();
    } else if (a.json_out) {  // the list as it is now, after the removal
      json j = json::parse(shown.str());
      j["packages"] = last_packages;
      print_json(j);
    } else if (!last_packages.empty()) {
      std::vector<std::vector<std::string>> table;
      for (const auto& p : last_packages) table.push_back({p["name"], p["version"]});
      print_table({"PACKAGE", "VERSION"}, table);
    }
  } else if (a.has("--dry-run")) {  // pb#411: only a runtime's package has a check to run
    throw say("paperboat.msg.dry-run-nothing", {{"kind", kind}}, 2);
  } else if (h.via == "runtime") {  // a runtime manifest, where the catalog finds it
    // a folder with its runtime.toml (an archive's or a repository's subdir, P9) is that file
    std::string manifest = source;
    if (folder && fs::is_regular_file(fs::path(source) / "runtime.toml", ec)) manifest = (fs::path(source) / "runtime.toml").string();
    else if (!file) throw say("paperboat.msg.runtime-addon-file", {}, 2);
    Manifest m;
    try {
      m = load_manifest(manifest);
    } catch (const ManifestError& e) {
      throw say("paperboat.msg.not-a-runtime", {{"error", e.what()}}, 2);
    }
    if (!valid_addon_name(m.name)) throw say("paperboat.msg.bad-runtime-name", {{"name", m.name}}, 2);
    name = m.name;
    const fs::path dest = paths::home() / "runtimes" / name;
    fs::create_directories(dest);
    fs::copy_file(manifest, dest / "runtime.toml", fs::copy_options::overwrite_existing);
    runtime_added = true;
  } else if (h.via == "example" || h.via == "tool") {  // a folder Paperboat copies for itself (install_folder)
    const bool tool = h.via == "tool";
    if (!folder && !git) throw say(tool ? "paperboat.msg.tool-addon-what" : "paperboat.msg.example-addon-what", {}, 2);
    if (tool) {
      if (name.empty()) name = base(folder ? fs::canonical(source).string() : url);
      if (!valid_addon_name(name)) throw say("paperboat.msg.bad-name", {{"name", name}}, 2);
    } else {
      // a package's example is named by its id; a loose one is local/<its folder's name, or --name>
      if (!a.has("from-package")) name = example_id("local", name.empty() ? base(folder ? fs::canonical(source).string() : url) : name);
      const auto slash = name.find('/');
      if (slash == std::string::npos || !valid_addon_name(name.substr(0, slash)) || !valid_addon_name(name.substr(slash + 1)))
        throw say("paperboat.msg.bad-name", {{"name", name}}, 2);
    }
    fs::path dir = fs::absolute(source);
    struct Stage {
      fs::path p;
      ~Stage() {
        std::error_code e;
        if (!p.empty()) fs::remove_all(p, e);
      }
    } stage;
    if (git) {
      stage.p = paths::home() / "cache" / "addons" / (kind + "-" + flat_name(name));  // armed first: a failed clone leaves nothing
      commit = fetch_git(url, tag, stage.p), dir = stage.p;
      refuse_links_out(dir, "repository");
    }
    if (folder) refuse_links_out(dir, "folder");
    if (tool) {
      install_folder(dir, tool_folder(name), copy_tool);
    } else {
      if (!fs::is_regular_file(dir / "example.toml", ec)) throw say("paperboat.msg.not-an-example", {{"source", source}}, 2);
      install_folder(dir, example_folder(name), copy_example);
    }
    version = a.get("addon-version", "");
    if (!version.empty() && !valid_version(version)) version.clear();
  } else if (h.via == "app") {  // an app's folder, linked as `app install --from` does
    if (!folder) throw say("paperboat.msg.app-addon-folder", {}, 2);
    if (name.empty()) name = base(fs::canonical(source).string());
    if (a.has("copy")) {  // a package's, from an archive (P9): a copy swapped in, put back if the package fails
      install_app_copy(a, name, source, a.get("addon-version"));
    } else {
      Args install = a;
      install.pos = {name};
      install.opt["--from"] = source;
      for (const auto& c : registry())
        if (c.id == "app.install") install.cmd = &c;
      if (const int code = app_install(install); code != 0) return code;
    }
    // recorded at its package's version, as an app's kind is: the package's Version column (QA of 0.6.0, N9)
    version = a.get("addon-version", "");
    if (!version.empty() && !valid_version(version)) version.clear();
  } else {  // an app's own kind: its install words, with a folder
    if (!folder && !git) throw say("paperboat.msg.not-a-source", {{"source", source}}, 2);
    if (h.install.empty() || h.cli.empty()) throw say("paperboat.msg.no-install-command", {{"by", h.by}, {"kind", kind}}, 2);
    if (name.empty()) name = base(folder ? fs::canonical(source).string() : url);
    if (!valid_addon_name(name)) throw say("paperboat.msg.bad-name", {{"name", name}}, 2);
    fs::path dir = fs::absolute(source);
    const fs::path stage = paths::home() / "cache" / "addons" / (kind + "-" + name);
    struct Cleanup {
      fs::path p;
      ~Cleanup() {
        std::error_code e;
        if (!p.empty()) fs::remove_all(p, e);
      }
    } cleanup;
    if (git) {
      cleanup.p = stage;  // armed first: a failed or timed-out clone leaves nothing
      commit = fetch_git(url, tag, stage), dir = stage;
      refuse_links_out(stage, "repository");
    }
    if (folder) refuse_links_out(dir, "folder");
    // a package's add-on: recorded at the version it has there, so package check compares it (QA's N2: none was
    // recorded, and an empty version fits any range); an app's kind only, as a runtime records the version it added
    version = a.get("addon-version", "");
    if (!version.empty() && !valid_version(version)) version.clear();
    // recorded before this install: kept if the install fails, as it was
    const bool had = std::ranges::any_of(load_state(), [&](const toml::table& r) {
      return same_addon(r, kind, name) && r["state"].value_or(std::string()) != "pending";
    });
    if (const int code = run_handler(h, h.install, name, dir, version, a.get("addon-plugin", "")); code != 0) {
      // A failed install takes out what it wrote (pb#444: a toolkit whose plugin didn't build was left as installed),
      // through the app's own remove; one recorded before stays. One the app refused has written nothing, and its remove
      // doesn't know it: what the remove says is only for when something is still there
      const std::string why = handler_why();
      if (!had && !h.remove.empty() && run_handler(h, h.remove, name, {}, "", "", /*quiet=*/true) != 0) {
        const std::string left = handler_why();
        std::string unread;
        if (const auto there = installed_by(h, unread); !there || there->contains(name))
          std::cerr << "paperboat: " << said::words("paperboat.msg.addon-left-behind", {{"by", h.by}, {"kind", kind}, {"name", name}, {"error", left}}) << "\n";
      }
      const said::Values v = {{"by", h.by}, {"kind", kind}, {"name", name}, {"code", std::to_string(code)}, {"error", why}};
      throw why.empty() ? say("paperboat.msg.addon-install-failed", v) : say("paperboat.msg.addon-install-failed-why", v);
    }
  }
  if (h.via != "example" && !valid_addon_name(name)) throw say("paperboat.msg.bad-name", {{"name", name}}, 2);

  auto rows = load_state();
  for (const auto& r : rows)  // the same tag fetched again: say when it points somewhere else now
    if (same_addon(r, kind, name) && !tag.empty() && r["source"].value_or(std::string()) == source)
      if (const std::string was = r["commit"].value_or(std::string()); !was.empty() && !commit.empty() && was != commit)
        std::cerr << "paperboat: " << source << ": " << tag << " has moved: it was " << was.substr(0, 12) << ", it is " << commit.substr(0, 12) << " now\n";
  // A package's, added again from your own address, or a runtime's or a tool from a folder of yours: yours runs now and is
  // still the package's, so doctor says so and `addon remove` puts the package's back (an install for a package sets its
  // owners itself)
  std::vector<std::string> owners;
  if ((git || (folder && (!h.runtime.empty() || h.via == "tool"))) && !a.has("from-package"))
    if (const auto old = std::ranges::find_if(rows, [&](const toml::table& r) { return same_addon(r, kind, name); }); old != rows.end())
      owners = owners_of(*old);
  // what the record it replaces had brought goes with this one: not now, as this version may use it too
  if (const auto old = std::ranges::find_if(rows, [&](const toml::table& r) { return same_addon(r, kind, name); }); old != rows.end())
    for (const auto& e : brought_of(*old))
      if (!pass_on(rows, *old, e) && std::ranges::find(brought, e) == brought.end()) brought.push_back(e);
  // Paperboat put it on this computer itself, where the runtime keeps another place there (refuse_if_elsewhere): now, or
  // at this version before
  const bool natively = !h.runtime.empty() && (ran_natively(h.runtime) || std::ranges::any_of(rows, [&](const toml::table& r) {
                                                 return same_addon(r, kind, name) && r["native"].value_or(false) && r["version"].value_or(std::string()) == version;
                                               }));
  std::erase_if(rows, [&](const toml::table& r) { return same_addon(r, kind, name); });
  toml::table row{{"kind", kind}, {"name", name}, {"owner", "loose"}, {"by", h.by}, {"source", folder ? fs::absolute(source).string() : source}};
  // an app's own kind: the version of the app it went in for (QA of 0.6.0, NB4). Another version may not load it (a
  // toolkit built for Simplicial 0.3.0), so app update installs it again for the new one, and doctor says one it didn't
  if (h.via.empty() && h.runtime.empty() && !h.cli.empty() && !h.version.empty()) row.insert("host_version", h.version);
  if (!commit.empty()) row.insert("commit", commit);
  if (!version.empty()) row.insert("version", version);
  if (!there_before.empty()) row.insert("there_before", there_before);
  if (natively) row.insert("native", true);
  if (const std::string made = a.get("made-from", ""); h.via == "tool" && !made.empty()) row.insert("made_from", made);  // the plan compares it
  if (const std::string host = a.get("example-host", ""); h.via == "example" && !host.empty()) row.insert("host", host);  // checked when it is opened
  if (!brought.empty()) {
    toml::array list;
    for (const auto& e : brought) list.push_back(e);
    row.insert("brought", std::move(list));
  }
  char added[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(added, sizeof added, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
  row.insert("added", std::string(added));
  if (!owners.empty()) set_owners(row, owners), row.insert("yours", true), row.insert("over", true);  // over: it runs until you remove it
  // a package's until its install ends, never yours, even if it is cut short here
  if (const std::string package = a.get("for-package", ""); !package.empty()) row.insert("pending_owner", package);
  test_die("install-added");
  rows.push_back(row);
  save_state(rows);
  if (runtime_added) install_waiting(a);  // a runtime may declare the kind an add-on waits for
  if (h.via == "app" || !h.runtime.empty()) return 0;  // app install, or the runtime's [packages], said what it did
  if (a.json_out) return print_json(addon_json(row)), 0;
  std::cout << "added " << kind << " " << name << " → " << h.goes() << (h.after.empty() ? "" : " · " + h.after) << "\n";
  return 0;
}

std::string pinned_by(const toml::table& r);
fs::path kept_source(const std::string& name, const std::string& version);
void install_from(Args& a, const KindHandler& h, const toml::table& r, const std::vector<std::string>& owners);

// Where a package has one of its add-ons, as a waiting record keeps it (`from`)
json addon_from(const Addon& x) {
  json j = {{"type", x.source.type}, {"path", x.source.path}, {"git", x.source.git}, {"tag", x.source.tag}, {"commit", x.source.commit}, {"subdir", x.source.subdir}, {"registry", x.source.registry}, {"version", x.source.version}, {"url", x.source.url}, {"sha256", x.source.sha256}};
  if (!x.plugin.url.empty()) j["plugin_url"] = x.plugin.url, j["plugin_sha256"] = x.plugin.sha256;
  return j;
}
toml::table from_table(const json& from) {
  toml::table t;
  for (const auto& [k, v] : from.items())
    if (!v.get<std::string>().empty()) t.insert(k, v.get<std::string>());
  return t;
}

// `addon remove` of one you added that a package took over since: the package's own takes its place, in the same
// command. It goes in over yours, so a failure (no connection) leaves yours as it was.
int give_way(Args& a, const toml::table& yours) {
  const std::string kind = yours["kind"].value_or(std::string()), name = yours["name"].value_or(std::string());
  const auto owners = owners_of(yours);
  for (const auto& owner : owners) {
    const auto package = package_record(owner);
    if (!package) continue;
    const PackageManifest man = package_from((kept_source(owner, (*package)["version"].value_or(std::string())) / "paperboat-package.toml").string());
    for (const auto& x : man.addons) {
      if (x.kind != kind || x.name != name) continue;
      const std::string version = addon_version(x, man), with = pinned_by(*package).empty() ? owner : app_label(pinned_by(*package));
      toml::table r{{"kind", kind},
                    {"name", name},
                    {"from", from_table(addon_from(x))},
                    {"source", (*package)["source"].value_or(std::string())},
                    {"package_commit", (*package)["commit"].value_or(std::string())},
                    {"addon_version", version}};
      try {
        install_from(a, the_handler(declared_kinds(), kind), r, owners);
      } catch (const std::exception& e) {
        throw say("paperboat.msg.yours-stays", {{"name", name}, {"with", with}, {"error", e.what()}}, 1);
      }
      if (a.json_out) return print_json({{"kind", kind}, {"name", name}, {"removed", true}, {"now", version}}), 0;
      std::cout << name << ": the one you added is gone, the one that comes with " << with << " (" << version << ") is in its place\n";
      return 0;
    }
  }
  throw say("paperboat.msg.addon-from-package", {{"kind", kind}, {"name", name}, {"package", yours["owner"].value_or(std::string())}}, 2);
}

// A runtime that keeps a folder per version (`[packages] folder`, omc's) has it under this computer's HOME when it runs
// natively, and in its package volume from a container: what a remove run on one side leaves on the other is still there.
// Says what stands where, before anything is taken out or a record goes: `record`'s version, and what came with it.
void refuse_if_elsewhere(const Args& a, const std::string& runtime, const toml::table& record) {
  const Manifest m = with_packages(runtime);
  if (m.packages->folder.empty()) return;
  std::vector<std::string> held = brought_of(record);
  if (const std::string v = record["version"].value_or(std::string()); !v.empty()) held.insert(held.begin(), record["name"].value_or(std::string()) + "@" + v);
  if (held.empty()) return;
  Args cmd = as_command(a, "package.list", {});
  if (a.has("--backend")) cmd.opt["--backend"] = a.get("--backend");
  const json listed = packages_quietly(cmd, "list", {runtime});
  const bool native = last_lease.value("backend", std::string()) == "native";
  // the other side's HOME, on this computer: the container's is in the package volume, mounted at `deps`
  fs::path other;
  if (const auto home = std::ranges::find_if(m.env, [](const auto& v) { return v.first == "HOME"; }); native && home != m.env.end()) {
    if (const std::string deps = m.mounts.at("deps"); home->second.starts_with(deps))
      other = fs::path(last_lease.value("deps", std::string())) / fs::path(home->second.substr(deps.size())).relative_path();
  } else if (const char* own = std::getenv("HOME"); !native && own) {
    other = own;
  }
  if (other.empty()) return;
  for (const auto& entry : held) {
    const auto [name, version] = spec(entry);
    const fs::path at = other / expand({m.packages->folder}, {{"name", name}, {"version", version}})[0];
    std::error_code ec;
    if (!fs::is_directory(at, ec)) continue;
    // one in this computer's own HOME beside the container's may be yours (OMEdit's): Paperboat's only where it put one
    if (!native && !record["native"].value_or(false) && std::ranges::any_of(listed, [&](const json& p) { return listed_as(p) == entry; })) continue;
    throw say("paperboat.msg.stands-elsewhere", {{"name", name}, {"version", version}, {"folder", at.string()}, {"runtime", m.label}, {"how", native ? "when it ran in a container" : "when it ran on this computer itself"}});
  }
}

int addon_remove(Args& a) {
  const std::string kind = need_arg(a, "kind"), name = a.arg(1);
  if (name.empty()) throw say("paperboat.msg.which", {{"what", "app package"}, {"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  auto rows = load_state();
  const auto it = std::ranges::find_if(rows, [&](const toml::table& r) { return same_addon(r, kind, name); });
  if (it == rows.end()) throw say("paperboat.msg.addon-not-added", {{"kind", kind}, {"name", name}}, 2);
  if (const std::string owner = (*it)["owner"].value_or(std::string("loose")); owner != "loose") {
    if ((*it)["yours"].value_or(false)) return give_way(a, *it);
    throw say("paperboat.msg.addon-from-package", {{"kind", kind}, {"name", name}, {"package", owner}}, 2);
  }
  const auto kinds = declared_kinds();
  if (std::ranges::none_of(kinds, [&](const KindHandler& k) { return k.kind == kind; })) {
    std::cerr << "nothing takes " << kind << " any more, so nothing removes it: its record goes\n";
  } else if (const KindHandler& h = the_handler(kinds, kind); !h.runtime.empty()) {
    const std::string version = (*it)["version"].value_or(std::string());  // the one it added: never every version there
    const std::string before = (*it)["there_before"].value_or(std::string());
    refuse_if_elsewhere(a, h.runtime, *it);   // before anything is taken out
    remove_brought(a, h.runtime, *it, rows);  // first, so the list the remove prints is as it is after both
    a.pos = {h.runtime, version.empty() ? name : name + "@" + version};
    if (!before.empty()) {  // its add put nothing in: what was there stays
      if (a.json_out) print_json({{"kind", kind}, {"name", name}, {"removed", false}, {"there_before", before}});
      else std::cerr << "leaving " << name << " " << before << ": it was there before Paperboat added it\n";
    } else if (const int code = packages(a, "remove"); code != 0) {
      return code;
    }
  } else if (h.via == "runtime") {
    std::error_code ec;
    fs::remove_all(paths::home() / "runtimes" / name, ec);  // name is a checked add-on name: never a path
  } else if (h.via == "app") {
    remove_app(name);
  } else if (h.via == "example") {
    remove_example(name);
  } else if (h.via == "tool") {
    remove_tool(name);
  } else {
    if (h.remove.empty() || h.cli.empty()) throw say("paperboat.msg.no-remove-command", {{"by", h.by}, {"kind", kind}}, 2);
    if (const int code = run_handler(h, h.remove, name, {}); code != 0)
      throw say("paperboat.msg.addon-remove-failed", {{"by", h.by}, {"kind", kind}, {"name", name}, {"code", std::to_string(code)}});
  }
  rows.erase(std::ranges::find_if(rows, [&](const toml::table& r) { return same_addon(r, kind, name); }));
  save_state(rows);
  if (std::ranges::any_of(kinds, [&](const KindHandler& k) { return k.kind == kind && !k.runtime.empty(); })) return 0;  // [packages] said it
  if (a.json_out) return print_json({{"kind", kind}, {"name", name}, {"removed", true}}), 0;
  std::cout << "removed " << kind << " " << name << "\n";
  return 0;
}

int addon_list(Args& a) {
  json out = json::array();
  for (const auto& r : load_state())
    if ((a.arg(0).empty() || r["kind"].value_or(std::string()) == a.arg(0)) && (!a.has("--loose") || r["owner"].value_or(std::string()) == "loose"))
      out.push_back(addon_json(r));
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "No app packages yet · paperboat addon add <kind> <folder|git url>\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& r : out) {
    // an app from a .pbpkg is recorded as <file>.pbpkg/app: the file's name says where it came from
    std::string source = r["source"].get<std::string>();
    if (const auto pkg = source.find(".pbpkg/"); pkg != std::string::npos) source = fs::path(source.substr(0, pkg + 6)).filename().string();
    rows.push_back({r["kind"], r["name"], r["owner"], r["by"], source});
  }
  print_table({"KIND", "NAME", "OWNER", "BY", "FROM"}, rows);
  return 0;
}

// What a kind's handler says is installed: an app's `list` words (a JSON array of {name, version?, installed?,
// builtin?}), the runtime folders in <home>/runtimes, the installed apps. None: it can't tell (a runtime's kind: each
// project's own files say what it has).
std::optional<std::set<std::string>> installed_by(const KindHandler& h, std::string& error) {
  std::set<std::string> out;
  std::error_code ec;
  if (h.via == "runtime") {
    for (const auto& d : fs::directory_iterator(paths::home() / "runtimes", ec))
      if (fs::is_regular_file(d.path() / "runtime.toml", ec) && valid_addon_name(d.path().filename().string())) out.insert(d.path().filename().string());
    return out;
  }
  if (h.via == "example") {  // <home>/examples/<package>/<example>/example.toml, by id
    for (const auto& g : fs::directory_iterator(paths::home() / "examples", ec))
      for (const auto& x : fs::directory_iterator(g.path(), ec))
        if (!x.path().filename().string().starts_with(".") && fs::is_regular_file(x.path() / "example.toml", ec))
          out.insert(example_id(g.path().filename().string(), x.path().filename().string()));
    return out;
  }
  if (h.via == "tool") {  // <home>/tools/<name>; a copy half made has a dot before it, which no name has
    for (const auto& d : fs::directory_iterator(paths::home() / "tools", ec))
      if (d.is_directory(ec) && valid_addon_name(d.path().filename().string())) out.insert(d.path().filename().string());
    return out;
  }
  if (h.via == "app") {
    for (const auto& d : fs::directory_iterator(paths::home() / "apps", ec))
      if (d.path().extension() == ".toml") out.insert(d.path().stem().string());
    return out;
  }
  if (!h.runtime.empty() || h.list.empty() || h.cli.empty()) return std::nullopt;
  std::vector<std::string> argv{h.cli.string()};
  argv.insert(argv.end(), h.list.begin(), h.list.end());
  const auto r = ProcessRunner::run_sync(argv, {}, {}, std::chrono::minutes(1));
  try {
    if (!r.ok()) throw std::runtime_error("exit " + std::to_string(r.exit_code));
    for (const auto& e : json::parse(r.stdout_text))
      if (!e.value("builtin", false) && e.value("installed", true)) out.insert(e.at("name").get<std::string>());
  } catch (const std::exception& e) {
    error = h.by + " couldn't list its " + h.kind + " app packages (" + e.what() + ")";
    return std::nullopt;
  }
  return out;
}

// The parts of installed packages that are gone from where they were put, by their records: a toolkit removed in its
// app's own window, an example's folder deleted. Not those of a kind nobody can be asked about, nor an app's own copy.
std::vector<toml::table> gone_parts(const State& s, const std::string& only_package = "") {
  std::vector<toml::table> out;
  const auto kinds = declared_kinds();
  std::map<std::string, std::optional<std::set<std::string>>> there;  // asked once for each kind
  for (const auto& r : s.addons) {
    const auto owners = owners_of(r);
    const std::string kind = r["kind"].value_or(std::string());
    if (owners.empty() || (!only_package.empty() && std::ranges::find(owners, only_package) == owners.end()) || r["state"].value_or(std::string()) == "pending") continue;
    const KindHandler* h = taker_now(kinds, kind);
    if (!h || h->via == "app") continue;
    const auto [have, first] = there.try_emplace(kind);
    std::string unread;
    if (first) have->second = installed_by(*h, unread);
    if (have->second && !have->second->contains(r["name"].value_or(std::string()))) out.push_back(r);
  }
  return out;
}

// Whether `m` can run something now, with nothing to pull and no machine to start. `listed`: paperboatd's runtimes.list,
// asked once.
bool starts_at_once(Args& quiet, json& listed, const Manifest& m) {
  if (listed.is_null()) listed = daemon(quiet).call("runtimes.list");
  const auto rt = std::ranges::find_if(listed["runtimes"], [&](const json& r) { return r.value("id", "") == m.id(); });
  if (rt == listed["runtimes"].end()) return false;
  const std::string where = where_it_runs(listed, *rt);
  return !where.empty() && (*rt)["backends"][where].value("ready", false) && !(*rt)["backends"][where].value("starts_machine", false);
}

// A runtime's package that a record names and the runtime no longer has: deleted by hand (Julia's Pkg, pip, its folder).
struct Lost {
  toml::table record;
  std::string runtime;  // whose kind it is
  std::string with;     // one that came with the record's own add (pb#477), as "name@version"; else ""
  bool listed = false;  // still on the list, its files gone: it comes out before it goes in again
};

// Asked of each runtime's own list, and only of one that can start at once. What couldn't be asked goes to `unasked`,
// each runtime as people write it, with why.
std::vector<Lost> lost_packages(const Args& a, const std::string& only_package, std::map<std::string, std::string>& unasked,
                                const std::string& only_runtime = "") {
  struct Has {
    json packages;
    std::vector<std::string> gone;
    bool by_version;  // a folder per version (omc's): another version of it is not this one
  };
  std::vector<Lost> out;
  const auto kinds = declared_kinds();
  std::map<std::string, std::optional<Has>> asked;  // each runtime once
  json listed;
  for (const auto& r : load_state()) {
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string());
    // only a record that noted what the runtime listed can say that it is gone: a venv's own pip and setuptools are on no list
    const std::string noted = recorded_version(r);
    const auto owners = owners_of(r);
    if (noted.empty() || r["state"].value_or(std::string()) == "pending" || r.contains("pending_owner") ||
        (!only_package.empty() && std::ranges::find(owners, only_package) == owners.end()))
      continue;
    const KindHandler* h = taker_now(kinds, kind);
    if (!h || h->runtime.empty() || (!only_runtime.empty() && h->runtime != only_runtime)) continue;
    const auto [rt, first] = asked.try_emplace(h->runtime);
    if (first) {
      std::string label = h->runtime;
      try {
        const Manifest m = with_packages(h->runtime);
        label = m.label;
        Args quiet = as_command(a, "package.list", {m.name});
        if (a.has("--backend")) quiet.opt["--backend"] = a.get("--backend");
        quiet.within = answer_wait();
        if (unasked.contains(label)) {  // asked already, and it couldn't say: not waited for twice
        } else if (starts_at_once(quiet, listed, m)) {
          const json packages = packages_quietly(quiet, "list", {m.name});
          rt->second = Has{packages, last_gone, m.packages->scripts.contains("remove_version")};
        } else {
          unasked[label] = "it can't start here right away";
        }
      } catch (const std::exception& e) {
        unasked[label] = e.what();
      }
    }
    if (!rt->second) continue;
    const Has& has = *rt->second;
    const auto there = [&](const std::string& n, const std::string& version) {
      return std::ranges::any_of(has.packages, [&](const json& p) {
        return same_package(p["name"].get<std::string>(), n) && (!has.by_version || p["version"] == version);
      });
    };
    const bool files_gone = std::ranges::any_of(has.gone, [&](const std::string& n) { return same_package(n, name); });
    if (files_gone || !there(name, noted)) {
      out.push_back({r, h->runtime, "", files_gone});
      continue;
    }
    for (const auto& entry : brought_of(r))
      if (const auto at = entry.rfind('@'); !there(entry.substr(0, at), entry.substr(at + 1))) out.push_back({r, h->runtime, entry, false});
  }
  return out;
}

// The record's source taken apart: a folder, a git repository (the url without its tag), or else the registry's.
struct Source {
  std::string at;  // the folder, or the repository's url
  bool folder = false, git = false;
};
Source source_of(const toml::table& r) {
  const std::string source = r["source"].value_or(r["name"].value_or(std::string()));
  const auto [url, tag] = git_tag(source);
  if (fs::path(source).is_absolute()) return {source, true, false};
  if (valid_git_url(url) || url.starts_with("file:///")) return {url, false, true};
  return {source, false, false};
}

// What else there is for an add-on of yours whose recorded version can't be had: the command, and what it does.
std::string other_way(const toml::table& r) {
  const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string());
  const Source from = source_of(r);
  // one a package has too: an `addon add` of it would be taken for done; removing yours puts the package's there
  if (!owners_of(r).empty() && !from.git) return "paperboat addon remove " + kind + " " + shell_word(name) + " puts the package's there instead";
  std::string out = "paperboat addon add " + kind + " " + shell_word(from.folder || from.git ? from.at : name);
  if (from.folder || from.git) {
    const std::string last = from.at.substr(from.at.find_last_of("/:") + 1);
    if (last != name && last.substr(0, last.find('.')) != name) out += " --name " + shell_word(name);
  }
  return out + " installs today's version";
}

// After an add that was to bring `name` back at `noted`: "" when the runtime lists it so. Else why not, and what the add
// put in, that wasn't there `before`, comes out again: of `name` alone, or all of it (`all`, when nothing else was added
// since `before` was read).
std::string not_back(const Args& cmd, const std::string& runtime, const std::string& name, const std::string& noted, const json& before, const json& after, bool all) {
  if (std::ranges::any_of(after, [&](const json& p) { return same_package(p["name"].get<std::string>(), name) && p["version"] == noted; })) return "";
  const bool by_version = with_packages(runtime).packages->scripts.contains("remove_version");
  std::string got;
  for (const auto& p : after) {
    const std::string n = p["name"].get<std::string>(), v = p["version"].get<std::string>();
    const bool it = same_package(n, name);
    // with a folder per version, another version is new; elsewhere a name that was there is a package this add only
    // moved, and taking it out would lose it
    const bool there = std::ranges::any_of(before, [&](const json& q) { return by_version ? q == p : same_package(q["name"].get<std::string>(), n); });
    if ((!it && !all) || there) continue;
    if (it) got = v;
    packages_quietly(cmd, "remove", {runtime, by_version ? n + "@" + v : n});
  }
  return got.empty() ? "the runtime doesn't list " + name + " " + noted + " after installing it" : "the runtime installed " + name + " " + got + " rather than " + noted;
}

// --fix for an add-on of yours that is gone: what was there, at the recorded version (from git, the recorded commit), or
// nothing. Not `addon add`, which takes today's version, takes one a package has too for done, and writes the record
// anew: the record stays as it is, its owners with it. `listed`: the runtime still lists it, its files gone.
struct NotThere : std::runtime_error {  // nothing was installed, and doing it again won't change that
  using std::runtime_error::runtime_error;
};
void put_back_yours(const Args& a, const std::string& runtime, const toml::table& record, bool listed) {
  const std::string kind = record["kind"].value_or(std::string()), name = record["name"].value_or(std::string()),
                    commit = record["commit"].value_or(std::string()), noted = recorded_version(record);
  const Source from = source_of(record);
  // said before anything is touched
  std::error_code ec;
  if (from.git && commit.empty()) throw NotThere("its record has no commit, so nothing says which " + from.at + " it was");
  if (from.folder && !fs::is_directory(from.at, ec)) throw NotThere(from.at + " isn't there any more");

  Args cmd = as_command(a, "package.list", {});
  if (a.has("--backend")) cmd.opt["--backend"] = a.get("--backend");
  const bool by_version = with_packages(runtime).packages->scripts.contains("remove_version");
  // still on its list, its files gone: an add would take it for there
  if (listed) packages_quietly(cmd, "remove", {runtime, by_version ? name + "@" + noted : name});
  const json before = packages_quietly(cmd, "list", {runtime});
  Args add = cmd;
  std::string what = name + "@" + noted;
  if (from.git) what = from.at, add.opt["rev"] = commit;
  else if (from.folder) what = from.at, add.opt["--name"] = name, add.opt["made-version"] = noted;
  // asked for by name alone: pinned no more than it was, where the runtime tells the two apart
  else if (record["source"].value_or(name).find('@') == std::string::npos) add.opt["unpinned"] = "1";
  const json after = packages_quietly(add, "add", {runtime, what});

  if (const std::string why = not_back(cmd, runtime, name, noted, before, after, true); !why.empty()) throw NotThere(why);
  const auto had = [&](const json& p) { return std::ranges::any_of(before, [&](const json& q) { return q == p; }); };
  // where it went, and what came with it this time, which a later remove takes out with it
  const bool natively = ran_natively(runtime);
  auto rows = load_state();
  bool changed = false;
  for (auto& r : rows) {
    if (!same_addon(r, kind, name)) continue;
    if (natively && !r["native"].value_or(false)) r.insert_or_assign("native", true), changed = true;
    if (!by_version) continue;
    for (const auto& p : after) {
      if (had(p) || p["name"] == name || p["version"].get<std::string>().empty()) continue;
      const std::string entry = listed_as(p);
      if (std::ranges::count(brought_of(r), entry)) continue;
      if (!r.contains("brought")) r.insert("brought", toml::array{});
      r["brought"].as_array()->push_back(entry), changed = true;
    }
  }
  if (changed) save_state(rows);
}

// Package `name`, installed, isn't whole while one of its add-ons still waits though its kind is taken now (pb#444: its
// install failed when its kind came), or is gone: installing it again is not the way, doctor --fix is. Says so, else nothing.
void refuse_if_waits(const Args& a, const State& s, const std::string& name) {
  const auto kinds = declared_kinds();
  for (const auto& r : s.addons) {
    const auto owners = owners_of(r);
    if (r["state"].value_or(std::string()) != "pending" || std::ranges::find(owners, name) == owners.end() ||
        !takes_waiting(kinds, r))
      continue;
    const std::string failed = r["failed"].value_or(std::string());
    const said::Values v = {{"package", name}, {"kind", r["kind"].value_or(std::string())}, {"name", r["name"].value_or(std::string())}, {"error", failed}};
    throw failed.empty() ? say("paperboat.msg.addon-still-waits", v, 2) : say("paperboat.msg.addon-still-waits-failed", v, 2);
  }
  const auto gone_of = [&](const std::string& kind, const std::string& part) {
    return say("paperboat.msg.addon-gone", {{"package", name}, {"kind", kind}, {"name", part}}, 2);
  };
  if (const auto gone = gone_parts(s, name); !gone.empty()) throw gone_of(gone[0]["kind"].value_or(std::string()), gone[0]["name"].value_or(std::string()));
  std::map<std::string, std::string> unasked;
  if (const auto lost = lost_packages(a, name, unasked); !lost.empty())
    throw gone_of(lost[0].record["kind"].value_or(std::string()),
                  lost[0].with.empty() ? lost[0].record["name"].value_or(std::string()) : lost[0].with.substr(0, lost[0].with.rfind('@')));
}

// An add-on of an app's kind, installed for another version of that app than the one here now (QA of 0.6.0, NB4: after
// app update simplicial, the toolkits it hosts were built for the old one and aren't loaded). Its record's
// host_version is the version it went in for. One Paperboat installed before it noted that (before 0.6.0, pb#537) may
// be for any version, so it is one too, with `was` empty; one doctor found has nothing to install it again from.
constexpr std::string_view kFoundByDoctor = "found by paperboat package doctor";  // the source of one doctor adopted
struct StaleHosted {
  std::string kind, name, owner, app, was, now;
};
std::vector<StaleHosted> stale_hosted(const std::string& only_app = "") {
  std::vector<StaleHosted> out;
  const auto kinds = declared_kinds();
  for (const auto& r : load_state()) {
    const std::string was = r["host_version"].value_or(std::string()), kind = r["kind"].value_or(std::string()), by = r["by"].value_or(std::string());
    if (r["state"].value_or(std::string()) == "pending") continue;
    const auto h = std::ranges::find_if(kinds, [&](const KindHandler& k) { return k.kind == kind && k.by == by; });
    if (h == kinds.end() || h->version.empty() || h->version == was) continue;
    const std::string source = r["source"].value_or(std::string());
    if (was.empty() && (!h->via.empty() || !h->runtime.empty() || h->cli.empty() || source.empty() || source == kFoundByDoctor)) continue;
    const std::string app = by.starts_with("app ") ? by.substr(4) : by;
    if (only_app.empty() || app == only_app) out.push_back({kind, r["name"].value_or(std::string()), r["owner"].value_or(std::string("loose")), app, was, h->version});
  }
  return out;
}

int remove_package(Args& a, const std::string& name, bool check_dependents);
void wait_again(const toml::table& part);  // below, with what waits
fs::path kept_source(const std::string& name, const std::string& version);
void restore_package(Args& a, const std::string& name, const std::string& version, const std::string& source, const std::string& commit);
int addon_add(Args& a);

std::string left_waiting_by(const std::string& app, const std::string& label, const std::string& next) {
  std::map<std::string, std::vector<std::string>> left;  // a package → its parts that don't take `next`
  for (const auto& r : load_state()) {
    if (r["state"].value_or(std::string()) == "pending" || r["by"].value_or(std::string()) != "app " + app) continue;
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string());
    for (const auto& owner : owners_of(r)) {
      const auto package = package_record(owner);
      if (!package) continue;
      try {
        const PackageManifest m = package_from((kept_source(owner, (*package)["version"].value_or(std::string())) / "paperboat-package.toml").string());
        if (std::ranges::none_of(m.addons, [&](const Addon& x) { return x.kind == kind && x.name == name && !fits(next, x.host); })) continue;
      } catch (const std::exception&) {  // nothing says what it works with
        continue;
      }
      left[owner].push_back(kind + " " + name);
      break;
    }
  }
  std::string out;
  for (const auto& [package, parts] : left) {
    std::string named;
    for (std::size_t i = 0; i < parts.size(); ++i) named += (i == 0 ? "" : i + 1 == parts.size() ? " and "
                                                                                                 : ", ") +
                                                            parts[i];
    const said::Values v = {{"package", package}, {"app", label}, {"version", next}, {"parts", named}};
    out += (out.empty() ? "" : "\n") + (parts.size() == 1 ? said::words("paperboat.msg.app-update-leaves", v) : said::words("paperboat.msg.app-update-leaves-parts", v));
  }
  return out.empty() ? out : out + " " + said::words("paperboat.msg.app-update-rest", {});
}

// Installs a loose stale add-on again, for the app as it is now, from where it came. "" once done, else why not.
std::string reinstall_loose(Args& a, const StaleHosted& s) {
  try {
    const auto rows = load_state();
    const auto r = std::ranges::find_if(rows, [&](const toml::table& x) { return same_addon(x, s.kind, s.name); });
    const std::string source = r == rows.end() ? "" : (*r)["source"].value_or(std::string());
    if (source.empty()) return "where it came from isn't recorded";
    Args sub = a;
    sub.pos = {s.kind, source};
    sub.opt = {{"--name", s.name}};
    sub.json_out = false;
    StdoutToStderr quiet;
    if (const int code = addon_add(sub); code != 0) return "it failed (exit " + std::to_string(code) + ")";
  } catch (const std::exception& e) {
    return e.what();
  }
  return "";
}

std::string name_of_package(const toml::table& r) { return r["name"].value_or(std::string()); }
bool needs_package(const toml::table& r, const std::string& other) {
  const auto* d = r["dependencies"].as_table();
  return d && d->contains(other);
}

// The installed packages of `names` and those that need one of them, directly or through another: one that needs another
// comes before it, the order they can be taken out in. An app won't take an add-on out from under another one (a
// Simplicial toolkit that another requires).
std::vector<toml::table> with_needers(const std::vector<toml::table>& installed, const std::vector<std::string>& names) {
  std::vector<toml::table> order;
  std::set<std::string> seen;
  const std::function<void(const std::string&)> visit = [&](const std::string& name) {
    const auto rec = std::ranges::find_if(installed, [&](const toml::table& r) { return name_of_package(r) == name; });
    if (rec == installed.end() || !seen.insert(name).second) return;
    for (const auto& r : installed)
      if (needs_package(r, name)) visit(name_of_package(r));
    order.push_back(*rec);
  };
  for (const auto& name : names) visit(name);
  return order;
}

// A package that was taken out, as it was: from its kept source, with its record. `taken`: what it had taken over from you.
void put_back(Args& a, const toml::table& r, TakeOver taken) {
  const std::string name = name_of_package(r);
  const TakingOver taking(std::move(taken));
  restore_package(a, name, r["version"].value_or(std::string()), r["source"].value_or(std::string()), r["commit"].value_or(std::string()));
  State now = load_all();
  for (auto& x : now.packages)
    if (name_of_package(x) == name) x = r;
  save_all(now);
}

// What needs a package that is updated goes out before it and comes back after it, as it was (pb#1136). The update's note
// keeps their records, for one that is cut short.
struct Needers {
  std::vector<toml::table> records;  // in the order they go out
  std::map<std::string, TakeOver> taken;
  std::deque<PackageLock> locks;  // all of them before anything goes: refused while another command has one

  explicit Needers(std::vector<toml::table> r) : records(std::move(r)) {
    for (const auto& x : records) locks.emplace_back(name_of_package(x));
  }
  static std::vector<toml::table> of(const std::string& name) {
    auto rows = with_needers(load_all().packages, {name});
    std::erase_if(rows, [&](const toml::table& r) { return name_of_package(r) == name; });
    return rows;
  }
  toml::array note() const {
    toml::array rows;
    for (const auto& r : records) rows.push_back(r);
    return rows;
  }
  bool all_in() const {
    return std::ranges::all_of(records, [](const toml::table& r) { return package_record(name_of_package(r)).has_value(); });
  }
  // takes out those that are in
  void out(Args& a) {
    for (const auto& r : records) {
      const std::string name = name_of_package(r);
      if (!package_record(name)) continue;
      if (!taken.contains(name)) taken[name] = taken_over(name);
      const TakingOver taking(taken[name]);
      StdoutToStderr quiet;
      remove_package(a, name, false);
    }
  }
  // puts back those that are out, the needed first
  void back(Args& a) {
    for (auto r = records.rbegin(); r != records.rend(); ++r) {
      const std::string name = name_of_package(*r);
      if (package_record(name)) continue;
      try {
        put_back(a, *r, taken[name]);
      } catch (const std::exception& e) {
        throw std::runtime_error(name + ", which needs it, couldn't be installed again: " + e.what());
      }
    }
  }
};

// Installs packages again, each from its kept source as an update puts one back (its record kept as it was: its pins,
// its hub). A package another needs can't be taken out while that one is in (an app refuses to remove a toolkit another
// requires), so each that needs one of them goes out first, and comes back after what it needs. Gives, by package, why
// one isn't done; the others are.
std::map<std::string, std::string> reinstall_packages(Args& a, const std::vector<std::string>& wanted) {
  const std::vector<toml::table> order = with_needers(load_all().packages, wanted);
  std::map<std::string, std::string> why;
  for (const auto& name : wanted)
    if (std::ranges::none_of(order, [&](const toml::table& r) { return name_of_package(r) == name; })) why[name] = "its package " + name + " isn't installed";
  std::deque<PackageLock> live;  // all of them before anything goes
  try {
    for (const auto& r : order) live.emplace_back(name_of_package(r));
  } catch (const std::exception& e) {
    for (const auto& r : order) why[name_of_package(r)] = e.what();
    return why;
  }

  const Holding waiting(g_failures_wait);  // what comes back may meet another version of its app than it went in for
  const UnfinishedNote note;               // what goes out is put back by the next command, should this one not get to it
  std::vector<toml::table> out;  // taken out, in that order
  std::map<std::string, TakeOver> taken;
  for (const auto& r : order) {
    const std::string name = name_of_package(r);
    // one that needs it is still in: it can't go either
    if (const auto in = std::ranges::find_if(order, [&](const toml::table& x) { return needs_package(x, name) && why.contains(name_of_package(x)); }); in != order.end()) {
      why[name] = why[name_of_package(*in)];
      continue;
    }
    try {
      taken[name] = taken_over(name);
      const TakingOver taking(taken[name]);
      StdoutToStderr quiet;
      g_unfinished->out.push_back(r), g_unfinished->taken[name] = taken[name].addons, g_unfinished->write();
      remove_package(a, name, false);
      out.push_back(r);
    } catch (const std::exception& e) {
      why[name] = e.what();
      if (!g_unfinished->out.empty() && name_of_package(g_unfinished->out.back()) == name) g_unfinished->out.pop_back(), g_unfinished->write();
    }
  }
  g_unfinished->installing = true, g_unfinished->write();

  std::set<std::string> gone;  // taken out and not back
  for (auto r = out.rbegin(); r != out.rend(); ++r) {
    const std::string name = name_of_package(*r), version = (*r)["version"].value_or(std::string());
    const std::string removed = name + " " + version + " is removed: paperboat package install --from " + kept_source(name, version).string();
    // never installed over a missing one: that would fetch whatever an index has in its place
    if (const auto missing = std::ranges::find_if(gone, [&](const std::string& g) { return needs_package(*r, g); }); missing != gone.end()) {
      why[name] = "it needs " + *missing + ", which isn't back; " + removed;
      gone.insert(name);
      continue;
    }
    try {
      put_back(a, *r, taken[name]);
    } catch (const std::exception& e) {
      why[name] = std::string(e.what()) + "; " + removed;
      gone.insert(name);
    }
  }
  g_unfinished->out.clear(), g_unfinished->taken.clear(), g_unfinished->installing = false, g_unfinished->write();  // what isn't back is said
  return why;
}

// What came of installing stale add-ons again: each one said (a package's once) with why not, "" once done; and, of the
// other packages taken out only because they need one of those, what is said of each that isn't done.
struct Reinstalled {
  std::vector<std::pair<StaleHosted, std::string>> said;
  std::vector<std::string> others;
};

// Its record, when it waits now: its package is back without it (nullopt: it is in)
std::optional<toml::table> waiting_now(const StaleHosted& s) {
  for (const auto& r : load_state())
    if (same_addon(r, s.kind, s.name) && r["state"].value_or(std::string()) == "pending") return r;
  return std::nullopt;
}

// Installs them again, for their apps as they are now: a package's add-ons with their package, a loose one from where it
// came.
Reinstalled reinstall_hosted(Args& a, const std::vector<StaleHosted>& stale) {
  std::vector<std::string> packages;
  for (const auto& s : stale)
    if (s.owner != "loose") packages.push_back(s.owner);
  std::map<std::string, std::string> why;
  try {
    if (!packages.empty()) why = reinstall_packages(a, packages);
  } catch (const std::exception& e) {
    for (const auto& name : packages) why[name] = e.what();
  }
  Reinstalled done;
  std::set<std::string> said_of;
  for (const auto& s : stale) {
    if (s.owner == "loose") {
      done.said.emplace_back(s, reinstall_loose(a, s));
      continue;
    }
    // one that waits is said by itself; of the rest, a package's once
    const auto waits = why[s.owner].empty() ? waiting_now(s) : std::nullopt;
    if (waits) done.said.emplace_back(s, (*waits)["failed"].value_or(std::string()));
    else if (said_of.insert(s.owner).second) done.said.emplace_back(s, why[s.owner]);
  }
  for (const auto& [name, w] : why)
    if (!said_of.contains(name)) done.others.push_back(name + ": " + w);
  return done;
}

// What is said of one installed again, or not; a form of its own when the version it went in for wasn't noted
std::string hosted_reinstalled(const StaleHosted& s) {
  if (waiting_now(s))  // its app's version isn't one it works with
    return said::words("paperboat.msg.hosted-waits", {{"kind", s.kind}, {"name", s.name}, {"app", app_label(s.app)}, {"now", s.now}});
  return said::words(s.was.empty() ? "paperboat.msg.hosted-unnoted-reinstalled" : "paperboat.msg.hosted-reinstalled",
                     {{"kind", s.kind}, {"name", s.name}, {"app", app_label(s.app)}, {"was", s.was}, {"now", s.now}});
}
std::string hosted_not_reinstalled(const StaleHosted& s, const std::string& why) {
  return said::words(s.was.empty() ? "paperboat.msg.hosted-unnoted-not-reinstalled" : "paperboat.msg.hosted-not-reinstalled",
                     {{"kind", s.kind}, {"name", s.name}, {"app", app_label(s.app)}, {"was", s.was}, {"now", s.now}, {"error", why}});
}

// After an app's update: each add-on of its kinds that went in for its old version, installed again for this one, and
// said (each package once).
void reinstall_hosted_by(Args& a, const std::string& app) {
  install_waiting(a);  // one that waited for this version of it goes in
  const auto done = reinstall_hosted(a, stale_hosted(app));
  for (const auto& [s, why] : done.said) std::cerr << "paperboat: " << (why.empty() ? hosted_reinstalled(s) : hosted_not_reinstalled(s, why)) << "\n";
  for (const auto& what : done.others) std::cerr << "paperboat: " << what << "\n";
}

// A package's add-on (`row`) that is your own instead, added from an address or a folder of yours, where the package has
// `want` from a repository: yours is what runs. {yours, the package's}, versions as said; nullopt when it is the package's.
std::optional<std::pair<std::string, std::string>> yours_instead(const toml::table& row, const Addon& want, const PackageManifest& man) {
  if (!row["yours"].value_or(false) || want.source.type != "git") return std::nullopt;
  const std::string source = row["source"].value_or(std::string()), url = git_tag(source).first, commit = row["commit"].value_or(std::string()),
                    yours = row["version"].value_or(std::string()), its = addon_version(want, man);
  if (fs::path(source).is_absolute()) {  // a folder: no commit says what is in it, so its version does
    if (yours == its) return std::nullopt;
  } else if (!(valid_git_url(url) || url.starts_with("file:///")) || commit == want.source.commit) {
    return std::nullopt;
  }
  // the same version at another commit: the commit tells them apart
  return std::pair{yours == its && !commit.empty() ? yours + ", commit " + commit.substr(0, 7) : yours, its};
}

// A runtime's environment for every folder that can't run any more (a venv whose Python is gone): what the record says
// is in it goes back, at the versions it has. The first of those adds makes the environment again. What can't be had is
// said, and stays on the record for `package doctor`.
void restore_environment(const Args& a, const std::string& runtime) {
  std::map<std::string, std::string> unasked;
  for (const auto& l : lost_packages(a, "", unasked, runtime)) {
    const std::string kind = l.record["kind"].value_or(std::string()), name = l.record["name"].value_or(std::string()),
                      owner = l.record["owner"].value_or(std::string("loose"));
    try {
      put_back_yours(a, runtime, l.record, l.listed);
      std::cerr << "paperboat: " << said::words("paperboat.msg.put-back", {{"kind", kind}, {"name", name}}) << "\n";
    } catch (const std::exception& e) {
      const std::string what = owner == "loose" ? said::words("paperboat.msg.added-gone", {{"kind", kind}, {"name", name}})
                                                : said::words("paperboat.msg.part-gone", {{"kind", kind}, {"name", name}, {"package", owner}});
      std::cerr << "paperboat: " << said::words("paperboat.msg.not-put-back", {{"what", what}, {"error", e.what()}})
                << "\n    paperboat package doctor says what to do\n";
    }
  }
}

// The record against what each handler says it installed. --fix adopts what is installed but not recorded (as loose)
// and drops records with nothing behind them; what it can't fix (a kind two apps declare, a file it skipped) it says.
fs::path update_journal(const std::string& name);
std::string rewritten(const std::string& source, const std::string& name, const std::string& version);
fs::path kept_source(const std::string& name, const std::string& version);
std::vector<std::string> indexes_needing_newer();  // below, with the indexes
// What is said of an installed package whose index says it has left (left.toml), and the command that answers it.
struct Departure {
  std::string words, fix;
};
std::map<std::string, Departure> departures(const State& s);  // below, with the indexes

// What a change that was killed left half in among a runtime's packages, for every folder (an older Paperboat's: since
// 0.17.0 a change is made on a copy where the runtime has user_change). Asked of the runtimes that have packages of
// yours here and can start at once: nothing is pulled and no machine started for it. {runtime, name}; `fix` takes them out.
std::vector<std::pair<std::string, std::string>> half_changes(const Args& a, bool fix, std::map<std::string, std::string>& unasked) {
  std::vector<std::pair<std::string, std::string>> out;
  const Catalog catalog = default_catalog();
  std::set<std::string> volumes;  // <runtime>-<its version> → its packages for every folder
  std::error_code ec;
  for (const auto& d : fs::directory_iterator(paths::home() / "state" / "deps", ec))
    if (fs::is_directory(d.path() / "shared", ec) || fs::is_directory(d.path() / "user", ec)) volumes.insert(d.path().filename().string());
  json listed;
  for (const Manifest& m : catalog.all()) {
    if (!m.packages || !m.packages->scripts.contains("user_change") ||
        std::ranges::none_of(volumes, [&](const std::string& v) { return v.starts_with(m.name + "-"); }))
      continue;
    try {
      Args quiet = as_command(a, "package.list", {m.name});
      if (!starts_at_once(quiet, listed, m)) continue;
      Args ask = quiet;
      ask.within = answer_wait();
      packages_quietly(ask, "list", {m.name});
      const auto half = last_half;
      if (fix && !half.empty()) packages_quietly(quiet, "mend", {m.name});
      for (const auto& n : half) out.emplace_back(m.label, n);
    } catch (const std::exception& e) {
      unasked.try_emplace(m.label, e.what());
    }
  }
  return out;
}

json g_taken_back = json::array();                 // what this command did about installs cut short (take_back_installs)
int package_doctor(Args& a) {
  std::vector<std::pair<std::string, std::string>> skipped;
  const auto kinds = declared_kinds(&skipped);
  const bool fix = a.has("--fix");
  json heal_updates(Args & a, bool fix);
  const json cut_short = heal_updates(a, fix);
  json problems = json::array(), fixed = json::array();
  const auto problem = [&](const std::string& what, const std::string& how) { problems.push_back({{"what", what}, {"fix", how}}); };
  json from_hubs = json::array();  // what came from a hub (paperboat#259), whether its folder is still there, and why it can't be read
  for (const auto& r : load_all().packages)
    if (r["hub"].is_string()) {
      const std::string hub_path = r["hub_path"].value_or(std::string()), pkg = r["name"].value_or(std::string()), hub_name = r["hub_name"].value_or(std::string());
      bool gone = hub_path.empty();
      std::string unread;  // its hub.toml is there and can't be read: not gone (#977)
      try {
        gone = gone || !paperboat::hub::hub_text(hub_path);
      } catch (const paperboat::hub::HubError& e) {
        unread = hub_unreadable(hub_path, e.reason).what();
      }
      from_hubs.push_back({{"name", pkg}, {"version", r["version"].value_or(std::string())}, {"hub", hub_name}, {"hub_id", r["hub"].value_or(std::string())}, {"path", hub_path}, {"gone", gone}});
      if (!unread.empty()) {
        from_hubs.back()["problem"] = unread;
        problem(pkg + " came from hub " + hub_name + ": " + unread, "it keeps working as installed");
      }
      if (gone) problem(pkg + " came from hub " + hub_name + ", whose folder isn't at " + hub_path + " any more",
                        "it keeps working as installed; open the hub where it is now to follow it, or remove " + pkg);
    }
  for (const auto& u : cut_short)
    if (!u.value("fixed", false)) problems.push_back(u);
  for (const auto& x : g_taken_back)  // --fix
    if (x.value("fixed", false)) fixed.push_back(x["what"]);
    else problems.push_back(x);
  if (!fix)
    for (const auto& n : installs_cut_short())
      problem(said::words("paperboat.msg.install-cut-short", {{"package", n.name}, {"version", n.version}}), "paperboat package doctor --fix takes it back now");
  std::map<std::string, std::string> unasked;  // the runtimes that couldn't be asked, with why
  for (const auto& [runtime, name] : half_changes(a, fix, unasked)) {
    const said::Values v = {{"runtime", runtime}, {"package", name}};
    if (fix) fixed.push_back(said::words("paperboat.msg.half-package-out", v));
    else problem(said::words("paperboat.msg.half-package", v), "paperboat package doctor --fix takes it out; then add it again if you want it");
  }
  json notes = json::array();  // news, not problems: an update to have
  for (const auto& d : adopt_release_apps(a, fix))  // apps installed from their GitHub releases (P9): recorded, adopted by their index package
    if (d.done) fixed.push_back(d.what);
    else if (d.note) notes.push_back({{"what", d.what}, {"fix", d.fix}});
    else problem(d.what, d.fix);
  for (const auto& d : apps_behind_their_package(a, fix))
    if (d.done) fixed.push_back(d.what);
    else problem(d.what, d.fix);
  for (const auto& d : apps_off_their_index()) problem(d.what, d.fix);
  for (const auto& what : indexes_needing_newer()) notes.push_back({{"what", what}, {"fix", "update Paperboat"}});
  for (const auto& [name, gone] : departures(load_all())) notes.push_back({{"what", gone.words}, {"fix", gone.fix}});
  {  // an installed app whose folder isn't there (QA of 0.6.0, N1): a checkout moved or deleted, a link to nothing
    std::error_code aec;
    std::vector<std::string> apps;
    for (const auto& f : fs::directory_iterator(paths::home() / "apps", aec))
      if (f.path().extension() == ".toml") apps.push_back(f.path().stem().string());
    std::ranges::sort(apps);
    for (const auto& app : apps) {
      if (std::error_code dec; fs::is_directory(app_dir(app), dec)) continue;
      const json inst = installed(app);
      const std::string from = inst.is_null() ? "" : inst["from"].get<std::string>(), package = app_package(app);
      const std::string again = !from.empty()     ? "put it back there, or paperboat app install " + app + " --from <its folder>"
                                : package.empty() ? "paperboat app install " + app + " again"
                                                  : "paperboat package remove " + shell_word(package) + ", then install it again";
      problem("app " + app + "'s folder isn't there" + (from.empty() ? "" : " (" + from + ")"), again + ", or paperboat app uninstall " + app);
    }
  }
  {  // a package recorded twice (pb#342: an update rolled back while it ran)
    std::map<std::string, std::vector<std::string>> versions;
    for (const auto& r : load_all().packages) versions[r["name"].value_or(std::string())].push_back(r["version"].value_or(std::string()));
    for (const auto& [name, vs] : versions)
      if (vs.size() > 1) {
        std::string list;
        for (const auto& v : vs) list += (list.empty() ? "" : ", ") + v;
        problem(name + " has " + std::to_string(vs.size()) + " records (" + list + ")", "paperboat package remove " + shell_word(name) + ", then install it again");
      }
  }
  {  // what each package asks for, against the record (QA's NEW-3: a package left without its add-ons, one of them loose at
     // another version). Read from its kept manifest, through the plan an install makes: what it would leave out (a paid
     // one, one a runtime can't take in the user scope, an optional one) isn't expected.
    const State st = load_all();
    for (const auto& r : st.packages) {
      const std::string pkg = r["name"].value_or(std::string()), ver = r["version"].value_or(std::string());
      std::error_code mec;
      const fs::path m = kept_source(pkg, ver) / "paperboat-package.toml";
      // an update of it, running or cut short, is said above: what it has taken out so far isn't missing (pb#360)
      if (!fs::is_regular_file(m, mec) || fs::exists(update_journal(pkg), mec)) continue;
      std::optional<PackageManifest> man;
      json plan;
      try {
        man = package_from(m.string());
        plan = package_plan(*man);
      } catch (const std::exception&) {
        continue;  // a kept copy it can't read: an update can't put it back either, which install says
      }
      const std::string again = "paperboat package remove " + shell_word(pkg) + ", then install it again";
      for (const auto& x : plan["addons"]) {
        const std::string state = x.value("state", ""), kind = x.value("kind", ""), name = x.value("name", "");
        if (x.value("optional", false) || !std::set<std::string>{"install", "replace", "adopt", "share", "conflict", "pending"}.contains(state)) continue;
        const auto row = std::ranges::find_if(st.addons, [&](const toml::table& t) { return same_addon(t, kind, name); });
        const std::vector<std::string> owners = row != st.addons.end() ? owners_of(*row) : std::vector<std::string>{};
        const Addon* want = nullptr;
        for (const auto& w : man->addons)
          if (w.kind == kind && w.name == name) want = &w;
        if (std::ranges::find(owners, pkg) != owners.end()) {
          // yours, where the package has another: what runs is said, and stays yours
          if (const auto own = want ? yours_instead(*row, *want, *man) : std::nullopt) {
            const std::string with = pinned_by(r).empty() ? pkg : app_label(pinned_by(r));
            problem(name + " here is the one you added" + (own->first.empty() ? "" : " (" + own->first + ")"),
                    "to use the one that comes with " + with + " (" + own->second + "): paperboat addon remove " + shell_word(kind) + " " + shell_word(name));
          }
          continue;
        }
        const std::string wants = want && want->source.type == "registry" ? want->source.version : "";
        const std::string have = row != st.addons.end() ? (*row)["version"].value_or(std::string()) : "";
        if (row != st.addons.end() && owners.empty() && !wants.empty() && !have.empty() && have != wants)
          problem(kind + " " + name + " " + have + " is loose, but " + pkg + " " + ver + " asks for it at " + wants,
                  // the install is refused while yours is there, at another version: yours goes first (pb#360)
                  "paperboat addon remove " + shell_word(kind) + " " + shell_word(name) + ", then " + again);
        else
          problem(pkg + " " + ver + " asks for " + kind + " " + name + ", which isn't recorded as its", again);
      }
    }
  }
  for (const auto& r : load_all().packages)
    if (const std::string why = rewritten(r["source"].value_or(std::string()), r["name"].value_or(std::string()), r["version"].value_or(std::string()));
        !why.empty())
      problem(why, "it keeps working as installed; the index's owner should publish a new version instead of rewriting one");
  std::set<std::string> unknown;  // whose addons.toml was skipped: their kinds are unknown for now, never gone
  for (const auto& [by, why] : skipped) {
    unknown.insert(by);
    problem(why, "fix that app's addons.toml, or install the app again");
  }
  std::map<std::string, std::vector<std::string>> by_kind;
  for (const auto& k : kinds) by_kind[k.kind].push_back(k.by);
  for (const auto& [kind, bys] : by_kind)
    if (bys.size() > 1) problem(kind + " is declared by both " + bys[0] + " and " + bys[1], "remove one of the two apps");

  {  // the packages that come with each installed app (pb#258)
    std::error_code ec;
    std::vector<std::string> apps;
    for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec))
      if (f.path().extension() == ".toml") apps.push_back(f.path().stem().string());
    std::ranges::sort(apps);
    for (const auto& app : apps) {
      const auto missing = pins_missing(app);
      if (missing.empty()) continue;
      if (fix && sync_pins(a, app).empty()) {
        for (const auto& m : missing) fixed.push_back("installed what comes with " + app_label(app) + " (" + m.substr(0, m.find(" comes with")) + ")");
        continue;
      }
      for (const auto& m : missing) problem(m, "paperboat package doctor --fix installs it");
    }
  }

  // An add-on installed for another version of its app than the one here (QA of 0.6.0, NB4): --fix installs it again
  if (fix) {
    const auto done = reinstall_hosted(a, stale_hosted());
    for (const auto& [st, why] : done.said) {
      if (why.empty()) fixed.push_back(hosted_reinstalled(st));
      else problem(hosted_not_reinstalled(st, why), "fix what it says, then paperboat package doctor --fix installs it again");
    }
    for (const auto& what : done.others) problem(what, "fix what it says, then run the command it names");
  } else {
    std::set<std::string> done;
    for (const auto& st : stale_hosted()) {
      if (st.owner != "loose" && !done.insert(st.owner).second) continue;
      problem(said::words(st.was.empty() ? "paperboat.msg.hosted-unnoted" : "paperboat.msg.hosted-stale",
                          {{"kind", st.kind}, {"name", st.name}, {"app", app_label(st.app)}, {"was", st.was}, {"now", st.now}}),
              "paperboat package doctor --fix installs it again");
    }
  }

  // A part of a package that is gone: --fix lets it wait again, so it goes in with what waits
  std::vector<toml::table> put_back;
  std::set<std::pair<std::string, std::string>> gone_said;
  for (const auto& r : gone_parts(load_all())) {
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string()), owner = r["owner"].value_or(std::string());
    const std::string what = said::words("paperboat.msg.part-gone", {{"kind", kind}, {"name", name}, {"package", owner}});
    gone_said.emplace(kind, name);
    if (!fix) {
      problem(what, "paperboat package doctor --fix puts it back");
      continue;
    }
    try {
      wait_again(r);
      put_back.push_back(r);
    } catch (const std::exception& e) {
      problem(what + ", and it can't be put back: " + e.what(), "paperboat package remove " + owner + ", then install it again");
    }
  }

  // A runtime's package deleted by hand, whether a package brought it or you added it: --fix puts it back
  std::map<std::string, std::pair<std::string, json>> listed_before;  // a runtime's part waiting to go in again: its runtime's list
  for (const auto& l : lost_packages(a, "", unasked)) {
    const std::string kind = l.record["kind"].value_or(std::string()), name = l.record["name"].value_or(std::string());
    std::string owner = l.record["owner"].value_or(std::string("loose"));
    if (owner == "loose") owner.clear();
    std::string part = name, version;  // what is gone: the record's own, or one that came with it
    if (!l.with.empty()) std::tie(part, version) = spec(l.with);
    const std::string what =
        !l.with.empty() ? said::words("paperboat.msg.brought-gone",
                                      {{"kind", kind}, {"name", part + " " + version}, {"with", owner.empty() ? name : name + " of package " + owner}})
        : owner.empty() ? said::words("paperboat.msg.added-gone", {{"kind", kind}, {"name", name}})
                        : said::words("paperboat.msg.part-gone", {{"kind", kind}, {"name", name}, {"package", owner}});
    if (!fix) {
      problem(what, "paperboat package doctor --fix puts it back");
      continue;
    }
    try {
      Args cmd = as_command(a, "package.list", {});
      if (a.has("--backend")) cmd.opt["--backend"] = a.get("--backend");
      if (!l.with.empty()) {
        const json now = packages_quietly(cmd, "add", {l.runtime, l.with});
        if (std::ranges::none_of(now, [&](const json& p) { return listed_as(p) == l.with; }))
          throw std::runtime_error("the runtime still doesn't list it");
      } else {
        // yours, a package's too or not, goes back as you had it; a package's own, or one whose source is a folder
        // within the package's (only the package can install that), goes in as the package installs it
        if (owner.empty() || (l.record["yours"].value_or(false) && l.record["source"].value_or(std::string()).find('#') == std::string::npos))
          put_back_yours(a, l.runtime, l.record, l.listed);
        else {
          if (l.listed) packages_quietly(cmd, "remove", {l.runtime, name});  // still on its list: a new add would find it there
          listed_before[kind + " " + name] = {l.runtime, packages_quietly(cmd, "list", {l.runtime})};
          wait_again(l.record);  // goes in with what waits, below, from the package's kept source
          put_back.push_back(l.record);
          continue;
        }
      }
      fixed.push_back(said::words("paperboat.msg.put-back", {{"kind", kind}, {"name", part}}));
    } catch (const std::exception& e) {
      std::string how = "fix what it says, then paperboat package doctor --fix puts it back";
      if (owner.empty() || l.record["yours"].value_or(false)) {  // yours: there is another way, at another version
        const std::string other = !l.with.empty() ? "paperboat addon add " + kind + " " + shell_word(part) + " installs today's version" : other_way(l.record);
        how = dynamic_cast<const NotThere*>(&e) ? other : how + "; or " + other;
      }
      problem(said::words("paperboat.msg.not-put-back", {{"what", what}, {"error", e.what()}}), how);
    }
  }
  for (const auto& [runtime, why] : unasked)
    notes.push_back({{"what", said::words("paperboat.msg.packages-unchecked", {{"runtime", runtime}, {"why", why}})},
                     {"fix", why.starts_with("it didn't answer") ? "run paperboat package doctor again once it answers"
                                                                 : "get it ready (paperboat runtime list says what it lacks), then run paperboat package doctor again"},
                     {"unchecked", runtime}});  // --json: a note that isn't news, so the apps say it beside the problems

  // An add-on still waiting, though its kind is taken now (pb#444): its install failed when its kind came (a toolkit
  // whose plugin couldn't build: no CMake), and nothing tries it again by itself. --fix tries it, as the app's install
  // did; once what it lacked is there, it goes in.
  {
    std::vector<std::pair<std::string, std::string>> due;  // what each waits for: its owner, why
    for (const auto& r : load_state())
      if (r["state"].value_or(std::string()) == "pending" && takes_waiting(kinds, r))
        due.emplace_back(r["kind"].value_or(std::string()) + " " + r["name"].value_or(std::string()), r["owner"].value_or(std::string()));
    if (fix && !due.empty()) {
      for (const auto& w : try_waiting(a, false)) {  // doctor says what it did
        const auto was = std::ranges::find_if(put_back, [&](const toml::table& r) { return same_addon(r, w.kind, w.name); });
        std::string error = w.error;
        if (was != put_back.end()) {  // its record says where it came from as before, and all of it when it isn't back
          // a runtime's is back only once the runtime lists it again, at the version the record has
          if (const auto part = listed_before.find(w.kind + " " + w.name); error.empty() && part != listed_before.end()) {
            const auto& [runtime, had] = part->second;
            try {
              Args cmd = as_command(a, "package.list", {});
              if (a.has("--backend")) cmd.opt["--backend"] = a.get("--backend");
              error = not_back(cmd, runtime, w.name, recorded_version(*was), had, packages_quietly(cmd, "list", {runtime}), false);
            } catch (const std::exception& e) {
              error = e.what();
            }
          }
          State now = load_all();
          for (auto& r : now.addons)
            if (!same_addon(r, w.kind, w.name)) continue;
            else if (!error.empty()) r = *was;
            else {
              const auto restore = [&](const char* key) {
                if (const auto* v = was->get(key)) r.insert_or_assign(key, *v);
                else r.erase(key);
              };
              for (const char* key : {"source", "commit", "yours"}) restore(key);
              // a runtime's add that put in only what had been lost: the version noted before stays, and what else it brought
              if (!r.contains("version")) restore("version"), restore("there_before");
              if ((*was)["native"].value_or(false)) r.insert_or_assign("native", true);  // put there once: see it still
              for (const auto& e : brought_of(*was))
                if (std::ranges::count(brought_of(r), e) == 0) {
                  if (!r.contains("brought")) r.insert("brought", toml::array{});
                  r["brought"].as_array()->push_back(e);
                }
            }
          save_all(now);
          if (error.empty()) fixed.push_back("put back " + w.kind + " " + w.name + " of package " + w.owner + " → " + w.label);
          else
            problem(w.kind + " " + w.name + " came with package " + w.owner + " but is not installed, and couldn't be put back: " + error,
                    "fix what it says, then paperboat package doctor --fix puts it back");
        } else if (w.error.empty()) fixed.push_back("installed the waiting app package " + w.kind + " " + w.name + " of package " + w.owner + " → " + w.label);
        else problem(w.kind + " " + w.name + " of package " + w.owner + " still waits: " + w.error,
                     "fix what it says, then paperboat package doctor --fix installs it");
      }
    } else {
      for (const auto& r : load_state()) {
        const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string());
        const KindHandler* h = r["state"].value_or(std::string()) == "pending" ? takes_waiting(kinds, r) : nullptr;
        if (!h) continue;
        const std::string failed = r["failed"].value_or(std::string());
        problem(kind + " " + name + " of package " + r["owner"].value_or(std::string()) + " still waits, though " + h->by + " takes " + kind +
                    " now" + (failed.empty() ? "" : ": its install failed: " + failed),
                failed.empty() ? "paperboat package doctor --fix installs it" : "fix what it says, then paperboat package doctor --fix installs it");
      }
    }
  }

  auto rows = load_state();
  const auto rows_before = rows.size();
  std::vector<toml::table> adopt;
  std::set<std::pair<std::string, std::string>> cut;  // what an install that was cut short had put in
  if (!fix)
    if (const auto notes_left = installs_cut_short(); !notes_left.empty()) {
      for (const auto& r : record_on_disk().addons) cut.emplace(r["kind"].value_or(std::string()), r["name"].value_or(std::string()));
      for (const auto& n : notes_left) cut.emplace(n.kind, n.adding);
    }
  // a record is kept whatever doctor finds when its handler's file was skipped, or a package brought it (that package
  // says what it needs, pb#255)
  const auto keep = [&](const toml::table& r, const std::string& why, const std::string& way) {
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string()), owner = r["owner"].value_or(std::string("loose"));
    if (unknown.contains(r["by"].value_or(std::string()))) {
      problem(kind + " " + name + " is left as it is: " + r["by"].value_or(std::string()) + "'s addons.toml was skipped", "fix that app's addons.toml");
      return true;
    }
    if (owner != "loose") {
      if (!gone_said.contains({kind, name}))
        problem(kind + " " + name + " came with package " + owner + " but " + why, way + "paperboat package remove " + owner);
      return true;
    }
    return false;
  };
  for (const auto& [kind, bys] : by_kind) {
    if (bys.size() != 1) continue;
    const KindHandler& h = the_handler(kinds, kind);
    std::string error;
    const auto have = installed_by(h, error);
    if (!error.empty()) problem(error, "install " + h.by.substr(h.by.find(' ') + 1) + " again");
    if (!have) continue;
    std::set<std::string> recorded;
    for (auto it = rows.begin(); it != rows.end();) {
      const std::string name = (*it)["name"].value_or(std::string());
      if ((*it)["kind"].value_or(std::string()) != kind) {
        ++it;
        continue;
      }
      recorded.insert(name);
      if ((*it)["state"].value_or(std::string()) == "pending") {  // waiting: said above, never adopted or dropped here
        ++it;
        continue;
      }
      if (have->contains(name) || keep(*it, "is not installed", "install the package again after ")) {
        ++it;
        continue;
      }
      if (fix) {
        fixed.push_back("dropped " + kind + " " + name + " (recorded, not installed)");
        it = rows.erase(it);
        continue;
      }
      problem(kind + " " + name + " is recorded but not installed", "paperboat package doctor --fix drops the record, or paperboat addon add it again");
      ++it;
    }
    if (h.via == "app") continue;  // apps keep their own install markers; `app install` needs no record
    for (const auto& name : *have) {
      if (recorded.contains(name) || cut.contains({kind, name})) continue;  // the second: said above, with its install
      if (fix) {
        adopt.push_back(toml::table{{"kind", kind}, {"name", name}, {"owner", "loose"}, {"by", h.by}, {"source", kFoundByDoctor}});
        fixed.push_back("adopted " + kind + " " + name + " (installed, not recorded)");
      } else {
        problem(kind + " " + name + " is installed but not recorded", "paperboat package doctor --fix adopts it");
      }
    }
  }
  for (auto it = rows.begin(); it != rows.end();) {
    const std::string kind = (*it)["kind"].value_or(std::string()), name = (*it)["name"].value_or(std::string());
    // waiting for its kind (pb#322): nothing takes it yet, as designed; it installs when its kind comes
    if ((*it)["state"].value_or(std::string()) == "pending" || by_kind.contains(kind) || keep(*it, "nothing takes " + kind + " any more", "install the app that took it again, or ")) {
      ++it;
      continue;
    }
    if (fix) {
      fixed.push_back("dropped " + kind + " " + name + " (nothing takes " + kind + ")");
      it = rows.erase(it);
      continue;
    }
    problem("nothing takes " + kind + " any more, but " + kind + " " + name + " is recorded", "paperboat package doctor --fix drops the record");
    ++it;
  }
  if (fix && (rows.size() != rows_before || !adopt.empty())) {
    rows.insert(rows.end(), adopt.begin(), adopt.end());
    save_state(rows);
  }
  const int code = problems.empty() ? 0 : 1;
  if (a.json_out) return print_json({{"problems", problems}, {"fixed", fixed}, {"notes", notes}, {"from_hubs", from_hubs}}), code;
  for (const auto& f : fixed) std::cout << f.get<std::string>() << "\n";
  for (const auto& n : notes) std::cout << "· " << n["what"].get<std::string>() << "\n    " << n["fix"].get<std::string>() << "\n";
  for (const auto& p : problems) std::cout << "✗ " << p["what"].get<std::string>() << "\n    " << p["fix"].get<std::string>() << "\n";
  for (const auto& h : from_hubs)
    if (!h["gone"].get<bool>() && !h.contains("problem"))  // a gone one, or one that can't be read, is a problem, said above
      std::cout << h["name"].get<std::string>() << " " << h["version"].get<std::string>() << " came from hub " << h["hub"].get<std::string>() << "\n";
  // not said of what wasn't looked at
  if (problems.empty() && fixed.empty() && unasked.empty()) std::cout << "Nothing to fix: every app package is where its record says.\n";
  return code;
}

// `package add|remove <runtime> <name>`: the old form of `addon add|remove <kind> …` (pb#254). It still works, says the
// new form, and records what it adds.
int package_remove(Args& a);

// What the runtime lists, as `package list` says it; nullopt when it can't say.
std::optional<json> listed_by(const Args& a, const std::string& runtime) {
  Args l = a;
  l.pos = {runtime};
  l.json_out = true;
  l.opt.erase("--dry-run");
  std::ostringstream captured;
  auto* const out = std::cout.rdbuf(captured.rdbuf());
  try {
    packages(l, "list");
    std::cout.rdbuf(out);
    return json::parse(captured.str()).at("packages");
  } catch (...) {
    std::cout.rdbuf(out);
    return std::nullopt;
  }
}

int package_old_form(Args& a, const std::string& op) {
  if (op == "remove" && a.pos.size() == 1) return package_remove(a);  // `package remove <package>`
  const std::string runtime = a.arg(0);
  // `package remove a b c`: several packages, not a runtime's package (QA N13 said "packages are for the julia … runtimes, not a")
  const Catalog catalog = default_catalog();
  if (const Manifest* m = catalog.resolve(runtime); op == "remove" && a.pos.size() >= 2 && !(m && m->packages)) {
    std::string names;
    for (std::size_t i = 0; i < a.pos.size(); ++i) names += (i == 0 ? "" : i + 1 == a.pos.size() ? " and "
                                                                                                 : ", ") +
                                                            a.pos[i];
    throw say("paperboat.msg.remove-one-package", {{"packages", names}, {"first", runtime}}, 2);
  }
  if (runtime.empty() || runtime.find('@') != std::string::npos) return packages(a, op);  // a pinned runtime: only this form says it
  const Manifest m = with_packages(runtime);
  const std::string kind = m.packages->kind;
  if (kind.empty()) return packages(a, op);
  if (op == "remove") {
    const auto rows = load_state();
    if (std::ranges::none_of(rows, [&](const toml::table& r) { return same_addon(r, kind, a.arg(1)); })) {
      // added before records, or never: the runtime's own list says which, so a name it doesn't have is said plainly
      // and not left to the remove script's trace (QA of 0.6.0, NB7)
      if (const auto listed = listed_by(a, runtime)) {
        const std::pair<std::string, std::string> asked = spec(a.arg(1));
        const std::string &name = asked.first, &version = asked.second;
        const auto named = [&](const json& p) { return p.value("name", std::string()) == name; };
        if (std::ranges::none_of(*listed, named)) throw say("paperboat.msg.addon-not-added", {{"kind", kind}, {"name", name}}, 2);
        // a runtime that keeps a folder per version (omc's): another one of that name is not it, and nothing would go
        if (!version.empty() && m.packages->scripts.contains("remove_version") &&
            std::ranges::none_of(*listed, [&](const json& p) { return named(p) && p.value("version", std::string()) == version; }))
          throw say("paperboat.msg.none-installed", {{"name", name}, {"version", version}}, 2);
      }
      return packages(a, op);
    }
  }
  std::cerr << "paperboat: the new form is `paperboat addon " << op << " " << kind << " " << a.arg(1) << "`\n";
  a.pos = {kind, a.arg(1)};
  return op == "add" ? addon_add(a) : addon_remove(a);
}

// ── installing packages (pb#255): every add-on of a package to its kind's handler, as one transaction. An add-on goes
// through `addon add` (the same handlers, the same checks); one that fails rolls back the ones before it. Add-ons no
// installed app or runtime takes yet are recorded as pending. ──

std::string now_utc() {
  char out[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(out, sizeof out, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
  return out;
}

// The owner can read and write everything under `root`, and enter every folder (u+rwX), links never followed: an archive
// or a checkout whose folders can't be entered could otherwise be neither read nor removed (review of pb#277).
void open_up(const fs::path& root) {
  std::error_code ec;
  fs::permissions(root, fs::perms::owner_all, fs::perm_options::add, ec);
  for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    std::error_code e;
    if (it->is_symlink(e)) continue;  // chmod would change what it points at
    const bool dir = it->is_directory(e);
    fs::permissions(it->path(), dir ? fs::perms::owner_all : fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::add, e);
  }
}

// A stage that goes when the command ends, opened up first if it has to be; one that can't be removed is said.
struct Cleanup {
  fs::path p;
  ~Cleanup() {
    if (p.empty()) return;
    std::error_code e;
    fs::remove_all(p, e);
    if (e) {
      open_up(p);
      e.clear();
      fs::remove_all(p, e);
    }
    if (e) std::cerr << "paperboat: couldn't remove " << p.string() << " (" << e.message() << "): remove it by hand\n";
  }
};

// The bytes `argv` writes to stdout, counted as they come, never kept; it is stopped the moment they pass `cap`
// (`over`). None: it failed.
std::optional<std::uint64_t> stdout_bytes(const std::vector<std::string>& argv, std::uint64_t cap, bool& over) {
  over = false;
  std::vector<char*> p;  // made before the fork: the child allocates nothing
  for (const auto& s : argv) p.push_back(const_cast<char*>(s.c_str()));
  p.push_back(nullptr);
  int fd[2];
  if (::pipe(fd) != 0) return std::nullopt;
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(fd[0]), ::close(fd[1]);
    return std::nullopt;
  }
  if (pid == 0) {
    ::dup2(fd[1], 1);
    if (const int null = ::open("/dev/null", O_WRONLY); null >= 0) ::dup2(null, 2);
    ::close(fd[0]), ::close(fd[1]);
    ::execvp(p[0], p.data());
    ::_exit(127);
  }
  ::close(fd[1]);
  std::uint64_t n = 0;
  std::vector<char> buf(1 << 16);
  for (;;) {
    const ssize_t r = ::read(fd[0], buf.data(), buf.size());
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) break;
    n += static_cast<std::uint64_t>(r);
    if (n > cap) {
      over = true;
      ::kill(pid, SIGKILL);
      break;
    }
  }
  ::close(fd[0]);
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  if (over) return n;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return std::nullopt;
  return n;
}

// A .pbpkg into `dir`. Before anything is extracted (review of pb#275):
// - names, from tar's listing: none absolute, none with .., none twice (compared normalised: tk//x and tk/./x are tk/x),
//   at most 50,000 of them (PAPERBOAT_UNPACK_MAX_MEMBERS sets another number);
// - kinds, from the first letter of each member's mode (--numeric-owner: no name from the archive is read as anything):
//   files, folders and links only, never a fifo, a device or a hard link;
// - size: every member's bytes streamed out of the archive and counted, never parsed from text and never kept, stopped
//   past 2 GiB (PAPERBOAT_UNPACK_LIMIT lowers it); past 64 MiB never more than 1000 times its compressed size.
// Then it is extracted, and no link may leave it. A .pbpkg is a gzip tarball of a package's folder (`package pack`); an
// archive source's .tar.gz (P9) is held to the same, said as `shown` (its URL) and `what` ("archive").
void unpack(const std::string& file, const fs::path& dir, const std::string& shown = "", const std::string& what = "package") {
  std::uint64_t limit = std::uint64_t{2} << 30, max_members = 50000;
  if (const char* l = std::getenv("PAPERBOAT_UNPACK_LIMIT"); l && *l) limit = std::strtoull(l, nullptr, 10);
  if (const char* l = std::getenv("PAPERBOAT_UNPACK_MAX_MEMBERS"); l && *l) max_members = std::strtoull(l, nullptr, 10);
  const std::string named = shown.empty() ? file : shown;
  const auto refuse = [&](const std::string& why) { throw say("paperboat.msg.archive-refused", {{"file", named}, {"why", why}}, 2); };
  const auto lines = [&](std::vector<std::string> argv) {
    const auto r = ProcessRunner::run_sync(argv, {}, {}, std::chrono::minutes(2));
    if (!r.ok()) throw say("paperboat.msg.not-an-archive", {{"file", named}, {"what", what == "archive" ? "an archive" : "a " + what + " archive"}, {"error", paperboat::text::one_line(r.stderr_text)}}, 2);
    std::vector<std::string> out;
    std::istringstream in(r.stdout_text);
    for (std::string l; std::getline(in, l);) out.push_back(l);
    return out;
  };
  const auto names = lines({"tar", "-tzf", file}), detail = lines({"tar", "-tvzf", file, "--numeric-owner"});
  if (names.size() != detail.size()) refuse("can't be read member by member");
  if (names.size() > max_members) refuse("has more than " + std::to_string(max_members) + " members");
  std::set<std::string> seen;
  for (std::size_t i = 0; i < names.size(); ++i) {
    const std::string& n = names[i];
    const fs::path m(n);
    if (m.is_absolute() || n.starts_with('/') || std::ranges::any_of(m, [](const fs::path& part) { return part == ".."; }))
      refuse("has a member outside the " + what + " (" + n + ")");
    std::string key = m.lexically_normal().generic_string();  // tk//x, tk/./x and ./tk/x are all tk/x
    while (!key.empty() && key.back() == '/') key.pop_back();
    if (!key.empty() && key != "." && !seen.insert(key).second) refuse("has " + key + " twice");
    const char type = detail[i].empty() ? '?' : detail[i][0];
    if (type == 'p') refuse("holds a fifo (" + n + ")");
    if (type == 'c' || type == 'b') refuse("holds a device (" + n + ")");
    if (type == 'h') refuse("holds a hard link (" + n + ")");
    if (type != '-' && type != 'd' && type != 'l') refuse("holds a member of a kind a package never has (" + n + ")");
  }
  bool over = false;
  const auto total = stdout_bytes({"tar", "-xzOf", file}, limit, over);
  if (over) refuse("is bigger than " + std::to_string(limit) + " bytes unpacked");
  if (!total) refuse("can't be read to the end");
  std::error_code ec;
  const auto packed = std::max<std::uintmax_t>(fs::file_size(file, ec), 1);
  if (*total > (std::uint64_t{64} << 20) && *total / packed > 1000) refuse("unpacks to " + std::to_string(*total) + " bytes from " + std::to_string(packed));
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const auto x = ProcessRunner::run_sync({"tar", "-xzf", file, "-C", dir.string(), "--no-same-owner"}, {}, {}, std::chrono::minutes(5));
  if (!x.ok() && out_of_room(dir, x.stderr_text))  // an archive fetched into the home is there at the same time as its files
    throw no_room(named, *total + (file.starts_with((paths::home() / "cache").string()) ? packed : 0));
  if (!x.ok()) throw say("paperboat.msg.tar-failed", {{"file", named}, {"error", x.stderr_text}}, 2);
  open_up(dir);  // a folder member of mode 0644 would be neither readable nor removable
  refuse_links_out(dir, what);
}

// `--to <folder>` (else here) as a full path without `.` or `..`: `/home/me/./mytools` is never what a user is told
fs::path out_folder(Args& a) {
  fs::path p = fs::absolute(a.get("--to", ".")).lexically_normal();
  return p.has_filename() || p == p.root_path() ? p : p.parent_path();  // `/home/me/`: its trailing separator gone
}

// `package new <name> [--to <folder>]`: <folder>/<name>/paperboat-package.toml to start from.
int package_new(Args& a) {
  const std::string name = need_arg(a, "package name");
  const fs::path dir = out_folder(a) / name;
  const std::string text =
      "# A Paperboat package (the guide's page \"The package file\"). Add one [[addon]] per piece; try it in this\n"
      "# folder: `paperboat package install --from .`, share it with `paperboat package pack`.\n"
      "paperboat-package = 1\n\n[package]\nname        = \"" +
      name +
      "\"\nversion     = \"0.1.0\"\ndescription = \"\"\n"
      "# license   = \"MIT\"\n\n"
      "# [[addon]]\n# kind   = \"toolkit\"                   # `paperboat addon kinds` lists the kinds\n"
      "# name   = \"" +
      name + "\"\n# source = { path = \"toolkit\" }        # a folder in this one; or { git = …, commit = … }\n";
  try {
    parse_package(text);
  } catch (const PackageError& e) {
    throw say("paperboat.msg.bad-package-name", {{"name", name}}, 2);
  }
  std::error_code ec;
  if (fs::exists(dir, ec)) throw say("paperboat.msg.folder-there", {{"folder", dir.string()}}, 2);
  fs::create_directories(dir);
  try {
    write_whole(dir / "paperboat-package.toml", text);
  } catch (const Failure&) {
    fs::remove(dir, ec);  // made just above, and empty
    throw;
  }
  if (a.json_out) return print_json({{"name", name}, {"folder", dir.string()}}), 0;
  std::cout << "made " << (dir / "paperboat-package.toml").string() << "\n";
  return 0;
}

// `package pack [<folder>] [--to <folder>]`: the package checked (its manifest, every path source there, no link out)
// and written as <name>-<version>.pbpkg. A version is packed once: a change is a new version.
// `package make <name> <file>… [--to <folder>] [--license <spdx>]` (a user package, RFC §6.5): each file goes to the
// kind whose installer says it takes files ending so (`make` in its addons.toml, or the platform's kinds.toml). Files of
// one kind become one add-on, a folder named after the kind; a runtime manifest is an add-on of its own. The files are
// copied, never moved, into <folder>/<name>/ with a manifest at 0.1.0.

// The text of a hub's hub.toml, as the hub verbs read it (hub.hpp hub_text): refused where there is none, or it can't be read.
std::string hub_toml_text(const fs::path& root, const std::string& folder) {
  try {
    if (const auto text = paperboat::hub::hub_text(root)) return *text;
  } catch (const paperboat::hub::HubError& e) {
    throw hub_unreadable(root, e.reason);
  }
  throw say("paperboat.msg.not-a-hub", {{"folder", folder}}, 2);
}

HubInfo read_hub(const std::string& folder) {
  const fs::path root = fs::weakly_canonical(fs::absolute(folder)), file = hub_toml_path(root);
  const std::string text = hub_toml_text(root, folder);
  try {
    const toml::table t = toml::parse(text, file.string());
    HubInfo h{root, t["id"].value_or(std::string()), t["name"].value_or(std::string())};
    if (h.id.empty()) throw say("paperboat.msg.hub-no-id", {{"file", file.string()}}, 2);
    if (!valid_hub_id_chars(h.id)) throw say("paperboat.msg.hub-bad-id", {{"id", h.id}, {"file", file.string()}}, 2);
    if (h.name.empty()) h.name = root.filename().string();
    return h;
  } catch (const toml::parse_error& e) {
    throw say("paperboat.msg.hub-unreadable", {{"file", file.string()}, {"error", std::string(e.description())}}, 2);
  }
}

std::optional<HubInfo> active_hub(const Args& a) {
  if (a.has("--hub")) return read_hub(a.get("--hub"));
  if (const char* env = std::getenv("PAPERBOAT_ACTIVE_HUB"); env && *env) return read_hub(env);
  return std::nullopt;
}

// The hub that `package make` and `package install` are given with --hub: refused, before any of it is read, where a folder
// or file of it that they use is a link (hub.hpp refuse_linked).
void refuse_linked_hub(const std::string& folder) {
  try {
    paperboat::hub::refuse_linked(fs::weakly_canonical(fs::absolute(folder)), true);
  } catch (const paperboat::hub::HubError& e) {
    throw Failure(e.what(), e.code, e.extra);
  }
}

// A package's folder as a hub's is compared: canonical, without a trailing "/" ("…/mytools/" is that folder); empty when
// it can't be told. install --hub's clash and check's hub-own row ask the same question.
fs::path folder_key(const std::string& p) {
  std::error_code ec;
  fs::path at = fs::weakly_canonical(p, ec).lexically_normal();
  if (ec || p.empty()) return {};
  if (at.filename().empty()) at = at.parent_path();
  return at;
}

// The [packages] header of a hub.toml, on a line of its own; its third group is how that line ends.
const std::regex kPackagesHeader(R"((^|\n)\[packages\][ \t]*(#[^\n]*)?(\r?\n|$))");

// `line` added to a hub.toml's text: under the [packages] table if there is one, else a new one at the end.
std::string under_packages(std::string text, const std::string& line) {
  std::smatch m;
  if (std::regex_search(text, m, kPackagesHeader)) {
    const std::string eol = m[3].str() == "\r\n" ? "\r\n" : "\n";
    const auto at = static_cast<std::size_t>(m.position(0) + m.length(0));
    if (m[3].length() == 0) return text + eol + line + eol;  // the header is the file's last line
    return text.insert(at, line + eol);
  }
  return text + (text.empty() || text.ends_with('\n') ? "" : "\n") + "\n[packages]\n" + line + "\n";
}

// `[packages] <name> = { path = "packages/<name>" }` added to a hub's hub.toml as text, so the rest of the file stays as
// it was (Malachite's settings, its comments): under the [packages] table if there is one, else a new one at the end.
// The new text is read back before anything is written (review of #335): a [packages] written inline or by dotted keys
// (`packages = { … }`, `packages.x = …`) can't take a line under a header, and is refused in words rather than made
// unreadable. make calls this first and writes the text it returns last, once the package's folder is made.
std::string hub_toml_with(const HubInfo& h, const std::string& name) {
  const fs::path file = hub_toml_path(h.root);
  std::string text = read_file(file);
  const toml::table t = toml::parse(text);
  if (const auto* pk = t["packages"].as_table(); pk && pk->contains(name)) {
    // the very entry make writes: it stays as it is, and the folder decides whether the package is made again
    const auto* own = (*pk)[name].as_table();
    if (own && own->size() == 1 && (*own)["path"].value_or(std::string()) == "packages/" + name) return text;
    throw say("paperboat.msg.hub-has-package", {{"hub", h.name}, {"package", name}}, 2);
  }
  text = under_packages(text, name + " = { path = \"packages/" + name + "\" }");

  try {
    const toml::table back = toml::parse(text);
    if (back["packages"][name]["path"].value_or(std::string()) != "packages/" + name) throw say("paperboat.msg.hub-unwritten", {{"package", name}, {"file", file.string()}}, 2);
  } catch (const toml::parse_error& e) {
    throw say("paperboat.msg.hub-packages-form", {{"package", name}, {"file", file.string()}, {"error", std::string(e.description())}}, 2);
  }
  return text;
}

// hub.toml written whole or not at all (a temp file beside it, every write and the sync checked, then the rename): a full disk
// leaves the file as it was and says so.
void write_hub_toml(const HubInfo& h, const std::string& text) {
  try {
    paperboat::hub::write_whole(hub_toml_path(h.root), text);
  } catch (const paperboat::hub::HubError& e) {
    throw Failure(e.what(), e.code);
  }
}

// The text with the range of `[packages] <name>`, a string on a line of its own, replaced; the rest of that line stays. As
// it was where the entry is written another way: the reading back then refuses it.
std::string with_range(std::string text, const std::string& name, const std::string& range) {
  std::smatch header;
  if (!std::regex_search(text, header, kPackagesHeader)) return text;
  const auto from = static_cast<std::size_t>(header.position(0) + header.length(0));
  std::smatch next;
  static const std::regex table(R"((^|\n)[ \t]*\[)");
  const std::string rest = text.substr(from);
  const std::string section = std::regex_search(rest, next, table) ? rest.substr(0, static_cast<std::size_t>(next.position(0))) : rest;
  const std::string key = std::regex_replace(name, std::regex(R"(\.)"), "\\.");
  const std::regex entry("(^|\n)([ \t]*(?:" + key + "|\"" + key + "\"|'" + key + "')[ \t]*=[ \t]*)(\"(?:[^\"\\\\\n]|\\\\.)*\"|'[^'\n]*')");
  std::smatch m;
  if (!std::regex_search(section, m, entry)) return text;
  return text.replace(from + static_cast<std::size_t>(m.position(3)), static_cast<std::size_t>(m.length(3)), "\"" + range + "\"");
}

// What a hub's [packages] gets for a package installed with --hub.
struct Listing {
  std::string hub;           // its name
  std::string range, was;    // the range listed once this is done; `was`: the one it had
  std::string state;         // "added", "changed", "listed" (its range takes the version already), "own" (the hub's own folder)
  std::string before, after;  // hub.toml as read, and as it goes in
};

// Throws where hub.toml can't be read, or can't be written so as text. Writes nothing.
Listing listing_for(const fs::path& root, const std::string& package, const std::string& version) {
  try {
    paperboat::hub::refuse_linked(root);  // .paperboat and hub.toml: nothing is written in packages/
  } catch (const paperboat::hub::HubError& e) {
    throw Failure(e.what(), e.code, e.extra);
  }
  const fs::path file = hub_toml_path(root);
  Listing l;
  l.before = hub_toml_text(root, root.string());
  toml::table t;
  try {
    t = toml::parse(l.before, file.string());
  } catch (const toml::parse_error& e) {
    throw say("paperboat.msg.hub-unreadable", {{"file", file.string()}, {"error", std::string(e.description())}}, 2);
  }
  l.hub = t["name"].value_or(std::string());
  if (l.hub.empty()) l.hub = root.filename().string();
  l.range = "^" + version;
  const toml::node* have = nullptr;
  if (const auto* pk = t["packages"].as_table()) have = pk->get(package);
  if (have && have->is_table()) return l.state = "own", l;
  if (const auto range = have ? have->value<std::string>() : std::nullopt) {
    if (fits(version, *range)) return l.state = "listed", l.range = *range, l;
    l.was = *range;
  }
  l.state = have ? "changed" : "added";
  const std::string key = package.find('.') == std::string::npos ? package : "\"" + package + "\"";
  l.after = have ? with_range(l.before, package, l.range) : under_packages(l.before, key + " = \"" + l.range + "\"");
  // read back before anything is written: the same hub.toml, but for this one entry
  if (auto* pk = t["packages"].as_table()) pk->insert_or_assign(package, l.range);
  else t.insert_or_assign("packages", toml::table{{package, l.range}});
  try {
    if (toml::parse(l.after) != t) throw say("paperboat.msg.hub-unwritten", {{"package", package}, {"file", file.string()}}, 2);
  } catch (const toml::parse_error& e) {
    throw say("paperboat.msg.hub-packages-form", {{"package", package}, {"file", file.string()}, {"error", std::string(e.description())}}, 2);
  }
  return l;
}

// Written whole, and only over the text it was made from: a change another person or app saved meanwhile stays.
void write_listing(const fs::path& root, const Listing& l) {
  const fs::path file = hub_toml_path(root);
  try {
    paperboat::hub::write_file(file, l.after, {std::nullopt, [&] {
                                                 test_hold("hub-listing");  // a test saves the file meanwhile
                                                 if (paperboat::hub::hub_text(root) != std::optional(l.before))
                                                   throw say("paperboat.msg.hub-changed", {{"file", file.string()}}, 1);
                                               }});
  } catch (const paperboat::hub::HubError& e) {
    throw Failure(e.what(), e.code);
  }
}

// A runtime's add-on is a module its language imports (`using MyTools`, `loadModel(MyTools)`): the package's name,
// each part between hyphens capitalised (my-tools: MyTools). An app's kinds keep the package's name.
std::string module_name(const std::string& package) {
  std::string out;
  bool up = true;
  for (const char ch : package) {
    if (ch == '-' || ch == '_') up = true;  // each part capitalised: my-tools MyTools, mytools Mytools (the owner, review of #336)
    else out += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(ch))) : ch, up = false;
  }
  return out;
}

// One installed package as `package list --json` gives it; `package make --dry-run` gives the same row for a name taken.
fs::path kept_source(const std::string& name, const std::string& version);

std::pair<std::string, std::string> nothing_works(const std::string& package, bool name_paperboat = false);

json package_row(const State& s, const toml::table& r) {
  const std::string name = r["name"].value_or(std::string());
  int installed = 0, pending = 0;
  for (const auto& x : s.addons)
    if (owned_by(x, name)) ++(x["state"].value_or(std::string("installed")) == "pending" ? pending : installed);
  PackageManifest said;  // what it says of itself, from the manifest kept with it: known with no index
  try {
    said = load_package(kept_source(name, r["version"].value_or(std::string())) / "paperboat-package.toml");
  } catch (const PackageError&) {  // being replaced, or kept by none
  }
  json j = {{"name", name}, {"label", said.label}, {"description", said.description}, {"alias", said.alias}, {"version", r["version"].value_or(std::string())}, {"source", r["source"].value_or(std::string())}, {"commit", r["commit"].value_or(std::string())}, {"addons", installed}, {"pending", pending}, {"installed", r["installed"].value_or(std::string())}, {"hub", r["hub"].is_string() ? json(r["hub_name"].value_or(std::string())) : json(nullptr)}};
  if (const std::string needs = nothing_works(name, true).first; !needs.empty()) j["waits_for"] = needs;
  // its add-ons that are your own instead: what runs is yours, whatever the package's version says
  for (const auto& x : s.addons)
    for (const Addon& want : said.addons)
      if (owned_by(x, name) && same_addon(x, want.kind, want.name))
        if (const auto own = yours_instead(x, want, said))
          j["yours"].push_back({{"kind", want.kind}, {"name", want.name}, {"version", own->first}, {"comes", own->second}});
  return j;
}

// Is `dir` a folder with nothing in it but what make is about to write, byte for byte?
bool holds_only(const fs::path& dir, const std::vector<std::pair<fs::path, fs::path>>& copies, const std::string& manifest) {
  std::error_code ec;
  if (!fs::is_directory(fs::symlink_status(dir, ec))) return false;
  for (const auto& e : fs::recursive_directory_iterator(dir)) {
    if (!e.is_symlink() && e.is_directory()) continue;
    if (e.is_symlink() || !e.is_regular_file()) return false;
    const fs::path at = e.path().lexically_relative(dir);
    if (at == "paperboat-package.toml") {
      if (read_file(e.path()) != manifest) return false;
      continue;
    }
    const auto c = std::ranges::find_if(copies, [&](const auto& x) { return x.second == at; });
    if (c == copies.end() || read_file(c->first) != read_file(e.path())) return false;
  }
  return true;
}

// `package make --needs`: the packages it needs, each with a range, and what no package has ({kind, name, why}).
struct MadeNeeds {
  std::map<std::string, std::string> packages;
  json unpackaged = json::array();
};
// `guest`: the hub folder of the guest who makes it, as `paperboat list` has it.
MadeNeeds made_needs(const std::string& text, const std::string& package, const std::optional<fs::path>& guest);  // below, with package check

int package_make(Args& a) {
  const std::string name = need_arg(a, "package name");
  std::vector<std::string> files(a.pos.begin() + 1, a.pos.end());
  if (files.empty()) throw say("paperboat.msg.which", {{"what", "files"}, {"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  const auto kinds = declared_kinds();
  std::map<std::string, std::vector<fs::path>> by_kind;
  std::error_code ec;
  const bool dry = a.has("--dry-run");
  if (dry) {  // a folder (the Launcher's Choose a folder…): its files and those under it, by name; hidden ones left out
    std::vector<std::string> listed;
    for (const auto& f : files) {
      if (!fs::is_directory(f, ec)) {
        listed.push_back(f);
        continue;
      }
      std::vector<std::string> in;
      for (auto it = fs::recursive_directory_iterator(f, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it->path().filename().string().starts_with('.')) {
          if (it->is_directory(ec)) it.disable_recursion_pending();
          continue;
        }
        if (it->is_regular_file(ec) && !it->is_symlink(ec)) in.push_back(it->path().string());
        if (in.size() > 2000) throw say("paperboat.msg.too-many-files", {{"folder", f}}, 2);
      }
      std::ranges::sort(in);
      listed.insert(listed.end(), in.begin(), in.end());
    }
    files = std::move(listed);
  }
  json file_list = json::array();  // --dry-run: each file and what takes it (none: said, not refused)
  if (a.has("--hub") && a.has("--to")) throw say("paperboat.msg.hub-or-to", {}, 2);
  if (a.has("--hub")) refuse_linked_hub(a.get("--hub"));
  const std::optional<HubInfo> hub = a.has("--hub") ? std::optional(read_hub(a.get("--hub"))) : std::nullopt;
  for (const auto& f : files) {
    if (fs::is_directory(f, ec)) throw say("paperboat.msg.is-a-folder", {{"path", f}}, 2);
    if (!fs::is_regular_file(f, ec)) throw say("paperboat.msg.no-file", {{"path", f}}, 2);
    const std::string base = fs::path(f).filename().string();
    std::set<std::string> takers;  // the kinds with the longest ending that matches: .runtime.toml before .toml
    std::size_t longest = 0;
    for (const auto& k : kinds)
      for (const auto& end : k.make)
        if (!end.empty() && base.ends_with(end)) {
          if (end.size() > longest) takers.clear(), longest = end.size();
          if (end.size() == longest) takers.insert(k.kind);
        }
    if (dry) {
      json entry = {{"file", fs::absolute(f).string()}, {"kind", nullptr}, {"label", nullptr}, {"by", nullptr}};
      if (takers.size() == 1) {
        const KindHandler& h = the_handler(kinds, *takers.begin());
        entry.update({{"kind", h.kind}, {"label", h.label}, {"by", h.by}});
      } else if (takers.size() > 1) {
        entry["why"] = base + " is taken by both " + *takers.begin() + " and " + *std::next(takers.begin());
      }
      file_list.push_back(entry);
      if (takers.size() != 1) continue;
    }
    if (takers.empty()) throw say("paperboat.msg.no-maker", {{"file", base}}, 2);
    if (takers.size() > 1) throw say("paperboat.msg.maker-twice", {{"file", base}, {"first", *takers.begin()}, {"second", *std::next(takers.begin())}}, 2);
    by_kind[*takers.begin()].push_back(fs::absolute(f));
  }
  // a licence is an SPDX expression: written into the manifest, so never a quote, a backslash or a line of TOML
  static const std::regex kLicense(R"([A-Za-z0-9][A-Za-z0-9.+()-]*( +(AND|OR|WITH|and|or|with) +[A-Za-z0-9(][A-Za-z0-9.+()-]*)*)");
  if (a.has("--license") && !std::regex_match(a.get("--license"), kLicense))
    throw say("paperboat.msg.bad-licence", {{"licence", a.get("--license")}}, 2);
  const auto guest = a.has("--guest") ? std::optional<fs::path>(a.get("--guest")) : std::nullopt;
  const MadeNeeds needs = a.has("--needs") ? made_needs(a.get("--needs"), name, guest) : MadeNeeds{};
  const fs::path dir = (hub ? hub->root / "packages" : out_folder(a)) / name;
  const std::string hub_text = hub ? hub_toml_with(*hub, name) : "";  // read back first: a refusal writes nothing
  const std::string version = "0.1.0";  // a made package starts here; the --json answer says it, so no app assumes it
  std::string text =
      "# A Paperboat package made by `paperboat package make` from your own files (the guide's page \"The package\n"
      "# file\"). Try it in this folder: `paperboat package install --from .`; share it with `paperboat package pack`.\n"
      "paperboat-package = 1\n\n[package]\nname        = \"" +
      name + "\"\nversion     = \"" + version + "\"\n";
  text += a.has("--license") ? "license     = \"" + a.get("--license") + "\"\n" : "# license   = \"MIT\"\n";
  if (!needs.packages.empty()) text += "\n[dependencies]\n";
  for (const auto& [dep, range] : needs.packages) text += dep + " = \"" + range + "\"\n";
  for (const auto& x : needs.unpackaged) text += "\n# " + x["why"].get<std::string>() + "\n";
  std::vector<std::pair<fs::path, fs::path>> copies;  // from, to (inside the package)
  for (const auto& [kind, paths] : by_kind) {
    const KindHandler& h = the_handler(kinds, kind);
    if (h.via == "runtime") {  // each manifest its own add-on, named as it names its runtime
      for (const auto& f : paths) {
        Manifest m;
        try {
          m = load_manifest(f);
        } catch (const ManifestError& e) {
          throw say("paperboat.msg.not-a-runtime", {{"error", e.what()}}, 2);
        }
        const fs::path rel = fs::path("runtimes") / f.filename();
        text += "\n[[addon]]\nkind   = \"" + kind + "\"\nname   = \"" + m.name + "\"\nsource = { path = \"" + rel.generic_string() + "\" }\n";
        copies.emplace_back(f, rel);
      }
      continue;
    }
    const std::string addon = h.runtime.empty() ? name : module_name(name);
    text += "\n[[addon]]\nkind   = \"" + kind + "\"\nname   = \"" + addon + "\"\nsource = { path = \"" + kind + "\" }\n";
    for (const auto& f : paths) copies.emplace_back(f, fs::path(kind) / f.filename());
  }
  try {
    parse_package(text);
  } catch (const PackageError& e) {
    throw say("paperboat.msg.package-not-made", {{"error", e.what()}}, 2);
  }
  // a hub's folder that holds only what is about to be written: an earlier make's. Making it again overwrites nothing.
  const bool left = hub && holds_only(dir, copies, text);
  if (dry) {  // what it would make: nothing is written
    json addons = json::array();
    for (const auto& [kind, paths] : by_kind) {
      json fl = json::array();
      for (const auto& f : paths) fl.push_back(f.string());
      const KindHandler& h = the_handler(kinds, kind);
      addons.push_back({{"kind", kind}, {"name", h.via == "runtime" ? "" : h.runtime.empty() ? name
                                                                                             : module_name(name)},
                        {"files", fl}});
    }
    json installed = nullptr;  // the installed package of that name, if one is: the app can say the name is taken
    const State s = load_all();
    for (const auto& r : s.packages)
      if (!guest && r["name"].value_or(std::string()) == name) installed = package_row(s, r);
    const json out = {{"name", name}, {"folder", dir.string()}, {"files", file_list}, {"addons", addons}, {"there", !left && fs::exists(dir, ec)}, {"installed", installed}, {"dependencies", needs.packages}, {"unpackaged", needs.unpackaged}};
    if (a.json_out) return print_json(out), 0;
    for (const auto& f : file_list) std::cout << f["file"].get<std::string>() << ": " << (f["kind"].is_null() ? "nothing takes it" : f["kind"].get<std::string>()) << "\n";
    for (const auto& [dep, range] : needs.packages) std::cout << "needs package " << dep << " " << range << "\n";
    for (const auto& x : needs.unpackaged) std::cout << x["why"].get<std::string>() << "\n";
    return 0;
  }
  if (!left && fs::exists(dir, ec)) throw say("paperboat.msg.folder-there", {{"folder", dir.string()}}, 2);
  std::set<std::string> taken;  // checked before anything is written, so a refusal leaves no half-made folder
  for (const auto& [from, to] : copies)
    if (!taken.insert(to.generic_string()).second) throw say("paperboat.msg.named-twice", {{"file", to.filename().string()}}, 2);
  try {
    for (const auto& [from, to] : copies) {
      fs::create_directories((dir / to).parent_path());
      fs::copy_file(from, dir / to, fs::copy_options::skip_existing);  // there only when `left`: the same bytes
    }
    write_whole(dir / "paperboat-package.toml", text);
  } catch (const std::exception& e) {
    if (!left) fs::remove_all(dir, ec);
    throw say("paperboat.msg.cant-make", {{"path", dir.string()}, {"error", e.what()}});
  }
  if (hub) write_hub_toml(*hub, hub_text);  // last, once the folder is made
  if (a.json_out) return print_json({{"name", name}, {"version", version}, {"folder", dir.string()}, {"files", copies.size()}, {"hub", hub ? json(hub->name) : json(nullptr)}, {"dependencies", needs.packages}, {"unpackaged", needs.unpackaged}}), 0;
  std::cout << "made " << dir.string() << ": ";
  bool first = true;
  for (const auto& [kind, paths] : by_kind) std::cout << (first ? "" : ", ") << kind << " (" << paths.size() << (paths.size() == 1 ? " file)" : " files)"), first = false;
  std::cout << "\n";
  for (const auto& [dep, range] : needs.packages) std::cout << "  needs package " << dep << " " << range << "\n";
  for (const auto& x : needs.unpackaged) std::cerr << "paperboat: " << x["why"].get<std::string>() << "\n";
  return 0;
}

int package_pack(Args& a) {
  const fs::path dir = fs::absolute(a.arg(0).empty() ? "." : a.arg(0));
  const PackageManifest p = package_from(dir.string());
  std::error_code ec;
  for (std::size_t i = 0; i < p.addons.size(); ++i)
    if (p.addons[i].source.type == "path" && !fs::exists(dir / p.addons[i].source.path, ec))
      throw say("paperboat.msg.addon-path-outside", {{"index", std::to_string(i)}, {"kind", p.addons[i].kind}, {"name", p.addons[i].name}, {"path", p.addons[i].source.path}}, 2);
  refuse_links_out(dir, "folder");
  const fs::path out = out_folder(a), file = out / (p.name + "-" + p.version + ".pbpkg");
  if (fs::exists(file, ec)) throw say("paperboat.msg.packed-already", {{"file", file.string()}}, 2);
  fs::create_directories(out);
  // written outside the folder it packs (review of pb#275), and never with an archive in it: a .pbpkg packed into the
  // folder (the default --to) would ride along in the next version's
  const fs::path tmp = paths::home() / "cache" / "packages" / ("pack-" + std::to_string(::getpid()) + ".tmp");
  fs::create_directories(tmp.parent_path());
  // no header names who packed it: owner and group 0, without names. GNU tar and bsdtar (a Mac's) each have their own words
  std::vector<std::string> tar{"tar", "-czf", tmp.string()};
  if (ProcessRunner::run_sync({"tar", "--version"}, {}, {}, std::chrono::seconds(10)).stdout_text.find("bsdtar") != std::string::npos)
    // and none of a Mac's extended attributes, in headers or as ._ files: they can say where a file was downloaded from
    tar.insert(tar.end(), {"--uid", "0", "--gid", "0", "--uname", "", "--gname", "", "--no-mac-metadata", "--no-xattrs"});
  else
    tar.insert(tar.end(), {"--owner=0", "--group=0", "--numeric-owner"});
  // ._*: the same attributes as files, where a Mac wrote them on a drive that holds none
  tar.insert(tar.end(), {"--exclude=.git", "--exclude=*.pbpkg", "--exclude=._*"});
  // what a container is written in, or what a crash left of it (src/pbr/writer.cpp): .<name>.writing, .<name>.zipping and,
  // for one saved again, .<name>.rewriting-<id>. Each by its path: a tar's * matches a / too, so .*.writing would leave
  // out ./runs/mine.writing as well
  static const std::regex kHalfWritten(R"(\.[^/]+\.(writing|zipping|rewriting-[0-9a-f]{8}))");
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (!std::regex_match(it->path().filename().string(), kHalfWritten)) continue;
    std::string member;  // as tar reads a pattern
    for (const char ch : it->path().lexically_relative(dir).generic_string()) {
      if (std::string_view("*?[]\\").find(ch) != std::string_view::npos) member += '\\';
      member += ch;
    }
    tar.push_back("--exclude=./" + member);
    it.disable_recursion_pending();
  }
  tar.insert(tar.end(), {"-C", dir.string(), "."});
  const auto r = ProcessRunner::run_sync(tar, {}, {}, std::chrono::minutes(5));
  if (!r.ok()) {
    fs::remove(tmp, ec);
    throw say("paperboat.msg.pack-failed", {{"folder", dir.string()}, {"error", r.stderr_text}});
  }
  fs::rename(tmp, file, ec);
  if (ec) {  // another filesystem: copied, then the temporary one goes
    ec.clear();
    fs::copy_file(tmp, file, ec);
    fs::remove(tmp);
    if (ec) throw say("paperboat.msg.could-not-write", {{"path", file.string()}, {"error", ec.message()}});
  }
  if (a.json_out) return print_json({{"name", p.name}, {"version", p.version}, {"file", file.string()}}), 0;
  std::cout << "packed " << p.name << " " << p.version << " → " << file.string() << "\n";
  return 0;
}

// ── indexes (pb#256): where packages are found by name. The platform's list (indexes.toml beside apps.toml) and
// yours (<home>/indexes.toml), read together; a folder is read where it is, a git repository is cloned into
// <home>/cache/indexes/<name> and refreshed when it is an hour old (or by `index update`). Nothing here knows where
// paperboatlab's own index lives: it is an entry in the platform's list. ──

struct IndexSource {
  std::string name, source;
  bool platform = false;
  std::string key;  // the Ed25519 public key its SHA256SUMS.sig must be made with ("ssh-ed25519 AAAA…"); "" = unsigned
};

fs::path user_indexes_file() { return paths::home() / "indexes.toml"; }

std::vector<IndexSource> index_sources() {
  std::vector<IndexSource> out;
  const auto read = [&](const toml::table& t, bool platform) {
    for (const auto& e : entries(t, "index"))
      out.push_back({e["name"].value_or(std::string()), e["source"].value_or(std::string()), platform, e["key"].value_or(std::string())});
  };
  try {
    read(load_toml("indexes.toml"), true);
  } catch (const std::exception&) {  // a build without the platform's list: yours only
  }
  std::error_code ec;
  if (fs::exists(user_indexes_file(), ec)) {
    try {
      read(toml::parse_file(user_indexes_file().string()), false);
    } catch (const std::exception& e) {
      throw say("paperboat.msg.unreadable-fix", {{"file", user_indexes_file().string()}, {"error", e.what()}});
    }
  }
  return out;
}

void save_user_indexes(const std::vector<IndexSource>& all) {
  toml::array arr;
  for (const auto& s : all)
    if (!s.platform) {
      toml::table t{{"name", s.name}, {"source", s.source}};
      if (!s.key.empty()) t.insert("key", s.key);
      arr.push_back(t);
    }
  std::ostringstream out;
  out << "# Your Paperboat indexes (paperboat index add|remove). The platform's own are in its indexes.toml.\n\n"
      << (arr.empty() ? toml::table{} : toml::table{{"index", arr}}) << "\n";
  write_whole(user_indexes_file(), out.str());
  list_touched();
}

bool git_index(const std::string& source) {
  std::error_code ec;
  return !fs::exists(source, ec);
}

fs::path index_dir(const IndexSource& s) { return git_index(s.source) ? paths::home() / "cache" / "indexes" / s.name : fs::path(s.source); }

void test_hold(const std::string& step);

// This process's own reads of each index, counted: its fetch never waits on them, since flock is per open file and it
// would wait on itself (a forced refresh after load_indexes in one command).
std::map<std::string, int>& index_readers() {
  static std::map<std::string, int> held;
  return held;
}
// One read of an index: its lock held shared (pb#367).
struct IndexRead {
  FileLock lock;
  std::string name;
  IndexRead(const fs::path& file, std::string index) : lock(file, LOCK_SH), name(std::move(index)) { ++index_readers()[name]; }
  ~IndexRead() { --index_readers()[name]; }
  IndexRead(const IndexRead&) = delete;
  IndexRead& operator=(const IndexRead&) = delete;
};
// The lock alone within `wait` (polled), else not at all (fd < 0): a read holds it shared for as long as it uses the copy,
// an install's for minutes, and a refresh never waits that long.
struct TimedLock {
  int fd = -1;
  TimedLock(const fs::path& lock, std::chrono::milliseconds wait) {
    std::error_code ec;
    fs::create_directories(lock.parent_path(), ec);
    fd = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) throw say("paperboat.msg.cant-lock", {{"file", lock.string()}, {"error", std::strerror(errno)}});
    for (const auto until = std::chrono::steady_clock::now() + wait; ::flock(fd, LOCK_EX | LOCK_NB) != 0;) {
      if (std::chrono::steady_clock::now() >= until) {
        ::close(fd), fd = -1;
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
  ~TimedLock() {
    if (fd >= 0) ::close(fd);
  }
  TimedLock(const TimedLock&) = delete;
  TimedLock& operator=(const TimedLock&) = delete;
};
std::chrono::milliseconds index_lock_wait() {  // 10 s; the tests' PAPERBOAT_TEST_INDEX_WAIT_MS shortens it
  const char* v = std::getenv("PAPERBOAT_TEST_INDEX_WAIT_MS");
  return std::chrono::milliseconds(v && *v ? std::stoll(v) : 10'000);
}

// A git index cloned again when `force`, missing, or an hour old. When the fetch fails (offline), the copy there is
// used and said with its time, and the network isn't tried again for 10 minutes (review of pb#282); false then. How long
// it waits for a server that says nothing is network.hpp's (paperboat#981); with no copy at all, one that said nothing isn't
// waited for again for a minute, so that the reads of one page wait once. An update asked for always tries.
// One refresh of an index at a time, across processes (pb#365): the Launcher's Packages page reads twice at once, and
// two clones into one folder failed the second and could delete the first. Each clones into a folder of its own, and
// only a fetch that failed marks the index offline, never a lost race.
// Two locks, never unlinked (a waiter holding the old file's lock would race a new one):
// - <name>.fetch.lock: fetchers only, held exclusive while cloning into their own folder. Readers never touch it, so no
//   read waits on a clone (pb#369). A read whose copy is due while another command fetches uses the copy it has; one
//   with no copy at all (for as long as it would fetch itself), or an update asked for, waits for that fetch and then sees
//   whether it still needs one.
// - <name>.lock: the copy. Every read holds it shared from its check of the copy until it is done reading (`reading`,
//   held when this returns), so a read never sees the copy half swapped (pb#367). The swap takes it exclusive, for the
//   remove and the rename only: within 10 s, else the fetch keeps the copy there and says so. It never waits long for a
//   read (an install holds one for minutes), nor at all for one of this command's own (flock is per open file).
// What this command found of each index it refreshed, for `index list`: "offline" (git couldn't reach it, or it isn't tried again
// yet), "in use" (another command is reading or fetching it); the copy is used in both. An index not here was read as it is (#372).
std::map<std::string, std::string>& index_found() {
  static std::map<std::string, std::string> found;
  return found;
}

bool refresh_index(const IndexSource& s, bool force, std::shared_ptr<IndexRead>& reading) {
  reading.reset();
  index_found().erase(s.name);
  if (!git_index(s.source)) return true;
  const fs::path dir = index_dir(s), stamp = dir / ".paperboat-fetched", failed = dir / ".paperboat-failed", lock = dir.string() + ".lock",
                 fetch_lock = dir.string() + ".fetch.lock", silent = dir.string() + ".silent";  // no copy, and its host said nothing
  std::error_code ec;
  const auto age = [&](const fs::path& f) { return fs::file_time_type::clock::now() - fs::last_write_time(f, ec); };
  const auto text = [](const fs::path& f) {
    std::ifstream in(f);
    std::string t;
    std::getline(in, t);
    return t.empty() ? std::string("an earlier fetch") : t;
  };
  const auto current = [&] { return fs::exists(stamp, ec) && age(stamp) < std::chrono::hours(1); };
  static std::set<std::string> refreshed;  // once per command unless forced
  reading = std::make_shared<IndexRead>(lock, s.name);
  if (!force && (refreshed.contains(s.name) || current())) return true;
  const bool have = fs::exists(dir, ec);
  reading.reset();
  refreshed.insert(s.name);
  const auto keep = [&](const std::string& why) {
    if (!fs::exists(dir, ec)) throw say("paperboat.msg.index-busy", {{"index", s.name}, {"why", why}}, 2);
    std::cerr << "paperboat: index " << s.name << " is " << why << ": using the copy from " << text(stamp) << "\n";
    index_found()[s.name] = "in use";
    return false;
  };
  const bool fetched = index_readers()[s.name] > 0 ? keep("in use by this command") : [&] {
    std::optional<TimedLock> tried;
    std::optional<FileLock> waited;
    const network::Wait wait = force ? network::kAsked : have ? network::with_copy()
                                                              : network::without_copy();
    if (!force) {  // a copy to read meanwhile: never wait for another command's fetch
      tried.emplace(fetch_lock, have ? std::chrono::seconds(0) : wait.whole);
      if (tried->fd < 0) return keep("being fetched by another command");
    } else {
      waited.emplace(fetch_lock);
    }
    // with the fetch lock held no other fetch of this index is alive: a folder of one is what a killed command left (pb#374)
    std::vector<fs::path> left;
    for (const auto& e : fs::directory_iterator(dir.parent_path(), ec))
      if (e.path().filename().string().starts_with(dir.filename().string() + ".fetching-")) left.push_back(e.path());
    for (const auto& f : left) fs::remove_all(f, ec);
    if (!force && current()) return true;  // fetched by another command while this one waited
    if (!force && fs::exists(failed, ec) && age(failed) < std::chrono::minutes(10)) {
      std::cerr << "paperboat: index " << s.name << ": offline: using the cache from " << text(stamp) << " (not tried again until 10 minutes after "
                << text(failed) << ")\n";
      index_found()[s.name] = "offline";
      return false;
    }
    const auto unreachable = [&](const std::string& why) { return say("paperboat.msg.index-unreachable", {{"index", s.name}, {"error", why}}, 1); };
    if (!force && !have && fs::exists(silent, ec) && age(silent) < std::chrono::minutes(1))
      throw unreachable("could not fetch " + s.source + ": its host doesn't answer (not tried again until a minute after " + text(silent) + ")");
    const fs::path fresh = dir.string() + ".fetching-" + std::to_string(::getpid());
    try {
      fetch_git(s.source, "", fresh, "", "", wait);
    } catch (const network::Interrupted& i) {
      fs::remove_all(fresh, ec);
      if (have && i.unanswered) std::ofstream(failed) << now_utc() << "\n";  // stopped because nothing came: the next command doesn't wait for it either
      throw;
    } catch (const std::exception& e) {
      fs::remove_all(fresh, ec);  // no copy to fall back on: out of reach, said so (QA N14: index add said "not an index")
      const bool no_git = std::string(e.what()).ends_with(kGitMissing);  // not offline: git isn't here (QA of 0.7.0, P2)
      const std::string why = "could not fetch " + s.source + ": " + (no_git ? kGitMissing : paperboat::text::fetch_words(e.what()));
      if (no_git) git_found_missing() = true;
      if (!fs::exists(dir, ec)) {
        if (std::string(e.what()).find("no answer in") != std::string::npos) std::ofstream(silent) << now_utc() << "\n";
        throw unreachable(why);
      }
      std::ofstream(failed) << now_utc() << "\n";
      std::cerr << "paperboat: index " << s.name << ": " << (no_git ? "git is missing" : "offline") << ": using the cache from " << text(stamp) << " (" << why << ")\n";
      index_found()[s.name] = "offline";
      return false;
    }
    try {
      std::ofstream(fresh / ".paperboat-fetched") << now_utc() << "\n";
      test_hold("index-fetched");
      const TimedLock swapping(lock, index_lock_wait());
      if (swapping.fd < 0) {
        fs::remove_all(fresh, ec);
        return keep("in use by another command");
      }
      fs::remove_all(dir);
      fs::remove(silent, ec);
      test_hold("index-swap");
      fs::rename(fresh, dir);
      list_touched();
    } catch (...) {
      fs::remove_all(fresh, ec);
      throw;
    }
    return true;
  }();
  reading = std::make_shared<IndexRead>(lock, s.name);  // a fetch after this one only swaps once this read is done
  return fetched;
}

// A signed index (pb#256): SHA256SUMS lists index.toml and every entry of packages/ and packages-2/ with its SHA-256,
// and SHA256SUMS.sig is `ssh-keygen -Y sign -n paperboat-index` over it. Checked against the key recorded for the index
// (never one the index itself brings, except to trust it on first add). A signature that doesn't verify refuses the whole
// index; an entry not listed, or not matching, is skipped and said, as is a listed file that isn't there.
// An Ed25519 public key, wherever it comes from (--key, [signing] key, indexes.toml): exactly one key, `.pub` text with
// its comment allowed (printable, one line) and dropped, so a hand-edited indexes.toml can't slip a second line into
// allowed_signers. Recorded and used bare (bare_key). scripts/check_index.py reads it the same way.
const std::regex kSshEd25519(R"(ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI[A-Za-z0-9+/]{43}( [ -~]*)?)");
std::string bare_key(const std::string& k) { return k.substr(0, k.find(' ', 12)); }

// The highest serial each signed index has shown here (<home>/index-serials.toml): an older signed snapshot, replayed
// (a package's version taken back, a removed one returning), is refused. `index remove` forgets it.
fs::path serials_file() { return paths::home() / "index-serials.toml"; }
std::int64_t seen_serial(const std::string& index) {
  std::error_code ec;
  if (!fs::is_regular_file(serials_file(), ec)) return 0;  // a folder there: read as empty on btrfs, an error on ext4
  return toml::parse_file(serials_file().string())[index].value_or(std::int64_t{0});
}
// Written by every read that sees a newer serial, so under its own lock, from a temp file of this process's own (pb#367:
// two reads at once renamed one shared temp file away from each other). A serial only goes up.
void set_serial(const std::string& index, std::optional<std::int64_t> serial) {
  const FileLock writing(serials_file().string() + ".lock");
  std::error_code ec;
  toml::table t = fs::is_regular_file(serials_file(), ec) ? toml::parse_file(serials_file().string()) : toml::table{};
  if (serial) t.insert_or_assign(index, std::max(*serial, t[index].value_or(std::int64_t{0})));
  else t.erase(index);
  std::ostringstream out;
  out << "# The highest serial each signed index has shown here: an older one is refused (pb#256)\n"
      << t << "\n";
  write_whole(serials_file(), out.str(), {std::nullopt, [] { test_hold("serial-written"); }});
}

std::map<std::string, std::string> verified_sums(const IndexSource& s, const fs::path& dir) {
  if (!std::regex_match(s.key, kSshEd25519)) throw say("paperboat.msg.index-bad-key", {{"index", s.name}}, 2);
  std::error_code ec;
  for (const char* f : {"SHA256SUMS", "SHA256SUMS.sig"})
    if (!fs::is_regular_file(dir / f, ec) || fs::is_symlink(dir / f, ec))
      throw say("paperboat.msg.index-unsigned", {{"index", s.name}, {"file", f}}, 2);
  // without it nothing can be checked, which says nothing about the index (pb#1118). macOS has it
  if (which("ssh-keygen").empty()) {
    const std::string install = !which("dnf").empty()       ? "sudo dnf install openssh"
                                : !which("apt-get").empty() ? "sudo apt install openssh-client"
                                                            : "install OpenSSH";
    throw say("paperboat.msg.index-no-ssh-keygen", {{"index", s.name}, {"install", install}}, 2);
  }
  const fs::path allowed = paths::home() / "cache" / ("allowed-signers-" + std::to_string(::getpid()));
  fs::create_directories(allowed.parent_path());
  std::ofstream(allowed) << "paperboat-index namespaces=\"paperboat-index\" " << bare_key(s.key) << "\n";
  const auto r = ProcessRunner::run_sync({"sh", "-c", "exec ssh-keygen -Y verify -f \"$1\" -I paperboat-index -n paperboat-index -s \"$2\" < \"$3\"",
                                          "sh", allowed.string(), (dir / "SHA256SUMS.sig").string(), (dir / "SHA256SUMS").string()},
                                         {}, {}, std::chrono::seconds(30));
  fs::remove(allowed, ec);
  if (!r.ok()) throw say("paperboat.msg.index-signature", {{"index", s.name}}, 2);
  std::map<std::string, std::string> sums;
  std::ifstream in(dir / "SHA256SUMS");
  for (std::string line; std::getline(in, line);)
    if (line.size() > 66 && line.substr(64, 2) == "  ") sums[line.substr(66)] = line.substr(0, 64);
  if (sums["index.toml"] != update::sha256_file(dir / "index.toml"))
    throw say("paperboat.msg.index-mismatch", {{"index", s.name}}, 2);
  return sums;
}

// An index read for use: a signed one checked first, its entries that don't match its signature dropped.
Index checked_index(const IndexSource& s, const std::string& only) {
  const fs::path dir = index_dir(s);
  if (s.key.empty()) {
    Index i = load_index(dir, only);
    if (only.empty()) paperboat::read_left(i);
    return i;
  }
  const auto sums = verified_sums(s, dir);
  Index i = load_index(dir, only, {}, true);
  if (i.serial <= 0) throw say("paperboat.msg.index-no-serial", {{"index", s.name}}, 2);
  if (const auto seen = seen_serial(s.name); i.serial < seen)
    throw say("paperboat.msg.index-replayed", {{"index", s.name}, {"serial", std::to_string(i.serial)}, {"seen", std::to_string(seen)}}, 2);
  else if (i.serial > seen) try {
      set_serial(s.name, i.serial);
    } catch (const std::exception& e) {  // the index read is checked already: only its record is lost, never the read (pb#367)
      i.warnings.push_back("couldn't record serial " + std::to_string(i.serial) + ": " + e.what());
    }
  const auto refused = [&](const fs::path& file) {  // an entry's file, not as it was signed: said
    const std::string rel = file.lexically_relative(dir).generic_string();  // packages/<name>/<version>.toml, or …/<version>/paperboat-package.toml
    const auto it = sums.find(rel);
    if (it == sums.end()) i.warnings.push_back(rel + " isn't signed: skipped");
    else if (it->second != update::sha256_file(file)) i.warnings.push_back(rel + " doesn't match its signature: skipped");
    else return false;
    return true;
  };
  std::erase_if(i.entries, [&](const IndexEntry& e) { return refused(e.file); });
  std::erase_if(i.newer, [&](const NewerEntry& e) { return refused(e.file); });  // passed over, but never unchecked
  for (auto& e : i.entries)  // an app's app.toml beside its entry (P9): signed as the entry is, else not read
    if (!e.app_toml.empty()) {
      const std::string rel = e.app_toml.lexically_relative(dir).generic_string();
      const auto it = sums.find(rel);
      if (it == sums.end()) i.warnings.push_back(rel + " isn't signed: its app isn't read from the index"), e.app_toml.clear();
      else if (it->second != update::sha256_file(e.app_toml)) i.warnings.push_back(rel + " doesn't match its signature: its app isn't read from the index"), e.app_toml.clear();
    }
  std::error_code ec;
  // signed only since sign_index.py lists it: an index signed before says nothing about who left
  if (const auto it = sums.find(paperboat::kIndexLeft); only.empty() && it != sums.end() && fs::is_regular_file(fs::symlink_status(dir / paperboat::kIndexLeft, ec))) {
    if (it->second == update::sha256_file(dir / paperboat::kIndexLeft)) paperboat::read_left(i);
    else i.warnings.push_back(std::string(paperboat::kIndexLeft) + " doesn't match its signature: skipped");
  }
  for (const auto& [rel, sum] : sums)  // taken away since it was signed
    if ((only.empty() || rel.find("/" + only + "/") != std::string::npos) && !fs::exists(fs::symlink_status(dir / rel, ec)))
      i.warnings.push_back(rel + " is signed but isn't there");
  return i;
}

// checked_index, with what it found wrong said here, so that no command that reads an index drops it (pb#374).
Index read_index(const IndexSource& s, const std::string& only = "", bool say_warnings = true) {
  Index i = checked_index(s, only);
  if (say_warnings)
    for (const auto& w : i.warnings) std::cerr << "paperboat: index " << s.name << ": " << w << "\n";
  return i;
}

struct LoadedIndex {
  IndexSource source;
  Index index;
  std::shared_ptr<IndexRead> reading;  // its copy held shared while it is used: an install copies its entry from it (pb#367)
};

// Every index, read and checked; one that can't be is skipped and said, so one broken index never hides the others.
// Without `fetch`, only the copies already here: a git index never fetched is skipped, unsaid, and none is refreshed.
std::vector<LoadedIndex> load_indexes(bool fetch = true, bool say_warnings = true) {
  std::vector<LoadedIndex> out;
  for (const auto& s : index_sources()) {
    try {
      std::shared_ptr<IndexRead> reading;
      if (fetch) refresh_index(s, false, reading);
      else if (git_index(s.source)) {
        std::error_code ec;
        if (!fs::exists(index_dir(s), ec)) continue;
        reading = std::make_shared<IndexRead>(index_dir(s).string() + ".lock", s.name);
      }
      test_hold("index-refreshed");
      Index i = read_index(s, "", say_warnings);
      out.push_back({s, std::move(i), reading});
    } catch (const std::exception& e) {
      // once for each index in a command, on one line without git's repeated url: a failed fetch's answer is 250 characters (QA of 0.6.0, N14a)
      static std::set<std::string> said;
      const std::string why = paperboat::text::one_line(e.what());
      if (said.insert(s.name).second) std::cerr << "paperboat: skipping index " << s.name << ": " << why << "\n";
    }
  }
  if (std::getenv("PAPERBOAT_TEST_REFRESH_AFTER_LOAD"))  // the tests' forced refresh while this command still reads them
    for (const auto& li : out) {
      std::shared_ptr<IndexRead> again;
      refresh_index(li.source, true, again);
    }
  return out;
}

// The packages of an index with an entry of a later format than this paperboat reads, which it passed over: what
// `index list` and `package doctor` say, so that it is not lost without a trace (nothing else says it).
std::set<std::string> packages_passed_over(const Index& i) {
  std::set<std::string> names;
  for (const auto& e : i.newer) names.insert(e.package);
  return names;
}
std::string need_newer(std::size_t n) {
  return n == 1 ? std::string("1 package needs a newer Paperboat") : std::to_string(n) + " packages need a newer Paperboat";
}

// "index <name>: 2 packages need a newer Paperboat", for each index that has some (package doctor's notes)
std::vector<std::string> indexes_needing_newer() {
  std::vector<std::string> out;
  for (const auto& li : load_indexes(false, false))
    if (const std::size_t n = packages_passed_over(li.index).size(); n > 0) out.push_back("index " + li.source.name + ": " + need_newer(n));
  return out;
}

std::optional<Departure> departure(const Index& i, const std::string& name, const State& s) {
  const auto it = i.left.find(name);
  if (it == i.left.end()) return std::nullopt;
  const auto& [date, instead] = it->second;
  const bool have = std::ranges::any_of(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == instead; });
  return Departure{said::words(have ? "paperboat.msg.package-left-replaced" : "paperboat.msg.package-left", {{"package", name}, {"date", date}, {"instead", instead}}),
                   "paperboat package " + (have ? "remove " + name : "install " + instead)};
}

// Each installed package that has left the index it came from, by name. Read from the copies here, and only where a
// copy's left.toml names one, so that the everyday `package status` reads no index.
std::map<std::string, Departure> departures(const State& s) {
  std::map<std::string, std::string> named;  // package → its index, for those a left.toml here names
  const auto sources = index_sources();
  for (const auto& r : s.packages) {
    const std::string name = r["name"].value_or(std::string()), source = r["source"].value_or(std::string());
    if (!source.starts_with("index:")) continue;
    const std::string idx = source.substr(6, source.find(' ') - 6);
    for (const auto& x : sources) {
      std::error_code ec;
      if (x.name != idx || !fs::is_regular_file(index_dir(x) / paperboat::kIndexLeft, ec)) continue;
      try {
        if (toml::parse_file((index_dir(x) / paperboat::kIndexLeft).string()).contains(name)) named[name] = idx;
      } catch (const toml::parse_error&) {  // said by the commands that read the index
      }
    }
  }
  std::map<std::string, Departure> out;
  if (named.empty()) return out;
  for (const auto& li : load_indexes(false, false))
    for (const auto& [name, idx] : named)
      if (li.source.name == idx)
        if (auto d = departure(li.index, name, s)) out.emplace(name, std::move(*d));
  return out;
}

struct IndexAppsRead {
  bool done = false, fetched = false, none_read = false;
  std::vector<IndexApp> apps;
};
IndexAppsRead& index_apps_read() {
  static IndexAppsRead r;
  return r;
}
bool no_index_read() { return index_apps_read().none_read; }
bool& git_found_missing() {
  static bool missing = false;
  return missing;
}
bool index_signed(const std::string& index) {
  try {
    for (const auto& s : index_sources())
      if (s.name == index) return !s.key.empty();
  } catch (const std::exception&) {
  }
  return false;
}
const LoadedIndex* owner_of(const std::vector<LoadedIndex>& indexes, const std::string& name, const std::string& chosen);
const std::vector<IndexApp>& index_apps(bool fetch) {
  IndexAppsRead& r = index_apps_read();
  if (r.done && (r.fetched || !fetch)) return r.apps;
  r = {};
  r.done = true, r.fetched = fetch;
  std::vector<LoadedIndex> indexes;
  try {
    r.none_read = !index_sources().empty();
    indexes = load_indexes(fetch);
  } catch (const Failure& e) {  // your indexes.toml unreadable: said, and no index's apps
    std::cerr << "paperboat: " << e.what() << "\n";
    return r.apps;
  }
  r.none_read = r.none_read && indexes.empty();
  std::set<std::string> names;
  for (const auto& li : indexes) {
    std::map<std::string, const IndexEntry*> newest;  // each package's newest version with an app and its app.toml
    for (const auto& e : li.index.entries) {
      if (owner_of(indexes, e.name(), "") != &li || e.app_toml.empty() || e.version().find('-') != std::string::npos) continue;
      if (std::ranges::none_of(e.manifest.addons, [](const Addon& x) { return x.kind == "app"; })) continue;
      if (const auto it = newest.find(e.name()); it == newest.end() || preferred(e.manifest, it->second->manifest, PAPERBOAT_VERSION)) newest[e.name()] = &e;
    }
    for (const auto& [package, e] : newest) {
      const std::string shown = "index " + li.source.name + ": " + e->app_toml.lexically_relative(li.index.root).generic_string();
      toml::table t;
      try {
        t = toml::parse_file(e->app_toml.string());
      } catch (const toml::parse_error& err) {
        std::cerr << "paperboat: " << shown << " doesn't read (" << err.description() << "): its app isn't listed\n";
        continue;
      }
      if (const auto problems = app_manifest_problems(t, {}, shown); !problems.empty()) {
        std::cerr << "paperboat: " << problems.front() << ": its app isn't listed\n";
        continue;
      }
      const std::string app = t["name"].value_or(std::string());
      const auto x = std::ranges::find_if(e->manifest.addons, [](const Addon& a) { return a.kind == "app"; });
      if (x->name != app) {
        std::cerr << "paperboat: " << shown << " is " << app << "'s, but the package's app is " << x->name << ": its app isn't listed\n";
        continue;
      }
      if (!names.insert(app).second) continue;  // the first index that has it, as for a package's name
      t = app_keys(t);
      t.insert_or_assign("_from", e->app_toml.string());
      std::optional<PackageManifest> held;  // past the version taken; when none fits, that one itself
      if (const PackageManifest* h = li.index.held(package, fits(PAPERBOAT_VERSION, e->manifest.paperboat) ? e->version() : "", PAPERBOAT_VERSION)) held = *h;
      r.apps.push_back({package, e->version(), li.source.name, !li.source.key.empty(), std::move(t), std::move(held)});
    }
  }
  return r.apps;
}

// The package an installed app is the add-on of (P9: installed from an index, a file or a folder), else "".
std::string app_package(const std::string& app) {
  for (const auto& r : load_state())
    if (r["kind"].value_or(std::string()) == "app" && r["name"].value_or(std::string()) == app) {
      const std::string owner = r["owner"].value_or(std::string("loose"));
      return owner == "loose" ? "" : owner;
    }
  return "";
}

// The installed version's source, kept in <home>/packages/src/<name>/<version>/ (without .git): what `package update`
// puts back when a newer version fails. Links that leave it were already refused.
fs::path kept_source(const std::string& name, const std::string& version) { return packages_root() / "src" / name / version; }

// A git add-on's checkout, kept beside its package's source: a restore installs it from here, never from the network
// (review of pb#278: offline, or after its tag moved). Keyed by its pinned commit too: a --from folder can change a pin
// without a new version, and a kept copy at another commit is never reused (review of pb#404).
fs::path kept_addon(const std::string& name, const std::string& version, const std::string& kind, const std::string& addon,
                    const std::string& commit) {
  return packages_root() / "src" / name / (version + "-addons") / (kind + "-" + flat_name(addon) + "-" + commit);
}

// A git add-on's folder (the repository, not its subdir) and the commit it is at: the copy kept beside its package's
// source, else fetched at its pinned commit into `stage` (the caller's, removed with it) and kept there.
std::pair<std::string, std::string> package_git_addon(const PackageManifest& p, const Addon& x, fs::path& stage) {
  const fs::path kept = kept_addon(p.name, p.version, x.kind, x.name, x.source.commit);
  std::error_code ec;
  if (fs::is_directory(kept, ec)) return {kept.string(), x.source.commit};  // kept by an earlier install of this version at this commit: no fetch
  stage = paths::home() / "cache" / "addons" / ("pkg-" + x.kind + "-" + flat_name(x.name));
  // an example is its folder alone, and its repository may hold a hundred of them
  const std::string pin = fetch_git(x.source.git, x.source.tag, stage, x.source.commit, example_kinds().contains(x.kind) ? x.source.subdir : "");
  fs::create_directories(kept.parent_path());
  fs::copy(stage, kept, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
  fs::remove_all(kept / ".git", ec);
  return {stage.string(), pin};
}

void keep_source(const fs::path& dir, const std::string& name, const std::string& version) {
  const fs::path dest = kept_source(name, version);
  std::error_code ec;
  if (fs::equivalent(dir, dest, ec)) return;  // installed from its own kept copy (an update put it back)
  fs::remove_all(dest, ec);
  fs::create_directories(dest.parent_path());
  fs::copy(dir, dest, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
  fs::remove_all(dest / ".git", ec);
  if (ec) std::cerr << "paperboat: couldn't keep a copy of " << name << " " << version << " (" << ec.message() << "): an update can't put it back\n";
}

json heal_updates(Args& a, bool fix);
int install_from_index(Args& a, const std::string& spec_text, std::vector<std::string>& chain, std::vector<LoadedIndex>& indexes);

std::string g_subject;  // the package a command is about, once it knows (package install --from: its manifest's name; pb#258)
std::pair<std::string, std::string> g_labelled;  // the package asked to go in and its label, for a refusal to call it by

// A git source's `subdir` (pb#260): that folder of the fetched repository is the add-on. It must be a folder, and stay
// inside the repository however its links point.
std::string in_subdir(const std::string& repo, const std::string& subdir, const std::string& where = "repository") {
  if (subdir.empty()) return repo;
  std::error_code rec, dec, iec;  // each call's own (review of #404)
  const fs::path root = fs::canonical(repo, rec);
  if (rec) throw say("paperboat.msg.repo-unreadable", {{"repo", repo}, {"error", rec.message()}});
  const fs::path dir = fs::weakly_canonical(fs::path(repo) / subdir, dec);
  const auto rel = dir.lexically_relative(root);
  if (dec || rel.empty() || *rel.begin() == ".." || !fs::is_directory(dir, iec) || iec)
    throw say("paperboat.msg.subdir-not-folder", {{"subdir", subdir}, {"where", where}}, 2);
  return dir.string();
}

// An archive source (P9, pb#261): `url` downloaded once into <home>/cache/sources/<sha256>, checked against `sha256`,
// unpacked as a .pbpkg is (no member outside it, no link out, no fifo, device or hard link, its size capped), and its
// one top folder kept there. The add-on is that folder, or its `subdir`: one download serves every add-on that names
// the archive (an app and its examples). https only; the tests' PAPERBOAT_TEST_HTTPS=<file:// folder> stands in for
// the web (https://host/path is <folder>/host/path), and the SHA-256 is checked all the same.
// sha256 → the folder that stands for that archive in this command only: an app installed from its release and adopted
// by its package, its examples from its own folder (adopt_release_apps). Never the cache, which holds only checked
// downloads.
std::map<std::string, fs::path> g_seeded_archives;

fs::path fetch_archive(const std::string& url, const std::string& sha256) {
  static const std::regex kSha("[0-9a-f]{64}");
  if (!std::regex_match(sha256, kSha)) throw say("paperboat.msg.archive-bad-sha", {{"url", url}}, 2);
  if (const auto it = g_seeded_archives.find(sha256); it != g_seeded_archives.end()) return it->second;
  const fs::path sources = paths::home() / "cache" / "sources", kept = sources / sha256;
  const auto top = [](const fs::path& dir, std::vector<std::string>* names = nullptr) -> fs::path {
    std::vector<fs::path> in;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) in.push_back(e.path());
    if (names) {
      for (const auto& x : in) names->push_back(x.filename().string());
      std::ranges::sort(*names);
    }
    if (in.size() != 1 || fs::is_symlink(in[0], ec) || !fs::is_directory(in[0], ec)) return {};
    return in[0];
  };
  // what a checked download kept is stamped <sha256>.ok once it is whole: only that is ever taken for the archive. A
  // folder under that name without it (a command killed halfway, or put there by anything else) goes, and the archive
  // is fetched and checked again (review of #468)
  const fs::path ok = sources / (sha256 + ".ok");
  std::error_code ec;
  if (fs::is_regular_file(ok, ec) && fs::is_directory(kept, ec))
    if (fs::path t = top(kept); !t.empty()) return t;  // fetched and checked before: never again
  fs::remove(ok, ec);
  fs::remove_all(kept, ec);
  fs::create_directories(sources);
  const std::string tmp = "." + sha256.substr(0, 16) + "-" + std::to_string(::getpid());
  Cleanup file, stage, headers;
  file.p = sources / (tmp + ".tar.gz"), stage.p = sources / (tmp + ".unpack"), headers.p = sources / (tmp + ".headers");
  std::vector<std::string> curl{"-fsSL", "-D", headers.p.string(), "-o", file.p.string()};
  std::string from = url;
  if (const char* t = std::getenv("PAPERBOAT_TEST_HTTPS"); t && *t && url.starts_with("https://")) from = std::string(t) + "/" + url.substr(8);
  else curl.insert(curl.end(), {"--proto", "=https", "--proto-redir", "=https"});
  curl.push_back(from);
  ProcessResult r;
  {
    const std::string path = url.substr(0, url.find_first_of("?#"));
    const HowFar far(path.substr(path.find_last_of('/') + 1), file.p, 0, headers.p);
    r = network::curl(curl, network::kInstall);
  }
  if (!r.ok())
    throw r.stderr_text.empty() ? say("paperboat.msg.download-failed", {{"file", url}}, 1)
                                : say("paperboat.msg.download-failed-why", {{"file", url}, {"error", r.stderr_text.substr(0, r.stderr_text.find_last_not_of('\n') + 1)}}, 1);
  if (update::sha256_file(file.p) != sha256) throw say("paperboat.msg.archive-sha-mismatch", {{"url", url}}, 2);
  unpack(file.p.string(), stage.p, url, "archive");
  if (std::vector<std::string> names; top(stage.p, &names).empty()) {
    std::string listed;
    for (std::size_t i = 0; i < names.size() && i < 4; ++i) listed += (i ? ", " : "") + names[i];
    throw say("paperboat.msg.archive-not-one-folder", {{"url", url}, {"top", names.empty() ? std::string("nothing") : listed}}, 2);
  }
  fs::rename(stage.p, kept, ec);  // another install may have got there first: kept if it is stamped (the same bytes)
  if (ec && !fs::is_regular_file(ok)) {
    fs::remove_all(kept, ec);
    fs::rename(stage.p, kept, ec);
  }
  if (!ec) stage.p.clear();
  const fs::path t = top(kept);
  if (t.empty()) throw say("paperboat.msg.archive-keep-failed", {{"url", url}, {"folder", kept.string()}}, 1);
  std::ofstream(ok) << url << "\n";
  return t;
}

// Apps installed from their GitHub releases (P9, pb#261): a marker in <home>/apps/<app>.toml and no record, as long as
// no index lists them. Once one does, each is recorded as a loose `app` add-on (a checkout stays one, yours), and one
// whose index package has its version is adopted by that package, as toolkits were in P2: the package installs by name
// at that version with the app already there (its plan adopts it), and its add-ons from the app's own archive (its
// examples) are taken from the app's folder, handed to that install in place of the archive (never put in the archive
// cache), so nothing is downloaded or reinstalled. `fix` false: only what it would do, as problems.
std::vector<AppAdoption> adopt_release_apps(Args& a, bool fix) {
  std::vector<AppAdoption> out;
  if (g_adopting) return out;
  g_adopting = true;
  struct Done {
    ~Done() { g_adopting = false; }
  } done;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(paths::home() / "cache" / "sources", ec))  // a stopped adoption's seed
    if (const std::string n = f.path().filename().string(); n.starts_with(".adopt-")) {
      const long pid = std::strtol(n.c_str() + 7, nullptr, 10);
      if (pid <= 0 || (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH)) fs::remove_all(f.path(), ec);
    }
  std::vector<std::string> apps;
  for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec))
    if (f.path().extension() == ".toml" && !f.path().filename().string().starts_with(".")) apps.push_back(f.path().stem().string());
  if (apps.empty()) return out;
  std::ranges::sort(apps);
  const auto kinds = declared_kinds();
  const auto h = std::ranges::find_if(kinds, [](const KindHandler& k) { return k.via == "app"; });
  if (h == kinds.end()) return out;
  const auto is_app = [&](const std::string& app) {
    return [&, app](const toml::table& r) {
      return r["kind"].value_or(std::string()) == h->kind && r["name"].value_or(std::string()) == app && r["project"].value_or(std::string()).empty();
    };
  };
  for (const auto& app : apps) {
    // one this command is putting in place is its package's by the end: its record isn't written yet
    if (std::ranges::any_of(g_app_swaps, [&](const AppSwap& s) { return s.app == app; })) continue;
    const json inst = installed(app);
    if (inst.is_null()) continue;
    const std::string version = inst["version"].get<std::string>(), from = inst["from"].get<std::string>();
    if (!from.empty()) continue;  // a checkout: yours, as it was
    const auto x = index_app(app);
    if (!x) continue;  // no index has it: it stays as it was installed
    auto rows = load_state();
    const auto row = std::ranges::find_if(rows, is_app(app));
    if (row != rows.end() && (*row)["owner"].value_or(std::string("loose")) != "loose") continue;  // a package's already
    if (row == rows.end() && fix) {  // recorded as it was installed, so its package can adopt it, or app update replace it
      toml::table t{{"kind", h->kind}, {"name", app}, {"owner", "loose"}, {"by", h->by}, {"source", "release " + version}, {"added", now_utc()}};
      if (!version.empty()) t.insert("version", version);
      rows.push_back(t);
      save_state(rows);
    }
    std::optional<IndexEntry> entry;
    for (const auto& li : load_indexes(false))
      if (li.source.name == x->index)
        for (const auto& e : li.index.entries)
          if (e.name() == x->package && e.version() == version) entry = e;
    if (!entry) {
      if (compare_versions(version, x->version) > 0) continue;  // newer than the index has: it stays, with nothing to do
      out.push_back({"app " + app + " " + version + " is in no index at that version (package " + x->package + " has " + x->version + ")",
                     false, "paperboat app update " + app + " installs its package in its place", true});
      continue;
    }
    if (!fix) {
      out.push_back({"app " + app + " " + version + " was installed from its GitHub release: package " + x->package + " (index " + x->index + ") has it", false,
                     "paperboat package doctor --fix adopts it into its package, with nothing downloaded"});
      continue;
    }
    // the add-ons of its own archive (its examples): from the app's folder, copied to a folder of this command's own
    // (<home>/cache/sources/.adopt-<pid>, a name the cache never takes) and handed to this install only, in place of
    // the archive. The cache itself holds only checked downloads (review of #468). A link out of it is refused.
    fs::path seeded;
    std::string seeded_sha;
    const auto own = std::ranges::find_if(entry->manifest.addons, [&](const Addon& y) { return y.kind == h->kind; });
    if (own != entry->manifest.addons.end() && own->source.type == "url" &&
        !fs::is_regular_file(paths::home() / "cache" / "sources" / (own->source.sha256 + ".ok"), ec)) {  // checked before: that one
      seeded = paths::home() / "cache" / "sources" / (".adopt-" + std::to_string(::getpid()));
      seeded_sha = own->source.sha256;
      fs::remove_all(seeded, ec);
      const fs::path top = seeded / (app + "-" + version);
      fs::create_directories(top, ec);
      for (const Addon& y : entry->manifest.addons)
        if (&y != &*own && y.source.type == "url" && y.source.sha256 == own->source.sha256 && !y.source.subdir.empty() &&
            fs::is_directory(app_dir(app) / y.source.subdir, ec)) {
          fs::create_directories((top / y.source.subdir).parent_path());
          fs::copy(app_dir(app) / y.source.subdir, top / y.source.subdir, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
        }
      try {
        refuse_links_out(top, "app");
      } catch (const Failure& f) {
        fs::remove_all(seeded, ec);
        out.push_back({"app " + app + " " + version + " couldn't be adopted into package " + x->package + ": " + f.what(), false, "paperboat app update " + app});
        continue;
      }
      g_seeded_archives[seeded_sha] = top;
    }
    const std::string subject = g_subject;
    Args sub = as_command(a, "package.install", {x->package + "@" + version});
    sub.opt["--index"] = x->index;
    try {
      StdoutToStderr quiet;
      package_install(sub);
      auto after = load_state();  // installed from its release, not yours: it goes with its package
      if (const auto r = std::ranges::find_if(after, is_app(app)); r != after.end() && r->contains("yours")) r->erase("yours"), save_state(after);
      out.push_back({"adopted app " + app + " " + version + " into package " + x->package + " (index " + x->index + "): nothing was downloaded", true, ""});
    } catch (const std::exception& e) {
      out.push_back({"app " + app + " " + version + " couldn't be adopted into package " + x->package + ": " + e.what(), false, "paperboat app update " + app});
    }
    if (!seeded.empty()) g_seeded_archives.erase(seeded_sha), fs::remove_all(seeded, ec);
    g_subject = subject;
  }
  return out;
}

// The package's manifest as it was installed (its kept source), and its app add-on `app`: none when there is no such one.
std::optional<std::pair<PackageManifest, Addon>> app_in_package(const std::string& app, const std::string& package) {
  const auto rec = package_record(package);
  if (!rec) return std::nullopt;
  const fs::path file = kept_source(package, (*rec)["version"].value_or(std::string())) / "paperboat-package.toml";
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return std::nullopt;
  const auto kinds = declared_kinds();
  try {
    PackageManifest m = package_from(file.string());
    for (const Addon& x : m.addons)
      if (x.name == app && std::ranges::any_of(kinds, [&](const KindHandler& k) { return k.via == "app" && k.kind == x.kind; })) {
        Addon found = x;
        return std::pair{std::move(m), std::move(found)};
      }
  } catch (const std::exception&) {
  }
  return std::nullopt;
}

// The version package `package` has its app `app` at, when the copy on disk is older: what is left where a loose app at
// another version was adopted (P9). "" else: your checkout, as recorded, or newer (a nightly's `app update`).
std::string app_behind_package(const std::string& app, const std::string& package) {
  const std::string have = app_copy_version(app);
  if (have.empty()) return "";
  const auto in = app_in_package(app, package);
  if (!in) return "";
  const std::string wants = addon_version(in->second, in->first);
  return compare_versions(have, wants) < 0 ? wants : "";
}

// Puts the package's app in the place of an older copy, all or nothing: what it installs from is fetched and checked
// first, then the copy is swapped, and the old one is put back if anything fails.
void repair_app(Args& a, const std::string& app, const std::string& package) {
  const auto in = app_in_package(app, package);
  if (!in) return;
  const auto& [m, x] = *in;
  refuse_running(app);
  const std::string version = addon_version(x, m);
  const fs::path from = x.source.type == "url"   ? fs::path(in_subdir(fetch_archive(x.source.url, x.source.sha256).string(), x.source.subdir, "archive"))
                        : x.source.type == "git" ? fs::path(in_subdir(kept_addon(package, m.version, x.kind, x.name, x.source.commit).string(), x.source.subdir))
                                                 : kept_source(package, m.version) / x.source.path;
  const std::size_t swaps = g_app_swaps.size();
  try {
    StdoutToStderr quiet;
    install_app_copy(a, app, from, version);
  } catch (...) {
    put_back_apps(a, swaps);
    throw;
  }
  drop_put_aside(swaps);
  auto rows = load_state();  // its record says what is on disk; the package put it there, so it goes with the package
  for (auto& r : rows)
    if (same_addon(r, x.kind, app)) {
      r.insert_or_assign("version", version);
      if (x.source.type == "url") r.insert_or_assign("source", x.source.url + (x.source.subdir.empty() ? "" : "#" + x.source.subdir));
      r.erase("yours");
    }
  save_state(rows);
}

// What doctor says of an app older than its package's record says (and, with `fix`, repairs).
std::vector<AppAdoption> apps_behind_their_package(Args& a, bool fix) {
  std::vector<AppAdoption> out;
  const auto kinds = declared_kinds();
  for (const auto& r : load_state()) {
    const std::string app = r["name"].value_or(std::string()), package = r["owner"].value_or(std::string("loose"));
    const bool is_app = std::ranges::any_of(kinds, [&](const KindHandler& k) { return k.via == "app" && k.kind == r["kind"].value_or(std::string()); });
    if (!is_app || package == "loose") continue;
    const std::string wants = app_behind_package(app, package);
    if (wants.empty()) continue;
    const std::string what = "app " + app + " is " + app_copy_version(app) + ", but its package " + package + " has it at " + wants;
    if (!fix) {
      out.push_back({what, false, "paperboat package doctor --fix puts " + wants + " in its place"});
      continue;
    }
    try {
      repair_app(a, app, package);
      out.push_back({"put app " + app + " " + wants + " in place of the older copy, as its package " + package + " has it", true, ""});
    } catch (const std::exception& e) {
      out.push_back({what + ", and it couldn't be replaced: " + e.what(), false, "paperboat app update " + app});
    }
  }
  return out;
}

// What keeps a package's update from putting an app back to an older version: the app of `next` whose copy here is newer
// than `next` has it, said in words; "" when there is none.
std::string app_newer_than(const PackageManifest& next) {
  const auto kinds = declared_kinds();
  for (const Addon& x : next.addons)
    if (std::ranges::any_of(kinds, [&](const KindHandler& k) { return k.via == "app" && k.kind == x.kind; }))
      if (const std::string have = app_copy_version(x.name), wants = addon_version(x, next); !have.empty() && compare_versions(have, wants) > 0)
        return "app " + x.name + " " + have + " is newer than the " + wants + " of " + next.name + " " + next.version + ": it stays";
  return "";
}

// What doctor says of the apps of index packages (P9): an installed app whose app.toml isn't its index's for its version.
std::vector<AppAdoption> apps_off_their_index() {
  std::vector<AppAdoption> out;
  std::vector<LoadedIndex> indexes;
  for (const auto& r : load_all().packages) {
    const std::string src = r["source"].value_or(std::string()), package = r["name"].value_or(std::string()), version = r["version"].value_or(std::string());
    if (!src.starts_with("index:")) continue;
    const std::string index = src.substr(6, src.find(' ') - 6);
    if (indexes.empty()) indexes = load_indexes(false);
    for (const auto& li : indexes)
      if (li.source.name == index)
        for (const auto& e : li.index.entries)
          if (e.name() == package && e.version() == version && !e.app_toml.empty())
            for (const Addon& x : e.manifest.addons)
              // a release from before app.toml has none (QA of 0.6.0, N4): nothing differs, and nothing could mend it.
              // One past its package's version (a beta or a nightly that `app update` took) has its own
              if (std::error_code aec; x.kind == "app" && !installed(x.name).is_null() && installed(x.name)["from"].get<std::string>().empty() &&
                                       fs::is_regular_file(app_dir(x.name) / "app.toml", aec) && app_behind_package(x.name, package).empty() &&
                                       compare_versions(app_copy_version(x.name), addon_version(x, e.manifest)) <= 0 &&
                                       !read_file(app_dir(x.name) / "app.toml").starts_with(kWrittenAppToml) &&
                                       read_file(app_dir(x.name) / "app.toml") != read_file(e.app_toml))
                out.push_back({"app " + x.name + "'s app.toml isn't the one index " + index + " has for " + package + " " + version, false,
                               "paperboat package remove " + package + ", then install it again"});
  }
  return out;
}

// Every package `p` needs is in `installed`, at a version that fits.
void require_dependencies(const PackageManifest& p, const std::vector<toml::table>& installed) {
  for (const auto& [dep, range] : p.dependencies) {
    const auto it = std::ranges::find_if(installed, [&](const toml::table& r) { return r["name"].value_or(std::string()) == dep; });
    const std::string have = it == installed.end() ? "" : (*it)["version"].value_or(std::string());
    if (it != installed.end() && fits(have, range)) continue;
    const std::string install = "paperboat package install " + dep, way = it == installed.end() ? install
                                                                          : past(have, range)   ? "paperboat package remove " + dep + ", then paperboat package install " + shell_word(dep + "@" + range)
                                                                                                : "paperboat package update " + dep;
    throw say("paperboat.msg.needs-package", {{"package", p.name}, {"dep", dep}, {"range", range}, {"have", it == installed.end() ? "" : " (" + have + " is installed)"}, {"way", way}}, 2);
  }
}

// The record of an add-on that waits: {kind, name, why, from, addon_version?, host?, failed?}, and where its package was.
toml::table waiting_row(const json& x, const std::string& source) {
  toml::table row{{"kind", x["kind"].get<std::string>()}, {"name", x["name"].get<std::string>()}, {"state", "pending"}, {"why", x["why"].get<std::string>()}, {"source", source}, {"from", from_table(x["from"])}, {"added", now_utc()}};
  if (const std::string v = x.value("addon_version", ""); !v.empty()) row.insert("addon_version", v);  // for when it installs (QA's N2)
  if (const std::string host = x.value("host", ""); !host.empty()) row.insert("host", host);  // it goes into no version outside it
  if (const std::string failed = x.value("failed", ""); !failed.empty()) row.insert("failed", failed), row.insert("tried", now_utc());
  return row;
}

// A package's add-on that is gone, waiting again: from the package's kept source, or the copy of its repository kept
// beside it, so nothing is fetched that is still here. Throws when that doesn't say where it came from.
void wait_again(const toml::table& part) {
  const std::string kind = part["kind"].value_or(std::string()), name = part["name"].value_or(std::string()), owner = part["owner"].value_or(std::string());
  const auto rec = package_record(owner);
  if (!rec) throw std::runtime_error("package " + owner + " isn't installed");
  const std::string version = (*rec)["version"].value_or(std::string());
  const fs::path kept = kept_source(owner, version);
  const PackageManifest m = package_from((kept / "paperboat-package.toml").string());
  const auto x = std::ranges::find_if(m.addons, [&](const Addon& one) { return one.kind == kind && one.name == name; });
  if (x == m.addons.end()) throw std::runtime_error("package " + owner + " " + version + " has none");
  json item = {{"kind", kind}, {"name", name}, {"why", "it was gone"}, {"from", addon_from(*x)}, {"addon_version", addon_version(*x, m)}, {"host", x->host}};
  fs::path source = kept;
  if (const fs::path repo = kept_addon(owner, version, kind, name, x->source.commit); x->source.type == "git" && fs::is_directory(repo))
    // the kept copy stands for the repository; the rest stays, as its ready plugin (simplicial#412) is where it was
    source = repo, item["from"]["type"] = "path", item["from"]["path"] = x->source.subdir.empty() ? "." : x->source.subdir;
  toml::table row = waiting_row(item, source.string());
  set_owners(row, owners_of(part));
  State s = load_all();
  for (auto& r : s.addons)
    if (same_addon(r, kind, name)) r = row;
  save_all(s);
}

// The newest version of `name` in `range` across the indexes, the first index in the list that has one: its name, its
// entry, and the entry copied as a package folder (a stage the caller removes) to install from.
struct FoundPackage {
  std::string index;
  PackageManifest manifest;
  fs::path entry;
  std::string have{};   // installed at this version, too old for `range`: the plan updates it
  std::string range{};  // what the package that needs it takes
  std::string leaves{};  // brought along: the package whose new version its old one doesn't take
};

// `package install --from`: what the package needs and you don't have, from the indexes, dependencies first. They are read
// (and fetched) only when something is missing, and stay read (`indexes`) for as long as their entries are used.
std::vector<FoundPackage> needed_first(Args& a, const PackageManifest& p, const State& s, std::vector<LoadedIndex>& indexes);
int install_with_needed(Args& a, const PackageManifest& p, std::vector<FoundPackage> needed, const std::string& again, Args own);
int dry_run_with_needed(json& plan, const std::vector<FoundPackage>& needed, const std::string& again, const std::string& own = "");
int install_for_hub(Args& a);

json update_rows(const std::vector<FoundPackage>& order);
std::string update_line(const json& u);
std::vector<std::string> breaks(const std::vector<FoundPackage>& order, const State& s, const std::string& own = "");
bool updatable(const toml::table& r, const std::string& range);
void say_updated(std::ostream& out, const std::vector<FoundPackage>& order, const std::string& but);

// When every part of `package` that somebody could use here waits: what they wait for, and the command that updates the
// app (or ""); {"", ""} while something of it works, or nothing of it waits. An example counts once its app is here.
// An app update that a part waits for: the app, its version here, the one the update takes it to, the oldest the part
// takes, and the Paperboat that this app version needs first ("" where this one will do).
struct AppStep {
  std::string app, from, to, needed, paperboat{};
};

std::optional<AppStep> app_step(const std::string& app, const std::string& host) {
  const json i = installed(app);
  if (i.is_null() || !i["from"].get<std::string>().empty()) return std::nullopt;
  const std::string from = i["version"].get<std::string>(), needed = paperboat::needed(from, host);
  if (needed.empty()) return std::nullopt;
  const auto next = index_app(app);
  if (!next) return std::nullopt;
  if (compare_versions(next->version, from) > 0 && fits(next->version, host)) return AppStep{app, from, next->version, needed};
  if (next->held && fits(next->held->version, host))
    return AppStep{app, from, next->held->version, needed, paperboat::needed(PAPERBOAT_VERSION, next->held->paperboat)};
  return std::nullopt;
}

// ", which needs Paperboat 9.0.0" for a part whose app must be updated, and to a version that needs a newer Paperboat:
// what `package status` adds to "waits for …", as the offer names that step. "" else.
std::string paperboat_first(const std::vector<KindHandler>& kinds, const std::string& kind, const std::string& host) {
  const KindHandler* h = taker_now(kinds, kind);
  if (!h || !h->by.starts_with("app ") || paperboat::needed(h->version, host).empty()) return "";
  const auto step = app_step(h->by.substr(4), host);
  return step && !step->paperboat.empty() ? ", which needs Paperboat " + step->paperboat : "";
}

// The kinds taken here, read when first asked for and once: a search asks about every package an index has.
struct KindsOnce {
  std::optional<std::vector<KindHandler>> read;
  const std::vector<KindHandler>& get() {
    if (!read) read = declared_kinds();
    return *read;
  }
};

// The first of `p`'s parts that an app update would let in.
std::optional<AppStep> app_step(const PackageManifest& p, KindsOnce& kinds) {
  for (const Addon& x : p.addons) {
    if (x.optional || x.host.empty() || x.kind == "example") continue;
    if (const KindHandler* h = taker_now(kinds.get(), x.kind); h && h->by.starts_with("app "))
      if (auto step = app_step(h->by.substr(4), x.host)) return step;
  }
  return std::nullopt;
}

// The step of an install: offered with it where `p` was asked for by version, or nothing of it works here without it.
std::optional<AppStep> offered_app_step(const PackageManifest& p, const std::string& range, const std::string& again, KindsOnce& kinds) {
  auto step = app_step(p, kinds);
  if (!step || !range.empty()) return step;
  const json plan = package_plan(p, again);
  for (const auto& x : plan["addons"]) {
    const std::string state = x.value("state", std::string());
    if (state != "install" && state != "adopt" && state != "share" && state != "replace") continue;
    if (x.value("kind", std::string()) != "example") return std::nullopt;
    for (const Addon& e : p.addons)
      if (e.kind == "example" && e.name == x.value("name", std::string()) && (e.app.empty() || !installed(e.app).is_null())) return std::nullopt;
  }
  return step;
}

std::string app_step_command(const AppStep& step) {
  const std::string update = "paperboat app update " + step.app;
  return step.paperboat.empty() ? update : "paperboat update --install first, then " + update;
}

// The step as a plan's row and the Launcher get it, with the line that says it.
json app_step_row(const AppStep& step) {
  const std::string label = app_label(step.app), needs = "needs " + label + " " + step.needed;
  const std::string words = step.paperboat.empty() ? needs + ": " + step.from + " → " + step.to + ", offered with the install"
                                                   : needs + ", which needs Paperboat " + step.paperboat + ": paperboat update --install first";
  return {{"app", step.app}, {"label", label}, {"from", step.from}, {"to", step.to}, {"needed", step.needed}, {"paperboat", step.paperboat}, {"words", words}};
}

std::pair<std::string, std::string> nothing_works(const std::string& package, bool name_paperboat) {
  const auto kinds = declared_kinds();
  const auto examples = example_kinds();
  std::vector<std::string> needs;
  std::string way;
  for (const auto& r : load_state()) {
    if (!owned_by(r, package)) continue;
    const std::string kind = r["kind"].value_or(std::string());
    if (r["state"].value_or(std::string()) != "pending") {
      if (!examples.contains(kind)) return {};
      std::string app;
      try {
        app = toml::parse_file((paths::home() / "examples" / r["name"].value_or(std::string()) / "example.toml").string())["app"].value_or(std::string());
      } catch (const std::exception&) {  // not there: doctor says so
      }
      if (app.empty() || !installed(app).is_null()) return {};
      continue;
    }
    static const std::string kWaits = "waits for ";
    const std::string why = r["why"].value_or(std::string());
    if (!why.starts_with(kWaits)) return {};  // one that failed to install: said as that
    const std::string host = r["host"].value_or(std::string());
    const std::string need = why.substr(kWaits.size()) + (name_paperboat ? paperboat_first(kinds, kind, host) : std::string());
    if (std::ranges::find(needs, need) == needs.end()) needs.push_back(need);
    if (const KindHandler* h = taker_now(kinds, kind); way.empty() && h && h->by.starts_with("app ") && !paperboat::needed(h->version, host).empty()) {
      const std::string app = h->by.substr(4);
      const auto step = app_step(app, host);
      way = " · " + (step ? app_step_command(*step) : "paperboat app update " + app);
    }
  }
  std::string all;
  for (const auto& need : needs) all += (all.empty() ? "" : " or ") + need;
  return {all, way};
}

// Said by the install or update that leaves nothing of a package working here, so nobody finds nothing unawares.
void say_if_nothing_works(std::ostream& out, const std::string& package) {
  if (const auto [needs, way] = nothing_works(package); !needs.empty())
    out << said::words("paperboat.msg.nothing-works-yet", {{"package", package}, {"needs", needs}, {"way", way}}) << "\n";
}

// The installed packages, with those that would go in, and each update in its place.
std::vector<toml::table> beside(std::vector<toml::table> installed, const std::vector<FoundPackage>& needed) {
  for (const auto& f : needed) {
    std::erase_if(installed, [&](const toml::table& r) { return name_of_package(r) == f.manifest.name; });
    installed.push_back(toml::table{{"name", f.manifest.name}, {"version", f.manifest.version}});
  }
  return installed;
}

int package_install(Args& a) {
  if (a.has("--hub") && a.has("--from")) refuse_linked_hub(a.get("--hub"));  // by name, a linked hub.toml is said once the package is in
  if (!a.has("--dry-run")) heal_updates(a, true);
  if (!a.has("--dry-run"))  // apps installed from their releases, on the first package command (P9)
    for (const auto& d : adopt_release_apps(a, true))
      if (d.done) std::cerr << "paperboat: " << d.what << "\n";
  if (!a.has("--from") && !a.arg(0).empty()) {  // by name, from the indexes
    if (a.has("--hub")) return install_for_hub(a);
    std::vector<std::string> chain;
    auto indexes = load_indexes();
    return install_from_index(a, a.arg(0), chain, indexes);
  }
  if (!a.has("--from")) throw say("paperboat.msg.which-package-install", {}, 2);
  const std::string from = a.get("--from");
  std::error_code ec;
  fs::path dir;
  std::string source = from, commit;
  Cleanup package_stage;
  if (a.has("fetched")) {  // here already: `package update`'s clone of it, made before it took the old version out; or what a
    // file or a repository held, once the packages it needs are in (install_with_needed)
    dir = package_stage.p = a.get("fetched");
    commit = a.get("fetched-commit");
    refuse_links_out(dir, "repository");
  } else if (fs::is_regular_file(from, ec) && from.ends_with(".pbpkg")) {  // a packed package: unpacked, checked, then as a folder
    source = fs::absolute(from).string();
    dir = package_stage.p = paths::home() / "cache" / "packages" / ("unpack-" + std::to_string(::getpid()));
    unpack(source, dir);
  } else if (fs::exists(from, ec)) {
    dir = fs::absolute(from).lexically_normal();
    if (!dir.has_filename() && dir != dir.root_path()) dir = dir.parent_path();  // `--from .`: never recorded as <folder>/.
    source = dir.string();
  } else {
    const auto [url, tag] = git_tag(from);
    if (!valid_git_url(url) && !(url.starts_with("file:///") && url.find_first_of(" \t\n") == std::string::npos))
      throw say("paperboat.msg.no-package-at", {{"source", from}}, 2);
    const fs::path stage = paths::home() / "cache" / "packages" / ("fetch-" + std::to_string(::getpid()));
    package_stage.p = stage;  // armed first: a failed clone leaves nothing
    commit = fetch_git(url, tag, stage);
    refuse_links_out(stage, "repository");
    dir = stage;
  }
  const PackageManifest p = package_from(dir.string());
  if (g_subject.empty()) g_subject = p.name;
  if (!a.has("again")) g_labelled = {p.name, p.label};
  // recorded "from hub X" (paperboat#259): a folder in that hub's packages/. The hub a command only runs in
  // (PAPERBOAT_ACTIVE_HUB, as the Launcher's do) says nothing about where the package came from, and one that can't be
  // read stops no install
  std::optional<HubInfo> hub;
  try {
    hub = active_hub(a);
  } catch (const Failure&) {
    if (a.has("--hub")) throw;
  }
  if (hub) {
    const auto rel = fs::weakly_canonical(dir).lexically_relative(hub->root / "packages");
    if (rel.empty() || rel.begin()->string() == ".." || rel.begin()->string() == ".") {
      if (a.has("--hub")) throw say("paperboat.msg.not-hub-package", {{"folder", from}, {"hub", hub->name}, {"packages", (hub->root / "packages").string()}}, 2);
      hub.reset();
    } else if (a.has("--hub")) {
      for (const auto& r : load_all().packages)
        if (r["name"].value_or(std::string()) == p.name && folder_key(r["source"].value_or(std::string())) != folder_key(dir.string()))
          throw say("paperboat.msg.installed-elsewhere", {{"package", p.name}, {"source", r["source"].value_or(std::string())}, {"hub", hub->name}}, 2);
    }
  }
  // from the indexes (install_from_index) it says its own words; else this folder, file or repository
  const std::string again = a.has("again") ? a.get("again") : "paperboat package install --from " + shell_word(from) + (a.has("--hub") ? " --hub " + shell_word(a.get("--hub")) : "");
  json plan = package_plan(p, again, a.has("--replace"));
  // what it needs and you don't have is fetched too, first. Never for a hub's own package: opening a hub installs none of an
  // index's. And not for one an index has (`again`): install_from_index has planned what that needs
  const bool with_needed = !a.has("again") && !a.has("--hub");
  std::vector<LoadedIndex> indexes;
  if (a.has("--dry-run")) {
    std::vector<FoundPackage> needed;
    try {
      const State here = load_all();
      if (with_needed) needed = needed_first(a, p, here, indexes);
      if (!a.has("again")) require_dependencies(p, beside(here.packages, needed));
    } catch (const Failure& e) {
      plan["problems"].push_back(e.what()), plan["ok"] = false;
    }
    if (a.has("updates")) plan["updates"] = json::parse(a.get("updates"));  // install_in_order's, of the whole plan
    if (a.has("app_updates")) plan["app_updates"] = json::parse(a.get("app_updates"));  // install_from_index's
    if (a.has("ends")) plan["ends"] = json::parse(a.get("ends"));
    if (a.has("blocked"))
      for (const auto& b : json::parse(a.get("blocked"))) plan["problems"].push_back(b), plan["ok"] = false;
    const int plan_code = dry_run_with_needed(plan, needed, again);
    if (a.json_out) return print_json(plan), plan_code;
    std::cout << p.name << " " << p.version << ": the plan (a dry run: nothing is installed)\n";
    // columns as wide as the longest kind and name (at least 16), two spaces apart (QA of P8, B10)
    std::size_t kind_w = 16, name_w = 16;
    for (const auto& x : plan["addons"])
      kind_w = std::max(kind_w, x["kind"].get<std::string>().size()), name_w = std::max(name_w, x["name"].get<std::string>().size());
    for (const auto& x : plan["addons"])
      std::cout << "  " << std::left << std::setw(int(kind_w + 2)) << x["kind"].get<std::string>() << std::setw(int(name_w + 2)) << x["name"].get<std::string>()
                << std::setw(14) << x["state"].get<std::string>() << x["why"].get<std::string>() << "\n";
    const json updates = plan.value("updates", json::array());
    for (const auto& u : updates) std::cout << update_line(u) << "\n";
    for (const auto& s : plan.value("app_updates", json::array())) std::cout << s["words"].get<std::string>() << "\n";
    for (const auto& d : plan["dependencies"])
      if (std::ranges::none_of(updates, [&](const json& u) { return u["name"] == d["name"]; }))
        std::cout << "needs package " << d["name"].get<std::string>() << " " << d["range"].get<std::string>()
                  << (d.contains("plan") ? ": " + d["plan"]["package"]["version"].get<std::string>() + " goes in first" : "") << "\n";
    for (const auto& pr : plan["problems"]) std::cerr << "problem: " << pr.get<std::string>() << "\n";
    return plan_code;
  }
  const State before = load_all();
  for (const auto& r : before.packages)
    if (r["name"].value_or(std::string()) == p.name) {
      refuse_if_waits(a, before, p.name);
      throw say("paperboat.msg.package-installed-remove", {{"package", p.name}, {"version", r["version"].value_or(std::string())}}, 2);
    }
  if (with_needed)
    if (auto needed = needed_first(a, p, before, indexes); !needed.empty()) {
      Args own = a;
      if (!package_stage.p.empty()) own.opt["--from"] = source, own.opt["fetched"] = dir.string(), own.opt["fetched-commit"] = commit;
      return install_with_needed(a, p, std::move(needed), again, std::move(own));
    }
  if (!plan["ok"].get<bool>()) {
    std::string why;
    for (const auto& pr : plan["problems"]) why += "\n  " + pr.get<std::string>();
    throw say("paperboat.msg.package-cant-install", {{"package", p.name}, {"version", p.version}, {"why", why}});
  }
  require_dependencies(p, before.packages);

  // what goes in for every folder, checked together on a scratch copy per runtime before anything is applied (§7)
  std::map<std::string, std::vector<PackageAdd>> for_everyone;
  {
    const auto kinds = declared_kinds();
    for (std::size_t i = 0; i < p.addons.size(); ++i) {
      const Addon& x = p.addons[i];
      // a folder (a path, an archive's, a repository's subdir) isn't one a runtime adds by name or URL: it has no check
      const std::string st = plan["addons"][i]["state"];
      if ((st != "install" && st != "replace") || (x.source.type != "registry" && (x.source.type != "git" || !x.source.subdir.empty()))) continue;
      for (const auto& k : kinds)
        if (k.kind == x.kind && !k.runtime.empty() && k.scope == "user")
          for_everyone[k.runtime].push_back(x.source.type == "git" ? PackageAdd{x.source.git, x.source.commit, true} : PackageAdd{x.name, x.source.version, false});
    }
    StdoutToStderr quiet;
    try {
      for (const auto& [runtime, adds] : for_everyone) check_for_every_folder(a, with_packages(runtime), adds);
    } catch (const std::exception&) {
      if (!g_failures_wait) throw;
      for_everyone.clear();  // each is checked as it goes in, and the one that fails waits
    }
  }

  struct Done {
    std::string kind, name, source, commit;
  };
  std::vector<Done> installed, adopted, shared;
  std::vector<Done> replaced;  // yours, at the version you had (`source`): put back if the install fails
  std::vector<toml::table> replaced_apps;  // your app's record, when its copy gives way: put back as it was if the install fails
  std::vector<toml::table> taken;  // your record of one the package builds its own over (g_take_over): yours is built again if the install fails
  json pending = json::array(), skipped = json::array();
  // what installing a part later needs: the add-on's own source, the version it has in its package, and what it works with
  const auto to_wait = [&](const Addon& x, const json& why) {
    json item = {{"kind", x.kind}, {"name", x.name}, {"state", "pending"}, {"why", why}, {"from", addon_from(x)}, {"addon_version", addon_version(x, p)}};
    if (!x.host.empty()) item["host"] = x.host;
    return item;
  };
  // yours again, built from where you added it (`r`, your record): the app's install may have taken it out
  const auto build_yours = [&](const toml::table& r) {
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string());
    Args sub = a;
    sub.pos = {kind, r["source"].value_or(std::string())};
    sub.opt = {{"--name", name}};
    sub.json_out = false;
    std::string why;
    try {
      if (const int code = addon_add(sub); code != 0) why = "exit " + std::to_string(code);
    } catch (const std::exception& x) {
      why = x.what();
    }
    auto rows = load_state();  // else no record: the version put back installs its own
    std::erase_if(rows, [&](const toml::table& t) { return same_addon(t, kind, name); });
    if (why.empty()) rows.push_back(r);
    save_state(rows);
    return why;
  };
  // an app whose copy gives way to the package's: never while it runs, as `app update` refuses it, and before any download
  for (std::size_t i = 0; i < p.addons.size(); ++i)
    if (const Addon& x = p.addons[i]; plan["addons"][i]["state"] == "replace" && x.source.type != "registry")
      refuse_running(x.name);
  const std::size_t swaps = g_app_swaps.size();
  Installing under_way(p.name, p.version);
  test_die("install-noted");
  {
    StdoutToStderr quiet;
    try {
      for (std::size_t i = 0; i < p.addons.size(); ++i) {
        const Addon& x = p.addons[i];
        const json& step = plan["addons"][i];
        const std::string state = step["state"].get<std::string>();
        const bool runtime_kind = !step["handler"].is_null() && step["handler"]["by"].get<std::string>().starts_with("runtime ");
        if (state == "adopt" || state == "share") {
          (state == "adopt" ? adopted : shared).push_back({x.kind, x.name, "", ""});
          continue;
        }
        if (state != "install" && state != "replace") {
          if (state == "pending") pending.push_back(to_wait(x, step["why"]));
          else skipped.push_back({{"kind", x.kind}, {"name", x.name}, {"state", state}, {"why", step["why"]}});
          continue;
        }
        try {
          std::string src, recorded = source, pin;
          Cleanup addon_stage;
          if (x.source.type == "path") {
            src = (dir / x.source.path).string(), recorded = (fs::path(source) / x.source.path).string();
            if (!commit.empty()) recorded = source + "#" + x.source.path;  // in a repository: the repository and the path in it
          } else if (x.source.type == "git" && runtime_kind && x.source.subdir.empty()) {  // the runtime fetches it, at the pinned commit (pb#260)
            src = x.source.git, pin = x.source.commit;
            recorded = x.source.git + (x.source.tag.empty() ? "" : "@" + x.source.tag);
          } else if (x.source.type == "git") {
            std::tie(src, pin) = package_git_addon(p, x, addon_stage.p);
            src = in_subdir(src, x.source.subdir);
            recorded = x.source.git + (x.source.tag.empty() ? "" : "@" + x.source.tag) + (x.source.subdir.empty() ? "" : "#" + x.source.subdir);
          } else if (x.source.type == "url") {  // an archive, fetched once for all its add-ons (P9)
            src = in_subdir(fetch_archive(x.source.url, x.source.sha256).string(), x.source.subdir, "archive");
            recorded = x.source.url + (x.source.subdir.empty() ? "" : "#" + x.source.subdir);
          } else {  // registry: a runtime's kind, name@version
            src = x.name + "@" + x.source.version, recorded = x.source.registry + " " + x.name + "@" + x.source.version;
          }
          Args sub = a;
          sub.pos = {x.kind, src};
          sub.opt["--name"] = x.name;
          if (x.source.type == "git" && runtime_kind && x.source.subdir.empty()) sub.opt["rev"] = x.source.commit, sub.opt["checked"] = "1";  // checked above
          sub.opt["made-version"] = p.version;  // a made one's folder: installed at its package's version (paperboat#259)
          sub.opt["from-package"] = p.name;  // an example: named by its id already (pb#296)
          sub.opt["made-from"] = made_from(x.source.type, x.source.sha256, x.source.commit, x.source.subdir);
          if (!x.host.empty()) sub.opt["example-host"] = x.host;  // an example's record keeps it (addon_add)
          // an app from an archive, or from a .pbpkg or a repository unpacked or fetched for this install (QA of 0.6.0, N1:
          // that folder goes when the install ends): a copy, never a link; one from a package's folder is linked
          if (x.source.type == "url" || (x.source.type == "path" && !package_stage.p.empty())) sub.opt["copy"] = "1";
          sub.opt["addon-version"] = addon_version(x, p);  // an app's kind: recorded at it, and told the app (QA's N2)
          if (!x.plugin.url.empty()) sub.opt["addon-plugin"] = fetch_plugin(x.plugin.url, x.plugin.sha256).string();  // simplicial#412
          sub.json_out = false;
          if (!for_everyone.empty()) sub.opt["checked"] = "1";  // checked above, with the package's others
          sub.opt["for-package"] = p.name;
          if (state == "replace")  // the version you had, kept to put back: the add removes it as it replaces its record
            for (const auto& r : load_state())
              if (same_addon(r, x.kind, x.name)) {
                if (x.source.type == "registry") replaced.push_back({x.kind, x.name, r["version"].value_or(std::string()), ""});
                else replaced_apps.push_back(r);  // an app: its copy is put aside, and put_back_apps brings it back
                if (g_note) g_note->replaced.push_back(r);
              }
          if (g_take_over.has(p.name, x.kind, x.name))
            for (const auto& r : load_state())
              if (same_addon(r, x.kind, x.name)) taken.push_back(r);
          if (g_note && !runtime_kind) {  // a runtime's kind says what it had itself (addon_add)
            std::string unread;
            const auto have = installed_by(the_handler(declared_kinds(), x.kind), unread);
            note_adding(x.kind, x.name, false, have && !have->contains(x.name), {});
            test_die("install-adding");
          }
          if (const int code = addon_add(sub); code != 0) throw say("paperboat.msg.addon-step-failed", {{"kind", x.kind}, {"name", x.name}, {"code", std::to_string(code)}}, code);
          test_die("install-one");
          installed.push_back({x.kind, x.name, recorded, pin.empty() ? commit : pin});
        } catch (const std::exception& e) {
          if (!g_failures_wait || state == "replace") throw;
          // the package goes back without it: it waits, and is tried again as what waits is. One you had added before the
          // package took it over is built again from where you added it, and is the package's too, as it was
          if (const auto mine = std::ranges::find_if(taken, [&](const toml::table& r) { return same_addon(r, x.kind, x.name); });
              mine != taken.end() && build_yours(*mine).empty()) {
            adopted.push_back({x.kind, x.name, "", ""});
            continue;
          }
          json item = to_wait(x, std::string("its install failed: ") + e.what());
          item["failed"] = e.what();
          pending.push_back(std::move(item));
        }
      }
    } catch (const std::exception& e) {
      std::string undone;
      bool whole = true;  // else the note stays: what is left goes with the next command that changes packages
      for (auto it = installed.rbegin(); it != installed.rend(); ++it) {  // the ones before it, last first
        if (std::ranges::any_of(taken, [&](const toml::table& r) { return same_addon(r, it->kind, it->name); })) continue;  // yours goes over it
        Args sub = a;
        sub.pos = {it->kind, it->name};
        sub.json_out = false;
        try {
          addon_remove(sub);
          undone += " " + it->kind + " " + it->name + ";";
        } catch (const std::exception& r) {
          undone += " " + it->kind + " " + it->name + " (could not be removed: " + r.what() + ");", whole = false;
        }
      }
      for (const auto& r : replaced) {  // yours again, at the version you had, loose as it was
        Args sub = a;
        sub.pos = {r.kind, r.name + "@" + r.source};
        sub.opt = {{"--name", r.name}};
        sub.json_out = false;
        try {
          addon_add(sub);
          undone += " your " + r.kind + " " + r.name + " " + r.source + " put back;";
        } catch (const std::exception& x) {
          undone += " your " + r.kind + " " + r.name + " " + r.source + " (could not be put back: " + x.what() + ");", whole = false;
        }
      }
      for (const auto& r : taken) {
        const std::string why = build_yours(r);
        undone += " your " + r["kind"].value_or(std::string()) + " " + r["name"].value_or(std::string()) + (why.empty() ? " put back;" : " (could not be put back: " + why + ");");
      }
      undone += put_back_apps(a, swaps);
      if (!replaced_apps.empty()) {
        auto rows = load_state();
        for (const auto& r : replaced_apps) {
          std::erase_if(rows, [&](const toml::table& t) { return same_addon(t, r["kind"].value_or(std::string()), r["name"].value_or(std::string())); });
          rows.push_back(r);
        }
        save_state(rows);
      }
      if (whole && !app_still_aside()) under_way.over();
      else under_way.leave();
      const int code = dynamic_cast<const Failure*>(&e) ? dynamic_cast<const Failure*>(&e)->code : 1;
      // one line, each piece once: "… · rolled back: example qapp/hello; app qapp" (QA N13: a line break, then ";)")
      undone.erase(0, undone.find_first_not_of(' ') == std::string::npos ? undone.size() : undone.find_first_not_of(' '));
      while (!undone.empty() && (undone.back() == ';' || undone.back() == ' ')) undone.pop_back();
      throw say("paperboat.msg.install-rolled-back", {{"package", p.name}, {"version", p.version}, {"error", e.what()}, {"undone", undone.empty() ? "" : " · rolled back: " + undone}}, code == 0 ? 1 : code);
    }
  }

  State s = load_all();
  const auto own = [&](const Done& d, bool fresh) {
    for (auto& r : s.addons)
      if (same_addon(r, d.kind, d.name)) {
        auto owners = owners_of(r);
        // added loose before (by you, not by a transaction cut short): it stays when packages go
        if (owners.empty() && !fresh && !r.contains("pending_owner")) r.insert_or_assign("yours", true);
        r.erase("pending_owner");
        if (std::ranges::find(owners, p.name) == owners.end()) owners.push_back(p.name);
        set_owners(r, owners);
        if (fresh) {
          r.insert_or_assign("source", d.source);
          if (!d.commit.empty()) r.insert_or_assign("commit", d.commit);
        }
      }
  };
  for (const auto& d : installed) own(d, true);
  for (const auto& d : adopted) own(d, false);
  for (const auto& d : shared) own(d, false);
  for (const auto& r : taken)  // built from the package now, and still one you had: it stays when the package goes
    for (auto& row : s.addons)
      if (same_addon(row, r["kind"].value_or(std::string()), r["name"].value_or(std::string()))) row.insert_or_assign("yours", true);
  for (const auto& x : pending) {
    // another package waits for it too: one waiting record, both on it
    if (auto it = std::ranges::find_if(s.addons, [&](const toml::table& r) { return same_addon(r, x["kind"].get<std::string>(), x["name"].get<std::string>()); });
        it != s.addons.end()) {
      auto owners = owners_of(*it);
      if (std::ranges::find(owners, p.name) == owners.end()) owners.push_back(p.name);
      set_owners(*it, owners);
      continue;
    }
    toml::table row = waiting_row(x, source);
    set_owners(row, {p.name});
    if (!commit.empty()) row.insert("package_commit", commit);
    s.addons.push_back(std::move(row));
  }
  toml::table deps;
  for (const auto& [dep, range] : p.dependencies) deps.insert(dep, range);
  toml::table rec{{"name", p.name}, {"version", p.version}, {"source", source}, {"dependencies", deps}, {"installed", now_utc()}};
  if (!commit.empty()) rec.insert("commit", commit);
  if (hub) rec.insert("hub", hub->id), rec.insert("hub_name", hub->name), rec.insert("hub_path", hub->root.string());
  s.packages.push_back(rec);
  save_all(s);
  test_die("install-package");
  if (!g_note) drop_put_aside(swaps);  // else once the whole install is over
  keep_source(dir, p.name, p.version);
  under_way.done();

  // an app this package brought may use the language a part of it waits for: it goes in now, not with the next app
  if (!g_failures_wait && !pending.empty() && std::ranges::any_of(installed, [](const Done& d) { return d.kind == "app"; }))
    for (const auto& w : try_waiting(a))
      for (std::size_t i = 0; w.error.empty() && i < pending.size(); ++i)
        if (pending[i]["kind"] == w.kind && pending[i]["name"] == w.name) {
          installed.push_back({w.kind, w.name, "", ""});
          pending.erase(i);
          break;
        }

  json done = json::array();
  for (const auto& d : installed) done.push_back({{"kind", d.kind}, {"name", d.name}});
  for (const auto& d : adopted) done.push_back({{"kind", d.kind}, {"name", d.name}, {"adopted", true}});
  for (const auto& d : shared) done.push_back({{"kind", d.kind}, {"name", d.name}, {"shared", true}});
  if (a.json_out) return print_json({{"name", p.name}, {"version", p.version}, {"installed", done}, {"pending", pending}, {"skipped", skipped}}), 0;
  std::cout << "installed " << p.name << " " << p.version << "\n";
  for (const auto& d : installed) std::cout << "  " << d.kind << " " << d.name << "\n";
  for (const auto& d : adopted) std::cout << "  " << d.kind << " " << d.name << " (already added: now the package's too)\n";
  for (const auto& d : shared) std::cout << "  " << d.kind << " " << d.name << " (shared with another package)\n";
  for (const auto& x : skipped) std::cout << "  " << x["kind"].get<std::string>() << " " << x["name"].get<std::string>() << " skipped: " << x["why"].get<std::string>() << "\n";
  if (!a.has("again") && !g_restoring) say_if_nothing_works(std::cout, p.name);
  return 0;
}

// `package remove <package>`: its add-ons through their handlers (last first), then its record. Refused while another
// installed package needs it.
int removed_before_kill = 0;  // the tests' kill point counts removals
int remove_package(Args& a, const std::string& name, bool check_dependents) {
  runtimes_in();  // noted before anything goes: an update puts the next version in after
  State s = load_all();
  const auto it = std::ranges::find_if(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == name; });
  if (it == s.packages.end()) throw say("paperboat.msg.no-installed-package", {{"package", name}}, 2);
  if (check_dependents)
    for (const auto& r : s.packages)
      if (const auto* d = r["dependencies"].as_table(); d && d->contains(name))
        throw say("paperboat.msg.needed-by", {{"needer", r["name"].value_or(std::string())}}, 2);
  std::vector<toml::table> mine;
  for (const auto& r : s.addons)
    if (owned_by(r, name)) mine.push_back(r);
  {
    StdoutToStderr quiet;
    for (auto r = mine.rbegin(); r != mine.rend(); ++r) {
      const std::string kind = (*r)["kind"].value_or(std::string()), addon = (*r)["name"].value_or(std::string());
      State now = load_all();
      const auto rec = std::ranges::find_if(now.addons, [&](const toml::table& x) { return same_addon(x, kind, addon); });
      if (rec == now.addons.end()) continue;
      auto others = owners_of(*rec);
      std::erase(others, name);
      if (!others.empty()) {  // another package still needs it: only this one's name goes
        set_owners(*rec, others);
        save_all(now);
        continue;
      }
      if ((*rec)["state"].value_or(std::string("installed")) == "pending") {  // nothing installed: only its record goes
        now.addons.erase(rec);
        save_all(now);
        continue;
      }
      if ((*rec)["yours"].value_or(false)) {  // you added it before the package did: it stays, yours again
        set_owners(*rec, {});
        rec->erase("yours");
        if (check_dependents) rec->erase("over");  // the package goes for good, not to be installed again
        save_all(now);
        continue;
      }
      set_owners(*rec, {});  // loose for a moment, so `addon remove` takes it; back to the package if that fails
      rec->insert_or_assign("pending_owner", name);  // a transaction's, never yours: an adoption after a kill knows it
      save_all(now);
      if (const char* die = std::getenv("PAPERBOAT_TEST_DIE_AFTER"); die && std::string(die) == "update-remove-one" && ++removed_before_kill == 2)
        std::_Exit(137);  // the tests' kill, in the middle of a removal
      Args sub = a;
      sub.pos = {kind, addon};
      sub.json_out = false;
      try {
        addon_remove(sub);
      } catch (...) {
        State back = load_all();
        for (auto& x : back.addons)
          if (same_addon(x, kind, addon)) set_owners(x, {name});
        save_all(back);
        throw;
      }
    }
  }
  s = load_all();
  std::erase_if(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == name; });
  save_all(s);
  return 0;
}

// The index a package name belongs to: the first in the list that lists it (the platform's first, then yours, in
// order), or `chosen` when the user names one (--index). A later index that lists the same name never takes it over,
// however new its versions (dependency confusion; review of pb#283). Null when none lists it.
const LoadedIndex* owner_of(const std::vector<LoadedIndex>& indexes, const std::string& name, const std::string& chosen = "") {
  for (const auto& li : indexes)
    if ((chosen.empty() || li.source.name == chosen) &&
        std::ranges::any_of(li.index.entries, [&](const IndexEntry& e) { return e.name() == name; }))
      return &li;
  return nullptr;
}

FitsHere apps_take();  // (below)

// An example of a package that isn't installed, from the indexes (pb#296): the newest version of <package> that has an
// example add-on <example>, as {package, version, addons}; none when no index has it.
std::optional<json> index_example(const std::string& id) {
  const auto slash = id.find('/');
  if (slash == std::string::npos) return std::nullopt;
  const std::string package = id.substr(0, slash), name = id.substr(slash + 1);
  if (!valid_addon_name(package) || !valid_addon_name(name)) return std::nullopt;
  for (const auto& r : load_all().packages)
    if (r["name"].value_or(std::string()) == package) return std::nullopt;  // installed: its examples are what it has
  const auto kinds = example_kinds();
  std::vector<LoadedIndex> indexes;
  try {
    StdoutToStderr quiet;
    indexes = load_indexes();
  } catch (const std::exception&) {
    return std::nullopt;
  }
  const LoadedIndex* li = owner_of(indexes, package);
  const PackageManifest* m = li ? li->index.newest(package, "", PAPERBOAT_VERSION, apps_take()) : nullptr;
  if (!m || std::ranges::none_of(m->addons, [&](const Addon& x) { return kinds.contains(x.kind) && x.name == name; })) return std::nullopt;
  return json{{"package", package}, {"version", m->version}, {"addons", static_cast<int>(m->addons.size())}};
}

// The examples of the packages you don't have, from the indexes (`example search --index`, pb#296): the newest version
// of each package (its owning index's), each example add-on as an entry with `source` index, its package and version,
// `install` (the command) and what its manifest says (`name`, `description`, `app`). Unreadable indexes are skipped.
std::vector<json> index_examples() {
  std::set<std::string> have;
  for (const auto& r : load_all().packages) have.insert(r["name"].value_or(std::string()));
  const auto kinds = example_kinds();
  std::vector<LoadedIndex> indexes;
  try {
    StdoutToStderr quiet;
    indexes = load_indexes();
  } catch (const std::exception& e) {
    std::cerr << "paperboat: the indexes: " << e.what() << "\n";
    return {};
  }
  std::vector<json> out;
  const FitsHere here = apps_take();
  for (const auto& li : indexes) {
    std::set<std::string> names;
    for (const auto& e : li.index.entries) names.insert(e.name());
    for (const auto& n : names) {
      if (have.contains(n) || owner_of(indexes, n) != &li) continue;
      const PackageManifest* m = li.index.newest(n, "", PAPERBOAT_VERSION, here);
      if (!m) continue;
      for (const auto& x : m->addons)
        if (kinds.contains(x.kind))
          out.push_back({{"id", example_id(n, x.name)}, {"app", x.app}, {"kind", ""}, {"name", x.name}, {"description", x.description}, {"path", nullptr}, {"root", nullptr}, {"cache", false}, {"source", "index"}, {"package", n}, {"version", m->version}, {"index", li.source.name}, {"install", "paperboat package install " + n}});
    }
  }
  return out;
}

// Each toolkit of the indexes' packages, by its own name, as toolkit list shows it (pb#256): its package's newest
// version's repo and description, the toolkits of the packages that one depends on (needs), its provides (blocks), and
// every version's tag and commit. A package's name is its owner's, and a toolkit's is the first index's that has it (the
// platform's indexes are read first).
json index_toolkits(bool fetch, bool* none_read) {
  json out = json::object();
  const auto indexes = load_indexes(fetch);
  if (none_read) *none_read = indexes.empty() && !index_sources().empty();
  std::map<std::string, std::vector<std::string>> of;  // a package's toolkits, as its newest version names them
  std::map<std::string, const LoadedIndex*> whose;     // a toolkit's name → the index it is taken from
  for (const auto& li : indexes) {
    std::vector<const PackageManifest*> kits;
    for (const auto& e : li.index.entries)
      if (owner_of(indexes, e.name()) == &li && std::ranges::any_of(e.manifest.addons, [](const Addon& x) { return x.kind == "toolkit"; }))
        kits.push_back(&e.manifest);
    std::ranges::sort(kits, [](const auto* x, const auto* y) { return preferred(*y, *x, PAPERBOAT_VERSION); });  // the one taken last
    for (const auto* m : kits) {
      auto& names = of[m->name];
      names.clear();
      for (const auto& x : m->addons)
        if (x.kind == "toolkit") names.push_back(x.name);
    }
    for (const auto* m : kits) {
      json needs = json::array();
      for (const auto& [dep, range] : m->dependencies)
        if (const auto it = of.find(dep); it == of.end()) needs.push_back(dep);
        else
          for (const auto& n : it->second) needs.push_back(n);
      for (const auto& x : m->addons)
        if (x.kind == "toolkit" && whose.emplace(x.name, &li).first->second == &li) {
          json& t = out[x.name];
          if (!t.contains("commits")) t["commits"] = json::object();
          if (!x.source.tag.empty()) t["commits"][x.source.tag] = x.source.commit;
          t.update({{"name", x.name}, {"kind", "optional"}, {"repo", m->repo.empty() ? x.source.git : m->repo}, {"description", m->description}, {"needs", needs}, {"blocks", x.provides}});
        }
    }
  }
  return out;
}

// Whether the apps here take a version of a package: every part it can't go without that names the versions of its app
// (`host`) takes the one installed. A part for an app that isn't here counts for nothing, and so does an example's
// `host`, checked when it is opened. The kinds are read once, when a part first asks.
FitsHere apps_take() {
  auto kinds = std::make_shared<std::optional<std::vector<KindHandler>>>();
  return [kinds](const PackageManifest& m) {
    return std::ranges::all_of(m.addons, [&](const Addon& x) {
      if (x.optional || x.host.empty()) return true;
      if (!*kinds) *kinds = declared_kinds();
      return std::ranges::none_of(**kinds, [&](const KindHandler& k) { return k.kind == x.kind && k.by.starts_with("app ") && !fits(k.version, x.host); });
    });
  };
}

// The newer version of `name` that `taken` passes over because an app here is too old for it, as `waits` of a row:
// {version, app, words, instead}; null when there is none.
json newer_for_a_newer_app(const LoadedIndex& li, const std::string& name, const std::string& taken, KindsOnce& kinds) {
  const PackageManifest* top = li.index.newest(name, "", PAPERBOAT_VERSION);
  if (!top || compare_versions(top->version, taken) <= 0) return nullptr;
  for (const Addon& x : top->addons) {
    if (x.optional || x.host.empty()) continue;
    for (const auto& k : kinds.get()) {
      if (k.kind != x.kind || !k.by.starts_with("app ")) continue;
      const std::string needed = paperboat::needed(k.version, x.host), app = k.by.substr(4);
      if (needed.empty()) continue;
      const auto step = app_step(app, x.host);
      const std::string first = step ? step->paperboat : "", label = app_label(app);
      const std::string words =
          first.empty() ? said::words("paperboat.msg.newer-needs-app", {{"package", name}, {"version", top->version}, {"app", label}, {"needed", needed}, {"id", app}})
                        : said::words("paperboat.msg.newer-needs-app-after-paperboat",
                                      {{"package", name}, {"version", top->version}, {"app", label}, {"needed", needed}, {"id", app}, {"paperboat", first}});
      return {{"version", top->version}, {"paperboat", first}, {"app", app}, {"words", words}, {"instead", taken}};
    }
  }
  return nullptr;
}

// The packages here that keep an older version than their index's newest because `app` is older than that one takes:
// those whose sentence says that updating the app gets it.
std::vector<std::string> held_back_by(const std::string& app) {
  std::vector<std::string> out;
  const State s = load_all();
  std::vector<LoadedIndex> indexes;
  KindsOnce kinds;
  for (const auto& r : s.packages) {
    const std::string name = r["name"].value_or(std::string()), source = r["source"].value_or(std::string());
    if (!source.starts_with("index:") || !pinned_by(r).empty() || name == app_package(app)) continue;
    if (indexes.empty()) indexes = load_indexes(true, false);
    if (const LoadedIndex* li = owner_of(indexes, name, source.substr(6, source.find(' ') - 6)))
      if (const json newer = newer_for_a_newer_app(*li, name, r["version"].value_or(std::string()), kinds); !newer.is_null() && newer["app"] == app)
        out.push_back(name);
  }
  return out;
}

void update_held(Args& a, const std::vector<std::string>& held);  // (below)

// `app update`, and with it each package whose newer version waited for the app: one key for both.
int app_update_with_packages(Args& a) {
  heal_updates(a, true);  // first: what a command cut short had taken out is back before anything is read
  const std::string app = need_arg(a, "app");
  const auto version = [&] {
    const json i = installed(app);
    return i.is_null() ? std::string() : i["version"].get<std::string>();
  };
  const std::string was = version();
  const std::vector<std::string> held = was.empty() ? std::vector<std::string>{} : held_back_by(app);
  const int code = app_update(a);
  if (code != 0 || version() == was) return code;
  update_held(a, held);
  return code;
}

// Each package whose newer version waited for the app that is newer now.
void update_held(Args& a, const std::vector<std::string>& held) {
  std::optional<StdoutToStderr> quiet;  // --json: the app's answer only
  if (a.json_out) quiet.emplace();
  for (const auto& name : held) {
    Args sub = as_command(a, "package.update", {name});
    sub.json_out = false;
    try {
      package_update(sub);
    } catch (const Failure& e) {  // the app is updated all the same
      std::cerr << "paperboat: " << e.what() << "\n";
    }
  }
}

// The newest version of `name` in `range` from the index it belongs to (owner_of), never from another: of those, one the
// apps here take, when one is.
std::optional<FoundPackage> find_in_indexes(const std::vector<LoadedIndex>& indexes, const std::string& name, const std::string& range,
                                            bool pre = false, const std::string& chosen = "") {
  const LoadedIndex* li = owner_of(indexes, name, chosen);
  if (!li) return std::nullopt;
  std::optional<FoundPackage> best;
  const FitsHere here = apps_take();
  for (const auto& e : li->index.entries)
    if (e.name() == name && fits(e.version(), range) && (pre || range.find('-') != std::string::npos || e.version().find('-') == std::string::npos) &&
        (!best || preferred(e.manifest, best->manifest, PAPERBOAT_VERSION, here)))
      best = FoundPackage{li->source.name, e.manifest, e.file};
  return best;
}

fs::path stage_entry(const FoundPackage& f) {
  const fs::path dir = paths::home() / "cache" / "packages" / ("index-" + f.manifest.name + "-" + f.manifest.version + "-" + std::to_string(::getpid()));
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  fs::copy_file(f.entry, dir / "paperboat-package.toml");
  return dir;
}

std::string index_source(const FoundPackage& f) { return "index:" + f.index + " " + f.manifest.name + "@" + f.manifest.version; }

// What each index entry was when it was first installed here (<home>/packages/index-seen.toml): the pins an installed
// version keeps. An index that rewrote one since (a force-push) is said, and never silently taken (review of pb#282).
fs::path seen_file() { return paths::home() / "packages" / "index-seen.toml"; }

std::string seen_hash(const std::string& index, const std::string& name, const std::string& version) {
  std::error_code ec;
  if (!fs::exists(seen_file(), ec)) return "";
  try {
    return toml::parse_file(seen_file().string())[index + " " + name + "@" + version].value_or(std::string());
  } catch (const std::exception&) {
    return "";
  }
}

void remember_seen(const std::string& index, const std::string& name, const std::string& version, const std::string& hash) {
  toml::table t;
  std::error_code ec;
  if (fs::exists(seen_file(), ec)) try {
      t = toml::parse_file(seen_file().string());
    } catch (const std::exception&) {
    }
  t.insert_or_assign(index + " " + name + "@" + version, hash);
  std::ostringstream out;
  out << "# What each index entry was when it was installed here: the pins it keeps (pb#256).\n"
      << t << "\n";
  try {
    write_whole(seen_file(), out.str());
  } catch (const Failure& e) {  // the package is installed by now, and stays: the pins are as they were, and that is said
    std::cerr << "paperboat: " << e.what() << "\n";
  }
}

// The entry of an installed version as its index has it now, if that index still says it: "" else.
std::string rewritten(const std::string& source, const std::string& name, const std::string& version) {
  if (!source.starts_with("index:")) return "";
  const std::string idx = source.substr(6, source.find(' ') - 6), was = seen_hash(idx, name, version);
  if (was.empty()) return "";
  for (const auto& s : index_sources())
    if (s.name == idx) {
      fs::path entry;
      std::error_code ec;
      for (const char* tree : kIndexTrees) {  // the later folder's, as the loader takes it
        fs::path f = index_dir(s) / tree / name / (version + ".toml");
        if (!fs::exists(fs::symlink_status(f, ec))) f = index_dir(s) / tree / name / version / "paperboat-package.toml";  // NB3
        if (fs::exists(fs::symlink_status(f, ec))) entry = f;
      }
      if (!fs::is_regular_file(entry, ec) || fs::is_symlink(entry, ec)) return "";
      if (update::sha256_file(entry) != was)
        return "index " + idx + " rewrote " + name + " " + version + " since it was installed here: the installed one keeps its pins";
    }
  return "";
}

// A package you have, too old for `range`, that a plan updates: one from an index, pinned by no app. Never a step back.
bool updatable(const toml::table& r, const std::string& range) {
  return !past(r["version"].value_or(std::string()), range) && r["source"].value_or(std::string()).starts_with("index:") && pinned_by(r).empty();
}

// The updates of a plan, in its order: dependencies first.
json update_rows(const std::vector<FoundPackage>& order) {
  json rows = json::array();
  for (const auto& f : order)
    if (!f.have.empty()) {
      rows.push_back({{"name", f.manifest.name}, {"range", f.range}, {"from", f.have}, {"to", f.manifest.version}});
      if (!f.leaves.empty()) rows.back()["with"] = f.leaves;
    }
  return rows;
}

std::string update_line(const json& u) {
  const std::string name = u["name"].get<std::string>(), range = u["range"].get<std::string>(),
                    versions = u["from"].get<std::string>() + " → " + u["to"].get<std::string>();
  if (u.contains("with")) return "package " + name + " needs " + u["with"].get<std::string>() + " " + range + ": " + versions + ", updated too";
  return "needs package " + name + " " + range + ": " + versions + ", updated first";
}

void say_updated(std::ostream& out, const std::vector<FoundPackage>& order, const std::string& but) {
  for (const auto& f : order)
    if (!f.have.empty() && f.manifest.name != but) out << "updated " << f.manifest.name << " " << f.have << " → " << f.manifest.version << "\n";
}

// What the updates of a plan would break, a sentence each: a package here, or one of the plan's, that takes the version
// you have and not the new one; an app that would step back. `own`: the package being updated, when it isn't in `order`.
std::vector<std::string> breaks(const std::vector<FoundPackage>& order, const State& s, const std::string& own) {
  std::vector<std::string> out;
  const auto planned = [&](const std::string& name) {
    return name == own || std::ranges::any_of(order, [&](const FoundPackage& f) { return f.manifest.name == name; });
  };
  for (const auto& f : order) {
    if (f.have.empty()) continue;
    const std::string &name = f.manifest.name, &version = f.manifest.version;
    if (const std::string stays = app_newer_than(f.manifest); !stays.empty()) out.push_back(stays);
    for (const auto& r : s.packages)
      if (const auto* d = r["dependencies"].as_table(); d && d->contains(name) && !planned(name_of_package(r)))
        if (const std::string range = (*d)[name].value_or(std::string()); !fits(version, range))
          out.push_back(said::words("paperboat.msg.update-doesnt-fit", {{"needer", name_of_package(r)}, {"package", name}, {"range", range}, {"next", version}, {"version", f.have}}));
    for (const auto& other : order)
      if (const auto d = other.manifest.dependencies.find(name); d != other.manifest.dependencies.end() && !fits(version, d->second))
        out.push_back(said::words("paperboat.msg.needs-planned", {{"needer", other.manifest.name}, {"package", name}, {"range", d->second}, {"version", version}}));
  }
  return out;
}

// Every package `name` needs that isn't installed yet or is too old, dependencies first (each once: a diamond is one
// node), chosen from the indexes before anything changes. One already in the plan must fit.
void plan_from_index(const std::vector<LoadedIndex>& indexes, const std::string& name, const std::string& range, bool pre, const State& s,
                     std::vector<FoundPackage>& order, std::vector<std::string>& chain, const std::string& chosen = "") {
  if (const auto planned = std::ranges::find_if(order, [&](const FoundPackage& f) { return f.manifest.name == name; }); planned != order.end()) {
    if (!fits(planned->manifest.version, range))
      throw say("paperboat.msg.needs-planned", {{"needer", chain.empty() ? name : chain.back()}, {"package", name}, {"range", range}, {"version", planned->manifest.version}}, 2);
    return;
  }
  const auto have = std::ranges::find_if(s.packages, [&](const toml::table& r) { return name_of_package(r) == name; });
  const std::string version = have == s.packages.end() ? "" : (*have)["version"].value_or(std::string());
  if (have != s.packages.end() && fits(version, range)) return;
  if (std::ranges::find(chain, name) != chain.end()) throw say("paperboat.msg.dependency-circle", {{"package", name}}, 2);
  if (have != s.packages.end()) {  // too old: the newest its own index has that fits, in the same step
    if (const std::string app = pinned_by(*have); !app.empty()) throw say("paperboat.msg.updates-with-app", {{"package", name}, {"app", app_label(app)}}, 2);
    const std::string source = (*have)["source"].value_or(std::string());
    std::optional<FoundPackage> next;
    if (updatable(*have, range)) next = find_in_indexes(indexes, name, range, pre, source.substr(6, source.find(' ') - 6));
    if (!next || compare_versions(next->manifest.version, version) <= 0)
      throw say("paperboat.msg.needs-installed", {{"needer", chain.back()}, {"package", name}, {"range", range}, {"version", version}}, 2);
    next->have = version, next->range = range;
    chain.push_back(name);
    for (const auto& [dep, dep_range] : next->manifest.dependencies) plan_from_index(indexes, dep, dep_range, pre, s, order, chain);
    chain.pop_back();
    order.push_back(*next);
    return;
  }
  const auto found = find_in_indexes(indexes, name, range, pre, chosen);
  if (!found) {
    const bool any = owner_of(indexes, name, chosen) != nullptr;
    throw any ? say("paperboat.msg.no-version", {{"package", name}, {"range", range}, {"index", chosen.empty() ? "" : " in index " + chosen}}, 2)
              : say("paperboat.msg.no-package-in", {{"package", name}, {"where", chosen.empty() ? "the indexes" : "index " + chosen}}, 2);
  }
  chain.push_back(name);
  for (const auto& [dep, dep_range] : found->manifest.dependencies) plan_from_index(indexes, dep, dep_range, pre, s, order, chain);
  chain.pop_back();
  order.push_back(*found);
}

// A package here that takes the version you have of a planned update, and not the new one, is updated in the same step
// when the newest of its own index takes every version of the plan, with what that newest needs. `asked`, the plan's own,
// stays last. One that can't be brought stays as it is, and breaks() says so.
void bring_needers(std::vector<FoundPackage>& order, const std::vector<LoadedIndex>& indexes, const State& s, bool pre, const std::string& asked) {
  std::set<std::string> tried;
  for (bool more = true; more;) {
    more = false;
    for (const auto& r : s.packages) {
      const std::string name = name_of_package(r);
      const auto* deps = r["dependencies"].as_table();
      if (!deps || name == asked || tried.contains(name) || std::ranges::any_of(order, [&](const FoundPackage& f) { return f.manifest.name == name; })) continue;
      const auto left = std::ranges::find_if(order, [&](const FoundPackage& f) {
        return !f.have.empty() && deps->contains(f.manifest.name) && !fits(f.manifest.version, (*deps)[f.manifest.name].value_or(std::string()));
      });
      if (left == order.end()) continue;
      const std::string with = left->manifest.name, range = (*deps)[with].value_or(std::string());
      const std::string version = r["version"].value_or(std::string()), source = r["source"].value_or(std::string());
      tried.insert(name);
      if (!updatable(r, "")) continue;
      auto next = find_in_indexes(indexes, name, "", pre, source.substr(6, source.find(' ') - 6));
      if (!next || compare_versions(next->manifest.version, version) <= 0) continue;
      const std::size_t before = order.size();
      std::vector<std::string> chain{name};
      try {
        for (const auto& [dep, dep_range] : next->manifest.dependencies) plan_from_index(indexes, dep, dep_range, pre, s, order, chain);
      } catch (const Failure&) {  // the newest takes another version than the plan's, or needs what isn't to be had
        order.resize(before);
        continue;
      }
      next->have = version, next->range = range, next->leaves = with;
      order.push_back(*next);
      const auto own = std::ranges::find_if(order, [&](const FoundPackage& f) { return f.manifest.name == asked; });
      if (own != order.end()) std::rotate(own, own + 1, order.end());
      more = true;
    }
  }
}

// What keeps these packages (plan_from_index's order, the one asked for last) from going in here, in the words of a dry
// run; none: nothing does. An app among them brings kinds, and may be what the next one needs: from there on each is
// planned at its turn.
std::vector<std::string> stopped_by(const std::vector<FoundPackage>& order, const std::string& again = "", bool replace = false, const Here& here = {}) {
  std::vector<std::string> out;
  if (std::ranges::any_of(order, [](const FoundPackage& f) { return !f.have.empty(); })) out = breaks(order, load_all());
  for (const auto& f : order) {
    const json plan = package_plan(f.manifest, again, replace, here);
    for (const auto& problem : plan["problems"])
      out.push_back((&f == &order.back() ? "" : f.manifest.name + " " + f.manifest.version + ": ") + problem.get<std::string>());
    if (std::ranges::any_of(f.manifest.addons, [](const Addon& x) { return x.kind == "app"; })) break;
  }
  return out;
}

// The same of one package of the indexes that isn't installed, at this version, with every package it brings.
std::vector<std::string> stopped_here(const std::vector<LoadedIndex>& indexes, const std::string& name, const std::string& version, const State& s,
                                      const Here& here = {}) {
  std::vector<FoundPackage> order;
  std::vector<std::string> chain;
  try {
    plan_from_index(indexes, name, version, version.find('-') != std::string::npos, s, order, chain);
    bring_needers(order, indexes, s, version.find('-') != std::string::npos, name);
  } catch (const Failure& e) {  // what it needs isn't to be had, or doesn't fit
    return {e.what()};
  }
  return stopped_by(order, "", false, here);
}

// What the indexes say of these packages before one goes in: a later index that lists the same name is shadowed, which is
// said, and an entry rewritten since it was installed here is never taken silently. `name`: the one --index is about.
void check_found(Args& a, const std::vector<FoundPackage>& order, const std::vector<LoadedIndex>& indexes, const std::string& name = "") {
  for (const auto& f : order)
    for (const auto& li : indexes)
      if (li.source.name != f.index && std::ranges::any_of(li.index.entries, [&](const IndexEntry& e) { return e.name() == f.manifest.name; }))
        std::cerr << "paperboat: " << f.manifest.name << " is also in index " << li.source.name << ", but it comes from " << f.index
                  << " (the package's own index" << (f.manifest.name == name && a.has("--index") ? ", chosen with --index" : ", the first that lists it")
                  << "): --index " << li.source.name << " takes it from there\n";
  for (const auto& f : order)
    if (const std::string was = seen_hash(f.index, f.manifest.name, f.manifest.version);
        !was.empty() && was != update::sha256_file(f.entry) && !a.has("--accept-rewrite"))
      throw say("paperboat.msg.index-rewrote", {{"index", f.index}, {"package", f.manifest.name}, {"version", f.manifest.version}}, 2);
}

// Nothing goes in while a dry run of one of these packages, the one asked for last, says that it can't.
void refuse_stopped(const std::vector<FoundPackage>& order, const std::string& again, bool replace) {
  const auto stops = stopped_by(order, again, replace);
  if (stops.empty()) return;
  std::string why;
  for (const auto& stop : stops) why += "\n  " + stop;
  throw say("paperboat.msg.package-cant-install", {{"package", order.back().manifest.name}, {"version", order.back().manifest.version}, {"why", why}});
}

// A plan with those of its dependencies in it, under their rows (#387).
void with_plans(json& plan, const std::map<std::string, json>& dep_plans) {
  if (!plan.contains("dependencies")) return;
  for (auto& d : plan["dependencies"])
    if (const auto it = dep_plans.find(d.value("name", std::string())); it != dep_plans.end()) d["plan"] = it->second;
}

int install_in_order(Args& a, const std::vector<FoundPackage>& order, const std::string& again, const Args* own = nullptr);
int app_update_with_packages(Args& a);
void fetch_ahead(const PackageManifest& next, const json& plan, const std::string& name);  // (below)

// A package and the newer app it needs, in one plan: all of it, or everything as it was (#1254). The app's package goes
// in first, as any package updated with what needs it does. False: the app isn't from a package here.
bool put_app_first(Args& a, std::vector<FoundPackage>& order, const AppStep& step, std::vector<LoadedIndex>& indexes) {
  const std::string package = app_package(step.app);
  const auto rec = package.empty() ? std::nullopt : package_record(package);
  if (!rec) return false;
  const auto next = find_in_indexes(indexes, package, step.to, step.to.find('-') != std::string::npos);
  if (!next) return false;
  std::vector<FoundPackage> whole = needed_first(a, next->manifest, load_all(), indexes);
  whole.push_back(*next);
  whole.back().have = (*rec)["version"].value_or(std::string());
  check_found(a, whole, indexes);
  for (auto& f : order)
    if (std::ranges::none_of(whole, [&](const FoundPackage& x) { return x.manifest.name == f.manifest.name; })) whole.push_back(std::move(f));
  order = std::move(whole);
  return true;
}

// `package install <name>[@<range>]`: the plan first (every dependency not installed, each once, dependencies first),
// then each installed in that order.
int install_from_index(Args& a, const std::string& spec_text, std::vector<std::string>& chain, std::vector<LoadedIndex>& indexes) {
  const auto [name, range] = spec(spec_text);
  const State s = load_all();
  if (std::ranges::any_of(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == name; })) {
    refuse_if_waits(a, s, name);
    throw say("paperboat.msg.installed-update", {{"package", name}}, 2);
  }
  if (a.has("--index") && std::ranges::none_of(indexes, [&](const LoadedIndex& li) { return li.source.name == a.get("--index"); }))
    throw say("paperboat.msg.no-index", {{"index", a.get("--index")}}, 2);
  std::vector<FoundPackage> order;
  plan_from_index(indexes, name, range, a.has("--pre"), s, order, chain, a.get("--index"));
  bring_needers(order, indexes, s, a.has("--pre"), name);
  g_labelled = {name, order.back().manifest.label};
  check_found(a, order, indexes, name);
  const std::string again = "paperboat package install " + name;
  std::optional<AppStep> step, with;  // the app's update this package needs; `with`: part of this plan
  KindsOnce kinds;
  if (!a.has("asked")) step = offered_app_step(order.back().manifest, range, again, kinds);
  if (step && step->paperboat.empty() && !a.has("--reopen") && !a.has("--dry-run") && !a.json_out && ::isatty(0) && ::isatty(1)) {
    if (const std::string leaves = left_waiting_by(step->app, app_label(step->app), step->to); !leaves.empty()) std::cout << leaves << "\n";
    std::cout << said::words("paperboat.msg.install-with-app", {{"package", name}, {"version", order.back().manifest.version}, {"app", app_label(step->app)}, {"needed", step->needed}, {"from", step->from}, {"to", step->to}})
              << " [y/N] " << std::flush;
    std::string yes;
    std::getline(std::cin, yes);
    const bool agreed = yes == "y" || yes == "Y" || yes == "yes";
    if (agreed && !sessions_of(step->app).empty()) throw say("paperboat.msg.app-running", {{"app", step->app}}, 2);
    if (agreed && put_app_first(a, order, *step, indexes)) {
      with = step;
    } else {
      if (agreed) {  // an app from its own release: updated first, by itself
        Args update = as_command(a, "app.update", {step->app});
        update.opt["asked"] = "1";  // said and agreed to already
        if (const int code = app_update_with_packages(update); code != 0) return code;
      }
      Args anew = a;  // asked: the plan again, for the apps as they are now
      anew.opt["asked"] = "1";
      return install_from_index(anew, spec_text, chain, indexes);
    }
  }
  // --reopen: the key that was pressed is the yes, and the app's step is part of this plan
  if (step && step->paperboat.empty() && a.has("--reopen") && !a.has("--dry-run") && put_app_first(a, order, *step, indexes)) with = step;
  if (step && a.has("--dry-run")) {
    a.opt["app_updates"] = json::array({app_step_row(*step)}).dump();
    if (a.has("--reopen")) a.opt["ends"] = ended_by({step->app}).dump();
  }
  if (!a.has("--dry-run")) refuse_stopped(order, again, a.has("--replace"));
  const PackageManifest taken = order.back().manifest;
  const std::vector<std::string> held = with ? held_back_by(with->app) : std::vector<std::string>{};
  int code = 0;
  {
    // from before the first change until what was waiting for the new version is in too: an app opened from elsewhere
    // waits for it (paperboat#1305)
    std::optional<UnfinishedNote> updating;
    if (with) updating.emplace(with->app, with->to);
    code = install_in_order(a, order, again);
    if (code == 0 && with) {
      reinstall_hosted_by(a, with->app);
      update_held(a, held);
      step.reset();  // done with it
    }
  }
  if (code == 0 && !a.has("--dry-run")) {
    say_updated(a.json_out ? std::cerr : std::cout, order, name);
    say_if_nothing_works(a.json_out ? std::cerr : std::cout, name);
    // asked for by version and one part waits for an app that needs a newer Paperboat: that is named first
    if (step && !step->paperboat.empty() && nothing_works(name).first.empty())
      (a.json_out ? std::cerr : std::cout) << said::words("paperboat.msg.newer-needs-app-after-paperboat", {{"package", name}, {"version", taken.version}, {"app", app_label(step->app)}, {"needed", step->needed}, {"id", step->app}, {"paperboat", step->paperboat}}) << "\n";
  }
  if (const LoadedIndex* li = owner_of(indexes, name, a.get("--index")); li && code == 0 && range.empty() && !a.has("caller-says")) {  // the newest
    if (const PackageManifest* h = li->index.held(name, taken.version, PAPERBOAT_VERSION))
      (a.json_out ? std::cerr : std::cout) << waits_words(*h) << "\n";
    KindsOnce now;  // as they are after the install
    if (const json newer = newer_for_a_newer_app(*li, name, taken.version, now); !newer.is_null())
      (a.json_out ? std::cerr : std::cout) << newer["words"].get<std::string>() << "\n";
  }
  return code;
}

json g_hub_said;  // what `package install --hub` did to the hub's [packages], told with the change (report_change)

// `package install <name>[@<range>] --hub <hub>`: installed for you as without a hub, then listed in the hub's hub.toml
// [packages] as `^<version>`; installed already, only listed. The install stands where the hub.toml can't be written.
int install_for_hub(Args& a) {
  const fs::path root = fs::weakly_canonical(fs::absolute(a.get("--hub")));
  std::error_code ec;
  if (fs::symlink_status(hub_toml_path(root), ec).type() == fs::file_type::not_found)  // no hub: nothing is installed
    throw say("paperboat.msg.not-a-hub", {{"folder", a.get("--hub")}}, 2);
  const auto asked = spec(a.arg(0));
  const auto& name = asked.first;
  const auto& range = asked.second;
  const bool dry = a.has("--dry-run");
  Args own = a;
  own.opt.erase("--hub");
  const auto installed_version = [&]() -> std::optional<std::string> {
    for (const auto& r : load_all().packages)
      if (r["name"].value_or(std::string()) == name) return r["version"].value_or(std::string());
    return std::nullopt;
  };
  std::string version;
  json answer;  // --json: the install's own, with what became of the hub's [packages]
  if (const auto have = installed_version(); have && (range.empty() || fits(*have, range))) {
    version = *have;
    answer = {{"name", name}, {"version", version}, {"installed", json::array()}};
    if (!a.json_out) std::cout << name << " " << version << " is installed already\n";
  } else {
    auto indexes = load_indexes();
    const State before = load_all();
    std::vector<std::string> chain;
    std::ostringstream said_json;
    std::streambuf* const out = a.json_out ? std::cout.rdbuf(said_json.rdbuf()) : nullptr;
    int code = 0;
    try {
      code = install_from_index(own, a.arg(0), chain, indexes);
    } catch (...) {
      if (out) std::cout.rdbuf(out);
      throw;
    }
    if (out) {
      std::cout.rdbuf(out);
      const std::string text = said_json.str();
      std::size_t at = text.rfind("\n{");
      at = text.starts_with("{") && at == std::string::npos ? 0 : at == std::string::npos ? text.size()
                                                                                          : at + 1;
      answer = json::parse(text.substr(at), nullptr, false);
      if (answer.is_discarded()) std::cout << text;
      else std::cerr << text.substr(0, at);
    }
    if (code != 0) {
      if (a.json_out && !answer.is_discarded()) print_json(answer);
      return code;
    }
    if (dry) {  // nothing went in: the version that would
      std::vector<FoundPackage> order;
      std::vector<std::string> seen;
      plan_from_index(indexes, name, range, a.has("--pre"), before, order, seen, a.get("--index"));
      version = order.back().manifest.version;
    } else {
      version = installed_version().value_or(std::string());
    }
  }

  json hub;
  std::string line;
  try {
    const Listing l = listing_for(root, name, version);
    if (!dry && (l.state == "added" || l.state == "changed")) write_listing(root, l);
    hub = {{"name", l.hub}, {"listed", true}, {"state", l.state}};
    if (l.state != "own") hub["range"] = l.range;
    if (!l.was.empty()) hub["was"] = l.was;
    const said::Values v = {{"hub", l.hub}, {"package", name}, {"range", l.range}, {"was", l.was}};
    if (l.state == "own") line = said::words("paperboat.msg.hub-lists-own", v);
    else if (l.state == "listed") line = said::words("paperboat.msg.hub-lists-already", v);
    else if (l.state == "added") line = said::words(dry ? "paperboat.msg.hub-would-list" : "paperboat.msg.hub-listed", v);
    else line = said::words(dry ? "paperboat.msg.hub-would-change" : "paperboat.msg.hub-range-changed", v);
  } catch (const Failure& e) {
    std::string hub_name = root.filename().string();
    try {
      if (const std::string said_name = paperboat::hub::name_of(root); !said_name.empty()) hub_name = said_name;
    } catch (const std::exception&) {  // a hub.toml that can't be read: the folder's name
    }
    hub = {{"name", hub_name}, {"listed", false}, {"why", e.what()}};
    line = said::words("paperboat.msg.hub-not-listed", {{"package", name}, {"hub", hub_name}, {"why", e.what()}});
  }
  if (!dry) g_hub_said = hub;
  if (a.json_out) {
    if (answer.is_object()) answer["hub"] = hub, print_json(answer);
  } else {
    std::cout << line << "\n";
  }
  return 0;
}

// Those taken out for an update that aren't coming anew, back as they were, each once what it needs is in; its name goes
// on `done`.
void put_back_ready(Args& a, Needers& out, const std::vector<FoundPackage>& order, std::vector<std::string>& done) {
  for (auto r = out.records.rbegin(); r != out.records.rend(); ++r) {
    const std::string name = name_of_package(*r);
    if (package_record(name) || std::ranges::any_of(order, [&](const FoundPackage& f) { return f.manifest.name == name; })) continue;
    if (const auto* d = (*r)["dependencies"].as_table();
        d && std::ranges::any_of(*d, [](const auto& x) { return !package_record(std::string(x.first.str())); }))
      continue;
    put_back(a, *r, out.taken[name]);
    done.push_back(name);
  }
}

// These packages, each in its order, the one asked for last; if one fails, every package this command installed is removed
// again. One to update (`have`) goes out first, with each that needs it, and its new version goes in at its turn: all of
// it, or everything is as it was. `own`: the last isn't an index's, but the folder, file or repository these arguments name.
int install_in_order(Args& a, const std::vector<FoundPackage>& order, const std::string& again, const Args* own) {
  const std::string name = order.back().manifest.name;
  std::vector<std::string> done;  // what this command put in, in that order
  const bool dry = a.has("--dry-run");
  const std::size_t swaps = g_app_swaps.size();
  const json updates = update_rows(order);
  std::vector<std::string> updated;
  for (const auto& u : updates) updated.push_back(u["name"].get<std::string>());
  std::optional<Installing> under_way;
  if (!dry) under_way.emplace(name, order.back().manifest.version, !updated.empty());
  const bool dry_json = dry && a.json_out;  // each dependency's plan goes in the JSON, under its row (#387)
  std::map<std::string, json> dep_plans;
  int plan_code = 0;
  std::optional<Needers> going;  // what goes out for the updates
  if (!dry && (!updated.empty() || reopening())) {
    // what the new versions download, downloaded and checked while the old ones are still there; with --reopen all
    // of the plan, so that no app closes before every file of it is here
    for (const auto& f : order) {
      if (f.have.empty() && !reopening()) continue;
      try {
        const TakingOver taking(taken_over(f.manifest.name));
        StdoutToStderr quiet;
        fetch_ahead(f.manifest, package_plan(f.manifest, again), f.manifest.name);
      } catch (const std::exception& e) {
        if (under_way) under_way->over();
        if (f.have.empty()) throw;
        const auto* x = dynamic_cast<const Failure*>(&e);
        throw say("paperboat.msg.update-not-fetched", {{"package", f.manifest.name}, {"version", f.manifest.version}, {"error", e.what()}, {"was", f.have}}, x && x->code ? x->code : 1);
      }
    }
    for (const auto& f : order)
      for (const Addon& x : f.manifest.addons)
        if (x.kind == "app" && !f.have.empty()) before_app_changes(x.name);
    if (!updated.empty()) {
      going.emplace(with_needers(load_all().packages, updated));
      if (g_note) g_note->was = going->records, g_note->write();
    }
  }
  const auto was = [&](const std::string& package) -> const toml::table* {  // its record from before, if it went out
    if (going)
      for (const auto& r : going->records)
        if (name_of_package(r) == package) return &r;
    return nullptr;
  };
  try {
    if (going) {
      going->out(a);
      test_die("install-out");
    }
    std::vector<const FoundPackage*> todo;
    for (const auto& f : order) todo.push_back(&f);
    while (!todo.empty()) {
      auto next = todo.begin();
      if (going) {  // what is back may be what the next one needs
        put_back_ready(a, *going, order, done);
        next = std::ranges::find_if(todo, [](const FoundPackage* f) {
          return std::ranges::all_of(f->manifest.dependencies, [](const auto& d) { return package_record(d.first).has_value(); });
        });
        if (next == todo.end()) next = todo.begin();
      }
      const FoundPackage& f = **next;
      todo.erase(next);
      const bool from_index = !own || f.manifest.name != name;
      Cleanup stage;
      Args sub = from_index ? a : *own;
      if (from_index) {
        stage.p = stage_entry(f);
        sub.pos.clear();
        sub.opt["--from"] = stage.p.string();
      }
      sub.opt["again"] = again;
      if (f.manifest.name != name) sub.opt.erase("app_updates"), sub.opt.erase("ends");
      if (dry && f.manifest.name == name && !updates.empty()) sub.opt["updates"] = updates.dump(), sub.opt["blocked"] = json(breaks(order, load_all())).dump();
      sub.json_out = sub.json_out && (f.manifest.name == name || dry_json);
      std::optional<TakingOver> taking;  // an update takes over what the old version had taken over from you
      if (going && !f.have.empty()) taking.emplace(going->taken[f.manifest.name]);
      int got = 0;
      if (dry_json) {  // every plan read back, the package's printed last with its dependencies' in it
        std::ostringstream said;
        auto* const out = std::cout.rdbuf(said.rdbuf());
        try {
          got = package_install(sub);
        } catch (...) {
          std::cout.rdbuf(out);
          throw;
        }
        std::cout.rdbuf(out);
        // its JSON is what it printed last, from the last line that starts with { (anything before goes to stderr)
        const std::string text = said.str();
        std::size_t at = text.rfind("\n{");
        at = text.starts_with("{") && at == std::string::npos ? 0 : at == std::string::npos ? text.size()
                                                                                            : at + 1;
        json plan = json::parse(text.substr(at), nullptr, false);
        const bool asked = f.manifest.name == name;
        if (plan.is_discarded()) {  // none: what it said, as it said it
          (asked ? std::cout : std::cerr) << text;
        } else {
          std::cerr << text.substr(0, at);
          with_plans(plan, dep_plans);  // a dependency's own are in its plan already: dependencies come first
          if (asked) print_json(plan);
          else dep_plans[f.manifest.name] = std::move(plan);
        }
      } else if (f.manifest.name == name) {
        got = package_install(sub);
      } else {
        StdoutToStderr quiet;
        got = package_install(sub);
      }
      if (dry) {  // the plan only: nothing installed, so nothing recorded, and no write lock to record it under (#380)
        plan_code = std::max(plan_code, got);
        continue;
      }
      done.push_back(f.manifest.name);
      if (!from_index) continue;  // the last: its record says where it came from already
      const std::string hash = update::sha256_file(f.entry);
      State now = load_all();
      for (auto& r : now.packages)
        if (r["name"].value_or(std::string()) == f.manifest.name) {
          r.insert_or_assign("source", index_source(f));
          r.insert_or_assign("entry_sha256", hash);
          r.erase("commit");
        }
      save_all(now);
      remember_seen(f.index, f.manifest.name, f.manifest.version, hash);
      test_die("install-each");
    }
    if (going) {
      put_back_ready(a, *going, order, done);
      going->back(a);
      State now = load_all();  // a hub's package stays recorded from its hub (paperboat#259)
      for (auto& r : now.packages)
        if (const toml::table* old = was(name_of_package(r)); old && std::ranges::find(updated, name_of_package(r)) != updated.end())
          for (const char* k : {"hub", "hub_name", "hub_path"})
            if (const auto v = (*old)[k].value<std::string>()) r.insert_or_assign(k, *v);
      save_all(now);
    }
  } catch (const std::exception& e) {
    std::string undone;
    bool whole = !under_way || !under_way->left();
    for (auto d = done.rbegin(); d != done.rend(); ++d) {
      try {
        StdoutToStderr quiet;
        const auto rec = package_record(*d);
        const std::string at = rec ? (*rec)["version"].value_or(std::string()) : "";
        remove_package(a, *d, false);
        std::error_code ec;
        if (const toml::table* old = was(*d)) {  // the version it had comes back from its kept source
          if (at != (*old)["version"].value_or(std::string())) {
            fs::remove_all(kept_source(*d, at), ec);
            fs::remove_all(kept_source(*d, at).string() + "-addons", ec);
          }
        } else {
          fs::remove_all(packages_root() / "src" / *d, ec);
          undone += (undone.empty() ? "" : ", ") + *d;
        }
      } catch (const std::exception&) {
        whole = false;
      }
    }
    {
      StdoutToStderr quiet;
      put_back_apps(a, swaps);  // what an app of theirs had taken the place of
    }
    // after it: an app that was out for its update comes back with its package, and is none of this command's to remove
    if (going) {
      try {
        StdoutToStderr quiet;
        going->back(a);
      } catch (const std::exception& b) {
        std::cerr << "paperboat: " << b.what() << "\n";
        whole = false;
      }
      drop_put_aside(swaps);
    }
    if (under_way && whole && !app_still_aside()) under_way->over();
    const int code = dynamic_cast<const Failure*>(&e) ? dynamic_cast<const Failure*>(&e)->code : 1;
    throw undone.empty() ? Failure(e.what(), code == 0 ? 1 : code, dynamic_cast<const Failure*>(&e) ? dynamic_cast<const Failure*>(&e)->extra : json::object())
                         : say("paperboat.msg.install-undone", {{"error", e.what()}, {"undone", undone}}, code == 0 ? 1 : code);
  }
  std::error_code ec;
  for (const auto& f : order)
    if (!dry && !f.have.empty()) {
      fs::remove_all(kept_source(f.manifest.name, f.have), ec);
      fs::remove_all(kept_source(f.manifest.name, f.have).string() + "-addons", ec);
    }
  if (under_way) under_way->done();
  return plan_code;
}

std::vector<FoundPackage> needed_first(Args& a, const PackageManifest& p, const State& s, std::vector<LoadedIndex>& indexes) {
  std::vector<FoundPackage> order;
  bool read = false;
  for (const auto& [dep, range] : p.dependencies) {
    // here and fitting: nothing to do. Here and not one a plan updates: an app's says so here, require_dependencies the rest
    const auto have = std::ranges::find_if(s.packages, [&](const toml::table& r) { return name_of_package(r) == dep; });
    const bool here = have != s.packages.end();
    if (here) {
      if (fits((*have)["version"].value_or(std::string()), range)) continue;
      if (const std::string app = pinned_by(*have); !app.empty()) throw say("paperboat.msg.updates-with-app", {{"package", dep}, {"app", app_label(app)}}, 2);
      if (!updatable(*have, range)) continue;
    }
    if (!read) indexes = load_indexes(), read = true;
    std::vector<std::string> chain{p.name};
    try {
      plan_from_index(indexes, dep, range, a.has("--pre"), s, order, chain);
    } catch (const Failure& e) {
      if (here) throw;
      std::string unread;  // offline, say, with no copy of it yet: then that is why, not that nobody has it
      for (const auto& x : index_sources())
        if (std::ranges::none_of(indexes, [&](const LoadedIndex& li) { return li.source.name == x.name; })) unread += (unread.empty() ? "index " : ", ") + x.name;
      throw say("paperboat.msg.needs-package-nowhere", {{"package", p.name}, {"dep", dep}, {"range", range}, {"why", unread.empty() ? std::string(e.what()) : unread + " can't be read now"}}, e.code);
    }
  }
  bring_needers(order, indexes, s, a.has("--pre"), p.name);
  check_found(a, order, indexes);
  return order;
}

// The packages it needs, then the one of `own`, planned, said and put in as one.
int install_with_needed(Args& a, const PackageManifest& p, std::vector<FoundPackage> needed, const std::string& again, Args own) {
  require_dependencies(p, beside(load_all().packages, needed));  // those that are here must fit as well, before anything is fetched
  std::string names;
  for (const auto& f : needed) names += (names.empty() ? "" : &f == &needed.back() ? " and "
                                                                                   : ", ") +
                                        f.manifest.name + " " + (f.have.empty() ? "" : f.have + " → ") + f.manifest.version;
  needed.push_back({"", p, {}});
  refuse_stopped(needed, again, a.has("--replace"));
  std::cerr << "paperboat: " << said::words("paperboat.msg.needs-first", {{"package", p.name}, {"version", p.version}, {"needed", names}}) << "\n";
  const int code = install_in_order(a, needed, again, &own);
  if (code == 0) say_updated(a.json_out ? std::cerr : std::cout, needed, p.name);
  return code;
}

// `plan` with those of what it needs in it, each under its row; the exit code of them all.
int dry_run_with_needed(json& plan, const std::vector<FoundPackage>& needed, const std::string& again, const std::string& own) {
  if (const json updates = update_rows(needed); !updates.empty()) {
    plan["updates"] = updates;
    for (const auto& b : breaks(needed, load_all(), own)) plan["problems"].push_back(b), plan["ok"] = false;
  }
  std::map<std::string, json> dep_plans;
  bool ok = plan["ok"].get<bool>();
  for (const auto& f : needed) {
    json one = package_plan(f.manifest, again);
    with_plans(one, dep_plans);
    ok = ok && one["ok"].get<bool>();
    dep_plans[f.manifest.name] = std::move(one);
  }
  with_plans(plan, dep_plans);
  return ok ? 0 : 1;
}

// ── packages that come with an app (RFC §8, pb#258) ──

// The app a package's record says pins it (`by = "app:julix"`), else "".
std::string pinned_by(const toml::table& r) {
  const std::string by = r["by"].value_or(std::string());
  return by.starts_with("app:") ? by.substr(4) : "";
}
std::string app_label(const std::string& app) {
  try {
    return registry_entry(app)["label"].value_or(app);
  } catch (const std::exception&) {
    return app;
  }
}
json pins_of(const std::string& app) {
  try {
    return app_pins(registry_entry(app));
  } catch (const std::exception&) {  // an app no longer in the registry pins nothing
    return json::object();
  }
}

std::optional<toml::table> package_record(const std::string& name) {
  for (const auto& r : load_all().packages)
    if (r["name"].value_or(std::string()) == name) return r;
  return std::nullopt;
}

void set_pin(const std::string& name, const std::string& app, bool yours) {
  State s = load_all();
  for (auto& r : s.packages)
    if (r["name"].value_or(std::string()) == name) {
      if (app.empty()) r.erase("by");
      else r.insert_or_assign("by", "app:" + app);
      if (yours && !app.empty()) r.insert_or_assign("yours", true);
      else r.erase("yours");
    }
  save_all(s);
}

// An update in progress is written down before the old version goes (<home>/packages/updating/<name>.toml), so one cut
// short (killed, a power cut) is put right by the next package command, or reported by doctor (review of pb#278).
fs::path update_journal(const std::string& name) { return packages_root() / "updating" / (name + ".toml"); }
// The tests' stand-in for a slow install: PAPERBOAT_TEST_HOLD_AFTER=<step>:<file> writes <file>.held, then waits there until
// <file> is (60 s at most).
void test_hold(const std::string& step) {
  const char* v = std::getenv("PAPERBOAT_TEST_HOLD_AFTER");
  if (!v || !std::string_view(v).starts_with(step + ":")) return;
  const fs::path go = std::string(v).substr(step.size() + 1);
  std::ofstream(go.string() + ".held") << ::getpid() << "\n";  // a test sees it got here
  for (int i = 0; i < 1200 && !fs::exists(go); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

// The version that was installed, back from its kept source (never the network), with its own source and commit.
void restore_package(Args& a, const std::string& name, const std::string& version, const std::string& source, const std::string& commit) {
  Args back = a;
  back.pos.clear();
  back.opt = {{"--from", kept_source(name, version).string()}};
  back.json_out = false;
  {
    StdoutToStderr quiet;
    const Holding restoring(g_restoring);
    package_install(back);
  }
  State now = load_all();
  for (auto& r : now.packages)
    if (r["name"].value_or(std::string()) == name) {
      r.insert_or_assign("source", source);
      if (!commit.empty()) r.insert_or_assign("commit", commit);
    }
  save_all(now);
}

// A package you installed from a folder, a repository or a .pbpkg: an app's pin never moves it, nor removes it (review
// of pb#304). Only one from an index moves to the version the app pins.
bool stays_yours(const toml::table& r) {
  return (pinned_by(r).empty() || r["yours"].value_or(false)) && !r["source"].value_or(std::string()).starts_with("index:");
}

// What the app's pins need, one line each ("julixplot 0.4.1 comes with Julix, but isn't installed"); empty: all in place.
std::vector<std::string> pins_missing(const std::string& app) {
  std::vector<std::string> out;
  const json pins = pins_of(app);
  for (const auto& [name, version] : pins.items()) {
    const auto r = package_record(name);
    const std::string have = r ? (*r)["version"].value_or(std::string()) : "";
    if (!r) out.push_back(name + " " + version.get<std::string>() + " comes with " + app_label(app) + ", but isn't installed");
    else if (have != version.get<std::string>() && !stays_yours(*r)) out.push_back(name + " " + version.get<std::string>() + " comes with " + app_label(app) + ", but " + have + " is installed");
    else if (pinned_by(*r) != app) out.push_back(name + " " + have + " comes with " + app_label(app) + ", but isn't marked as its");
  }
  return out;
}

// Puts in the packages an app pins, each at its version, from the indexes through the resolve check, and marks them
// the app's. One you had installed stays yours too (`yours`): removing the app keeps it. One at another version moves
// to the pinned one (the app's pin wins), put back as it was when the pinned one can't install. A package it pinned
// before and pins no more goes, unless it is yours. What can't install is said, never failing the app: package
// doctor reports it and --fix tries again. Returns what it couldn't do.
// A package from an index to the version an app pins, as `package update` moves one: the exact version is found
// before anything goes, the move is written down (a cut-short one is put right by the next package command), and if
// the pinned version can't install, the one you had comes back from its kept source, never from the index.
void move_pin(Args& a, const toml::table& r, const std::string& version) {
  const std::string name = r["name"].value_or(std::string()), was = r["version"].value_or(std::string()),
                    source = r["source"].value_or(std::string()), commit = r["commit"].value_or(std::string());
  auto indexes = load_indexes();
  if (!find_in_indexes(indexes, name, version, true)) throw say("paperboat.msg.no-index-has", {{"package", name}, {"version", version}, {"was", was}});
  std::error_code ec;
  fs::create_directories(update_journal(name).parent_path());
  const PackageLock live(name);  // held while the move runs: refused while another command has it (pb#351)
  Needers needers(Needers::of(name));
  const auto journal = [&](const char* step) {
    std::ostringstream out;
    out << toml::table{{"name", name}, {"from", was}, {"to", version}, {"source", source}, {"commit", commit}, {"step", step}, {"needers", needers.note()}} << "\n";
    write_whole(update_journal(name), out.str());
  };
  journal("removing");
  in_update = true;
  const TakingOver taking(taken_over(name));
  try {
    needers.out(a);
  } catch (...) {
    needers.back(a);  // where it can't, the note stays and the next package command tries again
    in_update = false;
    fs::remove(update_journal(name), ec);
    throw;
  }
  remove_package(a, name, false);
  journal("installing");
  try {
    std::vector<std::string> chain;
    install_from_index(a, name + "@" + version, chain, indexes);
    needers.back(a);
  } catch (const std::exception& e) {
    std::string why = e.what();
    while (!why.empty() && std::isspace(static_cast<unsigned char>(why.back()))) why.pop_back();
    g_take_over = {};
    try {
      needers.out(a);  // those back already, for the new version
      if (package_record(name)) remove_package(a, name, false);
      restore_package(a, name, was, source, commit);
      State now = load_all();  // back as it was: the app's, or yours, as before
      for (auto& t : now.packages)
        if (t["name"].value_or(std::string()) == name)
          for (const char* key : {"by", "yours"}) {
            if (const auto* v = r.get(key)) {
              t.insert_or_assign(key, *v);
            } else {
              t.erase(key);
            }
          }
      save_all(now);
      needers.back(a);
      fs::remove_all(kept_source(name, version), ec);
      fs::remove_all(kept_source(name, version).string() + "-addons", ec);
    } catch (const std::exception& b) {
      in_update = false;
      throw say("paperboat.msg.update-not-restored", {{"package", name}, {"version", version}, {"error", why}, {"was", was}, {"why", b.what()}, {"kept", kept_source(name, was).string()}});
    }
    in_update = false;
    fs::remove(update_journal(name), ec);
    throw say("paperboat.msg.update-back", {{"error", why}, {"package", name}, {"was", was}});
  }
  in_update = false;
  fs::remove(update_journal(name), ec);
  fs::remove_all(kept_source(name, was), ec);
  fs::remove_all(kept_source(name, was).string() + "-addons", ec);
}

std::vector<std::string> sync_pins(Args& a, const std::string& app) {
  std::vector<std::string> failed;
  const json pins = pins_of(app);
  Args sub = a;
  sub.pos.clear();
  sub.opt.clear();
  sub.json_out = false;
  for (const auto& [name, v] : pins.items()) {
    const std::string version = v.get<std::string>();
    try {
      StdoutToStderr quiet;
      const auto r = package_record(name);
      const bool yours = r && (pinned_by(*r).empty() || (*r)["yours"].value_or(false));
      if (r && (*r)["version"].value_or(std::string()) != version && stays_yours(*r)) {
        std::cerr << "paperboat: " << name << " " << (*r)["version"].value_or(std::string()) << " is yours, from "
                  << (*r)["source"].value_or(std::string()) << ": it stays as it is (" << app_label(app) << " comes with " << version << ")\n";
      } else if (r && (*r)["version"].value_or(std::string()) != version) {
        move_pin(sub, *r, version);
      } else if (!r) {
        std::vector<std::string> chain;
        auto indexes = load_indexes();
        install_from_index(sub, name + "@" + version, chain, indexes);
      }
      set_pin(name, app, yours);
    } catch (const std::exception& e) {
      failed.push_back(name + " " + version + ": " + e.what());
      std::cerr << "paperboat: " << name << " " << version << " comes with " << app_label(app) << ", but couldn't be installed: " << e.what()
                << " · paperboat package doctor --fix tries again\n";
    }
  }
  for (const auto& r : load_all().packages)  // pinned before, not now
    if (const std::string name = r["name"].value_or(std::string()); pinned_by(r) == app && !pins.contains(name)) {
      if (r["yours"].value_or(false)) {
        set_pin(name, "", false);
        continue;
      }
      try {
        StdoutToStderr quiet;
        remove_package(sub, name, true);
      } catch (const std::exception& e) {
        set_pin(name, "", false);  // another package needs it: it stays, as yours
        std::cerr << "paperboat: " << name << " no longer comes with " << app_label(app) << " and stays: " << e.what() << "\n";
      }
    }
  return failed;
}

// The app goes, and the packages it brought with it: one you installed too, or one another package needs, stays.
void drop_pins(Args& a, const std::string& app, const json& keep) {
  Args sub = a;
  sub.pos.clear();
  sub.opt.clear();
  sub.json_out = false;
  for (const auto& r : load_all().packages) {
    if (pinned_by(r) != app) continue;
    const std::string name = r["name"].value_or(std::string());
    if (keep.contains(name)) continue;
    if (r["yours"].value_or(false)) {
      set_pin(name, "", false);
      continue;
    }
    try {
      StdoutToStderr quiet;
      remove_package(sub, name, true);
      std::error_code ec;
      fs::remove_all(packages_root() / "src" / name, ec);
    } catch (const std::exception& e) {
      set_pin(name, "", false);
      std::cerr << "paperboat: " << name << " came with " << app_label(app) << " and stays: " << e.what() << "\n";
    }
  }
}

int package_remove(Args& a) {
  heal_updates(a, true);
  for (const auto& d : adopt_release_apps(a, true))  // apps installed from their releases, on the first package command (P9)
    if (d.done) std::cerr << "paperboat: " << d.what << "\n";
  const std::string name = need_arg(a, "package");
  test_hold("remove");
  // one whose app is gone (an uninstall up to 0.20 left it behind) is yours to remove
  if (const auto r = package_record(name); r && !pinned_by(*r).empty() && !installed(pinned_by(*r)).is_null())
    throw say("paperboat.msg.comes-with-app", {{"package", name}, {"app", app_label(pinned_by(*r))}}, 2);
  std::vector<std::string> apps;  // the apps it brought: what comes with them goes with them, as `app uninstall` of any app
  for (const auto& r : load_state())
    if (r["kind"].value_or(std::string()) == "app" && owned_by(r, name)) apps.push_back(r["name"].value_or(std::string()));
  remove_package(a, name, true);
  std::error_code ec;
  fs::remove_all(packages_root() / "src" / name, ec);
  for (const auto& app : apps)
    if (installed(app).is_null()) drop_pins(a, app);
  if (a.json_out) return print_json({{"name", name}, {"removed", true}}), 0;
  std::cout << "removed " << name << "\n";
  return 0;
}

json heal_updates(Args& a, bool fix);
// Takes back what an install that was cut short had put in, as its note says: what it was adding, each package it brought,
// your own version of what it replaced, the apps that were there. What can't be is said and tried again by the next
// command that changes packages; it keeps nothing else from being done. True: all of it, and the note is gone.
bool take_back(Args& a, const InstallNote& n, std::vector<std::string>& left) {
  const auto str = [](const toml::table& r, const char* key) { return r[key].value_or(std::string()); };
  const auto kinds = declared_kinds();
  const auto handler = [&](const std::string& kind) {
    const auto k = std::ranges::find(kinds, kind, &KindHandler::kind);
    return k == kinds.end() ? nullptr : &*k;
  };
  const auto step = [&](const std::string& what, const std::function<void()>& run) {
    try {
      run();
    } catch (const std::exception& e) {
      left.push_back(what + ": " + e.what());
    }
  };
  const auto command = [&](const std::string& id, std::vector<std::string> pos) {
    Args sub = as_command(a, id, std::move(pos));
    if (a.has("--backend")) sub.opt["--backend"] = a.get("--backend");
    return sub;
  };
  const auto clear = [](const fs::path& folder) {
    std::error_code ec;
    fs::remove_all(folder, ec);
    if (ec) throw say("paperboat.msg.cant-remove", {{"path", folder.string()}, {"error", ec.message()}});
  };
  const auto pending = [&](const toml::table& r) { return owners_of(r).empty() && n.has(str(r, "pending_owner")); };

  StdoutToStderr quiet;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(paths::home() / "apps", ec))  // an app's copy, half made
    if (const std::string name = f.path().filename().string(); name.starts_with(".") && name.ends_with(".new")) step("app", [&] { clear(f.path()); });
  const auto rows = load_state();
  const bool in_record = std::ranges::any_of(rows, [&](const toml::table& r) { return same_addon(r, n.kind, n.adding) && (pending(r) || !owners_of(r).empty()); });
  if (const KindHandler* h = handler(n.kind); h && !n.adding.empty() && !in_record && !n.runtime)
    step(n.kind + " " + n.adding, [&] {
      std::string unread;
      const auto have = installed_by(*h, unread);
      if (!n.fresh || (h->via != "runtime" && h->via != "example" && h->via != "tool" && !(have && have->contains(n.adding)))) return;
      auto now = load_state();  // recorded as the package's, so that it goes as the others do
      now.push_back(toml::table{{"kind", n.kind}, {"name", n.adding}, {"owner", "loose"}, {"by", h->by}, {"pending_owner", n.name}});
      save_state(now);
    });
  else if (h && !n.adding.empty() && !in_record)
    step(n.kind + " " + n.adding, [&] {
      const auto had = std::ranges::find_if(n.had, [&](const std::string& x) { return spec(x).first == n.adding; });
      const bool by_version = with_packages(h->runtime).packages->scripts.contains("remove_version");
      const Args list = command("package.list", {});
      const json now = packages_quietly(list, "list", {h->runtime});
      for (const auto& p : now) {
        const std::string name = p["name"], at = listed_as(p);
        if (std::ranges::any_of(n.had, [&](const std::string& x) { return x == at || (!by_version && spec(x).first == name); })) continue;
        packages_quietly(list, "remove", {h->runtime, by_version ? at : name});
      }
      // another version of it was there: back, and its record never went
      if (had == n.had.end() || std::ranges::any_of(now, [&](const json& p) { return listed_as(p) == *had; })) return;
      Args back = list;
      back.opt["checked"] = "1";
      packages_quietly(back, "add", {h->runtime, *had});
    });

  const auto before = [&](const std::string& name) -> const toml::table* {  // one an update in it took out
    for (const auto& r : n.was)
      if (name_of_package(r) == name) return &r;
    return nullptr;
  };
  std::vector<std::string> gone = n.packages;
  if (!n.was.empty()) {  // what needs another goes first
    for (const auto& r : n.was)
      if (!n.has(name_of_package(r))) gone.push_back(name_of_package(r));
    std::vector<std::string> first;
    for (const auto& r : with_needers(load_all().packages, gone))
      if (std::ranges::find(gone, name_of_package(r)) != gone.end()) first.push_back(name_of_package(r));
    for (const auto& name : gone)
      if (std::ranges::find(first, name) == first.end()) first.push_back(name);
    gone = std::move(first);
  }
  for (const auto& name : gone) {
    const auto rec = package_record(name);
    const std::string at = rec ? (*rec)["version"].value_or(std::string()) : "";
    if (rec)
      step("package " + name, [&] {
        auto now = load_state();  // what is only its goes below, each by itself; the rest is another's too, or yours
        for (auto& r : now)
          if (const auto owners = owners_of(r); owners.size() == 1 && owners[0] == name && !r["yours"].value_or(false) && str(r, "state") != "pending")
            set_owners(r, {}), r.insert_or_assign("pending_owner", name);
        save_state(now);
        remove_package(a, name, false);
      });
    if (package_record(name)) continue;
    if (const toml::table* old = before(name); !old) {
      // a step's package was there before, or comes again: its kept source is what puts it back
      if (!n.step) fs::remove_all(packages_root() / "src" / name, ec);
    } else if (!at.empty() && at != (*old)["version"].value_or(std::string())) {  // the version it has comes back from its kept source
      fs::remove_all(kept_source(name, at), ec);
      fs::remove_all(kept_source(name, at).string() + "-addons", ec);
    }
  }
  const auto its = load_state();
  for (auto r = its.rbegin(); r != its.rend(); ++r) {  // last first: what takes a kind goes after what it took
    if (!pending(*r)) continue;
    const std::string kind = str(*r, "kind"), name = str(*r, "name");
    step(kind + " " + name, [&] {
      const KindHandler* h = handler(kind);
      if (h && h->via == "app")
        for (const auto& x : sessions_of(name)) stop_session(x);
      // the folder first, whose removal can be refused: its record stays while it is there, for the next try
      if (h && h->via == "app") clear(app_dir(name));
      if (h && h->via == "runtime") clear(paths::home() / "runtimes" / name);
      Args sub = command("addon.remove", {kind, name});
      addon_remove(sub);
    });
  }

  if (!n.apps.empty()) heal_updates(a, true);  // a package of the app's, killed on its way to another version, is whole first
  const std::size_t mark = g_app_swaps.size();
  for (const auto& x : n.apps)
    step("app " + x.app, [&] {
      if (!x.had) {  // new, and in no record while what comes with it went in; not one that a package has put in since
        if (std::ranges::any_of(load_state(), [&](const toml::table& r) { return same_addon(r, "app", x.app) && !pending(r); })) return;
        drop_pins(a, x.app);
        clear(app_dir(x.app));
        return remove_app(x.app);
      }
      if (!fs::exists(fs::symlink_status(put_aside(x.app), ec))) return;  // still in its place: never put aside
      clear(app_dir(x.app));
      g_app_swaps.push_back(x);
      put_back_apps(a, mark);
      if (fs::exists(fs::symlink_status(put_aside(x.app), ec))) throw say("paperboat.msg.app-in-place-failed", {{"app", x.app}, {"error", put_aside(x.app).string()}}, 1);
    });
  for (const auto& r : n.replaced) {
    const std::string kind = str(r, "kind"), name = str(r, "name"), version = str(r, "version");
    if (std::ranges::any_of(load_state(), [&](const toml::table& x) { return same_addon(x, kind, name) && !pending(x); })) continue;  // still there, or put in since
    step("your " + kind + " " + name + " " + version, [&] {
      if (const KindHandler* h = handler(kind); h && !h->runtime.empty()) {
        Args back = command("addon.add", {kind, name + "@" + version});
        back.opt["--name"] = name;
        addon_add(back);
      }
      auto now = load_state();
      std::erase_if(now, [&](const toml::table& x) { return same_addon(x, kind, name); });
      now.push_back(r);
      save_state(now);
    });
  }
  for (auto r = n.was.rbegin(); r != n.was.rend(); ++r)  // the needed first
    if (const std::string name = name_of_package(*r); !package_record(name)) step("package " + name, [&] { put_back(a, *r, {}); });
  if (!left.empty()) return false;
  fs::remove(n.at, ec);
  return true;
}

// Nothing printed while this lives is said: what finishes a cut-short update says only what it couldn't do.
struct Unsaid {
  std::ostringstream text;
  std::streambuf* const out = std::cout.rdbuf(text.rdbuf());
  std::streambuf* const err = std::cerr.rdbuf(text.rdbuf());
  Unsaid() = default;
  Unsaid(const Unsaid&) = delete;
  Unsaid& operator=(const Unsaid&) = delete;
  ~Unsaid() { std::cout.rdbuf(out), std::cerr.rdbuf(err); }
};

// Every install that was cut short, taken back by a command that changes packages, before it does anything itself. It
// holds the write lock, so the command that left a note here is gone. What it did is kept for `package doctor --fix`.
bool g_taking_back = false;
void take_back_installs(Args& a) {
  if (g_note || g_taking_back) return;
  const Holding taking(g_taking_back);
  for (const auto& f : install_notes()) {
    std::vector<std::string> left;
    json said = {{"what", ""}, {"fix", "do what it says; the next command that changes packages tries again"}};
    bool silent = false;
    try {
      const InstallNote n = InstallNote::read(f);
      std::optional<Unsaid> unsaid;
      if (n.step) unsaid.emplace();
      const bool whole = take_back(a, n, left);
      unsaid.reset();
      std::string why;
      for (const auto& x : left) why += "\n  " + x;
      said["what"] = whole ? said::words("paperboat.msg.install-taken-back", {{"package", n.name}, {"version", n.version}})
                           : said::words("paperboat.msg.install-not-taken-back", {{"package", n.name}, {"version", n.version}, {"why", why}});
      if (whole) said["fixed"] = true, silent = n.step;
    } catch (const std::exception& e) {  // the note itself, or the record
      said["what"] = said::words("paperboat.msg.install-not-taken-back", {{"package", f.stem().string()}, {"version", ""}, {"why", "\n  " + f.string() + ": " + e.what()}});
    }
    if (!silent) std::cerr << "paperboat: " << said["what"].get<std::string>() << "\n";
    g_taken_back.push_back(std::move(said));
  }
}

// The highest version tag of a repository (v1.2.3 or 1.2.3), or "". Pre-releases (1.2.0-beta.1) only with `pre`.
std::string newest_tag(const std::string& url, bool pre) {
  const auto r = remote_tags(url);
  if (!r.ok()) throw say("paperboat.msg.tags-unread", {{"url", url}, {"error", r.stderr_text}});
  std::string best;
  std::istringstream in(r.stdout_text);
  for (std::string line; std::getline(in, line);) {
    const auto at = line.find("refs/tags/");
    if (at == std::string::npos) continue;
    const std::string tag = line.substr(at + 10), v = tag.starts_with('v') ? tag.substr(1) : tag;
    if (!valid_version(v) || (!pre && v.find('-') != std::string::npos)) continue;
    if (best.empty() || compare_versions(v, best.starts_with('v') ? best.substr(1) : best) > 0) best = tag;
  }
  return best;
}

// The updates another command is in the middle of, by their journals. While one installs, its package is in no record.
struct RunningUpdate {
  std::string name, from, to, source;
};
std::vector<RunningUpdate> running_updates() {
  std::vector<RunningUpdate> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(packages_root() / "updating", ec)) {
    if (e.path().extension() != ".toml" || PackageLock(e.path().stem().string(), false).held) continue;  // none has it: cut short
    try {
      const toml::table j = toml::parse_file(e.path().string());
      const auto get = [&](const char* k) { return j[k].value_or(std::string()); };
      out.push_back({get("name"), get("from"), get("to"), get("source")});
    } catch (const std::exception&) {  // it finished meanwhile
    }
  }
  return out;
}

// What `package` took over from you that an app builds (TakeOver), but what you added again over the package's.
TakeOver taken_over(const std::string& package) {
  TakeOver out{package, {}};
  const auto kinds = declared_kinds();
  for (const auto& r : load_state()) {
    if (!r["yours"].value_or(false) || r["over"].value_or(false) || owners_of(r) != std::vector<std::string>{package}) continue;
    const std::string kind = r["kind"].value_or(std::string());
    if (std::ranges::count_if(kinds, [&](const KindHandler& k) { return k.kind == kind; }) != 1) continue;
    if (const KindHandler& h = the_handler(kinds, kind); h.via.empty() && h.runtime.empty() && !h.cli.empty())
      out.addons.insert(kind + "/" + r["name"].value_or(std::string()));
  }
  return out;
}

// What a transaction cut short left loose and nobody owns, of the packages in `ours`, is taken out again, whatever it is: a
// new version's add-on half in, or the old one's half removed (its handler killed part-way). What goes in after installs
// its own afresh, never taking one back as it was left (review of pb#278).
void remove_left_loose(Args& a, const std::set<std::string>& ours) {
  for (const auto& r : load_all().addons)
    if (ours.contains(r["pending_owner"].value_or(std::string())) && owners_of(r).empty()) {
      const std::string kind = r["kind"].value_or(std::string()), addon = r["name"].value_or(std::string());
      Args sub = a;
      sub.pos = {kind, addon};
      sub.opt = {};
      sub.json_out = false;
      try {
        addon_remove(sub);
      } catch (const std::exception& x) {  // its handler can't finish removing it: the record goes, the reinstall writes over it
        std::cerr << "paperboat: " << kind << " " << addon << " couldn't be removed (" << x.what() << "); it is installed again over it\n";
        State m = load_all();
        std::erase_if(m.addons, [&](const toml::table& t) { return same_addon(t, kind, addon); });
        save_all(m);
      }
    }
}

// An app folder swapped part way: the one set aside comes back, unless the new one is in and recorded.
void put_app_back(const Unfinished& u) {
  std::error_code ec;
  if (!fs::exists(fs::symlink_status(put_aside(u.app), ec))) return;
  const json i = installed(u.app);
  if (fs::exists(fs::symlink_status(app_dir(u.app), ec)) && (u.to.empty() || (!i.is_null() && i["version"] == u.to))) return drop_aside(u.app);
  fs::remove_all(app_dir(u.app), ec);
  fs::rename(put_aside(u.app), app_dir(u.app));
}

// The packages a command cut short had taken out, or was taking out: the one going out goes all the way, and each comes
// back as it was.
void put_back_out(Args& a, Unfinished& u) {
  if (u.out.empty()) return;
  Needers needers(u.out);
  for (const auto& [name, addons] : u.taken) needers.taken[name] = {name, addons};
  const Holding waiting(g_failures_wait);
  if (!u.installing) {
    needers.out(a);
    std::set<std::string> ours;
    for (const auto& r : u.out) ours.insert(name_of_package(r));
    remove_left_loose(a, ours);
    u.installing = true, u.write();
  }
  for (auto r = u.out.rbegin(); r != u.out.rend(); ++r) {  // the needed first
    const std::string name = name_of_package(*r), version = (*r)["version"].value_or(std::string());
    if (package_record(name)) continue;
    try {
      put_back(a, *r, needers.taken[name]);
    } catch (const std::exception& e) {
      throw std::runtime_error(name + " " + version + " couldn't be installed again (" + e.what() + "): paperboat package install --from " +
                               kept_source(name, version).string());
    }
  }
  State now = load_all();  // one whose restore was cut short once it was in is recorded as it was
  for (auto& x : now.packages)
    for (const auto& r : u.out)
      if (name_of_package(x) == name_of_package(r)) x = r;
  save_all(now);
  u.out.clear(), u.taken.clear(), u.installing = false, u.write();
}

// The rest of an app's update: its package's app in place, what went in for its old version installed again, and the
// packages that come with it. False: the app runs, so this waits.
bool finish_app_update(Args& a, const Unfinished& u, std::vector<std::string>& left) {
  const json i = installed(u.app);
  if (i.is_null() || !i["from"].get<std::string>().empty()) return true;
  const std::string package = app_package(u.app);
  const bool behind = !package.empty() && !app_behind_package(u.app, package).empty();
  if (!sessions_of(u.app).empty() && (behind || !stale_hosted(u.app).empty())) return false;
  if (behind) repair_app(a, u.app, package);
  if (!u.to.empty()) write_desktop_entry(u.app, registry_entry(u.app), false);
  try_waiting(a, false);
  const auto done = reinstall_hosted(a, stale_hosted(u.app));
  for (const auto& [st, why] : done.said)
    if (!why.empty()) left.push_back(hosted_not_reinstalled(st, why));
  left.insert(left.end(), done.others.begin(), done.others.end());
  for (const auto& what : sync_pins(a, u.app)) left.push_back(what);
  return true;
}

// What an app's update, or installing add-ons again, had still to do when it was cut short (Unfinished). What gets done
// isn't said, only what couldn't be. `fix` false only reports it, as `package doctor` does.
bool g_finishing = false, g_untried_only = false;  // a read of the apps tries what hasn't failed yet
json finish_unfinished(Args& a, bool fix) {
  json out = json::array();
  if (g_finishing || g_unfinished || g_note || g_taking_back) return out;
  std::vector<fs::path> notes;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(Unfinished::folder(), ec))
    if (f.path().extension() == ".toml") notes.push_back(f.path());
  std::ranges::sort(notes);
  const Holding busy(g_finishing);
  for (const auto& f : notes) {
    Unfinished u;
    try {
      u = Unfinished::read(f);
    } catch (const std::exception&) {  // it ended meanwhile
      continue;
    }
    if (u.running() || (g_untried_only && u.failed)) continue;
    const std::string what = u.app.empty() ? std::string("installing add-ons again was cut short") : "an update of " + app_label(u.app) + " was cut short";
    if (!fix) {
      out.push_back({{"what", what}, {"fix", "any package command finishes it (paperboat package list)"}});
      continue;
    }
    test_hold("finishing");  // a test opens the app meanwhile
    std::vector<std::string> left;
    bool later = false;
    g_unfinished = &u;  // what goes out from here on is written in the same note
    {
      const Unsaid unsaid;
      try {
        if (!u.app.empty()) put_app_back(u);
        put_back_out(a, u);
        if (!u.app.empty()) later = !finish_app_update(a, u, left);
      } catch (const std::exception& e) {
        left.push_back(e.what());
      }
    }
    g_unfinished = nullptr;
    for (const auto& x : left) std::cerr << "paperboat: " << what << ", and couldn't be finished: " << x << "\n";
    if (!u.out.empty()) u.failed = true, u.write();
    if (!u.out.empty() || later) continue;  // tried again by the next package command
    fs::remove(f, ec);
    out.push_back({{"what", what}, {"fixed", true}});
  }
  return out;
}

// What `app open` is about to spend its time on, minutes with a toolkit that has a Julia half, so that whoever opens an
// app reads why it isn't there yet. "": nothing to finish.
bool g_say_finishing = false;
std::string finishing_line() {
  std::error_code ec;
  bool addons = false;
  for (const auto& f : fs::directory_iterator(Unfinished::folder(), ec)) try {
      const Unfinished u = Unfinished::read(f.path());
      if (u.running() || u.failed) continue;
      if (!u.app.empty()) return "Finishing the update of " + app_label(u.app) + "…";
      addons = true;
    } catch (const std::exception&) {  // it ended meanwhile
    }
  for (const auto& f : fs::directory_iterator(packages_root() / "updating", ec)) try {
      const std::string name = f.path().stem().string();
      if (f.path().extension() != ".toml" || !PackageLock(name, false).held) continue;  // its update still runs
      if (!toml::parse_file(f.path().string())["failed"].value_or(false)) return "Finishing the update of " + name + "…";
    } catch (const std::exception&) {
    }
  return addons ? "Finishing the add-ons' install" : "";
}

// The notes of `app`'s updates that another command wrote: under way, cut short, or failed (Unfinished).
std::vector<Unfinished> updates_of(const std::string& app) {
  std::vector<Unfinished> out;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(Unfinished::folder(), ec)) try {
      if (f.path().extension() != ".toml") continue;
      if (Unfinished u = Unfinished::read(f.path()); u.app == app && !(u.pid == ::getpid() && u.boot == paths::boot_id())) out.push_back(std::move(u));
    } catch (const std::exception&) {  // it ended meanwhile
    }
  return out;
}

// An app opened while it is being updated, or while an update of it that was cut short is being finished, opens when
// that is done (paperboat#1305): every open goes through here, so whatever opens an app after updating it waits the same
// way. One cut short that nobody is on is finished here. Returns the sentence about what the finishing couldn't bring
// back, said already, or "".
std::string wait_for_update(Args& a, const std::string& app) {
  if (!may_be_cut_short()) return "";
  const bool under_way = !updates_of(app).empty();
  std::vector<Unfinished> notes;
  for (bool said = false;; std::this_thread::sleep_for(std::chrono::milliseconds(200))) {
    // whoever else holds the write lock may be the one finishing it, as the Launcher's `app list` does
    const bool busy = writes_held() == 0 && TryLock(write_lock_file()).fd < 0;
    if (!busy) heal_on_the_way(a, true, !said);
    notes = updates_of(app);
    if (std::ranges::none_of(notes, [&](const Unfinished& u) { return u.running() || (busy && !u.failed); })) break;
    if (!said) std::cerr << "Finishing the update of " << app_label(app) << "…" << std::endl;
    said = true;
  }
  // a note that hasn't failed is put off: the app runs already, and its parts go in once it is closed
  if (!under_way || std::ranges::any_of(notes, [](const Unfinished& u) { return !u.failed; })) return "";
  std::set<std::string> gone;
  for (const auto& u : notes)
    for (const auto& r : u.out)
      if (!package_record(name_of_package(r))) gone.insert(name_of_package(r));
  for (const auto& s : stale_hosted(app)) gone.insert(s.name);
  if (gone.empty()) return "";
  std::string what;
  for (std::size_t i = 0; const auto& name : gone) {
    what += (i == 0 ? "" : i + 1 == gone.size() ? " and "
                                                : ", ") +
            name;
    ++i;
  }
  const std::string sentence = said::words("paperboat.msg.app-opens-without", {{"app", app_label(app)}, {"what", what}});
  std::cerr << "paperboat: " << sentence << "\n";
  return sentence;
}

// Every update cut short: finished (the new version is in), forgotten (the old one is still in) or undone (neither:
// the old one back). `fix` false only reports them, as `package doctor` does.
json heal_updates(Args& a, bool fix) {
  json out = json::array();
  if (in_update) return out;
  // a heal writes, so it holds the write lock (NEW-3); a command that only reads and heals on the way (package list) only
  // tries it: held by another command, the journals are left be and only said
  std::optional<WriteLock> writing;
  if (fix && !(writing.emplace(command_words(a), false), writing->held)) fix = false;
  if (fix && g_say_finishing) {
    g_say_finishing = false;  // once
    if (const std::string line = finishing_line(); !line.empty()) std::cerr << line << "\n";
  }
  // a kill in an update's own install leaves that note too: taken back before the journal is read
  if (fix && std::ranges::any_of(installs_cut_short(), &InstallNote::step)) take_back_installs(a);
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(packages_root() / "updating", ec)) {
    if (e.path().extension() != ".toml") continue;  // a journal half written is the step before it: nothing was done yet
    const PackageLock dead(e.path().stem().string(), false);
    if (!dead.held) continue;  // its update is still running (pb#342)
    if (!fs::exists(e.path())) continue;  // it finished while this one waited
    toml::table j;
    try {
      j = toml::parse_file(e.path().string());
    } catch (const std::exception&) {
      continue;
    }
    const std::string name = j["name"].value_or(std::string()), from = j["from"].value_or(std::string()), to = j["to"].value_or(std::string()),
                      step = j["step"].value_or(std::string("removing"));
    const std::string what = "an update of " + name + " " + from + " → " + to + " was cut short";
    if (g_untried_only && j["failed"].value_or(false)) continue;
    if (!fix) {
      out.push_back({{"what", what}, {"fix", "any package command puts it right (paperboat package list)"}});
      continue;
    }
    const State s = load_all();
    const auto rec = std::ranges::find_if(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == name; });
    const std::string have = rec == s.packages.end() ? "" : (*rec)["version"].value_or(std::string());
    std::vector<toml::table> needing;  // what needed it, taken out for the update
    if (const auto* rows = j["needers"].as_array())
      for (const auto& x : *rows)
        if (const auto* t = x.as_table()) needing.push_back(*t);
    try {
      Needers needers(needing);
      in_update = true;
      if (have == to && needers.all_in()) {  // the new version is in: the update had finished all but its tidying
        fs::remove_all(kept_source(name, from), ec);
        fs::remove_all(kept_source(name, from).string() + "-addons", ec);
      } else {
        const Unsaid unsaid;
        // the old version partly or wholly removed, or the new one partly installed: what the old one had, back whole
        const PackageManifest old = package_from(kept_source(name, from).string());
        {
          StdoutToStderr quiet;
          needers.out(a);  // finish theirs too, and take out those back already
          if (!have.empty()) remove_package(a, name, false);  // finish the removal it was in the middle of
          std::set<std::string> ours{name};
          for (const auto& r : needing) ours.insert(name_of_package(r));
          remove_left_loose(a, ours);
        }
        restore_package(a, name, from, j["source"].value_or(std::string()), j["commit"].value_or(std::string()));
        // never said to be whole until the record agrees: every add-on the old version installs (or waits for) is its
        const json plan = package_plan(old);
        const State now = load_all();
        for (std::size_t i = 0; i < old.addons.size(); ++i) {
          const std::string st = plan["addons"][i]["state"];
          if (st == "skipped" || st == "unlicensed" || st == "unsupported" || st == "no-build" || st == "conflict") continue;
          const auto& x = old.addons[i];
          if (std::ranges::none_of(now.addons, [&](const toml::table& r) {
                return r["kind"].value_or(std::string()) == x.kind && r["name"].value_or(std::string()) == x.name && owned_by(r, name);
              }))
            throw say("paperboat.msg.addon-not-package", {{"kind", x.kind}, {"name", x.name}, {"package", name}});
        }
        needers.back(a);
      }
      in_update = false;
      fs::remove(e.path(), ec);
      out.push_back({{"what", what}, {"fixed", true}});
    } catch (const std::exception& x) {
      in_update = false;
      j.insert_or_assign("failed", true);
      std::ostringstream again;
      again << j << "\n";
      write_whole(e.path(), again.str());
      std::cerr << "paperboat: " << what << " (while " << step << "), and " << name << " " << from << " isn't whole again yet (" << x.what()
                << "): it is tried again by the next package command, or paperboat package install --from " << kept_source(name, from).string() << "\n";
    }
  }
  for (auto& x : finish_unfinished(a, fix)) out.push_back(std::move(x));
  return out;
}

// Whether something may be left of a command that was cut short: what a read looks at before it heals on the way.
bool may_be_cut_short() {
  std::error_code ec;
  for (const char* folder : {"updating", "unfinished", "installing"})
    for (const auto& f : fs::directory_iterator(packages_root() / folder, ec))
      if (f.path().extension() == ".toml") return true;
  return false;
}

// A read heals on the way. An install of its own that was cut short waits for a command that changes packages; the note of
// an update's step doesn't. `untried_only`: a read of the apps, asked for over and over, leaves what failed once.
void heal_on_the_way(Args& a, bool untried_only, bool say) {
  const Holding once(g_untried_only), said(g_say_finishing);
  g_untried_only = untried_only, g_say_finishing = say;
  heal_updates(a, std::ranges::all_of(installs_cut_short(), &InstallNote::step));
}

// What installing `next` over the installed `name` would download, downloaded and checked while the old version is still
// there: its add-ons that nothing else keeps (yours, or another package's) go with the old one and come in again.
void fetch_ahead(const PackageManifest& next, const json& plan, const std::string& name) {
  const auto rows = load_state();
  for (std::size_t i = 0; i < next.addons.size(); ++i) {
    const Addon& x = next.addons[i];
    const json& step = plan["addons"][i];
    const std::string state = step["state"].get<std::string>();
    const bool kept = !g_take_over.has(next.name, x.kind, x.name) && std::ranges::any_of(rows, [&](const toml::table& r) {
      return same_addon(r, x.kind, x.name) && (!owned_by(r, name) || owners_of(r).size() > 1 || r["yours"].value_or(false));
    });
    if (state != "replace" && (kept || (state != "install" && state != "share" && state != "adopt"))) continue;
    const bool by_runtime = !step["handler"].is_null() && step["handler"]["by"].get<std::string>().starts_with("runtime ");
    if (x.source.type == "url") {
      in_subdir(fetch_archive(x.source.url, x.source.sha256).string(), x.source.subdir, "archive");
    } else if (x.source.type == "git" && !(by_runtime && x.source.subdir.empty())) {  // a whole repository the runtime fetches itself
      Cleanup stage;
      in_subdir(package_git_addon(next, x, stage.p).first, x.source.subdir);
    }
    if (!x.plugin.url.empty()) fetch_plugin(x.plugin.url, x.plugin.sha256);
  }
}

// `package update [<package>…] [--pre] [--dry-run]`: each installed package to the newer version where it came from (a
// folder's manifest, a repository's highest version tag, pre-releases only with --pre; a .pbpkg doesn't update).
// Nothing is removed before the newer version is planned, every package that needs this one takes its version, what it
// needs is installed, what it installs is downloaded and checked, and the update is written down. Then the old one goes
// and the new one comes in; if that fails, the old one is put back from its kept source.
int package_update(Args& a) {
  refuse_update_version(a);
  heal_updates(a, true);
  for (const auto& d : adopt_release_apps(a, true))  // apps installed from their releases, on the first package command (P9)
    if (d.done) std::cerr << "paperboat: " << d.what << "\n";
  std::vector<std::string> names = a.pos;
  bool some = false;  // a package is installed, whoever's
  {
    const State first = load_all();
    some = !first.packages.empty();
    if (names.empty()) {  // every package, but those that come with an app: they update with it
      for (const auto& r : first.packages)
        if (pinned_by(r).empty()) names.push_back(r["name"].value_or(std::string()));
      for (const auto& u : running_updates())  // one being updated may be in no record: a dry run says so below
        if (std::ranges::find(names, u.name) == names.end()) names.push_back(u.name);
    }
    for (const auto& r : first.packages)
      if (const std::string app = pinned_by(r); !app.empty() && std::ranges::find(a.pos, r["name"].value_or(std::string())) != a.pos.end())
        throw say("paperboat.msg.updates-with-app", {{"package", r["name"].value_or(std::string())}, {"app", app_label(app)}}, 2);
  }
  if (names.empty() && !a.json_out)
    std::cout << (some ? "nothing to update here: every package came with an app, and updates with it (paperboat app update <app>)\n"
                       : "no package to update: none is installed\n");
  json done = json::array();
  std::set<std::string> brought;  // updated already, with another
  for (const auto& name : names) {
    if (brought.contains(name)) continue;
    // held for this package's whole update, and taken before its record is read: another command's update or remove
    // of it is refused, never read half done (pb#351, pb#352). Updating every package, one being updated is said and left.
    std::optional<PackageLock> live;
    try {
      live.emplace(name);
    } catch (const Failure& e) {
      if (!a.pos.empty()) throw;
      std::cerr << "paperboat: " << e.what() << "\n";
      continue;
    }
    const State s = load_all();
    const auto rec = std::ranges::find_if(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == name; });
    if (rec == s.packages.end()) throw say("paperboat.msg.no-installed-package", {{"package", name}}, 2);
    const std::string source = (*rec)["source"].value_or(std::string()), version = (*rec)["version"].value_or(std::string()),
                      commit = (*rec)["commit"].value_or(std::string());
    std::error_code ec;
    std::string from, fetched_commit;
    std::optional<PackageManifest> next;
    Cleanup stage;
    if (source.ends_with(".pbpkg")) {
      // two steps: a package isn't installed over the one you have
      std::cout << name << " " << version << ": a .pbpkg doesn't update · for a new file: paperboat package remove " << name
                << ", then paperboat package install --from <file>\n";
      continue;
    }
    std::optional<FoundPackage> from_index;
    std::optional<PackageManifest> waiting;  // the index's newer version that waits for a newer Paperboat
    if (const std::string why = rewritten(source, name, version); !why.empty()) std::cerr << "paperboat: " << why << "\n";
    if (source.starts_with("index:")) {  // "index:<index> <name>@<version>": the newest there
      const std::string idx = source.substr(6, source.find(' ') - 6);
      auto indexes = load_indexes();
      std::erase_if(indexes, [&](const LoadedIndex& li) { return li.source.name != idx; });
      if (indexes.empty()) throw say("paperboat.msg.index-gone", {{"package", name}, {"index", idx}}, 2);
      from_index = find_in_indexes(indexes, name, "", a.has("--pre"));
      // what waits for a newer Paperboat, past what you have and what would be taken: said, never tried
      const bool too_old = from_index && !paperboat::needed(PAPERBOAT_VERSION, from_index->manifest.paperboat).empty();
      const bool stays = !from_index || too_old || compare_versions(from_index->manifest.version, version) <= 0;
      json newer = nullptr;  // one that waits for a newer app here
      if (const LoadedIndex* li = owner_of(indexes, name)) {
        if (const PackageManifest* h = li->index.held(name, stays ? version : from_index->manifest.version, PAPERBOAT_VERSION)) waiting = *h;
        KindsOnce kinds;
        newer = newer_for_a_newer_app(*li, name, stays ? version : from_index->manifest.version, kinds);
      }
      if (!newer.is_null() && !a.has("caller-says")) (a.json_out ? std::cerr : std::cout) << newer["words"].get<std::string>() << "\n";
      if (stays) {
        if (!a.has("caller-says")) {  // `app update` says it itself, with the app
          if (const auto gone = departure(indexes.front().index, name, s)) (a.json_out ? std::cerr : std::cout) << gone->words << "\n";
          else if (waiting) std::cout << waits_words(*waiting) << "\n";
          else if (newer.is_null()) std::cout << name << " " << version << " is the newest\n";
        }
        continue;
      }
      stage.p = stage_entry(*from_index);
      from = stage.p.string(), next = from_index->manifest;
    } else if (fs::is_directory(source, ec)) {
      from = source, next = package_from(source);
    } else {
      const auto [url, tag] = git_tag(source);
      const std::string newest = newest_tag(url, a.has("--pre"));
      if (newest.empty() || newest == tag) {
        if (!a.has("caller-says")) std::cout << name << " " << version << " is the newest\n";
        continue;
      }
      stage.p = paths::home() / "cache" / "packages" / ("update-" + std::to_string(::getpid()));
      fetched_commit = fetch_git(url, newest, stage.p);
      refuse_links_out(stage.p, "repository");
      from = url + "@" + newest, next = package_from(stage.p.string());
    }
    if (compare_versions(next->version, version) <= 0) {
      if (!a.has("caller-says")) std::cout << name << " " << version << " is the newest\n";
      continue;
    }
    if (next->name != name) throw say("paperboat.msg.package-renamed", {{"source", from}, {"name", next->name}, {"package", name}}, 2);
    if (const std::string stays = app_newer_than(*next); !stays.empty()) {
      (a.json_out ? std::cerr : std::cout) << stays << "\n";
      continue;
    }
    // what the newer version needs that isn't here, or is here and too old: in the same step
    std::vector<LoadedIndex> needs_from;
    std::vector<FoundPackage> needed;
    std::optional<Failure> unmet;  // what it needs that can't be had, or doesn't fit
    try {
      needed = needed_first(a, *next, s, needs_from);
      require_dependencies(*next, beside(s.packages, needed));
    } catch (const Failure& e) {
      unmet = e;
    }
    const bool left = std::ranges::any_of(s.packages, [&](const toml::table& r) {
      const auto* d = r["dependencies"].as_table();
      return d && d->contains(name) && !fits(next->version, (*d)[name].value_or(std::string()));
    });
    if (left && !unmet) {  // one that needs it and doesn't take the newer version comes along, where it has one that does
      if (needs_from.empty()) needs_from = load_indexes();
      std::vector<FoundPackage> order = needed;
      order.push_back(from_index ? *from_index : FoundPackage{"", *next, {}});
      order.back().have = version;
      bring_needers(order, needs_from, s, a.has("--pre"), name);
      order.pop_back();  // itself
      if (order.size() > needed.size()) check_found(a, {order.begin() + static_cast<std::ptrdiff_t>(needed.size()), order.end()}, needs_from);
      needed = std::move(order);
    }
    for (const auto& r : s.packages)
      if (const auto* d = r["dependencies"].as_table(); d && d->contains(name) && std::ranges::none_of(needed, [&](const FoundPackage& f) { return f.manifest.name == name_of_package(r); }))
        if (const std::string range = (*d)[name].value_or(std::string()); !fits(next->version, range))
          throw say("paperboat.msg.update-doesnt-fit", {{"needer", r["name"].value_or(std::string())}, {"package", name}, {"range", range}, {"next", next->version}, {"version", version}}, 2);
    const TakingOver taking(taken_over(name));
    const std::string again = "paperboat package update " + name;
    json plan = package_plan(*next, again);
    if (a.has("--dry-run")) {
      if (unmet) plan["problems"].push_back(unmet->what()), plan["ok"] = false;
      dry_run_with_needed(plan, needed, again, name);
      done.push_back({{"name", name}, {"from", version}, {"to", next->version}, {"plan", plan}});
      if (!a.json_out) {
        for (const auto& u : plan.value("updates", json::array())) std::cout << update_line(u) << "\n";
        for (const auto& f : needed)
          if (f.have.empty()) std::cout << "needs package " << f.manifest.name << ": " << f.manifest.version << " goes in first\n";
        std::cout << name << " " << version << " → " << next->version << ": the plan (a dry run)\n";
        for (const auto& x : plan["addons"])
          std::cout << "  " << x["kind"].get<std::string>() << " " << x["name"].get<std::string>() << ": " << x["state"].get<std::string>() << "\n";
        if (waiting) std::cout << waits_words(*waiting) << "\n";
        for (const auto& pr : plan["problems"]) std::cerr << "problem: " << pr.get<std::string>() << "\n";
      }
      continue;
    }
    if (!plan["ok"].get<bool>()) {
      std::string why;
      for (const auto& pr : plan["problems"]) why += "\n  " + pr.get<std::string>();
      throw say("paperboat.msg.update-cant-install", {{"package", name}, {"next", next->version}, {"version", version}, {"why", why}});
    }
    if (unmet) throw *unmet;
    toml::table from_hub;  // a hub's package stays recorded from its hub (paperboat#259)
    for (const char* k : {"hub", "hub_name", "hub_path"})
      if (const auto v = (*rec)[k].value<std::string>()) from_hub.insert(k, *v);
    const auto keep_hub = [&] {
      if (from_hub.empty()) return;
      State now = load_all();
      for (auto& r : now.packages)
        if (r["name"].value_or(std::string()) == name)
          for (const auto& [k, v] : from_hub) r.insert_or_assign(k, v);
      save_all(now);
    };
    const auto updated = [&] {
      done.push_back({{"name", name}, {"from", version}, {"to", next->version}});
      if (!a.json_out) {
        std::cout << "updated " << name << " " << version << " → " << next->version << "\n";
        for (const auto& x : next->addons)
          if (g_take_over.has(name, x.kind, x.name)) std::cout << "  " << x.kind << " " << x.name << " (the package's, in place of the one you added)\n";
      }
      if (waiting && !a.has("caller-says")) (a.json_out ? std::cerr : std::cout) << waits_words(*waiting) << "\n";
      say_if_nothing_works(a.json_out ? std::cerr : std::cout, name);
    };
    Args sub = a;
    sub.pos.clear();
    sub.opt = {{"--from", from}};
    if (!fetched_commit.empty()) sub.opt["fetched"] = stage.p.string(), sub.opt["fetched-commit"] = fetched_commit;
    sub.json_out = false;
    if (!needed.empty()) {  // them and it as one: all of it, or everything as it was
      std::vector<FoundPackage> order = needed;
      order.push_back(from_index ? *from_index : FoundPackage{"", *next, {}, "", ""});
      order.back().have = version;
      if (const auto stops = stopped_by(order, again); !stops.empty()) {
        std::string why;
        for (const auto& stop : stops) why += "\n  " + stop;
        throw say("paperboat.msg.update-cant-install", {{"package", name}, {"next", next->version}, {"version", version}, {"why", why}});
      }
      Args whole = a;
      whole.pos.clear();
      whole.json_out = false;
      try {
        StdoutToStderr quiet;
        install_in_order(whole, order, again, from_index ? nullptr : &sub);
      } catch (const std::exception& e) {
        throw say("paperboat.msg.update-failed-back", {{"package", name}, {"version", next->version}, {"error", e.what()}, {"was", version}});
      }
      keep_hub();
      for (const auto& f : needed)
        if (!f.have.empty()) brought.insert(f.manifest.name);
      say_updated(a.json_out ? std::cerr : std::cout, needed, name);
      updated();
      continue;
    }
    Needers needers(Needers::of(name));
    try {
      StdoutToStderr quiet;
      fetch_ahead(*next, plan, name);
    } catch (const std::exception& e) {
      const auto* f = dynamic_cast<const Failure*>(&e);
      throw say("paperboat.msg.update-not-fetched", {{"package", name}, {"version", next->version}, {"error", e.what()}, {"was", version}}, f && f->code ? f->code : 1);
    }
    for (const Addon& x : next->addons)
      if (x.kind == "app") before_app_changes(x.name);  // here, so one kept open stops the update before it starts
    fs::create_directories(update_journal(name).parent_path());
    const auto journal = [&](const char* step) {  // written whole before each step, so a cut-short update says where it stopped
      std::ostringstream out;
      out << toml::table{{"name", name}, {"from", version}, {"to", next->version}, {"source", source}, {"commit", commit}, {"step", step}, {"needers", needers.note()}} << "\n";
      write_whole(update_journal(name), out.str());
    };
    journal("removing");
    test_hold("update-removing");
    in_update = true;
    try {
      needers.out(a);
    } catch (...) {
      needers.back(a);  // where it can't, the note stays and the next package command tries again
      in_update = false;
      fs::remove(update_journal(name), ec);
      throw;
    }
    {
      StdoutToStderr quiet;
      remove_package(a, name, false);
    }
    journal("installing");
    if (const char* die = std::getenv("PAPERBOAT_TEST_DIE_AFTER"); die && std::string(die) == "update-remove") std::_Exit(137);  // the tests' kill
    test_hold("update-remove");
    try {
      StdoutToStderr quiet;
      package_install(sub);
      test_die("update-installed");
      needers.back(a);
    } catch (const std::exception& e) {
      g_take_over = {};  // the version you had comes back with yours as it was
      try {
        needers.out(a);  // those back already, for the new version
        StdoutToStderr quiet;
        if (package_record(name)) remove_package(a, name, false);
        restore_package(a, name, version, source, commit);
        needers.back(a);
        fs::remove_all(kept_source(name, next->version), ec);
        fs::remove_all(kept_source(name, next->version).string() + "-addons", ec);
      } catch (const std::exception& b) {
        in_update = false;
        throw say("paperboat.msg.update-not-restored", {{"package", name}, {"version", next->version}, {"error", e.what()}, {"was", version}, {"why", b.what()}, {"kept", kept_source(name, version).string()}});
      }
      in_update = false;
      fs::remove(update_journal(name), ec);
      keep_hub();
      throw say("paperboat.msg.update-failed-back", {{"package", name}, {"version", next->version}, {"error", e.what()}, {"was", version}});
    }
    keep_hub();
    if (from_index) {  // recorded as from its index, as installing by name does
      State now = load_all();
      for (auto& r : now.packages)
        if (r["name"].value_or(std::string()) == name) {
          r.insert_or_assign("source", index_source(*from_index)), r.erase("commit");
          r.insert_or_assign("entry_sha256", update::sha256_file(from_index->entry));
        }
      save_all(now);
      remember_seen(from_index->index, name, next->version, update::sha256_file(from_index->entry));
    }
    in_update = false;
    fs::remove(update_journal(name), ec);
    fs::remove_all(kept_source(name, version), ec);
    fs::remove_all(kept_source(name, version).string() + "-addons", ec);
    updated();
  }
  if (a.json_out) print_json(done);
  return 0;
}

// `package list` with no runtime: the packages installed.
int package_list_installed(Args& a) {
  heal_on_the_way(a);
  const State s = load_all();
  json out = json::array();
  for (const auto& r : s.packages) out.push_back(package_row(s, r));
  for (const auto& u : running_updates()) {
    auto row = std::find_if(out.begin(), out.end(), [&](const json& r) { return r["name"] == u.name; });
    if (row == out.end()) {  // taken out, and the new version isn't in yet
      out.push_back(package_row(s, toml::table{{"name", u.name}, {"version", u.from}, {"source", u.source}}));
      row = out.end() - 1;
    }
    (*row)["updating"] = u.to;
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "No packages installed · paperboat package install --from <folder>|<git url>\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& r : out)
    rows.push_back({r["name"], r["version"].get<std::string>() + (r.contains("updating") ? " → " + r["updating"].get<std::string>() + ", updating now" : ""), r.contains("waits_for") ? "waits for " + r["waits_for"].get<std::string>() : std::to_string(r["addons"].get<int>()),
                    r["hub"].is_string() ? "from hub " + r["hub"].get<std::string>() : r["source"].get<std::string>()});
  print_table({"PACKAGE", "VERSION", "APP PACKAGES", "FROM"}, rows);
  for (const auto& r : out)
    for (const auto& y : r.value("yours", json::array()))
      std::cout << y["name"].get<std::string>() << " here is the one you added (" << y["version"].get<std::string>() << "), not "
                << r["name"].get<std::string>() << "'s " << y["comes"].get<std::string>() << ": paperboat addon remove "
                << shell_word(y["kind"].get<std::string>()) << " " << shell_word(y["name"].get<std::string>()) << "\n";
  return 0;
}

// The one app or runtime that takes a waiting add-on of `kind` now, or none: nothing declares it yet, two do, or a
// runtime with no user scope (it can't take it).
const KindHandler* taker_now(const std::vector<KindHandler>& kinds, const std::string& kind) {
  if (std::ranges::count_if(kinds, [&](const KindHandler& k) { return k.kind == kind; }) != 1) return nullptr;
  const KindHandler& h = the_handler(kinds, kind);
  if (!h.runtime.empty() && h.scope != "user") return nullptr;
  return &h;
}

// Add-ons waiting for their kind (pb#255): each whose kind now has one installer (a newly installed app, or runtime)
// goes in through `addon add`, as its package would have put it, and becomes that package's. One that fails keeps waiting
// and says why, and its record keeps why (`failed`), so doctor says it and its --fix tries it again (pb#444: a toolkit
// whose plugin couldn't build waited for good); it never fails what installed the app.
// The folder of a package's add-on in the copy kept of a package that has it, for a record whose source is no folder: a
// package file's never is, it was unpacked for its install alone. None where no copy has it.
fs::path kept_part(const std::string& kind, const std::string& name, const std::vector<std::string>& owners) {
  for (const auto& owner : owners) {
    const auto package = package_record(owner);
    if (!package) continue;
    const fs::path kept = kept_source(owner, (*package)["version"].value_or(std::string()));
    std::error_code ec;
    if (!fs::is_regular_file(kept / "paperboat-package.toml", ec)) continue;
    for (const auto& x : package_from((kept / "paperboat-package.toml").string()).addons)
      if (x.kind == kind && x.name == name && x.source.type == "path") return kept / x.source.path;
  }
  return {};
}

// Installs a package's app package from where the package has it (`r`: as a waiting record keeps it), then records it
// as `owners`'. Throws when it can't, with nothing recorded.
void install_from(Args& a, const KindHandler& h, const toml::table& r, const std::vector<std::string>& owners) {
  const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string());
  const auto* from = r["from"].as_table();
  const auto get = [&](const char* k) { return from ? (*from)[k].value_or(std::string()) : std::string(); };
  Cleanup package_stage, addon_stage;
  std::string src, recorded, pin;
  if (get("type") == "path") {
    fs::path dir = r["source"].value_or(std::string());
    const std::string package_commit = r["package_commit"].value_or(std::string());
    if (!package_commit.empty()) {  // the package came from git: its repository again, at the commit it had
      const auto [url, tag] = git_tag(r["source"].value_or(std::string()));
      dir = package_stage.p = paths::home() / "cache" / "packages" / ("waiting-" + std::to_string(::getpid()));
      fetch_git(url, tag, dir, package_commit);
      refuse_links_out(dir, "repository");
      recorded = r["source"].value_or(std::string()) + "#" + get("path");
    } else {
      recorded = (dir / get("path")).string();
    }
    src = (dir / get("path")).string();
    pin = package_commit;
    if (std::error_code ec; !fs::is_directory(dir, ec))
      if (const fs::path kept = kept_part(kind, name, owners); !kept.empty()) src = kept.string();
  } else if (get("type") == "git" && !h.runtime.empty() && get("subdir").empty()) {  // a runtime's kind: the repository at its commit (pb#260)
    if (!runtime_takes_git(h.runtime)) throw say("paperboat.msg.no-commit-install", {{"runtime", h.runtime}}, 2);
    src = get("git"), pin = get("commit");
    recorded = get("git") + (get("tag").empty() ? "" : "@" + get("tag"));
  } else if (get("type") == "git") {
    if (!h.runtime.empty() && h.make.empty()) throw say("paperboat.msg.runtime-takes-no-folder", {{"runtime", h.runtime}}, 2);  // a subdir
    addon_stage.p = paths::home() / "cache" / "addons" / ("pkg-" + kind + "-" + flat_name(name));
    pin = fetch_git(get("git"), get("tag"), addon_stage.p, get("commit"), example_kinds().contains(kind) ? get("subdir") : "");
    src = in_subdir(addon_stage.p.string(), get("subdir"));
    recorded = get("git") + (get("tag").empty() ? "" : "@" + get("tag")) + (get("subdir").empty() ? "" : "#" + get("subdir"));
  } else if (get("type") == "url" && (h.runtime.empty() || !h.make.empty())) {  // an archive (P9): from the cache, else fetched again
    src = in_subdir(fetch_archive(get("url"), get("sha256")).string(), get("subdir"), "archive");
    recorded = get("url") + (get("subdir").empty() ? "" : "#" + get("subdir"));
  } else if (get("type") == "registry" && !h.runtime.empty()) {  // a runtime's kind, for every folder (pb#257)
    const std::string at = get("version").empty() ? "" : "@" + get("version");
    src = name + at, recorded = get("registry") + " " + name + at;
  } else {
    throw say("paperboat.msg.source-cant-install", {{"type", get("type")}}, 2);
  }
  Args sub = a;
  sub.pos = {kind, src};
  sub.opt = {{"--name", name}, {"from-package", owners.empty() ? std::string("?") : owners[0]}};  // an example: by its id (pb#296)
  sub.opt["made-from"] = made_from(get("type"), get("sha256"), get("commit"), get("subdir"));
  if (const std::string host = r["host"].value_or(std::string()); !host.empty()) sub.opt["example-host"] = host;
  if (get("type") == "git" && !h.runtime.empty() && get("subdir").empty()) sub.opt["rev"] = get("commit");
  if (const std::string v = r["addon_version"].value_or(std::string()); !v.empty())
    sub.opt["addon-version"] = v, sub.opt["made-version"] = v;  // QA's N2; a runtime's folder installs at it (add_path)
  if (!get("plugin_url").empty()) sub.opt["addon-plugin"] = fetch_plugin(get("plugin_url"), get("plugin_sha256")).string();
  sub.json_out = false;
  {
    StdoutToStderr quiet;
    if (const int code = addon_add(sub); code != 0)
      throw say("paperboat.msg.addon-step-failed", {{"kind", kind}, {"name", name}, {"code", std::to_string(code)}}, code);
  }
  State now = load_all();
  for (auto& x : now.addons)
    if (same_addon(x, kind, name)) {
      set_owners(x, owners), x.insert_or_assign("source", recorded);
      if (!pin.empty()) x.insert_or_assign("commit", pin);
    }
  save_all(now);
}

std::vector<WaitedFor> try_waiting(Args& a, bool loud) {
  std::vector<WaitedFor> out;
  const State s = load_all();
  const auto kinds = declared_kinds();
  for (const auto& r : s.addons) {
    if (r["state"].value_or(std::string()) != "pending") continue;
    const std::string kind = r["kind"].value_or(std::string()), name = r["name"].value_or(std::string()), owner = r["owner"].value_or(std::string());
    const auto owners = owners_of(r);
    const KindHandler* taker = takes_waiting(kinds, r);
    if (!taker) continue;
    const KindHandler& h = *taker;
    try {
      install_from(a, h, r, owners);
      if (loud) std::cerr << "installed the waiting app package " << kind << " " << name << " of package " << owner << " → " << h.goes() << "\n";
      out.push_back({kind, name, owner, h.goes(), ""});
    } catch (const std::exception& e) {
      if (loud) std::cerr << "paperboat: the waiting app package " << kind << " " << name << " of package " << owner << " still waits: " << e.what() << "\n";
      out.push_back({kind, name, owner, h.goes(), e.what()});
      State now = load_all();  // why, kept on its record: doctor says it
      for (auto& x : now.addons)
        if (same_addon(x, kind, name) && x["state"].value_or(std::string()) == "pending")
          x.insert_or_assign("failed", std::string(e.what())), x.insert_or_assign("tried", now_utc());
      save_all(now);
    }
  }
  return out;
}
void install_waiting(Args& a) { try_waiting(a); }

int index_list(Args& a) {
  json out = json::array();
  for (const auto& s : index_sources()) {
    json row = {{"name", s.name}, {"source", s.source}, {"platform", s.platform}, {"packages", nullptr}, {"error", ""}, {"signed", !s.key.empty()}, {"fetched", nullptr}, {"state", "ok"}};
    try {
      std::shared_ptr<IndexRead> reading;
      refresh_index(s, false, reading);
      if (const auto found = index_found().find(s.name); found != index_found().end()) row["state"] = found->second;  // its copy is read: offline or in use
      else if (std::error_code fec; git_index(s.source) && fs::exists(index_dir(s) / ".paperboat-failed", fec) &&
                                    (!fs::exists(index_dir(s) / ".paperboat-fetched", fec) ||
                                     fs::last_write_time(index_dir(s) / ".paperboat-failed", fec) > fs::last_write_time(index_dir(s) / ".paperboat-fetched", fec)))
        row["state"] = "offline";  // the last fetch failed and none has worked since: the copy, though it is under an hour old, is not news
      if (git_index(s.source)) {  // when its copy was fetched (UTC, ISO 8601): the Launcher's "read 2 h ago" (P9, M1)
        std::ifstream in(index_dir(s) / ".paperboat-fetched");
        if (std::string t; std::getline(in, t) && !t.empty()) row["fetched"] = t;
      }
      const Index i = read_index(s);  // every entry: how many packages have one only a newer paperboat reads
      std::set<std::string> names;
      for (const char* tree : kIndexTrees) {
        std::error_code dec;
        for (const auto& d : fs::directory_iterator(index_dir(s) / tree, dec))
          if (!d.is_symlink(dec) && d.is_directory(dec)) names.insert(d.path().filename().string());
      }
      const std::set<std::string> newer = packages_passed_over(i);
      for (const auto& n : newer)  // one with no entry read here isn't counted among the packages it has
        if (std::ranges::none_of(i.entries, [&](const IndexEntry& e) { return e.name() == n; })) names.erase(n);
      row["packages"] = names.size();
      row["newer"] = newer.size();
    } catch (const std::exception& e) {
      row["error"] = e.what();
      row["state"] = std::string(e.what()).find("can't be reached") != std::string::npos ? "unreachable" : "unreadable";  // no copy to read
    }
    out.push_back(row);
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "No indexes · paperboat index add <name> <folder|git url>\n", 0;
  // a short word in the column, the error once below (QA N14a: its 250 characters spread the whole table)
  std::vector<std::vector<std::string>> rows;
  std::string errors;
  for (const auto& r : out) {
    const std::string err = r["error"].get<std::string>();
    if (r["packages"].is_null()) errors += (errors.empty() ? "" : "\n") + r["name"].get<std::string>() + ": " + err;
    rows.push_back({r["name"], r["source"], r["packages"].is_null() ? (err.find("can't be reached") != std::string::npos ? "✗ unreachable" : "✗ unreadable") : std::to_string(r["packages"].get<std::size_t>()) + (r["state"] == "ok" ? "" : " · " + r["state"].get<std::string>()),
                    r["platform"].get<bool>() ? "the platform's" : "yours"});
  }
  print_table({"INDEX", "FROM", "PACKAGES", ""}, rows);
  for (const auto& r : out)
    if (const std::size_t n = r.value("newer", std::size_t{0}); n > 0) std::cout << r["name"].get<std::string>() << ": " << need_newer(n) << "\n";
  if (!errors.empty()) std::cout << "\n"
                                 << errors << "\n";
  return 0;
}

int index_add(Args& a) {
  const std::string name = need_arg(a, "index name"), source = a.arg(1);
  static const std::regex kName(R"([a-z0-9][a-z0-9-]{0,63})");
  if (!std::regex_match(name, kName)) throw say("paperboat.msg.bad-index-name", {{"name", name}}, 2);
  if (source.empty()) throw say("paperboat.msg.from-where", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  auto all = index_sources();
  if (std::ranges::any_of(all, [&](const IndexSource& s) { return s.name == name; })) throw say("paperboat.msg.index-exists", {{"index", name}}, 2);
  IndexSource s{name, source, false, a.get("--key")};
  if (a.has("--key") && !std::regex_match(s.key, kSshEd25519)) throw say("paperboat.msg.bad-key", {{"key", s.key}}, 2);
  s.key = bare_key(s.key);
  std::error_code ec;
  if (fs::exists(source, ec)) s.source = fs::absolute(source).string();
  else if (!valid_git_url(source) && !(source.starts_with("file:///") && source.find_first_of(" \t\n") == std::string::npos))
    throw say("paperboat.msg.not-folder-or-url", {{"source", source}}, 2);
  try {
    std::shared_ptr<IndexRead> reading;
    refresh_index(s, true, reading);
    if (s.key.empty()) {  // an index that declares its key: trusted on this first add, and checked with it from now on
      const std::string declared = toml::parse_file((index_dir(s) / "index.toml").string())["signing"]["key"].value_or(std::string());
      if (!declared.empty()) {
        if (!std::regex_match(declared, kSshEd25519)) throw say("paperboat.msg.index-key-bad", {}, 2);
        s.key = bare_key(declared);
        std::cerr << "paperboat: index " << name << " is signed: trusting the key it declares, from now on (" << declared << ")\n";
      }
    }
    read_index(s);
  } catch (const Failure& e) {  // out of reach (offline): said so, not said to be no index (QA N14)
    if (git_index(s.source)) fs::remove_all(index_dir(s), ec), fs::remove(index_dir(s).string() + ".silent", ec);
    if (e.extra.value("msg", "") == "paperboat.msg.index-unreachable") throw;
    throw say("paperboat.msg.not-an-index", {{"error", e.what()}}, 2);
  } catch (const std::exception& e) {
    if (git_index(s.source)) fs::remove_all(index_dir(s), ec);
    throw say("paperboat.msg.not-an-index", {{"error", e.what()}}, 2);
  }
  all.push_back(s);
  save_user_indexes(all);
  if (a.json_out) return print_json({{"name", name}, {"source", s.source}}), 0;
  std::cout << "added index " << name << "\n";
  return 0;
}

int index_remove(Args& a) {
  const std::string name = need_arg(a, "index name");
  auto all = index_sources();
  const auto it = std::ranges::find_if(all, [&](const IndexSource& s) { return s.name == name; });
  if (it == all.end()) throw say("paperboat.msg.no-index", {{"index", name}}, 2);
  if (it->platform) throw say("paperboat.msg.platform-index", {{"index", name}}, 2);
  const IndexSource gone = *it;
  all.erase(it);
  save_user_indexes(all);  // first: a list that can't be written leaves the index, and what is kept of it, as they were
  std::error_code ec;
  if (git_index(gone.source)) fs::remove_all(index_dir(gone), ec), fs::remove(index_dir(gone).string() + ".silent", ec);
  if (seen_serial(name)) set_serial(name, std::nullopt);
  if (a.json_out) return print_json({{"name", name}, {"removed", true}}), 0;
  std::cout << "removed index " << name << "\n";
  return 0;
}

int index_update(Args& a) {
  bool all_fetched = true;
  for (const auto& s : index_sources())
    if (a.arg(0).empty() || s.name == a.arg(0)) {
      std::shared_ptr<IndexRead> reading;
      std::error_code have;
      const bool had = fs::exists(index_dir(s), have);  // a first fetch is "fetched", not "up to date" (#372)
      const bool fetched = refresh_index(s, true, reading);
      all_fetched = all_fetched && fetched;
      read_index(s, "\x01");
      if (!a.json_out && fetched) std::cout << "index " << s.name << (!git_index(s.source) ? " is a folder: read as it is\n" : had ? " is up to date\n"
                                                                                                                                   : " fetched\n");
    }
  if (a.json_out) print_json({{"updated", all_fetched}});
  return all_fetched ? 0 : 1;  // an update asked for that couldn't fetch says so in its exit code
}

// `package search <text>`: the newest version of every package whose name, label, description, other words or provides has it.
int package_index_search(Args& a) {
  const std::string want = lower(a.arg(0));  // none: every package (the Launcher's Available, pb#258)
  json out = json::array();
  const auto indexes = load_indexes(!a.has("--kept"));  // --kept: the copies here, never the network (#994)
  const FitsHere here = apps_take();
  KindsOnce kinds;
  std::map<std::string, std::string> installed_versions;  // of the packages here, read once
  for (const auto& r : load_all().packages) installed_versions.emplace(r["name"].value_or(std::string()), r["version"].value_or(std::string()));
  for (const auto& li : indexes) {
    std::set<std::string> names;
    for (const auto& e : li.index.entries) names.insert(e.name());
    for (const auto& n : names) {
      const PackageManifest* m = li.index.newest(n, "", PAPERBOAT_VERSION, here);
      if (!m) continue;
      std::string hay = m->name + " " + m->label + " " + m->description;
      for (const auto& w : m->alias) hay += " " + w;
      for (const auto& x : m->addons) {
        hay += " " + x.name + " " + x.description;  // an example's name and line too (pb#296)
        for (const auto& p : x.provides) hay += " " + p;
        for (const auto& w : x.alias) hay += " " + w;
        for (const auto& b : x.blocks) {
          hay += " " + b.label + " " + b.description;
          for (const auto& w : b.alias) hay += " " + w;
        }
      }
      if (lower(hay).find(want) == std::string::npos) continue;
      const LoadedIndex* owner = owner_of(indexes, n);
      json addons = json::array();
      for (const auto& x : m->addons)
        addons.push_back({{"kind", x.kind}, {"name", x.name}, {"provides", x.provides}, {"description", x.description}, {"alias", x.alias}, {"app", x.app}});
      std::optional<PackageManifest> waiting;  // past the version shown; when none fits this Paperboat, that one itself
      if (const PackageManifest* h = li.index.held(n, fits(PAPERBOAT_VERSION, m->paperboat) ? m->version : "", PAPERBOAT_VERSION)) waiting = *h;
      json updates = json::array();  // what installing it would update, `to` empty when it can't: the Launcher says both
      if (!installed_versions.contains(n))
        for (const auto& [dep, range] : m->dependencies) {
          const auto rec = installed_versions.find(dep);
          if (rec == installed_versions.end() || fits(rec->second, range)) continue;
          std::string to;
          std::vector<FoundPackage> order;
          std::vector<std::string> chain{n};
          try {
            const State s = load_all();
            plan_from_index(indexes, dep, range, false, s, order, chain);
            const std::string newer = order.back().manifest.version;
            bring_needers(order, indexes, s, false, dep);
            if (breaks(order, s).empty()) to = newer;
          } catch (const Failure&) {
          }
          updates.push_back({{"name", dep}, {"from", rec->second}, {"to", to}});
        }
      out.push_back({{"name", m->name}, {"version", m->version}, {"description", m->description}, {"alias", m->alias}, {"index", li.source.name}, {"paid", m->paid()}, {"shadowed", owner != &li}, {"label", m->label}, {"license", m->license}, {"publisher", m->publisher}, {"dependencies", m->dependencies}, {"addons", addons}, {"signed", !li.source.key.empty()}, {"waits", waiting ? waits_json(waiting, m->version) : newer_for_a_newer_app(li, n, m->version, kinds)}, {"updates", updates}});
      if (!installed_versions.contains(n))  // installing it would find nothing until this app is updated: offered with Install
        if (const auto step = offered_app_step(*m, "", "", kinds); step && step->paperboat.empty()) out.back()["app_update"] = app_step_row(*step);
    }
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << (a.arg(0).empty() ? "No index has a package yet" : "No package has '" + a.arg(0) + "'") << " · paperboat index list\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& r : out)
    rows.push_back({r["name"], r["version"], r["index"].get<std::string>() + (r["shadowed"].get<bool>() ? " (shadowed)" : ""), r["description"]});
  print_table({"PACKAGE", "VERSION", "INDEX", "DESCRIPTION"}, rows);
  for (const auto& r : out)
    if (!r["waits"].is_null() && !r["shadowed"].get<bool>()) std::cout << r["waits"]["words"].get<std::string>() << "\n";
  return 0;
}

// ── the list: what a search can find of the manifests here and in the indexes (docs/develop/package-index.md, "What a search finds") ──

// A package of the list: what its manifest says, of the version installed, else of the newest in its index.
struct ListedPackage {
  PackageManifest said;
  json from;  // whose(), and `why` of one that isn't installed and can't be on this computer yet
  bool installed = false;
  std::set<std::string> in_place;  // an installed one's add-ons that are in, as kind:name (one may wait for its app)
};

// Where an installed package is from, which says what a guest of a shared hub may see of it: "paperboat" for one of
// Paperboat's own index, "hub" for one of the packages/ of the hub in `hub` (its folder), "yours" for any other.
json whose(const toml::table& record, const std::vector<IndexSource>& indexes) {
  if (record["hub"].is_string()) return {{"from", "hub"}, {"hub", record["hub_path"].value_or(std::string())}};
  const std::string source = record["source"].value_or(std::string());
  for (const auto& s : indexes)
    if (source.starts_with("index:" + s.name + " ")) return {{"from", s.platform ? "paperboat" : "yours"}};
  return {{"from", "yours"}};
}

// Whether somebody may be told of a package from there who works in the shared hub in the folder `guest` ("" for a share
// of no hub): what is in Paperboat's own index, and the hub's own packages. The rest is the host's.
bool guest_told(const fs::path& guest, const json& from) {
  std::error_code ec;
  const std::string whose = text_of(from, "from");
  return whose == "paperboat" || (whose == "hub" && fs::equivalent(text_of(from, "hub"), guest, ec));
}

// The packages, each name once: what is installed, then of each index what isn't and has a build for this computer.
// Only the copies of the indexes here are read, however old: the network is never asked. `plans`: each that isn't
// installed says what keeps it from going in here.
std::vector<ListedPackage> listed_packages(const State& s, bool plans) {
  std::vector<ListedPackage> out;
  std::set<std::string> names;
  std::vector<IndexSource> sources;
  std::vector<LoadedIndex> indexes;
  try {
    sources = index_sources();
    indexes = load_indexes(false, false);
  } catch (const Failure& e) {  // your indexes.toml unreadable: said, and what is installed is listed all the same
    std::cerr << "paperboat: " << e.what() << "\n";
  }
  for (const auto& r : s.packages) {
    ListedPackage p;
    const std::string name = r["name"].value_or(std::string());
    try {
      p.said = load_package(kept_source(name, r["version"].value_or(std::string())) / "paperboat-package.toml");
    } catch (const PackageError&) {  // being replaced: known by its name
    }
    p.said.name = name, p.from = whose(r, sources), p.installed = true;
    for (const auto& x : s.addons)
      if (owned_by(x, name) && x["state"].value_or(std::string("installed")) != "pending")
        p.in_place.insert(x["kind"].value_or(std::string()) + ":" + x["name"].value_or(std::string()));
    names.insert(name);
    out.push_back(std::move(p));
  }
  const std::optional<Here> plan_against = plans ? std::optional<Here>(Here{}) : std::nullopt;
  const FitsHere fitting = apps_take();
  for (const auto& li : indexes)
    for (const auto& e : li.index.entries) {
      if (names.contains(e.name()) || owner_of(indexes, e.name()) != &li) continue;
      const PackageManifest* newest = li.index.newest(e.name(), "", PAPERBOAT_VERSION, fitting);
      if (!newest) continue;
      names.insert(e.name());
      ListedPackage p{*newest, {{"from", li.source.platform ? "paperboat" : "yours"}}, false, {}};
      if (plan_against)
        if (const auto stops = stopped_here(indexes, newest->name, newest->version, s, *plan_against); !stops.empty()) p.from["why"] = stops.front();
      if (std::erase_if(p.said.addons, [](const Addon& x) { return !x.built_here; }) > 0 && p.said.addons.empty()) continue;
      out.push_back(std::move(p));
    }
  return out;
}

// `paperboat list`: a row for each thing a search can find of a manifest: an app and what it can do, a package and what
// it brings, a runtime, an example; installed or not. Each thing once: an app or a runtime stands for the package it
// comes in, and a package that brings one thing is one row. No app, package or runtime is named here, so one that exists
// only as a manifest is a row as the others are. What a manifest says is text, and short (sentence(), aliases()).
//   id           never changes: app:solid, solid.pad (what an app can do), runtime:julia, package:kit, and for a thing of
//                a package <kind>:<package>/<name> (toolkit:kit/arm, block:kit/kalman, example:kit/hello)
//   kind         app, action, runtime, package, block, or an add-on's kind as its package says it
//   on           what has to be picked for it (`face`, `file.mo`), when something has to be
//   app          the app it is of or opens in; package: the package it comes in
//   from, hub    whose()
//   why          one that isn't installed and can't be on this computer yet: what is missing, as a dry run says it
// `guest`: only what somebody may be told who works in the shared hub in that folder ("" for a share of no hub): what
// ships with Paperboat, and what guest_told() says. The rest is the host's, and these rows don't say so: they have no
// `from` and no `hub`.
json list_rows(const std::optional<fs::path>& guest = std::nullopt) {
  json rows = json::array();
  std::set<std::string> ids;
  const auto told = [&](const json& from) { return !guest || guest_told(*guest, from); };
  struct Said {
    std::string label, description;
    std::vector<std::string> alias;
  };
  const auto add = [&](const std::string& id, const std::string& kind, const std::string& name, const Said& said, json more) {
    std::vector<std::string> odd;
    const std::string label = sentence(said.label, "", odd), shown = label.empty() ? sentence(name, "", odd) : label;
    if (shown.empty() || !ids.insert(id).second || !told(more)) return;
    if (guest) more.erase("from"), more.erase("hub");
    more.update({{"id", id}, {"kind", kind}, {"label", shown}, {"description", sentence(said.description, "", odd)}, {"alias", aliases(said.alias, "", odd)}});
    rows.push_back(std::move(more));
  };
  const auto with = [](json from, bool here, const std::string& app, const std::string& package) {
    from["installed"] = here;
    if (!app.empty()) from["app"] = app;
    if (!package.empty()) from["package"] = package;
    return from;
  };
  const State s = load_all();
  const auto packages = listed_packages(s, !guest);  // a guest installs nothing here
  const auto package_named = [&](const std::string& name) -> const ListedPackage* {
    const auto it = std::ranges::find_if(packages, [&](const ListedPackage& p) { return p.said.name == name; });
    return it == packages.end() ? nullptr : &*it;
  };

  for (const auto& e : app_entries()) {
    const std::string name = e["name"].value_or(std::string());
    const json inst = installed(name), origin = app_origin(name, inst);
    const bool here = !inst.is_null();
    const std::string package = text_of(origin, "package"), source = text_of(origin, "source");
    const ListedPackage* in = package_named(package);
    if (!here && (source == "index" ? !in || std::ranges::none_of(in->said.addons, [&](const Addon& x) { return x.kind == "app" && x.name == name; }) : !app_on_offer(e)))
      continue;
    const json from = in ? in->from : json{{"from", source == "release" || source == "apps.toml" ? "paperboat" : "yours"}};
    add("app:" + name, "app", name, {e["label"].value_or(std::string()), e["description"].value_or(std::string()), strings_of(e.get("alias"))}, with(from, here, "", package));
    for (const auto& x : app_actions_json(e)) {
      const auto where = x.value("where", std::vector<std::string>{"search"});
      if (!x.contains("name") || std::ranges::find(where, "search") == where.end()) continue;
      json more = with(from, here, name, package);
      std::vector<std::string> on = x.value("on", std::vector<std::string>{});
      if (!x.contains("on"))
        for (const auto& type : x.value("types", std::vector<std::string>{}))
          if (!type.starts_with("@")) on.push_back("file." + type);
      if (!on.empty()) more["on"] = on;
      add(text_of(x, "name"), "action", text_of(x, "id"), {text_of(x, "label"), text_of(x, "description"), x["alias"].get<std::vector<std::string>>()}, std::move(more));
    }
  }

  const Catalog catalog = default_catalog();
  const auto shipped = [](const Manifest& m) {
    const fs::path bin = paths::exe_dir();
    return !path_within(m.source, paths::home()) && (path_within(m.source, bin.parent_path() / "share" / "paperboat") || path_within(m.source, bin / "runtimes"));
  };
  for (const Manifest& m : catalog.all()) {
    if (catalog.resolve(m.name) != &m) continue;  // its newest version
    json from = {{"from", shipped(m) ? "paperboat" : "yours"}};
    std::string package;
    if (!shipped(m))
      for (const auto& p : packages)
        if (p.in_place.contains("runtime:" + m.name)) from = p.from, package = p.said.name;
    add("runtime:" + m.name, "runtime", m.name, {m.label, m.description, m.alias}, with(from, true, "", package));
  }

  // before the packages': one that is here goes before the same one in a package that isn't
  const std::string examples_copy = (paths::home() / "cache" / "examples").string();
  for (const auto& x : every_example(false, false, false)) {
    const std::string id = text_of(x, "id"), package = text_of(x, "package");
    const ListedPackage* in = package_named(package);
    const json from = in ? in->from : json{{"from", text_of(x, "root") == examples_copy ? "paperboat" : "yours"}};
    add("example:" + id, "example", id, {text_of(x, "name"), text_of(x, "description"), {}}, with(from, true, text_of(x, "app"), package));
  }

  // An add-on of the host's own can have the name of one in Paperboat's index. An app says a name alone, so a guest told of
  // the package that isn't here would know of the add-on that is.
  std::set<std::string> hosts;
  if (guest)
    for (const auto& x : s.addons)
      if (std::ranges::none_of(packages, [&](const ListedPackage& p) { return p.installed && told(p.from) && owned_by(x, p.said.name); }))
        hosts.insert(x["kind"].value_or(std::string()) + ":" + x["name"].value_or(std::string()));

  const auto example = example_kinds();
  for (const auto& p : packages) {
    const auto& m = p.said;
    if (!p.installed && std::ranges::any_of(m.addons, [&](const Addon& x) { return hosts.contains(x.kind + ":" + x.name); })) continue;
    const Addon* only = m.addons.size() == 1 ? &m.addons.front() : nullptr;
    const auto stands = [&](const Addon& x) { return ids.contains(x.kind + ":" + x.name) || x.kind == "runtime"; };
    if (std::ranges::none_of(m.addons, stands) && !(only && example.contains(only->kind))) {
      Said said{m.label, m.description, m.alias};
      if (only) {
        if (said.description.empty()) said.description = only->description;
        said.alias.insert(said.alias.end(), only->alias.begin(), only->alias.end());
      }
      add("package:" + m.name, "package", m.name, said, with(p.from, p.installed, "", m.name));
    }
    for (const auto& x : m.addons) {
      const bool is_example = example.contains(x.kind);
      const std::string own = m.name + "/" + x.name;
      const bool here = p.in_place.contains(x.kind + ":" + (is_example ? own : x.name));
      if (is_example && p.installed) continue;  // it says what it is itself, above
      if (x.kind == "runtime") add("runtime:" + x.name, x.kind, x.name, {only ? m.label : "", x.description.empty() && only ? m.description : x.description, x.alias}, with(p.from, here, "", m.name));
      else if (is_example || (!only && x.kind != "app")) add(x.kind + ":" + own, x.kind, x.name, {"", x.description, x.alias}, with(p.from, here, x.app, m.name));
      if (x.kind == "toolkit")
        for (const auto& block : x.provides) {
          const auto w = std::ranges::find(x.blocks, block, &BlockWords::type);
          add("block:" + m.name + "/" + block, "block", block, w == x.blocks.end() ? Said{} : Said{w->label, w->description, w->alias}, with(p.from, here, "", m.name));
        }
    }
  }
  return rows;
}

int list_command(Args& a) {
  std::optional<fs::path> guest;
  if (a.has("--guest")) guest = a.get("--guest");
  if (std::error_code ec; guest && !guest->empty() && !fs::is_directory(*guest, ec)) throw say("paperboat.msg.no-folder", {{"path", guest->string()}}, 2);
  const json rows = list_rows(guest);
  if (a.json_out) return print_json(rows), 0;
  std::vector<std::vector<std::string>> table;
  for (const auto& r : rows)
    table.push_back({r["label"], r["kind"], r["installed"].get<bool>() ? "installed" : r.contains("package") ? "(install " + r["package"].get<std::string>() + ")"
                                                                                                             : "available",
                     r["description"]});
  print_table({"NAME", "KIND", "STATE", "DESCRIPTION"}, table);
  return 0;
}

// What a runtime's package that failed by name comes in, from the indexes: "JulixPlot comes in the package julixplot:
// paperboat package install julixplot" (JulixPlot isn't in General: its package is in paperboat-index). "" for none.
std::string provided_by(const std::string& kind, const std::string& name) {
  try {
    for (const auto& li : load_indexes())
      for (auto e = li.index.entries.rbegin(); e != li.index.entries.rend(); ++e)
        for (const auto& x : e->manifest.addons)
          if (x.kind == kind && (x.name == name || std::ranges::find(x.provides, name) != x.provides.end()))
            return name + " comes in the package " + e->name() + ": paperboat package install " + e->name();
  } catch (const std::exception&) {  // only a hint: the failure stands as it is
  }
  return "";
}

// `package provides <kind> <symbol>`: which packages have an add-on of that kind providing it (the newest version that does).
int package_provides(Args& a) {
  const std::string kind = need_arg(a, "kind"), symbol = a.arg(1);
  if (symbol.empty()) throw say("paperboat.msg.provides-what", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  json out = json::array();
  for (const auto& li : load_indexes()) {
    std::set<std::string> seen;
    for (auto e = li.index.entries.rbegin(); e != li.index.entries.rend(); ++e) {  // newest first, per package
      if (seen.contains(e->name())) continue;
      for (const auto& x : e->manifest.addons)
        if (x.kind == kind && std::ranges::find(x.provides, symbol) != x.provides.end()) {
          out.push_back({{"name", e->name()}, {"version", e->version()}, {"index", li.source.name}, {"addon", x.name}});
          seen.insert(e->name());
          break;
        }
    }
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "No package provides " << kind << " " << symbol << "\n", 0;
  for (const auto& r : out)
    std::cout << r["name"].get<std::string>() << " " << r["version"].get<std::string>() << " (" << r["index"].get<std::string>() << "): " << kind << " "
              << r["addon"].get<std::string>() << " provides " << symbol << "\n";
  return 0;
}

// ── package check (paperboat#259, P7.1): what a file or a hub needs, against what you have and the indexes ──

// An add-on's version as its index entry gives it: a registry's version, else its tag (v0.3.1 → 0.3.1), else its package's.
std::string addon_version(const Addon& x, const PackageManifest& m) {
  if (!x.source.version.empty()) return x.source.version;
  if (std::string t = x.source.tag; valid_version(t)) return t.starts_with('v') ? t.substr(1) : t;
  return m.version;
}

struct DirectComponent {
  std::string kind, name, range;
};

struct PackageOffer {
  std::string index;
  PackageManifest manifest;
  std::vector<std::string> problems;  // what keeps it from going in here, as a dry run says it
  bool installed{};                   // it is, and `problems` says why the part isn't
};

// Names only: folders, files and repositories keep their existing direct path. A component name may carry the same
// version range the underlying installer already accepts (Foo@1.2.0 or Foo@^1.2).
std::optional<std::pair<std::string, std::string>> component_name(const std::string& source) {
  if (source.empty() || source.find_first_of("/\\:") != std::string::npos || source.find("://") != std::string::npos) return std::nullopt;
  std::error_code ec;
  if (fs::exists(source, ec) || valid_git_url(git_tag(source).first)) return std::nullopt;
  const auto [name, range] = spec(source);
  if (!valid_addon_name(name)) return std::nullopt;
  return std::pair{name, range};
}

// The platform's direct named routes are `package add <runtime> <name>`, `addon add <kind> <name>`, and an installed
// app's declared install command (for example `toolkit install <name>`). Folders and pinned source flags still use the
// handler they used before.
std::optional<DirectComponent> direct_component(const Args& a) {
  if (!a.cmd) return std::nullopt;
  if (a.cmd->id == "addon.add") {
    const std::string kind = a.arg(0), source = a.arg(1);
    if (kind.empty() || a.has("--name")) return std::nullopt;
    const auto handlers = declared_kinds();
    const auto h = std::ranges::find(handlers, kind, &KindHandler::kind);
    if (h == handlers.end() || h->runtime.empty()) return std::nullopt;
    if (const auto named = component_name(source)) return DirectComponent{kind, named->first, named->second};
    return std::nullopt;
  }
  if (a.cmd->id == "package.add") {
    const std::string runtime = a.arg(0);
    if (runtime.empty()) return std::nullopt;
    try {
      const Catalog catalog = default_catalog();
      const Manifest* m = catalog.resolve(runtime);
      if (!m || !m->packages || m->packages->kind.empty()) return std::nullopt;
      if (const auto named = component_name(a.arg(1))) return DirectComponent{m->packages->kind, named->first, named->second};
    } catch (const std::exception&) {
    }
    return std::nullopt;
  }
  if (a.cmd->exec.empty()) return std::nullopt;

  const auto registered = words(a.cmd->name);
  std::optional<DirectComponent> found;
  for (const auto& h : declared_kinds()) {
    if (h.cli != a.cmd->exec || h.install.empty()) continue;
    std::size_t prefix = 0;
    while (prefix < h.install.size() && h.install[prefix].find('{') == std::string::npos) ++prefix;
    if (prefix != registered.size() || !std::equal(registered.begin(), registered.end(), h.install.begin())) continue;
    if (found) return std::nullopt;  // an app declared the same install command for two kinds: keep the app's route
    if (a.has("--name") || a.has("--path") || a.has("--repo") || a.has("--from")) return std::nullopt;
    if (const auto named = component_name(a.arg(0))) found = DirectComponent{h.kind, named->first, named->second};
  }
  return found;
}

bool direct_component_command(const Command& command) {
  if (command.exec.empty()) return false;
  static const std::set<std::pair<std::string, std::string>> eligible = [] {
    std::map<std::pair<std::string, std::string>, std::size_t> counts;
    for (const auto& h : declared_kinds()) {
      if (h.cli.empty() || h.install.empty()) continue;
      std::size_t prefix = 0;
      while (prefix < h.install.size() && h.install[prefix].find('{') == std::string::npos) ++prefix;
      if (prefix == h.install.size()) continue;
      std::string name;
      for (std::size_t i = 0; i < prefix; ++i) name += (name.empty() ? "" : " ") + h.install[i];
      ++counts[{h.cli.string(), name}];
    }
    std::set<std::pair<std::string, std::string>> out;
    for (const auto& [key, count] : counts)
      if (count == 1) out.insert(key);
    return out;
  }();
  return eligible.contains({command.exec.string(), command.name});
}

// The packages that own the part, from the record alone: a package's manifest also lists parts that were left out
// here (optional, or with no build for this system), which aren't installed.
std::vector<std::string> component_owners(const DirectComponent& component, const State& state) {
  std::set<std::string> owners;
  for (const auto& row : state.addons)
    if (row["kind"].value_or(std::string()) == component.kind && row["name"].value_or(std::string()) == component.name)
      for (const auto& owner : owners_of(row)) owners.insert(owner);
  return {owners.begin(), owners.end()};
}

// Those that have it installed, for an app's offer: a part that waits for a newer app is recorded and isn't there.
std::vector<std::string> installed_component_owners(const DirectComponent& component, const State& state) {
  const auto kinds = declared_kinds();
  State there = state;
  std::erase_if(there.addons, [&](const toml::table& row) {
    const KindHandler* h = row["state"].value_or(std::string()) == "pending" ? taker_now(kinds, row["kind"].value_or(std::string())) : nullptr;
    return h && !host_takes(*h, row["host"].value_or(std::string()));
  });
  return component_owners(component, there);
}

// A waiting one too: added on its own it would be taken from its package
std::vector<std::string> package_owners_of_component(const std::string& kind, const std::string& name) {
  return component_owners(DirectComponent{kind, name, ""}, load_all());
}

// The sentence for a part of `m` that waits for a newer app than the one here; "" for one that doesn't.
std::string waits_for_newer_app(const std::vector<KindHandler>& kinds, const PackageManifest& m, const Addon& x) {
  const KindHandler* h = taker_now(kinds, x.kind);
  if (!h || !h->by.starts_with("app ") || host_takes(*h, x.host)) return "";
  const std::string app = h->by.substr(4), needed = paperboat::needed(h->version, x.host);
  if (needed.empty()) return "";  // newer than the range: never a step back
  if (const auto step = app_step(app, x.host); step && !step->paperboat.empty())  // that is the first step, and named first
    return said::words("paperboat.msg.newer-needs-app-after-paperboat",
                       {{"package", m.name}, {"version", m.version}, {"app", app_label(app)}, {"needed", needed}, {"id", app}, {"paperboat", step->paperboat}});
  return said::words("paperboat.msg.newer-needs-app", {{"package", m.name}, {"version", m.version}, {"app", app_label(app)}, {"needed", needed}, {"id", app}});
}

json offer_json(const PackageOffer& offer) {
  json contents = json::array();
  for (const auto& addon : offer.manifest.addons)
    contents.push_back({{"kind", addon.kind}, {"name", addon.name}, {"description", addon.description}, {"app", addon.app}});
  return {{"package", offer.manifest.name}, {"version", offer.manifest.version}, {"index", offer.index}, {"label", offer.manifest.label}, {"description", offer.manifest.description}, {"contents", contents}, {"dependencies", offer.manifest.dependencies}, {"problems", offer.problems}};
}

std::vector<PackageOffer> component_offers(const DirectComponent& component, const State& state) {
  const auto indexes = load_indexes();  // the existing checked, trusted indexes; package names keep their first owner
  const Here here;
  std::map<std::string, PackageOffer> newest;
  for (const auto& li : indexes)
    for (const auto& entry : li.index.entries) {
      if (owner_of(indexes, entry.name()) != &li) continue;
      const auto addon = std::ranges::find_if(entry.manifest.addons, [&](const Addon& x) {
        return x.kind == component.kind && x.name == component.name;
      });
      if (addon == entry.manifest.addons.end() || (entry.version().find('-') != std::string::npos && component.range.find('-') == std::string::npos) ||
          !fits(addon_version(*addon, entry.manifest), component.range) || entry.manifest.paid())
        continue;
      const auto record = std::ranges::find_if(state.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == entry.name(); });
      const bool installed = record != state.packages.end();
      if (installed && (*record)["version"].value_or(std::string()) != entry.version()) continue;
      // a part that waits for a newer app is said here, at that app's own offer (pb#1254); of an installed package
      // nothing else is offered
      const std::string waits = addon->optional ? std::string() : waits_for_newer_app(here.kinds, entry.manifest, *addon);
      std::vector<std::string> stops;
      if (!waits.empty()) stops = {waits};
      else {
        if (installed) continue;
        const json plan = package_plan(entry.manifest, "", false, here);
        // only one that would put the part in here: not one whose part is left out on this system or waits for a taker
        static const std::set<std::string> puts_in = {"install", "replace", "adopt", "share"};
        // the plan's addons are the manifest's, in its order
        const auto at = static_cast<std::size_t>(addon - entry.manifest.addons.begin());
        if (!puts_in.contains(plan["addons"][at]["state"].get<std::string>())) continue;
        stops = stopped_here(indexes, entry.name(), entry.version(), state, here);
      }
      // the newest that can go in; while none can, the newest, which says what it lacks
      const auto have = newest.find(entry.name());
      if (have == newest.end() || (stops.empty() != have->second.problems.empty()
                                       ? stops.empty()
                                       : compare_versions(entry.version(), have->second.manifest.version) > 0))
        newest.insert_or_assign(entry.name(), PackageOffer{li.source.name, entry.manifest, stops, installed});
    }
  std::vector<PackageOffer> out;
  for (auto& [_, offer] : newest) out.push_back(std::move(offer));
  return out;
}

// One need → one row: {kind, name, range, state, have, from, install, why?}. `state` is ok, missing, old, newer, unknown,
// unlicensed, or unreadable (a range it can't read: package_check's, with why); `install` ({package, version, update})
// only when a version is known to fit (simplicial#237's rule): never for a newer major version, an unknown one or a paid
// one (no licence before P10). `kind` "package" is a package itself.
// Nor one that wouldn't happen (pb#344): the package at that version already (its add-on waits), one older than the one
// you have (no command steps back) or one whose plan is refused (another version pinned); `why` says which.
json offers_json(const std::vector<PackageOffer>& offers);
std::string package_contents(const PackageOffer& offer);

// An offer that can't go in on this computer, and why.
std::string offer_stopped(const DirectComponent& component, const PackageOffer& offer) {
  if (offer.installed) return offer.problems.front();  // installed: the part waits, and that is all there is to say
  std::string why;
  for (const auto& problem : offer.problems) why += "\n  " + problem;
  return said::words("paperboat.msg.component-offer-stopped", {{"kind", component.kind}, {"name", component.name}, {"package", offer.manifest.name}, {"version", offer.manifest.version}, {"why", why}});
}

int package_offer(Args& a) {
  const std::string kind = need_arg(a, "kind"), source = a.arg(1);
  const auto named = component_name(source);
  if (!named) throw say("paperboat.msg.component-offer-name", {{"source", source}}, 2);
  const DirectComponent component{kind, named->first, named->second};
  const State state = load_all();
  const std::vector<std::string> owners = installed_component_owners(component, state);
  const std::vector<PackageOffer> candidates = owners.empty() ? component_offers(component, state) : std::vector<PackageOffer>{};
  const json offers = offers_json(candidates);
  const json result = {{"kind", component.kind}, {"name", component.name}, {"range", component.range}, {"already_installed", !owners.empty()}, {"installed_by", owners}, {"offers", offers}};
  if (a.json_out) return print_json(result), 0;
  if (!owners.empty()) {
    std::string packages;
    for (const auto& owner : owners) packages += (packages.empty() ? "" : ", ") + owner;
    std::cout << said::words("paperboat.msg.component-already-in-package", {{"kind", kind}, {"name", component.name}, {"packages", packages}}) << "\n";
    return 0;
  }
  if (candidates.empty())
    return std::cout << said::words("paperboat.msg.component-offer-none", {{"kind", kind}, {"name", component.name}}) << "\n", 0;
  std::vector<std::vector<std::string>> rows;
  for (const auto& offer : candidates) rows.push_back({offer.manifest.name, offer.manifest.version, offer.index, package_contents(offer)});
  print_table({"PACKAGE", "VERSION", "INDEX", "CONTENTS"}, rows);
  for (const auto& offer : candidates)
    if (!offer.problems.empty()) std::cout << offer_stopped(component, offer) << "\n";
  return 0;
}

// What the indexes offer for a need: the newest version of a package whose add-on is (or provides) this name, at a version
// in range. Whether it can go in on this computer isn't asked.
struct IndexOffer {
  std::optional<std::pair<std::string, std::string>> best;  // package, version
  const PackageManifest* manifest = nullptr;
  std::string addon;                     // the add-on's own version; "" for a symbol it provides, and for a package
  const LoadedIndex* index = nullptr;    // the index it is in, for an app to say (pb#349)
  bool known = false, paid_only = true;  // some version has it; none of them is free
};
IndexOffer offered(const std::vector<LoadedIndex>& indexes, const std::string& kind, const std::string& name, const std::string& range) {
  IndexOffer out;
  for (const auto& li : indexes)
    for (const auto& e : li.index.entries) {
      if (owner_of(indexes, e.name()) != &li) continue;  // a name is its owner's
      const PackageManifest& m = e.manifest;
      std::string version, addon;
      if (kind == "package") {
        if (m.name != name) continue;
        version = m.version;
      } else {
        const auto x = std::ranges::find_if(m.addons, [&](const Addon& ad) {
          return ad.kind == kind && (ad.name == name || std::ranges::find(ad.provides, name) != ad.provides.end());
        });
        if (x == m.addons.end()) continue;
        version = addon = x->name == name ? addon_version(*x, m) : "";  // a symbol it provides: any version of it
      }
      out.known = true;
      if (!m.paid()) out.paid_only = false;  // a free one, in range or not: missing or old, never unlicensed
      if (!version.empty() && !fits(version, range)) continue;
      if (m.version.find('-') != std::string::npos && range.find('-') == std::string::npos) continue;  // no pre-release unless asked
      if (m.paid()) continue;
      if (!out.best || (out.best->first == m.name && preferred(m, *out.manifest, PAPERBOAT_VERSION)))
        out.best = {{m.name, m.version}}, out.manifest = &m, out.addon = addon, out.index = &li;
    }
  return out;
}

json check_need(const json& need, const State& s, const std::vector<LoadedIndex>& indexes) {
  const std::string kind = need.value("kind", ""), name = need.value("name", ""), range = need.value("range", "");
  json row = {{"kind", kind}, {"name", name}, {"range", range}, {"state", ""}, {"have", nullptr}, {"from", nullptr}, {"install", nullptr}};
  // what you have: the record, else what the app has itself (omc's own Modelica, say)
  const auto installed_package = [&](const std::string& n) -> const toml::table* {
    for (const auto& r : s.packages)
      if (r["name"].value_or(std::string()) == n) return &r;
    return nullptr;
  };
  if (kind == "package") {
    if (const auto* r = installed_package(name)) row["have"] = (*r)["version"].value_or(std::string()), row["from"] = (*r)["source"].value_or(std::string());
  } else {
    for (const auto& r : s.addons)
      if (r["kind"].value_or(std::string()) == kind && r["name"].value_or(std::string()) == name && r["state"].value_or(std::string("installed")) != "pending") {
        const auto owners = owners_of(r);
        row["have"] = r["version"].value_or(std::string()), row["from"] = owners.empty() ? "loose" : owners[0];
        // a package's add-on recorded before its version was (QA's N2): the version it has in its package's kept manifest
        // (a tag or a registry version, as an install now records it), else its package's. Never an empty one, which fits
        // any range as a checkout does
        if (row["have"] == "" && !owners.empty())
          if (const auto* p = installed_package(owners[0])) {
            const std::string pv = (*p)["version"].value_or(std::string());
            row["have"] = pv;
            std::error_code mec;
            if (const fs::path kept = kept_source(owners[0], pv) / "paperboat-package.toml"; !pv.empty() && fs::is_regular_file(kept, mec)) try {
                const PackageManifest m = package_from(kept.string());
                if (const auto x = std::ranges::find_if(m.addons, [&](const Addon& ad) { return ad.kind == kind && ad.name == name; }); x != m.addons.end())
                  row["have"] = addon_version(*x, m);
              } catch (const std::exception&) {  // a kept copy it can't read: its package's version, as before
              }
          }
        break;
      }
  }
  if (row["have"].is_null() && need.contains("have") && need["have"].is_string()) row["have"] = need["have"], row["from"] = "";
  const std::string have = row["have"].is_string() ? row["have"].get<std::string>() : "";
  if (!row["have"].is_null() && fits(have, range)) return row["state"] = "ok", row;
  if (!row["have"].is_null() && past(have, range)) return row["state"] = "newer", row;  // newer than wanted: never a downgrade
  const IndexOffer found = offered(indexes, kind, name, range);
  const auto& best = found.best;
  if (best) {
    row["state"] = row["have"].is_null() ? "missing" : "old";
    const auto* r = installed_package(best->first);
    const std::string at = r ? (*r)["version"].value_or(std::string()) : "";
    std::string why;
    if (!paperboat::needed(PAPERBOAT_VERSION, found.manifest->paperboat).empty() && !(r && at == best->second)) {
      why = waits_words(*found.manifest);  // no version in the range fits this Paperboat
    } else if (r && at == best->second) {
      const auto waits = std::ranges::find_if(s.addons, [&](const toml::table& x) {
        return x["kind"].value_or(std::string()) == kind && x["state"].value_or(std::string()) == "pending" && owned_by(x, best->first);
      });
      why = best->first + " " + at + " is installed";
      if (waits == s.addons.end()) why += " already";
      else if (const std::string held = (*waits)["why"].value_or(std::string()); held.starts_with("waits for an app that uses "))
        why += ": its " + kind + " " + held;
      else why += ": its " + kind + " waits for an app that takes " + kind;
    } else if (r && compare_versions(at, best->second) > 0) {
      why = best->first + " " + at + " is installed, newer than the " + best->second + " that has it: no step back is offered";
    } else if (!r) {
      if (const auto stops = stopped_here(indexes, best->first, best->second, s); !stops.empty()) why = stops.front();
    } else if (const json plan = package_plan(*found.manifest); !plan["ok"].get<bool>()) {
      why = plan["problems"][0].get<std::string>();
    }
    if (why.empty()) row["install"] = {{"package", best->first}, {"version", best->second}, {"update", r != nullptr}, {"index", found.index->source.name}};
    else row["why"] = why;
    return row;
  }
  if (found.known && found.paid_only && row["have"].is_null()) return row["state"] = "unlicensed", row;
  return row["state"] = !row["have"].is_null() ? "old" : found.known ? "missing"
                                                                     : "unknown",
         row;
}

// A hub's needs: `.paperboat/hub.toml [packages]`, an index package's range, or `{ path = "packages/<name>" }`, one that
// lives in the hub, wanted at exactly the version its manifest there says.
json hub_needs(const fs::path& hub, std::map<std::string, std::string>& paths_of) {
  const fs::path file = hub_toml_path(hub);
  const std::string text = hub_toml_text(hub, hub.string());
  toml::table t;
  try {
    t = toml::parse(text, file.string());
  } catch (const std::exception& e) {
    throw say("paperboat.msg.hub-unreadable", {{"file", file.string()}, {"error", e.what()}}, 2);
  }
  json needs = json::array();
  const auto* pk = t["packages"].as_table();
  if (!pk) return needs;
  const fs::path root = fs::weakly_canonical(hub);
  for (const auto& [k, v] : *pk) {
    const std::string name(k.str());
    if (name == "inherit_user") continue;  // a setting 0.12 wrote there: not a package
    if (!valid_addon_name(name)) throw say("paperboat.msg.hub-package-name", {{"file", file.string()}, {"name", name}}, 2);
    if (const auto r = v.value<std::string>()) {
      needs.push_back({{"kind", "package"}, {"name", name}, {"range", *r}});
    } else if (const auto* e = v.as_table(); e && (*e)["path"].is_string()) {
      const fs::path dir = fs::weakly_canonical(root / (*e)["path"].value_or(std::string()));
      const auto rel = dir.lexically_relative(root);
      if (rel.empty() || rel.begin()->string() == "..") throw say("paperboat.msg.hub-package-outside", {{"file", file.string()}, {"name", name}}, 2);
      std::string version;
      try {
        version = load_package(dir / "paperboat-package.toml").version;
      } catch (const std::exception& x) {
        throw say("paperboat.msg.hub-package-entry", {{"file", file.string()}, {"name", name}, {"error", x.what()}}, 2);
      }
      paths_of[name] = dir.string();
      needs.push_back({{"kind", "package"}, {"name", name}, {"range", version}});
    } else {
      throw say("paperboat.msg.hub-package-value", {{"file", file.string()}, {"name", name}}, 2);
    }
  }
  return needs;
}

// A newer row in words, the kit's two (needWords): a break (a newer major, before 1.0 a newer minor) warns; within a
// compatible version it only says so.
std::string newer_words(const std::string& have, const std::string& range) {
  const Past p = past_of(have, range);
  if (p.breaks || p.base.empty()) return "you have " + have + ", a newer major version: it may not open as made";
  return "you have " + have + ", newer than the " + p.base + " it was made with";
}

std::string need_words(const json& r) {
  const std::string what = r["name"].get<std::string>() + (r["range"].get<std::string>().empty() ? "" : " " + r["range"].get<std::string>());
  const std::string have = r["have"].is_string() ? r["have"].get<std::string>() : "";
  const std::string st = r["state"];
  std::string words = st == "ok"           ? "you have " + have
                      : st == "missing"    ? "isn't installed"
                      : st == "old"        ? "you have " + have + ", older"
                      : st == "newer"      ? newer_words(have, r["range"].get<std::string>())
                      : st == "unlicensed" ? "isn't available to you"
                      : st == "unreadable" ? r["why"].get<std::string>()
                                           : "isn't in any index you have";
  if (!r["install"].is_null())
    words += std::string(" · ") + (r["install"]["update"].get<bool>() ? "update " : "install ") + r["install"]["package"].get<std::string>() +
             (r["install"]["update"].get<bool>() ? " to " : " ") + r["install"]["version"].get<std::string>();
  else if (r.contains("why") && st != "unreadable") words += " · " + r["why"].get<std::string>();
  return what + ": " + words;
}

// A hub's own package (paperboat#259): yours only when installed from that folder (its name and its source: RFC §6.5).
// One from elsewhere is said (have, from) but isn't it: the hub's is offered beside it. The hub's at a newer version than
// the hub says is newer, never put back.
json check_hub_own(const json& need, const std::string& folder, const State& s) {
  const std::string name = need["name"], range = need.value("range", "");
  // its folder, said installed or not: what tells an app a hub's own from an index's (pb#349)
  json row = {{"kind", "package"}, {"name", name}, {"range", range}, {"state", "missing"}, {"have", nullptr}, {"from", nullptr}, {"install", nullptr}, {"path", folder}};
  bool ours = false;
  for (const auto& r : s.packages)
    if (r["name"].value_or(std::string()) == name) {
      const std::string source = r["source"].value_or(std::string());
      row["have"] = r["version"].value_or(std::string()), row["from"] = source;
      const fs::path at = folder_key(source);
      ours = !at.empty() && at == folder_key(folder);
      break;
    }
  const std::string have = row["have"].is_string() ? row["have"].get<std::string>() : "";
  if (ours && fits(have, range)) return row["state"] = "ok", row;
  if (ours && past(have, range)) return row["state"] = "newer", row;
  if (ours) row["state"] = "old";
  if (!have.empty() && !ours) row["clash"] = true;  // installing the hub's asks first: keep yours, or remove it (#315)
  row["install"] = {{"package", name}, {"version", range}, {"update", ours}, {"path", folder}};
  return row;
}

// A name as a person types it: small letters, without the "…" of a menu.
std::string as_typed(const std::string& name) {
  const std::string s = lower(name);
  return s.ends_with("…") ? s.substr(0, s.size() - 3) : s;
}

// What the search shows by name of what this Paperboat knows, but for `own` (what is checked is often installed too):
// the apps with their actions, the runtimes and the packages of the indexes, as they were read last.
std::map<std::string, std::string> names_known(const std::set<std::string>& own) {
  std::map<std::string, std::string> out;
  const auto add = [&](const std::string& name, const std::string& what) {
    if (!name.empty()) out.emplace(as_typed(name), what);
  };
  try {
    for (const auto& e : app_entries()) {
      const std::string name = e["name"].value_or(std::string()), label = e["label"].value_or(name);
      if (own.contains(name)) continue;
      for (const auto& n : {name, label}) add(n, "the app " + label);
      for (const auto& x : app_actions_json(e)) add(x["label"], "what " + label + " does, " + x["label"].get<std::string>());
    }
  } catch (const std::exception&) {  // a registry that can't be read: what else is here
  }
  const Catalog catalog = default_catalog();
  for (const Manifest& m : catalog.all())
    if (!own.contains(m.name))
      for (const auto& n : {m.name, m.label}) add(n, "the runtime " + m.label);
  try {
    for (const auto& li : load_indexes(false, false))
      for (const auto& e : li.index.entries)
        if (const PackageManifest* m = li.index.newest(e.name(), "", PAPERBOAT_VERSION); m && !own.contains(m->name))
          for (const auto& n : {m->name, m->label}) add(n, "the package " + (m->label.empty() ? m->name : m->label));
  } catch (const std::exception&) {
  }
  return out;
}

// `package check <a package's folder>` (or an index's entry, or a runtime.toml): the manifest itself, before it is
// published. Every key Paperboat doesn't know is named, those an install passes over too, and so are the manifests of
// the apps and runtimes the package's own folder holds.
int manifest_check(Args& a, const fs::path& file) {
  std::vector<std::string> problems, warnings;
  std::set<std::string> own;  // a package, and the app or runtime in it, often have one name
  const auto warn = [&](const fs::path& f, const std::vector<std::string>& said) {
    for (const auto& w : said) warnings.push_back(f.string() + ": " + w);
  };
  const auto unknown = [&](const fs::path& f, const std::vector<std::string>& keys) {
    for (const auto& k : keys) problems.push_back(f.string() + ": " + k + ": unknown (a typo, or a newer format?)");
  };
  const auto runtime = [&](const fs::path& f) -> std::string {
    try {
      const Manifest m = load_manifest(f);
      unknown(f, m.unknown);
      own.insert(m.name);
      warn(f, m.odd);
      warn(f, word_warnings({{"", m.label, !m.description.empty(), m.alias}}, own));
      return m.name;
    } catch (const ManifestError& e) {
      problems.emplace_back(e.what());
      return "";
    }
  };
  if (file.filename().string().ends_with("runtime.toml")) {
    const std::string name = runtime(file);
    return say_checked(a, file, name, problems, warnings);
  }
  PackageManifest p;
  try {
    p = load_package(file);
  } catch (const PackageError& e) {
    problems.emplace_back(e.what());
  }
  unknown(file, p.unknown);
  warn(file, p.odd);
  own.insert(p.name);
  const auto kinds = declared_kinds();
  std::vector<Findable> rows = {{"package.", p.label.empty() ? p.name : p.label, !p.description.empty(), p.alias}};
  for (std::size_t i = 0; i < p.addons.size() && p.addons.size() > 1; ++i) {  // one thing alone is found by its package
    const Addon& x = p.addons[i];
    own.insert(x.name);
    const auto h = std::ranges::find(kinds, x.kind, &KindHandler::kind);
    if (h == kinds.end() || (h->via != "app" && h->via != "runtime"))  // these two say it in a manifest of their own
      rows.push_back({"addon[" + std::to_string(i) + "].", x.name, !x.description.empty(), x.alias});
  }
  std::vector<std::string> unsaid;  // the blocks that have no words at all, on one line for each toolkit
  for (std::size_t i = 0; i < p.addons.size(); ++i) {
    const Addon& x = p.addons[i];
    if (x.kind != "toolkit") continue;  // whose blocks a search finds each by itself (list_rows)
    const std::string at = "addon[" + std::to_string(i) + "].blocks";
    std::string none;
    for (const auto& block : x.provides) {
      const auto w = std::ranges::find(x.blocks, block, &BlockWords::type);
      if (w == x.blocks.end()) none += (none.empty() ? "" : ", ") + block;
      else rows.push_back({at + "." + block + ".", w->label.empty() ? block : w->label, !w->description.empty(), w->alias});
    }
    if (!none.empty()) unsaid.push_back(at + ": missing: one sentence that says what it is for, of " + none + " (a Paperboat up to 0.15.0 refuses a manifest with [[addon.blocks]])");
  }
  if (!p.name.empty()) warn(file, word_warnings(rows, own)), warn(file, unsaid);
  for (std::size_t i = 0; i < p.addons.size(); ++i) {  // an example's `host`: its app's versions, and who can read it
    const Addon& x = p.addons[i];
    const auto h = std::ranges::find(kinds, x.kind, &KindHandler::kind);
    if (x.host.empty() || h == kinds.end() || h->via != "example") continue;
    const std::string at = file.string() + ": addon[" + std::to_string(i) + "].host: ";
    if (x.app.empty()) problems.push_back(at + "an example's host names versions of its app: name it too (app = \"…\")");
    if (const std::string from = paperboat::needed("0.0.0", p.paperboat); from.empty() || compare_versions(from, kExampleHostSince) < 0)
      problems.push_back(at + "a Paperboat before " + kExampleHostSince + " reads an example's host as its own version: paperboat = \">=" + kExampleHostSince +
                         "\" in [package] (with paperboat-package = 2)");
  }
  for (std::size_t i = 0; i < p.addons.size(); ++i) {
    const Addon& x = p.addons[i];
    if (x.source.type != "path") continue;
    const fs::path at = file.parent_path() / x.source.path;
    std::error_code ec;
    if (!fs::exists(at, ec)) {
      problems.push_back(file.string() + ": addon[" + std::to_string(i) + "].source.path: '" + x.source.path + "' isn't in the folder");
      continue;
    }
    const auto h = std::ranges::find(kinds, x.kind, &KindHandler::kind);
    if (h == kinds.end()) continue;
    if (h->via == "runtime") runtime(fs::is_directory(at, ec) ? at / "runtime.toml" : at);
    if (h->via != "app" || !fs::is_regular_file(at / "app.toml", ec)) continue;
    try {
      const toml::table t = toml::parse_file((at / "app.toml").string());
      std::ranges::copy(app_manifest_problems(t, at, "", true), std::back_inserter(problems));
      warn(at / "app.toml", app_word_warnings(t));
    } catch (const toml::parse_error& e) {
      problems.push_back((at / "app.toml").string() + ": " + std::string(e.description()));
    }
  }
  return say_checked(a, file, p.name, problems, warnings);
}

// `--needs`: what files need, as JSON: [{kind, name, range?, have?}].
json needs_list(const std::string& text) {
  json needs;
  try {
    needs = json::parse(text);
  } catch (const std::exception&) {
    throw say("paperboat.msg.needs-json-list", {}, 2);
  }
  if (!needs.is_array()) throw say("paperboat.msg.needs-list-form", {}, 2);
  for (const auto& n : needs)
    if (!n.is_object() || !n.value("kind", json()).is_string() || !n.value("name", json()).is_string() || n["name"].get<std::string>().empty() ||
        (n.contains("range") && !n["range"].is_string()) || (n.contains("have") && !n["have"].is_string() && !n["have"].is_null()))
      throw say("paperboat.msg.need-form", {{"need", n.dump()}}, 2);
  return needs;
}

// The installed package with this add-on, or one that provides it, and the add-on's version: by its kept manifest.
std::optional<std::tuple<std::string, std::string, std::string>> package_with(const std::string& kind, const std::string& name, const State& s) {
  for (const auto& r : s.packages) {
    const std::string package = r["name"].value_or(std::string()), version = r["version"].value_or(std::string());
    try {
      const PackageManifest m = load_package(kept_source(package, version) / "paperboat-package.toml");
      for (const Addon& x : m.addons)
        if (x.kind == kind && (x.name == name || std::ranges::find(x.provides, name) != x.provides.end())) return std::tuple{package, version, addon_version(x, m)};
    } catch (const PackageError&) {  // no kept copy it can read: as if it didn't say
    }
  }
  return std::nullopt;
}

// Packages by name (`control, optimization@^0.2.0`: without a range ^ and the version you have, else the index's newest), or
// the list `package check --needs` takes, as an app reads it from a file. Each is the package that brings it: the one you
// have it from, else the index's. One that no package has isn't refused: who made the file may have added it alone.
// A guest's names only packages a guest may be told of, and no network is asked for them: one that only the host has is
// in no package.
MadeNeeds made_needs(const std::string& text, const std::string& package, const std::optional<fs::path>& guest) {
  json needs = json::array();
  const auto at = text.find_first_not_of(" \t\n");
  const bool from_files = at != std::string::npos && (text[at] == '[' || text[at] == '{');
  if (from_files) {
    needs = needs_list(text);
  } else {
    std::istringstream names(text);
    for (std::string one; std::getline(names, one, ',');) {
      one.erase(0, one.find_first_not_of(" \t"));
      one.erase(one.find_last_not_of(" \t") + 1);
      const auto [name, range] = spec(one);
      needs.push_back({{"kind", "package"}, {"name", name}, {"range", range}});
    }
  }
  MadeNeeds out;
  State s = load_all();
  if (guest) std::erase_if(s.packages, [&, sources = index_sources()](const toml::table& r) { return !guest_told(*guest, whose(r, sources)); });
  std::optional<std::vector<LoadedIndex>> indexes;  // read only for what isn't here
  const auto add = [&](const std::string& name, const std::string& range) {
    if (name == package) return;  // one of its own parts
    std::string& r = out.packages[name];
    if (r.empty()) r = range;
    else if (r != range) r += " " + range;  // two files, two ranges: both hold
  };
  for (const auto& n : needs) {
    const std::string kind = n["kind"].get<std::string>(), name = n["name"].get<std::string>();
    std::string range = n.value("range", "");
    // from a file somebody else may have made, and into the manifest: plain names only
    if (!valid_addon_name(kind) || !valid_addon_name(name)) throw say("paperboat.msg.needs-names", {{"need", n.dump()}}, 2);
    if (!valid_range(range)) {
      if (!from_files) throw say("paperboat.msg.needs-range", {{"name", name}, {"range", range}}, 2);
      range.clear();  // a file was saved with it, and needs the add-on all the same: as one with no range
    }
    if (kind == "package") {
      const auto have = std::ranges::find_if(s.packages, [&](const toml::table& r) { return r["name"].value_or(std::string()) == name; });
      if (have != s.packages.end()) {
        add(name, range.empty() ? "^" + (*have)["version"].value_or(std::string()) : range);
        continue;
      }
    } else if (const auto have = package_with(kind, name, s)) {
      // the range is the add-on's: it is the package's too where the two have one version
      const auto& [from, version, addon] = *have;
      add(from, !range.empty() && addon == version ? range : "^" + version);
      continue;
    }
    if (!indexes) {
      indexes = load_indexes(!guest);
      if (guest) std::erase_if(*indexes, [](const LoadedIndex& li) { return !li.source.platform; });
    }
    if (const IndexOffer found = offered(*indexes, kind, name, range); found.best) {
      const auto& [from, version] = *found.best;
      add(from, !range.empty() && (kind == "package" || found.addon == version) ? range : "^" + version);
      continue;
    }
    if (kind == "package") throw say("paperboat.msg.needs-unknown", {{"package", name}, {"range", range.empty() ? "" : " " + range}}, 2);
    out.unpackaged.push_back({{"kind", kind}, {"name", name}, {"why", said::words("paperboat.msg.needs-unpackaged", {{"package", package}, {"kind", kind}, {"name", name}})}});
  }
  return out;
}

std::string label_of(const std::string& name, const std::string& version);  // below, with what messages call a package

// The label a package has in the indexes, at `version` or at its newest; "" when that one says none.
std::string index_label(const std::vector<LoadedIndex>& indexes, const std::string& name, const std::string& version = "") {
  const PackageManifest* found = nullptr;
  for (const auto& li : indexes)
    for (const auto& e : li.index.entries)
      if (e.name() == name && (version.empty() || e.manifest.version == version) && owner_of(indexes, name) == &li &&
          (!found || compare_versions(e.manifest.version, found->version) > 0))
        found = &e.manifest;
  return found ? found->label : "";
}

// What a row of `package check` says beside each package it names, where one has it (never made up): `label` on the
// install it offers, and on the row itself when the need is a package: what you have calls it, else what would go in.
// `folder`: a hub's own package, called by what the hub's folder says.
void label_packages(json& row, const std::string& folder, const State& s, const std::vector<LoadedIndex>& indexes) {
  std::string own;
  if (!folder.empty()) try {
      own = load_package(fs::path(folder) / "paperboat-package.toml").label;
    } catch (const PackageError&) {  // no longer readable: called by its name
    }
  std::string offered;
  if (row["install"].is_object()) {
    offered = folder.empty() ? index_label(indexes, row["install"]["package"].get<std::string>(), row["install"]["version"].get<std::string>()) : own;
    if (!offered.empty()) row["install"]["label"] = offered;
  }
  if (row["kind"] != "package") return;
  const std::string name = row["name"].get<std::string>();
  std::string label = own;
  if (folder.empty()) {
    for (const auto& r : s.packages)
      if (r["name"].value_or(std::string()) == name) label = label_of(name, r["version"].value_or(std::string()));
    if (label.empty()) label = offered.empty() ? index_label(indexes, name) : offered;
  }
  if (!label.empty()) row["label"] = label;
}

int package_check(Args& a) {
  if (std::error_code ec; !a.has("--needs") && !a.arg(0).empty()) {
    const fs::path at = fs::absolute(a.arg(0)).lexically_normal();
    if (fs::is_regular_file(at, ec)) return manifest_check(a, at);
    if (!fs::exists(hub_toml_path(at), ec) && fs::is_regular_file(at / "paperboat-package.toml", ec)) return manifest_check(a, at / "paperboat-package.toml");
  }
  json needs;
  std::map<std::string, std::string> paths_of;  // a hub's own package → its folder there
  if (a.has("--needs")) {
    needs = needs_list(a.get("--needs"));
  } else if (!a.arg(0).empty()) {
    needs = hub_needs(fs::absolute(a.arg(0)), paths_of);
  } else {
    throw say("paperboat.msg.check-what", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  }
  std::optional<HubInfo> check_hub = active_hub(a);
  if (!check_hub && !a.has("--needs") && !a.arg(0).empty()) check_hub = read_hub(a.arg(0));
  const State s = load_all();
  const auto indexes = needs.empty() ? std::vector<LoadedIndex>{} : load_indexes();
  json out = json::array();
  for (const auto& n : needs) {
    const std::string range = n.value("range", "");
    if (!valid_range(range)) {  // that need's row says so; the others are checked (QA's N3: one refused the whole list)
      out.push_back({{"kind", n["kind"]}, {"name", n["name"]}, {"range", range}, {"state", "unreadable"}, {"have", nullptr}, {"from", nullptr}, {"install", nullptr}, {"why", "'" + range + "' isn't a range Paperboat reads"}});
      continue;
    }
    const auto p = paths_of.find(n["name"].get<std::string>());
    out.push_back(p == paths_of.end() ? check_need(n, s, indexes) : check_hub_own(n, p->second, s));
  }
  for (auto& row : out) {
    const auto p = paths_of.find(row["name"].get<std::string>());
    label_packages(row, p == paths_of.end() ? "" : p->second, s, indexes);
  }
  if (a.json_out) return print_json(out), 0;
  if (out.empty()) return std::cout << "Nothing is needed\n", 0;
  for (const auto& r : out) std::cout << need_words(r) << "\n";
  return 0;
}

int package_info(Args& a) {
  if (a.has("--from")) return package_manifest_info(a);  // a Paperboat package; else Julia's General, until pb#254
  const Manifest m = searched(need_arg(a, "runtime"));
  const std::string want = a.arg(1);
  if (want.empty()) throw say("paperboat.msg.which", {{"what", "package"}, {"command", a.cmd->name}, {"args", a.cmd->args}}, 2);
  json stale;
  const auto reg = general(false, stale);
  auto it = reg.find(want);
  if (it == reg.end()) it = std::ranges::find_if(reg, [&](const auto& e) { return lower(e.first) == lower(want); });
  if (it == reg.end()) throw say("paperboat.msg.no-registry-package", {{"package", want}}, 2);
  const auto& [name, e] = *it;
  const fs::path file = registry_cache() / "packages" / (name + ".json");
  json p;
  try {
    p = json::parse(read_file(file));
  } catch (...) {}
  const auto [text, old] = kept_a_day(file, a.has("--refresh") || p.contains("github_error"), [&](bool have) { return fetch_julia_package(name, e.first, e.second, !a.has("--refresh"), have).dump(); });
  p = json::parse(text);
  p["runtime"] = m.name;  // the one asked for: the copy kept is the registry's, for every runtime that searches it
  p["stale"] = old.is_null() ? stale : old;
  if (a.json_out) return print_json(p), 0;
  std::cout << name << " " << p["latest"].get<std::string>() << (p["stars"].is_number() ? " · " + std::to_string(p["stars"].get<long>()) + " stars" : "")
            << (p["stale"].is_null() ? "" : " (the last copy: " + stale_words(p["stale"]) + ")") << "\n"
            << p["url"].get<std::string>() << "\n";
  if (!p["description"].get<std::string>().empty()) std::cout << "\n"
                                                              << p["description"].get<std::string>() << "\n";
  if (!p["topics"].empty()) {
    std::cout << "\ntopics:";
    for (const auto& t : p["topics"]) std::cout << " " << t.get<std::string>();
    std::cout << "\n";
  }
  if (!m.packages->kind.empty()) std::cout << "\nadd it: paperboat addon add " << m.packages->kind << " " << name << "\n";
  return 0;
}

// ── Paperboat ──

// settings.json (paperboat-ui#124): every app's and the Launcher's settings; the kit's schema says what each is.
// `settings` prints it; `settings set [<json>]` merges a patch (the argument, else stdin: no size limit; its keys, any
// JSON value, null drops one) over the file as it is, under a lock, with `rev` one more, written whole, synced and
// renamed. The one writer every app's server and the Launcher use, so two changes at once both land (last writer wins
// per key) and a reader can tell the newer of two copies. Nothing is ever written over a file it can't read.
fs::path settings_file() { return paths::home() / "settings.json"; }
// The file as it is: {} when there is none; a file that isn't a JSON object is no settings (`broken`).
// JSON nested no deeper than any setting (64): deeper is no settings (`deep`), refused before it is built (parsing one
// 100 000 deep overran the stack)
json parse_settings_json(const std::string& text, bool* deep = nullptr) {
  struct TooDeep {};
  try {
    return json::parse(text, [](int depth, json::parse_event_t, json&) {
      if (depth > 64) throw TooDeep{};
      return true; }, false);
  } catch (const TooDeep&) {
    if (deep) *deep = true;
    return json::value_t::discarded;
  }
}
json read_settings(bool* broken = nullptr) {
  std::ifstream in(settings_file());
  if (!in) return json::object();
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  json j = parse_settings_json(text);
  if (broken) *broken = !j.is_object() && text.find_first_not_of(" \t\r\n") != std::string::npos;
  return j.is_object() ? j : json::object();
}
int paperboat_settings(Args& a) {
  if (a.arg(0) == "set") {
    const std::string text = !a.arg(1).empty() ? a.arg(1) : std::string(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    bool deep = false;
    const json patch = parse_settings_json(text, &deep);
    if (deep) throw say("paperboat.msg.settings-deep", {}, 2);
    if (!patch.is_object()) throw say("paperboat.msg.settings-object", {}, 2);
    const FileLock lock(paths::home() / "settings.json.lock");
    // with the lock held no writer is mid-write: a temp file still here is one a killed writer left
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(paths::home(), ec)) {
      const std::string n = e.path().filename().string();
      if (n.starts_with("settings.json.") && n.ends_with(".tmp")) fs::remove(e.path(), ec);
    }
    bool broken = false;
    json s = read_settings(&broken);
    if (broken) {   // someone's settings, unreadable: kept aside, never written over; the next change starts afresh
      const fs::path kept = settings_file().string() + ".bad-" + std::to_string(std::time(nullptr));
      fs::rename(settings_file(), kept);
      throw say("paperboat.msg.settings-not-json", {{"file", settings_file().string()}, {"kept", kept.string()}});
    }
    // "$fill": true: a one-time move from an app's old place (paperboat-ui#124), merged under this same lock: only keys
    // the file hasn't, a table's names it hasn't (the editor's own themes); what is there, whoever put it, stays
    const bool fill = patch.value("$fill", false);
    for (const auto& [k, v] : patch.items())
      if (k == "version" || k == "rev" || k == "$fill") continue;
      else if (fill && s.contains(k)) {
        if (s[k].is_object() && v.is_object())
          for (const auto& [name, t] : v.items())
            if (!s[k].contains(name)) s[k][name] = t;
      } else if (v.is_null()) s.erase(k);
      else s[k] = v;   // a value of any kind (the editor's own themes are a table): the kit's schema checks them
    s["version"] = 1;
    s["rev"] = (s.contains("rev") && s["rev"].is_number_integer() ? s["rev"].get<std::int64_t>() : 0) + 1;
    write_whole(settings_file(), s.dump(2) + "\n", {0600, {}});
  } else if (!a.arg(0).empty()) {
    throw say("paperboat.msg.usage", {{"command", "settings"}, {"args", "[set [<json>]]"}}, 2);
  }
  print_json(read_settings());
  return 0;
}

int paperboat_channel(Args& a) {
  const std::string want = a.arg(0);
  if (!want.empty()) {
    if (want != "release" && want != "beta" && want != "dev") throw say("paperboat.msg.bad-channel", {}, 2);
    write_whole(config_file(), "channel = \"" + want + "\"\n");
    list_touched();  // which apps have a release to install
  }
  if (a.json_out) return print_json({{"channel", channel()}}), 0;
  std::cout << channel() << "\n";
  return 0;
}

// ── update --install (pb#94): update.hpp chooses, checks and builds the command; this runs them ──

// How Paperboat is installed here. Only the installed CLI updates itself: a build from source (any other
// folder) updates its checkout. $PAPERBOAT_UPDATE_SYSTEM ("rpm x86_64 cli devel") stands in for the probe.
update::System this_system() {
  if (const char* t = std::getenv("PAPERBOAT_UPDATE_SYSTEM"); t && *t) return update::parse_system(t);
  utsname u{};
  ::uname(&u);
  update::System s{.kind = "", .arch = u.machine, .parts = {}};
  std::error_code ec;
#ifdef __APPLE__
  if (!fs::equivalent(paths::exe_dir(), "/usr/local/bin", ec)) return s;
  if (ProcessRunner::run_sync({"pkgutil", "--pkg-info", "org.paperboatlab.paperboat.cli"}).ok()) s.kind = "pkg", s.parts = {"cli", "devel"};
  if (!s.kind.empty() && fs::exists("/Applications/paperboat-launcher.app", ec)) s.parts.push_back("launcher");  // the dmg's (pb#116)
#else
  if (!fs::equivalent(paths::exe_dir(), "/usr/bin", ec)) return s;
  for (const std::string p : {"cli", "devel", "launcher"}) {
    if (ProcessRunner::run_sync({"rpm", "-q", "paperboat-" + p}).ok()) s.kind = "rpm", s.parts.push_back(p);
    else if (ProcessRunner::run_sync({"dpkg-query", "-W", "-f", "${Status}", "paperboat-" + p}).stdout_text.ends_with("install ok installed"))
      s.kind = "deb", s.parts.push_back(p);
  }
#endif
  return s;
}

std::string megabytes(std::int64_t n) {
  std::ostringstream o;
  o << std::fixed << std::setprecision(1) << static_cast<double>(n) / 1e6;
  return o.str();
}

// curl for a release's file: https only, redirects too, unless $PAPERBOAT_GITHUB_API stands in for GitHub (the tests' file://)
std::vector<std::string> release_curl(std::initializer_list<std::string> args) {
  std::vector<std::string> c{"-fsSL"};
  if (const char* api = std::getenv("PAPERBOAT_GITHUB_API"); !api || !*api) c.insert(c.end(), {"--proto", "=https", "--proto-redir", "=https"});
  c.insert(c.end(), args);
  return c;
}

// curl `f` to `to` (`to`.part until it is whole), saying how far on stderr: a line at each tenth.
void download(const update::Asset& f, const fs::path& to) {
  fs::path part = to;
  part += ".part";
  std::error_code ec;
  fs::remove(part, ec);
  ProcessResult r;
  std::optional<network::Interrupted> ended;
  std::atomic<bool> done{false};
  std::jthread t([&] {
    try {
      r = network::curl(release_curl({"--retry", "2", "-o", part.string(), f.url}), network::kDownload);
    } catch (const network::Interrupted& i) {
      ended = i;
    }
    done = true;
  });
  const console::Progress line("download " + f.name);
  std::cerr << "downloading " << f.name << (f.size ? ": 0.0 of " + megabytes(f.size) + " MB" : "") << "\n";
  for (std::int64_t tenth = 0; !done;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto got = static_cast<std::int64_t>(fs::file_size(part, ec));
    if (ec || !f.size || got * 10 / f.size <= tenth || got >= f.size) continue;
    tenth = got * 10 / f.size;
    std::cerr << "downloading " << f.name << ": " << megabytes(got) << " of " << megabytes(f.size) << " MB\n";
  }
  t.join();
  if (ended || !r.ok()) {
    fs::remove(part, ec);
    if (ended) throw *ended;
    throw say("paperboat.msg.download-failed-why", {{"file", f.name}, {"error", r.stderr_text.substr(0, r.stderr_text.find('\n'))}});
  }
  if (f.size) std::cerr << "downloading " << f.name << ": " << megabytes(f.size) << " of " << megabytes(f.size) << " MB\n";
  fs::rename(part, to);
}

// Run the install command. On a terminal it has the terminal (pkexec asks there without a desktop's agent);
// else its words go to stderr, line by line. Returns the exit code and the last lines it said.
std::pair<int, std::string> run_installer(const std::vector<std::string>& argv, bool terminal) {
  std::vector<std::string> cmd = argv;
  if (const char* r = std::getenv("PAPERBOAT_UPDATE_RUNNER"); r && *r) cmd.insert(cmd.begin(), r);  // the tests' stand-in
  if (terminal) {
    std::vector<char*> args;
    for (auto& w : cmd) args.push_back(w.data());
    args.push_back(nullptr);
    // spawned, not forked: posix_spawnp says why a command can't be run, so no child has to print it
    pid_t pid = -1;
    if (const int no = ::posix_spawnp(&pid, args[0], nullptr, nullptr, args.data(), environ); no != 0) {
      std::cerr << "paperboat: " << cmd[0] << ": " << std::strerror(no) << "\n";
      return {127, ""};
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    return {WIFEXITED(status) ? WEXITSTATUS(status) : 1, ""};
  }
  std::deque<std::string> said;
  const int code = ProcessRunner::run_stream(cmd, {}, {}, [&](std::string_view, std::string_view l) {
    std::cerr << l << "\n";
    said.emplace_back(l);
    if (said.size() > 12) said.pop_front(); }, {}, /*forward_signals=*/true);
  std::string tail;
  for (const auto& l : said) tail += l + "\n";
  return {code, tail};
}

// The release's published SHA-256 of each file: GitHub's digest, else the release's SHA256SUMS (package.yml).
std::map<std::string, std::string> release_sums(const std::vector<update::Asset>& files, const std::vector<update::Asset>& want) {
  if (std::ranges::all_of(want, [](const update::Asset& f) { return !update::expected_sha256(f, {}).empty(); })) return {};
  const auto it = std::ranges::find(files, std::string("SHA256SUMS"), &update::Asset::name);
  if (it == files.end()) return {};
  const auto r = network::curl(release_curl({it->url}), network::kInstallSums);
  if (!r.ok()) throw say("paperboat.msg.download-failed", {{"file", "the release's SHA256SUMS"}});
  return update::parse_sums(r.stdout_text);
}

json update_install(Args& a, const json& newest, const std::string& ch) {
  const update::System sys = this_system();
  if (sys.kind.empty() || sys.parts.empty())
    throw say("paperboat.msg.not-from-package", {{"path", (paths::exe_dir() / "paperboat").string()}, {"url", newest["url"].get<std::string>()}});
  const std::string version = newest["version"].get<std::string>();
  const auto files = release_files(newest);
  std::vector<update::Asset> want;
  try {
    want = update::choose(files, sys);
  } catch (const std::runtime_error& e) {
    throw say("paperboat.msg.update-no-file", {{"error", e.what()}, {"url", newest["url"].get<std::string>()}});
  }
  const auto sums = release_sums(files, want);
  for (const auto& f : want)
    if (update::expected_sha256(f, sums).empty()) throw say("paperboat.msg.update-no-sha", {{"file", f.name}});
  std::int64_t total = 0;
  for (const auto& f : want) total += f.size;

  // nothing downloads before the user agrees: --yes (the Launcher's Update now), or y on a terminal
  const bool terminal = !a.json_out && ::isatty(0) && ::isatty(1);
  if (!a.has("--yes")) {
    if (!terminal) throw say("paperboat.msg.update-needs-yes", {{"version", version}}, 2);
    std::cout << "Install Paperboat " << version << " from the " << ch << " channel (" << want.size() << (want.size() == 1 ? " package, " : " packages, ")
              << megabytes(total) << " MB)? It asks for your password. [y/N] " << std::flush;
    std::string yes;
    std::getline(std::cin, yes);
    if (yes != "y" && yes != "Y" && yes != "yes") throw say("paperboat.msg.update-declined", {}, 1, {{"cancelled", true}});
  }

  const fs::path dir = paths::home() / "cache" / "updates" / version;
  // what an update that failed, or was replaced by a newer one, had downloaded goes (#687); a dismissed password keeps its
  // packages, so that asking again downloads nothing
  struct Downloads {
    fs::path dir;
    bool keep = false;
    ~Downloads() {
      std::error_code gone;
      if (!keep) fs::remove_all(dir, gone);
    }
  } downloads{dir};
  for (std::error_code ec; const auto& d : fs::directory_iterator(dir.parent_path(), ec))
    if (std::error_code gone; d.path() != dir) fs::remove_all(d.path(), gone);
  fs::create_directories(dir);
  std::vector<fs::path> got;
  for (const auto& f : want) {
    const fs::path to = dir / f.name;
    std::error_code ec;
    if (!fs::exists(to, ec) || update::sha256_file(to) != update::expected_sha256(f, sums)) download(f, to);  // a kept whole one is reused
    if (update::sha256_file(to) != update::expected_sha256(f, sums)) {
      fs::remove(to, ec);
      throw say("paperboat.msg.update-sha-mismatch", {{"file", f.name}});
    }
    std::cerr << "checked " << f.name << ": SHA-256 matches the release\n";
    got.push_back(to);
  }

  std::vector<std::string> sha256;
  for (const auto& f : want) sha256.push_back(update::expected_sha256(f, sums));
  const auto argv = update::install_argv(sys, got, sha256);
  std::cerr << "installing: " << argv[0] << " asks for your password\n";
  const auto [code, said] = run_installer(argv, terminal && sys.kind != "pkg");  // osascript asks in a dialog: its words are read
  switch (update::outcome(sys, code, said)) {
    case update::Outcome::cancelled:
      downloads.keep = true;
      throw say("paperboat.msg.update-cancelled", {{"version", PAPERBOAT_VERSION}}, 1, {{"cancelled", true}});
    case update::Outcome::failed:
      throw say("paperboat.msg.update-install-failed", {{"installer", argv[0]}, {"code", std::to_string(code)}, {"version", PAPERBOAT_VERSION}, {"said", said.empty() ? "" : ":\n" + said}});
    case update::Outcome::launcher_failed:
      throw say("paperboat.msg.launcher-not-updated", {{"version", version}, {"said", said}}, 1, {{"installed", version}});
    case update::Outcome::installed:
      break;
  }
  json names = json::array();
  for (const auto& f : want) names.push_back(f.name);
  // paperboatd keeps running the old binary until it restarts, and a restart ends its instances
  json daemon = nullptr;
  try {
    ControlClient c(a.socket(), false);
    const std::string v = c.call("hello")["version"];
    daemon = {{"version", v}, {"older", compare_versions(v, version) < 0}, {"instances", c.call("ps")}, {"restarted", false}};
  } catch (const ControlError&) {
  } catch (const std::runtime_error& e) {  // the runtime dir refused (pb#176): installed all the same, no paperboatd to ask
    return {{"installed", version}, {"previous", PAPERBOAT_VERSION}, {"files", names}, {"daemon", nullptr}, {"daemon_error", e.what()}};
  }
  // the one before, when nothing runs in it, stops now: the next client starts this version's (QA of 0.5.0, B1)
  if (daemon.is_object() && daemon["version"] != version) daemon["restarted"] = stop_paperboatd(a, true) == 0;
  return {{"installed", version}, {"previous", PAPERBOAT_VERSION}, {"files", names}, {"daemon", daemon}};
}

// The releases with the packages this computer's Paperboat takes (update::choose): a release is out with Linux's before
// macOS's are added to it, and until its files are there one is neither offered nor said, the newest with them is. Every
// release when none has them, or from a build with no package of ours.
std::vector<json> with_packages(const std::vector<json>& list, const update::System& sys) {
  std::vector<json> out;
  for (const auto& r : list) {
    try {
      update::choose(release_files(r), sys);
      out.push_back(r);
    } catch (const std::runtime_error&) {
    }
  }
  return out.empty() ? list : out;
}

int paperboat_update(Args& a) {
  // Releases are packages (rpm, deb, pkg): --check finds the newest, --install installs it (pb#94).
  const std::string ch = channel();
  const bool install = a.has("--install");
  if (install && ch == "dev") throw say("paperboat.msg.dev-channel", {}, 2);
  // the channel's offer (channel.hpp); on dev, Paperboat has no nightly (its CI is too long): main's newest commit,
  // which Update opens on GitHub. main holds the next version, so it is newer than every release and beta: offered when
  // this build isn't of it, and, from a build whose commit isn't known (a package from before 0.8.0 recorded none),
  // only when a release or beta is newer than this one (main is newer still); never on every check (P2 of the QA)
  json newest = nullptr, by_channel = json::object(), stale = nullptr;
  bool behind = false;
  const update::System sys = this_system();
  // GitHub didn't answer (its limit, or no network), so what was kept says nothing of today: no "up to date" from it. It says
  // it couldn't ask, why, and when it asks again (#623)
  const auto unanswered = [&] { return say(stale["reason"] == "limit" ? "paperboat.msg.update-check-limit" : "paperboat.msg.update-check-offline", {{"when", when_words(stale["retry"].get<std::time_t>())}}); };
  try {
    if (ch == "dev") {
      const json c = main_commit("paperboatlab/paperboat", {}, &stale);
      const std::string sha = text_of(c, "sha"), mine = paperboat_commit();
      newest = {{"version", "main " + sha.substr(0, 7)}, {"commit", sha}, {"url", text_of(c, "html_url")}, {"date", c.contains("commit") ? text_of(c["commit"].contains("committer") ? c["commit"]["committer"] : json(), "date") : std::string()}};
      if (!mine.empty()) behind = !sha.empty() && sha != mine;
      else {
        const auto list = with_packages(releases_list("paperboatlab/paperboat", {}, &stale), sys);
        by_channel = newest_by_channel(list);
        behind = !sha.empty() && channels::offer("dev", PAPERBOAT_VERSION, as_releases(list)).has_value();
      }
      by_channel["dev"] = newest;
    } else {
      const auto list = with_packages(releases_list("paperboatlab/paperboat", {}, &stale), sys);
      newest = release_of(list, channels::newest(ch, as_releases(list)));
      behind = channels::offer(ch, PAPERBOAT_VERSION, as_releases(list)).has_value();
      by_channel = newest_by_channel(list);
    }
  } catch (const Failure&) {  // nothing kept to read, and GitHub not asked: the same words
    if (!stale.is_null()) throw unanswered();
    throw;
  }
  if (!stale.is_null()) throw unanswered();
  json out = {{"channel", ch}, {"current", PAPERBOAT_VERSION}, {"commit", paperboat_commit()}, {"newest", newest}, {"channels", by_channel}, {"update", behind}};
  if (behind && ch != "dev") {  // whether --install can install it here: a package of ours is (a build from source can't)
    out["installable"] = !sys.kind.empty() && !sys.parts.empty();
  }
  if (install && behind) {
    out.update(update_install(a, newest, ch));
    if (a.json_out) return print_json(out), 0;
    std::cout << "Paperboat " << out["installed"].get<std::string>() << " is installed. Restart the Launcher to use it.\n";
    if (out.contains("daemon_error")) std::cout << "paperboatd can't run here: " << out["daemon_error"].get<std::string>() << "\n";
    if (out["daemon"].is_object() && out["daemon"]["version"] != out["installed"] && !out["daemon"]["restarted"].get<bool>()) {
      const auto n = running_in(out["daemon"]["instances"]);
      std::cout << "paperboatd " << out["daemon"]["version"].get<std::string>() << " still runs: paperboat daemon stop restarts it"
                << (n ? " and ends its " + std::to_string(n) + (n == 1 ? " running runtime" : " running runtimes") : "") << " (it starts when needed).\n";
    }
    return 0;
  }
  if (a.json_out) return print_json(out), 0;
  if (ch == "dev") {
    if (!behind) return std::cout << (paperboat_commit()[0] ? "Paperboat is built from main's newest commit.\n" : "Paperboat: nothing newer on dev.\n"), 0;
    std::cout << "main is at " << newest["commit"].get<std::string>().substr(0, 7) << ": " << newest["url"].get<std::string>() << "\n";
    // a package of ours has no checkout to update: main has no package (beta and release have)
    if (this_system().kind.empty()) std::cout << "The dev channel builds from main: update your checkout.\n";
    else std::cout << "Paperboat has no package of main: build it from a checkout, or take packages on beta (paperboat channel beta).\n";
    return 0;
  }
  if (newest.is_null()) return std::cout << "Paperboat has no release yet.\n", 0;
  if (!behind) return std::cout << "Paperboat " << PAPERBOAT_VERSION << ": nothing newer on " << ch << ".\n", 0;
  std::cout << "Paperboat " << newest["version"].get<std::string>() << " is out (you have " << PAPERBOAT_VERSION << "): "
            << newest["url"].get<std::string>() << "\n";
  if (!a.has("--check")) std::cout << "Install it: paperboat update --install\n";
  return 0;
}

int paperboat_about(Args& a) {
  json about = {{"paperboat", PAPERBOAT_VERSION}, {"channel", channel()}, {"daemon", nullptr}, {"home", paths::home().string()}, {"apps", json::array()}, {"toolkits", json::array()}, {"release_page", nullptr}};
  // the page of this version's release, by what the last update check kept: no request (#750)
  if (const auto kept = kept_releases("paperboatlab/paperboat"))
    for (const auto& url : release_pages(*kept, {PAPERBOAT_VERSION})) about["release_page"] = url;
  try {
    ControlClient c(a.socket(), false);
    const json h = c.call("hello");
    about["daemon"] = {{"version", h["version"]}, {"pid", h["pid"]}, {"runtimes", c.call("runtimes.list")["runtimes"].size()}};
  } catch (const ControlError&) {
    if (const int pid = unreachable_daemon(a).pid) about["daemon_unreachable"] = pid;
  } catch (const std::runtime_error& e) {  // the runtime dir refused (pb#176): no paperboatd can be reached here, and why
    about["daemon_error"] = e.what();
  }
  for (const auto& e : app_entries())
    if (json i = installed(e["name"].value_or(std::string())); !i.is_null()) about["apps"].push_back({{"name", e["name"].value_or(std::string())}, {"version", i["version"]}, {"from", i["from"]}});
  // the installed toolkits, each with the version its install wrote (.paperboat-toolkit.json; none from a checkout)
  for (const auto& n : installed_toolkits()) {
    std::string version;
    try {
      std::ifstream in(paths::home() / "toolkits" / n / ".paperboat-toolkit.json");
      if (in) version = json::parse(in).value("version", std::string());
    } catch (const json::exception&) {
    }
    about["toolkits"].push_back({{"name", n}, {"version", version}});
  }
  if (a.json_out) return print_json(about), 0;
  std::cout << "paperboat " << PAPERBOAT_VERSION << " (" << channel() << ")\n";
  if (about.contains("daemon_error")) std::cout << "paperboatd can't run here: " << about["daemon_error"].get<std::string>() << "\n";
  else if (about.contains("daemon_unreachable")) std::cout << unreachable_words(about["daemon_unreachable"].get<int>());
  else if (about["daemon"].is_null()) std::cout << "paperboatd not running (it starts when needed)\n";
  else std::cout << "paperboatd " << about["daemon"]["version"].get<std::string>() << ", " << paperboat::text::count_of(about["daemon"]["runtimes"].get<std::size_t>(), "runtime")
                 << other_version(about["daemon"]["version"]) << "\n";
  std::cout << "apps:";
  for (const auto& x : about["apps"]) std::cout << " " << x["name"].get<std::string>() << " " << (x["from"].get<std::string>().empty() ? x["version"].get<std::string>() : "(checkout)");
  std::cout << (about["apps"].empty() ? " none installed\n" : "\n") << "toolkits:";
  for (const auto& t : about["toolkits"])
    std::cout << " " << t["name"].get<std::string>() << (t["version"].get<std::string>().empty() ? "" : " " + t["version"].get<std::string>());
  std::cout << (about["toolkits"].empty() ? " none installed\n" : "\n");
  return 0;
}

int paperboat_daemon(Args& a) {
  const std::string sub = a.arg(0).empty() ? "status" : a.arg(0);
  if (sub == "status") {
    try {
      ControlClient c(a.socket(), false);
      const json r = c.call("hello");
      if (a.json_out) return print_json(r), 0;
      std::cout << "paperboatd " << r["version"].get<std::string>() << " (pid " << r["pid"] << ") on " << a.socket().string() << other_version(r["version"]) << "\n";
      return 0;
    } catch (const ControlError&) {
      if (const int pid = unreachable_daemon(a).pid) {
        if (a.json_out) return print_json({{"running", true}, {"reachable", false}, {"pid", pid}}), 1;
        std::cout << unreachable_words(pid);
        return 1;
      }
      if (a.json_out) return print_json({{"running", false}}), 1;
      std::cout << "paperboatd is not running (it starts when needed)\n";
      return 1;
    }
  }
  if (sub == "stop") {
    // --if-idle: only when nothing runs in it (the package's %posttrans after an upgrade, cmake/cli-posttrans.sh)
    pid_t still = 0;
    const auto stopped = [&] {
      if (still) throw say("paperboat.msg.daemon-not-stopped", {{"pid", std::to_string(still)}});
      if (a.json_out) print_json({{"stopped", true}});
      return 0;
    };
    // the Launcher's runs end with it: a station's process isn't in paperboatd, and nothing else would end it
    if (!a.has("--if-idle"))
      for (const auto& s : sessions())
        if (s.contains("run")) stop_session(s);
    if (const DaemonLock lock = unreachable_daemon(a); lock.held) {
      if (!lock.pid) throw say("paperboat.msg.daemon-lock-held", {{"lock", a.socket().string() + ".lock"}});
      const std::string named = "paperboatd (pid " + std::to_string(lock.pid) + ")";
      if (a.has("--if-idle")) {
        if (a.json_out) return print_json({{"stopped", false}, {"reachable", false}, {"pid", lock.pid}}), 1;
        std::cout << named << " keeps running: no command can reach it, so paperboat can't tell whether a runtime runs in it\n";
        return 1;
      }
      ::kill(lock.pid, SIGTERM);  // it ends its runtimes itself, as after a shutdown
      if (!paperboatd_went(a, lock.pid)) still = lock.pid;
      else if (!a.json_out) std::cout << "stopped " << named << ", which no command could reach\n";
      return stopped();
    }
    std::string v;
    if (a.has("--if-idle")) try {
        v = ControlClient(a.socket(), false).call("hello").value("version", std::string());
      } catch (const ControlError&) {
      }
    if (const auto n = stop_paperboatd(a, a.has("--if-idle"), false, &still)) {
      if (a.json_out) return print_json({{"stopped", false}, {"version", v}, {"running", n}}), 1;
      std::cout << "paperboatd " << v << " keeps running: " << runtimes_words(n) << " in it\n";
      return 1;
    }
    return stopped();
  }
  throw say("paperboat.msg.usage", {{"command", "daemon"}, {"args", "status|stop [--if-idle]"}}, 2);
}

// `paperboat pbr …` (pbr.cpp): .pbr files through paperboatd's pbr service, else alone.
int pbr_command(Args& a) {
  const std::string sub = words(a.cmd->name).back();
  const auto usage = [&] { return say("paperboat.msg.usage", {{"command", a.cmd->name}, {"args", a.cmd->args}}, 2); };
  const std::size_t least = sub == "kinds" || sub == "find" ? 0 : 1;
  std::size_t most = sub == "kinds" ? 0 : 1;
  if (sub == "edit" && a.has("--undo")) most = 2;  // the edit to undo
  if (a.pos.size() < least || a.pos.size() > most) throw usage();
  std::vector<const char*> valued;  // flags that each take a value
  if (sub == "edit") valued = {"--title", "--description", "--note", "--summary", "--ops"};
  if (sub == "export") valued = {"--as", "--signals", "--from", "--to", "--out"};
  if (sub == "convert") valued = {"--out", "--init", "--title"};
  for (const char* flag : valued)
    if (const auto at = std::ranges::find(a.raw, flag);
        at != a.raw.end() && (at + 1 == a.raw.end() || (at + 1)->starts_with("--")))
      throw usage();
  if (sub == "edit") {
    // one change, one mark
    const bool meta = a.has("--title") || a.has("--description");
    if (static_cast<int>(meta) + static_cast<int>(a.has("--ops")) + static_cast<int>(a.has("--undo")) != 1) throw usage();
  }
  fs::path control;
  try {
    control = a.socket();
  } catch (const std::exception&) {  // no runtime dir: the library alone
  }
  return pbr_cli::run(sub, a.pos, a.opt, a.json_out, control);
}

int paperboat_help(Args& a) {
  const auto& reg = registry();
  if (!a.pos.empty()) {   // help <command words>
    std::string q;
    for (const auto& w : a.pos) q += (q.empty() ? "" : " ") + w;
    for (const auto& c : reg)
      if (c.name == q || std::ranges::find(c.alias, q) != c.alias.end()) {
        const std::string args = direct_component_command(c) ? c.args + " [--yes | --only]" : c.args;
        if (a.json_out) return print_json({{"id", c.id}, {"name", c.name}, {"args", args}, {"desc", c.desc}, {"app", app_of(c)}, {"alias", c.alias}}), 0;
        std::cout << "paperboat " << c.name << (args.empty() ? "" : " " + args) << "\n  " << c.desc << "\n";
        for (const auto& flag : c.flags) std::cout << "  " << flag << "\n";
        if (!c.alias.empty()) std::cout << "  also: paperboat " << c.alias[0] << "\n";
        if (!c.exec.empty()) std::cout << "  from " << app_of(c) << "\n";
        return 0;
      }
    throw say("paperboat.msg.no-command", {{"command", q}}, 2);
  }
  if (a.json_out) {
    json out = json::array();
    for (const auto& c : reg)
      out.push_back({{"id", c.id}, {"name", c.name}, {"args", direct_component_command(c) ? c.args + " [--yes | --only]" : c.args}, {"desc", c.desc}, {"group", c.group}, {"app", app_of(c)}, {"alias", c.alias}, {"tui", c.tui}});
    return print_json(out), 0;
  }
  std::cout << "usage: paperboat <command> [--json]\n";
  std::string group;
  for (const auto& c : reg) {
    if (c.tui) continue;
    if (c.group != group) std::cout << "\n"
                                    << (group = c.group) << "\n";
    const std::string args = direct_component_command(c) ? c.args + " [--yes | --only]" : c.args;
    const std::string usage = c.name + (args.empty() ? "" : " " + args);
    if (usage.size() < 56) std::cout << "  " << usage << std::string(56 - usage.size(), ' ') << c.desc << "\n";
    else std::cout << "  " << usage << "\n  " << std::string(56, ' ') << c.desc << "\n";
  }
  return 0;
}

// A word that starts commands (`package`), alone or with --help: those commands with their usage, as `paperboat help`
// lists that section. False when no command starts with the word.
bool group_help(const std::string& w, bool json_out) {
  json out = json::array();
  for (const auto& c : registry())
    if (!c.tui && c.name.starts_with(w + " "))
      out.push_back({{"id", c.id}, {"name", c.name}, {"args", direct_component_command(c) ? c.args + " [--yes | --only]" : c.args}, {"desc", c.desc}, {"group", c.group}, {"app", app_of(c)}, {"alias", c.alias}, {"tui", c.tui}});
  if (out.empty()) return false;
  if (json_out) return print_json(out), true;
  for (const auto& c : out) {
    const std::string usage = c["name"].get<std::string>() + (c["args"].get<std::string>().empty() ? "" : " " + c["args"].get<std::string>());
    if (usage.size() < 56) std::cout << "  " << usage << std::string(56 - usage.size(), ' ') << c["desc"].get<std::string>() << "\n";
    else std::cout << "  " << usage << "\n  " << std::string(56, ' ') << c["desc"].get<std::string>() << "\n";
  }
  return true;
}

// The share server's entry: installed, share/paperboat/share/main.mjs; a checkout's build, apps/share/dist. "" when there is none.
fs::path share_script() {
  const auto prefix = paths::exe_dir().parent_path();
  for (const auto& script : {prefix / "share/paperboat/share/main.mjs", prefix / "apps/share/dist/main.mjs"})
    if (fs::is_regular_file(script)) return script;
  return {};
}

// The apps a shared hub is served with keep running, or stay loaded, as the share started them: after a command that
// leaves one of them at another version, the share starts again, or it is said (share.hpp)
constexpr std::array<const char*, 4> kSharedApps{"malachite", "julix", "simplicial", "articula"};
std::map<std::string, std::string> shared_app_versions() {
  std::map<std::string, std::string> out;
  for (const char* app : kSharedApps)
    try {
      if (const json i = installed(app); !i.is_null()) out[app] = i.value("version", std::string()) + " " + i.value("from", std::string());
    } catch (const std::exception&) {  // one whose record can't be read: the command says that
    }
  return out;
}

struct SharedAppsWatch {
  const std::map<std::string, std::string> before = shared_app_versions();
  ~SharedAppsWatch() {
    std::string changed;
    try {
      for (const auto& [app, version] : shared_app_versions())
        if (const auto was = before.find(app); was != before.end() && was->second != version) changed += (changed.empty() ? "" : ", ") + app_label(app);
      if (!changed.empty()) share::apps_updated(share_script(), changed);
    } catch (const std::exception& e) {
      std::cerr << "paperboat: " << e.what() << "\n";
    }
  }
};

int share_hub(Args& a) {
  const bool serve = a.has("--serve"), stop = a.has("--stop"), open = a.has("--open"), name = a.has("--name");
  const auto usage = [] {
    std::cerr << "usage: paperboat share [--name <name>] [--open anywhere|tailscale|network] [--json]\n"
                 "       paperboat share <hub folder> [--open anywhere|tailscale|network] [--json]\n"
                 "       paperboat share <hub folder> --run-code\n"
                 "       paperboat share --stop [<hub folder>]\n";
    return 2;
  };
  if (serve + stop > 1 || ((serve || stop) && (open || name)) || ((serve || stop || open || name) && a.has("--run-code"))) return usage();
  if (stop) return a.pos.size() > 1 ? usage() : share::stop(a.arg(0), a.json_out);
  if ((open && a.get("--open") == "1") || (name && a.get("--name") == "1")) return usage();
  // `share <hub folder> --run-code` is the share of this terminal, with its developer code
  const bool in_terminal = a.pos.size() == 1 && a.has("--run-code");
  if (a.pos.size() > 1 || (serve && (!a.pos.empty() || a.json_out)) || (name && !a.pos.empty()) || (in_terminal && a.json_out) ||
      (a.has("--run-code") && a.pos.empty()))
    return usage();
  const fs::path script = share_script();
  const auto no_server = [] {
    std::cerr << "paperboat: sharing needs the shared hub server and Node 22.18 or later\n";
    return 1;
  };
  if (script.empty()) return no_server();
  if (serve) {
    share::serve(script);
    return no_server();
  }
  if (!in_terminal) {
    share::Asked asked;
    if (!a.pos.empty()) asked.folder = a.pos.front();
    if (name) asked.name = a.get("--name");
    if (open) asked.open = a.get("--open");
    asked.json = a.json_out;
    return share::share(script, asked);
  }
  share::share_folder(script, a.pos.front());
  return no_server();
}

// The terminal UI (apps/cli, bundled to share/paperboat/cli/main.js; dist/main.js in a checkout's
// build): exec node on it with PAPERBOAT_BIN set. Returns only when it can't run: then the help.
void launch_tui() {
  if (!::isatty(0) || !::isatty(1) || std::getenv("PAPERBOAT_NO_TUI")) return;
  fs::path script;
  if (const char* env = std::getenv("PAPERBOAT_TUI"); env && *env) script = env;
  else
    for (const fs::path& p : {paths::exe_dir().parent_path() / "share" / "paperboat" / "cli" / "main.js",
                              paths::exe_dir().parent_path() / "apps" / "cli" / "dist" / "main.js"})
      if (fs::is_regular_file(p)) {
        script = p;
        break;
      }
  if (script.empty() || !fs::is_regular_file(script)) return;
  const std::string self = (paths::exe_dir() / "paperboat").string();
  ::setenv("PAPERBOAT_BIN", self.c_str(), 1);
  std::string node = "node", path = script.string();
  char* argv[] = {node.data(), path.data(), nullptr};
  ::execvp("node", argv);
  std::cerr << "paperboat: the terminal UI needs node (22.18 or newer) on PATH; the commands:\n\n";
}

// ── what changed, told to paperboatd (pb#258): the CLI is the one that knows ──

// `package status`: what installed.toml records, with where each add-on goes (its kind's declarer, by label) and the
// kinds. Read-only: nothing is healed or installed. paperboatd's packages.status is this.
int package_status(Args& a) {
  const std::optional<HubInfo> hub = active_hub(a);
  const State state = load_all();
  std::vector<std::pair<std::string, std::string>> skipped;
  const auto kinds = declared_kinds(&skipped);
  const auto goes_to = [&](const std::string& kind) {
    for (const auto& k : kinds)
      if (k.kind == kind) return json{{"by", k.by}, {"label", k.label}};
    return json(nullptr);
  };
  // an example's app is its example.toml's, read from its folder <home>/examples/<id> (QA of P8, B5)
  const auto example_kind = example_kinds();
  const auto addon = [&](const toml::table& r) {
    json j = addon_json(r);
    j["goes_to"] = goes_to(j["kind"]);
    if (r["state"].value_or(std::string()) == "pending")
      if (const std::string first = paperboat_first(kinds, j["kind"], r["host"].value_or(std::string())); !first.empty())
        j["why"] = j["why"].get<std::string>() + first;
    if (example_kind.contains(j["kind"].get<std::string>())) {
      j["app"] = "";
      try {
        const toml::table t = toml::parse_file((paths::home() / "examples" / j["name"].get<std::string>() / "example.toml").string());
        j["app"] = t["app"].value_or(std::string());
      } catch (const std::exception&) {  // not there (pending, or gone: doctor says so): no app
      }
    }
    return j;
  };
  // the installed apps and the kinds each uses: its `uses`, and the kinds it declares itself
  std::vector<std::tuple<std::string, std::string, std::set<std::string>>> users;
  for (const auto& e : app_entries()) {
    const std::string app = e["name"].value_or(std::string());
    if (installed(app).is_null()) continue;
    users.emplace_back(app, e["label"].value_or(app), kinds_used(e, app));
  }
  const auto left = departures(state);
  const auto package_entry = [&](const toml::table& r) {
    const std::string name = r["name"].value_or(std::string());
    json p = {{"name", name}, {"version", r["version"].value_or(std::string())}, {"source", r["source"].value_or(std::string())}, {"commit", r["commit"].value_or(std::string())}, {"installed", r["installed"].value_or(std::string())}, {"dependencies", json::object()}, {"addons", json::array()}};
    if (const auto* d = r["dependencies"].as_table())
      for (const auto& [dep, range] : *d) p["dependencies"][std::string(dep.str())] = range.value_or(std::string());
    // what its kept copy's manifest says of it, and its own icon there (RFC §4): a file in the package, at most 64 KB,
    // never a link; else none, and the generic icon shows
    p["label"] = p["description"] = p["license"] = p["publisher"] = "";
    p["icon"] = nullptr;
    try {
      const fs::path kept = kept_source(name, p["version"].get<std::string>());
      const PackageManifest m = load_package(kept / "paperboat-package.toml");
      p["label"] = m.label, p["description"] = m.description, p["license"] = m.license, p["publisher"] = m.publisher;
      std::error_code ec;
      if (const fs::path icon = kept / m.icon; !m.icon.empty() && !fs::is_symlink(icon, ec) && fs::is_regular_file(icon, ec) && fs::file_size(icon, ec) <= 64 * 1024)
        p["icon"] = icon.string();
    } catch (const std::exception&) {  // no kept copy (an older install): the record alone
    }
    std::set<std::string> its;
    for (const auto& x : state.addons)
      if (owned_by(x, name)) p["addons"].push_back(addon(x)), its.insert(x["kind"].value_or(std::string()));
    const std::string app = pinned_by(r);
    const json app_installed = app.empty() ? json() : installed(app);
    p["pinned_by"] = app_installed.is_null() ? json(nullptr)
                                             : json{{"app", app}, {"label", app_label(app)}, {"version", app_installed["version"].get<std::string>()}};
    p["yours"] = r["yours"].value_or(false);
    p["hub"] = r["hub"].is_string() ? json{{"id", r["hub"].value_or(std::string())}, {"name", r["hub_name"].value_or(std::string())}, {"path", r["hub_path"].value_or(std::string())}}
                                    : json(nullptr);
    if (const std::string needs = nothing_works(name, true).first; !needs.empty()) p["waits_for"] = needs;
    if (const auto gone = left.find(name); gone != left.end()) p["left"] = gone->second.words;
    p["used_by"] = json::array();
    for (const auto& [user, label, used] : users)
      if (std::ranges::any_of(its, [&](const std::string& k) { return used.contains(k); })) p["used_by"].push_back({{"app", user}, {"label", label}});
    return p;
  };
  json packages = json::array(), loose = json::array(), waiting = json::array(), kind_list = json::array();
  for (const auto& r : state.packages) packages.push_back(package_entry(r));
  for (const auto& x : state.addons) {
    if (x["state"].value_or(std::string("installed")) == "pending") waiting.push_back(addon(x));
    else if (owners_of(x).empty()) loose.push_back(addon(x));
  }
  for (const auto& k : kinds) kind_list.push_back({{"kind", k.kind}, {"by", k.by}, {"label", k.label}, {"version", k.version}});
  json out = {{"packages", packages}, {"loose", loose}, {"waiting", waiting}, {"kinds", kind_list}};
  if (hub) out["hub"] = {{"id", hub->id}, {"name", hub->name}, {"path", hub->root.string()}};
  if (a.json_out) return print_json(out), 0;
  using paperboat::text::count_of;
  std::cout << count_of(packages.size(), "package") << ", " << count_of(loose.size(), "loose app package") << " · "
            << count_of(kind_list.size(), "kind") << "\n";
  return 0;
}

// What a command can change, and what a refusal of it names.
bool changes_packages(const std::string& id) {
  static const std::set<std::string> ids = {"package.install", "package.update", "package.remove", "package.add", "package.doctor",
                                            "addon.add", "addon.remove", "app.install", "app.update", "app.uninstall"};
  return ids.contains(id);
}
bool refusable(const std::string& id) {
  static const std::set<std::string> ids = {"package.install", "package.update", "package.remove", "package.add", "addon.add", "addon.remove"};
  return ids.contains(id);
}

// What messages call an installed package: its label, as the manifest kept with it says it; "" when it says none.
std::string label_of(const std::string& name, const std::string& version) {
  try {
    return load_package(kept_source(name, version) / "paperboat-package.toml").label;
  } catch (const PackageError&) {  // kept by none
    return "";
  }
}

// The installed add-ons (kind, name, version, owners) and packages (name → version, and their labels); nothing when the
// record can't be read.
struct Recorded {
  std::map<std::string, json> addons;
  std::map<std::string, std::string> packages, labels;
};
std::optional<Recorded> recorded() {
  try {
    const State s = load_all();
    Recorded r;
    for (const auto& x : s.addons) {
      if (x["state"].value_or(std::string("installed")) == "pending") continue;  // waiting: nothing has it yet
      const json j = addon_json(x);
      r.addons[j["kind"].get<std::string>() + "\n" + j["name"].get<std::string>() + "\n" + j["version"].get<std::string>()] = {{"kind", j["kind"]}, {"name", j["name"]}, {"version", j["version"]}, {"owners", j["owners"]}};
    }
    for (const auto& p : s.packages) {
      const std::string name = p["name"].value_or(std::string()), version = p["version"].value_or(std::string());
      r.packages[name] = version;
      if (const std::string label = label_of(name, version); !label.empty()) r.labels[name] = label;
    }
    return r;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

// Where the change started: the Launcher, an app (PAPERBOAT_FROM, set by whoever runs the CLI for it), else a terminal.
std::string started_from() {
  const char* f = std::getenv("PAPERBOAT_FROM");
  return f && *f ? f : "terminal";
}

// Tell a running paperboatd, never one started for this: with none, no app is listening, and the Launcher reads
// packages.status when it connects. A daemon that can't be reached changes nothing for the command.
void tell_daemon(Args& a, const std::string& op, const json& args) {
  try {
    ControlClient c(a.socket(), false);
    c.timeout(2000);
    c.call(op, args);
  } catch (const std::exception&) {
  }
}

void report_change(Args& a, const Recorded& before, const Recorded& after) {
  json added = json::array(), removed = json::array(), packages = json::array();
  std::set<std::string> kinds;
  for (const auto& [k, x] : after.addons)
    if (!before.addons.contains(k)) added.push_back(x), kinds.insert(x["kind"].get<std::string>());
  for (const auto& [k, x] : before.addons)
    if (!after.addons.contains(k)) removed.push_back(x), kinds.insert(x["kind"].get<std::string>());
  const auto named = [](const Recorded& r, const std::string& name, json entry) {
    if (const auto it = r.labels.find(name); it != r.labels.end()) entry["label"] = it->second;
    return entry;
  };
  for (const auto& [name, version] : after.packages)
    if (const auto it = before.packages.find(name); it == before.packages.end() || it->second != version)
      packages.push_back(named(after, name, {{"name", name}, {"version", version}, {"was", it == before.packages.end() ? "" : it->second}}));
  for (const auto& [name, version] : before.packages)
    if (!after.packages.contains(name)) packages.push_back(named(before, name, {{"name", name}, {"version", ""}, {"was", version}}));
  if (added.empty() && removed.empty() && packages.empty()) return;
  json change = {{"kinds", kinds}, {"added", added}, {"removed", removed}, {"packages", packages}, {"from", started_from()}};
  if (!g_hub_said.is_null()) {
    change["hub"] = g_hub_said;
    Secrets(a.raw).strike(change["hub"]);  // why it isn't listed may quote hub.toml
  }
  console::changed(change);
  tell_daemon(a, "packages.changed", change);
}

void report_refusal(Args& a, const std::string& why) {
  // what a command was given may sign in somewhere: paperboatd passes this news to every app, so it never has that part
  const Secrets secrets(a.raw);
  const auto struck = [&](std::string s) {
    secrets.strike(s);
    return s;
  };
  std::string subject;
  if (a.cmd->id.starts_with("addon.")) subject = a.has("--name") ? a.get("--name") : fs::path(struck(a.arg(1))).filename().string();
  else if (a.pos.size() >= 2) subject = a.arg(1);  // the old form: package add|remove <runtime> <package>
  else if (!a.arg(0).empty()) subject = a.arg(0);  // by name, from the indexes
  else subject = g_subject;                         // --from: the manifest's name, once read
  if (subject.empty() && a.has("--from")) subject = fs::path(struck(a.get("--from"))).filename().string();
  subject = struck(subject);
  if (const auto at = subject.find('@'); at != std::string::npos && at > 0) subject = subject.substr(0, at);  // name@range
  if (subject.empty()) return;  // a usage error: nothing was asked of any package
  json failed = {{"package", subject}, {"why", struck(why)}, {"command", a.cmd->name}, {"from", started_from()}};
  std::string label = g_labelled.first == subject ? g_labelled.second : "";
  if (const auto here = recorded(); label.empty() && here && here->labels.contains(subject)) label = here->labels.at(subject);
  if (!label.empty()) failed["label"] = label;
  console::changed(failed);
  tell_daemon(a, "packages.failed", failed);
}

// list.changed: the rows of `paperboat list` are other ones than those last told, so every open app asks for them again.
// Told at the end of a command that wrote something they are made of (list_touched()), a refused or failed one too, and
// only when they differ: an index fetched again that is the same is no news.
void report_list(Args& a) {
  if (!g_list_touched) return;
  std::ostringstream unsaid;  // what the list warns about isn't this command's to say
  std::streambuf* const err = std::cerr.rdbuf(unsaid.rdbuf());
  try {
    ControlClient c(a.socket(), false);  // none runs: no app is listening
    c.timeout(2000);
    index_apps_read() = {};  // read before this command changed the indexes, maybe
    const std::string now = std::to_string(std::hash<std::string>{}(list_rows().dump()));
    const fs::path told = paths::home() / "cache" / "list.told";
    std::ifstream in(told);
    std::string last;
    std::getline(in, last);
    if (last != now) {
      c.call("list.changed");
      write_whole(told, now + "\n");
    }
  } catch (const std::exception&) {  // as tell_daemon: nothing changes for the command
  }
  std::cerr.rdbuf(err);
}

// Runs a command that can change packages and tells paperboatd what it did: packages.changed when the record differs
// afterwards, packages.failed when an install, update or remove was refused or rolled back (the record as it was).
int with_report(Args& a, const Handler& run) {
  if (!changes_packages(a.cmd->id)) return run(a);
  if (a.has("--dry-run")) {
    // an add's dry run is its check, which resolves on a scratch copy beside @paperboat (pb#402) and sweeps a killed
    // check's leftovers (pb#410): under the write lock, as a real add, so no other check is live; nothing is reported
    if (a.cmd->id != "addon.add" && a.cmd->id != "package.add") return run(a);
    WriteLock checking(command_words(a), true);
    return run(a);
  }
  // doctor without --fix changes nothing, and holds no lock: a change another command makes while it reads would be
  // reported as its own (the Launcher's Developer tab, read again after Repair, said a terminal's install was its)
  if (a.cmd->id == "package.doctor" && !a.has("--fix")) return run(a);
  // held from before the record is read until after its report: the whole command (NEW-3)
  std::optional<WriteLock> writing;
  try {
    writing.emplace(command_words(a), true);
  } catch (const Failure& f) {  // another command holds it: a refusal as any other, and told as one (pb#360)
    if (refusable(a.cmd->id)) report_refusal(a, f.what());
    throw;
  }
  take_back_installs(a);  // first: nobody was told of what it had put in, and nobody is told that it is gone
  const auto before = recorded();
  const auto finish = [&](int code, const std::string& why) {
    const auto after = recorded();
    if (before && after) report_change(a, *before, *after);
    if (code != 0 && refusable(a.cmd->id) && (!before || !after || (before->addons == after->addons && before->packages == after->packages)))
      report_refusal(a, why);
  };
  try {
    const int code = run(a);
    finish(code, code == 0 ? "" : "exit " + std::to_string(code));
    return code;
  } catch (const Failure& f) {
    drop_own_notes();
    finish(f.code == 0 ? 1 : f.code, f.what());
    throw;
  } catch (const std::exception& e) {
    drop_own_notes();
    finish(1, e.what());
    throw;
  }
}

int hub_command(Args& a) {
  try {
    return paperboat::hub::run_command(a.cmd->id, a.pos, a.get("--in"), a.get("--limit"), a.json_out, a.has("--no-counts"));
  } catch (const paperboat::hub::HubError& e) {
    throw Failure(e.what(), e.code, e.extra);
  }
}

// ── `hub remove` (pb#259): the packages that only this hub brought can go with it, on a yes. What stays is said, and why
struct Brought {
  json go = json::array();     // {name, version, adds: what it brings, by its kinds' labels}
  json stays = json::array();  // {name, why}
};

Brought brought_by(const paperboat::hub::Listed& h) {
  const State s = load_all();
  const auto kinds = declared_kinds();
  // what a hub's hub.toml [packages] asks for: nothing where there is none; thrown when it can't be read (#977)
  const auto asked_by = [](const std::string& folder) {
    std::set<std::string> names;
    try {
      const auto text = paperboat::hub::hub_text(folder);
      if (!text) return names;
      const toml::table t = toml::parse(*text);
      if (const auto* pk = t["packages"].as_table())
        for (const auto& [k, v] : *pk)
          if (k.str() != "inherit_user") names.insert(std::string(k.str()));
    } catch (const paperboat::hub::HubError& e) {
      throw hub_unreadable(folder, e.reason);
    } catch (const toml::parse_error& e) {
      throw hub_unreadable(folder, std::string(e.description()));
    }
    return names;
  };
  std::map<std::string, std::string> others;  // package → another hub on the list that asks for it
  std::string unread;                         // why another hub's can't be read: it may ask for any package, so none goes
  for (const auto& o : paperboat::hub::listed_hubs()) {
    if (folder_key(o.path) == folder_key(h.path)) continue;
    try {
      for (const auto& name : asked_by(o.path)) others.emplace(name, o.name);
    } catch (const Failure& e) {
      if (unread.empty()) unread = e.what();
    }
  }
  std::set<std::string> wanted;
  try {
    wanted = asked_by(h.path);
  } catch (const Failure&) {  // its own: what it brought is in the record
  }
  Brought out;
  std::map<std::string, const toml::table*> go;
  for (const auto& r : s.packages) {
    const std::string name = r["name"].value_or(std::string()), pin = pinned_by(r), from = r["hub"].value_or(std::string());
    const bool mine = from == h.id && folder_key(r["hub_path"].value_or(std::string())) == folder_key(h.path);
    if (!mine && !wanted.contains(name)) continue;
    const std::string why = !pin.empty()            ? "it comes with " + app_label(pin)
                            : others.contains(name) ? others.at(name) + " asks for it too"
                            : mine                  ? unread
                            : !from.empty()         ? "it came from " + r["hub_name"].value_or(std::string())
                                                    : "you installed it yourself";
    if (why.empty()) go.emplace(name, &r);
    else out.stays.push_back({{"name", name}, {"why", why}});
  }
  // one that a package which stays needs stays too, and so what that one needs
  for (bool again = true; again;) {
    again = false;
    for (const auto& r : s.packages) {
      const std::string needer = r["name"].value_or(std::string());
      const auto* d = r["dependencies"].as_table();
      if (go.contains(needer) || !d) continue;
      for (const auto& [dep, range] : *d)
        if (go.erase(std::string(dep.str()))) out.stays.push_back({{"name", std::string(dep.str())}, {"why", needer + " needs it"}}), again = true;
    }
  }
  for (const auto& [name, r] : go) {
    std::vector<std::string> adds;
    for (const auto& x : s.addons) {
      if (!owned_by(x, name)) continue;
      const std::string kind = x["kind"].value_or(std::string());
      const auto k = std::ranges::find_if(kinds, [&](const KindHandler& c) { return c.kind == kind && !c.label.empty(); });
      const std::string label = k == kinds.end() ? kind : k->label;
      if (std::ranges::find(adds, label) == adds.end()) adds.push_back(label);
    }
    out.go.push_back({{"name", name}, {"version", (*r)["version"].value_or(std::string())}, {"adds", adds}});
  }
  return out;
}

// `names` removed, one that needs another first: what went, and what stayed with why.
std::pair<json, json> remove_brought(Args& a, std::set<std::string> names) {
  json removed = json::array(), failed = json::array();
  Args sub = a;
  sub.pos.clear();
  sub.opt.clear();
  sub.json_out = false;
  while (!names.empty()) {
    const State s = load_all();
    auto next = std::ranges::find_if(names, [&](const std::string& name) {
      return std::ranges::none_of(s.packages, [&](const toml::table& r) {
        const auto* d = r["dependencies"].as_table();
        return d && d->contains(name) && names.contains(r["name"].value_or(std::string()));
      });
    });
    if (next == names.end()) next = names.begin();
    const std::string name = *next;
    names.erase(next);
    try {
      StdoutToStderr quiet;
      remove_package(sub, name, true);
      std::error_code ec;
      fs::remove_all(packages_root() / "src" / name, ec);
      removed.push_back(name);
    } catch (const std::exception& e) {
      failed.push_back({{"name", name}, {"why", e.what()}});
    }
  }
  return {removed, failed};
}

int hub_remove(Args& a) {
  const std::string word = need_arg(a, "hub");
  try {
    const auto h = paperboat::hub::listed_hub(word, a.json_out);
    const Brought b = brought_by(h);
    const bool dry = a.has("--dry-run"), terminal = !a.json_out && ::isatty(0) && ::isatty(1);
    bool take = a.has("--yes");
    const auto say_lists = [&] {
      if (!b.go.empty()) {
        std::cout << "The packages that only " << h.name << " brought go too:\n";
        std::size_t wide = 0;
        for (const auto& p : b.go) wide = std::max(wide, p["name"].get<std::string>().size() + p["version"].get<std::string>().size() + 1);
        for (const auto& p : b.go) {
          std::string adds;
          for (const auto& x : p["adds"]) adds += (adds.empty() ? "" : ", ") + x.get<std::string>();
          std::cout << "  " << std::left << std::setw(int(wide + 2)) << p["name"].get<std::string>() + " " + p["version"].get<std::string>() << adds << "\n";
        }
      }
      for (const auto& x : b.stays) std::cout << x["name"].get<std::string>() << " stays: " << x["why"].get<std::string>() << ".\n";
    };
    if (dry) {
      if (a.json_out) return print_json({{"hub", h.info}, {"brought", b.go}, {"stays", b.stays}}), 0;
      say_lists();
      if (b.go.empty()) std::cout << "No package goes with " << h.name << ".\n";
      return 0;
    }
    if (!take && terminal && !b.go.empty()) {
      say_lists();
      std::cout << "Take " << h.name << " off the list and remove " << (b.go.size() == 1 ? "this package" : "these " + std::to_string(b.go.size()) + " packages")
                << "? [y/N] " << std::flush;
      std::string answer;
      if (!std::getline(std::cin, answer) || (answer != "y" && answer != "Y" && answer != "yes"))
        throw say("paperboat.msg.hub-remove-declined", {{"hub", h.name}}, 1);
      take = true;
    } else if (!a.json_out) {
      for (const auto& x : b.stays) std::cout << x["name"].get<std::string>() << " stays: " << x["why"].get<std::string>() << ".\n";
    }
    json removed = json::array(), failed = json::array();
    if (take && !b.go.empty()) {
      // one package command at a time, and what went is told as `package remove` tells it
      const WriteLock writing(command_words(a), true);
      take_back_installs(a);
      heal_updates(a, true);
      const auto before = recorded();
      paperboat::hub::forget_listed(h);
      std::set<std::string> names;  // only what was shown, and still only this hub's
      const Brought now = brought_by(h);
      for (const auto& p : now.go)
        if (std::ranges::any_of(b.go, [&](const json& was) { return was["name"] == p["name"]; })) names.insert(p["name"].get<std::string>());
      std::tie(removed, failed) = remove_brought(a, names);
      if (const auto after = recorded(); before && after) report_change(a, *before, *after);
    } else {
      paperboat::hub::forget_listed(h);
    }
    const int code = failed.empty() ? 0 : 1;
    if (a.json_out) return print_json({{"removed", h.info}, {"brought", b.go}, {"removed_packages", removed}, {"stays", b.stays}, {"failed", failed}}), code;
    for (const auto& x : removed) std::cout << "removed " << x.get<std::string>() << "\n";
    std::cout << h.name << " is off the list; its files stay in " << h.shown << "\n";
    for (const auto& x : failed) std::cerr << "paperboat: " << x["name"].get<std::string>() << " stays: " << x["why"].get<std::string>() << "\n";
    if (!take && !b.go.empty()) {
      std::string names;
      for (const auto& p : b.go) names += (names.empty() ? "" : ", ") + p["name"].get<std::string>();
      std::cout << "Only " << h.name << " brought " << names << ", still installed: paperboat package remove <package>\n";
    }
    return code;
  } catch (const paperboat::hub::HubError& e) {
    throw Failure(e.what(), e.code, e.extra);
  }
}

const std::map<std::string, Handler>& handlers();

std::string package_contents(const PackageOffer& offer) {
  std::string out;
  for (const auto& addon : offer.manifest.addons) {
    std::string item = addon.kind + " " + addon.name;
    if (addon.kind == "example" && !addon.app.empty()) item += " for " + addon.app;
    if (!addon.description.empty()) item += " (" + paperboat::text::one_line(addon.description) + ")";
    out += (out.empty() ? "" : ", ") + item;
  }
  for (const auto& [name, range] : offer.manifest.dependencies)
    out += (out.empty() ? "" : ", ") + std::string("needs ") + name + " " + range;
  return out;
}

json offers_json(const std::vector<PackageOffer>& offers) {
  json out = json::array();
  for (const auto& offer : offers) out.push_back(offer_json(offer));
  return out;
}

std::vector<std::string> direct_words(const Args& a) {
  std::vector<std::string> out;
  for (const auto& word : a.raw)
    if (word != "--yes" && word != "--only") out.push_back(word);
  return out;
}

void print_offer_result(const std::string& output, const json& offers, const std::string& choice) {
  json parsed = json::parse(output, nullptr, false);
  json result;
  if (parsed.is_object()) {
    result = std::move(parsed);
    if (!result.contains("offers")) result["offers"] = offers;
    if (!result.contains("offer_choice")) result["offer_choice"] = choice;
  } else {
    result = {{"offers", offers}, {"offer_choice", choice}};
    if (!output.empty()) result["result"] = parsed.is_discarded() ? json(output) : std::move(parsed);
  }
  print_json(result);
}

// For JSON callers, keep the direct command's result under one parseable document and attach the same offer objects
// that the prompt used. Exceptions still use their catalogue id and words.
int direct_json_with_offers(const json& offers, const std::string& choice, const std::function<int(std::string&)>& action) {
  std::string output;
  int code = 0;
  try {
    code = action(output);
  } catch (const Failure& failure) {
    json result = failure.extra;
    result["error"] = failure.what();
    result["offers"] = offers;
    result["offer_choice"] = choice;
    print_json(result);
    return failure.code;
  } catch (const std::exception& error) {
    print_json({{"error", error.what()}, {"offers", offers}, {"offer_choice", choice}});
    return 1;
  }
  print_offer_result(output, offers, choice);
  return code;
}

int run_app_command_json(const Command& command, const std::vector<std::string>& raw, std::string& output) {
  std::vector<std::string> argv{command.exec.string()};
  argv.insert(argv.end(), raw.begin(), raw.end());
  std::vector<std::pair<std::string, std::string>> env;
  if (!command.app.empty()) env.emplace_back("PAPERBOAT_APP_DIR", app_dir(command.app).string());
  const ProcessResult result = ProcessRunner::run_sync(argv, {}, env);
  std::cerr << result.stderr_text;
  output = result.stdout_text;
  return result.exit_code;
}

// Called before the package write lock is taken: a user's answer can select the existing package installer, but no
// lock is held while they read the contents or choose. None means keep running the direct command as it is today.
std::optional<int> component_package_offer(Args& a) {
  const auto component = direct_component(a);
  if (!component) return std::nullopt;
  const bool json_out = a.json_out;
  const bool only = a.has("--only");
  const bool yes = a.has("--yes");
  a.raw = direct_words(a);  // an app's command gets the words without the offer's flags
  // the part is in an installed package already: said, and nothing more is done
  const auto already = [&](const std::vector<std::string>& owners) {
    if (json_out) return print_json({{"already_installed", true}, {"installed_by", owners}, {"offers", json::array()}}), 0;
    std::string packages;
    for (const auto& name : owners) packages += (packages.empty() ? "" : ", ") + name;
    std::cerr << "paperboat: " << said::words("paperboat.msg.component-already-in-package", {{"kind", component->kind}, {"name", component->name}, {"packages", packages}}) << "\n";
    return 0;
  };
  const State state = load_all();
  if (const auto owners = installed_component_owners(*component, state); !owners.empty()) return already(owners);

  std::vector<PackageOffer> offers = component_offers(*component, state);
  std::erase_if(offers, [&](const PackageOffer& offer) {  // one that can't go in here is said, never asked about or taken
    if (!offer.problems.empty() && !only) std::cerr << "paperboat: " << offer_stopped(*component, offer) << "\n";
    return !offer.problems.empty();
  });
  if (offers.empty()) return std::nullopt;
  const json offered = offers_json(offers);

  // every package that holds the part, or nothing: there is nothing to choose between them (paperboat#534)
  bool take = yes && !only;
  if (!take && !only && !json_out && ::isatty(0) && ::isatty(1)) {
    std::string question;
    if (offers.size() == 1) {
      const auto& offer = offers.front();
      question = said::words("paperboat.msg.component-offer-one", {{"kind", component->kind}, {"name", component->name}, {"package", offer.manifest.name}, {"version", offer.manifest.version}, {"contents", package_contents(offer)}});
    } else {
      std::string packages;
      for (const auto& offer : offers)
        packages += (packages.empty() ? "  " : "\n  ") + offer.manifest.name + " " + offer.manifest.version + " — " + package_contents(offer);
      question = said::words("paperboat.msg.component-offer-many", {{"kind", component->kind}, {"name", component->name}, {"packages", packages}});
    }
    std::cout << question << " " << std::flush;
    std::string answer;
    if (!std::getline(std::cin, answer)) throw say("paperboat.msg.component-offer-input-ended", {{"kind", component->kind}, {"name", component->name}}, 2);
    answer = lower(answer);
    if (answer == "n" || answer == "no") throw say("paperboat.msg.component-offer-declined", {{"kind", component->kind}, {"name", component->name}}, 1);
    if (!answer.empty() && answer != "y" && answer != "yes") throw say("paperboat.msg.component-offer-bad-choice", {{"answer", answer}}, 2);
    take = true;
  } else if (!take && !only && !json_out) {
    std::string packages;
    for (const auto& offer : offers) packages += (packages.empty() ? "" : ", ") + offer.manifest.name;
    std::cerr << "paperboat: " << said::words("paperboat.msg.component-offer-no-terminal", {{"kind", component->kind}, {"name", component->name}, {"packages", packages}})
              << "\n";
  }

  if (take) {
    json installed = json::array();  // --json: each package's own answer, in one document
    const auto install_all = [&] {
      int code = 0;
      for (const auto& offer : offers) {
        Args install = a;
        install.cmd = find_id("package.install");
        install.pos = {offer.manifest.name + "@" + offer.manifest.version};
        install.raw = {"package", "install", install.pos.front()};
        install.opt.clear();
        install.opt["--index"] = offer.index;
        for (const auto& key : {"--dry-run", "--replace", "--accept-rewrite", "--pre", "--backend"})
          if (a.has(key)) install.opt[key] = a.get(key);
        const Handler& run = handlers().at("package.install");
        if (!json_out) {
          code = std::max(code, with_report(install, run));
          continue;
        }
        std::ostringstream capture;
        auto* const previous = std::cout.rdbuf(capture.rdbuf());
        try {
          code = std::max(code, with_report(install, run));
          std::cout.rdbuf(previous);
        } catch (Failure& failure) {
          std::cout.rdbuf(previous);
          failure.extra["packages"] = installed;  // the ones before it are installed, and said
          throw;
        } catch (...) {
          std::cout.rdbuf(previous);
          throw;
        }
        installed.push_back(json::parse(capture.str(), nullptr, false));
      }
      return code;
    };
    if (!json_out) return install_all();
    return direct_json_with_offers(offered, "package", [&](std::string& output) {
      const int code = install_all();
      output = json{{"packages", installed}}.dump();
      return code;
    });
  }

  // the part alone. The question may have waited long: a package installed meanwhile owns it now
  if (const auto owners = installed_component_owners(*component, load_all()); !owners.empty()) return already(owners);
  if (!json_out) return std::nullopt;
  // --json: the command's own answer and the offers, in one document
  return direct_json_with_offers(offered, "only", [&](std::string& output) {
    if (!a.cmd->exec.empty()) return run_app_command_json(*a.cmd, a.raw, output);
    std::ostringstream capture;
    auto* const previous = std::cout.rdbuf(capture.rdbuf());
    try {
      const int result = with_report(a, handlers().at(a.cmd->id));
      std::cout.rdbuf(previous);
      output = capture.str();
      return result;
    } catch (...) {
      std::cout.rdbuf(previous);
      throw;
    }
  });
}

const std::map<std::string, Handler>& handlers() {
  static const std::map<std::string, Handler> h = {
      {"hub.list", hub_command},
      {"hub.show", hub_command},
      {"hub.new", hub_command},
      {"hub.add", hub_command},
      {"hub.rename", hub_command},
      {"hub.config", hub_command},
      {"hub.move", hub_command},
      {"hub.trust", hub_command},
      {"hub.untrust", hub_command},
      {"hub.history", hub_command},
      {"hub.restore", hub_command},
      {"hub.remove", hub_remove},
      {"paperboat.share", share_hub},
      {"app.list", app_list},
      {"app.open", app_open},
      {"app.install", app_install},
      {"app.update", app_update_with_packages},
      {"app.uninstall", app_uninstall},
      {"app.check", app_check},
      {"app.stop", app_stop},
      {"session.list", session_list},
      {"session.stations", session_stations},
      {"session.logs", session_logs},
      {"session.restart", session_restart},
      {"session.stop", session_stop},
      {"toolkit.list", toolkit_list},
      {"toolkit.info", toolkit_info},
      {"example.list", example_list},
      {"example.search", example_search},
      {"example.check", example_check},
      {"example.open", example_open},
      {"example.copy", example_copy},
      {"runtime.list", runtime_list},
      {"module.build", module_build},
      {"module.toolkits", module_toolkits},
      {"runtime.pull", runtime_pull},
      {"runtime.machine", runtime_machine},
      {"runtime.ps", runtime_ps},
      {"runtime.stats", runtime_stats},
      {"runtime.logs", runtime_logs},
      {"runtime.interrupt", runtime_interrupt},
      {"runtime.prune", runtime_prune},
      {"runtime.events", runtime_events},
      {"paperboat.list", list_command},
      {"package.list", [](Args& a) { return a.pos.empty() ? package_list_installed(a) : packages(a, "list"); }},
      {"package.add", [](Args& a) { return package_old_form(a, "add"); }},
      {"package.remove", [](Args& a) { return package_old_form(a, "remove"); }},
      {"package.doctor", package_doctor},
      {"package.status", package_status},
      {"package.new", package_new},
      {"package.make", package_make},
      {"package.update", package_update},
      {"package.pack", package_pack},
      {"package.search", [](Args& a) { return a.pos.size() >= 2 ? package_search(a) : package_index_search(a); }},
      {"package.provides", package_provides},
      {"package.offer", package_offer},
      {"package.check", package_check},
      {"index.list", index_list},
      {"index.add", index_add},
      {"index.remove", index_remove},
      {"index.update", index_update},
      {"package.info", package_info},
      {"package.install", package_install},
      {"addon.kinds", addon_kinds},
      {"addon.add", addon_add},
      {"addon.remove", addon_remove},
      {"addon.list", addon_list},
      {"paperboat.update", paperboat_update},
      {"paperboat.channel", paperboat_channel},
      {"paperboat.settings", paperboat_settings},
      {"paperboat.daemon", paperboat_daemon},
      {"paperboat.launcher", paperboat_launcher},
      {"paperboat.about", paperboat_about},
      {"paperboat.help", paperboat_help},
      {"pbr.inspect", pbr_command},
      {"pbr.check", pbr_command},
      {"pbr.kinds", pbr_command},
      {"pbr.edit", pbr_command},
      {"pbr.find", pbr_command},
      {"pbr.export", pbr_command},
      {"pbr.convert", pbr_command}};
  return h;
}

// ── the Console (docs/control.md "Console") ──

// Whether this run does something the Console shows: what commands.toml says, and not a run that only looks.
bool console_shows(const Args& a) {
  if (a.cmd->console != "run" && a.cmd->console != "output") return false;
  if (a.has("--dry-run")) return false;
  const std::string& id = a.cmd->id;
  if (id == "package.doctor") return a.has("--fix");
  if (id == "paperboat.update") return a.has("--install");
  if (id == "paperboat.channel") return !a.pos.empty();
  if (id == "paperboat.settings") return a.arg(0) == "set";
  if (id == "hub.config") return a.pos.size() >= 3;
  if (id == "paperboat.share") return !a.has("--serve");  // what the service runs: nothing anybody started
  return true;
}

// The words as typed, but --json and --socket, each argument with whether commands.toml lets it be shown.
std::vector<console::Word> console_words(const Args& a) {
  const auto may = [&](const std::string& what) { return std::ranges::find(a.cmd->told, what) != a.cmd->told.end(); };
  std::vector<console::Word> out;
  std::vector<std::string> plain;  // the plain words so far, the command's own first
  std::size_t total = 0;
  for (std::size_t i = 0; i < a.raw.size(); ++i)
    if (a.raw[i] != "--json" && i + 1 < a.raw.size() && takes_value(a.raw[i], plain, a.raw[i + 1])) ++i;
    else if (!(a.raw[i].starts_with("--") && a.raw[i].size() > 2)) ++total, plain.push_back(a.raw[i]);
  const std::size_t named = total - a.pos.size();
  plain.clear();
  for (std::size_t i = 0; i < a.raw.size(); ++i) {
    const std::string& s = a.raw[i];
    if (s == "--json") continue;
    if (i + 1 < a.raw.size() && takes_value(s, plain, a.raw[i + 1])) {
      ++i;
      if (s == "--socket") continue;
      out.push_back({s, true, true});
      out.push_back({a.raw[i], may(s), false});
    } else if (s.starts_with("--") && s.size() > 2) {
      const auto eq = s.find('=');
      out.push_back({s.substr(0, eq), true, true});
      if (eq != std::string::npos) out.push_back({s.substr(eq + 1), false, false});
    } else {
      plain.push_back(s);
      if (plain.size() <= named) out.push_back({s, true, true});
      else out.push_back({s, may("*") || may(std::to_string(plain.size() - named)), false});
    }
  }
  return out;
}

// What this command does from here, said to a paperboatd that runs; `of`: what who started it knows the run by.
void tell_console(Args& a, const std::string& of) {
  if (!console_shows(a)) return;
  console::Run run;
  try {
    run.socket = a.socket();
  } catch (const std::exception&) {  // no folder for it (pb#176): the command says so itself where it needs one
    return;
  }
  run.from = started_from();
  run.of = of;
  run.words = console_words(a);
  run.output = a.cmd->console == "output";
  run.errors_only = a.json_out;
  console::start(run);
}

}  // namespace

int main(int argc, char** argv) {
  // where paperboatd looks too: from a Launcher opened in the Finder, node (an app's needs, and its server) is in
  // /opt/homebrew/bin or /usr/local/bin, which launchd's PATH hasn't (QA of 0.6.0, NB5)
  paperboat::paths::add_tool_dirs(true);
  // what who started this run knows it by (the Launcher's own runs): this command's only, not what it starts
  const char* const run_of = std::getenv("PAPERBOAT_RUN");
  const std::string of = run_of ? run_of : "";
  ::unsetenv("PAPERBOAT_RUN");
  Args a = parse(argc, argv);
  g_command = &a;
  try {
    // a share that still runs the version before says nothing of itself: the next command does. Not to what a share runs,
    // which nobody reads (it has PAPERBOAT_SHARE_VERSION), and not by `share`, which sees to its own
    if (!std::getenv("PAPERBOAT_SHARE_VERSION") && !(a.cmd && a.cmd->id == "paperboat.share")) share::say_old(share_script());
    if (a.has("--version") && (!a.cmd || a.cmd->exec.empty())) {  // an app's own command may take one (`hub site … --version 1.2`)
      std::cout << "paperboat " << PAPERBOAT_VERSION << "\n";
      return 0;
    }
    if (!a.cmd) {
      if (a.pos.empty() && !a.json_out) {  // no command: the TUI on a terminal, else the help
        launch_tui();
        a.cmd = find_id("paperboat.help");
        return paperboat_help(a);
      }
      if (a.pos.size() == 1 && group_help(a.pos[0], a.json_out)) return 0;  // `package`, `package --help` (#642)
      throw unknown_command(a.pos);
    }
    if (a.has("--help")) {
      a.pos = words(a.cmd->name);
      return paperboat_help(a);
    }
    refuse_unknown_flags(a);
    const struct Telling {
      Args& a;
      ~Telling() { report_list(a); }
    } telling{a};
    if (a.cmd->exec.empty()) tell_console(a, of);  // before the offer of a part's package, which may install it
    if (const auto offered = component_package_offer(a)) {
      console::end(*offered == 0);
      return *offered;
    }
    if (!a.cmd->exec.empty()) {
      const char* from = std::getenv("PAPERBOAT_FROM");
      const bool launchers_run = a.cmd->name == "run" && from && std::string_view(from) == "launcher";
      return launchers_run ? run_as_session(*a.cmd, a.raw) : run_app_command(*a.cmd, a.raw);
    }
    const auto it = handlers().find(a.cmd->id);
    if (it == handlers().end()) throw say("paperboat.msg.not-in-build", {{"command", a.cmd->name}}, 2);
    // `share` runs on for as long as a terminal's share does, and `app open` as long as its app: what others update
    // meanwhile is theirs to see to
    std::optional<SharedAppsWatch> watch;
    if (a.cmd->id != "paperboat.share" && a.cmd->id != "app.open") watch.emplace();
    // --example says what --reopen opens last; an app command has a dry run only with it
    if (!a.has("--reopen"))
      for (const char* flag : {"--example", "--dry-run"})
        if (a.has(flag) && (std::string_view(flag) == "--example" || a.cmd->id == "app.update" || a.cmd->id == "app.install"))
          throw say("paperboat.msg.reopen-first", {{"command", a.cmd->name}, {"flag", flag}}, 2);
    const int code = a.has("--reopen") ? with_reopen(a, it->second) : with_report(a, it->second);
    console::end(code == 0);
    return code;
  } catch (const network::Interrupted& i) {  // what it ran is ended and its folders are gone: this command ends as the signal ends one
    console::end(false);
    std::signal(i.signal, SIG_DFL);
    std::raise(i.signal);
    return 128 + i.signal;
  } catch (const Failure& f) {
    console::end(false, f.what());  // before it is printed, so it is said once
    if (a.json_out) {
      json e = f.extra;
      e["error"] = f.what();
      print_json(e);
    } else {
      std::cerr << "paperboat: " << f.what() << "\n";
      // the Launcher's and the TUI's client reads the words, and the id on a line of its own, which it asks for
      // (@paperboat/client's transport); a person at a terminal gets the words alone
      if (const char* id = std::getenv("PAPERBOAT_SAY_ID"); id && std::string_view(id) == "1" && f.extra.contains("msg"))
        std::cerr << "paperboat-msg: " << f.extra["msg"].get<std::string>() << "\n";
    }
    return f.code;
  } catch (const std::exception& e) {
    // paperboatd's refusal names its message (ControlError::msg), as one said elsewhere does (said::Said): passed on as
    // the CLI's own are
    const auto* daemon = dynamic_cast<const ControlError*>(&e);
    const auto* spoken = dynamic_cast<const said::Said*>(&e);
    const std::string id = daemon ? daemon->msg : spoken ? spoken->id
                                                         : "";
    console::end(false, e.what());
    if (a.json_out) {
      json j = {{"error", e.what()}};
      if (!id.empty()) j["msg"] = id;
      print_json(j);
    } else {
      std::cerr << "paperboat: " << e.what() << "\n";
      if (const char* say_id = std::getenv("PAPERBOAT_SAY_ID"); say_id && std::string_view(say_id) == "1" && !id.empty())
        std::cerr << "paperboat-msg: " << id << "\n";
    }
    return 1;
  }
}
