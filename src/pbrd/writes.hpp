#pragma once
// The files being written (api.md 2.3): POST write starts one, a ResultsWriter in its folder .<name>.writing/, and the
// routes under write/{id} feed it until finish makes the zip. One nobody feeds for `kIdle` is left as a crash leaves
// it: the folder stays, readable, stopped (container.md 1.6). What finishes may make older files go (retention.hpp).
#include "service.hpp"

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace paperboat::pbrd {

class Bell;

class Writes {
 public:
  using Time = AwakeClock::time_point;
  static constexpr std::chrono::minutes kIdle{10};

  explicit Writes(Bell& bell);
  ~Writes();  // what is unfinished is left stopped

  Response start(const Root& root, const ojson& body, const Limits& limits);
  Response feed(const Root& root, const Request& request, const Limits& limits);  // a route under write/{id}
  bool writing(const std::filesystem::path& folder) const;                        // is this folder one being written?
  // A path for a new file by the naming rule (api.md 2.3), its time `created`, held for the caller until release(), so
  // that no other new file takes it meanwhile.
  std::string reserve(const Root& root, const std::string& dir, const std::string& name, const std::string& created);
  void release(const Root& root, const std::string& path);
  std::size_t unfinished() const;
  void expire(Time now);

 private:
  struct Write;
  std::shared_ptr<Write> find(const std::string& id, const Root& root);
  void drop(const std::string& id);
  std::string free_path(const Root& root, const std::string& dir, const std::string& name,
                        const std::string& created) const;  // with mutex_ held
  Bell& bell_;  // what retention deletes is told it
  mutable std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Write>> writes_;
  std::set<std::filesystem::path> reserved_;
};

}  // namespace paperboat::pbrd
