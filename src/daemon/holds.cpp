#include "holds.hpp"

#include "paperboat/process.hpp"
#include "said.hpp"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <thread>
#include <utility>

#include <unistd.h>

namespace paperboat {

namespace {

using json = nlohmann::json;

constexpr int kEndGraceMs = 10000;  // SIGTERM, then SIGKILL: a save under way finishes
constexpr double kFailedKeptS = 60;  // a station that failed stays this long for who waits on it
std::atomic<int> g_ending{0};

std::string text(const json& j, const char* key) {
  const auto it = j.find(key);
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}
bool yes(const json& j, const char* key) {
  const auto it = j.find(key);
  return it != j.end() && it->is_boolean() && it->get<bool>();
}
int number(const json& j, const char* key) {
  const auto it = j.find(key);
  return it != j.end() && it->is_number_integer() ? it->get<int>() : 0;
}

}  // namespace

Holds::Holds(std::string runtime_dir, Times times, Out out)
    : runtime_dir_(std::move(runtime_dir)), times_(times), out_(std::move(out)), last_(std::chrono::steady_clock::now()) {}

bool Holds::busy() const { return g_ending > 0; }

// The process, its group when it leads one, and everything started with its tag. In a thread of its own: it waits.
void Holds::end_processes(int pid, const std::string& tag) {
  ++g_ending;
  std::thread([pid, tag] {
    if (pid > 1 && pid != ::getpid() && ProcessRunner::runs(pid)) {
      if (::getpgid(pid) == pid) ProcessRunner::kill_pgid(pid, SIGTERM, kEndGraceMs);
      else ProcessRunner::kill_pid(pid, SIGTERM, kEndGraceMs);
    }
    if (!tag.empty()) ProcessRunner::kill_started_with("PAPERBOAT_SESSION=" + tag, SIGTERM, kEndGraceMs);
    --g_ending;
  }).detach();
}

json Holds::list(bool stations) const {
  json out = json::array();
  for (const auto& [id, e] : entries_) {
    if (e.station != stations) continue;
    // one whose process has ended is not listed, though it is the next tick that ends what it started and forgets it
    if (!ProcessRunner::runs(e.pid) && !(e.station && text(e.info, "state") == "failed")) continue;
    json row = e.info;
    row["pid"] = e.pid;
    if (!stations) {
      row["windows"] = e.windows + static_cast<int>(e.keeps.size());
      row["ending"] = e.ending;
    }
    out.push_back(std::move(row));
  }
  return out;
}

std::optional<json> Holds::handle(int client, int pid, const std::string& op, const json& args) {
  if (op == "session.list" || op == "station.list") {
    const std::lock_guard lock(mutex_);
    return list(op == "station.list");
  }
  if (op == "session.hold" || op == "station.hold") {
    const bool station = op == "station.hold";
    const int port = number(args, "port");
    const std::string id = station ? "station-" + std::to_string(port) : text(args, "id");
    if (pid <= 0 || id.empty() || (station && port <= 0)) throw said::error("paperboat.msg.hold-form", {{"op", op}});
    {
      const std::lock_guard lock(mutex_);
      changed_ = true;
      std::string at = id;
      if (station) {
        const std::string beside = "start-" + std::to_string(port);
        // a start launched, claimed by who launched it: nothing once the start has said its own
        for (const std::string& key : {id, beside})
          if (const auto it = entries_.find(key); yes(args, "claim") && it != entries_.end() && it->second.pid > 0 &&
                                                  number(it->second.info, "start_pid") == number(args, "start_pid"))
            return json::object();
        // a station keeps its entry for as long as it runs: another process's start on its port that isn't up, or has
        // failed, is listed beside it
        if (const auto there = entries_.find(id);
            text(args, "state") != "running" && there != entries_.end() && there->second.pid != pid &&
            text(there->second.info, "state") == "running" && ProcessRunner::runs(there->second.pid))
          at = beside;
        // one entry of a port for each holder, and none left of one that has ended
        if (const auto it = entries_.find(at == id ? beside : id);
            it != entries_.end() && (it->second.client == client || !ProcessRunner::runs(it->second.pid)))
          entries_.erase(it);
      }
      Entry& e = entries_[at];
      const bool same = e.pid == pid && e.station == station;
      if (!same) e = {};  // another process has the port now
      e.station = station;
      e.info = args;
      e.tag = text(args, "tag");
      e.pid = pid;
      e.client = client;
      e.own = yes(args, "own");
      e.gone_for = -1;
      if (!station) {
        e.info.erase("windows");
        e.info.erase("seen");
        e.for_window = yes(args, "for_window");
        e.windows = std::max(0, number(args, "windows"));
        e.seen = e.seen || yes(args, "seen") || e.windows > 0;
      }
    }
    return json::object();
  }
  if (op == "station.drop") {
    const std::lock_guard lock(mutex_);
    for (const char* kind : {"station-", "start-"}) {
      const auto it = entries_.find(kind + std::to_string(number(args, "port")));
      if (it != entries_.end() && it->second.client == client) entries_.erase(it), changed_ = true;
    }
    return json::object();
  }
  if (op == "session.windows") {
    const std::lock_guard lock(mutex_);
    for (auto& [id, e] : entries_) {
      if (e.station || e.client != client) continue;
      e.windows = std::max(0, number(args, "windows"));
      if (e.windows > 0) e.seen = true;
    }
    return json::object();
  }
  if (op == "session.expect") {  // `app open` found it running: a window is coming, unless it is already ending
    const std::lock_guard lock(mutex_);
    const auto it = entries_.find(text(args, "id"));
    if (it == entries_.end() || it->second.station) return json{{"ending", false}};
    if (!it->second.ending) it->second.empty_for = 0, it->second.idle_said = false;
    return json{{"ending", it->second.ending}};
  }
  if (op == "session.keep") {  // a window that went elsewhere still counts (a morph), while this connection lasts
    const std::string id = text(args, "id");
    const std::lock_guard lock(mutex_);
    const auto it = entries_.find(id);
    if (it == entries_.end() || it->second.station) throw said::error("paperboat.msg.no-session", {{"session", id}});
    if (const int seconds = number(args, "seconds"); seconds > 0) {
      it->second.keeps[client] = seconds;
      it->second.seen = true;
    } else {
      it->second.keeps.erase(client);
    }
    return json::object();
  }
  return std::nullopt;
}

void Holds::left(int client) {
  const std::lock_guard lock(mutex_);
  for (auto& [id, e] : entries_) {
    if (e.client == client) e.client = 0;
    e.keeps.erase(client);
  }
}

std::vector<int> Holds::holders() const {
  const std::lock_guard lock(mutex_);
  std::vector<int> out;
  for (const auto& [id, e] : entries_)
    if (e.client && std::ranges::find(out, e.client) == out.end()) out.push_back(e.client);
  return out;
}

void Holds::tick() {
  std::vector<std::pair<int, std::string>> end;  // ended outside the lock
  std::vector<int> idle;
  bool changed = false, sweep = false;
  {
    const std::lock_guard lock(mutex_);
    changed = std::exchange(changed_, false);
    const auto now = std::chrono::steady_clock::now();
    const double passed = std::min(std::chrono::duration<double>(now - last_).count(), 2.0);
    last_ = now;
    up_for_ += passed;
    if (!swept_ && up_for_ >= static_cast<double>(times_.orphans.count())) swept_ = sweep = true;
    for (auto it = entries_.begin(); it != entries_.end();) {
      Entry& e = it->second;
      if (!ProcessRunner::runs(e.pid)) {
        if (e.station && text(e.info, "state") == "failed") {
          if (e.gone_for < 0) e.gone_for = 0, e.client = 0;
          e.gone_for += passed;
          // one that failed for toolkits it needs stays until a later start on its port takes its place
          if (e.gone_for < kFailedKeptS || (e.info.contains("missing") && !e.info["missing"].empty())) {
            ++it;
            continue;
          }
        } else if (!e.station || e.own) {
          end.emplace_back(0, e.tag);  // it died: what it started goes with it
        }
        it = entries_.erase(it);
        changed = true;
        continue;
      }
      ++it;
      if (e.station || !e.client) continue;  // a holder dialling again has not said its windows yet
      for (auto keep = e.keeps.begin(); keep != e.keeps.end();)
        if ((keep->second -= passed) <= 0) keep = e.keeps.erase(keep);
        else ++keep;
      if (e.windows > 0 || !e.keeps.empty()) {
        e.empty_for = 0;
        e.idle_said = false;
        continue;
      }
      if (!e.seen && !e.for_window) continue;
      e.empty_for += passed;
      if (e.empty_for < static_cast<double>((e.seen ? times_.window_grace : times_.first_window).count())) continue;
      if (!e.for_window) {
        // a server a person started stays; it may end what it started (a shared hub's, when the last person has left)
        if (!e.idle_said) e.idle_said = true, idle.push_back(e.client);
      } else if (!e.ending) {
        e.ending = true;
        changed = true;
        end.emplace_back(e.pid, e.tag);
      }
    }
  }
  for (const auto& [pid, tag] : end) end_processes(pid, tag);
  for (const int client : idle) out_.to_holder(client, {{"event", "session.idle"}});
  if (sweep) sweep_orphans();
  if (changed) out_.changed({{"event", "running.changed"}});
}

// What a holder started carries PAPERBOAT_OWNED=<this runtime folder> and its tag. A tag nobody holds some time after
// this daemon started belonged to one that died while no daemon was there to see it. What a person started in a terminal
// has no such mark.
void Holds::sweep_orphans() {
  const auto found = ProcessRunner::started_with("PAPERBOAT_OWNED=" + runtime_dir_, "PAPERBOAT_SESSION");
  std::vector<std::string> orphaned;
  {
    const std::lock_guard lock(mutex_);
    for (const auto& [pid, tag] : found) {
      const bool held = std::ranges::any_of(entries_, [&](const auto& x) {
        return x.second.tag == tag && (!x.second.station || x.second.own);
      });
      if (!held && !tag.empty() && std::ranges::find(orphaned, tag) == orphaned.end()) orphaned.push_back(tag);
    }
  }
  for (const auto& tag : orphaned) end_processes(0, tag);
}

}  // namespace paperboat
