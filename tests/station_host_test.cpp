// paperboat-station (pb#301), run as Simplicial runs it: a station's module served live over the protocol's
// WebSocket and run headless (--run), every number from the module. The test station is Simplicial's own
// (engine/tests/module-station: a tank fed a Number, its level on a Scope), built as a module from the pinned SDK;
// hungry (tests/station-host/hungry) grows past the station's memory; files (tests/station-host/files) reads and
// writes the station's files.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <ixwebsocket/IXWebSocket.h>
#include <nlohmann/json.hpp>

#include <paperboat/codegen/codegen.hpp>
#include <paperboat/pbr/results.hpp>
#include <paperboat/toolkit/descriptor.hpp>
#include <paperboat/toolkit/target.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <stop_token>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include <arpa/inet.h>
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "module_page.hpp"
#include "paperboat/process.hpp"
#include "wasm_bytes.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;
using Catch::Matchers::ContainsSubstring;
using paperboat::ProcessRunner;

namespace {

const fs::path kHost = PAPERBOAT_STATION_BIN;
const fs::path kModule = PAPERBOAT_TEST_STATION_MODULE, kDescriptor = PAPERBOAT_TEST_STATION_DESCRIPTOR;
const fs::path kAbi2 = PAPERBOAT_TEST_ABI2_MODULE, kAbi2Descriptor = PAPERBOAT_TEST_ABI2_DESCRIPTOR;
const fs::path kHungry = PAPERBOAT_TEST_HUNGRY_MODULE, kHungryDescriptor = PAPERBOAT_TEST_HUNGRY_DESCRIPTOR;
const fs::path kNan = PAPERBOAT_TEST_NAN_MODULE, kNanDescriptor = PAPERBOAT_TEST_NAN_DESCRIPTOR;
const fs::path kFiles = PAPERBOAT_TEST_FILES_MODULE, kFilesDescriptor = PAPERBOAT_TEST_FILES_DESCRIPTOR;
const fs::path kPageData = PAPERBOAT_TEST_PAGE_DATA_MODULE, kPageDataDescriptor = PAPERBOAT_TEST_PAGE_DATA_DESCRIPTOR;
const fs::path kAbi3 = PAPERBOAT_TEST_ABI3_MODULE, kAbi3Descriptor = PAPERBOAT_TEST_ABI3_DESCRIPTOR;

// A home of the test's own: the precompile cache goes there, never in the user's
fs::path home() {
  static const fs::path h = [] {
    const fs::path p = fs::temp_directory_path() / ("pb-station-host-test-" + std::to_string(::getpid()));
    fs::create_directories(p);
    return p;
  }();
  return h;
}
std::vector<std::pair<std::string, std::string>> env() { return {{"PAPERBOAT_HOME", home().string()}}; }

void write_series(const fs::path& path, const std::vector<double>& times, const std::vector<double>& first,
                  const std::vector<double>& second) {
  REQUIRE(times.size() == first.size());
  REQUIRE(times.size() == second.size());
  paperboat::pbr::Value manifest;
  paperboat::pbr::Value results;
  paperboat::pbr::Value signal;
  signal.set("id", "u");
  signal.set("table", "main");
  signal.set("shape", paperboat::pbr::Value::array({paperboat::pbr::Value(std::int64_t{2})}));
  signal.set("interpolation", "hold");
  results.set("signal", paperboat::pbr::Value::array({signal}));
  manifest.set("results", results);
  paperboat::pbr::ResultsWriter writer(path, manifest);
  const auto column = [](const std::string& id, const std::vector<double>& values) {
    std::vector<paperboat::pbr::Datum> out;
    for (double x : values) out.emplace_back(x);
    return paperboat::pbr::Column{.id = id, .values = std::move(out)};
  };
  writer.table("main", {column("t", times), column("u[1]", first), column("u[2]", second)});
  writer.close(paperboat::pbr::Form::zip);
}

TEST_CASE("station-host PBR fixtures round-trip through the linked SDK reader") {
  const fs::path file = home() / "pbr-fixture.pbr";
  write_series(file, {0, 0, 1}, {1, 2, 3}, {11, 22, 33});
  const paperboat::pbr::Results result = paperboat::pbr::Results::open(file);
  REQUIRE(result.signal("u"));
  const paperboat::pbr::Series series = result.series("u");
  REQUIRE(series.t.size() == 3);
  CHECK(series.t[0] == 0.0);
  CHECK(series.t[1] == 0.0);
  CHECK(series.t[2] == 1.0);
  REQUIRE(series.value.size() == 3);
  CHECK(std::get<double>(series.value[1][0]) == 2.0);
}

// A From series block's params for write_series's signal: two columns, a port each
json from_u(const std::string& file) {
  return {{"file", file}, {"signal", "u"}, {"form", "columns"}, {"columns", "first, second"}};
}

std::vector<json> lines(const std::string& text) {
  std::vector<json> out;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);)
    if (!line.empty()) out.push_back(json::parse(line));
  return out;
}
std::vector<json> of_type(const std::vector<json>& messages, const std::string& type) {
  std::vector<json> out;
  for (const auto& m : messages)
    if (m.value("type", "") == type) out.push_back(m);
  return out;
}

paperboat::ProcessResult headless(const fs::path& module, const fs::path& descriptor, std::vector<std::string> more = {},
                                  const std::vector<std::pair<std::string, std::string>>& vars = {}) {
  std::vector<std::string> args = {kHost.string(), "--module", module.string(), "--descriptor", descriptor.string(), "--run"};
  args.insert(args.end(), more.begin(), more.end());
  auto e = env();
  e.insert(e.end(), vars.begin(), vars.end());
  return ProcessRunner::run_sync(args, {}, e, std::chrono::seconds(60));
}

// The protocol's client, as the page is: every message it got, samples unbatched (a `signals` message's list)
struct Client {
  ix::WebSocket ws;
  std::mutex mutex;
  std::condition_variable got;
  std::vector<json> messages;
  bool open = false;

  explicit Client(int port, const std::string& token = "") {
    ws.setUrl("ws://127.0.0.1:" + std::to_string(port) + "/");
    ws.disableAutomaticReconnection();
    if (!token.empty()) ws.setExtraHeaders({{"X-Paperboat-Station-Token", token}});  // a shared station's
    ws.setOnMessageCallback([this](const ix::WebSocketMessagePtr& m) {
      std::lock_guard lock(mutex);
      if (m->type == ix::WebSocketMessageType::Open) open = true;
      if (m->type == ix::WebSocketMessageType::Message) {
        json j = json::parse(m->str);
        if (j.value("type", "") == "signals")
          for (auto& s : j["list"]) messages.push_back(std::move(s));
        else messages.push_back(std::move(j));
      }
      got.notify_all();
    });
  }
  bool wait_for(const std::string& type, std::chrono::seconds within = std::chrono::seconds(30)) {
    std::unique_lock lock(mutex);
    return got.wait_for(lock, within, [&] {
      for (const auto& m : messages)
        if (m.value("type", "") == type) return true;
      return false;
    });
  }
  std::vector<json> all() {
    std::lock_guard lock(mutex);
    return messages;
  }
};

