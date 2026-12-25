#pragma once

// A hub's history, as Malachite keeps it (server/history.ts): Git underneath, in $PAPERBOAT_HOME/hubs/<id>/git, never inside
// the hub; one `git.lock` (a DirLock) around every Git call, shared with every Malachite server; a restore that writes each
// file whole, refuses a version that holds an unsafe path and keeps the version before it. `paperboat hub history` and
// `hub restore` are this, and what Malachite's History tab shows is the same Git folder.

#include "hub.hpp"

#include <set>

namespace paperboat::hub {

class History {
 public:
  // `root` the hub's folder, `cfg` its settings, `example` true for an example (it has no history: it changes in its repository).
  History(const fs::path& root, const HubConfig& cfg, bool example = false);

  bool ok() const { return ok_; }  // false: no Git, an example, or no room for it

  // The versions, newest first: the whole hub, or one file or folder (then in its own words: Edited, Added…).
  json versions(const std::string& rel = "", int limit = 200);
  // What a restore did: the version it made ("" none), and the sealed notes it left as they are.
  struct Restored {
    std::string version;
    std::vector<std::string> stays;
    bool nothing = false;  // all that differs from the version asked for is sealed notes: nothing was written
  };
  // A file or folder (or the whole hub, rel "") as it was in a version; the version before is kept too, after those of who wrote
  // in a hub that a Malachite shares. Each file is written whole or stays as it was. A sealed note stays as it is, and asked for
  // by its own name it is refused.
  Restored restore(const std::string& id, const std::string& rel = "");
  // The temporary files a restore to `id` that was stopped (process `pid`) left in the hub: each goes when it holds nothing but
  // the first bytes of the version's file.
  void drop_stopped(const std::string& id, const std::string& rel, long long pid) const;

 private:
  struct Run {
    int code = -1;
    std::string out, err;
  };
  struct Folders {
    std::vector<std::string> links, others, left;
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
  void checkout(const std::string& id, const std::string& under, const std::set<std::string>& stays) const;
  bool stays_sealed(const std::string& id, const std::string& rel) const;

  fs::path root_, git_dir_, lock_dir_;
  std::string id_, name_, author_, ignore_, program_, empty_tree_;
  bool folding_ = false;  // the hub's disk takes `A` and `a` for one name (hub.hpp's folds)
  std::function<std::string(const std::string& rel, bool dir)> left_out_;  // what the hub's `ignore` leaves out (hub.hpp)
  bool ok_ = false;
};

// What a restore that was stopped left in the hub's history folder, which only these commands and Malachite write: Git's locks and
// the files of process `pid`. Its History opens after this.
void clear_stopped_git(const std::string& hub_id, long long pid);

// A version's path as Git knows it, or a refusal when it leaves the hub (HubError).
std::string inside_hub(const std::string& rel);

}  // namespace paperboat::hub
