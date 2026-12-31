#pragma once
// The pbr service's routes, `paperboat-pbr/0` (docs/pbr/api.md), apart from any transport: paperboat-pbr (the helper
// paperboatd starts) serves them over HTTP/1.1 on pbr.sock, and `paperboat pbr …` calls them in its own process when no
// service runs, so both answer the same.
//
//   paperboat::pbrd::Service s;
//   auto r = s.handle({.method = "GET", .route = "head", .query = {{"root", "r1"}, {"path", "runs/x.pbr"}}});
//
// It serves reading (api.md 2.1, 2.2, 2.8, the roots of 1.2 and the limits of 6), writing a file as it is made (2.3),
// changing a saved one (2.4), Export and Import (2.5) and comparing two (2.6).
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <paperboat/pbr/pbr.hpp>

namespace paperboat::pbrd {

using ojson = nlohmann::ordered_json;
using Headers = std::vector<std::pair<std::string, std::string>>;

inline constexpr std::string_view kProtocol = "paperboat-pbr/0";

// What a caller asks: the route after /pbr/0/, its query, its headers (names in lower case) and its body.
struct Request {
  std::string method = "GET";
  std::string route;
  std::map<std::string, std::string> query = {};
  std::map<std::string, std::string> headers = {};
  std::string body = {};
};

// Hands a streamed answer's bytes on: false when the reader went away, and the stream stops.
using Write = std::function<bool(std::string_view)>;

struct Response {
  int status = 200;
  Headers headers = {};
  std::string body = {};
  // A streamed body (every data route): writes its bytes and answers the trailer that follows them.
  std::function<Headers(const Write&)> stream = {};
  // A part's bytes, which a Range may ask for: their count, and a writer of `length` bytes from `offset`.
  std::optional<std::uint64_t> length = {};
  std::function<void(std::uint64_t offset, std::uint64_t length, const Write&)> range = {};

  std::string header(std::string_view name) const;
  // The whole body, the stream's bytes included (the CLI's own calls; tests).
  std::string read_all(Headers* trailer = nullptr) const;
};

// A folder the service may reach (api.md 1.2): every path is opened beneath it, never through a link.
struct Root {
  std::string id;
  std::filesystem::path dir;
  bool write = false;
  std::vector<std::string> readonly_paths = {};
  std::string lease = {};  // whose socket it is reached through: a write belongs to it
  bool kept() const { return id.starts_with("spool:"); }  // an app's kept runs (api.md 2.3)
};

// A lease's own socket (api.md 1.1): the folders it reaches, `project` and `work`, each with the lease's rights, and
// nothing else of the service's.
struct Door {
  struct Folder {
    Root root;
    std::string seen;  // where the lease's runtime has it
  };
  std::string lease;
  std::vector<Folder> folders;  // the first is the one a request that names none is for
  // What prepare() adds, for threads that reach nothing of the computer's own:
  std::filesystem::path downloads = {};  // where a subset it downloads is made, and nobody else's is
  std::string person = {};               // user@host, for the marks of its changes
};

struct Limits {
  std::uint64_t manifest_bytes = pbr::kManifestLimit;
  std::uint64_t entries = 100000;
  std::uint64_t path_bytes = 255;
  std::uint64_t inflate_ratio = 1000;
  std::uint64_t upload_bytes = std::uint64_t{1} << 30;
  std::uint64_t json_bytes = std::uint64_t{8} << 20;
  std::uint64_t buckets = 8192;
  std::uint64_t frame_rows = 65536;
  std::uint64_t frame_bytes = std::uint64_t{8} << 20;  // a columns frame's values, so a wide table's frames are as big as a thin one's
  std::uint64_t row_bytes = std::uint64_t{16} << 20;  // a CSV row's bytes, each cell counted as at least 48
  std::uint64_t cache_bytes = std::uint64_t{4} << 30;
  std::uint64_t records = 10000;  // the most rows one page of results/records gives
  ojson json() const;
};

// A clock that stands still while the computer sleeps, so that a run a sleep came in the middle of is not taken for one
// nobody feeds. Linux's CLOCK_MONOTONIC does; libc++'s steady_clock on a Mac is CLOCK_MONOTONIC_RAW, which goes on.
struct AwakeClock {
  using duration = std::chrono::nanoseconds;
  using rep = duration::rep;
  using period = duration::period;
  using time_point = std::chrono::time_point<AwakeClock>;
  static constexpr bool is_steady = true;
  static time_point now() noexcept;
};

// The folders the service may reach when it is confined (api.md 6): `write` read and written, `read` only read.
struct Reach {
  std::vector<std::filesystem::path> write, read;
};

// What a change's mark says of its writer besides the service itself (container.md 2.8): the person and the time.
// Empty, they are this computer's user@host and its clock.
struct Stamp {
  std::string by = {};
  std::string at = {};  // RFC 3339 in UTC
};

class Writes;   // the files being written (writes.hpp)
class Changes;  // the changes to saved files (changes.hpp)
class Exports;  // Export and Import (exports.hpp)
class Index;    // what find keeps of the files it has read (find.hpp)
class Bell;     // rung when a file changes, for those who watch (watch.hpp)
class News;     // what became of the files the service writes (watch.hpp)

class Service {
 public:
  explicit Service(std::string version = "0.0.0-dev");
  ~Service();