// A port nothing listens on now, as the system gives one: a fixed one (47600 + the PID's remainder) could be another
// test's, a leftover host's or another program's, and the host then never listened on it (#650)
int free_port() {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  REQUIRE(fd >= 0);
  sockaddr_in at{};
  at.sin_family = AF_INET;
  at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t size = sizeof at;
  const bool bound = ::bind(fd, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0 && ::getsockname(fd, reinterpret_cast<sockaddr*>(&at), &size) == 0;
  const int port = ntohs(at.sin_port);
  ::close(fd);
  REQUIRE(bound);
  return port;
}

// What the host said, for a failure to show: its log
std::string log_of(const fs::path& log) {
  std::ifstream in(log);
  std::stringstream text;
  text << in.rdbuf();
  return text.str().empty() ? "(it said nothing)" : text.str();
}

// A station host on a port of its own, stopped by its PID when the test ends
struct Live {
  int pid = -1;
  int port = 0;
  fs::path log;
  Live(const fs::path& module, const fs::path& descriptor, std::vector<std::pair<std::string, std::string>> more = {}) {
    port = free_port();
    log = home() / ("host-" + std::to_string(port) + ".log");
    auto e = env();
    e.insert(e.end(), more.begin(), more.end());
    pid = ProcessRunner::run_detached({kHost.string(), "--module", module.string(), "--descriptor", descriptor.string(), "--port",
                                       std::to_string(port)},
                                      {}, e, log);
    REQUIRE(pid > 0);
  }
  ~Live() {
    if (pid > 0) ProcessRunner::kill_pid(pid);
  }
  // A client connected once the host listens
  std::unique_ptr<Client> connect(const std::string& token = "") {
    for (int i = 0; i < 150; ++i) {  // 30 s: a busy runner compiles the module first
      auto c = std::make_unique<Client>(port, token);
      c->ws.start();
      {
        std::unique_lock lock(c->mutex);
        if (c->got.wait_for(lock, std::chrono::milliseconds(200), [&] { return c->open; })) return c;
      }
      c->ws.stop();
    }
    FAIL("paperboat-station never listened on " << port << (::kill(pid, 0) == 0 ? " (still running)" : " (it has ended)") << ", and said:\n"
                                                << log_of(log));
    return nullptr;
  }
};

}  // namespace

