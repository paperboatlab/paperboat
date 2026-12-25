// A lease's own socket to the pbr service (docs/pbr/api.md 1.1, 1.2): it gives the lease's project and work folder with
// exactly the lease's rights, and nothing else. In this process first, each thing it refuses; then the socket itself, as
// paperboatd makes it for a lease and a runtime would use it.
#include "../src/lib/posix.hpp"
#include "../src/pbrd/doors.hpp"
#include "../src/pbrd/reach.hpp"
#include "../src/pbrd/service.hpp"
#include "../src/pbrd/writes.hpp"
#include "../src/pbr/internal.hpp"  // this_person

#include "paperboat/control.hpp"
#include "paperboat/process.hpp"
#include "paperboat/sandbox.hpp"

#include <paperboat/pbr/results.hpp>

#include <catch2/catch_test_macros.hpp>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
namespace pbrd = paperboat::pbrd;
using json = nlohmann::json;
using namespace std::chrono_literals;

fs::path new_folder() {
  std::string p = (fs::canonical(fs::temp_directory_path()) / "pbr-lease-XXXXXX").string();
  REQUIRE(::mkdtemp(p.data()));
  return p;
}

struct TempDir {
  fs::path path = new_folder();
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

json manifest(const std::string& app = "session") {
  return {{"created", "2026-12-09T14:42:09Z"}, {"origin", {{"app", app}}}, {"results", json::object()}};
}

using Query = std::map<std::string, std::string>;

struct Answer {
  int status = 0;
  std::string body;
  json parsed() const { return json::parse(body, nullptr, false); }
};

// What a runtime asks, however it reaches the service.
struct Caller {
  std::function<Answer(const std::string& method, const std::string& route, const std::string& body, const Query&,
                       const std::map<std::string, std::string>& headers)>
      ask;
  std::map<std::string, std::string> headers = {};  // besides the ones every call has

  Answer call(const std::string& method, const std::string& route, const std::string& body = {}, const Query& query = {}) const {
    return ask(method, route, body, query, headers);
  }
  json ok(const std::string& method, const std::string& route, const std::string& body = {}, const Query& query = {}) const {
    const Answer a = call(method, route, body, query);
    INFO(method << " " << route << ": " << a.status << " " << a.body);
    REQUIRE(a.status == 200);
    return a.parsed();
  }
  std::string start(const std::string& path, const Query& query = {}) const {
    return ok("POST", "write", json{{"kind", "results"}, {"manifest", manifest()}, {"path", path}}.dump(), query)["id"];
  }
  // A small results file, whole.
  void save(const std::string& path, const Query& query = {}) const {
    const std::string id = start(path, query);
    ok("POST", "write/" + id + "/results/table",
       R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", query);
    Query rows = query;
    rows["table"] = "main";
    ok("POST", "write/" + id + "/results/rows", "0,1\n1,2\n", rows);
    ok("POST", "write/" + id + "/finish", "{}", query);
  }
  int saving(const std::string& path, const Query& query = {}) const {
    return call("POST", "write", json{{"kind", "results"}, {"manifest", manifest()}, {"path", path}}.dump(), query).status;
  }
};

// A lease on a project and a work folder of its own, in this process.
struct Leased {
  TempDir project, work, outside, downloads;
  pbrd::Service service{"test"};
  pbrd::Door door;

