#include "paperboat/manager.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/sandbox.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <thread>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
using json = nlohmann::json;

namespace {

// A new folder of this process's own: ctest runs test cases in parallel processes, and std::rand() unseeded gave each
// the same names, so they shared (and removed) each other's state.
fs::path temp_dir(const std::string& prefix) {
  std::string t = (fs::temp_directory_path() / (prefix + "XXXXXX")).string();
  if (!::mkdtemp(t.data())) throw std::runtime_error("mkdtemp " + t + ": " + std::strerror(errno));
  return t;
}

// A backend that only records: what started, what stopped, what list() reports.
struct Fake final : Backend {
  explicit Fake(std::string n, bool ok = true, bool images = true) : name_(std::move(n)), ok_(ok), images_(images) {}
  std::string name() const override { return name_; }
  Availability probe() override {
    if (installed) return {false, name_ + " is installed but not running", false, false, true, name_ + " info failed: Cannot connect"};
    return {ok_, ok_ ? "fake" : "fake is down", true, false, false, ""};
  }
  bool installed = false;  // here, but not running (set before the manager probes)
  std::string host_version(const Manifest&) override { return version; }
  std::string version;  // natively, the host's interpreter's
  bool can_run(const Manifest& m) const override { return name_ == "native" ? !m.native_requires.empty() : !m.image_ref.empty(); }
  bool has_image(const Manifest&) override {
    ++image_asks;
    return images_;
  }
  std::atomic<int> image_asks = 0;
  ProcessResult pull(const Manifest&, ProcessOutputCallback) override {
    ++pulls;
    images_ = true;
    return {0, "", "", false};
  }
  std::vector<std::string> command(const LaunchSpec& s) const override { return {"fake", s.name}; }
  Instance start(const LaunchSpec& s) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));  // long enough for a second acquire to race
    std::lock_guard lock(mu);
    if (fail_next) {
      fail_next = false;
      throw std::runtime_error("boom");
    }
    Instance i{name_, s.name, "running", -1, 1, s.labels};
    running[s.name] = i;
    readonly[s.name] = s.readonly;
    readonly_paths[s.name] = s.readonly_paths;
    shared_deps[s.name] = s.shared_deps;
    user[s.name] = s.user;
    source[s.name] = s.source;
    relayed[s.name] = s.relayed;
    ++starts;
    return i;
  }
  bool stop(const std::string& n) override {
    std::lock_guard lock(mu);
    running.erase(n);
    stopped.push_back(n);
    return true;
  }
  std::optional<std::vector<Instance>> list() override {
    listing = true;
    std::this_thread::sleep_for(list_delay);  // a slow `podman ps`
    if (unlisted) return std::nullopt;  // `podman ps` failed or timed out
    std::vector<Instance> out;
    {
      std::lock_guard lock(mu);
      for (const auto& [k, v] : running) out.push_back(v);
    }
    if (auto f = std::exchange(while_listing, nullptr)) f();  // after the snapshot, as `podman ps` takes it
    return out;
  }
  std::function<void()> while_listing;
  std::atomic<bool> unlisted = false, listing = false;
  std::chrono::milliseconds list_delay{0};
  Stats stats(const std::string&) override { return {1.5, 1024, 2}; }
  std::string logs(const std::string& n, int) override { return "log of " + n + "\n"; }
  bool signal(const std::string& n, int sig) override {
    std::this_thread::sleep_for(signal_delay);  // a slow `podman kill`
    std::lock_guard lock(mu);
    signals.emplace_back(n, sig);
    return true;
  }
  std::chrono::milliseconds signal_delay{0};
  std::vector<std::pair<std::string, int>> signals;
  std::vector<std::string> remove_command(const Instance& i) const override { return {"rm", i.name}; }
  // the exec transport, with this machine as the "container": `env` runs the relay's perl here
  bool relays() const override { return relay; }
  std::vector<std::string> exec_command(const std::string&, const std::vector<std::string>& argv) const override {
    std::vector<std::string> a = {"env"};
    a.insert(a.end(), argv.begin(), argv.end());
    return a;
  }
  bool relay = false;
  std::map<std::string, bool> relayed;  // what each start was asked for

  std::string name_;
  bool ok_, images_;
  std::mutex mu;
  std::map<std::string, Instance> running;
  std::map<std::string, bool> readonly;  // what each start was asked for
  std::map<std::string, std::vector<std::string>> readonly_paths;
  std::map<std::string, fs::path> shared_deps;
  std::map<std::string, fs::path> user;  // the user volume each start was given, read-only
  std::map<std::string, fs::path> source;  // the folder a user-scope lease installs from, read-only (paperboat#259)
  std::vector<std::string> stopped;
  int starts = 0, pulls = 0;
  bool fail_next = false;
};

Manifest manifest(const std::string& name, bool pinned = true, std::vector<std::string> modes = {"station", "session", "exec"}) {
  Manifest m;
  m.name = name;
  m.version = "1.0.0";
  m.protocol = "paperboat-runtime/0";
  m.modes = modes;
  m.image_ref = "example.org/" + name + ":1.0.0";
  if (pinned) m.image_digest = "sha256:" + std::string(64, 'a');
  m.entry = {{"station", {"serve"}}, {"session", {"repl"}}};
  m.mounts = {{"project", "/work/project"}, {"deps", "/work/deps"}, {"shared_deps", "/work/shared-deps"}, {"user", "/work/user"}, {"source", "/work/source"}, {"work", "/work/out"}, {"ipc", "/run/pb"}};
  m.native_requires = "sh";
  m.native_entry = {{"station", {"sh"}}};
  return m;
}

struct Rig {
  Fake* podman = nullptr;
  Fake* native = nullptr;
  std::vector<json> events;
  std::mutex events_mutex;
  std::function<void(const json&)> on_event;  // on the emitting thread, before the event is kept
  std::unique_ptr<Manager> manager;
  fs::path state = temp_dir("pb-manager-test-");
  std::chrono::steady_clock::time_point clock = std::chrono::steady_clock::now();  // re-interrupts': moved by the test alone

  explicit Rig(std::chrono::seconds idle = std::chrono::seconds(300), bool podman_ok = true, bool images = true) {
    Catalog c;
    c.add(manifest("julia"));
    c.add(manifest("loose", false));
    c.add(manifest("only-session", true, {"session"}));
    Manifest sealed = manifest("sealed", true, {"exec"});  // as wasm-build: the project and the work folder only
    sealed.mounts["lib"] = "/opt/pb";
    sealed.mounts_only = {"project", "work"};
    c.add(sealed);
    std::vector<std::unique_ptr<Backend>> b;
    auto p = std::make_unique<Fake>("podman", podman_ok, images);
    auto n = std::make_unique<Fake>("native");
    podman = p.get();
    native = n.get();
    b.push_back(std::move(p));
    b.push_back(std::move(n));
    ManagerOptions o;
    o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
    o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
    o.daemon_id = "boot:42";
    o.state = state;
    o.idle_timeout = idle;
    o.backend_order = {"podman", "native"};
    o.reinterrupt_after = std::chrono::milliseconds(50);
    o.reinterrupt_for = std::chrono::milliseconds(400);
    o.now = [this] { return clock; };
    manager = std::make_unique<Manager>(std::move(c), std::move(b), o, [this](const json& e) {
      if (on_event) on_event(e);
      std::lock_guard lock(events_mutex);
      events.push_back(e);
    });
  }
  ~Rig() {
    manager.reset();
    fs::remove_all(state);
  }
  bool saw(const std::string& event) {
    std::lock_guard lock(events_mutex);
    return std::ranges::any_of(events, [&](const json& e) { return e["event"] == event; });
  }
  AcquireRequest req(const std::string& runtime = "julia", const std::string& mode = "station") {
    AcquireRequest r;
    r.runtime = runtime;
    r.mode = mode;
    return r;
  }
};

}  // namespace