TEST_CASE("a flow of a station served from its module is written for a board, the station's objects left out") {
  namespace station = paperboat::station;
  // the test station with the pin blocks, as a station that has them imports them
  const fs::path dir = home() / "pins-station";
  fs::create_directories(dir);
  std::ifstream original(kDescriptor);
  std::string text{std::istreambuf_iterator<char>(original), std::istreambuf_iterator<char>()};
  const auto board = text.find("\"board\"");
  REQUIRE(board != std::string::npos);
  text.insert(board, "\"pins\", ");
  std::ofstream(dir / "descriptor.toml") << text;
  const station::StationModule module = station::load(kModule, dir / "descriptor.toml", home() / "modules");
  const auto page = station::module_page(module, {});
  page->hello();
  const paperboat::core::Station* spec = page->station();
  REQUIRE(spec);

  // the tank is the model behind pin 9: the board has the pin, and no tank
  const json rig = {{"objects", {{{"id", "tank-1"}, {"type", "tank"}, {"props", {{"x0", 0.2}}}}}}};
  const json graph = {{"nodes",
                       {{{"id", "half"}, {"type", "constant"}, {"params", {{"value", 0.5}}}},
                        {{"id", "pwm"}, {"type", "pwm_out"}, {"params", {{"pin", "D9"}}}},
                        {{"id", "tank-1"}, {"type", "tank"}}}},
                      {"edges",
                       {{{"from", {"half", "y"}}, {"to", {"pwm", "u"}}},
                        {{"from", {"pwm", "sim"}}, {"to", {"tank-1", "u"}}}}}};
  const fs::path package = PAPERBOAT_TEST_BOARD;
  std::ifstream described(package / "targets" / "mk2.toml");
  const std::string toml{std::istreambuf_iterator<char>(described), std::istreambuf_iterator<char>()};
  const auto target = paperboat::toolkit::read_target(toml, "rover", "mk2", package);
  const paperboat::core::ProgramBoard mk2{target};
  const auto program = paperboat::core::write_program(*spec, graph, spec->run, rig, nullptr, {}, &mk2);
  CHECK_THAT(program.sketch, ContainsSubstring("pwmPin(D9);"));
  CHECK_THAT(program.sketch, !ContainsSubstring("tank"));

  // the served page writes it too: with no board of Simplicial's made-up package plugged in, the run gets as far as
  // looking for one
  Live host(kModule, dir / "descriptor.toml", {{"PAPERBOAT_TOOLKIT_PATH", package.parent_path().string()}});
  auto client = host.connect();
  REQUIRE(client->wait_for("graph.load"));
  client->ws.send(json({{"type", "target.run"}, {"graph", graph}, {"station", rig}, {"settings", {{"on", "rover/mk2"}}}}).dump());
  json refused;
  for (int i = 0; i < 300 && refused.is_null(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (const json& m : of_type(client->all(), "target.state"))
      if (m.contains("refused")) refused = m["refused"];
  }
  INFO(refused.dump());
  CHECK(refused.value("why", "") == "unplugged");
}

TEST_CASE("a model behind a board's pins is computed in the station's module, the board's steps taken by the host") {
  namespace station = paperboat::station;
  const station::StationModule module = station::load(kModule, kDescriptor, home() / "modules");
  const auto page = station::module_page(module, {});
  page->hello();
  REQUIRE(page->station());
  CHECK(page->station()->catalog->behind_pins == paperboat::toolkit::BehindPins::runs);

  // a number into the tank, its level on a Scope. `pins`: with the board's block between the number and the tank, as
  // the board run gives the model's side of a flow to the page
  const json rig = {{"objects", {{{"id", "tank-1"}, {"type", "tank"}, {"props", {{"x0", 0.2}, {"tau", 1}, {"d", 0.5}}}}}}};
  const auto levels = [&](bool pins, paperboat::core::BoardStep::Exchange board, std::string& status) {
    json nodes = {{{"id", "one"}, {"type", "constant"}, {"params", {{"value", 0.7}}}},
                  {{"id", "tank-1"}, {"type", "tank"}},
                  {{"id", "scope"}, {"type", "scope"}}};
    json edges = {{{"from", {"tank-1", "x"}}, {"to", {"scope", "a"}}}};
    if (pins) {
      nodes.push_back({{"id", "~board"}, {"type", "~board"}, {"params", {{"names", "r0"}, {"gives", "w0"}}}});
      edges.push_back({{"from", {"one", "y"}}, {"to", {"~board", "r0"}}});
      edges.push_back({{"from", {"~board", "w0"}}, {"to", {"tank-1", "u"}}});
    } else {
      edges.push_back({{"from", {"one", "y"}}, {"to", {"tank-1", "u"}}});
    }
    std::vector<double> got;
    std::stop_source stop;
    status = page->run(
        "r", {{"nodes", nodes}, {"edges", edges}}, rig, json::array(), {{"duration", 1}, {"dt", 0.01}},
        [&](const json& m) {
          if (m.value("type", "") == "signal" && m.value("node", "") == "scope") got.push_back(m.at("v").get<double>());
        },
        nullptr, {.paced = false, .board = std::move(board)}, stop.get_token());
    return got;
  };
  std::string status;
  const std::vector<double> plain = levels(false, nullptr, status);
  REQUIRE(status == "done");
  REQUIRE(plain.size() == 101);

  // a board that writes on its pins what the program reads: the model gives the flow's own levels
  int steps = 0;
  const auto behind = levels(true, [&](double, std::span<const double> read, std::span<double> written) {
    ++steps;
    REQUIRE(read.size() == 1);
    REQUIRE(written.size() == 1);
    written[0] = read[0];
    return true; }, status);
  CHECK(status == "done");
  CHECK(steps == 101);
  CHECK(behind == plain);

  // the board is done (stopped, or its line lost): the model's run ends at that step
  steps = 0;
  const auto lost = levels(true, [&](double, std::span<const double> read, std::span<double> written) {
    written[0] = read[0];
    return ++steps < 5; }, status);
  CHECK(status == "failed");
  CHECK(steps == 5);
  CHECK(lost.size() == 4);
}

TEST_CASE("a module built before it could compute a model behind a board's pins has to be exported again for that") {
  namespace station = paperboat::station;
  const station::StationModule module = station::load(kAbi3, kAbi3Descriptor, home() / "modules");
  const auto page = station::module_page(module, {});
  page->hello();
  REQUIRE(page->station());
  CHECK(page->station()->catalog->behind_pins == paperboat::toolkit::BehindPins::export_again);
}

TEST_CASE("paperboat-station --run runs the station's starter in its module, as the station's own --run") {
  const auto r = headless(kModule, kDescriptor);
  INFO(r.stderr_text);
  REQUIRE(r.exit_code == 0);
  const auto messages = lines(r.stdout_text);
  const auto signals = of_type(messages, "signal");
  CHECK(signals.size() == 101);  // the starter's Scope, t = 0 … 1 at dt 0.01
  CHECK(signals.front() == json({{"type", "signal"}, {"node", "scope"}, {"port", "a"}, {"t", 0.0}, {"v", 0.2}}));
  REQUIRE_FALSE(of_type(messages, "run.finished").empty());
  CHECK(of_type(messages, "run.finished").back()["status"] == "done");
  // --var and --duration reach it as they reach the station's own program
  const auto shorter = headless(kModule, kDescriptor, {"--duration", "0.5"});
  CHECK(of_type(lines(shorter.stdout_text), "signal").size() == 51);
  // the module was compiled once, then loaded from the precompile cache
  bool cached = false;
  for (const auto& e : fs::recursive_directory_iterator(home() / "cache" / "modules"))
    if (e.path().extension() == ".cwasm") cached = true;
  CHECK(cached);
}

TEST_CASE("paperboat-station serves the Station page live: the handshake, and a run's samples equal to --run's") {
  const auto want = of_type(lines(headless(kModule, kDescriptor).stdout_text), "signal");
  REQUIRE(want.size() == 101);

  Live host(kModule, kDescriptor);
  auto client = host.connect();
  REQUIRE(client->wait_for("graph.load"));
  const auto hello = of_type(client->all(), "hello");
  REQUIRE(hello.size() == 1);
  CHECK(hello[0]["engine"] == "module-station");
  CHECK_FALSE(of_type(client->all(), "catalog").empty());
  CHECK_FALSE(of_type(client->all(), "scene").empty());
  const json graph = of_type(client->all(), "graph.load")[0]["graph"];

  client->ws.send(json({{"type", "graph.run"}, {"graph", graph}, {"settings", json::object()}}).dump());
  REQUIRE(client->wait_for("run.finished", std::chrono::seconds(60)));
  const auto all = client->all();
  CHECK(of_type(all, "run.finished").back()["status"] == "done");
  auto got = of_type(all, "signal");
  REQUIRE(got.size() == want.size());
  for (std::size_t i = 0; i < got.size(); ++i) {
    INFO("sample " << i);
    CHECK(got[i] == want[i]);
  }
  client->ws.stop();
}

// QA of 0.6.0, N2: this host's SDK says the hello's `server`, a toolkit's `plugin` and a log's `msg`, which Simplicial
// 0.3.0's schema refuses, so its `paperboat check` failed every C++ station's smoke test. The host sends only what the
// app's schema accepts.
namespace {
using Defs = std::map<std::string, std::vector<std::string>>;
// An app folder with a protocol schema: each definition takes its keys and nothing else (those in `open`: any key)
fs::path app_with_schema(const std::string& name, const Defs& defs, bool release, const std::vector<std::string>& open = {}) {
  const fs::path app = home() / name;
  const fs::path dir = release ? app / "share" / "paperboat" / "protocol" / "schema" : app / "protocol" / "schema";
  fs::create_directories(dir);
  json all = json::object();
  for (const auto& [def, keys] : defs) {
    json props = json::object();
    for (const auto& k : keys) props[k] = json::object();
    all[def] = {{"type", "object"}, {"properties", props}};
    if (std::ranges::find(open, def) == open.end()) all[def]["additionalProperties"] = false;
  }
  std::ofstream(dir / "paperboat-0.schema.json") << json{{"$defs", all}}.dump(2);
  return app;
}
// Simplicial 0.3.0's (protocol/schema/paperboat-0.schema.json at v0.3.0): the definitions 0.4.0 adds a key to, each
// in the order a JSON object's keys are read (sorted)
const Defs k030 = {
    {"hello", {"binary", "engine", "flows", "native", "protocol", "run", "station", "toolkits", "type", "version"}},
    {"ToolkitStatus", {"blocks", "builtin", "busy", "default", "description", "installed", "name", "packages", "repo", "required", "version", "versions"}},
    {"log", {"level", "node", "text", "type"}},
};
}  // namespace

TEST_CASE("what the engine accepts comes from the app's protocol schema: a release's or a checkout's; none, or an open definition, is every key") {
  CHECK(paperboat::station::schema_keys(app_with_schema("rel030", k030, true)) == k030);
  const auto checkout = paperboat::station::schema_keys(app_with_schema("co040", {{"hello", {"type", "server"}}, {"scene", {"type"}}}, false, {"scene"}));
  CHECK(checkout == Defs{{"hello", {"server", "type"}}});  // an open definition is left out: sent whole
  CHECK(paperboat::station::schema_keys(home() / "no-such-app").empty());
  const fs::path bad = home() / "bad" / "protocol" / "schema";
  fs::create_directories(bad);
  std::ofstream(bad / "paperboat-0.schema.json") << "{ not json";
  CHECK(paperboat::station::schema_keys(home() / "bad").empty());
}

TEST_CASE("a station served for Simplicial 0.3.0 sends what its schema accepts; with no app named, every key") {
  const fs::path app = app_with_schema("simplicial-030", k030, true);
  const auto only = [](const json& object, const std::vector<std::string>& keys) {
    for (const auto& [k, _] : object.items()) {
      INFO(k);
      CHECK(std::ranges::find(keys, k) != keys.end());  // additionalProperties: false holds
    }
  };
  {
    Live host(kModule, kDescriptor, {{"PAPERBOAT_APP_DIR", app.string()}});
    auto client = host.connect();
    REQUIRE(client->wait_for("graph.load"));
    const auto hello = of_type(client->all(), "hello");
    REQUIRE(hello.size() == 1);
    only(hello[0], k030.at("hello"));
    CHECK_FALSE(hello[0].contains("server"));
    CHECK(hello[0]["engine"] == "module-station");
    for (const auto& t : hello[0].value("toolkits", json::array())) only(t, k030.at("ToolkitStatus"));
    client->ws.send(json({{"type", "toolkit.install"}}).dump());  // no name: a log of Simplicial's own message
    REQUIRE(client->wait_for("log"));
    const auto log = of_type(client->all(), "log").back();
    only(log, k030.at("log"));
    CHECK(log.contains("text"));
    client->ws.stop();
  }
  Live host(kModule, kDescriptor);
  auto client = host.connect();
  REQUIRE(client->wait_for("graph.load"));
  CHECK(of_type(client->all(), "hello").at(0).contains("server"));
  client->ws.send(json({{"type", "toolkit.install"}}).dump());
  REQUIRE(client->wait_for("log"));
  CHECK(of_type(client->all(), "log").back().contains("msg"));
  client->ws.stop();
}

TEST_CASE("a station that grows past its 1 GiB fails, and its run says why, live and headless") {
  const auto r = headless(kHungry, kHungryDescriptor);
  CHECK(r.exit_code == 1);
  const auto finished = of_type(lines(r.stdout_text), "run.finished");
  REQUIRE(finished.size() == 1);
  CHECK(finished[0]["status"] == "failed");
  CHECK_THAT(finished[0].value("error", ""), ContainsSubstring("ran out of memory") && ContainsSubstring("1 GiB"));

  Live host(kHungry, kHungryDescriptor);
  auto client = host.connect();
  REQUIRE(client->wait_for("graph.load"));
  const json graph = of_type(client->all(), "graph.load")[0]["graph"];
  client->ws.send(json({{"type", "graph.run"}, {"graph", graph}, {"settings", json::object()}}).dump());
  REQUIRE(client->wait_for("run.finished", std::chrono::seconds(60)));
  const auto live = of_type(client->all(), "run.finished");
  CHECK(live.back()["status"] == "failed");
  CHECK_THAT(live.back().value("error", ""), ContainsSubstring("ran out of memory"));
  // the host goes on: the next run starts in a fresh instance, and fails the same way
  client->ws.send(json({{"type", "graph.run"}, {"graph", graph}, {"settings", json::object()}}).dump());
  for (int i = 0; i < 300 && of_type(client->all(), "run.finished").size() < 2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(of_type(client->all(), "run.finished").size() == 2);
  client->ws.stop();
}

TEST_CASE("a module the station engine refuses still gets a page, whose runs say why") {
  const fs::path relaxed = home() / "relaxed.wasm";
  std::ofstream(relaxed, std::ios::binary) << wasm_bytes::kRelaxed;
  const auto r = headless(relaxed, kDescriptor);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("can't run here"));
  const auto finished = of_type(lines(r.stdout_text), "run.finished");
  REQUIRE(finished.size() == 1);
  CHECK(finished[0]["status"] == "failed");
  CHECK_THAT(finished[0].value("error", ""), ContainsSubstring("can't run here"));

  Live host(relaxed, kDescriptor);
  auto client = host.connect();
  REQUIRE(client->wait_for("hello"));
  client->ws.send(json({{"type", "graph.run"}, {"graph", {{"nodes", json::array()}, {"edges", json::array()}}}, {"settings", json::object()}}).dump());
  REQUIRE(client->wait_for("run.finished"));
  CHECK_THAT(of_type(client->all(), "run.finished").back().value("error", ""), ContainsSubstring("can't run here"));
  client->ws.stop();
}

TEST_CASE("a module for station ABI 1 is refused with how to build it again") {
  // an ABI 1 module: instantiates (its imports are a subset), then pb_abi says 1
  const std::string abi1 = [] {
    using namespace wasm_bytes;
    // (func (export "pb_abi") (result i32) i32.const 1) (memory (export "memory") 1) (func (export "_initialize"))
    return wasm({section(1, vec({bytes({0x60, 0x00, 0x01, 0x7f}), bytes({0x60, 0x00, 0x00})})), section(3, vec({bytes({0x00}), bytes({0x01})})),
                 section(5, vec({bytes({0x00, 0x01})})),
                 section(7, vec({named("pb_abi") + bytes({0x00, 0x00}), named("memory") + bytes({0x02, 0x00}), named("_initialize") + bytes({0x00, 0x01})})),
                 section(10, vec({body(bytes({0x41, 0x01})), body("")}))});
  }();
  const fs::path module = home() / "abi1.wasm";
  std::ofstream(module, std::ios::binary) << abi1;
  const auto r = headless(module, kDescriptor);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("station ABI 1") && ContainsSubstring("paperboat module build"));
}