  explicit Leased(bool write = true, std::vector<std::string> readonly_paths = {}) {
    door.lease = "l1";
    door.folders = {{{.id = "project", .dir = project.path, .write = write, .readonly_paths = std::move(readonly_paths), .lease = "l1"}, "/work/project"},
                    {{.id = "work", .dir = work.path, .write = true, .lease = "l1"}, "/work/out"}};
    door.downloads = downloads.path;
    service.admit(door);
  }
  Caller through(const pbrd::Door* a_door) {
    return {[this, a_door](const std::string& method, const std::string& route, const std::string& body, const Query& query,
                           const std::map<std::string, std::string>& headers) {
      pbrd::Request r{method, route, query, {{"paperboat-pbr", "0"}, {"content-type", route.ends_with("/rows") ? "text/csv" : "application/json"}}, body};
      for (const auto& [k, v] : headers) r.headers[k] = v;
      const pbrd::Response out = service.handle(r, a_door);
      return Answer{out.status, out.read_all()};
    }};
  }
  Caller runtime() { return through(&door); }
  Caller app() { return through(nullptr); }  // the socket beside paperboatd's own
};

// A results file of an app, in a folder that is no lease's.
void app_file(const fs::path& at, const std::string& title = "Theirs") {
  auto m = pbr::parse_manifest("kind = \"results\"\nkind_version = \"1.0\"\ntitle = \"" + title +
                               "\"\ncreated = 2026-12-09T14:42:09Z\n[origin]\napp = \"test\"\n[results]\n");
  pbr::Writer w(at, std::move(m));
  w.add("log.txt", "their words\n", "text/plain", "log");
  w.close();
}

}  // namespace

TEST_CASE("pbr lease: its socket reaches its project and its work folder, and nothing else", "[pbr-service][lease]") {
  Leased l;
  TempDir spools;
  l.service.spool_at(spools.path);
  app_file(l.outside.path / "theirs.pbr");
  const std::string theirs = l.service.add_root(l.outside.path, true);
  l.app().ok("GET", "head", {}, {{"root", theirs}, {"path", "theirs.pbr"}});
  const Caller r = l.runtime();

  const json hello = r.ok("GET", "hello");
  CHECK(hello["roots"] == json::parse(R"([{"root":"project","dir":"/work/project","write":true,"readonly_paths":[]},
                                          {"root":"work","dir":"/work/out","write":true,"readonly_paths":[]}])"));
  CHECK_FALSE(l.app().ok("GET", "hello").contains("roots"));

  r.save("a.pbr");  // the project, when it names none
  r.save("b.pbr", {{"root", "project"}});
  r.save("c.pbr", {{"root", "work"}});
  CHECK(fs::exists(l.project.path / "a.pbr"));
  CHECK(fs::exists(l.project.path / "b.pbr"));
  CHECK(fs::exists(l.work.path / "c.pbr"));
  CHECK(r.ok("GET", "find")["files"].size() == 2);

  // the folders of others: by the id they have, by an app's name, by a new root
  for (const std::string& root : {theirs, std::string("spool:julix"), std::string("upload:1"), std::string("nothing")}) {
    CAPTURE(root);
    for (const char* route : {"head", "manifest", "parts", "check", "part", "edits", "find", "events", "export", "results/rows"})
      CHECK(r.call("GET", route, {}, {{"root", root}, {"path", "theirs.pbr"}, {"part", "log.txt"}, {"as", "csv"}}).status == 403);
    CHECK(r.saving("new.pbr", {{"root", root}}) == 403);
    CHECK(r.call("PATCH", "file", R"({"app":"session","title":"Mine"})", {{"root", root}, {"path", "theirs.pbr"}}).status == 403);
    CHECK(r.call("POST", "heads", R"({"paths":["theirs.pbr"]})", {{"root", root}}).status == 403);
  }
  CHECK(r.call("GET", "roots").status == 403);
  CHECK(r.call("POST", "roots", json{{"dir", l.outside.path.string()}, {"write", true}}.dump()).status == 403);
  CHECK(r.call("DELETE", "roots/" + theirs).status == 403);
  CHECK(l.app().call("GET", "head", {}, {{"root", theirs}, {"path", "theirs.pbr"}}).status == 200);  // still there
  CHECK(r.call("POST", "write", json{{"kind", "results"}, {"manifest", manifest("julix")}, {"path", "run.pbr"}, {"spool", "julix"}, {"keep", 1}}.dump()).status == 403);
  CHECK(r.call("POST", "subset", json{{"app", "session"}, {"source", {{"spool", "julix"}, {"run", "run.pbr"}}}, {"to", {{"path", "s.pbr"}}}}.dump()).status == 403);
  CHECK(fs::is_empty(spools.path));
  CHECK(slurp(l.outside.path / "theirs.pbr").find("Mine") == std::string::npos);
}

TEST_CASE("pbr lease: a read-only project is read, and never written, by any route", "[pbr-service][lease]") {
  Leased l(false);
  app_file(l.project.path / "kept.pbr", "Kept");
  std::ofstream(l.project.path / "in.csv") << "t,x\n0,1\n1,2\n";
  const std::string was = slurp(l.project.path / "kept.pbr");
  const Caller r = l.runtime();
  CHECK(r.ok("GET", "head", {}, {{"path", "kept.pbr"}})["title"] == "Kept");
  CHECK(r.ok("GET", "hello")["roots"][0]["write"] == false);

  CHECK(r.saving("new.pbr") == 403);
  CHECK(r.call("PATCH", "file", R"({"app":"session","title":"Other"})", {{"path", "kept.pbr"}}).status == 403);
  CHECK(r.call("POST", "edit", R"({"changes":[]})", {{"path", "kept.pbr"}}).status == 403);
  CHECK(r.call("POST", "undo", "{}", {{"path", "kept.pbr"}}).status == 403);
  CHECK(r.call("POST", "subset", R"({"app":"s","source":{"path":"kept.pbr"},"to":{"path":"new.pbr"}})").status == 403);
  CHECK(r.call("POST", "export", R"({"app":"s","path":"kept.pbr","as":"csv","target":{"path":"new.csv"}})").status == 403);
  CHECK(r.call("POST", "import", {}, {{"as", "csv"}, {"from", "in.csv"}, {"target", "new.pbr"}}).status == 403);
  CHECK(r.call("DELETE", "write/w0000000000000000").status == 403);
  r.save("mine.pbr", {{"root", "work"}});  // its work folder is its own

  CHECK(slurp(l.project.path / "kept.pbr") == was);
  CHECK(std::distance(fs::directory_iterator(l.project.path), fs::directory_iterator()) == 2);
  CHECK(fs::exists(l.work.path / "mine.pbr"));
}

TEST_CASE("pbr lease: the project's read-only parts and an app's own folders are not written", "[pbr-service][lease]") {
  Leased l(true, {".paperboat", "Data"});
  for (const char* d : {".paperboat", ".malachite", "Data", "runs"}) fs::create_directory(l.project.path / d);
  app_file(l.project.path / "Data/kept.pbr");
  app_file(l.project.path / ".paperboat/own.pbr");
  const Caller r = l.runtime();
  r.save("runs/a.pbr");
  CHECK(r.call("GET", "head", {}, {{"path", "Data/kept.pbr"}}).status == 200);  // read, as the runtime itself may

  for (const std::string at : {"Data/new.pbr", "Data/kept.pbr", "data/new.pbr", "DATA/new.pbr"}) {
    CAPTURE(at);
    CHECK(r.saving(at) == 403);
    CHECK(r.call("POST", "subset", json{{"app", "s"}, {"source", {{"path", "runs/a.pbr"}}}, {"to", {{"path", at}}}}.dump()).status == 403);
  }
  CHECK(r.call("PATCH", "file", R"({"app":"session","title":"Other"})", {{"path", "Data/kept.pbr"}}).status == 403);
  CHECK(r.call("POST", "write", json{{"kind", "results"}, {"manifest", manifest()}, {"name", "New"}, {"dir", "Data"}}.dump()).status == 403);
  CHECK(r.call("POST", "export", R"({"app":"s","path":"runs/a.pbr","as":"csv","target":{"path":"Data/new.csv"}})").status == 403);
  CHECK(r.call("POST", "export", R"({"app":"s","path":"runs/a.pbr","as":"csv","target":{"name":"New","dir":"Data"}})").status == 403);

  for (const std::string at : {".paperboat/new.pbr", ".malachite/new.pbr", ".paperboat/own.pbr", "runs/../.malachite/new.pbr", "runs/.hidden.pbr"}) {
    CAPTURE(at);
    CHECK(r.saving(at) == 400);
    CHECK(r.call("GET", "head", {}, {{"path", at}}).status == 400);
    CHECK(r.call("POST", "export", json{{"app", "s"}, {"path", "runs/a.pbr"}, {"as", "csv"}, {"target", {{"path", at}}}}.dump()).status == 400);
  }
  for (const char* dir : {".paperboat", ".malachite"})
    CHECK(r.call("POST", "write", json{{"kind", "results"}, {"manifest", manifest()}, {"name", "New"}, {"dir", dir}}.dump()).status == 400);
  CHECK(fs::is_empty(l.project.path / ".malachite"));
  CHECK(std::distance(fs::directory_iterator(l.project.path / ".paperboat"), fs::directory_iterator()) == 1);
  CHECK(std::distance(fs::directory_iterator(l.project.path / "Data"), fs::directory_iterator()) == 1);
}

TEST_CASE("pbr lease: no link in its folders leads out of them", "[pbr-service][lease]") {
  Leased l;
  app_file(l.outside.path / "theirs.pbr");
  std::ofstream(l.outside.path / "own.csv") << "t,x\n0,1\n";
  for (const fs::path& dir : {l.project.path, l.work.path}) {
    fs::create_directory_symlink(l.outside.path, dir / "out");
    fs::create_symlink(l.outside.path / "theirs.pbr", dir / "linked.pbr");
    fs::create_symlink(l.outside.path / "own.csv", dir / "linked.csv");
  }
  const Caller r = l.runtime();
  for (const char* root : {"project", "work"}) {
    CAPTURE(root);
    const Query q = {{"root", root}};
    r.save("a.pbr", q);
    for (const char* at : {"out/theirs.pbr", "linked.pbr"}) {
      CHECK(r.call("GET", "head", {}, {{"root", root}, {"path", at}}).status == 400);
      CHECK(r.saving(at, q) == 400);
      CHECK(r.call("PATCH", "file", R"({"app":"session","title":"Mine"})", {{"root", root}, {"path", at}}).status == 400);
      CHECK(r.call("POST", "subset", json{{"app", "s"}, {"source", {{"path", at}}}, {"to", {{"path", "s.pbr"}}}}.dump(), q).status == 400);
    }
    CHECK(r.saving("out/new.pbr", q) == 400);
    for (const char* at : {"out/own.csv", "linked.csv", "../own.csv"})
      CHECK(r.call("POST", "import", {}, {{"root", root}, {"as", "csv"}, {"from", at}, {"target", "in.pbr"}}).status == 400);
    CHECK(r.ok("GET", "find", {}, {{"root", root}, {"deep", "true"}})["files"].size() == 1);
  }
  CHECK(std::distance(fs::directory_iterator(l.outside.path), fs::directory_iterator()) == 2);
  CHECK(slurp(l.outside.path / "own.csv") == "t,x\n0,1\n");
}

TEST_CASE("pbr lease: what it says of a person's name is not heard", "[pbr-service][lease]") {
  Leased l;
  l.service.stamp({"me@host", "2026-12-09T12:00:00Z"});
  Caller r = l.runtime();
  r.headers = {{"x-paperboat-person-name", "Ada"}};
  r.save("a.pbr");
  r.ok("PATCH", "file", R"({"app":"session","title":"Other"})", {{"path", "a.pbr"}});
  const json edits = r.ok("GET", "edits", {}, {{"path", "a.pbr"}});
  INFO(edits.dump());
  CHECK(edits.dump().find("me@host") != std::string::npos);
  CHECK(edits.dump().find("Ada") == std::string::npos);
}

TEST_CASE("pbr lease: its writes are its own, a few at once, and are left when it ends", "[pbr-service][lease]") {
  Leased l;
  const std::string rid = l.service.add_root(l.project.path, true);  // an app has the same folder open
  pbrd::Door other = l.door;
  other.lease = "l2";
  for (auto& f : other.folders) f.root.lease = "l2";
  const Caller r = l.runtime(), another = l.through(&other), app = l.app();

  const std::string mine = r.start("mine.pbr"), theirs = app.start("theirs.pbr", {{"root", rid}});
  for (const std::string route : {"/log", "/finish", ""}) {
    const std::string method = route.empty() ? "DELETE" : "POST";
    CHECK(another.call(method, "write/" + mine + route, "{}").status == 404);
    CHECK(r.call(method, "write/" + theirs + route, "{}").status == 404);
    CHECK(app.call(method, "write/" + mine + route, "{}", {{"root", rid}}).status == 404);
  }

  for (int i = 1; i < pbrd::Writes::kOfALease; ++i) r.start("runs/" + std::to_string(i) + ".pbr");
  CHECK(r.saving("one-more.pbr") == 413);
  another.start("another.pbr");  // the others go on
  app.start("app.pbr", {{"root", rid}});

  l.service.leave("l1");
  CHECK(l.service.unfinished() == 3);
  CHECK(r.call("POST", "write/" + mine + "/finish", "{}").status == 404);
  CHECK(fs::is_directory(l.project.path / ".mine.pbr.writing"));  // stopped, and still to be read
  CHECK(app.ok("GET", "head", {}, {{"root", rid}, {"path", "mine.pbr"}})["state"] == "stopped");
}

TEST_CASE("pbr lease: the news of a file says whose it is", "[pbr-service][lease]") {
  Leased l;
  l.service.follow_changes();
  TempDir theirs;  // another session's project: a `project` too
  pbrd::Door other = l.door;
  other.lease = "l2";
  other.folders[0].root.dir = theirs.path;
  for (auto& f : other.folders) f.root.lease = "l2";
  l.service.admit(other);
  const std::string rid = l.service.add_root(l.outside.path, true);

  l.runtime().save("a.pbr");
  l.through(&other).save("b.pbr");
  l.runtime().save("c.pbr", {{"root", "work"}});
  l.app().save("d.pbr", {{"root", rid}});

  std::map<std::string, std::vector<std::string>> finished;  // each file, by whose it is
  std::uint64_t seen = 0;
  for (const auto until = std::chrono::steady_clock::now() + 20s; finished.size() < 4 && std::chrono::steady_clock::now() < until;)
    for (const auto& e : l.service.news(seen))
      if (e["event"] == "pbr.finished")
        finished[e["path"]].push_back(e.value("lease", "none") + " " + e.value("root", ""));
  using Whose = std::vector<std::string>;
  CHECK(finished["a.pbr"] == Whose{"l1 project"});
  CHECK(finished["b.pbr"] == Whose{"l2 project"});
  CHECK(finished["c.pbr"] == Whose{"l1 work"});
  CHECK(finished["d.pbr"] == Whose{"none " + rid});
}

TEST_CASE("pbr lease: its writes wait for as long as it lives", "[pbr-service][lease]") {
  Leased l;
  const std::string rid = l.service.add_root(l.project.path, true);
  const Caller r = l.runtime();
  const std::string id = r.start("slow.pbr");
  l.app().start("app.pbr", {{"root", rid}});
  l.service.expire(pbrd::AwakeClock::now() + 24h);
  CHECK(l.service.unfinished() == 1);
  r.ok("POST", "write/" + id + "/finish", "{}");
  CHECK(fs::exists(l.project.path / "slow.pbr"));
}

TEST_CASE("pbr lease: a part's hash gives it nothing of a file it does not have", "[pbr-service][lease]") {
  Leased l;
  const auto big = [&](const fs::path& at, double value) {  // big enough for the service to keep its columns
    pbr::ResultsWriter w(at, pbr::parse_manifest("kind = \"results\"\nkind_version = \"1.0\"\ncreated = 2026-12-09T14:42:09Z\n[origin]\napp = \"test\"\n[results]\n[[results.table]]\nid = \"main\"\nkind = \"variable\"\n[[results.signal]]\nid = \"x\"\ntable = \"main\"\n"));
    auto& rows = w.open_table("main", {"t", "x"});
    for (int i = 0; i < 1'000'000; ++i) rows.append({double(i), value});
    w.close();
  };
  big(l.outside.path / "theirs.pbr", 7);
  const std::string rid = l.service.add_root(l.outside.path, false);
  const Query thin = {{"path", "theirs.pbr"}, {"table", "main"}, {"signals", "x"}, {"buckets", "10"}};
  Query theirs = thin;
  theirs["root"] = rid;
  const Answer kept = l.app().call("GET", "results/thin", {}, theirs);  // the service keeps its columns now
  REQUIRE(kept.status == 200);
  const std::string seven("\0\0\0\0\0\0\x1c\x40", 8);  // as a columns frame has it
  REQUIRE(kept.body.find(seven) != std::string::npos);

  // a file of the lease's that says its table is theirs, by its hash, and holds another
  const auto c = pbr::Container::open(l.outside.path / "theirs.pbr");
  const std::string hash = c.parts.at("tables/main.csv").entry.string_or("sha256");
  big(l.project.path / "own.pbr", 1);
  const auto own = pbr::Container::open(l.project.path / "own.pbr");
  std::string text = own.read("manifest.toml");
  const std::string own_hash = own.parts.at("tables/main.csv").entry.string_or("sha256");
  text.replace(text.find(own_hash), own_hash.size(), hash);
  TempDir made;
  fs::create_directories(made.path / "f/tables");
  std::ofstream(made.path / "f/manifest.toml") << text;
  std::ofstream(made.path / "f/tables/main.csv") << own.read("tables/main.csv");
  pbr::zip_folder(made.path / "f", l.project.path / "theirs.pbr");
  const Answer got = l.runtime().call("GET", "results/thin", {}, thin);
  INFO(got.status << " " << got.body.substr(0, 200));
  CHECK(got.body.find(seven) == std::string::npos);
}

#ifdef __linux__
TEST_CASE("pbr lease: the wall round its threads leaves its own folders and its own downloads", "[pbr-service][lease]") {
  std::string why;
  if (paperboat::ReadOnlyProject::mechanism(&why).empty()) SKIP(why);
  const pbrd::Service service("test");
  TempDir project, work, theirs;
  std::ofstream(project.path / "a") << "mine";
  std::ofstream(theirs.path / "a") << "theirs";
  pbrd::Opening mine, other;
  mine.door.folders = {{{.id = "project", .dir = project.path, .write = false}, ""}, {{.id = "work", .dir = work.path, .write = true}, ""}};
  for (const auto& f : mine.door.folders) mine.held.push_back(paperboat::posix::hold_folder(f.root.dir.string()));
  service.prepare(mine.door);
  service.prepare(other.door);
  const fs::path own = mine.door.downloads, another = other.door.downloads, apps = own.parent_path() / "app.pbr";
  REQUIRE(fs::is_directory(own));
  REQUIRE(fs::is_directory(another));
  REQUIRE(own != another);
  for (const fs::path& p : {own / "x.pbr", another / "x.pbr", apps}) std::ofstream(p) << "x";

  bool held = false;
  std::map<std::string, int> refused, reached;  // by path, what open() said
  std::thread([&] {  // as the thread that answers a lease is
    const pbrd::Reach reach = pbrd::reach_of(mine);
    held = paperboat::confine_self(reach.write, reach.read);
    const auto open = [](const fs::path& p, int how) {
      const int fd = ::open(p.c_str(), how | O_CLOEXEC, 0600);
      const int said = fd < 0 ? errno : 0;
      if (fd >= 0) ::close(fd);
      return said;
    };
    for (const fs::path& p : {another / "x.pbr", another, apps, own.parent_path(), theirs.path / "a", fs::path("/etc/passwd"), fs::path("/etc"),
                              fs::path("/usr"), fs::path("/proc/self/environ")})
      refused[p.string()] = open(p, O_RDONLY);
    for (const fs::path& p : {project.path / "a", another / "new.pbr"}) refused[p.string()] = open(p, O_WRONLY | O_CREAT);
    for (const fs::path& p : {own / "x.pbr", project.path / "a", fs::path("/dev/urandom")}) reached[p.string()] = open(p, O_RDONLY);
    for (const fs::path& p : {own / "new.pbr", work.path / "new.pbr"}) reached[p.string()] = open(p, O_WRONLY | O_CREAT);
  })
      .join();
  for (const int fd : mine.held) ::close(fd);
  std::error_code ec;
  for (const fs::path& p : {own, another, apps}) fs::remove_all(p, ec);
  REQUIRE(held);
  for (const auto& [path, said] : refused) {
    INFO(path);
    CHECK(said == EACCES);
  }
  for (const auto& [path, said] : reached) {
    INFO(path);
    CHECK(said == 0);
  }
}

TEST_CASE("pbr lease: a folder is held by its own name, with no link in it", "[pbr-service][lease]") {
  TempDir at;
  fs::create_directories(at.path / "a/b");
  const int fd = paperboat::posix::hold_folder((at.path / "a/b").string());
  CHECK(fd >= 0);
  if (fd >= 0) ::close(fd);
  fs::create_directory_symlink("a", at.path / "link");
  fs::create_directory_symlink("b", at.path / "a/link");
  for (const char* name : {"link/b", "a/link", "a/b/", "a/../a/b", "a/none"}) {
    INFO(name);
    CHECK(paperboat::posix::hold_folder((at.path / name).string()) == -1);
  }
}
#endif

namespace {

const fs::path kBin = PAPERBOAT_BIN_DIR;

bool alive(int pid) { return ::kill(pid, 0) == 0; }

// A paperboatd of the test's own, with a runtime that is a shell.
struct Daemon {
  TempDir dir;
  fs::path sock = dir.path / "run/control.sock", pbr_sock = dir.path / "run/pbr.sock";
  int pid = -1;

