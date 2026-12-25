#pragma once
// Events for watching (api.md 4). A watch looks at a folder's .pbr files, or at one, and says what became of them
// since it last looked: whoever wrote them, the service or a script alone. The service rings the bell after a change of
// its own, so that one is seen at once; the others are seen within a quarter of a second. GET events is one watch,
// told as Server-Sent Events for as long as the reader stays. News is what paperboatd's subscribers hear: the files the
// service itself writes, each followed from before it changes.
#include "service.hpp"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace paperboat::pbrd {

class Writes;

class Bell {
 public:
  void ring();
  // Waits for a ring after the one `seen` counts, at most `at_most`; `seen` then counts it.
  void wait(std::uint64_t& seen, std::chrono::milliseconds at_most);
  // The file at `path` is about to be deleted to keep a number (retention), which the event says of it.
  void retired(const std::filesystem::path& path);
  bool was_retired(const std::filesystem::path& path) const;

 private:
  mutable std::mutex mutex_;
  std::condition_variable rung_;
  std::uint64_t rings_ = 0;
  std::map<std::filesystem::path, std::chrono::steady_clock::time_point> retired_;
};

struct Event {
  std::string name;  // pbr.writing, pbr.grew, …
  ojson data;        // root, path, kind and the event's own
};

class Watch {
 public:
  // The .pbr files in the folder `dir` of the root, none deeper, or the one file `path`. What is there now is not news.
  Watch(Root root, std::string dir, std::string path, const Writes& writes, const Bell& bell, Limits limits);
  // A watch of nothing but what follow() names, each for ten minutes after it last had news, or while it is written.
  Watch(Root root, const Writes& writes, const Bell& bell, Limits limits);
  // Follow `path` from how it is now, or with `fresh` as if nothing were there yet (a file just started).
  void follow(const std::string& path, bool fresh, std::chrono::steady_clock::time_point now);
  bool writing() const;  // a file it watches is being written
  bool idle() const { return files_.empty(); }  // it follows nothing now
  std::vector<Event> look(std::chrono::steady_clock::time_point now);

 private:
  // A table of a file being written, as far as it has been read.
  struct Table {
    std::string id = {}, part = {};
    std::uint64_t read = 0, lines = 0;  // bytes, and whole rows with the header's
    std::string first = {};             // the first cell of the row being read
    bool quoted = false, past_first = false;
    std::optional<double> t = {};  // the last whole row's
  };
  enum class Is { nothing,
                  writing,
                  file };
  struct Seen {
    Is is = Is::nothing;
    std::array<std::int64_t, 3> stamp = {}, source_stamp = {};  // inode, size, when changed
    bool live = false;                                          // being written by this service
    std::string kind, mark;                                     // the newest edit mark, as JSON
    int marks = 0;
    std::optional<std::string> source;  // the primary one's path
    std::string source_hash, source_state;  // and its hash; current, stale or missing
    std::map<std::string, Table> tables;
    std::uint64_t rows = 0;  // as last told
    std::chrono::steady_clock::time_point grew = {};
    std::chrono::steady_clock::time_point changed = {};  // when it was followed, or last had news
  };
  Seen see(const std::string& path, Seen before) const;
  void look_at(const std::string& path, std::chrono::steady_clock::time_point now, std::vector<Event>* out);

  Root root_;
  std::string dir_, path_;
  const Writes& writes_;
  const Bell& bell_;
  Limits limits_;
  bool following_ = false;  // only what follow() named
  std::map<std::string, Seen> files_;
};

// The events of the files the service writes, of whatever root.
class News {
 public:
  News(const Writes& writes, Bell& bell, Limits limits);
  // Before the service changes the file (`fresh`: just after it started one). Never with the writes' lock held.
  void follow(const Root& root, const std::string& path, bool fresh);
  // Waits for a change, or a quarter of a second while a file is written, and answers what became of the files, each
  // as { event, root, path, kind, … }, with `lease` where a lease's runtime writes it.
  std::vector<ojson> next(std::uint64_t& seen);

 private:
  const Writes& writes_;
  Bell& bell_;
  Limits limits_;
  std::mutex mutex_;
  std::map<std::pair<std::string, std::string>, Watch> roots_;  // by the lease, if any, and the root's id: each lease has a `project`
  bool writing_ = false;
};

// GET events?dir= or path=: the answer that streams a watch's events.
Response events(const Root& root, const Request& request, const Writes& writes, Bell& bell, const Limits& limits);

}  // namespace paperboat::pbrd
