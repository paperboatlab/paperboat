#include "paperboat/manager.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/sandbox.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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
  std::atomic<int> probes = 0;
  Availability probe() override {
    ++probes;
    if (while_probing) while_probing();
    if (probe_times_out) {  // podman info got no answer: a machine that hangs
      Availability a;
      a.installed = true;
      a.detail = name_ + " is installed but not running";
      a.reason = name_ + " info timed out";
      a.vm = vm;
      a.timed_out = true;
      return a;
    }
    if (installed) return {false, name_ + " is installed but not running", false, false, true, name_ + " info failed: Cannot connect", vm, arch};
    return {ok_, ok_ ? "fake" : "fake is down", rootless, false, false, "", vm, arch};
  }
  bool installed = false;  // here, but not running (set before the manager probes)
  bool rootless = true;    // set before the manager probes
  std::atomic<bool> probe_times_out = false;
  std::function<void()> while_probing;  // during a probe, before it answers (set before another thread may probe)
  std::string vm, arch;    // what it runs in ("Colima"), its CPU
  std::string image_cpu;   // what image_arch() says
  std::string image_arch(const Manifest&) override { return image_cpu; }
  // a machine (podman's on a Mac): nullopt, none to manage; started: "t<n>" after the n-th start
  std::optional<Machine> machine_;
  std::string start_error;
  int machine_starts = 0, machine_stops = 0;
  std::optional<int> others = 0;
  std::optional<Machine> machine() override {
    std::lock_guard lock(mu);
    return machine_;
  }
  std::function<void()> while_starting;  // during a machine start, before it is up
  std::string start_machine(const std::string&) override {
    if (while_starting) while_starting();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));  // long enough for another acquire to race
    std::lock_guard lock(mu);
    ++machine_starts;
    if (!start_error.empty()) return start_error;
    machine_->running = true;  // podman writes LastUp (started) when a machine stops, not when it starts
    vm_boot = boot_unreadable ? "" : "boot-" + std::to_string(machine_starts);
    installed = false;
    ok_ = true;
    return "";
  }
  std::string vm_boot;  // the VM's boot id while it runs ("": can't be read)
  std::string machine_boot_id(const std::string&) override {
    std::lock_guard lock(mu);
    return machine_ && machine_->running ? vm_boot : "";
  }
  std::vector<std::string> shares = {"/Users:/Users", "/private:/private", "/var/folders:/var/folders"};
  std::vector<std::string> machine_shares() override { return shares; }
  bool boot_unreadable = false;  // the VM's boot id can't be read right after a start
  std::string others_asked;  // the daemon id others_running was given
  std::function<std::string(ProcessOutputCallback)> on_init;
  std::string init_machine(ProcessOutputCallback progress) override { return on_init ? on_init(std::move(progress)) : "not supported"; }
  std::string stop_machine(const std::string&) override {
    std::lock_guard lock(mu);
    ++machine_stops;
    machine_->running = false;
    return "";
  }
  std::string machine_asked;  // the machine others_running was asked about
  std::optional<int> others_running(const std::string& own, const std::string& machine) override {
    others_asked = own;
    machine_asked = machine;
    return others;
  }
  std::string pull_error;  // a pull that fails with this as its stderr
  std::string host_version(const Manifest&) override { return version; }
  std::string version;  // natively, the host's interpreter's
  bool can_run(const Manifest& m) const override { return name_ == "native" ? !m.native_requires.empty() : !m.image_ref.empty(); }
  bool has_image(const Manifest&) override {
    ++image_asks;
    return images_;
  }
  std::atomic<int> image_asks = 0;
  std::function<void()> while_pulling;
  ProcessResult pull(const Manifest&, ProcessOutputCallback) override {
    if (while_pulling) while_pulling();
    ++pulls;
    if (!pull_error.empty()) return {125, "", pull_error, false};
    images_ = true;
    return {0, "", "", false};
  }
  std::vector<std::string> command(const LaunchSpec& s) const override { return {"fake", s.name}; }
  std::function<void()> before_start;  // at the start's beginning, holding nothing
  Instance start(const LaunchSpec& s) override {
    if (before_start) before_start();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));  // long enough for a second acquire to race
    std::lock_guard lock(mu);
    if (fail_next) {
      fail_next = false;
      throw std::runtime_error("boom");
    }
    if (!fail_with.empty()) throw std::runtime_error(std::exchange(fail_with, ""));
    Instance i{name_, s.name, "running", -1, 1, s.labels};
    running[s.name] = i;
    readonly[s.name] = s.readonly;
    readonly_paths[s.name] = s.readonly_paths;
    shared_deps[s.name] = s.shared_deps;
    user[s.name] = s.user;
    source[s.name] = s.source;
    relayed[s.name] = s.relayed;
    checks[s.name] = s.checks;
    overlays[s.name] = s.overlays;
    specs[s.name] = s;
    if (on_start) on_start(s);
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
  std::vector<std::string> waited;  // the instances whose end was waited for
  // what `podman wait` is told: set by a test; a waiter gives up after 10 s, so none outlives a failed test for long
  std::shared_ptr<std::atomic<bool>> gone;  // none: nothing is waited for
  std::function<void()> waiter(const std::string& n) override {
    if (!gone) return {};
    std::lock_guard lock(mu);
    waited.push_back(n);
    return [gone = gone] {
      for (int i = 0; i < 2000 && !*gone; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    };
  }
  std::vector<std::pair<std::string, std::string>> cancels;  // runtime.cancel: each instance and work folder asked
  std::vector<std::string> kept;  // what the last cancel was told never to stop
  std::optional<int> cancel(const Instance& i, const std::string& work, const std::vector<std::string>& keep) override {
    std::lock_guard lock(mu);
    cancels.emplace_back(i.name, work);
    kept = keep;
    return 2;
  }
  // the exec transport, with this machine as the "container": `env` runs the relay's perl here
  bool relays() const override { return relay; }
  std::vector<std::string> exec_command(const std::string&, const std::vector<std::string>& argv) const override {
    if (!argv.empty() && argv[0] == "test") return checked_when.empty() ? std::vector<std::string>{"true"} : std::vector<std::string>{"test", "-e", checked_when.string()};
    std::vector<std::string> a = {"env"};
    a.insert(a.end(), argv.begin(), argv.end());
    return a;
  }
  bool relay = false;
  fs::path checked_when;  // set: the container's check has run once this file exists ("": at once)
  std::map<std::string, bool> relayed;  // what each start was asked for
  std::map<std::string, std::vector<std::string>> checks;
  std::map<std::string, std::vector<LaunchSpec::Overlay>> overlays;
  std::map<std::string, LaunchSpec> specs;
  std::function<void(const LaunchSpec&)> on_start;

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
  std::string fail_with;  // the next start throws this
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

  std::int64_t wall = 1'800'000'000;  // the time of day, which outlives a paperboatd: moved by the test alone

  explicit Rig(std::chrono::seconds idle = std::chrono::seconds(300), bool podman_ok = true, bool images = true,
               const std::function<void(ManagerOptions&)>& with = nullptr) {
    Catalog c;
    c.add(manifest("julia"));
    c.add(manifest("loose", false));
    c.add(manifest("only-session", true, {"session"}));
    Manifest sealed = manifest("sealed", true, {"exec"});  // as wasm-build: the project and the work folder only
    sealed.mounts["lib"] = "/opt/pb";
    sealed.mounts_only = {"project", "work"};
    c.add(sealed);
    Manifest imaged = manifest("imaged");  // as julia: an image of its own, in the volume every project shares
    imaged.mounts["lib"] = "/opt/pb";
    imaged.deps_shared = true;
    imaged.precompile = {"build", "{lib}/serve"};
    c.add(imaged);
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
    o.precompile_after = std::chrono::seconds(0);
    o.wall = [this] { return wall; };
    if (with) with(o);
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

// A run of a station beside a window that has it open computed with the modules the window's runtime had read (#917)
TEST_CASE("a station runtime of one's own is given to nobody else, and ends with its release", "[manager]") {
  Rig rig;
  auto own = rig.req("julia", "station");
  own.own = true;
  const std::string window = rig.manager->acquire(rig.req("julia", "station"), 1)["id"];
  const std::string mine = rig.manager->acquire(own, 2)["id"];
  CHECK(mine != window);                                                              // not the one in use
  CHECK(rig.manager->acquire(own, 3)["id"] != mine);                                  // nor another's own
  CHECK(rig.manager->acquire(rig.req("julia", "station"), 4)["id"] == window);        // who doesn't ask shares as before
  rig.manager->release(mine, 2);
  for (const auto& l : rig.manager->ps()) CHECK(l["id"] != mine);  // stopped, not kept warm
  rig.manager->drop_client(3);  // its client went without a word
  CHECK(rig.manager->ps().size() == 1);
  CHECK(rig.manager->ps()[0]["id"] == window);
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

// #388: a paperboatd started from a bare PATH failed later runs with podman's own words alone ("could not find pasta")
TEST_CASE("a program podman didn't find on paperboatd's PATH is said, with what to do", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-standin-");
  std::ofstream(dir / "podman") << "#!/bin/sh\n"
                                   "case \"$1\" in\n"
                                   "  info) echo '{\"host\":{\"security\":{}},\"version\":{}}' ;;\n"
                                   "  run) echo 'Error: could not find pasta, the network namespace can'\\''t be configured: '"
                                   "'exec: \"pasta\": executable file not found in $PATH' >&2; exit 127 ;;\n"
                                   "  ps) echo '[]' ;;\n"
                                   "esac\n";
  fs::permissions(dir / "podman", fs::perms::owner_all);
  Catalog c;
  Manifest julia = manifest("julia");
  julia.mounts["lib"] = "/opt/pb";
  c.add(julia);
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(make_oci_backend("podman", (dir / "podman").string(), false, /*machines=*/false));
  ManagerOptions o;
  o.system = "linux";
  o.daemon_id = "boot:42";
  o.state = dir / "state";
  o.backend_order = {"podman"};
  std::vector<json> events;
  Manager manager(std::move(c), std::move(b), o, [&](const json& e) { events.push_back(e); });
  const std::string sentence = "paperboatd didn't find pasta on its PATH: run `paperboat daemon stop`, then try again";
  AcquireRequest req;
  req.runtime = "julia";
  CHECK_THROWS_WITH(manager.acquire(req, 1), sentence);
  CHECK(std::ranges::any_of(events, [&](const json& e) { return e["event"] == "runtime.failed" && e["error"] == sentence; }));
  CHECK(manager.empty());
  fs::remove_all(dir);
}

TEST_CASE("only a program podman looks up on our PATH counts as not on it", "[manager]") {
  const auto podman = make_oci_backend("podman", "/usr/bin/podman", false, /*machines=*/false);
  CHECK(podman->missing_program("Error: command required for rootless mode with multiple IDs: exec: \"newuidmap\": "
                                "executable file not found in $PATH") == "newuidmap");
  // inside the container: runc's words, and crun's
  CHECK(podman->missing_program("Error: runc: runc create failed: unable to start container process: exec: \"julia\": "
                                "executable file not found in $PATH") == "");
  CHECK(podman->missing_program("Error: crun: executable file `julia` not found in $PATH: No such file or directory") == "");
  CHECK(podman->missing_program("Error: could not find \"netavark\" in one of [/usr/libexec/podman]") == "");
  const std::string words = "exec: \"pasta\": executable file not found in $PATH";
  CHECK(make_oci_backend("docker", "/usr/bin/docker", false, false)->missing_program(words) == "");  // its daemon's PATH
  CHECK(make_oci_backend("podman", "/usr/bin/podman", true, /*machines=*/true)->missing_program(words) == "");  // the VM's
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

std::string g_mac_boot = "mac-boot-1";  // the Mac's boot id the MacRigs see
std::function<void(ManagerOptions&)> g_mac_options;  // what a test changes in the next MacRigs' options
namespace {
// The options the next MacRigs get, for one test case
struct MacOptions {
  explicit MacOptions(std::function<void(ManagerOptions&)> f) { g_mac_options = std::move(f); }
  ~MacOptions() { g_mac_options = nullptr; }
};
}  // namespace

// paperboat#1, the owner's decision of 2026-12-15: a Mac behaves as Linux does. Sessions, stations and what installs
// their packages go to podman, then docker, then natively, saying why.
namespace {
struct MacRig {
  fs::path state;
  Fake* podman = nullptr;
  Fake* docker = nullptr;
  Fake* native = nullptr;
  std::unique_ptr<Manager> manager;
  std::vector<json> events;
  std::mutex events_mutex;
  ManagerOptions o;
  Catalog c;
  // podman: how the podman stand-in is before the manager probes it (nullptr: as it comes, running)
  explicit MacRig(bool order_given = false, bool julia_here = true, Manifest extra = {}, const std::string& system = "macos",
                  const std::function<void(Fake&, Fake&)>& engines = nullptr, fs::path state_ = {}, bool with_docker = false)
      : state(state_.empty() ? temp_dir("pb-manager-test-") : state_) {
    c.add(manifest("julia"));
    c.add(manifest("build", true, {"exec"}));  // as wasm-build: exec only (module build)
    if (!extra.name.empty()) c.add(extra);
    std::vector<std::unique_ptr<Backend>> b;
    auto p = std::make_unique<Fake>("podman");
    auto d = std::make_unique<Fake>("docker");
    auto n = std::make_unique<Fake>("native", true, julia_here);
    podman = p.get();
    docker = d.get();
    native = n.get();
    if (engines) engines(*podman, *docker);
    b.push_back(std::move(p));
    if (with_docker) b.push_back(std::move(d));
    else docker = nullptr;
    b.push_back(std::move(n));
    o.system = system;
    o.order_given = order_given;
    o.daemon_id = "boot:42";
    o.state = state;
    o.backend_order = with_docker ? std::vector<std::string>{"podman", "docker", "native"} : std::vector<std::string>{"podman", "native"};
    o.check_wait = std::chrono::milliseconds(2000);
    o.host_boot = [] { return g_mac_boot; };
    if (g_mac_options) g_mac_options(o);
    manager = std::make_unique<Manager>(c, std::move(b), o, [this](const json& e) {
      std::lock_guard lock(events_mutex);
      events.push_back(e);
    });
  }
  ~MacRig() {
    manager->stop_all();
    manager.reset();
    if (!keep) fs::remove_all(state);
  }
  bool keep = false;  // the state outlives this paperboatd: a restarted one reads it
  std::optional<json> saw(const std::string& event) {
    std::lock_guard lock(events_mutex);
    for (const auto& e : events)
      if (e["event"] == event) return e;
    return std::nullopt;
  }
  int count(const std::string& event) {
    std::lock_guard lock(events_mutex);
    return static_cast<int>(std::ranges::count_if(events, [&](const json& e) { return e["event"] == event; }));
  }
  AcquireRequest req(const std::string& mode, const std::string& runtime = "julia") {
    AcquireRequest r;
    r.runtime = runtime;
    r.mode = mode;
    if (mode == "exec") r.command = {"true"};
    return r;
  }
};

// podman installed on a Mac with its machine stopped (podman info fails until it starts)
void stopped_machine(Fake& podman, Fake&) {
  podman.installed = true;
  podman.vm = "podman machine";
  podman.machine_ = Machine{"podman-machine-default", false, "t0"};
}
}  // namespace

TEST_CASE("on a Mac, sessions, stations and their packages go to podman, as on Linux", "[manager]") {
  MacRig mac;
  CHECK(mac.manager->acquire(mac.req("session"), 1)["backend"] == "podman");
  CHECK(mac.manager->acquire(mac.req("station"), 1)["backend"] == "podman");
  auto folder = mac.req("exec");  // a folder's add or remove
  folder.project = mac.state;
  folder.policy.network = true;
  CHECK(mac.manager->acquire(folder, 1)["backend"] == "podman");
  auto user = mac.req("exec");  // the user volume's (pb#257)
  user.scope = "user";
  user.policy.network = true;
  CHECK(mac.manager->acquire(user, 1)["backend"] == "podman");
  CHECK(mac.manager->pull("julia", "", nullptr)["backend"] == "podman");
  CHECK(mac.manager->runtimes()["runtimes"][0]["backends"]["podman"]["sessions"] == true);
  auto named = mac.req("session");
  named.backend = "native";  // a backend the request names is obeyed
  CHECK(mac.manager->acquire(named, 1)["backend"] == "native");
  // the one place that decides stations (ManagerOptions::stations_in_containers): sent natively, sessions stay
  MacRig native_stations(false, true, {}, "macos", [](Fake&, Fake&) {});
  native_stations.o.stations_in_containers = false;
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  b.push_back(std::make_unique<Fake>("native"));
  Manager m(native_stations.c, std::move(b), native_stations.o);
  CHECK(m.acquire(native_stations.req("station"), 1)["backend"] == "native");
  CHECK(m.acquire(native_stations.req("session"), 1)["backend"] == "podman");
  m.stop_all();
}

TEST_CASE("on a Mac, paperboatd starts a stopped podman machine before the session, and says so", "[manager]") {
  MacRig mac(false, true, {}, "macos", stopped_machine);
  const json l = mac.manager->acquire(mac.req("session"), 1);
  CHECK(l["backend"] == "podman");
  CHECK(l["why_native"] == "");
  CHECK(mac.podman->machine_starts == 1);
  REQUIRE(mac.saw("engine.starting"));
  CHECK((*mac.saw("engine.starting"))["machine"] == "podman-machine-default");
  CHECK(mac.saw("engine.started"));
  // kept in paperboatd's state with the VM's and the Mac's boot ids, so a restarted paperboatd knows it started it
  std::ifstream record(mac.state / "machine.json");
  const json r = json::parse(record);
  CHECK(r == json{{"engine", "podman"}, {"machine", "podman-machine-default"}, {"state", "started"}, {"mac_boot", "mac-boot-1"}, {"last_up", "t0"}, {"vm_boot", "boot-1"}});
  CHECK(mac.manager->acquire(mac.req("station"), 1)["backend"] == "podman");
  CHECK(mac.podman->machine_starts == 1);  // once
  const json backends = mac.manager->backends();
  CHECK(backends[0]["machine"]["started_by_paperboatd"] == true);
}

TEST_CASE("on a Mac, a podman machine that can't start is said, and the order goes on", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    stopped_machine(podman, docker);
    podman.start_error = "Error: krunkit exited unexpectedly with exit code 1";
  });
  const json l = mac.manager->acquire(mac.req("session"), 1);
  CHECK(l["backend"] == "native");
  CHECK(l["why_native"] == "podman's machine podman-machine-default didn't start: Error: krunkit exited unexpectedly with exit code 1");
  REQUIRE(mac.saw("engine.start_failed"));
  CHECK((*mac.saw("engine.start_failed"))["error"] == "Error: krunkit exited unexpectedly with exit code 1");
  CHECK_FALSE(fs::exists(mac.state / "machine.json"));
  CHECK(mac.manager->backends()[0]["reason"] == l["why_native"]);  // runtime list names it, word for word
  // with nothing to fall back on, the refusal says it
  MacRig bare(false, /*julia_here=*/false, {}, "macos", [](Fake& podman, Fake& docker) {
    stopped_machine(podman, docker);
    podman.start_error = "Error: krunkit exited unexpectedly with exit code 1";
  });
  CHECK_THROWS_WITH(bare.manager->acquire(bare.req("session"), 1),
                    ContainsSubstring("podman's machine podman-machine-default didn't start: Error: krunkit exited"));
}

TEST_CASE("on a Mac, podman with no machine yet: offered, never made; natively meanwhile, saying why", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.installed = true;
    podman.vm = "podman machine";
    podman.machine_ = Machine{};
  });
  const json l = mac.manager->acquire(mac.req("session"), 1);
  CHECK(l["backend"] == "native");
  CHECK_THAT(l["why_native"].get<std::string>(), ContainsSubstring("podman has no machine yet: run `paperboat runtime machine init`"));
  REQUIRE(mac.saw("engine.machine_missing"));
  CHECK(*mac.saw("engine.machine_missing") == json{{"event", "engine.machine_missing"}, {"engine", "podman"}, {"download", "936 MB"}, {"disk", "11 GB"}, {"command", "paperboat runtime machine init"}});
  CHECK(mac.podman->machine_starts == 0);
}

