#pragma once

// What a process holds in paperboatd's list of what runs (docs/control.md, "What runs"): an app server its session, a
// station itself. The entry is this process's connection to paperboatd: it is there while the process lives, however it
// ends, and paperboatd ends what the process started when it dies. Nothing is written to disk.

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace paperboat::session {

struct Daemon {
  std::filesystem::path socket;  // <runtime dir>/control.sock
  std::function<void()> start;   // starts paperboatd when nobody answers on the socket; empty: it is waited for
};

class Holder {
 public:
  // Takes this process's tag: PAPERBOAT_SESSION as it was started with, else a new one (own()). Sets it, and
  // PAPERBOAT_OWNED, for what this process starts from now on: make it before the first child and before other threads.
  explicit Holder(Daemon daemon);
  ~Holder();  // the connection closes, and the entries go
  Holder(const Holder&) = delete;
  Holder& operator=(const Holder&) = delete;

  const std::string& tag() const;
  bool own() const;  // started by hand, not within a session

  // An app server's session: {id: "<app>-<port>", app, project, example, port, url, log, started}. It was opened for a
  // window where Paperboat said so (PAPERBOAT_SESSION_WINDOW), and then ends when its last window has closed.
  void session(nlohmann::json entry);
  // How many windows are on this server now.
  void windows(int count);
  // A station: {port, name, dir, package, sha256, state, stage, error, missing, port_taken}; again to change it. `own`,
  // when given: whether its tag was made by hand, as who launched this process says (own()).
  void station(nlohmann::json entry);
  void drop_station(int port);

  // Waits until paperboatd has all that was said so far; false after `wait`, when none answers.
  bool said(std::chrono::milliseconds wait);

  // What paperboatd says to this holder, on the holder's thread: {"event": "session.idle"}.
  void on_event(std::function<void(const nlohmann::json&)> hear);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

// Whether the paperboatd on `socket` keeps this list (an older one doesn't); nothing when none answers within `wait`.
std::optional<bool> keeps_list(const std::filesystem::path& socket, std::chrono::milliseconds wait = std::chrono::seconds(2));

// What runs, of "session.list" or "station.list"; nothing when no paperboatd answers on `socket` within `wait`.
std::optional<nlohmann::json> list(const std::filesystem::path& socket, std::string_view op,
                                   std::chrono::milliseconds wait = std::chrono::seconds(2));

}  // namespace paperboat::session
