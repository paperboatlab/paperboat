#pragma once

// A hub's history, as Malachite keeps it (server/history.ts): Git underneath, in $PAPERBOAT_HOME/hubs/<id>/git, never inside
// the hub; one `git.lock` around every Git call, shared with every Malachite server; a restore that writes each file whole,
// refuses a version that holds an unsafe path and keeps the version before it. `paperboat hub history` and `hub restore`
// are this, and what Malachite's History tab shows is the same Git folder.

#include "hub.hpp"

namespace paperboat::hub {

// The lock between processes, `<home>/hubs/<id>/git.lock` (Malachite's fileLock.ts): a folder made by mkdir, holding the
// owner's pid; one left by a process that died, or older than two minutes, is taken over; held again by this process, it is
// not waited for twice; where the disk has no room for it, the work goes on without.
class GitLock {
 public:
  explicit GitLock(const fs::path& dir);
  ~GitLock();
  GitLock(const GitLock&) = delete;
  GitLock& operator=(const GitLock&) = delete;

 private:
  std::string key_;
  bool owner_ = false;
};

class History {
 public:
  // `root` the hub's folder, `cfg` its settings, `example` true for an example (it has no history: it changes in its repository).
  History(const fs::path& root, const HubConfig& cfg, bool example = false);

  bool ok() const { return ok_; }  // false: no Git, an example, or no room for it

  // The versions, newest first: the whole hub, or one file or folder (then in its own words: Edited, Added…).
  json versions(const std::string& rel = "", int limit = 200);
  // A file or folder (or the whole hub, rel "") as it was in a version; the version before is kept too. Each file is written
  // whole or stays as it was. Returns the id of the version the restore made, "" when it changed nothing.
  std::string restore(const std::string& id, const std::string& rel = "");

 private:
  struct Run {
    int code = -1;
    std::string out, err;
  };
  struct Folders {
    std::vector<std::string> links, others;
  };
  std::string git(const std::vector<std::string>& args, const std::vector<std::pair<std::string, std::string>>& env = {}) const;
  Run exec(const std::vector<std::string>& args, const std::vector<std::pair<std::string, std::string>>& env, const std::string* input) const;
  std::string batch(const std::vector<std::string>& args, const std::string& input) const;
  void guard(const std::vector<std::pair<std::string, std::string>>& kept);
  bool has_head() const;
  void excludes() const;
  std::vector<std::string> always() const;
  void drop(const std::vector<std::string>& paths) const;
  Folders folders(bool untracked) const;
  void add(const std::vector<std::string>& args, const std::vector<std::pair<std::string, std::string>>& env = {}, const std::string* input = nullptr) const;
  std::vector<std::string> add_all() const;
  void stage() const;
  bool commit(const std::string& what) const;  // a version of what is staged, said as `what`; false when nothing is
  std::string head_id() const;
  std::string save_locked(const std::string& what);
  void check_paths(const std::string& id) const;
  void checkout(const std::string& id, const std::string& under) const;

  fs::path root_, git_dir_, lock_dir_;
  std::string id_, author_, ignore_, program_, empty_tree_;
  bool ok_ = false;
};

// A version's path as Git knows it, or a refusal when it leaves the hub (HubError).
std::string inside_hub(const std::string& rel);

}  // namespace paperboat::hub