// Before any lease asks for it, backends says what to run (the CLI says it of an app whose runtime nothing here runs,
// not "install podman" to one who has it); its info alone failed
TEST_CASE("on a Mac, podman with no machine yet: backends says so with its command before any lease", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.installed = true;
    podman.vm = "podman machine";
    podman.machine_ = Machine{};
  });
  const json b = mac.manager->backends();
  CHECK(b[0]["name"] == "podman");
  CHECK(b[0]["installed"] == true);
  CHECK(b[0]["available"] == false);
  CHECK(b[0]["reason"] == "podman has no machine yet: run `paperboat runtime machine init` (it downloads 936 MB and takes 11 GB of disk)");
  CHECK(mac.podman->machine_starts == 0);
}

TEST_CASE("a runtime that refuses root isn't started on a rootless docker (pb#695)", "[manager]") {
  Manifest m = manifest("norootful");
  m.cannot_rootless_docker = "It can't run in rootless Docker.";
  const bool rootless = GENERATE(true, false);
  MacRig rig(false, true, m, "linux", [&](Fake& podman, Fake& docker) {
    podman.installed = true;  // docker is what would run it
    docker.rootless = rootless; }, {}, true);
  if (rootless) {
    for (const char* mode : {"session", "station"})
      CHECK_THROWS_WITH(rig.manager->acquire(rig.req(mode, "norootful"), 1), m.cannot_rootless_docker);
    CHECK(rig.docker->starts + rig.docker->pulls == 0);
    CHECK(rig.manager->ps().empty());
    CHECK(rig.manager->acquire(rig.req("exec", "norootful"), 1)["backend"] == "docker");  // the caller's command
    CHECK(rig.manager->acquire(rig.req("session"), 1)["backend"] == "docker");  // one that runs as root
  } else {
    CHECK(rig.manager->acquire(rig.req("session", "norootful"), 1)["backend"] == "docker");
  }
}

// A runtime with no release for the Mac (omc, [native] cannot) is refused as its manifest says (#680): podman first, its
// machine's command when podman has none; docker only when it is installed; never "install docker", nor "install podman"
// to one who has it
TEST_CASE("on a Mac, a runtime with no Mac release is refused as its manifest says: podman first, docker only if here", "[manager]") {
  Manifest omc = manifest("omc");
  omc.native_requires = "omc";
  omc.native_cannot = {{"macos", "omc has no Mac release to install: install podman (podman.io), or its Mac pre-release"}};
  const auto refusal = [&](const std::function<void(Fake&, Fake&)>& engines) {
    MacRig mac(false, /*julia_here=*/false, omc, "macos", engines, {}, /*with_docker=*/true);
    try {
      mac.manager->acquire(mac.req("session", "omc"), 1);
    } catch (const std::exception& e) {
      return std::string(e.what());
    }
    return std::string("acquired");
  };
  const auto no_machine = [](Fake& podman) {
    podman.installed = true;
    podman.vm = "podman machine";
    podman.machine_ = Machine{};
  };
  const auto docker_stopped = [](Fake& docker) {
    docker.installed = true;
    docker.vm = "Docker Desktop";
  };
  const std::string init = "podman has no machine yet: run `paperboat runtime machine init` (it downloads 936 MB and takes 11 GB of disk)";
  CHECK(refusal([&](Fake& podman, Fake& docker) {
          no_machine(podman);
          docker.ok_ = false;  // no docker
        }) == "omc 1.0.0 can't run here, as " + init);
  CHECK(refusal([&](Fake& podman, Fake& docker) {
          no_machine(podman);
          docker_stopped(docker);
        }) == "omc 1.0.0 can't run here, as " + init + " and docker is installed but not running: open Docker Desktop");
  CHECK(refusal([&](Fake& podman, Fake& docker) {
          podman.ok_ = false;
          docker_stopped(docker);
        }) == "omc 1.0.0 can't run here, as docker is installed but not running and there is no podman: open Docker Desktop, or install podman (podman.io)");
  CHECK(refusal([](Fake& podman, Fake& docker) {  // no engine at all: the manifest's word
          podman.ok_ = false;
          docker.ok_ = false;
        }) == "omc 1.0.0 can't run here, as omc has no Mac release to install: install podman (podman.io), or its Mac pre-release");
}

TEST_CASE("on a Mac, a stopped Docker Desktop or Colima is never started: natively, saying how to start it", "[manager]") {
  for (const std::string vm : {"Docker Desktop", "Colima"}) {
    MacRig mac(false, true, {}, "macos", [&](Fake& podman, Fake& docker) {
      podman.ok_ = false;  // no podman
      docker.installed = true;
      docker.vm = vm; }, {}, /*with_docker=*/true);
    const json l = mac.manager->acquire(mac.req("session"), 1);
    CHECK(l["backend"] == "native");
    CHECK(l["why_native"] == (vm == "Colima" ? "Colima isn't running: run `colima start`" : "Docker Desktop isn't running: open Docker Desktop"));
    MacRig bare(false, false, {}, "macos", [&](Fake& podman, Fake& docker) {
      podman.ok_ = false;
      docker.installed = true;
      docker.vm = vm; }, {}, true);
    CHECK_THROWS_WITH(bare.manager->acquire(bare.req("session"), 1),
                      "julia 1.0.0 can't run here, as docker is installed but not running and there is no podman or sh: " +
                          std::string(vm == "Colima" ? "run `colima start`" : "open Docker Desktop") + ", or install podman (podman.io) or julia 1.0.0");
  }
  MacRig none(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.ok_ = false; });  // no engine at all
  CHECK(none.manager->acquire(none.req("session"), 1)["why_native"] == "no podman is installed: install podman (podman.io)");
}

TEST_CASE("the machine paperboatd started is stopped when it exits idle, and only that one", "[manager]") {
  const fs::path state = temp_dir("pb-manager-test-");
  const auto running_machine = [](const std::string& boot) {
    return [boot](Fake& podman, Fake&) {
      podman.machine_ = Machine{"podman-machine-default", true, "t1"};
      podman.vm_boot = boot;
    };
  };
  {
    MacRig mac(false, true, {}, "macos", stopped_machine, state);
    mac.keep = true;
    mac.manager->acquire(mac.req("session"), 1);
  }
  {  // a restarted paperboatd still knows it; something else runs there (another paperboatd's too): left running, kept
    MacRig again(false, true, {}, "macos", running_machine("boot-1"), state);
    again.keep = true;
    again.podman->others = 1;
    CHECK_THAT(again.manager->stop_started_machine(), ContainsSubstring("not this paperboatd's: left running"));
    CHECK(again.podman->others_asked == "boot:42");  // only its own containers are left out of the count
    CHECK(again.podman->machine_stops == 0);
    again.podman->others = std::nullopt;  // podman ps failed: in doubt, left running
    CHECK_THAT(again.manager->stop_started_machine(), ContainsSubstring("can't be listed, so it is left running"));
    again.podman->others = 0;
    again.podman->vm_boot = "";  // the boot id can't be read: left running
    CHECK_THAT(again.manager->stop_started_machine(), ContainsSubstring("its boot id can't be read"));
    CHECK(again.podman->machine_stops == 0);
    again.podman->vm_boot = "boot-1";
    CHECK(again.manager->stop_started_machine() == "stopped podman's machine podman-machine-default, which paperboatd started");
    CHECK(again.podman->machine_stops == 1);
    CHECK_FALSE(fs::exists(state / "machine.json"));
  }
  {  // a VM crash or a shutdown, then the user starts it: podman's LastUp is the same, the VM's boot id isn't
    MacRig mac(false, true, {}, "macos", stopped_machine, state);
    mac.keep = true;
    mac.manager->acquire(mac.req("session"), 1);
    mac.podman->vm_boot = "boot-after-a-crash";
    CHECK_THAT(mac.manager->stop_started_machine(), ContainsSubstring("was started again since paperboatd started it: left running"));
    CHECK(mac.podman->machine_stops == 0);
    CHECK_FALSE(fs::exists(state / "machine.json"));
  }
  {  // the Mac restarted since: whatever runs now isn't paperboatd's start
    MacRig mac(false, true, {}, "macos", stopped_machine, state);
    mac.keep = true;
    mac.manager->acquire(mac.req("session"), 1);
    g_mac_boot = "mac-boot-2";
    CHECK_THAT(mac.manager->stop_started_machine(), ContainsSubstring("since this computer started again"));
    g_mac_boot = "mac-boot-1";
    CHECK(mac.podman->machine_stops == 0);
  }
  {  // running when paperboatd found it: never its to stop
    MacRig mac(false, true, {}, "macos", running_machine("boot-9"), state);
    mac.manager->acquire(mac.req("session"), 1);
    CHECK(mac.manager->stop_started_machine().empty());
    CHECK(mac.podman->machine_stops == 0);
  }
}

