#pragma once
// GET find (api.md 2.7): the heads of the .pbr files in a folder of a root, newest first. A file's head is kept and
// read again only when the file is another one than it was: what changes from outside is seen at the next call.
#include "service.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace paperboat::pbrd {

class Writes;

class Index {
 public:
  Response find(const Root& root, const Request& request, const Limits& limits, const Writes& writes);

 private:
  struct Entry {
    std::array<std::int64_t, 5> stamp = {};  // the file read: its device, inode, size and times
    ojson head;                              // without its path
    std::vector<std::string> sources;        // each [[source]]'s path
  };
  Entry entry(const Root& root, const std::string& path, const Limits& limits, const Writes& writes);
  std::mutex mutex_;
  std::map<std::filesystem::path, Entry> files_;  // the zips, by where they are
};

}  // namespace paperboat::pbrd
