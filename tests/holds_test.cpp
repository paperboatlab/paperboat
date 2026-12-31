// What runs (docs/control.md, "What runs"): a paperboatd of each case's own, with servers that hold their entries
// (holder.cpp) and are killed, closed and left without it. simplicial#1157: what an app started ends with it.
#include <catch2/catch_test_macros.hpp>

#include "paperboat/control.hpp"
#include "paperboat/process.hpp"
#include "paperboat/session/session.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using nlohmann::json;
using namespace std::chrono_literals;
using paperboat::ProcessRunner;

namespace {

bool eventually(const std::function<bool()>& f, std::chrono::milliseconds limit = 30s) {
  for (const auto until = std::chrono::steady_clock::now() + limit; std::chrono::steady_clock::now() < until; std::this_thread::sleep_for(100ms))
    if (f()) return true;
  return f();
}

// A paperboatd with its socket, home and runtime folder in a folder of this case's own, in /tmp, where a socket's path
// is short enough. A session ends 1 s (or `grace`) after its last window, 3 s after its start when none came.
struct Daemon {
  fs::path root, socket;
  std::string grace;
  pid_t pid = -1;

  explicit Daemon(int window_grace = 1) : grace(std::to_string(window_grace)) {
    char made[] = "/tmp/pb-holds-XXXXXX";
    REQUIRE(::mkdtemp(made) != nullptr);
    root = fs::canonical(made);
    socket = root / "run" / "control.sock";
    fs::create_directories(root / "run");
    ::unsetenv("PAPERBOAT_SESSION");  // the holders started below take none from who runs the tests
    ::unsetenv("PAPERBOAT_OWNED");
    ::unsetenv("PAPERBOAT_SESSION_WINDOW");
    start();
  }
  ~Daemon() {
    stop();
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  std::vector<std::pair<std::string, std::string>> env() const {
    return {{"PAPERBOAT_HOME", (root / "home").string()}, {"PAPERBOAT_RUNTIME_DIR", (root / "run").string()}, {"XDG_RUNTIME_DIR", (root / "run").string()}, {"PAPERBOAT_BACKENDS", "native"}};
  }
  void start() {
    pid = ProcessRunner::run_detached({std::string(PAPERBOAT_BIN_DIR) + "/paperboatd", "--socket", socket.string(), "--state", (root / "state").string(),
                                       "--idle-exit", "0", "--window-grace", grace, "--first-window", "3", "--orphans-after", "1"},
                                      {}, env(), root / "daemon.log");
    REQUIRE(pid > 0);
    REQUIRE(eventually([&] { return paperboat::session::list(socket, "session.list").has_value(); }));
  }
  void stop(int signal = SIGTERM) {
    if (pid <= 0) return;
    ::kill(pid, signal);
    for (int i = 0; i < 200 && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) std::this_thread::sleep_for(100ms);
    pid = -1;
  }
  json list(const char* op = "session.list") const { return paperboat::session::list(socket, op).value_or(json(nullptr)); }
  std::string log() const {
    std::ifstream in(root / "daemon.log");
    return std::string(std::istreambuf_iterator<char>(in), {});
  }
};

// One holder.cpp: told on its stdin, read from its stdout.
struct Holding {
  pid_t pid = -1;
  int in = -1, out = -1;
  std::string buffer, tag;
  std::vector<std::string> events;
  std::vector<int> children;

  // `within`: the tag of the session that started it, as a server's station has
  explicit Holding(const Daemon& d, bool for_window = false, bool starts = false, const std::string& within = {}) {
    int to[2], from[2];
    REQUIRE(::pipe(to) == 0);
    REQUIRE(::pipe(from) == 0);
    pid = ::fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
      ::dup2(to[0], 0);
      ::dup2(from[1], 1);
      for (int fd = 3; fd < 256; ++fd) ::close(fd);
      for (const auto& [name, value] : d.env()) ::setenv(name.c_str(), value.c_str(), 1);
      if (!within.empty()) ::setenv("PAPERBOAT_SESSION", within.c_str(), 1);
      if (for_window) {  // as `app open` starts a server: its tag, and that a window is for it
        ::setenv("PAPERBOAT_SESSION", ("opened-" + std::to_string(::getpid())).c_str(), 1);
        ::setenv("PAPERBOAT_SESSION_WINDOW", "1", 1);
      }
      ::execl(PAPERBOAT_TEST_HOLDER, PAPERBOAT_TEST_HOLDER, d.socket.c_str(), starts ? "starts" : static_cast<char*>(nullptr),
              static_cast<char*>(nullptr));
      ::_exit(127);
    }
    ::close(to[0]);
    ::close(from[1]);
    in = to[1];
    out = from[0];
    const auto first = line();
    REQUIRE(first.has_value());
    REQUIRE(first->starts_with("tag "));
    tag = first->substr(4);
  }
  ~Holding() {
    kill9();
    ::close(in);
    ::close(out);
    for (const int child : children) ::kill(child, SIGKILL);
  }