TEST_CASE("the machine is recorded before its start, so one started is never left on for good", "[manager]") {
  MacRig mac(false, true, {}, "macos", stopped_machine);
  json during;
  mac.podman->while_starting = [&] { during = json::parse(std::ifstream(mac.state / "machine.json")); };
  mac.manager->acquire(mac.req("session"), 1);
  CHECK(during["state"] == "starting");
  // paperboatd went during the start (its record says starting): never stopped on that alone; the next lease (or the
  // next paperboatd's start) completes it with the VM's boot id, and then it is
  json record = {{"engine", "podman"}, {"machine", "podman-machine-default"}, {"state", "starting"}, {"mac_boot", "mac-boot-1"}, {"last_up", "t0"}};
  std::ofstream(mac.state / "machine.json") << record.dump();
  CHECK_THAT(mac.manager->stop_started_machine(), ContainsSubstring("never completed with its boot id, so it is left running"));
  CHECK(mac.podman->machine_stops == 0);
  mac.manager->acquire(mac.req("session"), 2);
  CHECK(json::parse(std::ifstream(mac.state / "machine.json"))["vm_boot"] == "boot-1");
  CHECK(mac.manager->stop_started_machine() == "stopped podman's machine podman-machine-default, which paperboatd started");
}

TEST_CASE("a start completed later never takes the user's restart for paperboatd's", "[manager]") {
  // the boot id can't be read after paperboatd's start; the user stops and starts the machine; the next lease reads
  // the user's boot id: podman's LastUp changed with that stop, so the record goes and the machine is left running
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    stopped_machine(podman, docker);
    podman.boot_unreadable = true;
  });
  mac.manager->acquire(mac.req("session"), 1);
  CHECK(json::parse(std::ifstream(mac.state / "machine.json"))["state"] == "starting");
  {
    std::lock_guard lock(mac.podman->mu);
    mac.podman->machine_->started = "the user's stop";
    mac.podman->vm_boot = "the user's boot";
  }
  mac.manager->acquire(mac.req("session"), 2);
  CHECK_FALSE(fs::exists(mac.state / "machine.json"));
  CHECK(mac.manager->stop_started_machine().empty());
  CHECK(mac.podman->machine_stops == 0);
}

TEST_CASE("a start whose boot id couldn't be read never stops a machine the user restarted", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    stopped_machine(podman, docker);
    podman.boot_unreadable = true;
  });
  mac.manager->acquire(mac.req("session"), 1);
  CHECK(json::parse(std::ifstream(mac.state / "machine.json"))["state"] == "starting");
  mac.podman->vm_boot = "";  // still unreadable at the idle exit
  CHECK_THAT(mac.manager->stop_started_machine(), ContainsSubstring("left running"));
  CHECK(mac.podman->machine_stops == 0);
}

TEST_CASE("on a Mac, Colima stopped after use: its next session runs natively, saying to start it", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    podman.ok_ = false;
    docker.vm = "Colima"; }, {}, /*with_docker=*/true);
  CHECK(mac.manager->acquire(mac.req("session"), 1)["backend"] == "docker");
  mac.docker->ok_ = false;  // colima stop: docker info fails, and so does the next start
  mac.docker->installed = true;
  mac.docker->fail_with = "docker could not start julia@1.0.0: Cannot connect to the Docker daemon at unix:///Users/me/.colima/default/docker.sock";
  const json l = mac.manager->acquire(mac.req("session"), 2);
  CHECK(l["backend"] == "native");
  CHECK(l["why_native"] == "Colima isn't running: run `colima start`");
  CHECK(mac.manager->acquire(mac.req("session"), 3)["backend"] == "native");  // and the ones after, at once
  CHECK(mac.docker->starts == 1);
}

TEST_CASE("a probe written for a start is removed if paperboatd stops during that start", "[manager]") {
  MacRig mac;
  const fs::path empty = temp_dir("pb-manager-empty-");
  mac.podman->before_start = [&] {
    CHECK_FALSE(fs::is_empty(empty));
    mac.manager->stop_all();  // paperboatd stopping
  };
  auto in_empty = mac.req("session");
  in_empty.project = empty;
  try {
    mac.manager->acquire(in_empty, 1);
  } catch (...) {
  }
  CHECK(fs::is_empty(empty));
  mac.podman->before_start = nullptr;
  fs::remove_all(empty);
}

TEST_CASE("the first session after a restarted machine uses it, its failed listings forgotten", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.vm = "podman machine";
    podman.machine_ = Machine{"podman-machine-default", true, "t0"};
  });
  const json held = mac.manager->acquire(mac.req("session"), 1);
  {  // the machine stops while a lease is held: its listings fail
    std::lock_guard lock(mac.podman->mu);
    mac.podman->machine_->running = false;
  }
  mac.podman->unlisted = true;
  for (int i = 0; i < Manager::kUnlistedLimit; ++i) mac.manager->tick();
  mac.podman->ok_ = false;
  mac.podman->installed = true;
  mac.podman->while_starting = [&] { mac.podman->unlisted = false; };
  const json l = mac.manager->acquire(mac.req("session"), 2);
  CHECK(mac.podman->machine_starts == 1);
  CHECK(l["backend"] == "podman");
  CHECK(l["why_native"] == "");
  (void)held;
}

TEST_CASE("the advice for an unshared folder gives podman's command only with the default shares, quoted", "[manager]") {
  MacOptions quick([](ManagerOptions& o) { o.share_wait = std::chrono::milliseconds(10); });
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.vm = "podman machine"; });
  const fs::path project = fs::canonical(temp_dir("pb-manager-project-")) / "my models";
  fs::create_directories(project);
  std::ofstream(project / "a.jl") << "1\n";
  auto session = mac.req("session");
  session.project = project;
  // every time (a temporary folder is under the machine's shares on a Mac: looked for once more, refused again)
  mac.podman->before_start = [&] { mac.podman->fail_with = "podman could not start julia@1.0.0: Error: statfs " + project.string() + ": no such file or directory"; };
  CHECK_THROWS_WITH(mac.manager->acquire(session, 1), ContainsSubstring("-v '" + project.string() + ":" + project.string() + "'`"));
  mac.podman->shares = {};  // --help didn't say: no command that would share this folder alone
  try {
    mac.manager->acquire(session, 2);
    FAIL("it started");
  } catch (const std::exception& e) {
    const std::string what = e.what();
    CHECK(what.find("podman machine init") == std::string::npos);
    CHECK_THAT(what, ContainsSubstring("beside its default shares"));
  }
  fs::remove_all(project.parent_path());
}

TEST_CASE("an empty, cut short or hand-made machine.json is removed, never fatal", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.machine_ = Machine{"podman-machine-default", true, "t1"}; });
  for (const std::string text : {"", "{\"engine\": \"podm", "null", "[1]", "{\"engine\": 5, \"machine\": \"x\", \"state\": \"started\", \"mac_boot\": \"m\"}"}) {
    std::ofstream(mac.state / "machine.json") << text;
    CHECK_NOTHROW(mac.manager->stop_started_machine());
    CHECK_NOTHROW(mac.manager->backends());
    CHECK_FALSE(fs::exists(mac.state / "machine.json"));
  }
  CHECK(mac.podman->machine_stops == 0);
}

TEST_CASE("leases at once start a stopped machine once, and probe it once after", "[manager]") {
  MacRig mac(false, true, {}, "macos", stopped_machine);
  const int before = mac.podman->probes;
  std::vector<std::future<json>> all;
  for (int i = 0; i < 8; ++i) all.push_back(std::async(std::launch::async, [&mac, i] { return mac.manager->acquire(mac.req("session"), i + 1); }));
  for (auto& f : all) CHECK(f.get()["backend"] == "podman");
  CHECK(mac.podman->machine_starts == 1);
  CHECK(mac.podman->probes == before + 1);  // the waiters look again once they have the lock, and find it up
}

TEST_CASE("on a Mac, engines are probed again: a machine stopped after use, Colima started as advised", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.vm = "podman machine";
    podman.machine_ = Machine{"podman-machine-default", true, "t0"};
  });
  CHECK(mac.manager->acquire(mac.req("session"), 1)["backend"] == "podman");
  {  // the user stopped the machine: its next lease starts it again
    std::lock_guard lock(mac.podman->mu);
    mac.podman->machine_->running = false;
    mac.podman->ok_ = false;
    mac.podman->installed = true;
  }
  CHECK(mac.manager->acquire(mac.req("session"), 2)["backend"] == "podman");
  CHECK(mac.podman->machine_starts == 1);

  MacRig colima(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    podman.ok_ = false;
    docker.installed = true;
    docker.vm = "Colima"; }, {}, /*with_docker=*/true);
  CHECK(colima.manager->acquire(colima.req("session"), 1)["backend"] == "native");
  colima.docker->installed = false;  // `colima start`, as why_native said
  colima.docker->ok_ = true;
  CHECK(colima.manager->acquire(colima.req("session"), 2)["backend"] == "docker");
}

TEST_CASE("a machine being made is passed over at once, not waited for", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.installed = true;
    podman.vm = "podman machine";
    podman.machine_ = Machine{};
  });
  std::promise<void> release;
  std::atomic<bool> downloading = false;
  auto done = release.get_future().share();
  mac.podman->on_init = [&](ProcessOutputCallback) {
    downloading = true;
    done.wait();  // the 936 MB download
    std::lock_guard lock(mac.podman->mu);
    mac.podman->machine_ = Machine{"podman-machine-default", false, ""};
    return std::string();
  };
  auto init = std::async(std::launch::async, [&] { return mac.manager->init_machine(nullptr); });
  while (!downloading) std::this_thread::yield();
  auto session = std::async(std::launch::async, [&] { return mac.manager->acquire(mac.req("session"), 1); });
  const auto ready = session.wait_for(std::chrono::seconds(20));
  release.set_value();
  REQUIRE(ready == std::future_status::ready);
  const json l = session.get();
  CHECK(l["backend"] == "native");
  CHECK(l["why_native"] == "podman's machine is being made");
  CHECK(init.get()["made"] == true);
  CHECK(mac.manager->init_machine(nullptr)["made"] == false);  // made already: nothing to do
}

namespace {
Manifest python_like() {  // a runtime whose venv is built for one system ([deps] per_system)
  Manifest m = manifest("python");
  m.deps_per_system = {"venv"};
  return m;
}
// requested: installed by name (pip writes REQUESTED), not brought in as another's dependency
void dist_info(const fs::path& venv, const std::string& name, bool requested = true) {
  const fs::path d = venv / "lib" / "python3.12" / "site-packages" / (name + "-1.0.dist-info");
  fs::create_directories(d);
  if (requested) std::ofstream(d / "REQUESTED") << "";
}
}  // namespace

TEST_CASE("on a Mac a container's venv is venv-linux beside its volume, and the Mac's own stays", "[manager]") {
  MacRig mac(false, true, python_like());
  const fs::path project = temp_dir("pb-manager-project-");
  std::ofstream(project / "a.py") << "1\n";
  auto session = mac.req("session", "python");
  session.project = project;
  const json l = mac.manager->acquire(session, 1);
  const auto& overlays = mac.podman->overlays[l["instance"].get<std::string>()];
  const fs::path deps = l["deps"].get<std::string>(), user = l["user"].get<std::string>();
  REQUIRE(overlays.size() == 2);
  // beside the volume, never in it: no session can write where its mount comes from
  CHECK(overlays[0].host == mac.state / "deps-linux" / deps.parent_path().filename() / deps.filename() / "venv");
  CHECK(overlays[0].container == "/work/deps/venv");
  CHECK(overlays[0].own == deps / "venv");
  CHECK_FALSE(overlays[0].readonly);
  CHECK(overlays[1].host == mac.state / "deps-linux" / user.parent_path().filename() / user.filename() / "venv");
  CHECK(overlays[1].container == "/work/user/venv");
  CHECK(overlays[1].readonly);
  CHECK(fs::is_directory(user / "venv"));  // the mount point, made: the engine can't make it in a read-only volume
  // the flags: the volume, then the container's venv over its venv
  LaunchSpec s;
  Manifest m = python_like();
  m.mounts["lib"] = "/opt/pb";
  s.manifest = &m;
  s.mode = "session";
  s.name = "x";
  s.deps = deps;
  s.overlays = overlays;
  const auto cmd = make_oci_backend("podman", "/usr/bin/podman")->command(s);
  const std::string text = json(cmd).dump();
  CHECK(text.find(overlays[0].host.string() + ":/work/deps/venv:rw") != std::string::npos);
  CHECK(text.find(deps.string() + ":/work/deps:rw") < text.find(":/work/deps/venv:rw"));
  // what a session leaves in its volume changes nothing: a link there named like the old place is never mounted
  fs::create_directory_symlink(project, deps / "venv-linux");
  const json again = mac.manager->acquire(session, 2);
  for (const auto& o : mac.podman->overlays[again["instance"].get<std::string>()]) CHECK(o.host.string().find(deps.string()) == std::string::npos);
  // and a container's venv that isn't a real folder is refused, never followed
  fs::remove_all(overlays[0].host);
  fs::create_directory_symlink(project, overlays[0].host);
  CHECK_THROWS_WITH(mac.manager->acquire(session, 3), ContainsSubstring("isn't a folder"));
  MacRig linux_(false, true, python_like(), "linux");  // nothing changes on Linux
  const json ll = linux_.manager->acquire(session, 1);
  CHECK(linux_.podman->overlays[ll["instance"].get<std::string>()].empty());
  fs::remove_all(project);
}

