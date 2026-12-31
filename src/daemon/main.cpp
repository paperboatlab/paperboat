// paperboatd: the per-user runtime daemon. Owns every runtime instance (leases), serves
// paperboat-control/0 on a Unix socket, reaps what a previous daemon left, and exits when idle.
//
//   paperboatd [--socket PATH] [--state DIR] [--runtimes DIR]... [--idle-exit SECONDS] [--idle-timeout SECONDS]
//
// Crash safety: before any thread starts, the daemon forks a cleaner that holds one end of a pipe and
// knows every running instance. When the daemon ends in any way (kill -9 included) the pipe closes and
// the cleaner removes them. A later daemon also reaps instances labelled with a daemon that is gone.
// POSIX only for now.

#include "../lib/posix.hpp"
#include "../pbrd/doors.hpp"
#include "../lib/text_util.hpp"
#include "holds.hpp"

#ifdef __APPLE__
#include <libproc.h>
#endif
#include "paperboat/catalog.hpp"
#include "paperboat/control.hpp"
#include "paperboat/manager.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"
#include "said.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

#include <spawn.h>

extern char** environ;

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef PAPERBOAT_VERSION
#define PAPERBOAT_VERSION "0.0.0-dev"
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace paperboat;

namespace {

void log(const std::string& line) { std::cerr << "paperboatd: " << line << std::endl; }

// --- the cleaner: a child that removes the daemon's instances once the daemon is gone ---

void run_cleaner(int in) {
  for (int s : {SIGINT, SIGTERM, SIGHUP}) std::signal(s, SIG_IGN);  // a terminal's Ctrl-C must not take it too
  std::map<std::string, std::vector<std::string>> live;  // instance -> its remove command
  std::string buf, line;
  char chunk[4096];
  for (;;) {
    const ssize_t r = ::read(in, chunk, sizeof chunk);
    if (r <= 0) break;
    buf.append(chunk, static_cast<std::size_t>(r));
    while (text::take_line(buf, line)) {
      try {
        const json msg = json::parse(line);
        if (msg["op"] == "+") live[msg["name"]] = msg["cmd"].get<std::vector<std::string>>();
        else live.erase(msg["name"].get<std::string>());
      } catch (...) {
      }
    }
  }
  for (const auto& [name, cmd] : live) {
    std::vector<char*> argv;  // made before the fork: the child allocates nothing
    for (const auto& a : cmd) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
      const int null = ::open("/dev/null", O_RDWR);
      dup2(null, 1);
      dup2(null, 2);
      execvp(argv[0], argv.data());
      _exit(127);
    }
    if (pid > 0) waitpid(pid, nullptr, 0);
  }
  _exit(0);
}

// --- daemon identity: "<boot id>:<pid>" ---

bool daemon_alive(const std::string& id) {
  const auto colon = id.rfind(':');
  if (colon == std::string::npos) return false;
  if (id.substr(0, colon) != paths::boot_id()) return false;  // a previous boot: certainly gone
  const int pid = std::atoi(id.c_str() + colon + 1);
  if (pid <= 0 || ::kill(pid, 0) != 0) return false;
#ifdef __APPLE__
  char name[64] = {};
  ::proc_name(pid, name, sizeof name);
  return std::string(name) == "paperboatd";
#else
  std::ifstream comm("/proc/" + std::to_string(pid) + "/comm");
  std::string name;
  std::getline(comm, name);
  return name == "paperboatd";
#endif  // a reused pid is someone else
}

// --- clients ---

// A client's writes time out (SO_SNDTIMEO, set at accept): one that stops reading is dropped then, its leases released,
// never a thread (or the events of every other client) held up for good (pb#174).
constexpr int kSendTimeoutS = 5;

struct Client {
  int id = 0;
  int fd = -1;
  int pid = 0;  // the process at the other end, as the socket says it
  std::mutex write;
  bool subscribed = false;
  bool console = false;  // it asked for the Console's lines, and gets only those
  bool gone = false;  // a write failed: nothing more is sent, and its reader ends
  std::string console_run, console_from;  // a command whose start it said (console.say) and not yet its end; its reader's
  bool send(const json& j) {
    std::lock_guard lock(write);
    if (gone) return false;
    if (write_json_line(fd, j)) return true;
    gone = true;
    ::shutdown(fd, SHUT_RDWR);  // serve_client's read ends: the client is dropped as one that went away
    return false;
  }
};

std::mutex g_clients_mutex;
std::list<std::shared_ptr<Client>> g_clients;
std::atomic<bool> g_stop{false};
std::atomic<bool> g_asked_to_stop{false};  // by a command or a signal: holders wait for a daemon, and start none
Holds* g_holds = nullptr;
int g_wake = -1;  // the write end of the accept loop's self-pipe

// Ends the accept loop at once, on every platform (macOS's shutdown() of a listening socket doesn't end an accept, pb#211).
void stop_daemon() {
  g_stop = true;
  const char c = 0;
  [[maybe_unused]] const auto n = ::write(g_wake, &c, 1);  // async-signal-safe; a full pipe is woken already
}
std::atomic<long long> g_last_activity{0};
std::atomic<int> g_in_flight{0};  // requests being answered
std::atomic<int> g_acquiring{0};  // acquires being answered
std::atomic<bool> g_retiring{false};  // it goes: every acquire from now on is refused
std::mutex g_retire_mutex;

long long now_s();

// --- the pbr service (docs/pbr/api.md): a helper this daemon starts, watches and stops with itself ---
//
// paperboat-pbr serves paperboat-pbr/0 on pbr.sock beside the control socket. It is a process of its own, so a damaged
// or hostile file can crash or stall only it, never the runtimes this daemon holds; one that dies is started again. A
// socket pair joins the two: the helper says on it how many connections it has open, which count as clients for the
// idle exit, and it stops when this daemon's end closes, however this daemon ends.

