#include "paperboat/session/session.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0  // macOS: SO_NOSIGPIPE instead
#endif
#endif

namespace paperboat::session {

namespace {

using json = nlohmann::json;
using std::chrono::milliseconds;
using std::chrono::steady_clock;

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

// This process's number, as the variables below name it: a server that restarts itself in place (exec) keeps it, and
// what it starts has another.
std::string self() {
#ifndef _WIN32
  return std::to_string(::getpid());
#else
  return "";
#endif
}

#ifndef _WIN32
int dial(const std::filesystem::path& socket) {
  const std::string path = socket.string();
  sockaddr_un at{};
  at.sun_family = AF_UNIX;
  if (path.size() >= sizeof at.sun_path) return -1;
  std::memcpy(at.sun_path, path.c_str(), path.size() + 1);
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  ::fcntl(fd, F_SETFD, FD_CLOEXEC);  // a child never keeps the entry held
#ifdef SO_NOSIGPIPE
  const int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
  const timeval send{5, 0};  // a paperboatd that reads nothing never holds a caller up for good
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &send, sizeof send);
  if (::connect(fd, reinterpret_cast<const sockaddr*>(&at), sizeof at) != 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

bool send_line(int fd, const json& message) {
  const std::string line = message.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
  for (std::size_t at = 0; at < line.size();) {
    const auto n = ::send(fd, line.data() + at, line.size() - at, MSG_NOSIGNAL);
    if (n <= 0) return false;
    at += static_cast<std::size_t>(n);
  }
  return true;
}

// The next line of `fd` into `line`, waiting at most `wait`: 1 one read, 0 none yet, -1 the other end has gone.
int read_line(int fd, std::string& buffer, std::string& line, milliseconds wait) {
  for (;;) {
    if (const auto end = buffer.find('\n'); end != std::string::npos) {
      line = buffer.substr(0, end);
      buffer.erase(0, end + 1);
      return 1;
    }
    pollfd ready{fd, POLLIN, 0};
    if (::poll(&ready, 1, static_cast<int>(wait.count())) <= 0) return 0;
    char chunk[8192];
    const auto n = ::read(fd, chunk, sizeof chunk);
    if (n <= 0) return -1;
    buffer.append(chunk, static_cast<std::size_t>(n));
  }
}
#endif

}  // namespace

struct Holder::State {
  Daemon daemon;
  std::string tag;
  bool own = false;

  std::mutex mutex;  // all below, and the writes
  std::condition_variable answered;
  json session;                    // what is held, said again to a paperboatd that is dialled again
  std::map<int, json> stations;    // by port
  int windows = 0;
  bool seen = false;               // it has had a window
  std::function<void(const json&)> hear;
  int fd = -1;
  long long sent = 0, got = 0;  // the last request's id, and the last answered one's
  std::atomic<bool> ending = false;
  std::thread thread;