TEST_CASE("prune removes a volume's venv-linux with it, and one whose volume is gone", "[manager]") {
  MacRig mac(false, true, python_like());
  const fs::path project = temp_dir("pb-manager-project-");
  auto session = mac.req("session", "python");
  session.project = project;
  const json l = mac.manager->acquire(session, 1);
  const fs::path deps = l["deps"].get<std::string>();
  const fs::path beside = mac.state / "deps-linux" / deps.parent_path().filename() / deps.filename();
  REQUIRE(fs::is_directory(beside / "venv"));
  mac.manager->stop_all();
  fs::remove_all(project);  // its project is gone: the volume goes, and the venv beside it
  mac.manager->prune(false);
  CHECK_FALSE(fs::exists(deps));
  CHECK_FALSE(fs::exists(beside));
  fs::create_directories(mac.state / "deps-linux" / "python-1-0" / "gone" / "venv");  // its volume removed by hand
  mac.manager->prune(false);
  CHECK_FALSE(fs::exists(mac.state / "deps-linux" / "python-1-0" / "gone"));
}

TEST_CASE("on a Mac a read-only lease reads the folder's container venv, and makes nothing for the folder", "[manager]") {
  MacRig mac(false, true, python_like());
  const fs::path project = temp_dir("pb-manager-project-");
  std::ofstream(project / "a.py") << "1\n";
  auto session = mac.req("session", "python");
  session.project = project;
  auto readonly = session;
  readonly.readonly = true;
  const auto behind = [&](const json& l) {  // what is mounted over the folder's venv, behind the lease's own
    std::vector<LaunchSpec::Overlay> out;
    for (const auto& o : mac.podman->overlays[l["instance"].get<std::string>()])
      if (o.container == "/work/shared-deps/venv") out.push_back(o);
    return out;
  };
  const json first = mac.manager->acquire(readonly, 1);
  const fs::path own = first["deps"].get<std::string>();
  const std::string name = own.filename().string();
  REQUIRE(name.ends_with("-ro"));
  const fs::path folder = own.parent_path() / name.substr(0, name.size() - 3);
  const fs::path beside = mac.state / "deps-linux" / folder.parent_path().filename() / folder.filename();
  CHECK(behind(first).empty());
  CHECK_FALSE(fs::exists(folder));
  CHECK_FALSE(fs::exists(beside));
  // the Mac's own venv alone (of native sessions): hidden, its programs aren't the container's, and nothing is made
  fs::create_directories(folder / "venv");
  const json hidden = mac.manager->acquire(readonly, 2);
  REQUIRE(behind(hidden).size() == 1);
  CHECK(behind(hidden)[0].readonly);
  CHECK(behind(hidden)[0].host != beside / "venv");
  CHECK(fs::is_empty(behind(hidden)[0].host));
  CHECK_FALSE(fs::exists(beside));
  mac.manager->acquire(session, 3);  // a container session of the folder: it has a container's venv now
  const json with = mac.manager->acquire(readonly, 4);
  REQUIRE(behind(with).size() == 1);
  CHECK(behind(with)[0].host == beside / "venv");
  CHECK(behind(with)[0].readonly);
  fs::remove_all(project);
}

TEST_CASE("packages added natively that the container lacks are named once; nothing is installed", "[manager]") {
  Manifest python = python_like();
  python.packages.emplace().kind = "python-package";  // as in Python's own manifest: what an add is called with
  MacRig mac(false, true, python);
  auto user = mac.req("exec", "python");  // what makes the volumes
  user.scope = "user";
  const fs::path volume = mac.manager->acquire(user, 1)["deps"].get<std::string>();
  const fs::path linux_venv = mac.state / "deps-linux" / volume.parent_path().filename() / volume.filename() / "venv";
  dist_info(volume / "venv", "numpy");
  dist_info(volume / "venv", "scipy");
  dist_info(volume / "venv", "pandas");
  dist_info(volume / "venv", "pip");
  // what those brought with them: never named, the add of what needs them brings them again
  dist_info(volume / "venv", "six", /*requested=*/false);
  dist_info(linux_venv, "numpy");
  dist_info(linux_venv, "tzdata", false);  // a dependency there counts as there
  dist_info(volume / "venv", "tzdata");
  const json l = mac.manager->acquire(mac.req("session", "python"), 1);
  REQUIRE(mac.saw("packages.native_only"));
  const json e = *mac.saw("packages.native_only");
  CHECK(e["packages"] == json{"pandas", "scipy"});
  // one line to paste, a command for each: an add takes one package
  CHECK(e["message"] == "pandas and scipy were added for sessions on this Mac, not for containers: paperboat addon add python-package pandas && paperboat addon add python-package scipy");
  mac.manager->acquire(mac.req("session", "python"), 2);
  CHECK(mac.count("packages.native_only") == 1);  // once
  CHECK(mac.podman->pulls == 0);
  (void)l;
}

TEST_CASE("on a Mac, a container checks the user's folder is shared before its runtime starts", "[manager]") {
  MacRig mac;
  const fs::path project = temp_dir("pb-manager-project-");
  std::ofstream(project / "b.txt") << "1\n";
  fs::create_symlink(project / "nowhere", project / "a-link");  // a broken link counts
  auto session = mac.req("session");
  session.project = project;
  const json l = mac.manager->acquire(session, 1);
  const auto first = mac.podman->checks[l["instance"].get<std::string>()];
  REQUIRE(first.size() == 1);  // the first entry the folder gives: never the whole folder read and sorted
  CHECK((first[0] == "/work/project/a-link" || first[0] == "/work/project/b.txt"));
  CHECK(l["checked"] == json{fs::canonical(project).string()});
  CHECK(std::distance(fs::directory_iterator(project), fs::directory_iterator()) == 2);  // nothing written into it
  fs::remove(project / "b.txt");
  CHECK(mac.podman->checks[mac.manager->acquire(session, 1)["instance"].get<std::string>()] == std::vector<std::string>{"/work/project/a-link"});

  // empty and read-only (an example): nothing written, nothing checked
  const fs::path empty = temp_dir("pb-manager-empty-");
  auto ro = mac.req("session");
  ro.project = empty;
  ro.readonly = true;
  CHECK(mac.podman->checks[mac.manager->acquire(ro, 1)["instance"].get<std::string>()].empty());
  CHECK(fs::is_empty(empty));
  // natively nothing is checked, nor on Linux
  auto native = session;
  native.backend = "native";
  CHECK(mac.native->checks[mac.manager->acquire(native, 1)["instance"].get<std::string>()].empty());
  MacRig linux_(false, true, {}, "linux");
  CHECK(linux_.podman->checks[linux_.manager->acquire(session, 1)["instance"].get<std::string>()].empty());
  fs::remove_all(project);
  fs::remove_all(empty);
}

TEST_CASE("an empty folder's probe is written after the pull, kept until the check has run, and removed if the start fails", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.images_ = false; });
  const fs::path empty = temp_dir("pb-manager-empty-");
  const fs::path marker = mac.state / "checked";
  mac.podman->checked_when = marker;
  bool empty_while_pulling = false;
  mac.podman->while_pulling = [&] { empty_while_pulling = fs::is_empty(empty); };
  auto in_empty = mac.req("session");
  in_empty.project = empty;
  auto lease = std::async(std::launch::async, [&] { return mac.manager->acquire(in_empty, 1); });
  while (mac.podman->starts == 0) std::this_thread::yield();
  std::this_thread::sleep_for(std::chrono::milliseconds(200));  // the acquire waits on the check meanwhile
  CHECK(lease.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
  CHECK_FALSE(fs::is_empty(empty));  // the probe stays until the container's check has run
  std::ofstream(marker) << "";
  const json e = lease.get();
  CHECK(empty_while_pulling);
  CHECK(mac.podman->checks[e["instance"].get<std::string>()] == std::vector<std::string>{"/work/project/.paperboat-probe-" + e["id"].get<std::string>()});
  CHECK(fs::is_empty(empty));
  mac.podman->fail_with = "podman could not start julia@1.0.0: Error: crun: boom";  // a start that fails leaves none
  CHECK_THROWS(mac.manager->acquire(in_empty, 2));
  CHECK(fs::is_empty(empty));
  fs::remove_all(empty);
}

#ifdef __linux__
TEST_CASE("a name that isn't UTF-8 is never the one checked", "[manager]") {
  MacRig mac;
  const fs::path project = temp_dir("pb-manager-project-");
  std::ofstream(project / std::string("\xff\xfe")) << "";
  auto session = mac.req("session");
  session.project = project;
  CHECK(mac.podman->checks[mac.manager->acquire(session, 1)["instance"].get<std::string>()].empty());  // nothing it can pass
  std::ofstream(project / "ok.txt") << "";
  const auto checks = mac.podman->checks[mac.manager->acquire(session, 2)["instance"].get<std::string>()];
  CHECK(checks == std::vector<std::string>{"/work/project/ok.txt"});
  fs::remove_all(project);
}
#endif

TEST_CASE("a container whose folder isn't shared fails its lease naming the folder and how to share it", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.vm = "Colima"; });
  const fs::path project = temp_dir("pb-manager-project-");
  std::ofstream(project / "a.jl") << "1\n";
  auto session = mac.req("session");
  session.project = project;
  const auto exited = [&] {
    std::lock_guard lock(mac.podman->mu);
    for (auto& [n, i] : mac.podman->running) i.state = "exited", i.exit_code = kFolderNotShared;
  };
  const json l = mac.manager->acquire(session, 1);
  exited();
  mac.manager->tick();
  json now = mac.manager->ps()[0];
  CHECK(now["state"] == "failed");
  CHECK(now["error"] == "julia 1.0.0 can't see " + fs::canonical(project).string() +
                            ": Colima doesn't share it with its containers; move it under your home folder, which Colima shares, or "
                            "list it under `mounts:` in ~/.colima/default/colima.yaml beside your home folder (a list there replaces "
                            "the default one), then run `colima restart`");
  mac.manager->release(l["id"], 1);
  // the entry it looked for went meanwhile (a lock file): no unshared folder, said as it is
  const json again = mac.manager->acquire(session, 2);
  exited();
  fs::remove(project / "a.jl");
  mac.manager->tick();
  now = mac.manager->ps()[0];
  CHECK_THAT(now["error"].get<std::string>(), ContainsSubstring("a.jl was removed while its container started"));
  (void)again;
  fs::remove_all(project);
}

TEST_CASE("podman machine's refusal of a folder it doesn't share says the same, with the machine's own shares", "[manager]") {
  MacOptions quick([](ManagerOptions& o) { o.share_wait = std::chrono::milliseconds(10); });
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.vm = "podman machine"; });
  const fs::path project = fs::canonical(temp_dir("pb-manager-project-"));
  std::ofstream(project / "a.jl") << "1\n";
  // every time (a temporary folder is under the machine's shares on a Mac: looked for once more, refused again)
  mac.podman->before_start = [&] { mac.podman->fail_with = "podman could not start julia@1.0.0: Error: statfs " + project.string() + ": no such file or directory"; };
  auto session = mac.req("session");
  session.project = project;
  const std::string p = project.string();
  CHECK_THROWS_WITH(mac.manager->acquire(session, 1),
                    "julia 1.0.0 can't see " + p +
                        ": podman's machine doesn't share it with its containers; move it under your home folder, which "
                        "podman's machine shares, or make the machine again sharing it: `podman machine rm` (it removes the machine and every "
                        "image in it), then `podman machine init -v /Users:/Users -v /private:/private -v /var/folders:/var/folders -v " +
                        p + ":" + p + "`");
  fs::remove_all(project);
}

TEST_CASE("the reap removes a folder check's probe that a dead paperboatd left, reading only the state's lease folders", "[manager]") {
  MacRig mac;
  const fs::path folder = temp_dir("pb-manager-empty-");
  const fs::path probe = folder / ".paperboat-probe-dead-1";
  std::ofstream(probe) << "";
  std::ofstream(folder / "kept") << "";  // anything else stays
  fs::create_directories(mac.state / "leases" / "dead-1");
  std::ofstream(mac.state / "leases" / "dead-1" / "probes.txt") << probe.string() << "\n"
                                                                << (folder / "kept").string() << "\n";
  mac.manager->reap([](const std::string&) { return false; });
  CHECK_FALSE(fs::exists(probe));
  CHECK(fs::exists(folder / "kept"));
  CHECK_FALSE(fs::exists(mac.state / "leases" / "dead-1"));
  fs::remove_all(folder);
}

TEST_CASE("what a runtime leaves in the folders it can write never holds up or redirects paperboatd", "[manager]") {
  // an ipc folder is the runtime's (rw in its container): a fifo named probes.txt there, or in a lease folder, must not
  // block the next paperboatd's reap while it holds its lock; a link in a package volume must not be written through
  Rig rig;
  const fs::path ipc = rig.state / "ipc";
  fs::create_directories(ipc / "dead-2");
  REQUIRE(::mkfifo((ipc / "dead-2" / "probes.txt").c_str(), 0600) == 0);
  fs::create_directories(rig.state / "leases" / "dead-3");
  REQUIRE(::mkfifo((rig.state / "leases" / "dead-3" / "probes.txt").c_str(), 0600) == 0);
  ManagerOptions o;
  o.system = "linux";
  o.daemon_id = "boot:43";
  o.state = rig.state;
  o.ipc = ipc;
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  Catalog c;
  c.add(manifest("julia"));
  Manager m(c, std::move(b), o);
  auto reaped = std::async(std::launch::async, [&] { return m.reap([](const std::string&) { return false; }); });
  REQUIRE(reaped.wait_for(std::chrono::seconds(20)) == std::future_status::ready);
  CHECK_FALSE(fs::exists(ipc / "dead-2"));
  // a package volume's project.txt: a link to a file of the user's is replaced, never written through
  const fs::path project = temp_dir("pb-manager-project-");
  const fs::path victim = rig.state / "victim.txt";
  std::ofstream(victim) << "the user's\n";
  AcquireRequest r;
  r.runtime = "julia";
  r.mode = "exec";
  r.command = {"true"};
  r.project = project;
  const fs::path deps = m.acquire(r, 1)["deps"].get<std::string>();
  m.stop_all();
  fs::remove(deps / "project.txt");
  fs::create_symlink(victim, deps / "project.txt");
  REQUIRE(::mkfifo((deps / "projects.txt").c_str(), 0600) == 0);
  auto again = std::async(std::launch::async, [&] {
    m.acquire(r, 2);
    return m.volumes();
  });
  REQUIRE(again.wait_for(std::chrono::seconds(20)) == std::future_status::ready);
  (void)again.get();
  CHECK(std::ifstream(victim).rdbuf() != nullptr);
  std::string text;
  std::getline(std::ifstream(victim) >> std::ws, text);
  CHECK(text == "the user's");
  CHECK_FALSE(fs::is_symlink(deps / "project.txt"));
  m.stop_all();
  fs::remove_all(project);
}