TEST_CASE("a lease carries the daemon's labels and the isolation in effect", "[manager]") {
  Rig rig;
  const json l = rig.manager->acquire(rig.req(), 1);
  CHECK(l["state"] == "running");
  CHECK(l["backend"] == "podman");
  CHECK(l["digest"] == "sha256:" + std::string(64, 'a'));
  REQUIRE(rig.podman->running.size() == 1);
  const auto& labels = rig.podman->running.begin()->second.labels;
  CHECK(labels.at("paperboat.daemon") == "boot:42");
  CHECK(labels.at("paperboat.runtime") == "julia@1.0.0");
  CHECK(l["isolation"].dump().find("--network=none") != std::string::npos);
  CHECK(fs::is_directory(l["ipc"].get<std::string>()));
  CHECK(rig.saw("runtime.started"));
}

TEST_CASE("a released station runtime stays warm and is reused", "[manager]") {
  Rig rig(std::chrono::seconds(1));
  const std::string id = rig.manager->acquire(rig.req(), 1)["id"];
  rig.manager->release(id, 1);
  CHECK(rig.manager->ps()[0]["state"] == "idle");
  const json again = rig.manager->acquire(rig.req(), 2);
  CHECK(again["id"] == id);
  CHECK(rig.podman->starts == 1);
  rig.manager->release(id, 2);
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  rig.manager->tick();
  CHECK(rig.manager->empty());
  CHECK(rig.podman->stopped.size() == 1);
  CHECK(rig.saw("runtime.stopped"));
}

TEST_CASE("a station runtime released with stop ends at once", "[manager]") {
  Rig rig;
  const std::string id = rig.manager->acquire(rig.req(), 1)["id"];
  rig.manager->acquire(rig.req(), 2);
  rig.manager->release(id, 1, true);  // another still holds it: it stays
  CHECK(rig.podman->stopped.empty());
  rig.manager->release(id, 2, true);
  CHECK(rig.manager->empty());
  CHECK(rig.podman->stopped.size() == 1);
}

TEST_CASE("a warm station runtime that exits is removed at once, never reused", "[manager]") {
  Rig rig;
  const std::string id = rig.manager->acquire(rig.req(), 1)["id"];
  rig.manager->release(id, 1);
  REQUIRE(rig.manager->ps()[0]["state"] == "idle");
  rig.podman->running.begin()->second.state = "exited";  // its holder asked it to shut down
  SECTION("at the next tick") {
    rig.manager->tick();
    CHECK(rig.manager->empty());
    CHECK(rig.podman->stopped.size() == 1);  // the container is removed, not left exited
  }
  SECTION("or when acquired again before it") {
    CHECK(rig.manager->acquire(rig.req(), 2)["id"] != id);
    CHECK(rig.podman->stopped.size() == 1);
    CHECK(rig.podman->starts == 2);
  }
}

TEST_CASE("a runtime that starts while a tick lists the backends is not taken for ended", "[manager]") {
  Rig rig;
  rig.manager->acquire(rig.req("julia", "session"), 1);  // a running lease: the tick lists podman
  std::string late;
  rig.podman->while_listing = [&] { late = rig.manager->acquire(rig.req("julia", "session"), 2)["id"]; };
  rig.manager->tick();
  REQUIRE(!late.empty());
  CHECK(!rig.saw("runtime.exited"));
  CHECK(rig.podman->stopped.empty());
  for (const auto& l : rig.manager->ps()) CHECK(l["state"] == "running");
  rig.manager->tick();  // listed now, and running
  CHECK(rig.podman->stopped.empty());
}

TEST_CASE("a station runtime started and released during a listing stays warm", "[manager]") {
  Rig rig;
  rig.manager->acquire(rig.req("julia", "session"), 1);
  rig.podman->while_listing = [&] {
    const std::string id = rig.manager->acquire(rig.req("julia", "station"), 2)["id"];
    rig.manager->release(id, 2);
  };
  rig.manager->tick();
  CHECK(rig.podman->stopped.empty());
}

TEST_CASE("a backend that cannot list its instances leaves its leases as they were", "[manager]") {
  Rig rig;
  rig.manager->acquire(rig.req("julia", "session"), 1);
  const std::string warm = rig.manager->acquire(rig.req("julia", "station"), 2)["id"];
  rig.manager->release(warm, 2);
  rig.podman->unlisted = true;
  rig.manager->tick();
  rig.manager->tick();
  CHECK(!rig.saw("runtime.exited"));
  CHECK(rig.podman->stopped.empty());
  const json ps = rig.manager->ps();
  CHECK(ps.size() == 2);
  for (const auto& l : ps) CHECK(l["unlisted"] == true);
  const auto count = [&](const std::string& event) {
    std::lock_guard lock(rig.events_mutex);
    return std::ranges::count_if(rig.events, [&](const json& e) { return e["event"] == event; });
  };
  CHECK(count("backend.unlisted") == 1);  // said once, not every tick
  CHECK(rig.manager->backends()[0]["listed"] == false);
  rig.podman->unlisted = false;
  rig.manager->tick();
  CHECK(count("backend.listed") == 1);
  CHECK(rig.manager->backends()[0]["listed"] == true);
  CHECK(rig.manager->ps()[0]["unlisted"] == false);
  rig.podman->running.begin()->second.state = "exited";  // listed again: a real end is still seen
  rig.manager->tick();
  CHECK(rig.saw("runtime.exited"));
}

TEST_CASE("a warm station runtime is not stopped when podman ps fails during acquire", "[manager]") {
  Rig rig;
  const std::string warm = rig.manager->acquire(rig.req("julia", "station"), 1)["id"];
  rig.manager->release(warm, 1);
  rig.podman->unlisted = true;
  const json fresh = rig.manager->acquire(rig.req("julia", "station"), 2);
  CHECK(fresh["id"] != warm);  // a new one: the warm one's state is unknown
  CHECK(rig.podman->stopped.empty());
  CHECK(rig.podman->starts == 2);
}

TEST_CASE("session and exec runtimes stop when released, and are never shared", "[manager]") {
  Rig rig;
  const std::string a = rig.manager->acquire(rig.req("julia", "session"), 1)["id"];
  const std::string b = rig.manager->acquire(rig.req("julia", "session"), 2)["id"];
  CHECK(a != b);
  rig.manager->release(a, 1);
  CHECK(rig.podman->stopped.size() == 1);
  rig.manager->drop_client(2);  // a client that goes away releases what it held
  CHECK(rig.manager->empty());
}

TEST_CASE("concurrent acquires of one station key start it once", "[manager]") {
  Rig rig;
  std::vector<std::thread> threads;
  std::vector<std::string> ids(4);
  for (int i = 0; i < 4; ++i)
    threads.emplace_back([&, i] { ids[static_cast<std::size_t>(i)] = rig.manager->acquire(rig.req(), i + 1)["id"]; });
  for (auto& t : threads) t.join();
  CHECK(rig.podman->starts == 1);
  CHECK(std::ranges::all_of(ids, [&](const std::string& s) { return s == ids[0]; }));
  CHECK(rig.manager->ps()[0]["holders"] == 4);
}

TEST_CASE("a failed start is reported and leaves nothing behind", "[manager]") {
  Rig rig;
  rig.podman->fail_next = true;
  CHECK_THROWS_WITH(rig.manager->acquire(rig.req(), 1), ContainsSubstring("boom"));
  CHECK(rig.manager->empty());
  CHECK(rig.saw("runtime.failed"));
  CHECK(rig.manager->acquire(rig.req(), 1)["state"] == "running");  // and the next one works
}

TEST_CASE("errors a user can act on", "[manager]") {
  Rig rig;
  CHECK_THROWS_WITH(rig.manager->acquire(rig.req("nope"), 1), ContainsSubstring("known: julia@1.0.0"));
  CHECK_THROWS_WITH(rig.manager->acquire(rig.req("only-session", "station"), 1), ContainsSubstring("no station mode"));
  CHECK_THROWS_WITH(rig.manager->acquire(rig.req("loose"), 1), ContainsSubstring("not pinned"));
  auto r = rig.req("loose");
  r.allow_unpinned = true;
  CHECK(rig.manager->acquire(r, 1)["state"] == "running");
  auto e = rig.req("julia", "exec");
  CHECK_THROWS_WITH(rig.manager->acquire(e, 1), ContainsSubstring("needs a command"));
  auto p = rig.req();
  p.project = "/definitely/not/here";
  CHECK_THROWS_WITH(rig.manager->acquire(p, 1), ContainsSubstring("project folder not found"));
}