  // `door`: the lease's socket the request came through, if it came through one, which admit() has taken.
  Response handle(const Request& request, const Door* door = nullptr);
  // Before the wall round the threads that answer a lease (reach.hpp); its folder for downloads is the caller's to remove.
  void prepare(Door& door) const;
  // Throws where one of its folders is not where it was, or can't be read here.
  void admit(const Door& door);

  // A root registered as POST roots does (the CLI alone, the tests).
  std::string add_root(const std::filesystem::path& dir, bool write = false,
                       std::vector<std::string> readonly_paths = {});
  void drop_root(const std::string& id);
  // Once confined, a root it could not reach is refused by name when it is asked for.
  void confined(Reach reach);
  // Removes what a service that stopped half-way left of a column cache: for the one that has the socket, at its start.
  void tidy();
  // Removes the column caches of files that are deleted, or replaced: the helper calls it as time goes by.
  void drop_left_caches();
  void stamp(Stamp s);  // the tests give their cases' own
  // What becomes of the files the service writes, for paperboatd's subscribers (api.md 4): follow_changes() before the
  // first request, then each news() waits for some and answers it.
  void follow_changes();
  std::vector<ojson> news(std::uint64_t& seen);
  // Where the apps' kept runs are (api.md 1.2: the roots spool:<app>), <home>/cache/pbr/spool if not said.
  void spool_at(std::filesystem::path dir);

  // Files started and not finished: paperboatd does not retire while there is one. expire() leaves those nobody fed
  // for ten minutes as stopped; the helper calls it as time goes by.
  std::size_t unfinished() const;
  void leave(const std::string& lease);  // what a lease that ended had not finished is left as stopped
  void expire(AwakeClock::time_point now = AwakeClock::now());

  const Limits& limits() const { return limits_; }
  const std::string& version() const { return version_; }

 private:
  Response route(const Request& r, const Door* door);
  // What a change made for this request is marked with: whose name, and when.
  Stamp stamp_for(const Request& r, const Door* door) const;
  std::optional<Root> root(const std::string& id) const;
  std::string version_;
  Limits limits_;
  mutable std::mutex mutex_;
  std::map<std::string, Root> roots_;
  int next_root_ = 0;
  std::string instance_;  // told apart from the roots of an earlier helper: ids carry it
  std::unique_ptr<Bell> bell_;  // before those that ring it
  std::unique_ptr<Writes> writes_;
  std::unique_ptr<Changes> changes_;
  std::unique_ptr<Exports> exports_;
  std::unique_ptr<News> news_;
  std::unique_ptr<Index> index_;
  Stamp stamp_;
  std::filesystem::path spool_;
  std::filesystem::path columns_;  // the column cache (columns.hpp)
  std::filesystem::path exports_scratch_;  // where a subset to download is made
  std::optional<Reach> reach_;
};

// The kinds registry's files as JSON (api.md 5): GET kinds' entries, in the registry's order.
ojson registry();

}  // namespace paperboat::pbrd