TEST_CASE("nothing runs emulated without saying so", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.arch = "arm64";
    podman.image_cpu = "amd64";
  });
  const json l = mac.manager->acquire(mac.req("session"), 1);
  CHECK(l["emulated"] == "amd64 on arm64");
  REQUIRE(mac.saw("runtime.emulated"));
  CHECK((*mac.saw("runtime.emulated"))["message"] == "julia runs emulated (amd64 on this arm64 Mac): slower");
  mac.manager->acquire(mac.req("session"), 1);
  CHECK(mac.count("runtime.emulated") == 1);
  MacRig native_cpu(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.arch = "arm64";
    podman.image_cpu = "arm64";
  });
  CHECK(native_cpu.manager->acquire(native_cpu.req("session"), 1)["emulated"] == "");
}

TEST_CASE("a failed download is named with the engine's last line, and nothing runs natively instead", "[manager]") {
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.images_ = false;
    podman.pull_error = "Trying to pull docker.io/library/julia...\nError: dial tcp: lookup registry-1.docker.io: no such host\n";
  });
  CHECK_THROWS_WITH(mac.manager->acquire(mac.req("session"), 1),
                    "pull of example.org/julia@sha256:" + std::string(64, 'a') + " failed: Error: dial tcp: lookup registry-1.docker.io: no such host");
  CHECK(mac.saw("runtime.pulling"));
  REQUIRE(mac.saw("runtime.pull_failed"));
  CHECK((*mac.saw("runtime.pull_failed"))["error"] == "Error: dial tcp: lookup registry-1.docker.io: no such host");
  CHECK(mac.native->starts == 0);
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