// QA on a Mac (2026-12-15): Malachite's Julia cell said "no backend can run julia@1.11.9: podman: podman is not installed;
// docker: docker info failed: …; native: julia is not on PATH; ", with no word of what to install and a stray "; ".
TEST_CASE("no backend: one sentence of what is missing and what to start or install; each backend's reason apart", "[manager]") {
  const fs::path state = temp_dir("pb-manager-test-");
  Catalog c;
  c.add(manifest("julia"));
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman", false));
  auto docker = std::make_unique<Fake>("docker", false);
  docker->installed = true;  // its daemon is stopped
  b.push_back(std::move(docker));
  b.push_back(std::make_unique<Fake>("native", true, false));  // its program isn't on PATH
  ManagerOptions o;
  o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
  o.daemon_id = "boot:42";
  o.state = state;
  o.backend_order = {"podman", "docker", "native"};
  Manager m(std::move(c), std::move(b), o);
  AcquireRequest r;
  r.runtime = "julia";
  r.mode = "session";
  const std::string said = "julia 1.0.0 can't run here, as docker is installed but not running and there is no podman or sh: start docker, or install podman (podman.io) or julia 1.0.0";
  const std::string detail = "podman: fake is down; docker: docker info failed: Cannot connect; native: sh is not on PATH";
  try {
    m.acquire(r, 1);
    FAIL("acquired");
  } catch (const NoBackend& e) {
    CHECK(std::string(e.what()) == said);
    CHECK(e.runtime == "julia 1.0.0");
    CHECK(e.detail == detail);
  }
  try {
    m.pull("julia", "", nullptr);
    FAIL("pulled");
  } catch (const NoBackend& e) {
    CHECK(std::string(e.what()) == said);
  }
  r.backend = "podman";  // asked for by name: only it
  CHECK_THROWS_WITH(m.acquire(r, 1), "julia 1.0.0 can't run here, as there is no podman: install podman (podman.io)");
  m.stop_all();
  fs::remove_all(state);
}

// QA on a Mac: the Runtimes page said "python 3.12 · ready" while the host's python3, 3.9.6, was what ran
TEST_CASE("runtimes says the version a backend runs when it isn't the manifest's", "[manager]") {
  Rig rig(std::chrono::seconds(300), /*podman_ok=*/false);
  rig.native->version = "3.9.6";
  const json rts = rig.manager->runtimes()["runtimes"];
  const auto julia = std::ranges::find_if(rts, [](const json& r) { return r["name"] == "julia"; });
  REQUIRE(julia != rts.end());
  CHECK((*julia)["version"] == "1.0.0");
  CHECK((*julia)["backends"]["native"] == json{{"usable", true}, {"ready", true}, {"sessions", true}, {"version", "3.9.6"}});
  CHECK_FALSE((*julia)["backends"]["podman"].contains("version"));
}

// paperboat#1: on a Mac a container can't serve a session or a station (the runtime's socket doesn't cross the VM). With
// Docker running and Julia installed, a cell went to a container that never connected (QA on a Mac, 2026-12-15).
namespace {
struct MacRig {
  fs::path state = temp_dir("pb-manager-test-");
  Fake* podman = nullptr;
  Fake* native = nullptr;
  std::unique_ptr<Manager> manager;
  explicit MacRig(bool order_given = false, bool julia_here = true, Manifest extra = {}, const std::string& system = "macos") {
    Catalog c;
    c.add(manifest("julia"));
    c.add(manifest("build", true, {"exec"}));  // as wasm-build: exec only (module build)
    if (!extra.name.empty()) c.add(extra);
    std::vector<std::unique_ptr<Backend>> b;
    auto p = std::make_unique<Fake>("podman");
    auto n = std::make_unique<Fake>("native", true, julia_here);
    podman = p.get();
    native = n.get();
    b.push_back(std::move(p));
    b.push_back(std::move(n));
    ManagerOptions o;
    o.system = system;
    o.order_given = order_given;
    o.daemon_id = "boot:42";
    o.state = state;
    o.backend_order = {"podman", "native"};
    manager = std::make_unique<Manager>(std::move(c), std::move(b), o);
  }
  ~MacRig() {
    manager->stop_all();
    manager.reset();
    fs::remove_all(state);
  }
  AcquireRequest req(const std::string& mode, const std::string& runtime = "julia") {
    AcquireRequest r;
    r.runtime = runtime;
    r.mode = mode;
    if (mode == "exec") r.command = {"true"};
    return r;
  }
};
}  // namespace

TEST_CASE("on a Mac, sessions and stations run natively; exec keeps the containers", "[manager]") {
  MacRig mac;
  CHECK(mac.manager->acquire(mac.req("session"), 1)["backend"] == "native");
  CHECK(mac.manager->acquire(mac.req("station"), 1)["backend"] == "native");
  CHECK(mac.manager->acquire(mac.req("exec", "build"), 1)["backend"] == "podman");  // module build: exec only
  auto named = mac.req("session");
  named.backend = "podman";  // a backend the request names is obeyed
  CHECK(mac.manager->acquire(named, 1)["backend"] == "podman");
  MacRig given(/*order_given=*/true);  // PAPERBOAT_BACKENDS: obeyed as given
  CHECK(given.manager->acquire(given.req("session"), 1)["backend"] == "podman");
}

// QA on a Mac (2026-12-15): with docker running, `package add python` built the venv with the container's Linux Python
// 3.12, and a native session (the Mac's 3.9.6) couldn't import what it added. Packages install where sessions run.
TEST_CASE("on a Mac, what installs a runtime's packages runs where its sessions run", "[manager]") {
  MacRig mac;
  auto folder = mac.req("exec");  // a folder's add or remove: an exec lease of the runtime, with the project
  folder.project = mac.state;
  folder.policy.network = true;
  CHECK(mac.manager->acquire(folder, 1)["backend"] == "native");
  auto user = mac.req("exec");  // the user volume's (pb#257): scope user
  user.scope = "user";
  user.policy.network = true;
  CHECK(mac.manager->acquire(user, 1)["backend"] == "native");
  CHECK(mac.podman->starts == 0);
  auto named = mac.req("exec");
  named.backend = "podman";  // a backend the request names is obeyed
  CHECK(mac.manager->acquire(named, 1)["backend"] == "podman");
  MacRig given(/*order_given=*/true);  // PAPERBOAT_BACKENDS: obeyed as given
  CHECK(given.manager->acquire(given.req("exec"), 1)["backend"] == "podman");
  // a runtime with sessions has no image to pull on a Mac: nothing of podman's is fetched
  CHECK(mac.manager->pull("julia", "", nullptr)["backend"] == "native");
  CHECK(mac.podman->pulls == 0);
  CHECK(mac.manager->pull("build", "", nullptr)["backend"] == "podman");  // the build image still is
}

TEST_CASE("on Linux, a runtime's sessions and packages keep the containers", "[manager]") {
  MacRig linux_(false, true, {}, "linux");
  CHECK(linux_.manager->acquire(linux_.req("session"), 1)["backend"] == "podman");
  CHECK(linux_.manager->acquire(linux_.req("exec"), 1)["backend"] == "podman");
  CHECK(linux_.manager->pull("julia", "", nullptr)["backend"] == "podman");
  CHECK(linux_.manager->runtimes()["runtimes"][0]["backends"]["podman"]["sessions"] == true);
}

TEST_CASE("on a Mac, a session that can't run names only the program to install", "[manager]") {
  Manifest omc = manifest("omc");
  omc.native_requires = "omc";
  omc.native_cannot = {{"macos", "OpenModelica can't run on a Mac yet"}};
  MacRig mac(false, /*julia_here=*/false, omc);
  CHECK_THROWS_WITH(mac.manager->acquire(mac.req("session"), 1), "julia 1.0.0 can't run here, as there is no sh: install julia 1.0.0");
  CHECK_THROWS_WITH(mac.manager->acquire(mac.req("session", "omc"), 1), "omc 1.0.0 can't run here, as OpenModelica can't run on a Mac yet");
  // its packages (Modelica libraries) install where its sessions would run: the same sentence
  CHECK_THROWS_WITH(mac.manager->acquire(mac.req("exec", "omc"), 1), "omc 1.0.0 can't run here, as OpenModelica can't run on a Mac yet");
  CHECK_THROWS_WITH(mac.manager->acquire(mac.req("exec"), 1), "julia 1.0.0 can't run here, as there is no sh: install julia 1.0.0");
}