TEST_CASE("every NaN a module records reaches the Records sink canonical, a number's and a vector's components (pb#301)") {
  namespace station = paperboat::station;
  const station::StationModule module = station::load(kNan, kNanDescriptor, home() / "modules");
  const auto page = station::module_page(module, {});
  std::vector<std::variant<double, std::vector<double>, std::string>> got;  // the values only: a sample's names are the run's
  std::vector<json> said;
  const paperboat::core::Records records = [&](std::span<const paperboat::core::Sample> samples) {
    for (const auto& s : samples) got.push_back(s.v);
  };
  std::stop_source stop;
  const std::string status = page->run("r1", page->hello().graph, page->info().station, page->info().variables, json::object(), [&](const json& m) { said.push_back(m); }, records, {.paced = false}, stop.get_token());
  INFO(json(said).dump());
  REQUIRE(status == "done");
  const auto bits = [](double v) { return std::bit_cast<std::uint64_t>(v); };
  constexpr std::uint64_t kCanonical = 0x7ff8000000000000;
  std::size_t numbers = 0, vectors = 0;
  for (const auto& s : got) {
    if (const double* v = std::get_if<double>(&s)) {
      ++numbers;
      CHECK(bits(*v) == kCanonical);
    } else if (const auto* vec = std::get_if<std::vector<double>>(&s)) {
      ++vectors;
      REQUIRE(vec->size() == 2);
      for (double x : *vec) CHECK(bits(x) == kCanonical);
    }
  }
  CHECK(numbers > 0);
  CHECK(vectors > 0);
  // the payload the module wrote is not a canonical NaN: the host changed it
  CHECK(bits(station::canonical(std::bit_cast<double>(std::uint64_t{0x7ff4000000000001}))) == kCanonical);
  CHECK(bits(station::canonical(1.5)) == bits(1.5));
}

