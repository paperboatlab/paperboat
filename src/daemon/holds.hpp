// What runs (docs/control.md, "What runs"): every app session and station holds its entry by a connection of its own, so
// an entry is true because its process holds it, and paperboatd alone decides when a session ends.
#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace paperboat {

class Holds {
 public:
  struct Times {
    std::chrono::seconds window_grace{20};   // no window for this long, after it had one: the session ends
    std::chrono::seconds first_window{300};  // opened for a window that never came
    std::chrono::seconds orphans{10};        // after the daemon's start: what nobody holds by then is ended
  };
  struct Out {
    std::function<void(const nlohmann::json&)> changed;               // the list changed: to every subscriber
    std::function<void(int client, const nlohmann::json&)> to_holder;  // to one holder
  };
  // `runtime_dir`: this daemon's, which a holder marks what it starts with (PAPERBOAT_OWNED).
  Holds(std::string runtime_dir, Times times, Out out);

  // session.* and station.* of paperboat-control/0: the result, or nothing when `op` is none of them. `client` is the
  // connection, `pid` its process. Throws said::Said.
  std::optional<nlohmann::json> handle(int client, int pid, const std::string& op, const nlohmann::json& args);
  // Its connection closed: its entries stay while its process lives (it dials again), and go with it.
  void left(int client);
  // About once a second, from one thread. Time counts as it passes here, never more than two seconds a call: a computer
  // that slept, or a daemon that was held, has not waited.
  void tick();
  bool busy() const;  // an end is under way
  std::vector<int> holders() const;

 private:
  struct Entry {
    bool station = false;
    nlohmann::json info;  // what its holder says of it
    std::string tag;      // PAPERBOAT_SESSION of what it started
    int pid = 0;
    int client = 0;  // 0: its connection closed, its process lives
    bool own = false;      // a station somebody started by hand: its tag is its own
    bool for_window = false;  // a session opened for a window: ends when its last one has closed
    bool seen = false;        // it has had a window
    bool ending = false;
    bool idle_said = false;
    int windows = 0;
    std::map<int, double> keeps;  // a window counted for a client, for the seconds left (session.keep)
    double empty_for = 0;         // seconds with no window
    double gone_for = -1;         // a failed station's, since its process ended
  };
  void end_processes(int pid, const std::string& tag);
  void sweep_orphans();
  nlohmann::json list(bool stations) const;

  const std::string runtime_dir_;
  const Times times_;
  const Out out_;
  mutable std::mutex mutex_;
  std::map<std::string, Entry> entries_;
  std::chrono::steady_clock::time_point last_;
  double up_for_ = 0;
  bool swept_ = false;
  // The list has other entries: the next tick tells the subscribers, so that one that reads nothing never holds up who
  // said so.
  bool changed_ = false;
};

}  // namespace paperboat