TEST_CASE("on a Mac, runtimes says a container doesn't run sessions", "[manager]") {
  MacRig mac;
  const json julia = mac.manager->runtimes()["runtimes"][0];
  CHECK(julia["backends"]["podman"]["sessions"] == false);
  CHECK(julia["backends"]["native"]["sessions"] == true);
  MacRig given(/*order_given=*/true);
  CHECK(given.manager->runtimes()["runtimes"][0]["backends"]["podman"]["sessions"] == true);
}

TEST_CASE("container first, native when no container backend works", "[manager]") {
  Rig rig(std::chrono::seconds(300), /*podman_ok=*/false);
  const json l = rig.manager->acquire(rig.req(), 1);
  CHECK(l["backend"] == "native");
  CHECK(rig.native->starts == 1);
  auto only = rig.req();
  only.backend = "podman";
  CHECK_THROWS_WITH(rig.manager->acquire(only, 1), "julia 1.0.0 can't run here, as there is no podman: install podman (podman.io)");
}

TEST_CASE("a missing image is pulled before the start", "[manager]") {
  Rig rig(std::chrono::seconds(300), true, /*images=*/false);
  rig.manager->acquire(rig.req(), 1);
  CHECK(rig.podman->pulls == 1);
  CHECK(rig.saw("runtime.pulled"));
}

TEST_CASE("an instance that exits on its own fails its lease, with its exit code and log", "[manager]") {
  Rig rig;
  const std::string id = rig.manager->acquire(rig.req(), 1)["id"];
  {
    std::lock_guard lock(rig.podman->mu);
    auto& i = rig.podman->running.begin()->second;
    i.state = "exited";
    i.exit_code = 137;
  }
  rig.manager->tick();
  const json l = rig.manager->ps()[0];
  CHECK(l["state"] == "failed");
  CHECK_THAT(l["error"].get<std::string>(), ContainsSubstring("out of memory"));
  CHECK(rig.podman->stopped.size() == 1);
  CHECK_THAT(rig.manager->logs(id, 10), ContainsSubstring("log of pb-julia"));
  CHECK(rig.saw("runtime.exited"));
  rig.manager->release(id, 1);
  CHECK(rig.manager->empty());
}

TEST_CASE("an exec runtime that ends with 0 has exited, not failed", "[manager]") {
  Rig rig;
  auto r = rig.req("julia", "exec");
  r.command = {"true"};
  rig.manager->acquire(r, 1);
  {
    std::lock_guard lock(rig.podman->mu);
    auto& i = rig.podman->running.begin()->second;
    i.state = "exited";
    i.exit_code = 0;
  }
  rig.manager->tick();
  CHECK(rig.manager->ps()[0]["state"] == "exited");
  CHECK(rig.manager->ps()[0]["error"] == "");
}

TEST_CASE("the reaper removes instances of daemons that are gone, and only those", "[manager]") {
  Rig rig;
  rig.podman->running["old"] = Instance{"podman", "old", "running", -1, 1, {{"paperboat.daemon", "boot:7"}}};
  rig.podman->running["alive"] = Instance{"podman", "alive", "running", -1, 1, {{"paperboat.daemon", "boot:8"}}};
  rig.podman->running["mine"] = Instance{"podman", "mine", "running", -1, 1, {{"paperboat.daemon", "boot:42"}}};
  rig.podman->running["foreign"] = Instance{"podman", "foreign", "running", -1, 1, {}};
  const auto removed = rig.manager->reap([](const std::string& id) { return id == "boot:8"; });
  CHECK(removed == std::vector<std::string>{"old"});
  CHECK(rig.podman->running.size() == 3);
  CHECK(rig.saw("runtime.reaped"));
}

TEST_CASE("weakened isolation is announced", "[manager]") {
  Rig rig;
  auto r = rig.req();
  r.policy.network = true;
  const json l = rig.manager->acquire(r, 1);
  CHECK(l["weakened"] == json::array({"network"}));
  CHECK(rig.saw("policy.weakened"));
  CHECK(l["isolation"].dump().find("--network=none") == std::string::npos);
}

TEST_CASE("leases of different projects or policies are different instances", "[manager]") {
  Rig rig;
  const fs::path a = rig.state / "a", b = rig.state / "b";
  fs::create_directories(a);
  fs::create_directories(b);
  auto ra = rig.req(), rb = rig.req();
  ra.project = a;
  rb.project = b;
  const json la = rig.manager->acquire(ra, 1), lb = rig.manager->acquire(rb, 1);
  CHECK(la["id"] != lb["id"]);
  CHECK(la["deps"] != lb["deps"]);  // separate dependency volumes per project
  CHECK(rig.podman->starts == 2);
}

TEST_CASE("volumes lists the package volumes; prune removes those of projects that are gone", "[manager]") {
  Rig rig;
  const fs::path p = rig.state / "proj";
  fs::create_directories(p);
  auto r = rig.req("julia", "session");
  r.project = p;
  const json l = rig.manager->acquire(r, 1);
  rig.manager->release(l["id"], 1);
  const json v = rig.manager->volumes();  // what Packages offers as folders
  REQUIRE(v.size() == 1);
  CHECK(v[0]["project"] == fs::canonical(p).string());  // macOS: /var is /private/var
  CHECK(v[0]["path"] == l["deps"]);
  CHECK(v[0]["exists"] == true);
  fs::remove_all(p);
  CHECK(rig.manager->volumes()[0]["exists"] == false);
  CHECK(rig.manager->prune(true)["removed"].size() == 1);
  CHECK(fs::exists(l["deps"].get<std::string>()));
  rig.manager->prune(false);
  CHECK_FALSE(fs::exists(l["deps"].get<std::string>()));
}

// A user's machine never runs cosign (owner, pb#357): the pinned digest fixes the image's content, and the signer is
// checked in CI when the digest is pinned (scripts/check_runtime_signers.py)
TEST_CASE("a signed runtime is leased by its digest alone: no signature check on the user's machine", "[manager]") {
  Catalog c;
  Manifest m = manifest("signed");
  m.image_signer = "^https://github.com/paperboatlab/";
  c.add(m);
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  ManagerOptions o;
  o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
  o.daemon_id = "boot:1";
  o.state = temp_dir("pb-verify-test-");
  Manager mgr(std::move(c), std::move(b), o);
  AcquireRequest r;
  r.runtime = "signed";
  r.mode = "session";
  const json l = mgr.acquire(r, 1);
  CHECK(l["verified"] == "digest");
  CHECK(l["digest"] == m.image_digest);
  fs::remove_all(o.state);
}

TEST_CASE("a pinned image says its digest fixes it; native runtimes say so", "[manager]") {
  Rig rig;
  CHECK(rig.manager->acquire(rig.req(), 1)["verified"] == "digest");
}

// runtimes.list asked every engine for every runtime's image each time (a `podman image inspect` each, pb#172): one
// that is there is known; a missing one is asked again, so a pull shows.
TEST_CASE("runtimes asks for an image until it is there, then knows it", "[manager]") {
  Rig rig(std::chrono::seconds(300), true, /*images=*/false);
  const auto ready = [&] {
    const json r = rig.manager->runtimes();
    for (const auto& rt : r["runtimes"])
      if (rt["id"] == "julia@1.0.0") return rt["backends"]["podman"]["ready"].get<bool>();
    return false;
  };
  CHECK_FALSE(ready());
  const int missing = rig.podman->image_asks;
  CHECK_FALSE(ready());
  CHECK(rig.podman->image_asks > missing);  // still missing: asked again
  rig.manager->pull("julia", "podman", nullptr);
  CHECK(ready());
  const int there = rig.podman->image_asks;
  CHECK(ready());
  CHECK(rig.podman->image_asks == there);  // known now
}