TEST_CASE("an exec runtime's end cuts the daemon's sleep short, once; a session's isn't waited for", "[manager]") {
  Rig rig;
  rig.podman->gone = std::make_shared<std::atomic<bool>>(false);
  rig.manager->acquire(rig.req(), 1);
  CHECK(rig.podman->waited.empty());
  auto r = rig.req("julia", "exec");
  r.command = {"true"};
  const std::string instance = rig.manager->acquire(r, 1)["instance"];
  CHECK(rig.podman->waited == std::vector<std::string>{instance});
  CHECK_FALSE(rig.manager->wait_exit(std::chrono::milliseconds(1)));
  {
    std::lock_guard lock(rig.podman->mu);
    auto& i = rig.podman->running.at(instance);
    i.state = "exited";
    i.exit_code = 0;
  }
  *rig.podman->gone = true;
  CHECK(rig.manager->wait_exit(std::chrono::seconds(20)));
  rig.manager->tick();
  CHECK(rig.saw("runtime.exited"));
  CHECK_FALSE(rig.manager->wait_exit(std::chrono::milliseconds(1)));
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

TEST_CASE("the reaper leaves the lease folders of another daemon that still runs", "[manager]") {
  Rig rig;  // boot:42
  const fs::path ipc = rig.state / "ipc", leases = rig.state / "leases";
  ManagerOptions o;
  o.system = "linux";
  o.daemon_id = "boot:42";
  o.state = rig.state;
  o.ipc = ipc;
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  Manager m(Catalog{}, std::move(b), o);
  // a lease's name begins with its daemon's pid in hex: 0x1f is 31, which runs; 0x20 is gone; 0x2a is this one's pid,
  // which a daemon before it had
  for (const auto& dir : {leases, ipc})
    for (const char* id : {"1f-1", "20-1", "2a-1", "31", "x"}) {
      fs::create_directories(dir / id / "work");
      std::ofstream(dir / id / "work" / "out.txt") << "result\n";
    }
  m.reap([](const std::string& id) { return id == "boot:31" || id == "boot:42"; });
  for (const auto& dir : {leases, ipc}) {
    INFO(dir.string());
    CHECK(fs::exists(dir / "1f-1" / "work" / "out.txt"));
    for (const char* gone : {"20-1", "2a-1", "31", "x"}) {
      INFO(gone);
      CHECK_FALSE(fs::exists(dir / gone));
    }
  }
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

TEST_CASE("prune keeps the volume of a project on a disk that isn't mounted (pb#202)", "[manager]") {
  Rig rig;
  const fs::path disk = rig.state / "disk";  // where a disk is mounted
  fs::create_directories(disk / "proj");
  auto r = rig.req("julia", "session");
  r.project = disk / "proj";
  const json l = rig.manager->acquire(r, 1);
  rig.manager->release(l["id"], 1);
  const fs::path record = fs::path(l["deps"].get<std::string>()) / "project.txt";
  std::string project, mount;
  {
    std::ifstream f(record);
    std::getline(f, project);
    std::getline(f, mount);
  }
  CHECK_FALSE(mount.empty());
  // the disk unmounted: where it was mounted is an empty folder, no mount point
  std::ofstream(record) << project << "\n"
                        << fs::canonical(disk).string() << "\n";
  fs::remove_all(disk / "proj");
  CHECK(rig.manager->prune(false)["removed"].empty());
  fs::remove_all(disk);  // or the folder goes with it (/run/media, /Volumes)
  CHECK(rig.manager->prune(false)["removed"].empty());
  std::ofstream(record) << project << "\n";  // a volume from before the mount point was recorded
  CHECK(rig.manager->prune(false)["removed"].empty());
  CHECK(fs::exists(record));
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

#ifdef __linux__
namespace {
// What this process has read so far, by every read() (the page cache's too)
long long bytes_read() {
  std::ifstream io("/proc/self/io");
  std::string key;
  long long n = 0;
  while (io >> key >> n)
    if (key == "rchar:") return n;
  return 0;
}
}  // namespace

// The Launcher asks for a running instance's stats every 3 s, and both read far more than they needed (#201)
TEST_CASE("natively, stats reads the instance's own processes and logs the end of its log", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-native-");
  const Manifest m = manifest("julia");
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "exec";
  s.command = {"sh", "-c", "sleep 30 & sleep 30 & wait"};
  s.name = "pb-stats";
  s.work = dir;
  s.log = dir / "log.txt";
  const auto native = make_native_backend(dir / "native");
  native->start(s);
  Stats stats;
  for (int i = 0; i < 100 && stats.pids != 3; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stats = native->stats(s.name);
  }
  CHECK(stats.pids == 3);  // the shell and both of what it started
  long long before = bytes_read();
  native->stats(s.name);
  CHECK(bytes_read() - before < 8 * 1024);  // not the stat of every process there is

  {  // a long log: 32 MiB with no line break, then five lines, the last one unfinished
    std::ofstream log(s.log, std::ios::trunc | std::ios::binary);
    log.seekp(32 << 20);
    log << "\n1\n2\n3\n4\n5";
  }
  before = bytes_read();
  CHECK(native->logs(s.name, 3) == "3\n4\n5\n");
  CHECK(bytes_read() - before < 1 << 20);
  CHECK(native->logs(s.name, 0).empty());
  CHECK(native->logs(s.name, 100).ends_with("\n1\n2\n3\n4\n5\n"));
  CHECK(native->logs(s.name, -1).size() == native->logs(s.name, 100).size());  // as before: all of it
  native->stop(s.name);
  fs::remove_all(dir);
}
#endif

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

// A hub the user opened is writable for its cells, but not Malachite's own folder in it (.paperboat: its id, settings,
// history bundles, the cells' outputs): readonly_paths, kept by the container's mounts.
TEST_CASE("readonly_paths: inside the project, no symbolic link, kept in a container and said not kept natively", "[manager]") {
  Rig rig;
  const fs::path hub = rig.state / "hub";
  fs::create_directories(hub / ".paperboat");
  fs::create_directories(hub / "notes");
  auto r = rig.req("julia", "session");
  r.project = hub;
  r.policy.writable_project = true;
  r.readonly_paths = {".paperboat/", "./.paperboat", "not-yet"};  // one folder, said twice; one that isn't there
  const json l = rig.manager->acquire(r, 1);
  CHECK(l["readonly_paths"] == json::array({".paperboat"}));
  CHECK(rig.podman->readonly_paths.at(l["instance"].get<std::string>()) == std::vector<std::string>{".paperboat"});
  auto plain = r;
  plain.readonly_paths = {};
  const json p = rig.manager->acquire(plain, 1);
  CHECK(p["readonly_paths"] == json::array());
  CHECK(rig.podman->readonly_paths.at(p["instance"].get<std::string>()).empty());

  // only a name directly in the project: a deeper one's parent could be renamed from inside, mount and all
  for (const std::string bad : {"../other", "/etc", "", ".", "..", "notes/../../other", "notes/out", ".paperboat/out", "a:b", "a,b"}) {
    INFO(bad);
    auto b = r;
    b.readonly_paths = {bad};
    CHECK_THROWS_WITH(rig.manager->acquire(b, 1), ContainsSubstring("not a name directly in the project"));
  }
  fs::create_directory_symlink(hub / ".paperboat", hub / "link");
  fs::create_directory_symlink(rig.state, hub / "out-link");
  for (const std::string bad : {"link", "out-link", "link/"}) {  // a mount follows a link wherever it leads
    INFO(bad);
    auto b = r;
    b.readonly_paths = {bad};
    CHECK_THROWS_WITH(rig.manager->acquire(b, 1), ContainsSubstring("symbolic link"));
  }
  auto none = rig.req("julia", "session");
  none.readonly_paths = {".paperboat"};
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
  s.readonly_paths = {".paperboat", "a b"};
  s.policy.writable_project = true;
  const auto has = [](const std::vector<std::string>& f, const std::string& x) { return std::ranges::find(f, x) != f.end(); };
  for (const std::string engine : {"podman", "docker"}) {
    INFO(engine);
    const auto f = isolation_flags(s, engine, false);
    CHECK(has(f, "/home/u/hub:/work/project:rw"));
    CHECK(has(f, "/home/u/hub/.paperboat:/work/project/.paperboat:ro"));
    CHECK(has(f, "/home/u/hub/a b:/work/project/a b:ro"));
  }
  s.policy.writable_project = false;  // the project is read-only already: no mount of its own
  const auto ro = isolation_flags(s, "podman", false);
  CHECK(has(ro, "/home/u/hub:/work/project:ro"));
  CHECK_FALSE(has(ro, "/home/u/hub/.paperboat:/work/project/.paperboat:ro"));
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
  CHECK(mounts == std::vector<std::string>{fs::canonical(station).string() + ":/work/project:ro", fs::canonical(rig.state / "out").string() + ":/work/out:rw"});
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

TEST_CASE("a read-only lease writes a volume of its own, with the folder's read-only behind it; a folder with none gets none", "[manager]") {
  Catalog c;
  c.add(manifest("python"));
  Manifest imaged = manifest("kit");  // an image of its own, in a volume per folder
  imaged.mounts["lib"] = "/opt/pb";
  imaged.precompile = {"build", "{lib}/serve"};
  c.add(imaged);
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  auto* fake = static_cast<Fake*>(b.back().get());
  ManagerOptions o;
  o.system = "linux";  // containers serve every mode (a test of the Mac rule says macos)
  o.daemon_id = "boot:42";
  o.state = temp_dir("pb-manager-readonly-");
  o.backend_order = {"podman"};
  o.precompile_after = std::chrono::seconds(0);
  Manager manager(std::move(c), std::move(b), o, [](const json&) {});
  const fs::path a = o.state / "a";
  fs::create_directories(a);
  const auto lease = [&](const std::string& runtime, bool readonly) {
    AcquireRequest r;
    r.runtime = runtime;
    r.mode = "session";
    r.project = a;
    r.readonly = readonly;
    return manager.acquire(r, 1);
  };
  const auto behind = [&](const json& l) { return fake->shared_deps.at(l["instance"].get<std::string>()); };

  // a folder with no packages yet: nothing is made for it
  const json first = lease("python", true);
  const fs::path own = first["deps"].get<std::string>();
  const std::string name = own.filename().string();
  REQUIRE(name.ends_with("-ro"));
  const fs::path folder = own.parent_path() / name.substr(0, name.size() - 3);
  CHECK_FALSE(fs::exists(folder));
  CHECK(behind(first).empty());
  // an ordinary session of the folder has the volume it always had
  const json ordinary = lease("python", false);
  CHECK(ordinary["deps"] == folder.string());
  CHECK(behind(ordinary).empty());
  // what is installed there is behind a read-only lease's own
  const json again = lease("python", true);
  CHECK(again["deps"] == own.string());
  CHECK(behind(again) == folder);
  // Packages' folders list both, and prune takes both once the folder is gone
  std::vector<std::string> listed;
  for (const auto& v : manager.volumes()) listed.push_back(v["path"].get<std::string>());
  std::ranges::sort(listed);
  CHECK(listed == std::vector<std::string>{folder.string(), own.string()});

  // a runtime with an image of its own: a read-only lease has it built in its own volume, never in the folder's
  lease("kit", false);
  const json k = lease("kit", true);
  const fs::path kit_own = k["deps"].get<std::string>();
  std::ofstream(kit_own / ".paperboat-precompile-podman") << "kit 1";
  manager.tick();
  std::vector<fs::path> built;
  {
    std::lock_guard lock(fake->mu);
    for (const auto& [instance, spec] : fake->specs)
      if (spec.background) built.push_back(spec.deps);
  }
  CHECK(built == std::vector<fs::path>{kit_own});

  manager.stop_all();
  fs::remove_all(a);
  manager.prune(false);
  CHECK_FALSE(fs::exists(folder));
  CHECK_FALSE(fs::exists(own));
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

  AcquireRequest asked;
  asked.runtime = "relayed";
  asked.mode = "session";
  const json lease = manager.acquire(asked, 1);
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

  asked.mode = "exec";
  asked.command = {"true"};
  const json exec = manager.acquire(asked, 2);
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

TEST_CASE("podman's machine is read from `podman machine list`, and what else runs there counted", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-standin-");
  const fs::path podman = dir / "podman";
  std::ofstream(podman) << "#!/bin/sh\n"
                           "echo \"$@\" >> \""
                        << (dir / "calls").string() << "\"\n"
                                                       "case \"$*\" in\n"
                                                       "  'machine list --format json') echo '[{\"Name\":\"other\",\"Default\":false,\"Running\":false,\"LastUp\":\"a\"},"
                                                       "{\"Name\":\"podman-machine-default\",\"Default\":true,\"Running\":true,\"Starting\":false,\"LastUp\":\"2026-12-15T19:30:04+01:00\"}]' ;;\n"
                                                       "  'machine start'*) echo 'Error: krunkit exited unexpectedly' >&2; exit 125 ;;\n"
                                                       "  'machine ssh podman-machine-default cat /proc/sys/kernel/random/boot_id') echo 843657ff-b3ee-48fd-927b-978a98636c96 ;;\n"
                                                       "  'machine init --help') echo '  -v, --volume stringArray     Volumes to mount, source:target (default [/Users:/Users,/private:/private,/var/folders:/var/folders])' ;;\n"
                                                       // a second machine, stopped: its rootful connection can't answer, and is never asked
                                                       "  'system connection list --format json') echo '[{\"Name\":\"podman-machine-default\"},{\"Name\":\"podman-machine-default-root\"},"
                                                       "{\"Name\":\"other\"},{\"Name\":\"other-root\"}]' ;;\n"
                                                       "  '--connection other-root '*) echo 'Error: unable to connect to Podman socket' >&2; exit 125 ;;\n"
                                                       // the user's store: this paperboatd's, another paperboatd's, a build (storage), a paused one, exited ones
                                                       "  'ps -a --external --format json') echo '[{\"Names\":[\"pb-x\"],\"State\":\"running\",\"Labels\":{\"paperboat.daemon\":\"b:1\"}},"
                                                       "{\"Names\":[\"pb-y\"],\"State\":\"running\",\"Labels\":{\"paperboat.daemon\":\"b:2\"}},"
                                                       "{\"Names\":[\"python-working-container\"],\"State\":\"storage\",\"Labels\":null},"
                                                       "{\"Names\":[\"held\"],\"State\":\"paused\",\"Labels\":{}},{\"Names\":[\"old\"],\"State\":\"exited\",\"Labels\":{}}]' ;;\n"
                                                       // the rootful store: one running
                                                       "  '--connection podman-machine-default-root ps -a --external --format json') echo '[{\"Names\":[\"r\"],\"State\":\"running\"}]' ;;\n"
                                                       "esac\n";
  fs::permissions(podman, fs::perms::owner_all);
  const auto b = make_oci_backend("podman", podman.string(), true, /*machines=*/true);
  const auto m = b->machine();
  REQUIRE(m);
  CHECK(m->name == "podman-machine-default");
  CHECK(m->running);
  CHECK(b->start_machine("podman-machine-default") == "Error: krunkit exited unexpectedly");
  CHECK(b->machine_boot_id("podman-machine-default") == "843657ff-b3ee-48fd-927b-978a98636c96");
  CHECK(b->others_running("b:1", "podman-machine-default") == 4);  // another paperboatd's, the build, the paused one, the rootful one
  CHECK(b->machine_shares() == std::vector<std::string>{"/Users:/Users", "/private:/private", "/var/folders:/var/folders"});
  std::ofstream(dir / "podman", std::ios::app) << "";  // a ps that fails: can't say
  CHECK_FALSE(make_oci_backend("podman", (dir / "nothing").string(), true, true)->others_running("b:1", "podman-machine-default"));
  CHECK_FALSE(make_oci_backend("podman", podman.string(), true, /*machines=*/false)->machine());  // Linux: none to manage
  CHECK_FALSE(make_oci_backend("docker", podman.string(), true, true)->machine());               // docker: never started
  fs::remove_all(dir);
}

TEST_CASE("a machine still starting isn't taken for running", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-standin-");
  std::ofstream(dir / "podman") << "#!/bin/sh\n"
                                   "case \"$*\" in\n"
                                   "  'machine list --format json') echo '[{\"Name\":\"m\",\"Default\":true,\"Running\":false,\"Starting\":true,\"LastUp\":\"a\"}]' ;;\n"
                                   "esac\n";
  fs::permissions(dir / "podman", fs::perms::owner_all);
  const auto m = make_oci_backend("podman", (dir / "podman").string(), true, true)->machine();
  REQUIRE(m);
  CHECK(m->name == "m");
  CHECK_FALSE(m->running);
  fs::remove_all(dir);
}

TEST_CASE("the folder check passes its paths as arguments, never as shell text, and exits 86 for a missing one", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-check-");
  const fs::path odd = dir / "it's $(touch PWNED) `x` ;";
  std::ofstream(odd) << "";
  fs::create_symlink(dir / "nowhere", dir / "broken");
  Manifest m = manifest("julia");
  m.mounts["lib"] = "/opt/pb";
  m.entry["session"] = {"echo", "ran"};
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "session";
  s.name = "x";
  const bool marker_was_there = fs::exists("/tmp/.paperboat-checked");
  const auto run = [&](std::vector<std::string> checks) {
    s.checks = std::move(checks);
    auto cmd = make_oci_backend("podman", "/usr/bin/podman")->command(s);
    const auto sh = std::ranges::find(cmd, "sh");
    REQUIRE(sh != cmd.end());
    return ProcessRunner::run_sync(std::vector<std::string>(sh, cmd.end()), dir, {}, std::chrono::seconds(10));
  };
  const auto ok = run({odd.string(), (dir / "broken").string()});
  CHECK(ok.exit_code == 0);
  CHECK(ok.stdout_text == "ran\n");
  CHECK_FALSE(fs::exists(dir / "PWNED"));
  const auto missing = run({odd.string(), (dir / "not shared").string()});
  CHECK(missing.exit_code == kFolderNotShared);
  CHECK(missing.stdout_text.empty());  // the runtime never started
  if (!marker_was_there) fs::remove("/tmp/.paperboat-checked");
  fs::remove_all(dir);
}

TEST_CASE("a machine start that failed is remembered a while: the leases meanwhile share its error, none starts it again", "[manager]") {
  MacOptions options([](ManagerOptions& o) { o.remember_failure = std::chrono::seconds(60); });
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    stopped_machine(podman, docker);
    podman.start_error = "podman machine start podman-machine-default timed out";
  });
  std::vector<std::future<json>> leases;
  for (int i = 0; i < 4; ++i) leases.push_back(std::async(std::launch::async, [&, i] { return mac.manager->acquire(mac.req("session"), i + 1); }));
  for (auto& l : leases) {
    const json got = l.get();
    CHECK(got["backend"] == "native");
    CHECK(got["why_native"] == "podman's machine podman-machine-default didn't start: podman machine start podman-machine-default timed out");
  }
  CHECK(mac.manager->acquire(mac.req("session"), 9)["backend"] == "native");  // after them too
  CHECK(mac.podman->machine_starts == 1);
  CHECK(mac.count("engine.start_failed") == 1);
  // once the while is over, the next lease starts it again
  MacOptions soon([](ManagerOptions& o) { o.remember_failure = std::chrono::seconds(0); });
  MacRig again(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    stopped_machine(podman, docker);
    podman.start_error = "Error: krunkit exited";
  });
  again.manager->acquire(again.req("session"), 1);
  again.manager->acquire(again.req("session"), 2);
  CHECK(again.podman->machine_starts == 2);
}

TEST_CASE("what dead paperboatds left in a machine is reaped once the machine is started", "[manager]") {
  MacRig mac(false, true, {}, "macos", stopped_machine);
  {  // a container of a paperboatd that is gone, in the stopped machine (listed once it runs)
    std::lock_guard lock(mac.podman->mu);
    mac.podman->running["pb-left"] = Instance{"podman", "pb-left", "running", -1, 1, {{"paperboat.daemon", "boot:7"}}};
  }
  const auto alive = [](const std::string& id) { return id == "boot:42"; };
  CHECK(mac.manager->reap(alive).empty());  // paperboatd's start: the machine is stopped, podman passed over
  CHECK(mac.manager->acquire(mac.req("session"), 1)["backend"] == "podman");
  CHECK(mac.podman->machine_starts == 1);
  CHECK(std::ranges::find(mac.podman->stopped, "pb-left") != mac.podman->stopped.end());
  REQUIRE(mac.saw("runtime.reaped"));
  CHECK((*mac.saw("runtime.reaped"))["instance"] == "pb-left");
}

TEST_CASE("PAPERBOAT_BACKENDS=native,podman starts the machine when the native program is missing", "[manager]") {
  MacOptions options([](ManagerOptions& o) { o.backend_order = {"native", "podman"}; });
  MacRig mac(/*order_given=*/true, /*julia_here=*/false, {}, "macos", stopped_machine);
  CHECK(mac.manager->acquire(mac.req("session"), 1)["backend"] == "podman");
  CHECK(mac.podman->machine_starts == 1);
  // with the program there, natively first as asked: nothing started
  MacRig native(true, true, {}, "macos", stopped_machine);
  CHECK(native.manager->acquire(native.req("session"), 1)["backend"] == "native");
  CHECK(native.podman->machine_starts == 0);
}

TEST_CASE("the idle stop asks only the machine it started what else runs there", "[manager]") {
  MacRig mac(false, true, {}, "macos", stopped_machine);
  mac.manager->acquire(mac.req("session"), 1);
  mac.manager->stop_all();
  CHECK(mac.manager->stop_started_machine() == "stopped podman's machine podman-machine-default, which paperboatd started");
  CHECK(mac.podman->machine_asked == "podman-machine-default");
}

TEST_CASE("a probe that timed out is remembered a while: the leases meanwhile don't wait for another", "[manager]") {
  MacOptions options([](ManagerOptions& o) { o.remember_failure = std::chrono::seconds(60); });
  // Colima that hangs (docker info gets no answer), and a podman machine that runs but hangs
  MacRig colima(false, true, {}, "macos", [](Fake& podman, Fake& docker) {
    podman.ok_ = false;
    docker.vm = "Colima";
    docker.probe_times_out = true; }, {}, /*with_docker=*/true);
  MacRig machine(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.vm = "podman machine";
    podman.machine_ = Machine{"podman-machine-default", true, "t0"};
    podman.probe_times_out = true;
  });
  for (int i = 0; i < 3; ++i) {
    CHECK(colima.manager->acquire(colima.req("session"), i + 1)["backend"] == "native");
    CHECK(machine.manager->acquire(machine.req("session"), i + 1)["backend"] == "native");
  }
  CHECK(colima.docker->probes == 1);   // paperboatd's start only
  CHECK(machine.podman->probes == 1);
  CHECK(machine.manager->backends()[0]["reason"] == "podman's machine podman-machine-default isn't answering: podman info timed out");
}

// #687: what paperboatd found at its start stood until it was restarted: docker started as the advice says was never noticed.
TEST_CASE("on Linux an engine started after paperboatd is noticed, and a lease waits for no probe while one runs", "[manager]") {
  // installed, not running as paperboatd starts; native_here: the host's own program is on PATH
  const auto rig = [](bool native_here, const std::function<void(Fake&, Fake&)>& engines) {
    return std::make_unique<MacRig>(false, native_here, Manifest{}, "linux", engines, fs::path{}, /*with_docker=*/true);
  };
  const auto docker_of = [](const json& listed) { return listed[1]; };

  SECTION("docker, no podman: the list says it runs, and the next lease uses it") {
    auto r = rig(false, [](Fake& podman, Fake& docker) { podman.ok_ = false, docker.installed = true; });
    CHECK_THROWS_WITH(r->manager->acquire(r->req("session"), 1), Catch::Matchers::ContainsSubstring("start docker"));
    r->manager->runtimes();
    CHECK(docker_of(r->manager->backends())["available"] == false);
    r->docker->installed = false;  // started
    SECTION("listed") {
      CHECK(r->manager->runtimes()["runtimes"][0]["backends"]["docker"]["usable"] == true);
      CHECK(docker_of(r->manager->backends())["available"] == true);
    }
    SECTION("leased, with no list before") { CHECK(r->manager->acquire(r->req("session"), 1)["backend"] == "docker"); }
    SECTION("pulled, with no list before") { CHECK_NOTHROW(r->manager->pull("julia", "", nullptr)); }
  }
  SECTION("podman that failed, then answers: before the host's own program") {
    auto r = rig(true, [](Fake& podman, Fake& docker) { podman.installed = true, docker.ok_ = false; });
    CHECK(r->manager->acquire(r->req("session"), 1)["backend"] == "native");
    r->podman->installed = false;
    CHECK(r->manager->acquire(r->req("session"), 2)["backend"] == "podman");
  }
  SECTION("an engine runs: a lease probes neither it nor the one that doesn't") {
    auto r = rig(true, [](Fake& podman, Fake&) { podman.installed = true; });
    for (int i = 0; i < 3; ++i) CHECK(r->manager->acquire(r->req("session"), i + 1)["backend"] == "docker");
    CHECK(r->podman->probes == 1);  // paperboatd's start only
    CHECK(r->docker->probes == 1);
  }
  SECTION("one that gives no answer isn't waited for by a lease the host's own program serves") {
    MacOptions soon([](ManagerOptions& o) { o.remember_failure = std::chrono::seconds(0); });
    auto r = rig(true, [](Fake& podman, Fake& docker) { podman.probe_times_out = true, docker.ok_ = false; });
    CHECK(r->manager->acquire(r->req("session"), 1)["backend"] == "native");
    CHECK(r->podman->probes == 1);
    r->podman->probe_times_out = false;
    r->manager->runtimes();  // the list looks
    CHECK(r->manager->acquire(r->req("session"), 2)["backend"] == "podman");
  }
  SECTION("the probe is never under the manager's lock, and those who ask meanwhile share the next") {
    auto r = rig(false, [](Fake& podman, Fake& docker) { podman.ok_ = false, docker.installed = true; });
    std::promise<void> probing, go;
    std::atomic<bool> first = true;
    r->docker->while_probing = [&, gate = go.get_future().share()] {
      if (first.exchange(false)) probing.set_value();
      gate.wait();
    };
    std::vector<std::future<void>> asked;
    const auto ask = [&] { asked.push_back(std::async(std::launch::async, [&] { r->manager->runtimes(); })); };
    ask();
    REQUIRE(probing.get_future().wait_for(std::chrono::seconds(10)) == std::future_status::ready);
    auto ps = std::async(std::launch::async, [&] { return r->manager->ps(); });
    CHECK(ps.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    for (int i = 0; i < 4; ++i) ask();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));  // they wait for the one under way
    go.set_value();
    for (auto& a : asked) a.get();
    CHECK(r->docker->probes <= 1 + 1 + 1);  // the start's, the one under way, and one for all who asked meanwhile
  }
}