struct PbrService {
  fs::path exe, socket;
  fs::path control;                          // this daemon's control socket,
  std::optional<posix::FileId> control_own;  // and the file it bound there
  std::atomic<bool> up{false};
  std::atomic<int> clients{0};
  std::atomic<pid_t> pid{-1};
  std::atomic<int> fd{-1};
  std::thread watcher;
  // The leases that have a socket of their own (docs/pbr/api.md 1.1): the helper is told of each, one started again of
  // all of them. Guarded by the mutex, with what is said to the helper.
  std::mutex doors_mutex;
  std::map<std::string, std::shared_ptr<const LeaseSocket>> doors;
  int told = -1;  // the end the helper is told on
};
PbrService g_pbr;

// With doors_mutex held. A helper that doesn't take what it is told is stuck: it is started again, and told anew.
void tell_pbr(const std::function<bool(int)>& say) {
  if (g_pbr.told < 0 || say(g_pbr.told)) return;
  g_pbr.told = -1;
  if (const pid_t pid = g_pbr.pid; pid > 0) ::kill(pid, SIGKILL);
}

// Serves a lease's socket until what this returns goes.
std::shared_ptr<void> open_door(std::shared_ptr<const LeaseSocket> socket) {
  const std::string lease = socket->lease;
  std::lock_guard lock(g_pbr.doors_mutex);
  tell_pbr([&](int to) { return pbrd::send_door(to, *socket); });
  g_pbr.doors[lease] = std::move(socket);
  return {nullptr, [lease](void*) {
            std::lock_guard held(g_pbr.doors_mutex);
            g_pbr.doors.erase(lease);
            tell_pbr([&](int to) { return pbrd::send_line(to, "leave " + lease + "\n"); });
          }};
}

// Whether paperboatd may stop now, as nothing runs in it and no one is connected to its pbr service (an upgrade replaced
// it, or `daemon stop --if-idle`). Once it says yes, every acquire is refused, so no session starts in a daemon that is going: the acquire counts itself
// before it looks at g_retiring, and this sets g_retiring before it looks at the count (both sequentially consistent),
// so one of the two always sees the other.
bool may_retire(const Manager& m) {
  std::lock_guard lock(g_retire_mutex);
  if (g_retiring) return true;
  g_retiring = true;
  if (g_acquiring == 0 && m.running() == 0 && g_pbr.clients == 0 && !(g_holds && g_holds->busy())) return true;
  g_retiring = false;
  return false;
}

// Whether another paperboatd serves at this one's path (its folder went and came back): pbr.sock is its helper's then.
bool path_taken() {
  const auto there = posix::file_id(g_pbr.control.c_str());
  return there && there != g_pbr.control_own;
}

pid_t spawn_pbr(int child_end) {
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&actions, child_end, 3);  // dup2 clears the end's close-on-exec
  const std::string exe = g_pbr.exe.string(), sock = g_pbr.socket.string();
  std::vector<char*> argv = {const_cast<char*>(exe.c_str()), const_cast<char*>("--socket"), const_cast<char*>(sock.c_str()),
                             const_cast<char*>("--parent"), const_cast<char*>("3"), nullptr};
  // signals this daemon blocks for its sigwait thread are unblocked in the helper, which waits for its own
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_setsigmask(&attr, &none);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK);
  pid_t pid = -1;
  const int r = [&] {
    const posix::ForkTurn turn;
    return ::posix_spawn(&pid, exe.c_str(), &actions, &attr, argv.data(), environ);
  }();
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  if (r != 0) errno = r;
  return r == 0 ? pid : -1;
}

// The helper on a socket pair of its own, this daemon's end of which is `end`; -1 (errno) when it cannot be started.
pid_t start_helper(int& end) {
  int sv[2];
  if (posix::socketpair_cloexec(sv) != 0) return -1;
  const int child_end = ::fcntl(sv[1], F_DUPFD_CLOEXEC, 10);  // never 3 itself, which dup2 would leave close-on-exec
  ::close(sv[1]);
  const pid_t pid = child_end < 0 ? -1 : spawn_pbr(child_end);
  const int why = errno;
  if (child_end >= 0) ::close(child_end);
  if (pid <= 0) ::close(sv[0]);
  else end = sv[0];
  errno = why;
  return pid;
}