TEST_CASE("a read-only project is asked of the backend, kept apart, and never writable", "[manager]") {
  Rig rig;
  const fs::path ex = rig.state / "example";
  fs::create_directories(ex);
  auto ro = rig.req(), rw = rig.req();
  ro.project = rw.project = ex;
  ro.readonly = true;
  const json l = rig.manager->acquire(ro, 1), plain = rig.manager->acquire(rw, 1);
  CHECK(l["readonly"] == true);
  CHECK(plain["readonly"] == false);
  CHECK(l["id"] != plain["id"]);  // a station on the folder is not the example's
  CHECK(rig.podman->readonly.at(l["instance"].get<std::string>()));
  CHECK_FALSE(rig.podman->readonly.at(plain["instance"].get<std::string>()));
  CHECK(rig.manager->acquire(ro, 2)["id"] == l["id"]);  // the example's station is shared as usual

  auto both = ro;
  both.policy.writable_project = true;
  CHECK_THROWS_WITH(rig.manager->acquire(both, 1), ContainsSubstring("can't also be writable"));
  auto over = ro;
  over.work = rig.state;  // holds the example
  CHECK_THROWS_WITH(rig.manager->acquire(over, 1), ContainsSubstring("holds the read-only project"));
  auto inside = ro;
  inside.work = ex / "out";  // writable, so the project would be (pb#175)
  CHECK_THROWS_WITH(rig.manager->acquire(inside, 1), ContainsSubstring("inside the read-only project"));
  auto none = rig.req();
  none.readonly = true;
  CHECK_THROWS_WITH(rig.manager->acquire(none, 1), ContainsSubstring("needs a project"));
}

TEST_CASE("natively, a read-only project is sandboxed, or refused where it can't be", "[manager]") {
  Rig rig(std::chrono::seconds(300), /*podman_ok=*/false);
  const fs::path ex = rig.state / "example";
  fs::create_directories(ex);
  auto r = rig.req("julia", "session");
  r.project = ex;
  r.readonly = true;
  std::string why;
  const std::string how = ReadOnlyProject::mechanism(&why);
  if (how.empty()) {
    CHECK_THROWS_WITH(rig.manager->acquire(r, 1), ContainsSubstring("read-only") && ContainsSubstring("podman or docker"));
    return;
  }
  const json l = rig.manager->acquire(r, 1);
  CHECK(l["backend"] == "native");
  CHECK(l["isolation"] == json::array({"native: environment cleaned, project read-only (" + how + ")"}));
  CHECK(rig.native->readonly.at(l["instance"].get<std::string>()));
}

TEST_CASE("a read-only project's container: the project :ro, the work folder the working directory", "[manager]") {
  Manifest m = manifest("julia");
  m.mounts["lib"] = "/opt/pb";
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "session";
  s.name = "pb-x";
  s.project = "/home/u/example";
  s.work = "/state/leases/1/work";
  s.readonly = true;
  const auto f = isolation_flags(s, "podman", false);
  CHECK(std::ranges::find(f, "/home/u/example:/work/project:ro") != f.end());
  const auto wd = std::ranges::find(f, "--workdir");
  REQUIRE(wd != f.end());
  CHECK(*(wd + 1) == "/work/out");
  const auto cmd = make_oci_backend("podman", "/usr/bin/podman")->command(s);
  CHECK(std::ranges::find(cmd, "PAPERBOAT_READONLY=1") != cmd.end());
  s.deps = "/state/deps/julia-1-11/abc-ro";
  s.shared_deps = "/state/deps/julia-1-11/shared";
  const auto sf = isolation_flags(s, "podman", false);
  CHECK(std::ranges::find(sf, "/state/deps/julia-1-11/abc-ro:/work/deps:rw") != sf.end());
  CHECK(std::ranges::find(sf, "/state/deps/julia-1-11/shared:/work/shared-deps:ro") != sf.end());  // every project's: read only
  s.readonly = false;
  const auto plain = isolation_flags(s, "podman", false);
  CHECK(std::ranges::find(plain, "--workdir") == plain.end());
  CHECK(std::ranges::find_if(plain, [](const std::string& flag) { return flag.find("/work/user") != std::string::npos; }) == plain.end());
  s.user = "/state/deps/omc-1-27/user";  // the user's packages (pb#257): every lease reads them, none writes them
  const auto uf = isolation_flags(s, "podman", false);
  CHECK(std::ranges::find(uf, "/state/deps/omc-1-27/user:/work/user:ro") != uf.end());
  const auto ul = isolation_flags(s, "podman", true);  // SELinux, the project mounted: labelling is off, never relabelled
  CHECK(std::ranges::find(ul, "/state/deps/omc-1-27/user:/work/user:ro") != ul.end());
}

// A hub the user opened is writable for its cells, but not Malachite's own folder in it (.malachite: its id, settings,
// history bundles, the cells' outputs): readonly_paths, kept by the container's mounts.
TEST_CASE("readonly_paths: inside the project, no symbolic link, kept in a container and said not kept natively", "[manager]") {
  Rig rig;
  const fs::path hub = rig.state / "hub";
  fs::create_directories(hub / ".malachite");
  fs::create_directories(hub / "notes");
  auto r = rig.req("julia", "session");
  r.project = hub;
  r.policy.writable_project = true;
  r.readonly_paths = {".malachite/", "./.malachite", "not-yet"};  // one folder, said twice; one that isn't there
  const json l = rig.manager->acquire(r, 1);
  CHECK(l["readonly_paths"] == json::array({".malachite"}));
  CHECK(rig.podman->readonly_paths.at(l["instance"].get<std::string>()) == std::vector<std::string>{".malachite"});
  auto plain = r;
  plain.readonly_paths = {};
  const json p = rig.manager->acquire(plain, 1);
  CHECK(p["readonly_paths"] == json::array());
  CHECK(rig.podman->readonly_paths.at(p["instance"].get<std::string>()).empty());

  // only a name directly in the project: a deeper one's parent could be renamed from inside, mount and all
  for (const std::string bad : {"../other", "/etc", "", ".", "..", "notes/../../other", "notes/out", ".malachite/out", "a:b", "a,b"}) {
    INFO(bad);
    auto b = r;
    b.readonly_paths = {bad};
    CHECK_THROWS_WITH(rig.manager->acquire(b, 1), ContainsSubstring("not a name directly in the project"));
  }
  fs::create_directory_symlink(hub / ".malachite", hub / "link");
  fs::create_directory_symlink(rig.state, hub / "out-link");
  for (const std::string bad : {"link", "out-link", "link/"}) {  // a mount follows a link wherever it leads
    INFO(bad);
    auto b = r;
    b.readonly_paths = {bad};
    CHECK_THROWS_WITH(rig.manager->acquire(b, 1), ContainsSubstring("symbolic link"));
  }
  auto none = rig.req("julia", "session");
  none.readonly_paths = {".malachite"};
  CHECK_THROWS_WITH(rig.manager->acquire(none, 1), ContainsSubstring("needs a project"));

  // natively the runtime is the user's own process, with no sandbox: nothing keeps them, and the lease says so
  auto n = r;
  n.backend = "native";
  const json nl = rig.manager->acquire(n, 1);
  CHECK(nl["readonly_paths"] == json::array());
  CHECK(nl["isolation"] == json::array({"native: environment cleaned, no sandbox (readonly_paths not kept)"}));
}

TEST_CASE("readonly_paths in a container: each read-only over the read-write project", "[manager]") {
  Manifest m = manifest("julia");
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "session";
  s.name = "pb-x";
  s.project = "/home/u/hub";
  s.readonly_paths = {".malachite", "a b"};
  s.policy.writable_project = true;
  const auto has = [](const std::vector<std::string>& f, const std::string& x) { return std::ranges::find(f, x) != f.end(); };
  for (const std::string engine : {"podman", "docker"}) {
    INFO(engine);
    const auto f = isolation_flags(s, engine, false);
    CHECK(has(f, "/home/u/hub:/work/project:rw"));
    CHECK(has(f, "/home/u/hub/.malachite:/work/project/.malachite:ro"));
    CHECK(has(f, "/home/u/hub/a b:/work/project/a b:ro"));
  }
  s.policy.writable_project = false;  // the project is read-only already: no mount of its own
  const auto ro = isolation_flags(s, "podman", false);
  CHECK(has(ro, "/home/u/hub:/work/project:ro"));
  CHECK_FALSE(has(ro, "/home/u/hub/.malachite:/work/project/.malachite:ro"));
}