// #687: "usable" said true for a runtime whose program isn't on PATH, so an app couldn't tell that Julia can't run
TEST_CASE("natively a runtime is usable only with its program on PATH", "[manager]") {
  for (const bool here : {true, false}) {
    MacRig rig(false, here, {}, "linux", [](Fake& podman, Fake&) { podman.ok_ = false; });
    const json native = rig.manager->runtimes()["runtimes"][0]["backends"]["native"];
    CHECK(native["usable"] == here);
    CHECK(native["ready"] == here);
  }
}

TEST_CASE("runtime list says a runtime runs in podman when its stopped machine would be started, not natively", "[manager]") {
  MacRig mac(false, true, {}, "macos", stopped_machine);
  const json r = mac.manager->runtimes();
  CHECK(r["order"] == json{"podman", "native"});
  const json julia = r["runtimes"][0];
  REQUIRE(julia["id"] == "julia@1.0.0");
  CHECK(julia["backends"]["podman"]["usable"] == true);
  CHECK(julia["backends"]["podman"]["starts_machine"] == true);
  CHECK(mac.podman->machine_starts == 0);  // listed, never started for it
  // one that can't start (no machine yet): natively, as a lease would
  MacRig none(false, true, {}, "macos", [](Fake& podman, Fake&) {
    podman.installed = true;
    podman.vm = "podman machine";
    podman.machine_ = Machine{};
  });
  CHECK(none.manager->runtimes()["runtimes"][0]["backends"]["podman"]["usable"] == false);
}

TEST_CASE("a folder the machine shares but can't find yet (removed and made again) is looked for once more", "[manager]") {
  MacOptions options([](ManagerOptions& o) { o.share_wait = std::chrono::milliseconds(10); });
  MacRig mac(false, true, {}, "macos", [](Fake& podman, Fake&) { podman.vm = "podman machine"; });
  const fs::path project = fs::canonical(temp_dir("pb-manager-project-"));
  std::ofstream(project / "a.md") << "1\n";
  const std::string root = project.parent_path().string();
  mac.podman->shares = {root + ":" + root};
  int tries = 0;
  mac.podman->before_start = [&] { ++tries; };
  // podman's machine, for ~5 s after the folder was made again: the error of a folder it doesn't share
  mac.podman->fail_with = "podman could not start julia@1.0.0: statfs " + project.string() + ": no such file or directory";
  auto session = mac.req("session");
  session.project = project;
  CHECK(mac.manager->acquire(session, 1)["backend"] == "podman");
  CHECK(tries == 2);
  // a folder it doesn't share: refused at once, as before
  mac.podman->shares = {"/elsewhere:/elsewhere"};
  mac.podman->fail_with = "podman could not start julia@1.0.0: statfs " + project.string() + ": no such file or directory";
  tries = 0;
  CHECK_THROWS_WITH(mac.manager->acquire(session, 2), ContainsSubstring("can't see " + project.string()));
  CHECK(tries == 1);
  fs::remove_all(project);
}

TEST_CASE("this computer's boot id is its boot's UUID, which setting the clock doesn't change", "[manager]") {
  // macOS: kern.bootsessionuuid; kern.boottime moved with the clock, and a running Mac seemed to have restarted
  const std::string id = paths::boot_id();
  CHECK(id.size() == 36);
  CHECK(id.find_first_not_of("0123456789abcdefABCDEF-") == std::string::npos);
  CHECK(paths::boot_id() == id);
}

TEST_CASE("runtime.cancel: only a holder, the work folder as the runtime sees it, said as an event", "[manager]") {
  Rig rig;
  const json l = rig.manager->acquire(rig.req("julia", "session"), 1);
  CHECK_THROWS_WITH(rig.manager->cancel(l["id"], 2), ContainsSubstring("only a client holding lease"));
  CHECK(rig.podman->cancels.empty());
  CHECK(rig.manager->cancel(l["id"], 1) == json{{"lease", l["id"]}, {"stopped", 2}});
  REQUIRE(rig.podman->cancels.size() == 1);
  CHECK(rig.podman->cancels[0] == std::pair<std::string, std::string>{l["instance"].get<std::string>(), "/work/out"});  // its mount, in the container
  CHECK(rig.saw("runtime.cancelled"));
  CHECK(rig.podman->kept.empty());  // julia names none of its own
  auto native = rig.req("julia", "session");
  native.backend = "native";
  const json n = rig.manager->acquire(native, 1);
  rig.manager->cancel(n["id"], 1);
  CHECK(rig.native->cancels.back().second == n["work"].get<std::string>());  // natively, the host's folder
  CHECK_THROWS_WITH(rig.manager->cancel("nope", 1), "no lease nope");
}

// ── a runtime's precompiled image (paperboat#661) ──

namespace {

// Sessions and stations of "imaged", whose runtime asks for an image in its volume, and the builds they bring
struct Images : Rig {
  fs::path project = state / "project";
  explicit Images(const std::function<void(ManagerOptions&)>& with = nullptr) : Rig(std::chrono::seconds(300), true, true, with) {
    fs::create_directories(project);
  }
  json lease(int client = 1, const std::string& mode = "station", bool readonly = false) {
    AcquireRequest r = req("imaged", mode);
    r.project = project;
    r.readonly = readonly;
    return manager->acquire(r, client);
  }
  static fs::path request(const json& lease) { return fs::path(lease["deps"].get<std::string>()) / ".paperboat-precompile-podman"; }
  static void ask(const json& lease, const std::string& what = "julia 1.11.9 source 1") { std::ofstream(request(lease)) << what; }
  // the builds under way, as the backend has them
  std::vector<std::string> builds() {
    std::lock_guard lock(podman->mu);
    std::vector<std::string> out;
    for (const auto& [name, i] : podman->running)
      if (podman->specs.at(name).background && i.state == "running") out.push_back(name);
    return out;
  }
  void end_build(int code) {
    const auto name = builds().at(0);
    {
      std::lock_guard lock(podman->mu);
      podman->running[name].state = "exited";
      podman->running[name].exit_code = code;
    }
    manager->tick();
  }
  int count(const std::string& event) {
    std::lock_guard lock(events_mutex);
    return static_cast<int>(std::ranges::count_if(events, [&](const json& e) { return e["event"] == event; }));
  }
  std::string last(const std::string& event, const std::string& key) {
    std::lock_guard lock(events_mutex);
    for (auto e = events.rbegin(); e != events.rend(); ++e)
      if ((*e)["event"] == event) return e->value(key, "");
    return "";
  }
};

}  // namespace

TEST_CASE("an image a runtime asks for is built once, by a lease of paperboatd's own with a lease's sandbox", "[manager][precompile]") {
  Images rig;
  const json l = rig.lease();
  CHECK(rig.podman->specs.begin()->second.precompile_request == ".paperboat-precompile-podman");
  rig.manager->tick();
  CHECK(rig.builds().empty());  // it loaded one, or hasn't said: nothing is built on a guess
  Images::ask(l);
  rig.manager->tick();
  REQUIRE(rig.builds().size() == 1);
  const LaunchSpec& spec = rig.podman->specs.at(rig.builds()[0]);
  CHECK(spec.mode == "exec");
  CHECK(spec.command == std::vector<std::string>{"build", "/opt/pb/serve"});
  CHECK(spec.deps == fs::path(l["deps"].get<std::string>()));
  CHECK(spec.project.empty());
  CHECK(spec.policy.weakened().empty());
  CHECK(spec.precompile_request.empty());
  const auto flags = isolation_flags(spec, "podman", false);
  CHECK(std::ranges::find(flags, "--network=none") != flags.end());
  // a client sees it, and may not end it; it is nobody's work (an update and `daemon stop --if-idle` don't wait for it)
  std::string id;
  for (const auto& x : rig.manager->ps())
    if (x["owner"] == "paperboatd") {
      id = x["id"];
      CHECK(x["state"] == "building");
    }
  rig.manager->release(id, 1, true);
  CHECK(rig.builds().size() == 1);
  CHECK(rig.manager->running() == 1);
  rig.manager->tick();
  CHECK(rig.builds().size() == 1);

  rig.end_build(0);
  CHECK(rig.builds().empty());
  CHECK(rig.count("precompile.done") == 1);
  CHECK_FALSE(fs::exists(Images::request(l)));  // answered
  CHECK(rig.manager->ps().size() == 1);
  rig.manager->tick();
  rig.lease(2, "session");
  rig.manager->tick();
  CHECK(rig.count("precompile.started") == 1);
}

TEST_CASE("an image asked for by a station that has ended already is built, with no client left", "[manager][precompile]") {
  Images rig;
  const json l = rig.lease();
  Images::ask(l);
  SECTION("released with stop, before any tick saw it") { rig.manager->release(l["id"], 1, true); }
  SECTION("its app closed") {
    rig.manager->drop_client(1);
  }
  CHECK_FALSE(rig.manager->empty());  // paperboatd doesn't exit idle before it is built
  CHECK(rig.manager->running() == 0);
  rig.manager->tick();
  REQUIRE(rig.builds().size() == 1);
  CHECK_FALSE(rig.manager->empty());
  rig.end_build(0);
  for (const auto& x : rig.manager->ps()) CHECK(x["state"] == "idle");  // only the warm station is left
}

TEST_CASE("a build doesn't start beside the runtime that asked while that starts", "[manager][precompile]") {
  Images rig(+[](ManagerOptions& o) { o.precompile_after = std::chrono::seconds(10); });
  const json first = rig.lease();
  Images::ask(first);
  rig.manager->tick();
  CHECK(rig.builds().empty());
  CHECK_FALSE(rig.manager->empty());
  SECTION("at once when none runs any more") { rig.manager->release(first["id"], 1, true); }
  SECTION("10 s later, whatever starts meanwhile") {
    rig.clock += std::chrono::seconds(9);
    rig.lease(2, "session");
    rig.manager->tick();
    CHECK(rig.builds().empty());
    rig.clock += std::chrono::seconds(1);
  }
  rig.manager->tick();
  CHECK(rig.builds().size() == 1);
}

TEST_CASE("several starts at once bring one build, and the rest don't wait for it", "[manager][precompile]") {
  Images rig;
  std::vector<std::future<json>> starts;
  for (int c = 1; c <= 6; ++c) starts.push_back(std::async(std::launch::async, [&, c] { return rig.lease(c, c % 2 ? "session" : "station"); }));
  for (auto& s : starts) Images::ask(s.get());
  rig.manager->tick();
  CHECK(rig.builds().size() == 1);
  const json during = rig.lease(7, "session");  // starts while it is built, and asks too
  Images::ask(during);
  rig.manager->tick();
  CHECK(rig.builds().size() == 1);
  rig.end_build(0);
  rig.manager->tick();
  CHECK(rig.builds().empty());
  CHECK(rig.count("precompile.started") == 1);
}

TEST_CASE("two paperboatds on one volume build its image once", "[manager][precompile]") {
  Images one;
  Images two([&](ManagerOptions& o) { o.state = one.state, o.daemon_id = "boot:43"; });
  const json a = one.lease(), b = two.lease();
  REQUIRE(a["deps"] == b["deps"]);
  Images::ask(a);
  one.manager->tick();
  two.manager->tick();
  CHECK(one.builds().size() == 1);
  CHECK(two.builds().empty());
  SECTION("the first ends it") {
    one.end_build(0);
    two.lease(2, "session");
    two.manager->tick();
    CHECK(two.builds().empty());
  }
  SECTION("the first is stopped: no failure, and the next start's is the other's") {
    one.manager->stop_all();
    one.manager.reset();
    two.lease(2, "session");
    two.manager->tick();
    CHECK(two.builds().size() == 1);
  }
  two.manager.reset();
}

TEST_CASE("paperboatd stopped during a build: it ends too, and the next one starts it again", "[manager][precompile]") {
  Images rig;
  const json l = rig.lease();
  Images::ask(l);
  rig.manager->tick();
  REQUIRE(rig.builds().size() == 1);
  rig.manager->stop_all();
  CHECK(rig.builds().empty());
  rig.manager->tick();
  CHECK(rig.count("precompile.failed") == 0);
  Images next([&](ManagerOptions& o) { o.state = rig.state; });
  rig.manager.reset();
  next.lease();
  next.manager->tick();
  CHECK(next.builds().size() == 1);
  next.manager.reset();
}