  explicit Daemon(const std::vector<std::pair<std::string, std::string>>& env = {}) {
    fs::create_directories(sock.parent_path());
    fs::create_directories(dir.path / "home/runtimes");
    std::ofstream(dir.path / "home/runtimes/waits.runtime.toml")
        << "name = \"waits\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[native]\nrequires = \"sh\"\n";
    std::vector<std::pair<std::string, std::string>> with = {
        {"PAPERBOAT_HOME", (dir.path / "home").string()}, {"PAPERBOAT_BACKENDS", "native"}, {"PAPERBOAT_PBR", "/elsewhere.sock"}};
    with.insert(with.end(), env.begin(), env.end());
    pid = paperboat::ProcessRunner::run_detached(
        {(kBin / "paperboatd").string(), "--socket", sock.string(), "--state", (dir.path / "state").string(), "--idle-exit", "0"}, {}, with,
        dir.path / "daemon.log");
    REQUIRE(pid > 0);
    REQUIRE(eventually([&] { return over(pbr_sock, "GET", "hello").status == 200; }));
  }
  ~Daemon() {
    if (pid <= 0 || !alive(pid)) return;
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
  }
  static bool eventually(const std::function<bool()>& is) {
    for (int i = 0; i < 150; ++i, std::this_thread::sleep_for(100ms))
      if (is()) return true;
    return is();
  }
  // -1: nobody answers there
  static Answer over(const fs::path& socket, const std::string& method, const std::string& route, const std::string& body = {},
                     const Query& query = {}, const std::map<std::string, std::string>& headers = {}) {
    httplib::Client http(socket.string());
    http.set_address_family(AF_UNIX);
    http.set_read_timeout(30s);
    httplib::Request q;
    q.method = method;
    q.path = "/pbr/0/" + route;
    if (!query.empty()) q.path += "?" + httplib::detail::params_to_query_str(httplib::Params(query.begin(), query.end()));
    q.body = body;
    q.set_header("Paperboat-Pbr", "0");
    q.set_header("Content-Type", route.ends_with("/rows") ? "text/csv" : "application/json");
    for (const auto& [k, v] : headers) q.set_header(k, v);
    const auto got = http.send(q);
    return got ? Answer{got->status, got->body} : Answer{-1, httplib::to_string(got.error())};
  }
  Caller at(const fs::path& socket) const {
    return {[socket](const std::string& method, const std::string& route, const std::string& body, const Query& query,
                     const std::map<std::string, std::string>& headers) { return over(socket, method, route, body, query, headers); }};
  }
  std::string log() const { return slurp(dir.path / "daemon.log"); }
  // Where the leases' downloads are made, a folder for each.
  std::ptrdiff_t downloads() const {
    std::error_code ec;
    return std::distance(fs::directory_iterator(dir.path / "home/cache/pbr/exports", ec), fs::directory_iterator());
  }
  int helper() const {
    const auto found = paperboat::ProcessRunner::run_sync({"pgrep", "-P", std::to_string(pid), "-f", "paperboat-pbr"}, {}, {}, 10s);
    return std::atoi(found.stdout_text.c_str());
  }
};

// A lease of that runtime, on a folder of its own: what its shell has in PAPERBOAT_PBR, and what is there.
struct Session {
  TempDir project, work;
  std::unique_ptr<paperboat::ControlClient> client;
  std::string id, env;