  // With mutex held: a request on the connection, if there is one.
  void say(const char* op, const json& args) {
#ifndef _WIN32
    if (fd < 0) return;
    if (!send_line(fd, {{"id", ++sent}, {"op", op}, {"args", args}})) ::shutdown(fd, SHUT_RDWR);
#else
    (void)op;
    (void)args;
#endif
  }
  bool holds() {
    const std::lock_guard lock(mutex);
    return !session.is_null() || !stations.empty();
  }
  json session_now() const {
    json out = session;
    out["windows"] = windows;
    out["seen"] = seen;
    return out;
  }

#ifndef _WIN32
  void run() {
    bool wait_for_one = false;  // paperboatd was stopped by somebody: it is not started again from here
    milliseconds pause(100);
    steady_clock::time_point started{};
    while (!ending) {
      const int at = dial(daemon.socket);
      if (at < 0) {
        // none is started for nothing: who dropped all it held isn't told that paperboatd was stopped
        if (!wait_for_one && daemon.start && holds() && steady_clock::now() - started > std::chrono::seconds(5)) {
          started = steady_clock::now();
          daemon.start();
        }
        for (auto left = pause; left.count() > 0 && !ending; left -= milliseconds(50)) std::this_thread::sleep_for(milliseconds(50));
        pause = std::min(pause * 2, milliseconds(1000));
        continue;
      }
      wait_for_one = false;
      pause = milliseconds(100);
      {
        const std::lock_guard lock(mutex);
        fd = at;
        if (!session.is_null()) say("session.hold", session_now());
        for (const auto& [port, station] : stations) say("station.hold", station);
      }
      std::string buffer, line;
      while (!ending) {
        const int read = read_line(at, buffer, line, milliseconds(100));
        if (read < 0) break;
        if (read == 0) continue;
        const json message = json::parse(line, nullptr, false);
        if (!message.is_object()) continue;
        if (message.contains("event")) {
          if (message["event"] == "daemon.stopping") wait_for_one = true;
          std::function<void(const json&)> to;
          {
            const std::lock_guard lock(mutex);
            to = hear;
          }
          if (to) to(message);
          continue;
        }
        if (const auto id = message.find("id"); id != message.end() && id->is_number_integer()) {
          const std::lock_guard lock(mutex);
          got = std::max(got, id->get<long long>());
          answered.notify_all();
        }
      }
      {
        const std::lock_guard lock(mutex);
        fd = -1;
      }
      ::close(at);
    }
  }
#endif
};

Holder::Holder(Daemon daemon) : state_(std::make_unique<State>()) {
  state_->daemon = std::move(daemon);
  state_->tag = env("PAPERBOAT_SESSION");
  state_->own = !state_->tag.empty() && env("PAPERBOAT_SESSION_OWN") == self();
  if (state_->tag.empty()) {
    std::random_device random;
    std::ostringstream tag;
    tag << "hand-" << std::hex << random() << random();
    state_->tag = tag.str();
    state_->own = true;
  }
#ifndef _WIN32
  if (state_->own) ::setenv("PAPERBOAT_SESSION_OWN", self().c_str(), 1);
  ::setenv("PAPERBOAT_SESSION", state_->tag.c_str(), 1);
  ::setenv("PAPERBOAT_OWNED", state_->daemon.socket.parent_path().string().c_str(), 1);
  state_->thread = std::thread([state = state_.get()] { state->run(); });
#endif
}

Holder::~Holder() {
  state_->ending = true;
  if (state_->thread.joinable()) state_->thread.join();
}

const std::string& Holder::tag() const { return state_->tag; }
bool Holder::own() const { return state_->own; }

void Holder::session(json entry) {
  entry["tag"] = state_->tag;
  if (!entry.contains("for_window")) {
    const std::string window = env("PAPERBOAT_SESSION_WINDOW");
    entry["for_window"] = !state_->own && (window == "1" || (!window.empty() && window == self()));
#ifndef _WIN32
    // this server's own after a restart, and nothing to what it starts
    if (entry["for_window"].get<bool>()) ::setenv("PAPERBOAT_SESSION_WINDOW", self().c_str(), 1);
#endif
  }
  const std::lock_guard lock(state_->mutex);
  state_->session = std::move(entry);
  state_->say("session.hold", state_->session_now());
}

void Holder::windows(int count) {
  const std::lock_guard lock(state_->mutex);
  if (count == state_->windows) return;
  state_->windows = count;
  if (count > 0) state_->seen = true;
  state_->say("session.windows", {{"windows", count}});
}

void Holder::station(json entry) {
  entry["tag"] = state_->tag;
  if (!entry.contains("own")) entry["own"] = state_->own;  // who launched it may say it for it
  const int port = entry.value("port", 0);
  const std::lock_guard lock(state_->mutex);
  state_->say("station.hold", entry);
  state_->stations[port] = std::move(entry);
}

void Holder::drop_station(int port) {
  const std::lock_guard lock(state_->mutex);
  if (state_->stations.erase(port)) state_->say("station.drop", {{"port", port}});
}

bool Holder::said(milliseconds wait) {
  std::unique_lock lock(state_->mutex);
  return state_->answered.wait_for(lock, wait, [this] { return state_->fd >= 0 && state_->got >= state_->sent; });
}

void Holder::on_event(std::function<void(const json&)> hear) {
  const std::lock_guard lock(state_->mutex);
  state_->hear = std::move(hear);
}

namespace {

// One request on a connection of its own: its result, nothing when none answers or it is refused.
std::optional<json> ask(const std::filesystem::path& socket, std::string_view op, milliseconds wait) {
#ifndef _WIN32
  const int fd = dial(socket);
  if (fd < 0) return std::nullopt;
  std::optional<json> out;
  if (send_line(fd, {{"id", 1}, {"op", std::string(op)}, {"args", json::object()}})) {
    std::string buffer, line;
    const auto until = steady_clock::now() + wait;
    while (steady_clock::now() < until) {
      const int read = read_line(fd, buffer, line, milliseconds(50));
      if (read < 0) break;
      if (read == 0) continue;
      const json message = json::parse(line, nullptr, false);
      if (!message.is_object() || message.value("id", 0) != 1) continue;
      if (message.value("ok", false) && message.contains("result")) out = message["result"];
      break;
    }
  }
  ::close(fd);
  return out;
#else
  (void)socket;
  (void)op;
  (void)wait;
  return std::nullopt;
#endif
}

}  // namespace

std::optional<bool> keeps_list(const std::filesystem::path& socket, milliseconds wait) {
  const auto hello = ask(socket, "hello", wait);
  if (!hello || !hello->is_object()) return std::nullopt;
  const json features = hello->value("features", json::array());
  return features.is_array() && std::ranges::find(features, json("holds")) != features.end();
}

std::optional<json> list(const std::filesystem::path& socket, std::string_view op, milliseconds wait) {
  auto out = ask(socket, op, wait);
  if (out && !out->is_array()) return std::nullopt;
  return out;
}

}  // namespace paperboat::session
