#pragma once
// The routes that change a saved file (api.md 2.4): PATCH file, POST edit, POST undo and POST subset. Each is one call
// of the library, which keeps what it replaces and leaves the mark; here they are one at a time for each file, and
// only on the file the caller read (If-Match).
#include "service.hpp"
#include "writes.hpp"  // Before

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>

namespace paperboat::pbrd {

// Held while a saved file is changed, and while retention takes one away (api.md 2.3): one for each file on disk.
std::shared_ptr<std::mutex> lock_of(const std::filesystem::path& file);

// What every route that writes a file asks of it (Export and Import too).
struct File;
bool is_there(const std::filesystem::path& path);  // a link or a file, whatever it is
void check_match(const Request& request, const File& file);  // If-Match, when given
void check_not_written(const Root& root, const std::string& path, const Writes& writes);
void check_may_change(const Root& root, const std::string& path);  // not a file its owner made read-only
// `write` makes the file at `path`; what the disk refuses is said of that path, in words for who asked: a write goes by
// temporary names, which are nobody's.
[[noreturn]] void not_written(const std::string& path, const std::error_code& why);
template <class Write>
auto writing_to(const std::string& path, Write&& write) {
  try {
    return write();
  } catch (const std::filesystem::filesystem_error& e) {
    not_written(path, e.code());
  }
}
File results_file(const Root& root, const std::string& path, const Limits& limits);
void add_etag(Response& out, const File& file);

class Changes {
 public:
  using Spools = std::function<std::optional<Root>(const std::string& app)>;  // an app's kept runs, as a root

  void before_changes(Before before) { before_ = std::move(before); }
  Response handle(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                  const std::string& version, Writes& writes, const Spools& spools);

 private:
  Response subset(const Root& root, const Request& request, const Limits& limits, const Stamp& stamp,
                  const std::string& version, Writes& writes, const Spools& spools);
  Before before_;
};

}  // namespace paperboat::pbrd