TEST_CASE("a build that fails is tried again after an hour, then once a day, and at once for another Julia", "[manager][precompile]") {
  Images rig;
  const auto start = [&](const std::string& what) {  // a session that finds no image, and whether a build came of it
    const json l = rig.lease(1, "session");
    Images::ask(l, what);
    rig.manager->tick();
    rig.manager->release(l["id"], 1);
    return rig.builds().size() == 1;
  };
  REQUIRE(start("julia 1.11.9 source 1"));
  SECTION("it exits with an error") {
    rig.end_build(1);
    CHECK(rig.last("precompile.failed", "error").find("exited with code 1: log of ") != std::string::npos);
  }
  SECTION("it never ends") {
    rig.clock += std::chrono::seconds(599);
    rig.manager->tick();
    CHECK(rig.builds().size() == 1);
    rig.clock += std::chrono::seconds(1);
    rig.manager->tick();
    CHECK(rig.builds().empty());
    CHECK(rig.last("precompile.failed", "error") == "it ran for more than 600 s");
  }
  SECTION("it ends well, and the runtime still doesn't load what it made") { rig.end_build(0); }
  CHECK(rig.manager->empty());  // nothing is left of it
  for (int i = 0; i < 3; ++i) CHECK_FALSE(start("julia 1.11.9 source 1"));
  CHECK(rig.count("precompile.skipped") == 1);  // said once
  rig.wall += 3599;
  CHECK_FALSE(start("julia 1.11.9 source 1"));
  rig.wall += 1;
  REQUIRE(start("julia 1.11.9 source 1"));
  rig.end_build(1);
  rig.wall += 3600;
  CHECK_FALSE(start("julia 1.11.9 source 1"));
  REQUIRE(start("julia 1.11.9 source 2"));  // paperboat was updated
  rig.end_build(0);
  rig.wall += 24 * 3600;
  CHECK(start("julia 1.11.9 source 1"));
}

TEST_CASE("a build that can't start is a failure, one whose engine or container image is gone starts nothing", "[manager][precompile]") {
  Images rig;
  Images::ask(rig.lease());
  SECTION("the start fails") { rig.podman->fail_next = true; }
  SECTION("the container image is gone: never pulled for this") { rig.podman->images_ = false; }
  rig.manager->tick();
  CHECK(rig.builds().empty());
  CHECK(rig.podman->pulls == 0);
  CHECK(rig.count("precompile.failed") == 1);
  CHECK(rig.manager->ps().size() == 1);
  Images::ask(rig.lease(2, "session"));
  rig.manager->tick();
  CHECK(rig.builds().empty());  // not at every start
}

TEST_CASE("no build starts a podman machine", "[manager][precompile]") {
  Images rig([](ManagerOptions& o) { o.system = "macos", o.check_folders = false; });
  rig.podman->machine_ = Machine{"m", true, "t0"};
  const json l = rig.lease();
  Images::ask(l);
  {
    std::lock_guard lock(rig.podman->mu);
    rig.podman->machine_->running = false;  // the user stopped it
    rig.podman->fail_with = "Cannot connect to Podman";
  }
  rig.manager->tick();
  CHECK(rig.podman->machine_starts == 0);
  CHECK(rig.builds().empty());
}

TEST_CASE("no image is built on a full disk or in a volume that can't be written", "[manager][precompile]") {
  SECTION("a full disk") {
    Images rig([](ManagerOptions& o) { o.precompile_room = std::uintmax_t{1} << 62; });
    Images::ask(rig.lease());
    rig.manager->tick();
    CHECK(rig.builds().empty());
    CHECK(rig.last("precompile.skipped", "reason").ends_with("is almost full"));
    CHECK_FALSE(fs::exists(rig.state / "precompile" / "tries.json"));  // no failure: the next start asks again
  }
  SECTION("a read-only volume") {
    if (::geteuid() == 0) SKIP("root writes anywhere");
    Images rig;
    const json l = rig.lease();
    Images::ask(l);
    const fs::path deps = l["deps"].get<std::string>();
    fs::permissions(deps, fs::perms::owner_read | fs::perms::owner_exec);
    rig.manager->tick();
    fs::permissions(deps, fs::perms::owner_all);
    CHECK(rig.builds().empty());
    CHECK(rig.last("precompile.skipped", "reason").ends_with("can't be written"));
  }
}

TEST_CASE("only a regular file asks for an image", "[manager][precompile]") {
  Images rig;
  const json l = rig.lease();
  const fs::path request = Images::request(l);
  SECTION("a fifo: opened, it would hold paperboatd for good") { REQUIRE(::mkfifo(request.c_str(), 0600) == 0); }
  SECTION("a link, to a file that says something") {
    std::ofstream(rig.state / "elsewhere") << "julia";
    fs::create_symlink(rig.state / "elsewhere", request);
  }
  SECTION("a folder") { fs::create_directories(request / "x"); }
  SECTION("an empty file") { std::ofstream(request).flush(); }
  rig.manager->tick();
  CHECK(rig.builds().empty());
  CHECK(rig.count("precompile.started") + rig.count("precompile.failed") == 0);
}

TEST_CASE("a read-only lease has the image built in the volume it reads, not in its own", "[manager][precompile]") {
  Images rig;
  const json l = rig.lease(1, "session", true);
  const fs::path own = l["deps"].get<std::string>();
  REQUIRE(own.filename().string().ends_with("-ro"));
  Images::ask(l);
  rig.manager->tick();
  REQUIRE(rig.builds().size() == 1);
  CHECK(rig.podman->specs.at(rig.builds()[0]).deps == own.parent_path() / "shared");
  rig.end_build(0);
  CHECK_FALSE(fs::exists(Images::request(l)));
}

TEST_CASE("natively a stop ends what the process started too, when that ignores SIGTERM and the process doesn't", "[manager][precompile]") {
  const Manifest m = manifest("julia");
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "exec";
  s.name = "pb-stubborn";
  s.background = GENERATE(false, true);
  const fs::path dir = temp_dir("pb-stubborn-"), child = dir / "child";
  s.log = dir / "log.txt";
  s.command = {"sh", "-c", "sh -c 'trap \"\" TERM; echo $$ > \"$0\"; while :; do sleep 0.1; done' \"$0\" & wait", child.string()};
  auto native = make_native_backend(dir / "native");
  native->start(s);
  int pid = 0;
  for (int i = 0; i < 100 && pid == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::ifstream(child) >> pid;
  }
  REQUIRE(pid > 0);
  const auto t0 = std::chrono::steady_clock::now();
  native->stop(s.name);
  const auto took = std::chrono::steady_clock::now() - t0;
  // killed, its pid stays until init has reaped it: left alone it would run on, so a wait can't hide a stop that missed it
  for (int i = 0; i < 100 && ::kill(pid, 0) == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(::kill(pid, 0) != 0);
  if (s.background) CHECK(took < std::chrono::seconds(2));  // an image's build has nothing to end well
  fs::remove_all(dir);
}

TEST_CASE("a background lease has the lowest priority and every limit of another", "[manager][precompile]") {
  const Manifest m = [] {
    Manifest x = manifest("imaged");
    x.limits = {"4g", 2, 512};
    x.mounts["lib"] = "/opt/pb";
    return x;
  }();
  LaunchSpec s;
  s.manifest = &m;
  s.mode = "exec";
  s.name = "pb-background";
  s.deps = temp_dir("pb-background-");
  auto plain = isolation_flags(s, "podman", false), docker = isolation_flags(s, "docker", false);
  s.background = true;
  for (auto [flags, engine] : {std::pair{plain, "podman"}, std::pair{docker, "docker"}}) {
    auto background = isolation_flags(s, engine, false);
    const auto at = std::ranges::find(background, "--cpu-shares");
    REQUIRE(at != background.end());
    CHECK(*std::next(at) == "2");
    REQUIRE(std::distance(at, background.end()) >= 4);
    CHECK(std::vector<std::string>(at + 2, at + 4) == std::vector<std::string>{"--stop-signal", "KILL"});  // what is left is cleared by the next
    background.erase(at, at + 4);
    CHECK(background == flags);
  }
  // natively: nice 19, for the process and what it starts
  auto native = make_native_backend(s.deps / "native");
  s.log = s.deps / "log.txt";
  s.command = {"sh", "-c", "ps -o nice= -p $$; sh -c 'ps -o nice= -p $$'"};
  native->start(s);
  std::string out;
  for (int i = 0; i < 100 && std::ranges::count(out, '\n') < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::ifstream in(s.log);
    out.assign(std::istreambuf_iterator<char>(in), {});
  }
  native->stop(s.name);
  std::erase(out, ' ');  // ps aligns its columns
  CHECK(out == "19\n19\n");
  // where a session asks, as its runtime sees it
  s.background = false;
  s.precompile_request = ".paperboat-precompile-x";
  const auto has = [](const std::vector<std::string>& argv, const std::string& a) { return std::ranges::find(argv, a) != argv.end(); };
  CHECK(has(native->command(s), "PAPERBOAT_PRECOMPILE=" + (s.deps / s.precompile_request).string()));
  CHECK(has(make_oci_backend("podman", "/usr/bin/podman")->command(s), "PAPERBOAT_PRECOMPILE=/work/deps/.paperboat-precompile-x"));
  fs::remove_all(s.deps);
}

// paperboatd read its runtime folders once: a runtime added while it ran was unknown until it restarted (#478)
TEST_CASE("a runtime added, changed or removed in a folder is known to the next request", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-runtimes-");
  const fs::path file = dir / "runtimes" / "tiny" / "runtime.toml";
  const auto write = [&](const std::string& version) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "name = \"tiny\"\nversion = \"" << version
                        << "\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[image]\nref = \"example.org/tiny:1\"\n"
                           "digest = \"sha256:"
                        << std::string(64, 'a') << "\"\n";
  };
  Catalog c;
  c.add_dir(dir / "runtimes");  // not there yet, as <home>/runtimes before a first `addon add runtime`
  std::vector<std::unique_ptr<Backend>> b;
  b.push_back(std::make_unique<Fake>("podman"));
  ManagerOptions o;
  o.system = "linux";
  o.daemon_id = "boot:42";
  o.state = dir / "state";
  o.backend_order = {"podman"};
  Manager m(std::move(c), std::move(b), o);
  AcquireRequest r;
  r.runtime = "tiny";
  r.mode = "exec";
  r.command = {"true"};
  CHECK(m.runtimes()["runtimes"].empty());
  CHECK_THROWS_WITH(m.acquire(r, 1), "unknown runtime \"tiny\" (known: none)");

  write("1.0.0");
  CHECK(m.acquire(r, 1)["runtime"] == "tiny@1.0.0");  // asked for first: no `runtime list` needed
  CHECK(m.runtimes()["runtimes"][0]["id"] == "tiny@1.0.0");

  write("1.0.10");  // changed
  CHECK(m.runtimes()["runtimes"][0]["id"] == "tiny@1.0.10");

  const auto write_with = [&](const std::string& version, std::string text) {
    write(version);
    {
      std::ifstream in(file);
      text.append(std::istreambuf_iterator<char>(in), {});
    }
    std::ofstream(file) << text;
  };
  // a newer Paperboat's file, with a key that decides nothing: read as it is, without it
  write_with("1.0.100", "newkey = \"x\"\n");
  CHECK(m.runtimes()["runtimes"][0]["id"] == "tiny@1.0.100");
  CHECK(m.runtimes()["errors"].empty());
  write("1.0.10");
  CHECK(m.runtimes()["runtimes"][0]["id"] == "tiny@1.0.10");

  // with one that decides what may run: the runtime stays as it was, and nothing says it is skipped (#914)
  write_with("1.1.0", "sandbox = \"strict\"\n");
  for (int i = 0; i < 2; ++i) {  // and after the next change in the folder too
    const auto list = m.runtimes();
    REQUIRE(list["runtimes"].size() == 1);
    CHECK(list["runtimes"][0]["id"] == "tiny@1.0.10");
    CHECK(list["errors"].size() == static_cast<std::size_t>(i));
    std::ofstream(dir / "runtimes" / "new.runtime.toml") << "sandbox = \"strict\"\n";  // one never read before is skipped, as ever
  }
  CHECK(m.acquire(r, 1)["runtime"] == "tiny@1.0.10");

  fs::remove_all(file.parent_path());
  CHECK(m.runtimes()["runtimes"].empty());
  CHECK_THROWS_WITH(m.acquire(r, 1), ContainsSubstring("unknown runtime \"tiny\""));
  CHECK_NOTHROW(m.cancel(m.ps()[0]["id"], 1));  // what runs keeps the manifest it was started with
  m.stop_all();
  fs::remove_all(dir);
}

namespace {
// PATH for one test case
struct OnlyOnPath {
  std::string before = std::getenv("PATH") ? std::getenv("PATH") : "";
  explicit OnlyOnPath(const fs::path& dir) { ::setenv("PATH", dir.c_str(), 1); }
  ~OnlyOnPath() { ::setenv("PATH", before.c_str(), 1); }
};
}  // namespace

// An engine's program was looked up once, when its backend was made: podman installed afterwards was found only by the
// next paperboatd (#692)
TEST_CASE("an engine installed while paperboatd runs is found when somebody asks", "[manager]") {
  const fs::path dir = temp_dir("pb-manager-standin-");
  const OnlyOnPath path(dir);
  Catalog c;
  Manifest julia = manifest("julia");
  julia.mounts["lib"] = "/opt/pb";  // the real backend's command names it
  c.add(julia);
  ManagerOptions o;
  o.system = "linux";
  o.daemon_id = "boot:42";
  o.state = dir / "state";
  o.backend_order = {"podman"};
  const auto make = [&] {
    std::vector<std::unique_ptr<Backend>> b;
    b.push_back(make_oci_backend("podman", "", false, false));
    return std::make_unique<Manager>(c, std::move(b), o);
  };
  auto listing = make(), leasing = make();
  AcquireRequest r;
  r.runtime = "julia";
  CHECK(listing->backends()[0]["installed"] == false);
  CHECK_THROWS_WITH(leasing->acquire(r, 1), ContainsSubstring("there is no podman"));

  std::ofstream(dir / "podman") << "#!/bin/sh\n"
                                   "case \"$1\" in\n"
                                   "  info) echo '{\"host\":{\"security\":{}},\"version\":{\"Version\":\"5.0.0\"}}' ;;\n"
                                   "  ps) echo '[]' ;;\n"
                                   "esac\n";
  fs::permissions(dir / "podman", fs::perms::owner_all);
  CHECK(listing->runtimes()["runtimes"][0]["backends"]["podman"]["usable"] == true);  // `runtime list`
  CHECK(listing->backends()[0]["available"] == true);
  CHECK(leasing->acquire(r, 1)["backend"] == "podman");  // and a lease, with no list before it
  leasing->stop_all();
  fs::remove_all(dir);
}
