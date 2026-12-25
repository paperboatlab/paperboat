#pragma once
// The files being written (api.md 2.3): POST write starts one, a ResultsWriter in its folder .<name>.writing/, and the
// routes under write/{id} feed it until finish makes the zip. One nobody feeds for `kIdle` is left as a crash leaves
// it: the folder stays, readable, stopped (container.md 1.6). What finishes may make older files go (retention.hpp).
#include "service.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace paperboat::pbrd {

class Bell;

// Told of a file before the service changes it (`fresh`: just after it started one), never with a lock of the writes
// held.
using Before = std::function<void(const Root&, const std::string& path, bool fresh)>;

class Writes {
 public:
  using Time = AwakeClock::time_point;
  static constexpr std::chrono::minutes kIdle{10};
  static constexpr std::ptrdiff_t kOfALease = 64;  // unfinished ones at once: each holds files open

  explicit Writes(Bell& bell);
  ~Writes();  // what is unfinished is left stopped

  void before_changes(Before before) { before_ = std::move(before); }
  Response start(const Root& root, const ojson& body, const Limits& limits);
  Response feed(const Root& root, const Request& request, const Limits& limits);  // a route under write/{id}
  Response remove(const Root& root, const Request& request, const Limits& limits);  // DELETE runs: an app's kept runs
  bool writing(const std::filesystem::path& folder) const;                        // is this folder one being written?
  // A path for a new file by the naming rule (api.md 2.3), its time `created`, held for the caller until release(), so
  // that no other new file takes it meanwhile.
  std::string reserve(const Root& root, const std::string& dir, const std::string& name, const std::string& created,
                      const std::string& extension = ".pbr");
  void release(const Root& root, const std::string& path);
  std::size_t unfinished() const;
  void expire(Time now);
  void leave(const std::string& lease);

 private:
  struct Write;
  Response feed(const Root& root, const Request& request, const Limits& limits, const std::string& id, const std::string& what,
                const std::shared_ptr<Write>& write);
  std::shared_ptr<Write> find(const std::string& id, const Root& root);
  void drop(const std::string& id);
  std::string free_path(const Root& root, const std::string& dir, const std::string& name, const std::string& created,
                        const std::string& extension = ".pbr") const;  // with mutex_ held
  // What is about to be deleted, a path of `root`: watchers are told why it went.
  std::function<void(const std::string&)> going(const Root& root, std::string_view why = "retention");
  Bell& bell_;
  Before before_;
  mutable std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Write>> writes_;
  std::set<std::filesystem::path> reserved_;
};

std::string group_folder(const std::string& group);  // of kept runs, in their app's spool: with its /, or empty

// A new file's name by the naming rule, held from take() until this goes: the file is there by then, or was not made.
class NameHeld {
 public:
  NameHeld(Writes& names, const Root& root) : names_(names), root_(root) {}
  NameHeld(const NameHeld&) = delete;
  NameHeld& operator=(const NameHeld&) = delete;
  ~NameHeld() {
    if (!path_.empty()) names_.release(root_, path_);
  }
  std::string take(const std::string& dir, const std::string& name, const std::string& created,
                   const std::string& extension = ".pbr") {
    return path_ = names_.reserve(root_, dir, name, created, extension);
  }

 private:
  Writes& names_;
  const Root& root_;
  std::string path_;
};

}  // namespace paperboat::pbrd