  // `named`: how the project is asked for, when not by its own name
  Session(const Daemon& d, bool readonly, bool with_project = true, const fs::path& named = {}) : client(std::make_unique<paperboat::ControlClient>(d.sock, false)) {
    json ask = {{"runtime", "waits"}, {"mode", "exec"}, {"work", work.path.string()}, {"readonly", readonly}, {"command", {"sh", "-c", "printf '%s' \"$PAPERBOAT_PBR\" > pbr.tmp; mv pbr.tmp pbr; exec sleep 300"}}};
    if (with_project) ask["project"] = (named.empty() ? project.path : named).string();
    id = client->call("acquire", ask)["id"];
    INFO(d.log());
    REQUIRE(Daemon::eventually([&] { return fs::exists(work.path / "pbr"); }));
    env = slurp(work.path / "pbr");
  }
  void release() { client->call("release", {{"lease", id}}); }
};

}  // namespace

TEST_CASE("pbr lease: paperboatd gives a session's project and work folder a socket", "[pbr-service][lease]") {
  Daemon d;
  Session s(d, false);
  const fs::path socket = s.env;
  REQUIRE(socket.filename() == "pbr.sock");
  REQUIRE(fs::is_socket(socket));
  CHECK(fs::status(socket).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
  const Caller r = d.at(socket), app = d.at(d.pbr_sock);

  CHECK(r.ok("GET", "hello")["roots"] == json::array({{{"root", "project"}, {"dir", s.project.path.string()}, {"write", true}, {"readonly_paths", json::array()}},
                                                      {{"root", "work"}, {"dir", s.work.path.string()}, {"write", true}, {"readonly_paths", json::array()}}}));
  r.save("runs/first.pbr");
  CHECK(pbr::Results::open(s.project.path / "runs/first.pbr").signals.size() == 1);
  r.save("kept.pbr", {{"root", "work"}});
  CHECK(fs::exists(s.work.path / "kept.pbr"));

  // what an app has open is not the session's, nor is a folder it names
  TempDir theirs;
  app_file(theirs.path / "theirs.pbr");
  const std::string rid = app.ok("POST", "roots", json{{"dir", theirs.path.string()}, {"write", true}}.dump())["root"];
  CHECK(app.call("GET", "head", {}, {{"root", rid}, {"path", "theirs.pbr"}}).status == 200);
  CHECK(r.call("GET", "head", {}, {{"root", rid}, {"path", "theirs.pbr"}}).status == 403);
  CHECK(r.call("POST", "roots", json{{"dir", theirs.path.string()}}.dump()).status == 403);

  // a session that keeps its connections open keeps nobody else out
  std::vector<int> held;
  for (int i = 0; i < 40; ++i) {
    sockaddr_un to{};
    to.sun_family = AF_UNIX;
    std::snprintf(to.sun_path, sizeof to.sun_path, "%s", socket.c_str());
    held.push_back(::socket(AF_UNIX, SOCK_STREAM, 0));
    REQUIRE(::connect(held.back(), reinterpret_cast<sockaddr*>(&to), sizeof to) == 0);
  }
  CHECK(app.call("GET", "hello").status == 200);
  for (const int fd : held) ::close(fd);

  // nor do its large bodies: those that come at once are held to a limit together, whatever is sent of them
  const auto announce = [&](const std::string& head) {
    sockaddr_un to{};
    to.sun_family = AF_UNIX;
    std::snprintf(to.sun_path, sizeof to.sun_path, "%s", socket.c_str());
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    REQUIRE(::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0);
    const std::string text = head + "Host: paperboat\r\nPaperboat-Pbr: 0\r\nContent-Length: 67108864\r\n\r\n";
    REQUIRE(::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()));
    return fd;
  };
  REQUIRE(Daemon::eventually([&] { return r.call("GET", "hello").status == 200; }));
  // One that comes while another request is being answered is turned away, and one of which nothing comes is given up
  // after some seconds: either is announced again, so that two are held when the third is asked.
  const auto both = [&] {
    for (int& fd : held) {
      pollfd answered{fd, POLLIN, 0};
      if (::poll(&answered, 1, 0) == 0) continue;
      ::close(fd);
      fd = announce("POST /pbr/0/write HTTP/1.1\r\n");
    }
  };
  held = {announce("POST /pbr/0/write HTTP/1.1\r\n"), announce("POST /pbr/0/write HTTP/1.1\r\n")};
  CHECK(Daemon::eventually([&] {
    both();
    const Answer full = r.call("POST", "write", "{}");
    return full.status == 413 && full.parsed()["error"]["code"] == "limit";
  }));
  CHECK(r.call("GET", "hello").status == 200);
  CHECK(app.call("POST", "write", "{}", {{"root", rid}}).status == 422);
  for (const int fd : held) ::close(fd);
  CHECK(Daemon::eventually([&] { return r.call("POST", "write", "{}").status == 422; }));
  for (const char* method : {"GET", "HEAD"}) {  // which have no body to wait for
    const int fd = announce(std::string(method) + " /pbr/0/hello HTTP/1.1\r\n");
    std::string said(12, ' ');
    CHECK(::read(fd, said.data(), said.size()) == 12);
    CHECK(said == "HTTP/1.1 400");
    ::close(fd);
  }

  // a helper started again serves the same socket
  REQUIRE(Daemon::eventually([&] { return r.call("GET", "hello").status == 200; }));
  const int first = d.helper();
  REQUIRE(first > 0);
  ::kill(first, SIGKILL);
  REQUIRE(Daemon::eventually([&] { return d.helper() > 0 && d.helper() != first; }));
  INFO(d.log());
  REQUIRE(Daemon::eventually([&] { return r.call("GET", "hello").status == 200; }));
  r.save("second.pbr");
  CHECK(fs::exists(s.project.path / "second.pbr"));

  const std::string unfinished = r.start("half.pbr");
  CHECK(d.downloads() == 1);
  s.release();
  CHECK(Daemon::eventually([&] { return r.call("GET", "hello").status == -1; }));
  CHECK(Daemon::eventually([&] { return d.downloads() == 0; }));
  CHECK(fs::is_directory(s.project.path / ".half.pbr.writing"));  // stopped, and still to be read
}

TEST_CASE("pbr lease: a session without a folder has no socket, and is told of none", "[pbr-service][lease]") {
  Daemon d;
  const Session s(d, false, false);
  CHECK(s.env.empty());
}

#ifdef __linux__
TEST_CASE("pbr lease: a read-only session's socket reads its folder, and writes only its work folder", "[pbr-service][lease]") {
  std::string why;
  if (paperboat::ReadOnlyProject::mechanism(&why).empty()) SKIP(why);
  const std::string zone = "Asia/Kathmandu";
  Daemon d({{"TZ", zone}});
  Session s(d, true);
  app_file(s.project.path / "run.pbr", "Mine");
  const Caller r = d.at(s.env);
  CHECK(r.ok("GET", "hello")["roots"][0]["write"] == false);
  CHECK(r.ok("GET", "head", {}, {{"path", "run.pbr"}})["title"] == "Mine");
  CHECK(r.saving("new.pbr") == 403);
  CHECK(r.call("PATCH", "file", R"({"app":"session","title":"Changed"})", {{"path", "run.pbr"}}).status == 403);
  r.save("new.pbr", {{"root", "work"}});
  CHECK(std::distance(fs::directory_iterator(s.project.path), fs::directory_iterator()) == 1);
  CHECK(pbr::Container::open(s.project.path / "run.pbr").manifest.string_or("title") == "Mine");

  // what it needs of the computer's own it has without reaching it: whose name a mark says, and what the clock here says
  r.ok("PATCH", "file", R"({"app":"session","title":"Renamed"})", {{"root", "work"}, {"path", "new.pbr"}});
  CHECK(r.ok("GET", "edits", {}, {{"root", "work"}, {"path", "new.pbr"}}).dump().find(pbr::this_person()) != std::string::npos);
  const json named = r.ok("POST", "write", json{{"kind", "results"}, {"manifest", manifest()}, {"name", "Run"}, {"dir", "runs"}}.dump(), {{"root", "work"}});
  if (fs::exists("/usr/share/zoneinfo/" + zone)) CHECK(named["path"] == "runs/Run 2026-12-09 20-27.pbr");
  // and its downloads are made: a part of a run, as a file of its own
  const Answer part = r.call("GET", "export", {}, {{"root", "work"}, {"path", "new.pbr"}, {"as", "pbr"}, {"signals", "x"}});
  INFO(part.body.substr(0, 200));
  CHECK(part.status == 200);
  CHECK(part.body.starts_with("PK"));

  // the folder is the one it was given, whatever comes to stand at its name
  TempDir other;
  app_file(other.path / "run.pbr", "Other");
  const fs::path aside = s.project.path.string() + ".aside";
  fs::rename(s.project.path, aside);
  fs::create_directory_symlink(other.path, s.project.path);
  const Answer got = r.call("GET", "head", {}, {{"path", "run.pbr"}});
  CHECK(got.status != 200);
  CHECK(got.body.find("Other") == std::string::npos);
  fs::remove(s.project.path);
  fs::rename(aside, s.project.path);
  CHECK(r.ok("GET", "head", {}, {{"path", "run.pbr"}})["title"] == "Mine");
}

TEST_CASE("pbr lease: a session in a folder whose name is not UTF-8 starts, without a socket", "[pbr-service][lease]") {
  Daemon d;
  TempDir at;
  fs::create_directory(at.path / "caf\xe9");
  fs::create_directory_symlink("caf\xe9", at.path / "cafe");
  const Session s(d, false, true, at.path / "cafe");
  CHECK(s.env.empty());
}
#endif