TEST_CASE("[mounts] only: a lease gets those host folders and no other (pb#300)", "[manager]") {
  Rig rig;
  const fs::path station = rig.state / "station";
  fs::create_directories(station);
  auto r = rig.req("sealed", "exec");
  r.command = {"sh", "/opt/pb/build-module.sh"};
  r.project = station;
  r.readonly = true;
  r.work = rig.state / "out";
  const json l = rig.manager->acquire(r, 1);
  const auto& iso = l["isolation"];
  std::vector<std::string> mounts;
  for (size_t i = 0; i + 1 < iso.size(); ++i)
    if (iso[i] == "-v") mounts.push_back(iso[i + 1]);
  // the project as the manager names it, canonical (macOS's temp folder is /private/var/...)
  CHECK(mounts == std::vector<std::string>{fs::canonical(station).string() + ":/work/project:ro", (rig.state / "out").string() + ":/work/out:rw"});
  CHECK(l["deps"] == "");
  CHECK(l["user"] == "");
  CHECK_FALSE(fs::exists(rig.state / "deps"));  // no package volume made for it either
  CHECK(rig.podman->user.at(l["instance"].get<std::string>()).empty());
  auto u = rig.req("sealed", "exec");
  u.command = {"true"};
  u.scope = "user";
  CHECK_THROWS_WITH(rig.manager->acquire(u, 1), ContainsSubstring("no package folders"));
}

TEST_CASE("a slow podman ps while a warm runtime is checked holds up nothing else (pb#109)", "[manager]") {
  Rig rig;
  const std::string warm = rig.manager->acquire(rig.req(), 1)["id"];
  rig.manager->release(warm, 1);
  rig.podman->list_delay = std::chrono::milliseconds(1500);
  auto reuse = std::async(std::launch::async, [&] { return rig.manager->acquire(rig.req(), 2)["id"].get<std::string>(); });
  while (!rig.podman->listing) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  const auto t0 = std::chrono::steady_clock::now();
  CHECK(rig.manager->ps().size() == 1);
  rig.manager->release(rig.manager->acquire(rig.req("julia", "session"), 3)["id"], 3);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(500));
  CHECK(reuse.get() == warm);  // still up: handed out
  CHECK(rig.podman->starts == 2);
}

TEST_CASE("a backend whose listings keep failing is passed over, saying why, until one works", "[manager]") {
  Rig rig;
  rig.manager->acquire(rig.req("julia", "session"), 1);  // podman in use: each tick lists it
  rig.podman->unlisted = true;
  for (int i = 1; i < Manager::kUnlistedLimit; ++i) rig.manager->tick();
  CHECK(rig.manager->acquire(rig.req("julia", "session"), 2)["backend"] == "podman");  // not yet
  rig.manager->tick();
  CHECK(rig.saw("backend.unavailable"));
  CHECK(rig.manager->backends()[0]["available"] == false);
  CHECK_THAT(rig.manager->backends()[0]["detail"].get<std::string>(), ContainsSubstring("podman ps"));
  CHECK(rig.manager->acquire(rig.req("julia", "session"), 3)["backend"] == "native");  // the next in order
  auto on_podman = rig.req("julia", "session");
  on_podman.backend = "podman";
  try {
    rig.manager->acquire(on_podman, 4);
    FAIL("acquired");
  } catch (const NoBackend& e) {
    CHECK(std::string(e.what()) == "julia 1.0.0 can't run here, as podman isn't answering: restart podman");
    CHECK_THAT(e.detail, ContainsSubstring("podman ps) failed or timed out"));  // for the log
  }
  rig.podman->unlisted = false;
  rig.manager->tick();
  CHECK(rig.manager->backends()[0]["available"] == true);
  CHECK(rig.manager->acquire(on_podman, 4)["backend"] == "podman");
}

TEST_CASE("an interrupted request still running is interrupted again, never the next one (pb#114)", "[manager]") {
  Rig rig;
  const json l = rig.manager->acquire(rig.req("julia", "session"), 1);
  const std::string id = l["id"];
  const fs::path cell = fs::path(l["ipc"].get<std::string>()) / "cell";  // the runtime's: the request it runs
  const auto again = [&](int times) {
    for (int i = 0; i < times; ++i) {
      rig.clock += std::chrono::milliseconds(60);
      rig.manager->reinterrupt();
    }
    return rig.podman->signals.size();
  };
  SECTION("none named: once") {
    CHECK(rig.manager->interrupt(id));
    CHECK(again(3) == 1);
  }
  SECTION("not before the interval") {
    std::ofstream(cell) << "7";
    CHECK(rig.manager->interrupt(id));
    rig.manager->reinterrupt();
    rig.clock += std::chrono::milliseconds(49);
    rig.manager->reinterrupt();
    CHECK(rig.podman->signals.size() == 1);
    rig.clock += std::chrono::milliseconds(1);
    rig.manager->reinterrupt();
    CHECK(rig.podman->signals.size() == 2);  // at it
  }
  SECTION("the same one goes on: again, for a while") {
    std::ofstream(cell) << "7";
    CHECK(rig.manager->interrupt(id));
    CHECK(again(3) == 4);
    std::string said;
    int n = 0;
    std::ifstream(cell.parent_path() / "interrupting") >> said >> n;
    CHECK(said == "sent");  // "sending" only while the signal is
    CHECK(n == 4);          // the first interrupt and each re-send, counted
    rig.clock += std::chrono::milliseconds(400);
    CHECK(again(3) == 4);  // past reinterrupt_for
    CHECK(rig.podman->signals.back() == std::pair<std::string, int>(l["instance"], 2));
    CHECK(rig.saw("runtime.reinterrupted"));
  }
  SECTION("it ended, and the next one runs: never sent it") {
    std::ofstream(cell) << "7";
    CHECK(rig.manager->interrupt(id));
    CHECK(again(1) == 2);  // a lost one: sent again
    std::ofstream(cell) << "8";
    CHECK(again(3) == 2);
    std::ofstream(cell) << "7";  // a number alone never brings it back
    CHECK(again(2) == 2);
  }
  SECTION("it ended, and none runs") {
    std::ofstream(cell) << "7";
    CHECK(rig.manager->interrupt(id));
    fs::remove(cell);
    CHECK(again(3) == 1);
  }
}

TEST_CASE("one lease's slow kill holds up no other lease's interrupt", "[manager]") {
  Rig rig;
  const std::string a = rig.manager->acquire(rig.req("julia", "session"), 1)["id"];
  const std::string b = rig.manager->acquire(rig.req("julia", "session"), 2)["id"];
  rig.podman->signal_delay = std::chrono::milliseconds(1000);
  auto first = std::async(std::launch::async, [&] { return rig.manager->interrupt(a); });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));  // a's kill under way
  const auto t0 = std::chrono::steady_clock::now();
  CHECK(rig.manager->interrupt(b));
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(1500));  // its own kill, not a's as well
  CHECK(first.get());
}