  std::optional<std::string> line(std::chrono::milliseconds wait = 10s) {
    const auto until = std::chrono::steady_clock::now() + wait;
    for (;;) {
      if (const auto end = buffer.find('\n'); end != std::string::npos) {
        std::string got = buffer.substr(0, end);
        buffer.erase(0, end + 1);
        return got;
      }
      pollfd ready{out, POLLIN, 0};
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
      if (left <= 0 || ::poll(&ready, 1, static_cast<int>(left)) <= 0) return std::nullopt;
      char chunk[4096];
      const auto n = ::read(out, chunk, sizeof chunk);
      if (n <= 0) return std::nullopt;
      buffer.append(chunk, static_cast<std::size_t>(n));
    }
  }
  // Restarted in place: the same process, holding nothing until it says so again.
  void restart() {
    REQUIRE(::write(in, "restart\n", 8) == 8);
    const auto got = line();
    REQUIRE(got.has_value());
    CHECK(*got == "tag " + tag);
  }
  // One command, until paperboatd has it.
  void say(const std::string& command) {
    const std::string sent = command + "\n";
    REQUIRE(::write(in, sent.data(), sent.size()) == static_cast<ssize_t>(sent.size()));
    for (;;) {
      const auto got = line();
      REQUIRE(got.has_value());
      if (got->starts_with("event ")) events.push_back(got->substr(6));
      else if (got->starts_with("child ")) children.push_back(std::stoi(got->substr(6)));
      else {
        CHECK(*got == "ok");
        return;
      }
    }
  }
  bool heard(const std::string& event) {
    for (std::optional<std::string> got; (got = line(100ms));)
      if (got->starts_with("event ")) events.push_back(got->substr(6));
    return std::ranges::find(events, event) != events.end();
  }
  int child() {
    say("child");
    REQUIRE(!children.empty());
    return children.back();
  }
  bool runs() { return pid > 0 && ::waitpid(pid, nullptr, WNOHANG) == 0; }
  void kill9() {
    if (pid <= 0) return;
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
    pid = -1;
  }
};

bool gone(int pid) { return !ProcessRunner::runs(pid); }

// The command line, on this case's paperboatd: what it prints.
std::string paperboat(const Daemon& d, std::vector<std::string> argv) {
  argv.insert(argv.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
  argv.insert(argv.end(), {"--socket", d.socket.string()});
  const auto r = ProcessRunner::run_sync(argv, {}, d.env(), 60s);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  return r.stdout_text;
}

}  // namespace

TEST_CASE("a server holds its session while it lives, and killed with -9 what it started ends, in a session of its own too (#1157)") {
  Daemon d;
  Holding server(d);
  server.say("session 30001");
  const int child = server.child();
  const json list = d.list();
  REQUIRE(list.size() == 1);
  CHECK(list[0]["id"] == "app-30001");
  CHECK(list[0]["pid"] == server.pid);
  CHECK(list[0]["tag"] == server.tag);
  CHECK(list[0]["windows"] == 0);
  CHECK_FALSE(gone(child));
  server.kill9();
  CHECK(eventually([&] { return d.list().empty() && gone(child); }));
  INFO(d.log());
}

TEST_CASE("a session opened for a window ends when its last one has closed, not on a reload (#1157)") {
  Daemon d;
  Holding server(d, true);
  server.say("session 30002");
  const int child = server.child();
  server.say("windows 2");
  server.say("windows 1");
  std::this_thread::sleep_for(2500ms);
  CHECK(server.runs());
  server.say("windows 0");  // a reload: back within the grace
  server.say("windows 1");
  std::this_thread::sleep_for(2500ms);
  CHECK(server.runs());
  CHECK_FALSE(gone(child));
  server.say("windows 0");
  CHECK(eventually([&] { return !server.runs(); }));
  CHECK(eventually([&] { return d.list().empty() && gone(child); }));
}

TEST_CASE("a session whose window never came ends, and a server a person started stays and is told it is idle") {
  Daemon d;
  Holding opened(d, true), by_hand(d);
  opened.say("session 30003");
  by_hand.say("session 30004");
  by_hand.say("windows 1");
  by_hand.say("windows 0");
  CHECK(eventually([&] { return by_hand.heard("session.idle"); }));
  CHECK(eventually([&] { return !opened.runs(); }));
  std::this_thread::sleep_for(1500ms);
  CHECK(by_hand.runs());
  CHECK(d.list().size() == 1);
}

TEST_CASE("a server that restarts in place is still the one opened for a window, or started by hand") {
  Daemon d;
  Holding opened(d, true), by_hand(d);
  opened.say("session 30013");
  by_hand.say("session 30014");
  opened.restart();
  by_hand.restart();
  opened.say("session 30013");
  by_hand.say("session 30014");
  for (const json& s : d.list()) CHECK(s["for_window"] == (s["id"] == "app-30013"));
  by_hand.say("station 30015 running");
  CHECK(d.list("station.list")[0]["own"] == true);
}

TEST_CASE("a window that is coming starts the time again, and one that is too late is told so") {
  Daemon d(5);  // far more than between two asks, on a loaded computer too
  Holding server(d, true);
  server.say("session 30005");
  server.say("windows 1");
  server.say("windows 0");
  paperboat::ControlClient c(d.socket, false);
  for (int i = 0; i < 8; ++i) {  // 8 s in all: without the asks it would have ended
    std::this_thread::sleep_for(1000ms);
    CHECK(c.call("session.expect", {{"id", "app-30005"}})["ending"] == false);
  }
  CHECK(server.runs());
  CHECK(c.call("session.expect", {{"id", "app-1"}})["ending"] == false);
}

TEST_CASE("a window that went elsewhere is kept counted while its client says so") {
  Daemon d;
  Holding server(d, true);
  server.say("session 30006");
  server.say("windows 1");
  {
    paperboat::ControlClient launcher(d.socket, false);
    launcher.call("session.keep", {{"id", "app-30006"}, {"seconds", 600}});
    server.say("windows 0");
    std::this_thread::sleep_for(2500ms);
    CHECK(server.runs());
    CHECK(d.list()[0]["windows"] == 1);
  }  // the Launcher goes, and what it kept with it
  CHECK(eventually([&] { return !server.runs(); }));
}

TEST_CASE("session list shows a held server that has no record, and session stop ends it with what it started") {
  Daemon d;
  Holding server(d);
  server.say("session 30009");
  const int child = server.child();
  const json listed = json::parse(paperboat(d, {"session", "list", "--json"}));
  REQUIRE(listed.size() == 1);
  CHECK(listed[0]["id"] == "app-30009");
  CHECK(listed[0]["pid"] == server.pid);
  paperboat(d, {"session", "stop", "app-30009"});
  CHECK(eventually([&] { return !server.runs(); }));
  CHECK(eventually([&] { return d.list().empty() && gone(child); }));
}

TEST_CASE("a station is in the list while its holder lives, and goes when dropped") {
  Daemon d;
  Holding station(d);
  station.say("station 30011 running");
  json list = d.list("station.list");
  REQUIRE(list.size() == 1);
  CHECK(list[0]["port"] == 30011);
  CHECK(list[0]["pid"] == station.pid);
  station.say("drop 30011");
  CHECK(d.list("station.list").empty());
  station.say("station 30012 running");
  station.kill9();
  CHECK(eventually([&] { return d.list("station.list").empty(); }));
}

TEST_CASE("session stations says which session each station is in, and session stop ends one station alone (#1157)") {
  Daemon d;
  Holding server(d, true);
  server.say("session 30020");
  server.say("windows 1");
  Holding within(d, false, false, server.tag), hand(d);
  within.say("station 30021 running");
  hand.say("station 30022 running");
  const int child = hand.child();
  const json listed = json::parse(paperboat(d, {"session", "stations", "--json"}));
  REQUIRE(listed.size() == 2);
  CHECK(listed[0]["id"] == "station-30021");
  CHECK(listed[0]["name"] == "tiny");
  CHECK(listed[0]["folder"] == "/tmp");
  CHECK(listed[0]["session"] == "app-30020");
  CHECK(listed[0]["pid"] == within.pid);
  CHECK(listed[1]["id"] == "station-30022");
  CHECK(listed[1]["session"] == "");  // started by hand
  const std::string table = paperboat(d, {"session", "list"});
  CHECK(table.find("station-30021") != std::string::npos);
  CHECK(table.find("station-30022") != std::string::npos);
  paperboat(d, {"session", "stop", "station-30021"});
  CHECK(eventually([&] { return !within.runs(); }));
  CHECK(server.runs());  // its session goes on
  paperboat(d, {"session", "stop", "station-30022"});
  CHECK(eventually([&] { return !hand.runs() && gone(child); }));  // what it started goes with it
  CHECK(server.runs());
  CHECK(eventually([&] { return d.list("station.list").empty(); }));
}

TEST_CASE("a start on a port where a station runs is listed beside it, and takes nothing of it") {
  Daemon d;
  Holding station(d), start(d);
  station.say("station 30013 running");
  const auto states = [&] {
    std::map<int, std::string> out;
    for (const json& one : d.list("station.list")) out[one["pid"].get<int>()] = one["state"].get<std::string>();
    return out;
  };
  const std::map<int, std::string> alone = {{station.pid, "running"}};
  start.say("station 30013 starting");
  CHECK(states() == std::map<int, std::string>{{station.pid, "running"}, {start.pid, "starting"}});
  start.say("station 30013 failed");
  CHECK(states() == std::map<int, std::string>{{station.pid, "running"}, {start.pid, "failed"}});
  start.say("drop 30013");
  CHECK(states() == alone);
  // a start that takes the port over, once the station has gone: one entry
  start.say("station 30013 starting");
  station.kill9();
  CHECK(eventually([&] { return states() == std::map<int, std::string>{{start.pid, "starting"}}; }));
  start.say("station 30013 running");
  CHECK(states() == std::map<int, std::string>{{start.pid, "running"}});
  start.say("drop 30013");
  CHECK(states().empty());
}

TEST_CASE("a holder starts paperboatd only while it holds something") {
  Daemon d;
  Holding holder(d, false, true);
  holder.say("station 30014 running");
  holder.say("drop 30014");
  d.stop();  // asked to stop, it tells those who hold an entry: this one has none
  std::this_thread::sleep_for(1500ms);
  CHECK_FALSE(holder.heard("start"));
  const std::string again = "station 30014 running\n";
  REQUIRE(::write(holder.in, again.data(), again.size()) == static_cast<ssize_t>(again.size()));
  CHECK(eventually([&] { return holder.heard("start"); }));
}

TEST_CASE("after paperboatd is killed a server says again what it holds, to the next one") {
  Daemon d;
  Holding server(d, true);
  server.say("session 30007");
  server.say("windows 1");
  d.stop(SIGKILL);
  d.start();
  CHECK(eventually([&] { return d.list().size() == 1; }));
  CHECK(d.list()[0]["windows"] == 1);
  CHECK(d.list()[0]["pid"] == server.pid);
  std::this_thread::sleep_for(2500ms);  // past the sweep: held, so not swept
  CHECK(server.runs());
}

TEST_CASE("what a server started before it died while paperboatd was gone ends at its next start, and a person's never") {
  Daemon d;
  Holding server(d);
  server.say("session 30008");
  const int child = server.child();
  // what a person started in a terminal: a session's tag perhaps, never the mark
  const int typed = ProcessRunner::run_detached({"sleep", "600"}, {}, {{"PAPERBOAT_SESSION", "typed-in-a-terminal"}});
  REQUIRE(typed > 0);
  d.stop(SIGKILL);
  server.kill9();
  std::this_thread::sleep_for(1500ms);
  CHECK_FALSE(gone(child));
  d.start();
  CHECK(eventually([&] { return gone(child); }));
  CHECK_FALSE(gone(typed));
  ::kill(typed, SIGKILL);
  ::waitpid(typed, nullptr, 0);
}

TEST_CASE("a hundred reads of the list are quick, and a client that reads nothing holds paperboatd up for no one") {
  Daemon d;
  std::vector<std::unique_ptr<Holding>> servers;
  for (int i = 0; i < 8; ++i) {
    servers.push_back(std::make_unique<Holding>(d));
    servers.back()->say("session " + std::to_string(30100 + i));
  }
  const auto read_hundred = [&] {
    const auto from = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) REQUIRE(d.list().size() == 8);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
  };
  const double quiet = read_hundred();