TEST_CASE("paperboat-station stages PBR inputs on the page before synchronous runs") {
  namespace station = paperboat::station;
  struct Seen {
    std::string node, port;
    double t, value;
  };
  const auto run = [](paperboat::core::Page& page, const json& graph) {
    std::vector<Seen> samples;
    std::vector<json> messages;
    const paperboat::core::Records records = [&](std::span<const paperboat::core::Sample> batch) {
      for (const auto& sample : batch)
        if (const auto* value = std::get_if<double>(&sample.v))
          samples.push_back({std::string(sample.node), std::string(sample.port), sample.t, *value});
    };
    std::stop_source stop;
    const json station = page.info().station.is_null() ? json{{"objects", json::array()}} : page.info().station;
    const std::string status = page.run("series-test", graph, station, page.info().variables, json::object(), [&](const json& message) { messages.push_back(message); }, records, {.paced = false}, stop.get_token());
    return std::tuple(status, samples, messages);
  };
  const auto first_at = [](const std::vector<Seen>& samples, const std::string& node) -> std::optional<double> {
    for (const auto& sample : samples)
      if (sample.node == node && sample.port == "a" && sample.t == 0.0) return sample.value;
    return std::nullopt;
  };
  const fs::path area = home() / "page-series";
  const fs::path project_flow = area / "hub" / "project" / "flows";
  const fs::path independent_cwd = area / "unrelated-working-directory";
  fs::create_directories(project_flow);
  fs::create_directories(independent_cwd);
  const fs::path input = project_flow / "input.pbr", second = project_flow / "second.pbr";
  write_series(input, {0, 0, 1}, {1, 2, 3}, {11, 22, 33});
  write_series(second, {0, 0, 1}, {10, 20, 30}, {110, 220, 330});
  const json graph = {{"flow_dir", project_flow.string()},
                      {"nodes", {{{"id", "source-a"}, {"type", "from_series"}, {"params", from_u("input.pbr")}}, {{"id", "source-b"}, {"type", "from_series"}, {"params", from_u("second.pbr")}}, {{"id", "other-file-block"}, {"type", "probe"}, {"params", {{"file", "missing.pbr"}, {"signal", "u"}}}}, {{"id", "scope-a"}, {"type", "scope"}}, {{"id", "scope-b"}, {"type", "scope"}}}},
                      {"edges", {{{"from", {"source-a", "first"}}, {"to", {"scope-a", "a"}}}, {{"from", {"source-b", "first"}}, {"to", {"scope-b", "a"}}}}}};
  const json no_input_graph = {{"nodes", {{{"id", "source-a"}, {"type", "probe"}}, {{"id", "source-b"}, {"type", "probe"}}, {{"id", "scope-a"}, {"type", "scope"}}, {{"id", "scope-b"}, {"type", "scope"}}}},
                               {"edges", {{{"from", {"source-a", "y"}}, {"to", {"scope-a", "a"}}}, {{"from", {"source-b", "y"}}, {"to", {"scope-b", "a"}}}}}};

  // Released ABI 2 and ABI 3 modules without pb_page_data still run without input. Both fail clearly before a run when data is requested.
  for (const auto& [module_file, descriptor] : {std::pair{kAbi2, kAbi2Descriptor}, std::pair{kAbi3, kAbi3Descriptor}}) {
    const station::StationModule module = station::load(module_file, descriptor, home() / "modules");
    const auto page = station::module_page(module, {});
    auto [plain_status, plain_samples, plain_messages] = run(*page, page->hello().graph);
    INFO(json(plain_messages).dump());
    CHECK(plain_status == "done");
    auto [refused_status, refused_samples, refused_messages] = run(*page, graph);
    INFO(json(refused_messages).dump());
    CHECK(refused_status == "failed");
    REQUIRE_FALSE(of_type(refused_messages, "run.finished").empty());
    CHECK_THAT(of_type(refused_messages, "run.finished").back().value("error", ""),
               ContainsSubstring("pb_page_data") && ContainsSubstring("ABI 3"));
  }

  const fs::path original_cwd = fs::current_path();
  struct RestoreCwd {
    fs::path original;
    ~RestoreCwd() { fs::current_path(original); }
  } restore{original_cwd};
  fs::current_path(independent_cwd);
  const station::StationModule module = station::load(kPageData, kPageDataDescriptor, home() / "modules");
  const auto page = station::module_page(module, {});
  auto [status, samples, messages] = run(*page, graph);
  INFO(json(messages).dump());
  REQUIRE(status == "done");
  CHECK(first_at(samples, "scope-a") == 2.0);  // first sample is the right side of the duplicate timestamp
  CHECK(first_at(samples, "scope-b") == 20.0);

  // The graph is unchanged; changed data on retry must reach the same loaded module and replace the old batch.
  write_series(input, {0, 1}, {9, 10}, {90, 100});
  auto [retry_status, retry_samples, retry_messages] = run(*page, graph);
  INFO(json(retry_messages).dump());
  REQUIRE(retry_status == "done");
  CHECK(first_at(retry_samples, "scope-a") == 9.0);
  CHECK(first_at(retry_samples, "scope-b") == 20.0);

  // The file and the signal may be station variables, as any block's params (#36)
  {
    json bound = graph;
    bound["nodes"][0]["params"]["file"] = {{"var", "recording"}};
    bound["nodes"][0]["params"]["signal"] = {{"var", "picked"}};
    const json variables = {{{"name", "recording"}, {"type", "file"}, {"value", "second.pbr"}},
                            {{"name", "picked"}, {"type", "text"}, {"value", "u"}}};
    std::vector<double> at_scope_a;
    std::vector<json> said;
    const paperboat::core::Records records = [&](std::span<const paperboat::core::Sample> batch) {
      for (const auto& sample : batch)
        if (sample.node == "scope-a" && sample.port == "a")
          if (const auto* value = std::get_if<double>(&sample.v)) at_scope_a.push_back(*value);
    };
    std::stop_source stop;
    const std::string ended = page->run("series-variable", bound, json{{"objects", json::array()}}, variables, json::object(), [&](const json& message) { said.push_back(message); }, records, {.paced = false}, stop.get_token());
    INFO(json(said).dump());
    REQUIRE(ended == "done");
    REQUIRE_FALSE(at_scope_a.empty());
    CHECK(at_scope_a.front() == 20.0);
  }

  // A second source failure after the first was staged must discard the whole pending batch.
  json missing_file = graph;
  missing_file["nodes"][1]["params"]["file"] = "missing.pbr";
  auto [file_status, file_samples, file_messages] = run(*page, missing_file);
  CHECK(file_status == "failed");
  REQUIRE_FALSE(of_type(file_messages, "run.finished").empty());
  const std::string file_error = of_type(file_messages, "run.finished").back().value("error", "");
  CHECK_THAT(file_error, ContainsSubstring("missing.pbr") && ContainsSubstring("u"));
  auto [clean_status, clean_samples, clean_messages] = run(*page, no_input_graph);
  INFO(json(clean_messages).dump());
  REQUIRE(clean_status == "done");
  CHECK(first_at(clean_samples, "scope-a") == 0.0);
  CHECK(first_at(clean_samples, "scope-b") == 0.0);

  json missing_signal = graph;
  missing_signal["nodes"][0]["params"]["signal"] = "absent";
  auto [signal_status, signal_samples, signal_messages] = run(*page, missing_signal);
  CHECK(signal_status == "failed");
  REQUIRE_FALSE(of_type(signal_messages, "run.finished").empty());
  const std::string signal_error = of_type(signal_messages, "run.finished").back().value("error", "");
  CHECK_THAT(signal_error, ContainsSubstring("input.pbr") && ContainsSubstring("absent"));

  json absolute_file = graph;
  absolute_file["nodes"][0]["params"]["file"] = input.string();
  auto [absolute_status, absolute_samples, absolute_messages] = run(*page, absolute_file);
  CHECK(absolute_status == "failed");
  REQUIRE_FALSE(of_type(absolute_messages, "run.finished").empty());
  CHECK_THAT(of_type(absolute_messages, "run.finished").back().value("error", ""),
             ContainsSubstring(input.string()) && ContainsSubstring("u"));

  // A descriptor starter has no saved-flow folder; its file remains relative to the station descriptor.
  const fs::path fallback_dir = area / "station";
  fs::create_directories(fallback_dir);
  std::ifstream descriptor_in(kPageDataDescriptor, std::ios::binary);
  std::ofstream(fallback_dir / "descriptor.toml", std::ios::binary)
      << std::string(std::istreambuf_iterator<char>(descriptor_in), std::istreambuf_iterator<char>());
  write_series(fallback_dir / "starter.pbr", {0, 1}, {7, 8}, {70, 80});
  const station::StationModule fallback_module = station::load(kPageData, fallback_dir / "descriptor.toml", home() / "modules");
  const auto fallback_page = station::module_page(fallback_module, {});
  const json fallback_graph = {{"nodes", {{{"id", "source"}, {"type", "from_series"}, {"params", from_u("starter.pbr")}}, {{"id", "scope"}, {"type", "scope"}}}},
                               {"edges", {{{"from", {"source", "first"}}, {"to", {"scope", "a"}}}}}};
  auto [fallback_status, fallback_samples, fallback_messages] = run(*fallback_page, fallback_graph);
  INFO(json(fallback_messages).dump());
  REQUIRE(fallback_status == "done");
  CHECK(first_at(fallback_samples, "scope") == 7.0);

  // The host frees its allocated input buffers after each copy; repeated use of the same graph stays healthy.
  for (int i = 0; i < 32; ++i) {
    auto [again, again_samples, again_messages] = run(*page, graph);
    INFO(json(again_messages).dump());
    REQUIRE(again == "done");
    CHECK(first_at(again_samples, "scope-a") == 9.0);
  }
}