TEST_CASE("a runtime whose packages are shared has one volume for every project; volumes lists each, prune keeps it", "[manager]") {
  Catalog c;
  Manifest shared = manifest("julia");
  shared.deps_shared = true;
  c.add(shared);
  c.add(manifest("python"));
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  auto* fake = static_cast<Fake*>(b.back().get());
  ManagerOptions o;
  o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
  o.daemon_id = "boot:42";
  o.state = temp_dir("pb-manager-shared-");
  o.backend_order = {"podman"};
  Manager manager(std::move(c), std::move(b), o, [](const json&) {});
  const fs::path a = o.state / "a", bb = o.state / "b";
  fs::create_directories(a);
  fs::create_directories(bb);
  const auto lease = [&](const std::string& runtime, const fs::path& project, bool readonly = false) {
    AcquireRequest r;
    r.runtime = runtime;
    r.mode = "session";
    r.project = project;
    r.readonly = readonly;
    return manager.acquire(r, 1);
  };
  const json ja = lease("julia", a), jb = lease("julia", bb), jb2 = lease("julia", bb), pa = lease("python", a), pb = lease("python", bb);
  CHECK(ja["deps"] == jb["deps"]);  // one Julia depot for both folders
  CHECK(fs::path(ja["deps"].get<std::string>()).filename() == "shared");
  CHECK(pa["deps"] != pb["deps"]);  // Python's stay one each
  // a read-only lease (an example) writes a volume of its own, with the shared one read-only behind it
  const json ro = lease("julia", a, true);
  CHECK(ro["deps"] != ja["deps"]);
  CHECK(fake->shared_deps.at(ro["instance"].get<std::string>()) == fs::path(ja["deps"].get<std::string>()));
  CHECK(fake->shared_deps.at(ja["instance"].get<std::string>()).empty());
  // a project's own volume from before its runtime shared them: nothing uses it, so prune removes it
  const fs::path old = fs::path(ja["deps"].get<std::string>()).parent_path() / "0ld";
  fs::create_directories(old);
  std::ofstream(old / "project.txt") << fs::canonical(bb).string() << "\n";
  // volumes: a row per project the shared one serves (each once), as for one's own
  std::vector<std::string> served;
  for (const auto& v : manager.volumes())
    if (v["path"] == ja["deps"]) {
      CHECK(v["shared"] == true);
      served.push_back(v["project"]);
    }
  std::ranges::sort(served);
  CHECK(served == std::vector<std::string>{fs::canonical(a).string(), fs::canonical(bb).string()});
  // a project gone: its own volume goes with prune, the shared one stays
  for (const auto& l : {ja, jb, jb2, pa, pb, ro}) manager.release(l["id"].get<std::string>(), 1);
  manager.prune(false);
  CHECK(fs::exists(ro["deps"].get<std::string>()));  // a read-only lease's, of a folder still there, stays
  CHECK_FALSE(fs::exists(old));
  fs::remove_all(a);
  manager.prune(false);
  CHECK(fs::exists(ja["deps"].get<std::string>()));
  CHECK_FALSE(fs::exists(pa["deps"].get<std::string>()));
  CHECK_FALSE(fs::exists(ro["deps"].get<std::string>()));
  fs::remove_all(o.state);
}

// User scope (pb#257): a package installed once for the user, in every folder. A user-scope lease (exec, no project) writes
// the runtime's user volume, its shared one when its packages are shared (Julia's depot, with @paperboat in it); every
// other lease of the runtime reads that volume only, as /work/user (Julia's leases have the shared one already).
TEST_CASE("a user-scope lease writes the runtime's user volume; every other lease reads it only", "[manager]") {
  Catalog c;
  Manifest julia = manifest("julia");
  julia.deps_shared = true;
  c.add(julia);
  c.add(manifest("omc"));
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  auto* fake = static_cast<Fake*>(b.back().get());
  ManagerOptions o;
  o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
  o.daemon_id = "boot:42";
  o.state = temp_dir("pb-manager-user-");
  o.backend_order = {"podman"};
  Manager manager(std::move(c), std::move(b), o, [](const json&) {});
  const fs::path a = o.state / "a", bb = o.state / "b";
  fs::create_directories(a);
  fs::create_directories(bb);
  const auto lease = [&](const std::string& runtime, const std::string& mode, const fs::path& project, const std::string& scope = "",
                         bool readonly = false) {
    AcquireRequest r;
    r.runtime = runtime;
    r.mode = mode;
    if (mode == "exec") r.command = {"true"};
    r.project = project;
    r.scope = scope;
    r.readonly = readonly;
    return manager.acquire(r, 1);
  };
  const auto user_of = [&](const json& l) { return fake->user.at(l["instance"].get<std::string>()); };

  const json ou = lease("omc", "exec", {}, "user");
  CHECK(fs::path(ou["deps"].get<std::string>()).filename() == "user");
  CHECK(user_of(ou) == fs::path(ou["deps"].get<std::string>()));  // its deps, and /work/user too: one path in every lease
  const json oa = lease("omc", "session", a), ob = lease("omc", "session", bb), oro = lease("omc", "session", a, "", true), on = lease("omc", "exec", {});
  CHECK(oa["deps"] != ou["deps"]);  // each project keeps its own
  for (const auto& l : {oa, ob, oro, on}) CHECK(user_of(l) == fs::path(ou["deps"].get<std::string>()));  // and reads the user's
  // the lease says where that is on the host, so a client can find a file a runtime names under /work/user (Articula's
  // libraries, articula#190's follow-up)
  for (const auto& l : {ou, oa, ob, oro, on}) CHECK(l["user"] == ou["deps"]);

  const json ja = lease("julia", "session", a), ju = lease("julia", "exec", {}, "user"), jro = lease("julia", "session", a, "", true);
  CHECK(ju["deps"] == ja["deps"]);  // the shared depot is the user volume: @paperboat lives in it
  for (const auto& l : {ja, ju, jro}) CHECK(user_of(l).empty());
  for (const auto& l : {ja, ju, jro}) CHECK(l["user"] == "");  // none apart: the shared depot is in its deps
  CHECK(fake->shared_deps.at(jro["instance"].get<std::string>()) == fs::path(ja["deps"].get<std::string>()));

  // the user scope is no project: volumes has no row for it, and prune never takes it
  for (const auto& v : manager.volumes()) CHECK_FALSE(v["project"].get<std::string>().empty());
  for (const auto& l : {ou, oa, ob, oro, on, ja, ju, jro}) manager.release(l["id"].get<std::string>(), 1);
  fs::remove_all(a);
  fs::remove_all(bb);
  manager.prune(false);
  CHECK(fs::exists(ou["deps"].get<std::string>()));
  CHECK(fs::exists(ja["deps"].get<std::string>()));

  // only for the package scripts: exec, no project, writable
  fs::create_directories(a);
  CHECK_THROWS_WITH(lease("omc", "session", {}, "user"), ContainsSubstring("exec"));
  CHECK_THROWS_WITH(lease("omc", "exec", a, "user"), ContainsSubstring("no project"));
  CHECK_THROWS_WITH(lease("omc", "exec", {}, "everyone"), ContainsSubstring("scope"));

  // a folder to install from (a made package, paperboat#259): read-only, a user-scope lease's only
  const fs::path made = o.state / "made";
  fs::create_directories(made);
  const auto with_source = [&](const std::string& scope, const fs::path& source) {
    AcquireRequest r;
    r.runtime = "omc", r.mode = "exec", r.command = {"true"}, r.scope = scope, r.source = source;
    return manager.acquire(r, 1);
  };
  const json os = with_source("user", made);
  CHECK(fake->source.at(os["instance"].get<std::string>()) == fs::canonical(made));
  manager.release(os["id"].get<std::string>(), 1);
  const json none = lease("omc", "exec", {}, "user");
  CHECK(fake->source[none["instance"].get<std::string>()].empty());  // none unless asked
  manager.release(none["id"].get<std::string>(), 1);
  CHECK_THROWS_WITH(with_source("", made), ContainsSubstring("user-scope"));
  CHECK_THROWS_WITH(with_source("user", o.state / "nowhere"), ContainsSubstring("not found"));
  fs::remove_all(o.state);
}

// The sink can block (a client that stops reading): the manager never holds its lock while it emits (pb#174).
// Each event asks the manager something from another thread: answered at once, or the lock was held.
TEST_CASE("events are emitted with the manager's lock let go", "[manager]") {
  Rig rig;
  std::vector<std::string> held;
  std::vector<std::future<bool>> asks;
  rig.on_event = [&](const json& e) {
    auto ask = std::async(std::launch::async, [&] { return rig.manager->empty(); });
    if (ask.wait_for(std::chrono::seconds(1)) == std::future_status::timeout) held.push_back(e["event"]);
    asks.push_back(std::move(ask));
  };
  auto weak = rig.req();
  weak.policy.network = true;
  const json a = rig.manager->acquire(weak, 1);                 // policy.weakened, runtime.started
  CHECK(rig.manager->acquire(weak, 2)["id"] == a["id"]);        // lease.acquired
  rig.manager->release(a["id"], 2);                             // lease.released
  rig.podman->fail_next = true;
  CHECK_THROWS(rig.manager->acquire(rig.req("julia", "session"), 1));  // runtime.failed
  const json s = rig.manager->acquire(rig.req("julia", "session"), 1);
  rig.podman->running.erase(s["instance"].get<std::string>());  // it ends on its own
  rig.manager->tick();                                          // runtime.exited
  for (const char* e : {"policy.weakened", "runtime.started", "lease.acquired", "lease.released", "runtime.failed", "runtime.exited"})
    CHECK(rig.saw(e));
  CHECK(held.empty());
  for (auto& x : asks) x.wait();
  rig.on_event = nullptr;
}

