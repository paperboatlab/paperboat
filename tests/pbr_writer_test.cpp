// paperboat::pbr::ServiceWriter against a paperboat-pbr of the test's own: a run written through the service is the
// library's own bytes, for each write case of the conformance fixtures and for a run as an app makes one.
#include <paperboat/pbr/service_writer.hpp>
#include <paperboat/process.hpp>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <system_error>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <sys/socket.h>
#include <sys/wait.h>

#include "pbr_cases.hpp"

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using json = nlohmann::json;
using pbr_cases::ojson;
using namespace std::chrono_literals;

namespace {

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

struct TempDir {
  fs::path path = fs::temp_directory_path() / ("pbrw-test-" + std::to_string(std::random_device{}()));
  TempDir() { fs::create_directories(path); }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

// The service, with a home of its own and a folder it writes in.
struct Service {
  TempDir dir;
  fs::path home = dir.path / "home", hub = dir.path / "hub", socket = dir.path / "pbr.sock";
  int pid = -1;
  // `from`: a program that starts it, given as its last arguments
  explicit Service(std::vector<std::string> from = {}) {
    fs::create_directories(hub);
    for (const std::string& arg : {(fs::path(PAPERBOAT_BIN_DIR) / "paperboat-pbr").string(), std::string("--socket"), socket.string()}) from.push_back(arg);
    pid = paperboat::ProcessRunner::run_detached(from, {}, {{"PAPERBOAT_HOME", home.string()}}, dir.path / "pbr.log");
    REQUIRE(pid > 0);
    for (int i = 0; i < 100 && !fs::exists(socket); ++i) std::this_thread::sleep_for(50ms);
    REQUIRE(fs::exists(socket));
  }
  ~Service() { stop(); }
  void stop() {
    if (pid <= 0) return;  // never a kill of 0 or -1, which is every process of the group or the user
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
    pid = 0;
  }
  pbr::Client client() const { return pbr::Client(socket); }
  std::string root() const {
    const json body = {{"dir", hub.string()}, {"write", true}};
    return json::parse(client().take({"POST", "roots", {}, {}, body.dump()})).at("root");
  }
  fs::path kept(const std::string& path) const { return home / "cache/pbr/spool/app" / path; }
};

// Every part's bytes and the manifest's, of either form.
std::map<std::string, std::string> parts_of(const fs::path& file) {
  const auto c = pbr::Container::open(file);
  std::map<std::string, std::string> out = {{"manifest.toml", c.read("manifest.toml")}};
  for (const auto& [path, part] : c.parts) out[path] = c.read(path);
  return out;
}

void same(const std::map<std::string, std::string>& got, const std::map<std::string, std::string>& want) {
  std::vector<std::string> names, wanted;
  for (const auto& [name, data] : got) names.push_back(name);
  for (const auto& [name, data] : want) wanted.push_back(name);
  REQUIRE(names == wanted);
  for (const auto& [name, data] : want) {
    INFO(name);
    if (data.size() < 100000) CHECK(got.at(name) == data);
    else CHECK((got.at(name) == data));  // no two megabytes in a message
  }
}

pbr::Value table_of(std::initializer_list<std::pair<const char*, pbr::Value>> keys) {
  pbr::Value t;
  for (const auto& [key, value] : keys) t.set(key, value);
  return t;
}

// What an app gives a run before it goes.
pbr::Value begun() {
  using V = pbr::Value;
  return table_of({{"title", V("Motor step")},
                   {"created", V::datetime("2026-12-09T14:42:09Z")},
                   {"origin", table_of({{"app", V("app")}, {"app_version", V("1.2.3")}})},
                   {"source", V::array({table_of({{"path", V("motor.pbflow")}, {"role", V("flow")}})})},
                   {"results", table_of({{"run", table_of({{"id", V("r1")},
                                                           {"status", V("running")},
                                                           {"started", V::datetime("2026-12-09T14:42:09Z")},
                                                           {"start", V(std::int64_t{0})}})},
                                         {"solver", table_of({{"name", V("cvode")}, {"token", V("ghp_" + std::string(36, 'a'))}, {"rtol", V(1e-6)}})}})}});
}

// A run as an app writes it: sources, tables that begin on the way, rows by the thousand, and a last word on it all.
void run(pbr::RunWriter& w) {
  using V = pbr::Value;
  w.source("motor.pbflow", "flow = 1\n", "sources/motor.pbflow", "flow");
  w.manifest().get_or_add("source", V::array()).push_back(table_of({{"path", V("motor.pst")}, {"role", V("station")}}));
  w.source("motor.pst/main.cpp", "int main() {}\n", {}, "station");
  w.source("motor.pst/key.txt", "-----BEGIN PRIVATE KEY-----\nabc\n-----END PRIVATE KEY-----\n", {}, "station");
  w.source("motor.pst/module.wasm", std::string("\0asm\xff\xfe", 6), {}, "station");
  w.source("flow.psf", R"({"nodes": [{"id": "said", "params": {"value": "password=hunter2-hunter2"}}]})", {}, "flow");
  w.add("extensions/app/run.json", "{\"graph\": {\"password\": \"hunter2-hunter2\", \"k\": 2.50}}\n", "application/json", "extension");
  w.append("extensions/app/notes.txt", "one, password=hunter2-hunter2\n");
  w.parameters({{.kind = "setting", .name = "stop", .value = 10.0},
                {.kind = "setting", .name = "steps", .value = std::int64_t{7}, .unit = "1"},
                {.kind = "prop", .name = "on", .value = true},
                {.kind = "prop", .name = "none"},
                {.kind = "prop", .name = "worst", .value = -std::numeric_limits<double>::infinity()},
                {.kind = "prop", .name = "password", .value = "hunter2-hunter2"},
                {.kind = "prop", .name = "label", .value = "a \"b\", c\n"}});

  V& signals = w.manifest().find("results")->get_or_add("signal", V::array());
  signals.push_back(table_of({{"id", V("w")}, {"table", V("main")}, {"unit", V("rad/s")}}));
  signals.push_back(table_of({{"id", V("pos")}, {"table", V("main")}, {"shape", V::array({V(std::int64_t{2})})}}));
  signals.push_back(table_of({{"id", V("n")}, {"table", V("main")}, {"type", V("i64")}}));
  signals.push_back(table_of({{"id", V("held")}, {"table", V("main")}, {"type", V("bool")}}));
  auto& main = w.open_table("main", {"t", "w", "pos[1]", "pos[2]", "n", "held", "extra"});
  const double nan = std::numeric_limits<double>::quiet_NaN();
  main.append({0.0, 0.1, -0.0, nan, std::int64_t{1} << 62, true, 1e-300});
  main.append({std::int64_t{1}, {}, 1.0, {}, {}, {}, std::int64_t{3}});  // a whole number is an f64's too
  CHECK_THROWS_AS(main.append({2.0, "text", 1.0, 1.0, std::int64_t{1}, true, 1.0}), pbr::Error);  // and leaves nothing
  CHECK_THROWS_AS(main.append({2.0, 1.0}), pbr::Error);
  main.flush();
  CHECK(main.rows() == 2);
  w.log({{.wall = "2026-12-09T14:42:10.5Z", .t = 0.5, .level = "info", .source = "motor", .text = "token=ghp_" + std::string(36, 'b')}});
  w.events({{.t = 0.5, .kind = "state", .name = "motor", .value = "running"}});
  for (int i = 0; i < 70000; ++i) {  // more than one batch holds
    pbr::Datum held;
    if (i % 3) held = i % 2 == 0;
    main.append({2.0 + i * 1e-3, i / 7.0, i * 1.5, {}, std::int64_t{i}, held, nan});
  }

  signals.push_back(table_of({{"id", V("mode")}, {"table", V("modes")}, {"type", V("text")}}));
  auto& modes = w.open_table("modes", {"t", "mode"});
  modes.append({0.0, "password=hunter2-hunter2"});
  modes.append({0.0, "password=hunter2-hunter2"});
  modes.append({1.5, "a, \"b\"\nc"});
  modes.append({2.5, {}});
  modes.append({3.5, ""});
  w.table("whole", {{"t", {0.0, 1.0}}, {"flag", {true, {}}}, {"word", {"x", "y"}}});
  w.append("extensions/app/notes.txt", "two\n");

  // what is known at the end: a unit, the file a block read, which changed on the way, the run's end, a table with no rows
  signals.items().back().set("unit", "1");
  V& sources = *w.manifest().find("source");
  const std::string one(64, '1'), other(64, '2');
  sources.push_back(table_of({{"path", V("in.csv")}, {"role", V("data")}, {"bytes", V(std::int64_t{3})}, {"sha256", V("sha256:" + one)}}));
  sources.push_back(table_of({{"path", V("in.csv")}, {"role", V("data")}, {"bytes", V(std::int64_t{4})}, {"sha256", V("sha256:" + other)}}));
  V& section = *w.manifest().find("results");
  section.find("table")->push_back(table_of({{"id", V("late")}, {"kind", V("variable")}}));
  signals.push_back(table_of({{"id", V("never")}, {"table", V("late")}}));
  section.set("guaranteed", V(true));
  section.find("run")->set("status", "finished");
  section.find("run")->set("finished", V::datetime("2026-12-09T14:43:09Z"));
  section.find("run")->set("stop", 72.0);
  w.manifest().get_or_add("extensions", V::table()).get_or_add("app", V::table()).set("note", "password=hunter2-hunter2");
  w.events({{.t = 72.0, .kind = "stop", .name = "r1", .value = "done"}, {.t = {}, .kind = "monitor", .signal = "w"}});
  w.log({});
}

}  // namespace

TEST_CASE("pbr writer: a write case through the service is the fixture's bytes, kept and in a folder", "[pbr-writer]") {
  const Service service;
  const std::string root = service.root();
  int n = 0;
  for (const auto& e : fs::directory_iterator(fs::path(PBR_FIXTURES) / "write")) {
    const fs::path input = e.path() / "input.json";
    if (!fs::exists(input)) continue;
    const ojson given = ojson::parse(slurp(input));
    if (!given.contains("tables")) continue;  // an edit, or no results
    const std::string name = e.path().filename().string();
    INFO(name);
    const auto want = parts_of(e.path() / "folder");
    {
      pbr::ServiceWriter w(service.client(), {.spool = "app", .path = name + ".pbr", .keep = 100}, pbr_cases::from_json(given["manifest"]));
      pbr_cases::fill(w, given);
      w.close(pbr::Form::folder);
      CHECK(fs::is_directory(service.kept(w.path())));
      same(parts_of(service.kept(w.path())), want);
    }
    {
      pbr::ServiceWriter w(service.client(), {.root = root, .path = name + ".pbr"}, pbr_cases::from_json(given["manifest"]));
      pbr_cases::fill(w, given);
      w.close();
      CHECK(fs::is_regular_file(service.hub / w.path()));
      same(parts_of(service.hub / w.path()), want);
    }
    ++n;
  }
  CHECK(n >= 10);
}

TEST_CASE("pbr writer: an app's run is the same bytes alone and through the service", "[pbr-writer]") {
  const Service service;
  pbr::ResultsWriter alone(service.dir.path / "alone.pbr", begun());
  run(alone);
  alone.close(pbr::Form::folder);
  pbr::ServiceWriter w(service.client(), {.spool = "app", .name = "motor-step", .keep = 3, .group = "motor"}, begun());
  CHECK(fs::is_directory(service.kept(w.path()).parent_path() / ("." + fs::path(w.path()).filename().string() + ".writing")));
  run(w);
  w.close(pbr::Form::folder);
  const auto want = parts_of(service.dir.path / "alone.pbr");
  same(parts_of(service.kept(w.path())), want);

  // and what the writers leave out of it
  CHECK(want.at("manifest.toml").find("ghp_") == std::string::npos);
  CHECK(want.at("log.csv").find("ghp_") == std::string::npos);
  for (const auto& [part, data] : want) {
    INFO(part);
    CHECK(data.find("hunter2") == std::string::npos);
  }
  CHECK(want.at("extensions/app/run.json") == "{\"graph\": {\"password\": \"[removed]\", \"k\": 2.50}}\n");
  CHECK_FALSE(want.contains("sources/motor/key.txt"));
  CHECK_FALSE(want.contains("sources/flow.psf"));
  CHECK(want.at("log.csv").ends_with(",7 secrets removed\n"));
}

TEST_CASE("pbr writer: a run that stops leaves the same alone and through the service", "[pbr-writer]") {
  const Service service;
  const auto stops = [](pbr::RunWriter& w) {
    using V = pbr::Value;
    w.source("motor.pbflow", "flow = 1\n", {}, "flow");
    // known after the start, and before the first table
    w.manifest().get_or_add("seed", V::array()).push_back(table_of({{"path", V("noise.seed")}, {"value", V(std::int64_t{7})}}));
    w.manifest().find("source")->push_back(table_of({{"path", V("in.csv")}, {"role", V("data")}, {"bytes", V(std::int64_t{3})}}));
    w.manifest().find("results")->get_or_add("signal", V::array()).push_back(table_of({{"id", V("x")}, {"table", V("main")}, {"unit", V("m")}}));
    auto& rows = w.open_table("main", {"t", "x"});
    for (int i = 0; i < 3; ++i) rows.append({i * 0.5, 1.0 * i});
    rows.flush();
    rows.append({9.0, 9.0});
  };
  {
    pbr::ResultsWriter alone(service.dir.path / "alone.pbr", begun());
    stops(alone);
    pbr::ServiceWriter w(service.client(), {.spool = "app", .path = "run.pbr", .keep = 3}, begun());
    stops(w);
  }
  const auto left = parts_of(service.kept(".run.pbr.writing"));
  CHECK(left.at("manifest.toml").find("noise.seed") != std::string::npos);
  // the row that was not flushed is the library's to write as it ends, and not the service's
  auto alone = parts_of(service.dir.path / ".alone.pbr.writing");
  CHECK(alone.at("tables/main.csv").starts_with(left.at("tables/main.csv")));
  CHECK(pbr::Results::open(service.kept(".run.pbr.writing")).columns("main").at(0).values.size() == 3);
  alone["tables/main.csv"] = left.at("tables/main.csv");
  same(left, alone);
}

TEST_CASE("pbr writer: a file is named in the folder, and one that is given up is gone", "[pbr-writer]") {
  const Service service;
  const std::string root = service.root();
  {
    pbr::ServiceWriter w(service.client(), {.root = root, .name = "motor-step", .automatic = true}, begun());
    CHECK(w.path().starts_with("runs/motor-step "));
    w.close();
    CHECK(pbr::Results::open(service.hub / w.path()).manifest().at("origin").string_or("saved") == "auto");
  }
  {
    pbr::ServiceWriter w(service.client(), {.root = root, .path = "gone.pbr"}, begun());
    w.open_table("main", {"t", "x"}).append({0.0, 1.0});
    w.abort();
    w.abort();
    CHECK_THROWS_AS(w.events({}), pbr::ServiceError);
  }
  CHECK_FALSE(fs::exists(service.hub / ".gone.pbr.writing"));
  {
    pbr::ServiceWriter w(service.client(), {.root = root, .path = "left.pbr"}, begun());
    auto& rows = w.open_table("main", {"t", "x"});
    rows.append({0.0, 1.0});
    rows.flush();
    rows.append({1.0, 1.0});
  }
  const auto left = pbr::Results::open(service.hub / ".left.pbr.writing");
  CHECK(left.columns("main").at(0).values.size() == 1);
}

TEST_CASE("pbr writer: what the service can't be told is an error, not another value", "[pbr-writer]") {
  Service service;
  const std::string root = service.root();
  using V = pbr::Value;
  const auto refused = [&](const char* key, V value) {
    V m = begun();
    m.set(key, std::move(value));
    INFO(key);
    CHECK_THROWS_AS(pbr::ServiceWriter(service.client(), {.root = root, .path = "no.pbr"}, m), pbr::Error);
    CHECK_FALSE(fs::exists(service.hub / ".no.pbr.writing"));
  };
  refused("kind", "note");
  refused("kind_version", "1.0");
  refused("created", "2026-12-09T14:42:09Z");             // text, not a time
  refused("due", V::datetime("2026-12-09T14:42:09Z"));    // a time where the container has none
  refused("extensions", table_of({{"app", table_of({{"x", V(std::numeric_limits<double>::infinity())}})}}));

  pbr::ServiceWriter w(service.client(), {.root = root, .path = "run.pbr"}, begun());
  w.manifest().find("results")->find("table")->push_back(table_of({{"id", V("main")}, {"part", V("tables/other.csv")}}));
  CHECK_THROWS_AS(w.open_table("main", {"t", "x"}), pbr::Error);
  CHECK_THROWS_AS(w.open_table("second", {"x", "t"}), pbr::Error);
  CHECK_THROWS_AS(w.add("picture.png", "\x89PNG\xff", "image/png"), pbr::ServiceError);
  CHECK_THROWS_AS(w.source("../out", "x"), pbr::ServiceError);
  CHECK(w.manifest().at("source").size() == 1);           // and it is not among the run's
  CHECK_THROWS_AS(w.close(pbr::Form::folder), pbr::Error);  // a file of a folder is a zip
  CHECK_THROWS_AS(pbr::ServiceWriter(service.client(), {.root = root, .path = "run.pbr"}, begun()), pbr::ServiceError);  // it is being written
  service.stop();
  CHECK_THROWS_AS(w.close(), pbr::Error);
}

TEST_CASE("pbr writer: a run does not wait for the service to take its rows, and hears later what went wrong", "[pbr-writer]") {
  // a service that takes no rows until it is told to
  TempDir dir;
  const fs::path socket = dir.path / "pbr.sock";
  std::mutex mutex;
  std::condition_variable told;
  bool take = false, refuse = false;
  std::vector<std::string> took;
  httplib::Server server;
  server.set_address_family(AF_UNIX);
  server.Post("/pbr/0/write", [](const httplib::Request&, httplib::Response& res) {
    res.set_content(R"({"id":"w1","path":"a.pbr","root":"r"})", "application/json");
  });
  server.Post("/pbr/0/write/w1/(.*)", [&](const httplib::Request& req, httplib::Response& res) {
    std::unique_lock lock(mutex);
    told.wait(lock, [&] { return take; });
    const std::string what = req.matches[1];
    took.push_back(what == "results/rows" ? json::parse(req.body.substr(0, req.body.find('\n')))["rows"].dump() : what);
    if (refuse && what == "results/rows") res.status = 507;
    res.set_content(res.status == 507 ? R"({"error":{"code":"internal","message":"the disk is full"}})" : "{}", "application/json");
  });
  const auto until = [&](bool taken, bool refused) {
    const std::lock_guard lock(mutex);
    take = taken, refuse = refused;
    told.notify_all();
  };
  std::thread serving([&] { server.listen(socket.string(), 80); });
  server.wait_until_ready();
  const auto feed = [](pbr::ServiceWriter& w) {
    auto& rows = w.open_table("main", {"t", "x"});
    for (int n = 1; n <= 3; ++n) {
      for (int i = 0; i < n; ++i) rows.append({n + i * 0.1, 1.0});
      rows.flush();
    }
  };
  {
    pbr::ServiceWriter w(pbr::Client(socket), {.root = "r", .path = "a.pbr"}, begun());
    feed(w);  // it is back, and nothing has been taken
    {
      const std::lock_guard lock(mutex);
      CHECK(took.empty());
    }
    until(true, false);
    w.close();
    CHECK(took == std::vector<std::string>{"results/table", "1", "2", "3", "finish"});  // in their order
  }
  took.clear();
  {
    until(false, false);
    pbr::ServiceWriter w(pbr::Client(socket), {.root = "r", .path = "a.pbr"}, begun());
    feed(w);
    until(true, true);
    std::string why;
    try {
      w.close();
    } catch (const pbr::ServiceError& e) {
      why = e.what();
    }
    CHECK(why == "the disk is full");
    CHECK_THROWS_AS(w.events({}), pbr::ServiceError);
    CHECK(took == std::vector<std::string>{"results/table", "1"});  // none after the one that was not taken
  }
  server.stop();
  serving.join();
}

TEST_CASE("pbr writer: a disk that takes no more ends the run's file, and says so of the file", "[pbr-writer]") {
  // files of 64 KiB at most stand in for a full disk
  const Service service({"/bin/sh", "-c", "trap '' XFSZ; ulimit -f 64 || exit 1; [ \"$(ulimit -f)\" = 64 ] || exit 1; exec \"$@\"", "sh"});
  pbr::ServiceWriter w(service.client(), {.spool = "app", .path = "run.pbr", .keep = 3}, begun());
  auto& rows = w.open_table("main", {"t", "x"});
  std::string why;
  try {
    for (int n = 0; n < 20000; ++n) {
      rows.append({n * 1e-3, n / 7.0});
      if (n % 1000 == 999) rows.flush();
    }
    w.close(pbr::Form::folder);
  } catch (const pbr::ServiceError& e) {
    why = e.code + " " + e.what();
  }
  CHECK(why == "io run.pbr: " + std::generic_category().message(EFBIG));
  CHECK_FALSE(fs::exists(service.kept("run.pbr")));
  CHECK(pbr::Results::open(service.kept(".run.pbr.writing")).columns("main").at(0).values.size() > 1000);
}

TEST_CASE("pbr writer: a run that makes nothing says that it is still there, until it ends", "[pbr-writer]") {
  // a service that counts
  TempDir dir;
  const fs::path socket = dir.path / "pbr.sock";
  std::atomic<int> alive = 0, finished = 0;
  httplib::Server server;
  server.set_address_family(AF_UNIX);
  server.Post("/pbr/0/write", [](const httplib::Request&, httplib::Response& res) {
    res.set_content(R"({"id":"w1","path":"a.pbr","root":"r"})", "application/json");
  });
  server.Post("/pbr/0/write/w1", [&](const httplib::Request& req, httplib::Response& res) {
    if (req.get_param_value("root") == "r") ++alive;
    res.set_content("{}", "application/json");
  });
  server.Post("/pbr/0/write/w1/finish", [&](const httplib::Request&, httplib::Response& res) {
    ++finished;
    res.set_content("{}", "application/json");
  });
  std::thread serving([&] { server.listen(socket.string(), 80); });
  server.wait_until_ready();
  {
    pbr::ServiceWriter w(pbr::Client(socket), {.root = "r", .path = "a.pbr"}, begun(), 20ms);
    for (int i = 0; i < 500 && alive < 3; ++i) std::this_thread::sleep_for(10ms);
    CHECK(alive >= 3);
    w.close();
    CHECK(finished == 1);
    const int said = alive;
    std::this_thread::sleep_for(100ms);
    CHECK(alive == said);
  }
  server.stop();
  serving.join();
}