TEST_CASE("paperboat-station reports exact PBR source metadata into the run results") {
  const fs::path area = home() / "page-series-results";
  const fs::path station_dir = area / "station";
  fs::create_directories(station_dir);
  std::ifstream original_descriptor(kPageDataDescriptor, std::ios::binary);
  const std::string descriptor{std::istreambuf_iterator<char>(original_descriptor), std::istreambuf_iterator<char>()};
  const fs::path descriptor_path = station_dir / "descriptor.toml";
  std::ofstream(descriptor_path, std::ios::binary) << descriptor;
  const fs::path input = station_dir / "input.pbr";
  const fs::path second = station_dir / "second.pbr";
  write_series(input, {0, 0, 1}, {1, 2, 3}, {11, 22, 33});
  write_series(second, {0, 1}, {10, 20}, {110, 220});

  const char* old_home = std::getenv("PAPERBOAT_HOME");
  const std::optional<std::string> saved_home = old_home ? std::optional<std::string>(old_home) : std::nullopt;
  ::setenv("PAPERBOAT_HOME", home().c_str(), 1);
  struct RestoreHome {
    std::optional<std::string> value;
    ~RestoreHome() {
      if (value) ::setenv("PAPERBOAT_HOME", value->c_str(), 1);
      else ::unsetenv("PAPERBOAT_HOME");
    }
  } restore{saved_home};

  const auto expected = [&](const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return std::pair(bytes.size(), "sha256:" + paperboat::pbr::sha256_hex(bytes));
  };
  // each From series' file, once, under the name the results give it; `first` is the one whose hash comes back
  using Named = std::vector<std::pair<std::string, fs::path>>;
  const Named unsaved = {{"input.pbr", input}, {"second.pbr", second}};
  const auto check_result = [&](const fs::path& file, const Named& read) {
    const paperboat::pbr::Results saved = paperboat::pbr::Results::open(file);
    const paperboat::pbr::Value* sources = saved.manifest().find("source");
    REQUIRE(sources);
    std::vector<const paperboat::pbr::Value*> data_sources;
    for (const auto& entry : sources->items())
      if (entry.string_or("role") == "data") data_sources.push_back(&entry);
    REQUIRE(data_sources.size() == 2);  // the same PBR used twice is one saved source
    const auto source = [&](const std::string& path) -> const paperboat::pbr::Value* {
      for (const auto* entry : data_sources)
        if (entry->string_or("path") == path) return entry;
      return nullptr;
    };
    for (const auto& [relative, source_file] : read) {
      const auto* entry = source(relative);
      REQUIRE(entry);
      const auto [bytes, hash] = expected(source_file);
      CHECK(entry->at("bytes").as_int() == static_cast<std::int64_t>(bytes));
      CHECK(entry->string_or("sha256") == hash);
    }
    return source(read.front().first)->string_or("sha256");
  };
  const auto result_path = [](const json& message) {
    const json& kept = message.at("results");
    return home() / "cache" / "pbr" / "spool" / kept.at("spool").get<std::string>() / kept.at("run").get<std::string>();
  };

  const auto newest_result = [] {
    const fs::path root = home() / "cache" / "pbr" / "spool" / "simplicial";  // Simplicial's runs (docs/pbr/api.md)
    fs::path newest;
    fs::file_time_type newest_time = fs::file_time_type::min();
    for (const auto& entry : fs::directory_iterator(root)) {
      if (!entry.is_directory()) continue;
      const fs::path manifest = entry.path() / "manifest.toml";
      if (!fs::is_regular_file(manifest)) continue;
      const auto written = fs::last_write_time(manifest);
      if (written > newest_time) {
        newest = entry.path();
        newest_time = written;
      }
    }
    return newest;
  };
  const auto headless_run = [&] {
    const paperboat::ProcessResult run = headless(kPageData, descriptor_path);
    return std::pair(run.exit_code, newest_result());
  };
  const auto [headless_status, headless_results_path] = headless_run();
  CHECK(headless_status == 0);
  const std::string original_hash = check_result(headless_results_path, unsaved);

  // A changed file in the same graph must produce a new exact source hash on the next run.
  write_series(input, {0, 1}, {9, 10}, {90, 100});
  const auto [changed_status, changed_results_path] = headless_run();
  CHECK(changed_status == 0);
  CHECK(check_result(changed_results_path, unsaved) != original_hash);

  fs::remove(second);
  const auto [missing_status, missing_results_path] = headless_run();
  CHECK(missing_status == 1);
  const paperboat::pbr::Results missing_results = paperboat::pbr::Results::open(missing_results_path);
  const paperboat::pbr::Value* missing_sources = missing_results.manifest().find("source");
  std::size_t missing_data_sources = 0;
  if (missing_sources)
    for (const auto& entry : missing_sources->items())
      if (entry.string_or("role") == "data") ++missing_data_sources;
  CHECK(missing_data_sources == 0);
  write_series(second, {0, 1}, {10, 20}, {110, 220});

  // The live Session path uses the same loaded module and writes its sources before run.finished.
  Live host(kPageData, descriptor_path);
  auto client = host.connect();
  REQUIRE(client->wait_for("graph.load"));
  const json graph = of_type(client->all(), "graph.load").back().at("graph");
  client->ws.send(json({{"type", "graph.run"}, {"graph", graph}, {"settings", json::object()}}).dump());
  REQUIRE(client->wait_for("run.finished", std::chrono::seconds(60)));
  const auto session_finished = of_type(client->all(), "run.finished");
  REQUIRE_FALSE(session_finished.empty());
  check_result(result_path(session_finished.back()), unsaved);
  client->ws.stop();

  // A saved flow in a hub: its files are named from the hub, headless and in a session
  const fs::path hub = area / "hub";
  fs::create_directories(hub / ".paperboat");
  fs::create_directories(hub / "flows");
  fs::create_directories(hub / "data");
  std::ofstream(hub / ".paperboat" / "hub.toml") << "";
  write_series(hub / "data" / "input.pbr", {0, 0, 1}, {1, 2, 3}, {11, 22, 33});
  write_series(hub / "data" / "second.pbr", {0, 1}, {10, 20}, {110, 220});
  const Named saved = {{"data/input.pbr", hub / "data" / "input.pbr"}, {"data/second.pbr", hub / "data" / "second.pbr"}};
  const auto flow_reading = [](const std::string& folder) {
    const auto block = [](const std::string& id, const std::string& type, const json& params) {
      return json{{"id", id}, {"type", type}, {"pos", {0, 0}}, {"params", params}};
    };
    json edges = json::array();
    json nodes = json::array({block("source-a", "from_series", from_u(folder + "input.pbr")),
                              block("source-b", "from_series", from_u(folder + "second.pbr")),
                              block("source-c", "from_series", from_u(folder + "input.pbr")),
                              block("other-file-block", "probe", {{"file", "missing.pbr"}, {"signal", "u"}})});
    for (const std::string name : {"a", "b", "c"}) {
      nodes.push_back(block("scope-" + name, "scope", json::object()));
      edges.push_back({{"from", {"source-" + name, "first"}}, {"to", {"scope-" + name, "a"}}});
    }
    return json{{"flow", "signal"}, {"nodes", nodes}, {"edges", edges}};
  };
  const auto save = [&](const std::string& name, const json& flow) {
    const fs::path psf = hub / "flows" / name;
    std::ofstream(psf) << json({{"paperboat", 1}, {"flow", flow}}).dump(2) << '\n';
    return psf.string();
  };
  const std::string flow_file = save("series.psf", flow_reading("../data/"));
  const auto saved_headless = headless(kPageData, descriptor_path, {"--psf", flow_file});
  INFO(saved_headless.stdout_text + saved_headless.stderr_text);
  CHECK(saved_headless.exit_code == 0);
  check_result(newest_result(), saved);

  Live hosted(kPageData, descriptor_path);
  auto page = hosted.connect();
  REQUIRE(page->wait_for("graph.load"));
  page->ws.send(json({{"type", "graph.run"}, {"graph", flow_reading("../data/")}, {"flow_file", flow_file}, {"settings", json::object()}})
                    .dump());
  REQUIRE(page->wait_for("run.finished", std::chrono::seconds(60)));
  const auto page_finished = of_type(page->all(), "run.finished");
  REQUIRE_FALSE(page_finished.empty());
  check_result(result_path(page_finished.back()), saved);
  page->ws.stop();

  // Outside the hub: refused, whether or not there is a file there
  for (const char* outside : {"../../station/", "../../nowhere/"}) {
    const auto refused = headless(kPageData, descriptor_path, {"--psf", save("outside.psf", flow_reading(outside))});
    INFO(refused.stdout_text + refused.stderr_text);
    CHECK(refused.exit_code == 1);
    CHECK_THAT(refused.stdout_text, ContainsSubstring("must be in the hub"));
  }
  // A shared station reads inside the folder it is told it shares, whatever the flow's folder says
  const auto shared = [&](const std::string& root) {
    std::vector<std::pair<std::string, std::string>> vars = {{"PAPERBOAT_STATION_TOKEN", "test"}};
    if (!root.empty()) vars.emplace_back("PAPERBOAT_STATION_ROOT", root);
    return headless(kPageData, descriptor_path, {"--psf", flow_file}, vars);
  };
  CHECK(shared(hub.string()).exit_code == 0);
  const auto narrower = shared((hub / "flows").string());
  CHECK(narrower.exit_code == 1);
  CHECK_THAT(narrower.stdout_text, ContainsSubstring("must be in the hub"));
  CHECK(shared("").exit_code == 1);

  // A person there names the flow's folder. Outside the shared one, a folder that is there and one that is not get the
  // same answer
  fs::create_directories(area / "elsewhere");
  Live guests(kPageData, descriptor_path, {{"PAPERBOAT_STATION_TOKEN", "test"}, {"PAPERBOAT_STATION_ROOT", hub.string()}});
  const auto answer = [&](const fs::path& folder) {
    auto guest = guests.connect("test");
    REQUIRE(guest->wait_for("graph.load"));
    guest->ws.send(json({{"type", "graph.run"},
                         {"graph", flow_reading("")},
                         {"flow_file", (folder / "flow.psf").string()},
                         {"settings", json::object()}})
                       .dump());
    REQUIRE(guest->wait_for("run.finished", std::chrono::seconds(60)));
    const std::string error = of_type(guest->all(), "run.finished").back().value("error", "");
    guest->ws.stop();
    return error;
  };
  const std::string there = answer(area / "elsewhere");
  CHECK_THAT(there, ContainsSubstring("must be in the hub"));
  CHECK(answer(area / "nowhere") == there);
}

