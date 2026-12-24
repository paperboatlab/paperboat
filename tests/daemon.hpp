#pragma once

// A paperboatd of a test's own (socket, state, runtimes), against real podman.

#include "paperboat/backend.hpp"
#include "paperboat/control.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <catch2/catch_test_macros.hpp>

#include <csignal>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>

#include <sys/wait.h>
#include <unistd.h>

namespace test {

using namespace paperboat;
using namespace std::chrono_literals;

// On macOS a sandbox has no podman (pb#418): podman there is a client of a VM whose store is never the sandbox's, so
// a podman case is skipped, and says why, without asking podman. A podman machine per sandbox is the follow-up.
#ifdef __APPLE__
inline constexpr const char* kNoPodman = "skipped on macOS: a sandbox has no podman there (pb#418)";
#else
inline constexpr const char* kNoPodman = "podman is not available";
#endif

inline bool podman_ok() {
#ifdef __APPLE__
  return false;
#else
  static const bool ok = !which("podman").empty() && ProcessRunner::run_sync({"podman", "info"}, {}, {}, 20s).ok();
  return ok;
#endif
}

#define NEED_PODMAN() \
  if (!podman_ok()) SKIP(kNoPodman)

// A daemon of our own: its socket, state and runtimes (the shipped ones plus a test folder).
struct Daemon {
  fs::path root = fs::temp_directory_path() / ("pb-ct-" + std::to_string(::getpid()) + "-" + std::to_string(std::rand()));
  fs::path socket = root / "run" / "control.sock";
  fs::path extra = root / "runtimes";
  fs::path state = root / "state";
  pid_t pid = -1;
  std::vector<std::pair<std::string, std::string>> env;  // the daemon's, over the test's

  Daemon() { fs::create_directories(extra); }
  ~Daemon() {
    stop();
    for (const auto& name : names("paperboat.test=" + root.filename().string()))
      ProcessRunner::run_sync({"podman", "rm", "-f", "-t", "0", name}, {}, {}, 30s);
    std::error_code ec;
    fs::remove_all(root, ec);
  }

  static std::vector<std::string> names(const std::string& label) {
    const auto r = ProcessRunner::run_sync({"podman", "ps", "-a", "--filter", "label=" + label, "--format", "{{.Names}}"}, {}, {}, 20s);
    std::vector<std::string> out;
    std::istringstream in(r.stdout_text);
    for (std::string line; std::getline(in, line);)
      if (!line.empty()) out.push_back(line);
    return out;
  }

  void start() {
    fs::create_directories(socket.parent_path());
    const std::vector<std::string> argv = {std::string(PAPERBOAT_BIN_DIR) + "/paperboatd", "--socket", socket.string(), "--state",
                                           state.string(), "--runtimes", PAPERBOAT_RUNTIMES_DIR, "--runtimes",
                                           extra.string(), "--idle-exit", "0"};
    pid = ProcessRunner::run_detached(argv, {}, env, root / "daemon.log");
    REQUIRE(pid > 0);
    for (int i = 0; i < 100 && !fs::exists(socket); ++i) std::this_thread::sleep_for(100ms);
    REQUIRE(fs::exists(socket));
  }

  // The CLI's environment beside this daemon: a home of its own, and an index list of its own, empty. The shipped one is
  // paperboatlab's on GitHub, never read by a test.
  std::vector<std::pair<std::string, std::string>> cli_env() const {
    fs::create_directories(root / "data");
    std::ofstream(root / "data" / "indexes.toml") << "";
    return {{"PAPERBOAT_HOME", (root / "home").string()}, {"PAPERBOAT_DATA_DIR", (root / "data").string()}};
  }

  void kill9() {
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
    pid = -1;
  }

  void stop() {
    if (pid <= 0) return;
    ::kill(pid, SIGTERM);
    for (int i = 0; i < 150 && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) std::this_thread::sleep_for(100ms);
    pid = -1;
  }

  std::unique_ptr<ControlClient> client() { return std::make_unique<ControlClient>(socket, false); }

  std::string log() {
    std::ifstream in(root / "daemon.log");
    return std::string(std::istreambuf_iterator<char>(in), {});
  }
};

inline std::vector<std::string> containers(const std::string& label) { return Daemon::names(label); }

inline bool eventually(const std::function<bool()>& f, std::chrono::milliseconds limit = 15s) {
  for (auto t0 = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - t0 < limit;) {
    if (f()) return true;
    std::this_thread::sleep_for(200ms);
  }
  return f();
}

}  // namespace test