// A lease's socket is <ipc>/<lease>/runtime.sock, bound as runtime.sock.tmp first. Under macOS's $TMPDIR (49
// characters) the daemon's <socket>.ipc left no room for it in sun_path (103 characters there), so a native session
// often never started (pb#561): a long socket's leases go in a short folder of this user's, one per socket.
TEST_CASE("ipc_dir: a lease's socket always fits sun_path; a short socket keeps <socket>.ipc", "[manager]") {
  const std::size_t room = sizeof(sockaddr_un{}.sun_path) - 1;
  const std::string lease = "/ffffffff-ffffffff/runtime.sock.tmp";  // the longest a lease id gets, in hex
  CHECK(paths::ipc_dir("/run/user/1000/paperboat/control.sock") == "/run/user/1000/paperboat/control.sock.ipc");
  const fs::path mac = "/var/folders/wg/w2ns3ht54p39c7_yyg9gg4140000gn/T/paperboat-501/control.sock";
  const fs::path a = paths::ipc_dir(mac), b = paths::ipc_dir(mac.parent_path() / "other.sock");
  CHECK(a.string().size() + lease.size() <= room);
  CHECK(a.parent_path() == fs::path("/tmp") / ("paperboat-" + std::to_string(getuid())));
  CHECK(a.extension() == ".ipc");
  CHECK(a == paths::ipc_dir(mac));  // the same daemon's, every time
  CHECK(a != b);                    // never another's
  struct stat st{};
  REQUIRE(::lstat(a.parent_path().c_str(), &st) == 0);
  CHECK(S_ISDIR(st.st_mode));
  CHECK((st.st_mode & 077) == 0);
  CHECK(st.st_uid == getuid());
}

#ifndef _WIN32
// The exec transport (paperboat#1): a backend that relays gets the spec's relayed, and a session's socket is the
// relay's, on the host, once the runtime listens in the "container"; the lease's end ends it. An exec lease has none.
TEST_CASE("exec transport: a relaying backend's session is reached through its relay, which ends with the lease", "[manager]") {
  Rig rig;
  const fs::path inner = temp_dir("pb-inner-");  // the container's ipc folder, here
  Manifest m = manifest("relayed", true, {"session", "exec"});
  m.mounts["ipc"] = inner.string();
  Catalog c;
  c.add(m);
  std::vector<std::unique_ptr<Backend>> b;
  auto fake = std::make_unique<Fake>("podman");
  fake->relay = true;
  Fake& podman = *fake;
  b.push_back(std::move(fake));
  ManagerOptions o;
  o.system = "linux";
  o.daemon_id = "boot:42";
  o.state = rig.state / "relayed";
  o.ipc = fs::path("/tmp") / ("pb-relay-ipc-" + std::to_string(::getpid()));  // short enough for a socket, as paperboatd's
  Manager manager(std::move(c), std::move(b), o);

  const json lease = manager.acquire({.runtime = "relayed", .mode = "session"}, 1);
  CHECK(podman.relayed.begin()->second);
  const fs::path outer = fs::path(lease["ipc"].get<std::string>()) / "runtime.sock";
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK_FALSE(fs::exists(outer));  // the runtime doesn't listen yet

  // the runtime: one connection, its bytes back
  const int listen_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  const std::string in_path = (inner / "runtime.sock").string();
  std::memcpy(sa.sun_path, in_path.c_str(), in_path.size() + 1);
  REQUIRE(::bind(listen_fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
  REQUIRE(::listen(listen_fd, 4) == 0);
  std::thread runtime([&] {
    const int c = ::accept(listen_fd, nullptr, nullptr);
    char buf[256];
    for (ssize_t n; (n = ::read(c, buf, sizeof buf)) > 0;) CHECK(::write(c, buf, static_cast<std::size_t>(n)) == n);
    ::close(c);
  });
  for (int i = 0; i < 200 && !fs::exists(outer); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  REQUIRE(fs::exists(outer));
  const int client = ::socket(AF_UNIX, SOCK_STREAM, 0);
  std::memcpy(sa.sun_path, outer.c_str(), outer.string().size() + 1);
  REQUIRE(::connect(client, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
  REQUIRE(::write(client, "ping", 4) == 4);
  char back[4];
  std::size_t got = 0;
  while (got < 4) {
    const ssize_t n = ::read(client, back + got, 4 - got);
    REQUIRE(n > 0);
    got += static_cast<std::size_t>(n);
  }
  CHECK(std::string(back, 4) == "ping");

  manager.release(lease["id"], 1);  // the relay ends: the client reads EOF, the socket is gone
  char eof;
  CHECK(::read(client, &eof, 1) == 0);
  ::close(client);
  runtime.join();
  ::close(listen_fd);
  CHECK_FALSE(fs::exists(outer));

  const json exec = manager.acquire({.runtime = "relayed", .mode = "exec", .command = {"true"}}, 2);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK_FALSE(fs::exists(fs::path(exec["ipc"].get<std::string>()) / "runtime.sock"));  // an exec lease has no socket
  manager.release(exec["id"], 2);
  fs::remove_all(inner);
  fs::remove_all(o.ipc);
}
#endif

// The exec transport's flags: the container's own ipc tmpfs, as its user, in place of the host's folder, and the
// runtime told to offer its socket alone.
TEST_CASE("exec transport: the ipc folder is a tmpfs of the container's, and the runtime offers uds alone", "[manager]") {
  Manifest m = manifest("julia");
  m.mounts["lib"] = "/opt/pb";
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "session";
  s.name = "pb-x";
  s.ipc = "/tmp/pb.ipc/1";
  s.work = "/state/leases/1/work";
  const auto has = [](const std::vector<std::string>& f, const std::string& x) { return std::ranges::find(f, x) != f.end(); };
  const auto mounted = isolation_flags(s, "podman", false);
  CHECK(has(mounted, "/tmp/pb.ipc/1:/run/pb:rw"));
  CHECK_FALSE(has(make_oci_backend("podman", "/usr/bin/podman")->command(s), "PAPERBOAT_TRANSPORTS=uds"));
  s.relayed = true;
  const auto podman = isolation_flags(s, "podman", false);
  CHECK_FALSE(has(podman, "/tmp/pb.ipc/1:/run/pb:rw"));
  CHECK(has(podman, "/run/pb:rw,size=16m,mode=0700,U"));  // podman's U: the container's user, keep-id or not
  const auto docker = isolation_flags(s, "docker", false);
  CHECK(has(docker, "/run/pb:rw,size=16m,mode=0700,uid=" + std::to_string(::getuid()) + ",gid=" + std::to_string(::getgid())));
  CHECK(has(isolation_flags(s, "docker", false, true), "/run/pb:rw,size=16m,mode=0700,uid=0,gid=0"));  // rootless: root in it
  for (const auto& engine : {"podman", "docker"}) {
    const auto b = make_oci_backend(engine, std::string("/usr/bin/") + engine, true);
    CHECK(b->relays());
    CHECK(has(b->command(s), "PAPERBOAT_TRANSPORTS=uds"));
    CHECK(b->exec_command("pb-x", {"perl", "-e", "1"}) ==
          std::vector<std::string>{std::string("/usr/bin/") + engine, "exec", "-i", "pb-x", "perl", "-e", "1"});
  }
  CHECK_FALSE(make_oci_backend("podman", "/usr/bin/podman")->relays());
}

TEST_CASE("exec transport: on by default on a Mac; PAPERBOAT_RUNTIME_TRANSPORT says otherwise", "[manager]") {
  const char* was = std::getenv("PAPERBOAT_RUNTIME_TRANSPORT");
  const std::string before = was ? was : "";
  ::unsetenv("PAPERBOAT_RUNTIME_TRANSPORT");
  CHECK(exec_transport("macos"));
  CHECK_FALSE(exec_transport("linux"));
  ::setenv("PAPERBOAT_RUNTIME_TRANSPORT", "exec", 1);
  CHECK(exec_transport("linux"));
  ::setenv("PAPERBOAT_RUNTIME_TRANSPORT", "mount", 1);
  CHECK_FALSE(exec_transport("macos"));
  if (was) ::setenv("PAPERBOAT_RUNTIME_TRANSPORT", before.c_str(), 1);
  else ::unsetenv("PAPERBOAT_RUNTIME_TRANSPORT");
}