TEST_CASE("the copy of a recording a run reads is in a folder its owner alone can read") {
  const fs::path recording = home() / "private-copy.pbr";
  write_series(recording, {0, 1}, {1, 2}, {3, 4});
  const mode_t before = ::umask(022);  // whatever the runner's, one that would leave a new folder open to others
  const paperboat::station::SeriesSnapshot copy = paperboat::station::snapshot_series_source(recording);
  ::umask(before);
  CHECK(fs::is_regular_file(copy.path));
  CHECK(copy.path.parent_path() == copy.root);
  CHECK(fs::status(copy.root).permissions() == fs::perms::owner_all);
}

TEST_CASE("a sample's node and port stay good while the run lasts, and its series is its (node, port) (pb#473)") {
  // core::Sample's node and port are views (simplicial#410): good until the run ends, not only in the call that gave
  // them. This sink keeps each call's first sample and reads every one it kept at each later call: a host that let a
  // name go when a call returned fails here under ASan (CI's station-host job); without ASan it may read a wrong name.
  // What it keeps past the run it copies.
  namespace station = paperboat::station;
  const station::StationModule module = station::load(kModule, kDescriptor, home() / "modules");
  const auto page = station::module_page(module, {});
  struct Named {
    std::string node, port;
    std::uint32_t series;
  };
  std::vector<paperboat::core::Sample> kept;
  std::vector<Named> named, all;
  std::size_t calls = 0;
  bool good = true;
  const paperboat::core::Records records = [&](std::span<const paperboat::core::Sample> samples) {
    ++calls;
    for (std::size_t i = 0; i < kept.size(); ++i)
      good = good && std::string(kept[i].node) == named[i].node && std::string(kept[i].port) == named[i].port;
    if (samples.empty()) return;
    kept.push_back(samples.front());
    named.push_back({std::string(samples.front().node), std::string(samples.front().port), samples.front().series});
    for (const auto& s : samples) all.push_back({std::string(s.node), std::string(s.port), s.series});
  };
  std::vector<json> said;
  std::stop_source stop;
  const std::string status = page->run("r1", page->hello().graph, page->info().station, page->info().variables, json::object(), [&](const json& m) { said.push_back(m); }, records, {.paced = false}, stop.get_token());
  INFO(json(said).dump());
  REQUIRE(status == "done");
  REQUIRE(calls > 1);
  CHECK(good);
  // one series per (node, port), the same for the whole run, numbered from 0
  std::map<std::uint32_t, std::pair<std::string, std::string>> series;
  std::map<std::pair<std::string, std::string>, std::uint32_t> of_name;
  for (const auto& s : all) {
    const auto at = series.try_emplace(s.series, s.node, s.port).first;
    CHECK(at->second == std::pair(s.node, s.port));
    CHECK(of_name.try_emplace({s.node, s.port}, s.series).first->second == s.series);
  }
  REQUIRE(!series.empty());
  CHECK(series.begin()->first == 0);
  CHECK(series.rbegin()->first == series.size() - 1);
  CHECK(series.at(all.front().series).first == "scope");
}