// Before the next start of a helper that keeps failing: a second longer each time, 30 at most.
void pause_pbr(int failures, const std::atomic<bool>& stopping) {
  for (int i = 0; i < std::min(failures, 30) * 10 && !stopping; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void broadcast(const json& event);  // below, to every client that subscribed

void watch_pbr(const std::atomic<bool>& stopping) {
  int failures = 0;
  bool said_cannot = false;
  while (!stopping) {
    if (path_taken()) {
      log("pbr service: not started, as another paperboatd serves on " + g_pbr.control.string());
      return;
    }
    const long long started = now_s();
    int end = -1;
    const pid_t pid = start_helper(end);
    if (pid <= 0) {
      if (!said_cannot) log("pbr service: cannot start " + g_pbr.exe.string() + " (" + std::strerror(errno) + "): trying again");
      said_cannot = true;
      pause_pbr(++failures, stopping);
      continue;
    }
    said_cannot = false;
    g_pbr.pid = pid;
    g_pbr.fd = end;
    {
      std::lock_guard lock(g_pbr.doors_mutex);
      g_pbr.told = end;
      for (const auto& [lease, socket] : g_pbr.doors) tell_pbr([&](int to) { return pbrd::send_door(to, *socket); });
    }
    // a stop that came before pid and fd were set found nothing to stop: stop it here, or this read never ends
    if (stopping) {
      ::shutdown(end, SHUT_RDWR);
      ::kill(pid, SIGTERM);
    }
    // up once its socket is there; told how many connections it has open from then on
    std::string buf, line;
    char chunk[256];
    int status = 0;
    bool reaped = false;
    for (;;) {
      // The pair ends when the helper does, unless another process holds a copy of the helper's end (one started just
      // as the pair was made: a Mac cannot make it close-on-exec at once). So its exit is asked for too.
      pollfd from{end, POLLIN, 0};
      if (::poll(&from, 1, 500) <= 0) {
        reaped = ::waitpid(pid, &status, WNOHANG) != 0;
        if (reaped) break;
        continue;
      }
      const ssize_t n = ::read(end, chunk, sizeof chunk);
      if (n <= 0) break;
      if (!g_pbr.up && fs::exists(g_pbr.socket)) g_pbr.up = true;
      buf.append(chunk, static_cast<std::size_t>(n));
      while (text::take_line(buf, line)) {
        if (line.starts_with("clients ")) {
          g_pbr.clients = std::atoi(line.c_str() + 8);
          g_last_activity = now_s();
        } else if (line.starts_with("event ")) {  // of a .pbr file it writes (docs/pbr/api.md 4)
          if (const json event = json::parse(line.substr(6), nullptr, false); event.is_object()) broadcast(event);
        }
      }
    }
    // Its connections count as none from here, however long they had been quiet, but what they served comes back to the
    // next one: the whole idle time starts again, before the count drops. Not for one that keeps dying at once, which
    // would hold this daemon for ever.
    const bool at_once = now_s() - started < 10;
    if (!at_once || failures == 0) g_last_activity = now_s();
    g_pbr.up = false;
    g_pbr.clients = 0;
    g_pbr.fd = -1;
    {
      std::lock_guard lock(g_pbr.doors_mutex);
      g_pbr.told = -1;
    }
    ::close(end);
    // gone: by our stop, or on its own (a crash), when it is started again, less often each time it fails at once
    for (int i = 0; i < 50 && !reaped; ++i) {
      reaped = ::waitpid(pid, &status, WNOHANG) != 0;
      if (!reaped) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (!reaped) {
      ::kill(pid, SIGKILL);
      ::waitpid(pid, &status, 0);
    }
    g_pbr.pid = -1;
    if (stopping) return;
    log("pbr service: paperboat-pbr ended (" +
        (WIFSIGNALED(status) ? "signal " + std::to_string(WTERMSIG(status)) : "exit " + std::to_string(WEXITSTATUS(status))) +
        "): starting it again");
    failures = at_once ? failures + 1 : 0;
    pause_pbr(failures, stopping);
  }
}

void start_pbr(const fs::path& control_socket, const std::optional<posix::FileId>& own, const std::atomic<bool>& stopping) {
  g_pbr.exe = paths::exe_dir() / "paperboat-pbr";
  g_pbr.socket = control_socket.parent_path() / "pbr.sock";
  g_pbr.control = control_socket;
  g_pbr.control_own = own;
  if (!fs::exists(g_pbr.exe)) {
    log("no paperboat-pbr beside paperboatd: no pbr service");
    return;
  }
  g_pbr.watcher = std::thread(watch_pbr, std::cref(stopping));
}

// Stops the helper: its end of the pair closes, so it stops serving and exits, and the watcher reaps it.
void stop_pbr() {
  if (!g_pbr.watcher.joinable()) return;
  if (const int fd = g_pbr.fd; fd >= 0) ::shutdown(fd, SHUT_RDWR);
  if (const pid_t pid = g_pbr.pid; pid > 0) ::kill(pid, SIGTERM);
  g_pbr.watcher.join();
}

long long now_s() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void broadcast(const json& event) {
  std::vector<std::shared_ptr<Client>> to;
  {
    std::lock_guard lock(g_clients_mutex);
    for (const auto& c : g_clients)
      if (c->subscribed) to.push_back(c);
  }
  for (const auto& c : to) c->send(event);
}

AcquireRequest acquire_request(const json& a, const std::string& fallback_owner) {
  AcquireRequest r;
  r.runtime = a.at("runtime").get<std::string>();
  r.mode = a.value("mode", std::string("station"));
  r.command = a.value("command", std::vector<std::string>{});
  r.project = a.value("project", std::string());
  r.work = a.value("work", std::string());
  r.policy = policy_from_json(a.value("policy", json::object()));
  r.readonly = a.value("readonly", false);
  r.readonly_paths = a.value("readonly_paths", std::vector<std::string>{});
  r.scope = a.value("scope", std::string());
  r.source = a.value("source", std::string());
  r.own = a.value("own", false);
  r.backend = a.value("backend", std::string());
  r.owner = a.value("owner", fallback_owner);
  r.allow_unpinned = a.value("allow_unpinned", false);
  return r;
}

// ── the Console's lines (docs/control.md "Console"): the CLI says what a command does, the daemon keeps the last of it
//    in memory and passes it on to who asked ──

constexpr std::size_t kConsoleLines = 500, kConsoleBytes = std::size_t{512} << 10;
constexpr std::size_t kConsoleText = 1000, kConsoleWord = 128, kConsoleChange = std::size_t{16} << 10;

struct ConsoleLine {
  json event;
  std::string at;  // run and key of a progress line, which the next one of them replaces
  std::size_t bytes = 0;
};

// Held while a line is kept and sent, so every Console has the lines in one order.
std::mutex g_console_mutex;
std::deque<ConsoleLine> g_console;
std::size_t g_console_bytes = 0;
long long g_console_seq = 0;

// `s` in at most `limit` bytes, cut between two characters.
std::string cut(std::string s, std::size_t limit) {
  if (s.size() <= limit) return s;
  std::size_t n = limit;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  s.resize(n);
  return s;
}

// One line of a command's (console.say): what is not of its form is left out. Nothing is answered.
void console_say(Client& from, const json& a) {
  const auto word = [&](const char* key) {
    const auto it = a.find(key);
    return it != a.end() && it->is_string() ? cut(it->get<std::string>(), kConsoleWord) : std::string();
  };
  const std::string run = word("run"), kind = word("kind"), key = word("key"), of = word("of");
  const auto text = a.find("text");
  if (run.empty() || text == a.end() || !text->is_string()) return;
  if (kind != "cmd" && kind != "out" && kind != "progress" && kind != "ok" && kind != "failed") return;

  ConsoleLine line;
  line.event = {{"event", "console.line"}, {"run", run}, {"from", word("from")}, {"kind", kind}, {"text", cut(text->get<std::string>(), kConsoleText)}, {"at", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()}};
  if (!of.empty()) line.event["of"] = of;
  if (const auto change = a.find("change"); change != a.end() && change->is_object() && change->dump().size() <= kConsoleChange) line.event["change"] = *change;
  if (kind == "progress" && !key.empty()) line.at = run + '\n' + key;
  if (kind == "cmd") from.console_run = run, from.console_from = word("from");
  if (kind == "ok" || kind == "failed") from.console_run.clear();

  std::lock_guard lock(g_console_mutex);
  const auto same = line.at.empty() ? g_console.end() : std::ranges::find(g_console, line.at, &ConsoleLine::at);
  // a progress line that replaces one keeps its number: a reader puts a line it has in the place of that one
  line.event["seq"] = same == g_console.end() ? ++g_console_seq : same->event["seq"].get<long long>();
  line.bytes = line.event.dump().size();
  const json event = line.event;
  if (same == g_console.end()) {
    g_console_bytes += line.bytes;
    g_console.push_back(std::move(line));
  } else {
    g_console_bytes += line.bytes - same->bytes;
    *same = std::move(line);
  }
  while (!g_console.empty() && (g_console.size() > kConsoleLines || g_console_bytes > kConsoleBytes)) {
    g_console_bytes -= g_console.front().bytes;
    g_console.pop_front();
  }
  std::vector<std::shared_ptr<Client>> to;
  {
    std::lock_guard clients(g_clients_mutex);
    for (const auto& c : g_clients)
      if (c->console) to.push_back(c);
  }
  for (const auto& c : to) c->send(event);
}

// A command that went without saying how it ended (Ctrl C, a crash) ended as failed, with no words.
void console_left(Client& c) {
  if (!c.console_run.empty()) console_say(c, {{"run", c.console_run}, {"from", c.console_from}, {"kind", "failed"}, {"text", ""}});
}

// A Console that subscribes has the lines kept first, and every later one after them.
void console_subscribe(Client& c) {
  std::lock_guard lock(g_console_mutex);
  {
    std::lock_guard clients(g_clients_mutex);
    c.console = true;
  }
  for (const auto& line : g_console) c.send(line.event);
}

// ── packages (pb#258): the daemon tells, it never installs ──

// packages.status is `paperboat package status --json`, run beside this daemon: one reading of installed.toml and the
// kinds, the CLI's.
json packages_status() {
  std::string cli = (paths::exe_dir() / "paperboat").string();
  if (!fs::exists(cli)) cli = which("paperboat");
  if (cli.empty()) throw said::error("paperboat.msg.cli-not-found", {{"dir", paths::exe_dir().string()}});
  const auto r = ProcessRunner::run_sync({cli, "package", "status", "--json"}, {}, {}, std::chrono::seconds(30));
  json out;
  try {
    out = json::parse(r.stdout_text);
  } catch (const json::exception&) {
    throw said::error("paperboat.msg.package-status-unreadable", {{"code", std::to_string(r.exit_code)}});
  }
  // the CLI's own refusal, its id with it; else that it failed
  if (!r.ok() && out.contains("error")) throw said::Said(out.value("msg", std::string()), out.value("error", std::string()));
  if (!r.ok()) throw said::error("paperboat.msg.package-status-failed", {{"code", std::to_string(r.exit_code)}});
  return out;
}

std::vector<std::string> words_of(const json& args, const char* key) {
  const json v = args.value(key, json::array());
  if (!v.is_array()) throw said::error("paperboat.msg.must-be-words", {{"key", key}});
  for (const auto& w : v)
    if (!w.is_string()) throw said::error("paperboat.msg.must-be-words", {{"key", key}});
  return v.get<std::vector<std::string>>();
}

// What the CLI reports after a transaction, passed on as an event to every subscriber, whoever started it.
json package_event(const std::string& op, const json& args) {
  json e = args.is_object() ? args : json::object();
  if (op == "packages.changed") {
    e["kinds"] = words_of(args, "kinds");
    for (const char* key : {"added", "removed", "packages"})
      if (!e.value(key, json::array()).is_array()) throw said::error("paperboat.msg.must-be-list", {{"key", key}});
  } else if (!args.value("package", json()).is_string() || !args.value("why", json()).is_string()) {
    throw said::error("paperboat.msg.packages-failed-form");
  }
  e["event"] = op;
  return e;
}

json handle(Manager& m, Client& c, const std::string& op, const json& args, const std::string& daemon_id) {
  if (auto held = g_holds->handle(c.id, c.pid, op, args)) return *held;
  if (op == "hello" || op == "ping") {
    json r = {{"protocol", kControlProtocol}, {"version", PAPERBOAT_VERSION}, {"daemon", daemon_id}, {"pid", ::getpid()}, {"backends", m.backends()}, {"features", json::array({"readonly_paths", "own", "holds"})}};
    if (g_pbr.up) {  // while its pbr service runs (docs/control.md)
      r["features"].push_back("pbr");
      r["pbr"] = {{"socket", g_pbr.socket.string()}, {"version", PAPERBOAT_VERSION}};
    }
    return r;
  }
  if (op == "runtimes.list") {
    json r = m.runtimes(args.value("runtime", std::string()));
    r["backends"] = m.backends();
    return r;
  }
  if (op == "backends") return m.backends();
  if (op == "ps") return m.ps();
  if (op == "stats") return m.stats(args.at("lease").get<std::string>());
  if (op == "interrupt") return {{"delivered", m.interrupt(args.at("lease").get<std::string>())}};
  if (op == "runtime.cancel") return m.cancel(args.at("lease").get<std::string>(), c.id);
  if (op == "logs") return {{"text", m.logs(args.at("lease").get<std::string>(), args.value("tail", 200))}};
  if (op == "pull")
    return m.pull(args.at("runtime").get<std::string>(), args.value("backend", std::string()),
                  [&](std::string_view stream, std::string_view line) {
                    c.send({{"event", "pull.progress"}, {"stream", stream}, {"line", line}});
                  });
  if (op == "machine.init")  // podman machine init, when the user agrees (paperboat#1): the download's lines meanwhile
    return m.init_machine([&](std::string_view stream, std::string_view line) {
      c.send({{"event", "machine.progress"}, {"stream", stream}, {"line", line}});
    });
  if (op == "acquire") {
    ++g_acquiring;
    const struct Done {
      ~Done() { --g_acquiring; }
    } done;
    if (g_retiring) throw said::error("paperboat.msg.daemon-stopping");
    return m.acquire(acquire_request(args, "client-" + std::to_string(c.id)), c.id);
  }
  if (op == "release") {
    m.release(args.at("lease").get<std::string>(), c.id, args.value("stop", false));
    return json::object();
  }
  if (op == "volumes") return m.volumes();
  if (op == "prune") return m.prune(args.value("dry_run", false));
  if (op == "packages.status") return packages_status();
  if (op == "list.changed") {
    broadcast({{"event", op}});
    return json::object();
  }
  if (op == "packages.changed" || op == "packages.failed") {
    broadcast(package_event(op, args));
    return json::object();
  }
  if (op == "licence.token") return {{"token", nullptr}};  // stubbed: paid packages are switched on in pb#262
  if (op == "subscribe") {
    if (args.value("console", false))
      console_subscribe(c);
    else
      c.subscribed = true;
    return json::object();
  }
  if (op == "shutdown") {
    // if_idle: only when nothing runs (after an upgrade, `paperboat daemon stop --if-idle`); no acquire slips in
    if (args.value("if_idle", false) && !may_retire(m)) {
      const auto n = std::max<std::size_t>(1, m.running());  // 0: an acquire under way
      const int open = g_pbr.clients;
      const std::string what = m.running() == 0 && open > 0
                                   ? std::to_string(open) + (open == 1 ? " pbr connection is open" : " pbr connections are open")
                                   : std::to_string(n) + (n == 1 ? " runtime runs" : " runtimes run");
      throw said::error("paperboat.msg.runtimes-running", {{"running", what}});
    }
    // The podman machine paperboatd started goes with it, as at its idle exit (pb#703): no session starts from here,
    // its runtimes end first, and a machine something else uses stays. keep_machine: a restart, whose next paperboatd
    // takes it over.
    if (!args.value("keep_machine", false)) {
      {
        std::lock_guard lock(g_retire_mutex);
        g_retiring = true;
      }
      m.stop_all();
      if (const std::string done = m.stop_started_machine(); !done.empty()) log(done);
    }
    g_asked_to_stop = true;
    stop_daemon();
    return json::object();
  }
  throw said::error("paperboat.msg.unknown-op", {{"op", op}});
}

// A request is one line. A client whose line passes this is dropped: one with no end grew paperboatd's memory without
// bound (#199). What the CLI and the apps send is far under it.
constexpr std::size_t kLongestLine = std::size_t{1} << 20;

void serve_client(Manager& m, std::shared_ptr<Client> c, const std::string& daemon_id) {
  std::string buf, line;
  char chunk[16384];
  for (;;) {
    const ssize_t r = ::read(c->fd, chunk, sizeof chunk);
    if (r <= 0) break;
    buf.append(chunk, static_cast<std::size_t>(r));
    while (text::take_line(buf, line)) {
      g_last_activity = now_s();
      json req;
      try {
        req = json::parse(line);
      } catch (const json::exception&) {
        c->send({{"id", nullptr}, {"ok", false}, {"error", said::words("paperboat.msg.malformed-line")}, {"msg", "paperboat.msg.malformed-line"}});
        continue;
      }
      // a command's line for the Console is not answered: it is said by one that never reads, and may be gone
      if (req.is_object() && req.value("op", json()) == "console.say") {
        if (const auto args = req.find("args"); args != req.end() && args->is_object()) console_say(*c, *args);
        continue;
      }
      const json id = req.value("id", json());
      ++g_in_flight;
      try {
        const json result = handle(m, *c, req.value("op", std::string()), req.value("args", json::object()), daemon_id);
        c->send({{"id", id}, {"ok", true}, {"result", result}});
      } catch (const NoBackend& e) {  // one sentence for every app; each backend's reason in the log
        log("no backend can run " + e.runtime + ": " + e.detail);
        c->send({{"id", id}, {"ok", false}, {"error", said::words("paperboat.msg.no-backend", {{"runtime", e.runtime}, {"why", e.why()}})}, {"msg", "paperboat.msg.no-backend"}});
      } catch (const NotOnPath& e) {  // the same sentence for every app; the engine's words in the log
        log(e.detail);
        c->send({{"id", id}, {"ok", false}, {"error", said::words("paperboat.msg.not-on-path", {{"program", e.program}})}, {"msg", "paperboat.msg.not-on-path"}});
      } catch (const said::Said& e) {  // its own words: the id beside them (the CLI passes it on as msg)
        json no = {{"id", id}, {"ok", false}, {"error", e.what()}};
        if (!e.id.empty()) no["msg"] = e.id;
        c->send(no);
      } catch (const std::exception& e) {
        c->send({{"id", id}, {"ok", false}, {"error", e.what()}});
      }
      --g_in_flight;
      g_last_activity = now_s();
    }
    if (buf.size() > kLongestLine) {
      log("a client's request line passes 1 MiB: the client is dropped");
      break;
    }
  }
  console_left(*c);
  m.drop_client(c->id);  // a client that goes away releases what it held
  g_holds->left(c->id);
  {
    std::lock_guard lock(g_clients_mutex);
    g_clients.remove(c);
  }
  ::close(c->fd);
  g_last_activity = now_s();
}

// The binary as it was at its path when this daemon started. An upgrade (rpm, dpkg, the macOS pkg) writes a new file
// there, and this daemon would serve on as the version before, with that version's runtime registry: modules built
// with the old build image (QA of 0.5.0, B1).
struct ExeId {
  bool ok = false;
  dev_t dev = 0;
  ino_t ino = 0;
  long long mtime = 0;
  bool operator==(const ExeId&) const = default;
};
ExeId exe_id(const fs::path& p) {
  struct stat st{};
  if (::stat(p.c_str(), &st) != 0) return {};
  return {true, st.st_dev, st.st_ino, static_cast<long long>(st.st_mtime)};
}

int listen_on(const fs::path& socket) {
  const int fd = posix::unix_socket();
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  const std::string p = socket.string();
  if (fd < 0 || p.size() >= sizeof sa.sun_path) return -1;
  std::memcpy(sa.sun_path, p.c_str(), p.size() + 1);
  ::unlink(p.c_str());  // stale: we hold the lock, so no other daemon is listening on it
  const mode_t old = ::umask(0177);  // the socket is the user's alone
  const int ok = ::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa);
  ::umask(old);
  if (ok != 0 || ::listen(fd, 64) != 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

// The process at the other end of an accepted socket; 0 when the system doesn't say.
int peer_pid(int fd) {
#ifdef __APPLE__
  pid_t pid = 0;
  socklen_t size = sizeof pid;
  return ::getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &size) == 0 ? pid : 0;
#else
  ucred peer{};
  socklen_t size = sizeof peer;
  return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 ? peer.pid : 0;
#endif
}

}  // namespace

int main(int argc, char** argv) {
  // One an app's server started (Simplicial starts it without the CLI) has that session's tag, PAPERBOAT_SESSION, and
  // the session's stop would end it with every app's runtimes (the CLI's stop_session): it runs again without it.
  if (std::getenv("PAPERBOAT_SESSION") || std::getenv("PAPERBOAT_OWNED")) {
    ::unsetenv("PAPERBOAT_SESSION");
    ::unsetenv("PAPERBOAT_OWNED");
#ifdef __linux__
    const std::string self = "/proc/self/exe";
#else
    const std::string self = (paths::exe_dir() / fs::path(argv[0]).filename()).string();
#endif
    ::execv(self.c_str(), argv);
    std::cerr << "paperboatd: serving with a session's tag, as it can't run again without it: " << std::strerror(errno) << "\n";
  }
  fs::path socket;
  fs::path state = paths::home() / "state";
  std::vector<fs::path> runtime_dirs;
  long long idle_exit = 600, idle_timeout = 300;
  bool idle_timeout_set = false;
  Holds::Times times;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const bool more = i + 1 < argc;
    if (a == "--socket" && more) socket = argv[++i];
    else if (a == "--state" && more) state = argv[++i];
    else if (a == "--runtimes" && more) runtime_dirs.emplace_back(argv[++i]);
    else if (a == "--idle-exit" && more) idle_exit = std::atoll(argv[++i]);
    else if (a == "--window-grace" && more) times.window_grace = std::chrono::seconds(std::atoll(argv[++i]));
    else if (a == "--first-window" && more) times.first_window = std::chrono::seconds(std::atoll(argv[++i]));
    else if (a == "--orphans-after" && more) times.orphans = std::chrono::seconds(std::atoll(argv[++i]));
    else if (a == "--idle-timeout" && more) idle_timeout = std::atoll(argv[++i]), idle_timeout_set = true;
    else if (a == "--version") {
      std::cout << "paperboatd " << PAPERBOAT_VERSION << "\n";
      return 0;
    } else {
      std::cerr << "usage: paperboatd [--socket PATH] [--state DIR] [--runtimes DIR]... [--idle-exit S] [--idle-timeout S]"
                   " [--window-grace S] [--first-window S] [--orphans-after S]\n";
      return 2;
    }
  }
  if (socket.empty()) try {
      socket = paths::control_socket();
    } catch (const std::exception& e) {
      log(e.what());
      return 1;
    }
  if (!idle_timeout_set)
    if (const char* v = std::getenv("PAPERBOAT_IDLE_TIMEOUT")) idle_timeout = std::atoll(v);
  // started from the Finder, launchd's PATH: where Homebrew, Podman Desktop and Docker Desktop put podman and docker
  // (and their helpers, which they run off PATH) after it, pb#118
  paths::add_tool_dirs();

  // One daemon per socket.
  fs::create_directories(socket.parent_path());
  ::chmod(socket.parent_path().c_str(), 0700);
  const fs::path lock_file = socket.string() + ".lock";
  const int lock_fd = ::open(lock_file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (lock_fd < 0 || ::flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
    log("another paperboatd serves " + socket.string());
    return 0;
  }

  // The cleaner, forked while this process has one thread.
  int pipefd[2];
  if (posix::pipe_cloexec(pipefd) != 0) {
    log("pipe failed");
    return 1;
  }
  const pid_t cleaner = ::fork();
  if (cleaner == 0) {
    ::close(pipefd[1]);
    ::close(lock_fd);
    ::setsid();  // not in the daemon's process group: a group kill must not take it along
    run_cleaner(pipefd[0]);
  }
  ::close(pipefd[0]);
  const int cleaner_fd = pipefd[1];
  std::mutex cleaner_mutex;

  // Signals go to one thread that asks the loop to stop.
  sigset_t sigs;
  sigemptyset(&sigs);
  for (int s : {SIGINT, SIGTERM, SIGHUP}) sigaddset(&sigs, s);
  pthread_sigmask(SIG_BLOCK, &sigs, nullptr);
  std::signal(SIGPIPE, SIG_IGN);

  const std::string daemon_id = paths::boot_id() + ":" + std::to_string(::getpid());
  // what runs: the app sessions and stations that hold their entries here
  Holds holds(socket.parent_path().string(), times,
              {broadcast, [](int to, const json& event) {
                 std::shared_ptr<Client> holder;
                 {
                   std::lock_guard lock(g_clients_mutex);
                   for (const auto& c : g_clients)
                     if (c->id == to) holder = c;
                 }
                 if (holder) holder->send(event);
               }});
  g_holds = &holds;
  Catalog catalog = default_catalog();
  for (const auto& d : runtime_dirs) catalog.add_dir(d);
  for (const auto& e : catalog.errors()) log("runtime manifest skipped: " + e);

  std::vector<std::unique_ptr<Backend>> backends;
  // a Mac's engines run in a VM: a session's socket is relayed through `exec` (paperboat#1)
  const bool relay = exec_transport(this_system());
  if (relay) log("containers' sessions and stations are reached through exec (the exec transport)");
  backends.push_back(make_oci_backend("podman", "", relay));
  backends.push_back(make_oci_backend("docker", "", relay));
  backends.push_back(make_native_backend(state / "native"));
  ManagerOptions options;
  options.daemon_id = daemon_id;
  options.state = state;
  options.ipc = paths::ipc_dir(socket);  // this daemon's alone, as its lock is, and short enough for a lease's socket (pb#561)
  options.idle_timeout = std::chrono::seconds(idle_timeout);
  options.probe_later = true;  // listen first: podman info and docker info can take 20 s each on a busy host (QA of 0.7.0, P5)
  if (fs::exists(paths::exe_dir() / "paperboat-pbr")) options.pbr = open_door;
  if (const char* order = std::getenv("PAPERBOAT_BACKENDS")) {  // "native" or "docker,native"
    options.order_given = true;  // obeyed as given, on a Mac too
    options.backend_order.clear();
    std::string s = order;
    for (std::size_t at = 0; at <= s.size();) {
      const auto comma = s.find(',', at);
      options.backend_order.push_back(s.substr(at, comma - at));
      if (comma == std::string::npos) break;
      at = comma + 1;
    }
  }
  Manager manager(std::move(catalog), std::move(backends), options, [](const json& e) {
    if (e.value("event", "") == "backend.unlisted") log(e.value("backend", "") + " could not list its instances: their leases are left as they were, nothing is reaped");
    if (e.value("event", "") == "backend.listed") log(e.value("backend", "") + " lists its instances again");
    if (e.value("event", "") == "backend.unavailable") log(e.value("backend", "") + " is unavailable: " + e.value("reason", ""));
    if (e.value("event", "") == "runtime.interrupted")
      log("interrupted " + e.value("lease", "") + (e.value("cell", "").empty() ? ": no request named" : ": request " + e.value("cell", "")) +
          (e.value("delivered", false) ? "" : " (not delivered)"));
    if (e.value("event", "") == "engine.starting") log("starting " + e.value("engine", "") + "'s machine " + e.value("machine", ""));
    if (e.value("event", "") == "engine.started") log("started " + e.value("engine", "") + "'s machine " + e.value("machine", "") + ": it stops when paperboatd exits idle");
    if (e.value("event", "") == "engine.start_failed") log(e.value("engine", "") + "'s machine " + e.value("machine", "") + " didn't start: " + e.value("error", ""));
    if (e.value("event", "") == "engine.machine_missing") log(e.value("engine", "") + " has no machine yet: " + e.value("command", ""));
    if (e.value("event", "").starts_with("precompile.")) {
      const std::string what = e.value("runtime", "") + "'s precompiled image (" + e.value("backend", "") + ")", event = e.value("event", "");
      if (event == "precompile.started") log("building " + what);
      if (event == "precompile.done") log("built " + what + " in " + std::to_string(static_cast<int>(e.value("seconds", 0.0))) + " s");
      if (event == "precompile.failed") log(what + " wasn't built: " + e.value("error", ""));
      if (event == "precompile.skipped") log("not building " + what + " now: " + e.value("reason", ""));
    }
    if (e.value("event", "") == "runtime.reinterrupted")
      log("interrupted " + e.value("lease", "") + " again: request " + e.value("cell", "") + " still runs");
    broadcast(e);
  });
  manager.on_instance = [&](const Instance& i, const Backend& b, bool started) {
    std::lock_guard lock(cleaner_mutex);
    const json msg = started ? json{{"op", "+"}, {"name", i.name}, {"cmd", b.remove_command(i)}} : json{{"op", "-"}, {"name", i.name}};
    const std::string line = msg.dump() + "\n";
    if (::write(cleaner_fd, line.data(), line.size()) < 0) log("cleaner is gone");
  };

  const int listen_fd = listen_on(socket);
  const auto own_socket = posix::file_id(socket.c_str());
  int wake[2];
  if (listen_fd < 0 || posix::pipe_cloexec(wake) != 0) {
    log("cannot listen on " + socket.string() + ": " + std::strerror(errno));
    return 1;
  }
  ::fcntl(listen_fd, F_SETFL, ::fcntl(listen_fd, F_GETFL) | O_NONBLOCK);
  ::fcntl(wake[1], F_SETFL, ::fcntl(wake[1], F_GETFL) | O_NONBLOCK);
  g_wake = wake[1];
  log("serving " + std::string(kControlProtocol) + " on " + socket.string() + " as " + daemon_id);
  g_last_activity = now_s();

  // the engines probed and the dead daemons' instances reaped beside the serving: what needs them waits for it
  std::thread settling([&] {
    try {
      for (const auto& name : manager.settle(daemon_alive)) log("reaped " + name + " (its daemon is gone)");
    } catch (const std::exception& e) {
      log(std::string("probing the engines failed: ") + e.what());
    }
  });
  settling.detach();

  start_pbr(socket, own_socket, g_stop);

  std::thread signals([&] {
    int sig = 0;
    sigwait(&sigs, &sig);
    g_asked_to_stop = true;
    stop_daemon();
  });
  signals.detach();

  const fs::path exe = paths::exe_dir() / "paperboatd";
  const ExeId started_as = exe_id(exe);
  std::thread ticker([&] {
    bool replaced = false;
    while (!g_stop) {
      const bool exited = manager.wait_exit(std::chrono::seconds(1));  // an exec runtime's end: its holder waits
      static int n = 0;
      holds.tick();
      manager.reinterrupt();
      if (++n % 2 == 0 || exited) manager.tick();
      // replaced by an upgrade: it goes once nothing runs in it and nothing is asked for a moment, whoever is connected
      // (a subscriber follows again); the next client, an app's own connection too, starts the new one
      if (started_as.ok && !replaced && n % 2 == 0 && !(exe_id(exe) == started_as)) {
        replaced = true;
        log(exe.string() + " was replaced (an update): exiting once nothing runs in this one");
      }
      if (replaced && manager.running() == 0 && g_in_flight == 0 && now_s() - g_last_activity >= 3 && may_retire(manager)) {
        log("nothing runs in it: exiting, so that the next client starts the new paperboatd");
        stop_daemon();
        break;
      }
      bool clients = false;
      {
        std::lock_guard lock(g_clients_mutex);
        clients = !g_clients.empty();
      }
      // an open pbr connection is a client too (docs/pbr/api.md 1)
      // may_retire first: from here every acquire is refused, so no session starts in a machine being stopped (PM
      // review of #663)
      if (!clients && g_pbr.clients == 0 && manager.empty() && idle_exit > 0 && now_s() - g_last_activity >= idle_exit &&
          may_retire(manager)) {
        log("idle for " + std::to_string(idle_exit) + " s: exiting");
        // a podman machine paperboatd started (and nobody restarted since) goes with it: it holds about 1.8 GB (paperboat#1)
        if (const std::string done = manager.stop_started_machine(); !done.empty()) log(done);
        stop_daemon();
      }
    }
  });

  int next_client = 0;
  while (!g_stop) {
    // the listening socket, or the wake of a stop; non-blocking, so a connection gone before accept() holds up nothing
    pollfd ready[2] = {{listen_fd, POLLIN, 0}, {wake[0], POLLIN, 0}};
    if (::poll(ready, 2, -1) <= 0 || ready[1].revents) continue;
    const int fd = posix::accept_cloexec(listen_fd);
    if (fd < 0) continue;
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) & ~O_NONBLOCK);  // macOS: accept() hands on the listener's O_NONBLOCK
    const timeval send_timeout{kSendTimeoutS, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof send_timeout);
    auto c = std::make_shared<Client>();
    c->id = ++next_client;
    c->fd = fd;
    c->pid = peer_pid(fd);
    {
      std::lock_guard lock(g_clients_mutex);
      g_clients.push_back(c);
    }
    std::thread(serve_client, std::ref(manager), c, daemon_id).detach();
  }
  ticker.join();

  log("stopping every runtime");
  if (g_asked_to_stop)  // what holds an entry here waits for a daemon, rather than starting the one just stopped
    for (const int to : holds.holders()) {
      std::lock_guard lock(g_clients_mutex);
      for (const auto& c : g_clients)
        if (c->id == to) c->send({{"event", "daemon.stopping"}});
    }
  stop_pbr();
  manager.stop_all();
  {
    std::lock_guard lock(g_clients_mutex);
    for (const auto& c : g_clients) ::shutdown(c->fd, SHUT_RDWR);
  }
  posix::unlink_own(socket.c_str(), own_socket);
  ::close(cleaner_fd);  // nothing left for it to remove; it exits
  ::waitpid(cleaner, nullptr, 0);
  ::close(listen_fd);
  std::_Exit(0);  // client threads are detached and may still hold the manager
}
