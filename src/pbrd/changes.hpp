#pragma once
// The routes that change a saved file (api.md 2.4): PATCH file, POST edit, POST undo and POST subset. Each is one call
// of the library, which keeps what it replaces and leaves the mark; here they are one at a time for each file, and
// only on the file the caller read (If-Match).
#include "service.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>

namespace paperboat::pbrd {

class Writes;

class Changes {
 public:
  Response handle(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                  const std::string& version, Writes& writes);

 private:
  Response subset(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                  const std::string& version, Writes& writes);
  std::shared_ptr<std::mutex> lock_of(const std::filesystem::path& file);
  std::mutex mutex_;
  std::map<std::filesystem::path, std::weak_ptr<std::mutex>> files_;
};

}  // namespace paperboat::pbrd