TEST_CASE("paperboat-station reads neither a descriptor nor a module through a link out of the station's folder") {
  const fs::path lab = home() / "links-out", far = lab / "far";
  fs::create_directories(far);
  fs::copy_file(kDescriptor, far / "descriptor.toml");
  fs::copy_file(kModule, far / "station.wasm");
  const auto station = [&](const std::string& name) {
    const fs::path dir = lab / name;
    fs::create_directories(dir / "build-wasm");
    std::ofstream(dir / "station.toml") << "[station]\n";
    fs::copy_file(kDescriptor, dir / "descriptor.toml");
    fs::copy_file(kModule, dir / "build-wasm" / "station.wasm");
    return dir;
  };
  const auto refused = [&](const fs::path& module, const fs::path& descriptor, const fs::path& link) {
    const auto r = headless(module, descriptor);
    INFO(r.stdout_text + r.stderr_text);
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring(link.string() + " is a link that leads out of the station's folder"));
    CHECK(of_type(lines(r.stdout_text), "signal").empty());
  };
  {
    const fs::path dir = station("descriptor");
    fs::remove(dir / "descriptor.toml");
    fs::create_symlink(far / "descriptor.toml", dir / "descriptor.toml");
    refused(dir / "build-wasm" / "station.wasm", dir / "descriptor.toml", dir / "descriptor.toml");
  }
  {  // a descriptor in a folder of its own, that folder the link: the station's is the one with station.toml
    const fs::path dir = station("folder");
    fs::create_directory_symlink(far, dir / "cfg");
    refused(dir / "build-wasm" / "station.wasm", dir / "cfg" / "descriptor.toml", dir / "cfg");
  }
  {
    const fs::path dir = station("build-wasm");
    fs::remove_all(dir / "build-wasm");
    fs::create_directory_symlink(far, dir / "build-wasm");
    refused(dir / "build-wasm" / "station.wasm", dir / "descriptor.toml", dir / "build-wasm");
  }
  {
    const fs::path dir = station("module");
    fs::remove(dir / "build-wasm" / "station.wasm");
    fs::create_symlink(far / "station.wasm", dir / "build-wasm" / "station.wasm");
    refused(dir / "build-wasm" / "station.wasm", dir / "descriptor.toml", dir / "build-wasm" / "station.wasm");
  }
  // links that stay in the folder are followed; a module kept elsewhere (a read-only station's) runs
  const fs::path dir = station("inside");
  fs::create_directories(dir / "parts");
  fs::rename(dir / "descriptor.toml", dir / "parts" / "descriptor.toml");
  fs::create_symlink("parts/descriptor.toml", dir / "descriptor.toml");
  for (const fs::path& module : {dir / "build-wasm" / "station.wasm", far / "station.wasm"}) {
    const auto r = headless(module, dir / "descriptor.toml");
    INFO(r.stdout_text + r.stderr_text);
    CHECK(r.exit_code == 0);
  }
}

TEST_CASE("a module reads its station's folder and writes its output/, nothing else (pb#392)") {
  // a station of files' module in a folder of its own, its Copy reading `from` and writing `to`
  const auto station = [](const std::string& name, const std::string& from, const std::string& to) {
    const fs::path dir = home() / "files" / name;
    fs::create_directories(dir / "data");
    std::ofstream(dir / "data" / "in.txt") << "21\n";
    std::stringstream text;
    text << std::ifstream(kFilesDescriptor).rdbuf();
    std::string d = text.str();
    const auto set = [&](const std::string& was, const std::string& now) { d.replace(d.find(was), was.size(), now); };
    set("from = \"data/in.txt\"", "from = \"" + from + "\"");
    set("to = \"output/out.txt\"", "to = \"" + to + "\"");
    std::ofstream(dir / "descriptor.toml") << d;
    return dir;
  };
  const auto finished = [](const paperboat::ProcessResult& r) {
    const auto f = of_type(lines(r.stdout_text), "run.finished");
    REQUIRE(f.size() == 1);
    return f[0];
  };

  // named relative to the station: read from its folder, written into its output/, which the host makes
  const fs::path ok = station("ok", "data/in.txt", "output/out.txt");
  auto r = headless(kFiles, ok / "descriptor.toml");
  INFO(r.stdout_text + r.stderr_text);
  CHECK(r.exit_code == 0);
  CHECK(finished(r)["status"] == "done");
  std::stringstream out;
  out << std::ifstream(ok / "output" / "out.txt").rdbuf();
  CHECK(out.str() == "42\n");

  // the descriptor named relative to where the host starts, a bare descriptor.toml in the station's folder: the same
  // folder (QA of P8, B6: "cannot open")
  {
    const fs::path here = station("bare", "data/in.txt", "output/out.txt");
    r = ProcessRunner::run_sync({kHost.string(), "--module", kFiles.string(), "--descriptor", "descriptor.toml", "--run"}, here, env(), std::chrono::seconds(60));
    INFO(r.stdout_text + r.stderr_text);
    CHECK(r.exit_code == 0);
    CHECK(finished(r)["status"] == "done");
    CHECK(fs::exists(here / "output" / "out.txt"));
  }

  // outside the folder: absolute, or above it, fails naming the path; and the folder itself is read-only
  std::ofstream(home() / "files" / "secret.txt") << "7\n";
  for (const auto& [name, from, to, says] : std::vector<std::tuple<std::string, std::string, std::string, std::string>>{
           {"absolute", (home() / "files" / "secret.txt").string(), "output/out.txt", "cannot read \"" + (home() / "files" / "secret.txt").string() + "\""},
           {"above", "../secret.txt", "output/out.txt", "cannot read \"../secret.txt\""},
           {"readonly", "data/in.txt", "data/out.txt", "cannot write \"data/out.txt\""},
           // the engine normalizes a block's file param before the block has it (graph.cpp, as natively): the
           // error names the path the station refers to, normalized
           {"writes-above", "data/in.txt", "output/../../out.txt", "cannot write \"../out.txt\""}}) {
    const fs::path dir = station(name, from, to);
    r = headless(kFiles, dir / "descriptor.toml");
    INFO(name << ": " << r.stdout_text + r.stderr_text);
    CHECK(r.exit_code == 1);
    CHECK(finished(r)["status"] == "failed");
    std::string said;  // the block's error, as the run logs it
    for (const auto& l : of_type(lines(r.stdout_text), "log")) said += l.value("text", "") + "\n";
    CHECK_THAT(said, ContainsSubstring(says));
  }
  // a symlink in the folder that leads out of it: not followed
  {
    const fs::path dir = station("link-out", "data/secret.txt", "output/out.txt");
    fs::create_symlink(home() / "files" / "secret.txt", dir / "data" / "secret.txt");
    r = headless(kFiles, dir / "descriptor.toml");
    INFO(r.stdout_text + r.stderr_text);
    CHECK(finished(r)["status"] == "failed");
    CHECK_THAT(r.stdout_text, ContainsSubstring("cannot read \\\"data/secret.txt\\\""));
  }
  // an output/ that is a symlink (out of the folder): not given, so nothing is written through it, and the host says why
  {
    const fs::path dir = station("output-link", "data/in.txt", "output/out.txt");
    fs::create_directories(home() / "files" / "elsewhere");
    fs::create_directory_symlink(home() / "files" / "elsewhere", dir / "output");
    r = headless(kFiles, dir / "descriptor.toml");
    INFO(r.stdout_text + r.stderr_text);
    CHECK(finished(r)["status"] == "failed");
    CHECK_THAT(r.stdout_text, ContainsSubstring("cannot write \\\"output/out.txt\\\""));
    CHECK_THAT(r.stderr_text, ContainsSubstring("is a symlink, so the station's module can't write there"));
    CHECK_FALSE(fs::exists(home() / "files" / "elsewhere" / "out.txt"));
  }
  CHECK_FALSE(fs::exists(home() / "files" / "readonly" / "data" / "out.txt"));
  CHECK_FALSE(fs::exists(home() / "files" / "out.txt"));
}
