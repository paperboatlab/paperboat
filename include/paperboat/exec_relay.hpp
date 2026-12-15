#pragma once

// The exec transport (paperboat#1). A runtime in a VM's container (podman machine, Colima or Docker Desktop on a Mac)
// listens in the container's own ipc tmpfs, which no socket on the host reaches. paperboatd listens at the lease's
// <ipc>/runtime.sock in its place, once the runtime's socket is there, and gives each client that connects one
// `<engine> exec -i <container> perl -e <relay> <socket>`, the client's connection as its stdin and stdout: the relay,
// a few lines of core Perl that every pinned image has, copies bytes both ways. No network, port or token: who can
// `exec` is who can use the engine's socket, the user.

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace paperboat {

namespace fs = std::filesystem;

class ExecRelay {
 public:
  // exec: what runs a command in the container with its stdin (`podman exec -i <name>`); socket: where clients connect
  // on the host; inner: the runtime's socket in the container; log: a line for paperboatd's log.
  ExecRelay(std::vector<std::string> exec, fs::path socket, std::string inner, std::function<void(const std::string&)> log = nullptr);
  // Stops listening, removes the socket and ends every connection's exec.
  ~ExecRelay();
  ExecRelay(const ExecRelay&) = delete;
  ExecRelay& operator=(const ExecRelay&) = delete;

  // The relay's Perl, given as `perl -e`: connects to $ARGV[0] and copies stdin to it and it to stdout.
  static const char* script();
  // The bytes of the host socket's send and receive buffers: a Mac's AF_UNIX default (8 KB) made a 50 MB result take
  // 4 s on Colima and 17 to 21 s on podman machine, through the relay's hop.
  static constexpr int kBuffer = 1 << 20;

  bool listening() const { return listening_; }
  std::size_t connections() const;  // execs running now

 private:
  void run();
  void reap(bool all);

  std::vector<std::string> exec_;
  fs::path socket_;
  std::string inner_;
  std::function<void(const std::string&)> log_;
  std::stop_source stop_;
  int wake_[2] = {-1, -1};
  std::atomic<bool> listening_{false};
  mutable std::mutex mutex_;
  std::set<int> children_;  // the connections' exec processes
  std::thread thread_;
};

}  // namespace paperboat