  // one that asks and never reads: its answers fill the socket, and paperboatd's thread for it waits in a write
  const int deaf = ::socket(AF_UNIX, SOCK_STREAM, 0);
  REQUIRE(deaf >= 0);
  sockaddr_un at{};
  at.sun_family = AF_UNIX;
  REQUIRE(d.socket.string().size() < sizeof at.sun_path);
  std::snprintf(at.sun_path, sizeof at.sun_path, "%s", d.socket.c_str());
  REQUIRE(::connect(deaf, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0);
  const std::string asks = "{\"id\":1,\"op\":\"subscribe\",\"args\":{}}\n";
  REQUIRE(::send(deaf, asks.data(), asks.size(), 0) > 0);
  const std::string ask = "{\"id\":2,\"op\":\"session.list\",\"args\":{}}\n";
  for (int i = 0; i < 2000; ++i)
    if (::send(deaf, ask.data(), ask.size(), MSG_DONTWAIT) < 0) break;
  const double beside_deaf = read_hundred();
  // a change to the list is told to every subscriber, the deaf one too: the server that made it is answered still
  servers[0]->say("session 30100");
  CHECK(d.list().size() == 8);
  ::close(deaf);

  std::cout << "a hundred reads of 8 sessions: " << quiet << " ms; beside a client that reads nothing: " << beside_deaf << " ms\n";
  CHECK(quiet < 2000);
  CHECK(beside_deaf < 2000);
}
