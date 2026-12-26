#pragma once

// paperboat-control/0: the daemon's API. JSON lines over a Unix socket (one object per line).
//
//   request   {"id": 1, "op": "acquire", "args": {...}}
//   response  {"id": 1, "ok": true, "result": {...}}  |  {"id": 1, "ok": false, "error": "...", "msg": "..."}
//             (msg, when there: the refusal's id in the platform's message catalogue, src/cli/messages.toml)
//   event     {"event": "runtime.started", ...}        (to clients that sent "subscribe")
//
// A lease belongs to the connection that acquired it: closing the connection releases it. The CLI,
// the Launcher and every app are clients; none of them talks to podman or docker itself.

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace paperboat {

inline constexpr const char* kControlProtocol = "paperboat-control/0";

struct ControlError : std::runtime_error {
  explicit ControlError(const std::string& what, std::string id = {}) : std::runtime_error(what), msg(std::move(id)) {}
  std::string msg;  // the refusal's id in the platform's catalogue, when paperboatd said one
};

// Who holds the lock of `socket`'s daemon. Held while nobody answers on the socket: one that starts or stops, or one that
// runs and can't be reached, as its socket's file is gone (#946).
struct DaemonLock {
  bool held = false;
  int pid = 0;  // of this user's paperboatd that holds it; 0: another user's, or another program
};
DaemonLock daemon_lock(const std::filesystem::path& socket);

class ControlClient {
 public:
  // Connect to the daemon's socket; with autostart, start paperboatd (beside this binary, or on PATH)
  // when nobody listens and wait for it. Throws ControlError.
  explicit ControlClient(const std::filesystem::path& socket, bool autostart = true);
  ~ControlClient();
  ControlClient(const ControlClient&) = delete;
  ControlClient& operator=(const ControlClient&) = delete;

  // One request; events that arrive before its response go to on_event. Throws ControlError.
  // An acquire that paperboatd refuses as it is stopping (it was idle, or an update replaced it) is asked again of the
  // next paperboatd, on a new connection (subscribed again if this one was), for up to retry_stopping.
  nlohmann::json call(const std::string& op, const nlohmann::json& args = nlohmann::json::object());
  // A reply not in `ms`: call throws, as when the other end went away.
  void timeout(int ms);
  // Everything is over by `by`: a read that would end later fails, as when the other end went away, events and all
  // (listen returns). late() then says that this is why.
  void deadline(std::chrono::steady_clock::time_point by) { deadline_ = by; }
  bool late() const { return deadline_ && std::chrono::steady_clock::now() >= *deadline_; }
  std::chrono::milliseconds retry_stopping{30000};
  // Block reading events until on_event returns false or the daemon goes.
  void listen();

  std::function<bool(const nlohmann::json& event)> on_event;

 private:
  bool read_line(std::string& line);
  nlohmann::json call_once(const std::string& op, const nlohmann::json& args);
  void open();  // connect, starting paperboatd when autostart_ and nobody listens
  std::filesystem::path socket_;
  bool autostart_ = true, subscribed_ = false;
  int timeout_ms_ = 0;
  std::optional<std::chrono::steady_clock::time_point> deadline_;
  int fd_ = -1;
  long long next_id_ = 1;
  std::string buf_;
};

// Write one JSON line; false when the peer is gone.
bool write_json_line(int fd, const nlohmann::json& j);

}  // namespace paperboat
