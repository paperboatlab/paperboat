#include "paperboat/control.hpp"
#include "posix.hpp"
#include "text_util.hpp"

#include "paperboat/backend.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <thread>

#ifndef _WIN32
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace paperboat {

namespace {

using json = nlohmann::json;

#ifndef _WIN32
int connect_to(const std::filesystem::path& socket) {
  const int fd = posix::unix_socket();
  if (fd < 0) return -1;
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  const std::string p = socket.string();
  if (p.size() >= sizeof sa.sun_path) {
    ::close(fd);
    return -1;
  }
  std::memcpy(sa.sun_path, p.c_str(), p.size() + 1);
  if (::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) != 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}
#endif

}  // namespace

bool write_json_line(int fd, const json& j) {
#ifdef _WIN32
  (void)fd;
  (void)j;
  return false;
#else
  const std::string line = j.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
  const char* p = line.data();
  std::size_t left = line.size();
  while (left > 0) {
    const ssize_t w = ::send(fd, p, left, MSG_NOSIGNAL);
    if (w <= 0) return false;
    p += w;
    left -= static_cast<std::size_t>(w);
  }
  return true;
#endif
}

DaemonLock daemon_lock(const std::filesystem::path& socket) {
  DaemonLock lock;
#ifdef _WIN32
  (void)socket;
#else
  const std::string file = socket.string() + ".lock";
  const int fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return lock;
  lock.held = ::flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
  ::close(fd);
  if (!lock.held) return lock;
  // Found by the file it has open, so one of an older version too. One that only tries the lock has it open for a moment:
  // the holder is the one that still has it at a second look.
  const auto first = ProcessRunner::with_open(file, "paperboatd");
  if (first.empty()) return lock;
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  for (const int pid : ProcessRunner::with_open(file, "paperboatd"))
    if (std::ranges::find(first, pid) != first.end()) lock.pid = pid;
#endif
  return lock;
}

ControlClient::ControlClient(const std::filesystem::path& socket, bool autostart) : socket_(socket), autostart_(autostart) { open(); }

void ControlClient::open() {
#ifdef _WIN32
  throw ControlError("paperboatd is not ported to Windows yet");
#else
  const std::filesystem::path& socket = socket_;
  const bool autostart = autostart_;
  fd_ = connect_to(socket);
  if (fd_ >= 0 || !autostart) {
    if (fd_ < 0) throw ControlError("paperboatd is not running (" + socket.string() + ")");
    return;
  }
  std::string daemon = (paths::exe_dir() / "paperboatd").string();
  if (!std::filesystem::exists(daemon)) daemon = which("paperboatd");
  if (daemon.empty()) throw ControlError("paperboatd not found beside " + paths::exe_dir().string() + " or on PATH");
  std::filesystem::create_directories(socket.parent_path());
  const int pid = ProcessRunner::run_detached({daemon, "--socket", socket.string()}, {}, {}, socket.parent_path() / "paperboatd.log");
  if (pid <= 0) throw ControlError("could not start " + daemon);
  // up to 20 s for a slow start of the process: it listens before it probes podman and docker (QA of 0.7.0, P5). By the
  // clock: counted in rounds, sleeps that last longer than asked made the wait as much longer
  for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20); fd_ < 0 && std::chrono::steady_clock::now() < until;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    fd_ = connect_to(socket);
  }
  if (fd_ < 0)
    if (const int runs = daemon_lock(socket).pid)
      throw ControlError("paperboatd runs (pid " + std::to_string(runs) + "), but no command can reach it: run `paperboat daemon stop`, then try again",
                         "paperboat.msg.daemon-unreachable");
  if (fd_ < 0) throw ControlError("paperboatd did not start; see " + (socket.parent_path() / "paperboatd.log").string());
#endif
}

ControlClient::~ControlClient() {
#ifndef _WIN32
  if (fd_ >= 0) ::close(fd_);
#endif
}

bool ControlClient::read_line(std::string& line) {
#ifdef _WIN32
  (void)line;
  return false;
#else
  while (!text::take_line(buf_, line)) {
    if (deadline_) {
      const auto left = std::chrono::ceil<std::chrono::milliseconds>(*deadline_ - std::chrono::steady_clock::now()).count();
      pollfd ready{fd_, POLLIN, 0};
      const int n = left > 0 ? ::poll(&ready, 1, static_cast<int>(left)) : 0;
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) return false;
    }
    char chunk[16384];
    const ssize_t r = ::read(fd_, chunk, sizeof chunk);
    if (r <= 0) return false;
    buf_.append(chunk, static_cast<std::size_t>(r));
  }
  return true;
#endif
}

void ControlClient::timeout(int ms) {
  timeout_ms_ = ms;
#ifdef _WIN32
  (void)ms;
#else
  const timeval tv{ms / 1000, (ms % 1000) * 1000};
  ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  ::setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
}

json ControlClient::call(const std::string& op, const json& args) {
  const auto until = std::chrono::steady_clock::now() + retry_stopping;
  for (;;) {
    try {
      json r = call_once(op, args);
      if (op == "subscribe") subscribed_ = true;
      return r;
    } catch (const ControlError& e) {
      // paperboatd stopping (idle, or replaced by an update) refuses every acquire: the next one takes it
      if (op != "acquire" || e.msg != "paperboat.msg.daemon-stopping" || std::chrono::steady_clock::now() >= until) throw;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
#ifndef _WIN32
    ::close(fd_);
#endif
    fd_ = -1;
    buf_.clear();
    try {
      open();  // the stopping one while it still listens (refused again), then a new one
    } catch (const ControlError&) {
      if (std::chrono::steady_clock::now() >= until) throw;
      continue;
    }
    if (timeout_ms_ > 0) timeout(timeout_ms_);
    if (subscribed_) call_once("subscribe", json::object());
  }
}

json ControlClient::call_once(const std::string& op, const json& args) {
  const long long id = next_id_++;
  if (!write_json_line(fd_, {{"id", id}, {"op", op}, {"args", args}})) throw ControlError("paperboatd went away");
  for (std::string line; read_line(line);) {
    json msg;
    try {
      msg = json::parse(line);
    } catch (const json::exception&) {
      throw ControlError("paperboatd sent a malformed line");
    }
    if (msg.contains("event")) {
      if (on_event) on_event(msg);
      continue;
    }
    if (msg.value("id", -1LL) != id) continue;
    if (!msg.value("ok", false)) throw ControlError(msg.value("error", std::string("request failed")), msg.value("msg", std::string()));
    return msg.value("result", json::object());
  }
  throw ControlError("paperboatd went away");
}

void ControlClient::listen() {
  for (std::string line; read_line(line);) {
    try {
      const json msg = json::parse(line);
      if (msg.contains("event") && on_event && !on_event(msg)) return;
    } catch (const json::exception&) {
      return;
    }
  }
}

}  // namespace paperboat
