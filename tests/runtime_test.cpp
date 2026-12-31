// paperboat-runtime/0 conformance: the same checks against every runtime library (Julia, Python) on
// every backend this host has (podman, native). Each combination is skipped with a message when the
// shipped catalog doesn't have the runtime, or its backend or interpreter is missing.

#include "daemon.hpp"
#include "paperboat/catalog.hpp"
#include "paperboat/runtime.hpp"
#include "paperboat/sandbox.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <iterator>
#include <map>
#include <mutex>
#include <numeric>
#include <tuple>

#include <sys/stat.h>

using namespace test;
using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
using json = nlohmann::json;

namespace {

const Catalog& shipped() {
  static const Catalog c = [] {
    Catalog shipped;
    shipped.add_dir(PAPERBOAT_RUNTIMES_DIR);
    return shipped;
  }();
  return c;
}

// The shipped runtimes that serve paperboat-runtime/0 sessions: the cases any of them passes run on each.
std::vector<std::string> sessions() {
  std::vector<std::string> out;
  for (const auto& m : shipped().all())
    if (m.protocol == "paperboat-runtime/0" && m.has_mode("session")) out.push_back(m.name);
  return out;
}

// The shared-memory fast path is Linux's alone so far (RuntimeClient::open_fast): a case that comes to it elsewhere
// stops there as skipped, with these words.
#ifdef __linux__
constexpr const char* kNoFastPath = nullptr;
#else
constexpr const char* kNoFastPath = "skipped on macOS: the shared-memory fast path is Linux-only for now";
#endif

// Why a runtime can't run on a backend here, or nothing when it can: one the shipped catalog has, on a backend this
// host has (podman, or the runtime's native interpreter).
// "podman-exec": podman through the exec transport (paperboat#1), as on a Mac, forced by PAPERBOAT_RUNTIME_TRANSPORT.
std::string unusable(const std::string& runtime, const std::string& backend) {
  const Manifest* m = shipped().resolve(runtime);
  const bool podman = backend == "podman" || backend == "podman-exec";
  if (m && (podman ? podman_ok() : !which(m->native_requires).empty())) return {};
  if (m && podman) return runtime + " on " + backend + ": " + kNoPodman;
  return runtime + " on " + backend + " is not available here";
}

// A lease and a client for one (runtime, backend, mode).
struct Rig {
  Daemon d;
  std::unique_ptr<ControlClient> control;
  json lease;
  std::unique_ptr<RuntimeClient> rt;
  fs::path project = d.root / "project";

  Rig(const std::string& runtime, const std::string& backend, const std::string& mode, bool readonly = false, const std::vector<std::string>& before = {}) {
    fs::create_directories(project);
    std::ofstream(project / "blocks.jl") << R"jl(
struct Gain
    k::Float64
end
Gain(; k = 1.0) = Gain(k)
step(g::Gain, u) = g.k .* u
fail(g::Gain, u) = error("fast boom")
describe(g::Gain, prefix) = "$(prefix) k=$(g.k)"
shout(g::Gain, text) = (PaperboatRuntime.log(text; level = "warn"); g.k)
PaperboatRuntime.register("gain", Gain; definition = Dict("inputs" => ["u"], "outputs" => ["y"]))
)jl";
    std::ofstream(project / "helper.py") << "TWO = 2\n";
    std::ofstream(project / "blocks.py") << R"py(
import paperboat_runtime as pb
import helper  # the station's folder is on sys.path

class Gain:
    def __init__(self, k=1.0):
        self.k = k
    def step(self, u):
        return [self.k * x for x in u]
    def fail(self, u):
        raise ValueError("fast boom")
    def describe(self, prefix):
        return f"{prefix} k={self.k}"
    def shout(self, text):
        pb.log(text, "warn")
        return self.k * helper.TWO / 2

pb.register("gain", Gain, definition={"inputs": ["u"], "outputs": ["y"]})
)py";
    if (backend == "podman-exec") d.env.emplace_back("PAPERBOAT_RUNTIME_TRANSPORT", "exec");
    d.start();
    control = d.client();
    const std::string engine = backend == "podman-exec" ? "podman" : backend;
    if (!before.empty()) {  // a command in the project's package volume, before any runtime starts
      const json l = control->call("acquire", {{"runtime", runtime}, {"mode", "exec"}, {"backend", engine}, {"project", project.string()}, {"command", before}});
      REQUIRE(eventually([&] {
        const json all = control->call("ps");
        return std::ranges::none_of(all, [&](const json& x) { return x["id"] == l["id"] && x["state"] != "exited"; });
      },
                         60s));
      control->call("release", {{"lease", l["id"]}, {"stop", true}});
    }
    lease = control->call("acquire", {{"runtime", runtime}, {"mode", mode}, {"backend", engine}, {"project", project.string()}, {"readonly", readonly}});
    rt = std::make_unique<RuntimeClient>(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  }
  std::string file(const std::string& runtime) { return runtime == "julia" ? "blocks.jl" : "blocks.py"; }
};

std::string text(const json& r) { return r["data"].is_object() ? r["data"].value("text/plain", "") : ""; }

}  // namespace

TEST_CASE("an interrupt through a slow podman kill never stops the next cell (pb#114)", "[runtime]") {
  if (const auto why = unusable("julia", "podman"); !why.empty()) SKIP(why);
  Daemon d;
  // podman as the daemon runs it: `kill` takes 3 s (a loaded host), the rest as it is
  const fs::path bin = d.root / "bin";
  fs::create_directories(bin);
  std::ofstream(bin / "podman") << "#!/bin/sh\n[ \"$1\" = kill ] && sleep 3\nexec " << which("podman") << " \"$@\"\n";
  fs::permissions(bin / "podman", fs::perms::owner_all);
  d.env = {{"PATH", bin.string() + ":" + std::getenv("PATH")}};
  d.start();
  auto control = d.client();
  const json lease = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", "podman"}});
  const std::string ipc = lease["ipc"];
  RuntimeClient rt(ipc, std::chrono::seconds(180)), queued(ipc, std::chrono::seconds(180));
  rt.request("eval", {{"code", "1"}});  // compiled: the cells below start at once
  const auto eval = [](RuntimeClient& c, const std::string& code) {
    return std::async(std::launch::async, [&c, code] {
      try {
        return text(c.request("eval", {{"code", code}}));
      } catch (const RuntimeError& e) {
        return e.type;
      }
    });
  };
  std::string log;
  SECTION("sent again") {
    // Cell 1 takes its interrupts (as Julia drops one in type inference) and ends once the daemon sends one
    // again (its second signal), with that signal's kill still under way when cell 2 starts.
    auto first = eval(rt,
                      "f = joinpath(ENV[\"PAPERBOAT_IPC\"], \"interrupting\"); "
                      "while true; try; w = split(read(f, String)); w[1] == \"sending\" && parse(Int, w[2]) >= 2 && break; sleep(0.01); "
                      "catch; end; end; disable_sigint(() -> sleep(0.2)); 1");
    std::this_thread::sleep_for(1s);
    CHECK(control->call("interrupt", {{"lease", lease["id"]}})["delivered"] == true);
    auto second = eval(queued, "sleep(5); 2");
    CHECK(first.get() == "1");
    CHECK(second.get() == "2");
    std::ifstream in(d.root / "daemon.log");
    log.assign(std::istreambuf_iterator<char>(in), {});
    CHECK_THAT(log, ContainsSubstring("again: request"));  // the path under test
  }
  SECTION("the first one") {
    // Cell 1 ends on its own while the interrupt's kill is under way; cell 2 was queued behind it.
    auto first = eval(rt, "sleep(1.5); 1");
    std::this_thread::sleep_for(200ms);
    auto second = eval(queued, "sleep(5); 2");
    std::this_thread::sleep_for(600ms);
    CHECK(control->call("interrupt", {{"lease", lease["id"]}})["delivered"] == true);  // returns with the kill, 3 s on
    CHECK(first.get() == "1");
    CHECK(second.get() == "2");
  }
  control->call("release", {{"lease", lease["id"]}});
}

TEST_CASE("one lease's slow podman kill holds up no other lease's interrupt", "[runtime]") {
  if (const auto why = unusable("julia", "podman"); !why.empty()) SKIP(why);
  Daemon d;
  const fs::path bin = d.root / "bin";  // podman as the daemon runs it: `kill` takes 5 s
  fs::create_directories(bin);
  std::ofstream(bin / "podman") << "#!/bin/sh\n[ \"$1\" = kill ] && sleep 5\nexec " << which("podman") << " \"$@\"\n";
  fs::permissions(bin / "podman", fs::perms::owner_all);
  d.env = {{"PATH", bin.string() + ":" + std::getenv("PATH")}};
  d.start();
  auto control = d.client(), other = d.client();
  const json a = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", "podman"}});
  const json b = other->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", "podman"}});
  auto first = std::async(std::launch::async, [&] { return control->call("interrupt", {{"lease", a["id"]}})["delivered"].get<bool>(); });
  std::this_thread::sleep_for(500ms);  // a's kill under way
  const auto t0 = std::chrono::steady_clock::now();
  CHECK(other->call("interrupt", {{"lease", b["id"]}})["delivered"] == true);
  CHECK(std::chrono::steady_clock::now() - t0 < 8000ms);  // its own 5 s kill, not a's as well (about 10 s)
  CHECK(first.get());
}

TEST_CASE("a daemon whose clock is not the runtime's never holds up a request (pb#114)", "[runtime]") {
  if (const auto why = unusable("julia", "podman"); !why.empty()) SKIP(why);
  // podman machine on macOS: the ipc folder is shared with a VM whose clock drifts. The runtime goes by the
  // daemon's count and its own clock, never the file's time.
  Rig rig("julia", "podman", "session");
  RuntimeClient& rt = *rig.rt;
  rt.request("eval", {{"code", "1"}});
  CHECK(rig.control->call("interrupt", {{"lease", rig.lease["id"]}})["delivered"] == true);  // no cell: dropped
  const fs::path interrupting = fs::path(rig.lease["ipc"].get<std::string>()) / "interrupting";  // as the daemon left it
  std::string what;
  long n = 0;
  std::ifstream(interrupting) >> what >> n;
  REQUIRE(what == "sent");
  const auto took = [&](std::chrono::seconds skew) {
    fs::last_write_time(interrupting, fs::file_time_type::clock::now() + skew);
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");
    return std::chrono::steady_clock::now() - t0;
  };
  CHECK(took(8s) < 2s);  // the daemon's clock 8 s ahead: no wait for the skew
  // a daemon that died mid-send, its clock 40 s ahead: waited for 25 s at most (by the runtime's clock), once
  std::ofstream(interrupting) << "sending" << (n ? " " + std::to_string(n + 1) : "");
  CHECK(took(40s) < 30s);
  CHECK(took(40s) < 2s);
}

TEST_CASE("session mode", "[runtime]") {
  const auto runtime = GENERATE(std::string("python"), std::string("julia"));
  const auto backend = GENERATE(std::string("podman"), std::string("podman-exec"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  INFO(runtime << " on " << backend);
  Rig rig(runtime, backend, "session");
  RuntimeClient& rt = *rig.rt;
  CHECK(rt.hello()["mode"] == "session");
  CHECK(rt.hello()["runtime"]["name"] == runtime);
  const bool jl = runtime == "julia";

  SECTION("values, output, errors") {
    rt.request("eval", {{"code", jl ? "x = [1.0, 2.0, 3.0];" : "x = [1.0, 2.0, 3.0]"}});
    std::string out;
    const json r = rt.request("eval", {{"code", jl ? "println(\"hi\"); sum(x)" : "print('hi'); sum(x)"}},
                              [&](const json& m) { if (m["type"] == "stream") out += m["text"].get<std::string>(); });
    CHECK(text(r) == "6.0");
    CHECK_THAT(out, ContainsSubstring("hi"));
    try {
      rt.request("eval", {{"code", jl ? "error(\"boom\")" : "raise ValueError('boom')"}});
      FAIL("no error");
    } catch (const RuntimeError& e) {
      CHECK(e.type == (jl ? "ErrorException" : "ValueError"));
      CHECK_THAT(e.what(), ContainsSubstring("boom"));
    }
    CHECK(text(rt.request("eval", {{"code", "x"}})).find("2.0") != std::string::npos);  // the error left the namespace alone
  }

  SECTION("a traceback has the user's frames, none of the runtime's (pb#90)") {
    try {
      rt.request("eval", {{"code", jl ? "function inner_fails()\n    error(\"boom\")\nend\ninner_fails()" : "def inner_fails():\n    raise ValueError('boom')\ninner_fails()"}});
      FAIL("no error");
    } catch (const RuntimeError& e) {
      INFO(e.traceback);
      CHECK_THAT(e.traceback, ContainsSubstring("inner_fails"));
      for (const char* runtime_frame : {"paperboat_runtime", "serve.py", "serve.jl", "PaperboatRuntime", "include_string", "capturing", "main_loop"})
        CHECK_THAT(e.traceback, !ContainsSubstring(runtime_frame));
    }
    // the user's frames stay when the error comes from inside a runtime call they made
    const std::vector<std::string> through =
        jl ? std::vector<std::string>{"function f_user()\n    Main.PaperboatRuntime.register(\"x\", identity; definition = 5)\nend\nf_user()",
                                      "struct Bad end; Base.show(io::IO, ::MIME\"text/plain\", ::Bad) = error(\"bad show\")\nfunction f_user()\n    display(Bad())\nend\nf_user()"}
           : std::vector<std::string>{"import paperboat_runtime as pb\ndef f_user():\n    pb.register('x', None, definition=5)\nf_user()"};
    for (const auto& code : through) {
      INFO(code);
      try {
        rt.request("eval", {{"code", code}});
        FAIL("no error");
      } catch (const RuntimeError& e) {
        INFO(e.traceback);
        CHECK_THAT(e.traceback, ContainsSubstring("f_user"));
        CHECK_THAT(e.traceback, ContainsSubstring(jl ? "top-level scope" : "<module>"));
        CHECK_THAT(e.traceback, !ContainsSubstring("main_loop"));
      }
    }
  }

  SECTION("display, variables, completion, reset") {
    std::vector<json> shown;
    rt.request("eval", {{"code", jl ? "display(42); nothing" : "display(42)"}},
               [&](const json& m) { if (m["type"] == "display") shown.push_back(m["data"]); });
    REQUIRE(shown.size() == 1);
    CHECK(shown[0]["text/plain"] == "42");
    if (jl) {  // a figure goes as itself, with no images rendered beside it
      const json r = rt.request("eval", {{"code",
                                          "struct Fig end; Base.show(io::IO, ::MIME\"application/vnd.paperboat.figure+json\", ::Fig) = print(io, \"{\\\"scene\\\":{}}\"); "
                                          "Base.show(io::IO, ::MIME\"image/svg+xml\", ::Fig) = error(\"rendered\"); Fig()"}});
      CHECK(r["data"]["application/vnd.paperboat.figure+json"] == "{\"scene\":{}}");
      CHECK_FALSE(r["data"].contains("image/svg+xml"));
      CHECK(text(rt.request("eval", {{"code", "Base.active_project() == joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"Project.toml\")"}})) == "true");
      CHECK(text(rt.request("eval", {{"code", "ENV[\"GKSwstype\"]"}})) == "\"100\"");  // GR draws headless (pb#90)
    }
    rt.request("eval", {{"code", jl ? "answer_value = 41 + 1;" : "answer_value = 41 + 1"}});
    const json vars = rt.request("variables");
    CHECK(std::ranges::any_of(vars, [](const json& v) { return v["name"] == "answer_value"; }));
    const json c = rt.request("complete", {{"code", "answer_v"}, {"pos", 8}});
    CHECK(std::ranges::find(c["matches"], json("answer_value")) != c["matches"].end());
    CHECK(c["start"] == 0);
    if (jl) {  // what each match is: its kind and a line about it
      const auto about = [&](const std::string& code, const std::string& name) {
        const json r = rt.request("complete", {{"code", code}, {"pos", code.size()}});
        const auto found = std::ranges::find(r["matches"], json(name));
        REQUIRE(found != r["matches"].end());
        const auto at = static_cast<std::size_t>(found - r["matches"].begin());
        return std::pair<std::string, std::string>(r["kinds"].at(at), r["details"].at(at));
      };
      CHECK(about("answer_v", "answer_value") == std::pair<std::string, std::string>("variable", "Int64"));
      CHECK(about("sin", "sin") == std::pair<std::string, std::string>("function", "Compute sine of x, where x is in radians."));
      CHECK(about("Int6", "Int64") == std::pair<std::string, std::string>("type", "64-bit signed integer type."));
      CHECK(about("sq", "sqrt").second == "Return √x.");  // its docstring's math as text
      CHECK(about("Bas", "Base").first == "module");
      CHECK(about("whil", "while").first == "keyword");
    }
    // a name that isn't ASCII, the cursor right after a two-byte character: offsets are bytes
    rt.request("eval", {{"code", jl ? "αβ_value = 1;" : "αβ_value = 1"}});
    const json u = rt.request("complete", {{"code", "x = αβ"}, {"pos", 8}});
    CHECK(std::ranges::find(u["matches"], json("αβ_value")) != u["matches"].end());
    CHECK(u["start"] == 4);
    CHECK(u["end"] == 8);
    if (jl) {  // \alpha → α, as the REPL does
      const json a = rt.request("complete", {{"code", "é = \\alpha"}, {"pos", 11}});
      CHECK(a["matches"] == json::array({"α"}));
      CHECK(a["start"] == 5);
    }
    rt.request("reset");
    CHECK(std::ranges::none_of(rt.request("variables"), [](const json& v) { return v["name"] == "answer_value"; }));
  }

  SECTION("lint: the language's own parser, answered at once even while a cell runs") {
    const json ok = rt.request("lint", {{"code", "x = 1"}});
    CHECK(ok["problems"].empty());
    const json bad = rt.request("lint", {{"code", jl ? "a = 1\nb = (a +\n" : "a = 1\nb = (a +\n"}});
    REQUIRE(bad["problems"].size() >= 1);
    CHECK(bad["problems"][0]["severity"] == "error");
    CHECK(bad["problems"][0]["from"].get<int>() >= 6);  // on the second line (byte offsets)
    auto busy = std::async(std::launch::async, [&] { return rt.request("eval", {{"code", jl ? "sleep(4)" : "import time; time.sleep(4)"}}); });
    std::this_thread::sleep_for(500ms);
    RuntimeClient other(rig.lease["ipc"].get<std::string>());
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(other.request("lint", {{"code", "y = ("}})["problems"].size() >= 1);
    CHECK(std::chrono::steady_clock::now() - t0 < 2s);  // not queued behind the sleeping cell
    static_cast<void>(busy.get());  // waited for, its answer not needed
  }

  // A cell says it started, and is interrupted then: on a loaded host the runtime can take seconds to
  // read a request, and an interrupt with no cell running or sent yet is dropped.
  std::promise<void> started;
  const auto said_started = [&](const json& m) {
    if (m["type"] == "stream" && m["text"].get<std::string>().find("started") != std::string::npos) started.set_value();
  };
  const std::string start = jl ? "println(\"started\"); sleep(0.1); " : "print('started', flush=True)\n";
  // It must stop within 120 s: a loaded host compiles the reply path (from source on a first start) slowly.
  const auto interrupt_once_started = [&] {
    REQUIRE(started.get_future().wait_for(120s) == std::future_status::ready);
    std::this_thread::sleep_for(500ms);
    CHECK(rig.control->call("interrupt", {{"lease", rig.lease["id"]}})["delivered"] == true);  // SIGINT via the daemon
  };

  // answered at once, with no traceback: Julia's, symbolized through the scheduler's C frames, took seconds, and
  // a client restarts a session that doesn't answer soon (Julix after 3 s)
  const std::string interrupted = jl ? "InterruptException: interrupted" : "KeyboardInterrupt: interrupted";

  SECTION("the daemon's interrupt stops a busy cell and the session lives on") {
    auto busy = std::async(std::launch::async, [&] {
      try {
        // Julia: a loop that allocates (a GC safepoint); one that never allocates or yields cannot be
        // interrupted by any signal in Julia 1.11, and the client restarts the session instead. Into a global,
        // or Julia 1.12+ removes the allocation; and not rand(): an interrupt inside its inlined SIMD kernel
        // (Random's xoshiro_bulk_simd) can end Julia 1.11 with "Unreachable reached" (SIGILL), about once in
        // a hundred, whatever the runtime does.
        rt.request("eval", {{"code", start + (jl ? "while true; global spin = zeros(8); end" : "while True: pass")}}, said_started);
        return std::string("finished");
      } catch (const RuntimeError& e) {
        return e.type + ": " + e.what() + (e.traceback.empty() ? "" : " with a traceback");
      }
    });
    interrupt_once_started();
    if (busy.wait_for(120s) != std::future_status::ready) {
      rig.control->call("release", {{"lease", rig.lease["id"]}});  // ends the runtime, so `busy` returns
      FAIL("the interrupt did not stop the cell");
    }
    CHECK(busy.get() == interrupted);
    // the daemon sends an interrupt again only while the same cell runs (pb#114): never to this one
    CHECK(text(rt.request("eval", {{"code", jl ? "sleep(2.5); 1 + 1" : "import time; time.sleep(2.5); 1 + 1"}})) == "2");
  }

  SECTION("an interrupt while a request is read loses neither the request nor the connection (pb#114)") {
    // No cell runs: each interrupt is dropped. Julia throws one into whatever task runs, here the one
    // reading (parsing) a large request, which must not take it for the end of the connection. Spaced
    // 450 ms apart: closer ones add up to Julia's force-throw (four within a second land anywhere).
    std::atomic<bool> done = false;
    auto interrupts = std::async(std::launch::async, [&] {
      while (!done) {
        rig.control->call("interrupt", {{"lease", rig.lease["id"]}});
        std::this_thread::sleep_for(450ms);
      }
    });
    const std::string comment = "# " + std::string(1 << 20, 'x') + "\n";
    for (const auto t0 = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - t0 < 6s;)
      REQUIRE(rt.request("lint", {{"code", comment}})["problems"].empty());
    done = true;
    interrupts.get();
    CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");
  }

  SECTION("the daemon's interrupt stops a cell that waits (a sleep loop), and the connection lives on") {
    // Julia throws the interrupt in whatever task thread 1 is in: while the cell sleeps that is an I/O
    // task, which must pass it on to the cell instead of ending the connection (malachite#29).
    const std::string loop = jl ? "while true; sleep(0.1); end" : "import time\nwhile True: time.sleep(0.1)";
    std::ofstream(rig.project / "loop.jl") << loop << "\n";
    // Julia: in an include'd file too, where the interrupt comes wrapped once more (pb#236)
    for (const std::string& code : jl ? std::vector<std::string>{loop, "include(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"loop.jl\"))"}
                                      : std::vector<std::string>{loop}) {
      INFO(code);
      started = {};
      auto busy = std::async(std::launch::async, [&] {
        try {
          rt.request("eval", {{"code", start + code}}, said_started);
          return std::string("finished");
        } catch (const RuntimeError& e) {
          return e.type + ": " + e.what() + (e.traceback.empty() ? "" : " with a traceback");
        }
      });
      interrupt_once_started();
      if (busy.wait_for(120s) != std::future_status::ready) {
        rig.control->call("release", {{"lease", rig.lease["id"]}});
        FAIL("the interrupt did not stop the sleeping cell");
      }
      CHECK(busy.get() == interrupted);
      CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");
    }
  }

  SECTION("debug: a breakpoint, locals, step over, eval in the frame, continue; stop") {
    if (!jl) SKIP("no debugger for " + runtime + " yet");
    std::mutex m;
    std::vector<json> events;
    auto debug_run = [&](const std::string& code, json breakpoints) {
      return std::async(std::launch::async, [&, code, breakpoints] {
        return rt.request("eval", {{"code", code}, {"cell", "dbg.jl"}, {"debug", true}, {"breakpoints", breakpoints}},
                          [&](const json& msg) { if (msg["type"] == "debug") { std::lock_guard l(m); events.push_back(msg); } });
      });
    };
    auto stopped = [&](size_t n) {  // waits for the n-th "stopped"
      for (int i = 0; i < 300; i++) {
        {
          std::lock_guard l(m);
          std::vector<json> s;
          for (const auto& e : events)
            if (e["event"] == "stopped") s.push_back(e);
          if (s.size() >= n) return s[n - 1];
        }
        std::this_thread::sleep_for(100ms);
      }
      FAIL("no stop");
      return json();
    };
    RuntimeClient other(rig.lease["ipc"].get<std::string>());
    auto run = debug_run("a = 1\nfunction f(x)\n    y = x * 2\n    y + 1\nend\nb = f(a)\nc = b + 1", json::array({{{"line", 3}}}));
    const json s1 = stopped(1);
    CHECK(s1["reason"] == "breakpoint");
    CHECK(s1["line"] == 3);
    REQUIRE(s1["frames"].size() == 2);  // f, then top-level
    CHECK(s1["frames"][0]["name"] == "f");
    CHECK(s1["frames"][1]["line"] == 6);  // the top-level frame is at the call, b = f(a)
    CHECK(std::ranges::any_of(s1["locals"], [](const json& v) { return v["name"] == "x" && v["summary"] == "1"; }));
    other.request("debug", {{"command", "over"}});
    const json s2 = stopped(2);
    CHECK(s2["line"] == 4);
    CHECK(std::ranges::any_of(s2["locals"], [](const json& v) { return v["name"] == "y" && v["summary"] == "2"; }));
    CHECK(other.request("debug", {{"command", "eval"}, {"frame", s2["frames"][0]["id"]}, {"code", "y + 10"}})["summary"] == "12");
    other.request("debug", {{"command", "continue"}});
    REQUIRE(run.wait_for(20s) == std::future_status::ready);
    CHECK(text(run.get()) == "4");
    CHECK(text(rt.request("eval", {{"code", "c"}})) == "4");

    auto halted = debug_run("p = 1\nq = 2", json::array({{{"line", 1}}}));
    stopped(3);
    other.request("debug", {{"command", "stop"}});
    REQUIRE(halted.wait_for(20s) == std::future_status::ready);
    CHECK(halted.get()["stopped"] == true);
    CHECK(text(rt.request("eval", {{"code", "isdefined(@__MODULE__, :q)"}})) == "false");  // stopped before line 2
  }

  SECTION("a reconnecting client finds its namespace") {
    rt.request("eval", {{"code", jl ? "kept = 7;" : "kept = 7"}});
    rig.rt.reset();
    RuntimeClient again(rig.lease["ipc"].get<std::string>());
    CHECK(text(again.request("eval", {{"code", "kept"}})) == "7");
  }
}

TEST_CASE("station mode", "[runtime]") {
  const auto runtime = GENERATE(std::string("python"), std::string("julia"));
  const auto backend = GENERATE(std::string("podman"), std::string("podman-exec"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  INFO(runtime << " on " << backend);
  Rig rig(runtime, backend, "station");
  RuntimeClient& rt = *rig.rt;

  const json types = rt.request("load", {{"path", rig.file(runtime)}});
  REQUIRE(types["types"].size() == 1);
  CHECK(types["types"][0]["name"] == "gain");
  CHECK(types["types"][0]["definition"]["outputs"] == json::array({"y"}));
  const int g = rt.request("new", {{"type", "gain"}, {"params", {{"k", 2.0}}}})["instance"];
  CHECK(rt.request("call", {{"instance", g}, {"method", "step"}, {"args", {{1.0, 2.5}}}}) == json::array({2.0, 5.0}));
  CHECK(rt.request("call", {{"instance", g}, {"method", "describe"}, {"args", {"gain"}}}) == "gain k=2.0");
  CHECK_THROWS_AS(rt.request("new", {{"type", "nope"}}), RuntimeError);
  std::vector<json> logs;  // log() from station code reaches the caller of that request
  CHECK(rt.request("call", {{"instance", g}, {"method", "shout"}, {"args", {"hi"}}},
                   [&](const json& m) { if (m["type"] == "log") logs.push_back(m); }) == 2.0);
  REQUIRE(logs.size() == 1);
  CHECK(logs[0]["text"] == "hi");
  CHECK(logs[0]["level"] == "warn");

  SECTION("the shared-memory fast path") {
    if (backend == "podman-exec") {  // none across a VM: the runtime offers its socket alone
      CHECK(rt.hello()["transports"] == json::array({"uds"}));
      return;
    }
    if (kNoFastPath) SKIP(kNoFastPath);
    const int h = rt.bind(g, "step");
    const std::vector<double> in = {1, 2, 3, 4};
    rt.open_fast(64);  // and the first call at once: not taken for one already answered, before its loop ran (pb#79)
    auto first = std::async(std::launch::async, [&] { return rt.call_fast(h, in); });
    if (first.wait_for(60s) != std::future_status::ready) {
      rig.control->call("release", {{"lease", rig.lease["id"]}});  // ends the runtime, so the call returns
      FAIL("the first fast call was never answered");
    }
    CHECK(first.get() == std::vector<double>{2, 4, 6, 8});
    std::vector<double> out, us;
    for (int i = 0; i < 2000; ++i) {
      const auto t0 = std::chrono::steady_clock::now();
      rt.call_fast(h, in, out);
      us.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
    }
    std::ranges::sort(us);
    const double p50 = us[us.size() / 2];
    WARN(runtime << " on " << backend << ": fast call p50 " << p50 << " us, p99 " << us[us.size() * 99 / 100] << " us");
    CHECK(p50 < 200);  // generous for CI; the dev machine measures ~5-10 us
    const int bad = rt.bind(g, "fail");
    CHECK_THROWS_WITH(rt.call_fast(bad, in), ContainsSubstring("fast boom"));
    CHECK(rt.call_fast(h, in) == std::vector<double>{2, 4, 6, 8});  // the channel survives an error
  }

  SECTION("objects belong to their connection") {
    RuntimeClient other(rig.lease["ipc"].get<std::string>());
    CHECK_THROWS_AS(other.request("call", {{"instance", g}, {"method", "step"}, {"args", {{1.0}}}}), RuntimeError);
  }
}

TEST_CASE("a station's code includes the files beside it, and its errors name the file and line", "[runtime]") {
  const auto runtime = GENERATE(std::string("python"), std::string("julia"));
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  INFO(runtime << " on " << backend);
  const bool jl = runtime == "julia";
  Rig rig(runtime, backend, "station");
  RuntimeClient& rt = *rig.rt;
  const auto write = [&](const std::string& name, const std::string& code) { std::ofstream(rig.project / name) << code; };
  fs::create_directories(rig.project / "parts");
  if (jl) {
    write("station.jl",
          "include(\"parts/gain.jl\")\n"
          "PaperboatRuntime.register(\"gain\", Gain; definition = Dict(\"inputs\" => [\"u\"], \"outputs\" => [\"y\"]))\n");
    write("parts/gain.jl", "struct Gain end\ninclude(\"steps.jl\")\n");  // beside the file that calls it
    write("parts/steps.jl", "step(::Gain, u) = 2 .* u\nfail(::Gain, u) = error(\"fast boom\")\naway(::Gain) = include(\"../outside.jl\")\n");
    write("broken.jl", "x = 1\ny = no_such_name + x\n");
    write("escape.jl", "include(\"parts/../../outside.jl\")\n");
    std::ofstream(rig.project.parent_path() / "outside.jl") << "1\n";
  } else {
    write("station.py",
          "import paperboat_runtime as pb\nfrom parts.gain import Gain\n"
          "pb.register(\"gain\", Gain, definition={\"inputs\": [\"u\"], \"outputs\": [\"y\"]})\n");
    write("parts/gain.py",
          "class Gain:\n    def step(self, u):\n        return [2 * x for x in u]\n"
          "    def fail(self, u):\n        raise ValueError(\"fast boom\")\n");
    write("broken.py", "x = 1\ny = no_such_name + x\n");
  }
  const auto error = [](RuntimeClient& client, const std::string& op, const json& args) {
    try {
      client.request(op, args);
    } catch (const RuntimeError& e) {
      return e;
    }
    return RuntimeError("", "no error");
  };

  rt.request("load", {{"path", jl ? "station.jl" : "station.py"}});
  const int g = rt.request("new", {{"type", "gain"}})["instance"];
  CHECK(rt.request("call", {{"instance", g}, {"method", "step"}, {"args", {{1.0, 2.0}}}}) == json::array({2.0, 4.0}));

  const RuntimeError called = error(rt, "call", {{"instance", g}, {"method", "fail"}, {"args", {{1.0}}}});
  CHECK_THAT(called.what(), ContainsSubstring("fast boom"));
  CHECK_THAT(called.traceback, ContainsSubstring(jl ? "parts/steps.jl:2" : "parts/gain.py\", line 5"));

  RuntimeClient other(rig.lease["ipc"].get<std::string>());
  const RuntimeError loaded = error(other, "load", {{"path", jl ? "broken.jl" : "broken.py"}});
  CHECK_THAT(loaded.what(), ContainsSubstring("no_such_name"));
  CHECK_THAT(loaded.traceback, ContainsSubstring(jl ? "broken.jl:2" : "broken.py\", line 2"));

  if (jl) {  // `include` stays in the station's folder, from its files as they load and from a method later
    CHECK_THAT(error(rt, "call", {{"instance", g}, {"method", "away"}, {"args", json::array()}}).what(),
               ContainsSubstring("leaves the station's folder"));
    CHECK_THAT(error(other, "load", {{"path", "escape.jl"}}).what(), ContainsSubstring("leaves the station's folder"));
  }

  if (kNoFastPath) SKIP(kNoFastPath);  // the same error over the fast path, from here
  const int bad = rt.bind(g, "fail");
  rt.open_fast(16);
  CHECK_THROWS_WITH(rt.call_fast(bad, std::vector<double>{1.0}), ContainsSubstring(jl ? "ErrorException: fast boom (parts/steps.jl, line 2)"
                                                                                      : "ValueError: fast boom (parts/gain.py, line 5)"));
}

// A window has the station open; its file is edited, and a run from the command line asks for a runtime of its own (#917).
// In the window's, the module was read before the edit, and a second load registers its types over the window's.
TEST_CASE("a station's own runtime has the files as they are now, and the open window's goes on with its own", "[runtime]") {
  const auto runtime = GENERATE(std::string("python"), std::string("julia"));
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  INFO(runtime << " on " << backend);
  Rig rig(runtime, backend, "station");
  const bool julia = runtime == "julia";
  const auto factor = [&](const std::string& k) {
    std::ofstream(rig.project / (julia ? "Factor.jl" : "factor.py")) << (julia ? "module Factor\nconst K = " + k + "\nend\n" : "K = " + k + "\n");
  };
  const std::string station = julia ? "station.jl" : "station.py";
  std::ofstream(rig.project / station) << (julia ? R"jl(
push!(LOAD_PATH, @__DIR__)
import Factor
struct Times end
step(::Times, u) = Factor.K .* u
PaperboatRuntime.register("times", Times; definition = Dict("inputs" => ["u"], "outputs" => ["y"]))
)jl"
                                                 : R"py(
import paperboat_runtime as pb
from factor import K

class Times:
    def step(self, u):
        return [K * x for x in u]

pb.register("times", Times, definition={"inputs": ["u"], "outputs": ["y"]})
)py");
  const auto made = [&](RuntimeClient& rt) { return rt.request("new", {{"type", "times"}})["instance"].get<int>(); };
  const auto step = [&](RuntimeClient& rt, int id) { return rt.request("call", {{"instance", id}, {"method", "step"}, {"args", {{3.0}}}}); };

  factor("1.0");
  rig.rt->request("load", {{"path", station}});
  CHECK(step(*rig.rt, made(*rig.rt)) == json::array({3.0}));

  factor("5.0");
  const json own = rig.control->call("acquire", {{"runtime", runtime}, {"mode", "station"}, {"backend", backend}, {"project", rig.project.string()}, {"own", true}});
  CHECK(own["id"] != rig.lease["id"]);
  {
    RuntimeClient run(own["ipc"].get<std::string>(), std::chrono::seconds(180));
    run.request("load", {{"path", station}});
    CHECK(step(run, made(run)) == json::array({15.0}));
  }
  CHECK(step(*rig.rt, made(*rig.rt)) == json::array({3.0}));  // the window's, a block made after the run too
  rig.control->call("release", {{"lease", own["id"]}});
  const json left = rig.control->call("ps");  // the run's is stopped, not kept warm (Julia's image may still be built in one)
  INFO(left.dump(1));
  const auto listed = [&](const json& id) { return std::ranges::any_of(left, [&](const json& l) { return l["id"] == id; }); };
  CHECK_FALSE(listed(own["id"]));
  CHECK(listed(rig.lease["id"]));
}

// The exec transport (paperboat#1), as on a Mac: the container's /run/pb is a tmpfs of its own, which no host socket
// reaches; paperboatd listens at the lease's runtime.sock in its place and relays each client through `podman exec`.
// The runtime offers its socket alone, the interrupt's files stay in the container, and the lease's end leaves no exec.
TEST_CASE("exec transport: the runtime's socket stays in the container, and paperboatd relays it", "[runtime]") {
  const auto runtime = GENERATE(std::string("python"), std::string("julia"));
  if (const auto why = unusable(runtime, "podman-exec"); !why.empty()) SKIP(why);
  INFO(runtime);
  Rig rig(runtime, "podman-exec", "session");
  RuntimeClient& rt = *rig.rt;
  const bool jl = runtime == "julia";
  const fs::path ipc = rig.lease["ipc"].get<std::string>();
  const std::string name = rig.lease["instance"];
  CHECK(rt.hello()["transports"] == json::array({"uds"}));
  // no bind of the ipc folder: /run/pb is the container's tmpfs, as its user
  const auto mounts = ProcessRunner::run_sync({"podman", "inspect", "--format", "{{range .Mounts}}{{.Destination}} {{end}}", name}, {}, {}, 20s);
  REQUIRE(mounts.ok());
  CHECK(mounts.stdout_text.find("/run/pb") == std::string::npos);
  const auto inside = ProcessRunner::run_sync({"podman", "exec", name, "sh", "-c", "stat -c '%a %u' /run/pb; id -u"}, {}, {}, 20s);
  REQUIRE(inside.ok());
  std::istringstream ids(inside.stdout_text);
  std::string mode, owner, user;
  ids >> mode >> owner >> user;
  CHECK(mode == "700");
  CHECK(owner == user);

  // a 50 MB result through the relay, and several clients at once
  const std::string big = jl ? "s = repeat(\"x\", 50_000_000); print(s); length(s)" : "s = 'x' * 50_000_000\nprint(s, end='')\nlen(s)";
  std::size_t printed = 0;
  CHECK(text(rt.request("eval", {{"code", big}}, [&](const json& m) {
          if (m["type"] == "stream") printed += m["text"].get<std::string>().size();
        })) == "50000000");
  CHECK(printed == 50000000);
  std::vector<std::unique_ptr<RuntimeClient>> many;
  for (int i = 0; i < 4; ++i) many.push_back(std::make_unique<RuntimeClient>(ipc, 60s));
  for (auto& c : many) CHECK(text(c->request("eval", {{"code", "6*7"}})) == "42");
  many.clear();
  const auto execs = [&] {
    return ProcessRunner::run_sync({"pgrep", "-f", "podman exec -i " + name}, {}, {}, 10s).stdout_text;
  };
  CHECK(eventually([&] { return std::ranges::count(execs(), '\n') == 1; }));  // rt's alone: the others' ended with them

  // the interrupt's handshake in the container: `interrupting` there, none of it on the host
  auto busy = std::async(std::launch::async, [&] {
    try {
      rt.request("eval", {{"code", jl ? "println(\"started\"); while true; sleep(0.01); end" : "import time\nprint('started', flush=True)\nwhile True: time.sleep(0.01)"}});
      return std::string("not interrupted");
    } catch (const RuntimeError& e) {
      return e.type;
    }
  });
  std::this_thread::sleep_for(3s);
  CHECK(rig.control->call("interrupt", {{"lease", rig.lease["id"]}})["delivered"] == true);
  REQUIRE(busy.wait_for(60s) == std::future_status::ready);
  CHECK(busy.get() == (jl ? "InterruptException" : "KeyboardInterrupt"));
  CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");
  const auto said = ProcessRunner::run_sync({"podman", "exec", name, "cat", "/run/pb/interrupting"}, {}, {}, 20s);
  CHECK(said.stdout_text.rfind("sent ", 0) == 0);
  std::vector<std::string> on_host;
  for (const auto& e : fs::directory_iterator(ipc)) on_host.push_back(e.path().filename().string());
  CHECK(on_host == std::vector<std::string>{"runtime.sock"});

  // the lease's end: the client reads EOF, and no exec is left
  rig.control->call("release", {{"lease", rig.lease["id"]}});
  CHECK_THROWS_AS(rt.request("ping", json::object()), RuntimeError);
  CHECK(eventually([&] { return execs().empty(); }));
}

// pb#158: Python figures aren't shown yet, and say so: a figure value (matplotlib, plotly), a figure drawn in the
// cell (pyplot's figure numbers), or one displayed. Faked here: the image has no matplotlib.
TEST_CASE("python: a figure says it isn't shown yet", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO("python on " << backend);
  Rig rig("python", backend, "session");
  const auto err = [&](const std::string& code) {
    std::string out;
    rig.rt->request("eval", {{"code", code}}, [&](const json& m) { if (m["type"] == "stream" && m["name"] == "stderr") out += m["text"].get<std::string>(); });
    return out;
  };
  const std::string note = "Figures from Python aren't shown yet in this release; for plots, use a Julia cell with JulixPlot for now.";
  CHECK(err("import sys, types\n"
            "class FigureBase: pass\n"
            "FigureBase.__module__ = 'matplotlib.figure'\n"
            "class Figure(FigureBase): pass\n"
            "class Normalize: pass\n"
            "Normalize.__module__ = 'matplotlib.colors'\n"
            "plt = types.ModuleType('matplotlib.pyplot'); figs = []; plt.get_fignums = lambda: list(figs)\n"
            "sys.modules['matplotlib.pyplot'] = plt\n"
            "1 + 1")
            .empty());
  CHECK_THAT(err("Figure()"), ContainsSubstring(note));
  CHECK(err("Normalize()").empty());  // matplotlib, but not a figure
  CHECK_THAT(err("figs.append(1)"), ContainsSubstring(note));  // plt.plot or plt.show: a new figure
  CHECK(err("x = 2").empty());                                   // that figure is old news
  CHECK_THAT(err("display(Figure())"), ContainsSubstring(note));
}

// pb#511: paperboat.pbr and paperboat.results are on the Python runtime's path (runtimes/python/lib): a session
// imports them, writes a results file and reads it back, -0 and all.
TEST_CASE("python: a session writes and reads a results file with paperboat.results", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO("python on " << backend);
  Rig rig("python", backend, "session");
  CHECK(text(rig.rt->request("eval", {{"code",
                                       "import os, tempfile\n"
                                       "import paperboat.results as results\n"
                                       "p = os.path.join(tempfile.mkdtemp(), 'run.pbr')\n"
                                       "results.save(p, {'t': [0.0, 0.5], 'x': [1.0, -0.0]}, units={'x': 'm'})\n"
                                       "r = results.load(p)\n"
                                       "(r['x'].unit, r['x'].value, r.check(), r.origin['app'])"}})) ==
        "('m', [1.0, -0.0], {'tables/main.csv': 'ok'}, 'script')");
}

TEST_CASE("python: a container's own socket to the pbr service has the lease's rights", "[runtime]") {
  if (const auto why = unusable("python", "podman"); !why.empty()) SKIP(why);
  const bool writable = GENERATE(true, false);
  INFO("writable_project " << writable);
  Daemon d;
  const fs::path hub = d.root / "hub";
  fs::create_directories(hub / ".paperboat");
  fs::create_directories(hub / "Data");
  d.start();
  auto control = d.client();
  const json lease = control->call("acquire", {{"runtime", "python"}, {"mode", "session"}, {"backend", "podman"}, {"project", hub.string()}, {"policy", {{"writable_project", writable}}}, {"readonly_paths", {".paperboat", "Data"}}});
  RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  const json r = rt.request("eval", {{"code", R"py(
import http.client, json, os, socket
class Pbr(http.client.HTTPConnection):
    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.connect(os.environ['PAPERBOAT_PBR'])
def ask(method, route, body=None, type='application/json'):
    c = Pbr('pbr')
    c.request(method, '/pbr/0/' + route, body, {'Paperboat-Pbr': '0', 'Content-Type': type})
    a = c.getresponse()
    return a.status, json.loads(a.read() or b'null')
def save(path, root):
    s, w = ask('POST', 'write?root=' + root, json.dumps({'kind': 'results', 'path': path, 'manifest': {'origin': {'app': 'test'}, 'results': {}}}))
    return s if s != 200 else ask('POST', 'write/' + w['id'] + '/finish?root=' + root, '{}')[0]
roots = ask('GET', 'hello')[1]['roots']
' '.join(map(str, [os.environ['PAPERBOAT_PBR'], [(x['root'], x['dir'], x['write']) for x in roots], save('run.pbr', 'project'),
                   save('Data/run.pbr', 'project'), save('.paperboat/run.pbr', 'project'), save('run.pbr', 'r1')]))
)py"}});
  const std::string may = writable ? "True" : "False";
  INFO(text(r));
  CHECK(text(r).find("/run/pb/pbr.sock [('project', '/work/project', " + may + ")") != std::string::npos);
  CHECK(text(r).find(writable ? " 200 403 400 403" : " 403 403 403 403") != std::string::npos);
  CHECK(fs::exists(hub / "run.pbr") == writable);
  CHECK(fs::is_empty(hub / "Data"));
  CHECK(fs::is_empty(hub / ".paperboat"));
  control->call("release", {{"lease", lease["id"]}});
}

// #74: what `paperboat package add python` installed ($PAPERBOAT_DEPS/venv) is importable from a
// session and from a station. A first session plants a module in the venv's site-packages for its own
// interpreter, as pip would; the runtimes started after it import it.
TEST_CASE("python: the package volume's venv is on sys.path", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO("python on " << backend);
  Rig rig("python", backend, "session");
  rig.rt->request("eval", {{"code",
                            "import os, sys\n"
                            "sp = os.path.join(os.environ['PAPERBOAT_DEPS'], 'venv', 'lib', f'python{sys.version_info[0]}.{sys.version_info[1]}', 'site-packages')\n"
                            "os.makedirs(sp, exist_ok=True)\n"
                            "open(os.path.join(sp, 'pb_dep_probe.py'), 'w').write('VALUE = 7\\n')"}});
  // the venv appeared while this session ran: it is on sys.path for the next eval (pb#90)
  CHECK(text(rig.rt->request("eval", {{"code", "import pb_dep_probe; pb_dep_probe.VALUE"}})) == "7");
  rig.rt.reset();
  rig.control->call("release", {{"lease", rig.lease["id"]}});
  std::ofstream(rig.project / "uses_dep.py") << R"py(
import paperboat_runtime as pb
import pb_dep_probe

class Probe:
    def value(self):
        return pb_dep_probe.VALUE

pb.register("probe", Probe)
)py";
  auto acquire = [&](const std::string& mode) {
    const json l = rig.control->call("acquire", {{"runtime", "python"}, {"mode", mode}, {"backend", backend}, {"project", rig.project.string()}});
    return std::make_unique<RuntimeClient>(l["ipc"].get<std::string>(), std::chrono::seconds(180));
  };

  SECTION("session") {
    auto rt = acquire("session");
    CHECK(text(rt->request("eval", {{"code", "import pb_dep_probe; pb_dep_probe.VALUE"}})) == "7");
  }
  SECTION("station") {
    auto rt = acquire("station");
    rt->request("load", {{"path", "uses_dep.py"}});
    const int p = rt->request("new", {{"type", "probe"}})["instance"];
    CHECK(rt->request("call", {{"instance", p}, {"method", "value"}}) == 7);
  }
}

// What the package cache of the Julia runtime holds in a volume (compiled/v1.x/PaperboatRuntime), by file name
std::vector<std::string> julia_cache(const fs::path& volume) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& v : fs::directory_iterator(volume / "compiled", ec))
    for (const auto& f : fs::directory_iterator(v.path() / "PaperboatRuntime", ec)) out.push_back(f.path().filename().string());
  std::ranges::sort(out);
  return out;
}
// A finished image and nothing else: its .ji and its library
bool image_only(const fs::path& volume) {
  const auto files = julia_cache(volume);
  return files.size() == 2 && std::ranges::none_of(files, [](const std::string& f) { return f.starts_with("jl_") || f.ends_with(".pidfile"); });
}
// In a session: whether the runtime was loaded from an image (a package) or included from source
constexpr const char* kFromImage = "parentmodule(Main.PaperboatRuntime) === Main.PaperboatRuntime";

// pb#89, paperboat#661: the first runtime of a depot runs from source and asks for its precompiled image. paperboatd has
// it built in the package volume, though the station that asked ended long before, over what a stopped build left there
// (its pidfile, which held up the next one, and its jl_… files). Every runtime after it loads that and has nothing of
// its own to compile.
TEST_CASE("julia: the runtime loads precompiled from the package volume", "[runtime][precompile]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  // the stopped build's process: in a container, one of a host that is gone; natively, one of this host's
  Rig rig("julia", backend, "station", false, {"julia", "--startup-file=no", "-e", R"jl(
    cache = mkpath(joinpath(DEPOT_PATH[1], "compiled", "v$(VERSION.major).$(VERSION.minor)", "PaperboatRuntime"))
    write(joinpath(cache, "IP1ug_old.ji.pidfile"), "999999999 $(gethostname())")
    foreach(f -> touch(joinpath(cache, f)), ["jl_AbCdEf", "jl_GhIjKl"])
    write(joinpath(DEPOT_PATH[1], "left-by-stopped-build"), join(sort(readdir(cache)), " "))
  )jl"});
  const fs::path volume = rig.lease["deps"].get<std::string>();
  {  // as `before` left it: the build that clears these files starts 10 s after the runtime asks, which a slow start passes
    std::ifstream in(volume / "left-by-stopped-build");
    const std::string left{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK(left == "IP1ug_old.ji.pidfile jl_AbCdEf jl_GhIjKl");
  }
  rig.rt->request("load", {{"path", "blocks.jl"}});
  rig.rt.reset();
  rig.control->call("release", {{"lease", rig.lease["id"]}, {"stop", true}});
  rig.control = rig.d.client();  // the app closed too: no client holds anything
  REQUIRE(eventually([&] { return rig.d.log().find("built julia@") != std::string::npos; }, 180s));
  CHECK(image_only(volume));
  CHECK(rig.control->call("ps").empty());

  for (const bool readonly : {false, true}) {  // an example reads the image every project's leases share
    INFO("readonly: " << readonly);
    const json l = rig.control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", rig.project.string()}, {"readonly", readonly}});
    RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(180));
    CHECK(text(rt.request("eval", {{"code", kFromImage}})) == "true");
    CHECK(text(rt.request("eval", {{"code", "v = [1.0, 2.0]; v .* 2"}})) == "2-element Vector{Float64}:\n 2.0\n 4.0");
    const json vars = rt.request("variables");
    CHECK(std::ranges::any_of(vars, [](const json& v) { return v["name"] == "v" && v["type"] == "Vector{Float64}" && v["size"] == 2; }));
    CHECK(rt.request("complete", {{"code", "printl"}, {"pos", 6}})["matches"] == json::array({"println"}));
  }
  const std::string log = rig.d.log();
  CHECK(log.find("building julia@") == log.rfind("building julia@"));  // once
}

// Another build may be live in the same folder (an older paperboat's runtime, another machine's): its files stay.
TEST_CASE("julia: a build leaves a live build's files alone", "[runtime][precompile]") {
  const std::string julia = which(shipped().resolve("julia") ? shipped().resolve("julia")->native_requires : "");
  if (julia.empty()) SKIP("julia is not available here");
  const fs::path depot = fs::temp_directory_path() / ("pb-depot-" + std::to_string(::getpid()));
  const std::string script = (fs::path(PAPERBOAT_RUNTIMES_DIR) / "julia" / "lib" / "serve.jl").string();
  const std::vector<std::pair<std::string, std::string>> env = {{"JULIA_DEPOT_PATH", depot.string() + ":"}};
  const auto v = ProcessRunner::run_sync({julia, "--startup-file=no", "-e", "print(VERSION.major, '.', VERSION.minor)"}, {}, env, 60s);
  const fs::path cache = depot / "compiled" / ("v" + v.stdout_text) / "PaperboatRuntime";
  fs::create_directories(cache);
  const fs::path pidfile = cache / "x.ji.pidfile", writing = cache / "jl_AbCdEf";
  std::ofstream(pidfile) << "7 another-host";
  std::ofstream(writing).flush();
  std::atomic<bool> live = true;
  std::thread other([&] {  // as Base touches its pidfile while it builds
    while (live) {
      std::error_code ec;
      fs::last_write_time(pidfile, fs::file_time_type::clock::now(), ec);
      std::this_thread::sleep_for(2s);
    }
  });
  const auto build = ProcessRunner::run_sync({julia, "--startup-file=no", script, "precompile"}, {}, env, 180s);
  live = false;
  other.join();
  INFO(build.stderr_text);
  CHECK(build.ok());
  CHECK(fs::exists(writing));
  CHECK(fs::exists(pidfile));
  fs::remove_all(depot);
}

// pb#89: variables names each type once and prints no more of a value than its summary shows.
TEST_CASE("julia: variables is the same, and bounded", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  Rig rig("julia", backend, "session");
  RuntimeClient& rt = *rig.rt;
  rt.request("eval", {{"code",
                       "for i in 1:300; Core.eval(@__MODULE__, :($(Symbol(:vec, i)) = rand(100))); end\n"
                       "big = collect(1:10^6); d = Dict(\"α\" => 1); u = \"αβγ\"^100; nt = (a = 1, b = [1, 2]);\n"
                       "struct Endless end; Base.show(io::IO, ::Endless) = while true; print(io, \"ab\"); end\n"
                       "never = Endless();"}});
  const auto t0 = std::chrono::steady_clock::now();
  const json vars = rt.request("variables");  // never finishes printing `never`, but stops at its summary
  CHECK(std::chrono::steady_clock::now() - t0 < 30s);
  std::map<std::string, json> by;
  for (const auto& v : vars) by[v["name"]] = v;
  CHECK(std::ranges::count_if(vars, [](const json& v) { return v["name"].get<std::string>().starts_with("vec"); }) == 300);
  std::string ab;
  while (ab.size() < 120) ab += "ab";
  CHECK(by["never"]["summary"] == ab);
  CHECK(by["never"]["type"].get<std::string>().ends_with("Endless"));  // as string(typeof(never)) prints it
  CHECK(by["big"]["size"] == 1000000);
  CHECK(by["u"]["summary"].get<std::string>().size() > 120);  // 120 characters, not bytes
  // the same type names and summaries as printing each value in full
  for (const std::string name : {"vec1", "vec300", "big", "d", "u", "nt"}) {
    INFO(name);
    std::string out;
    rt.request("eval", {{"code", "print(string(typeof(" + name + ")), '\\n', first(repr(" + name + "; context = :limit => true), 120))"}},
               [&](const json& m) { if (m["type"] == "stream") out += m["text"].get<std::string>(); });
    const auto nl = out.find('\n');
    REQUIRE(nl != std::string::npos);
    CHECK(by[name]["type"] == out.substr(0, nl));
    CHECK(by[name]["summary"] == out.substr(nl + 1));
  }

  rt.request("eval", {{"code", "for i in 1:5100; Core.eval(@__MODULE__, :($(Symbol(:many, i)) = $i)); end"}});
  CHECK(rt.request("variables").size() == 5000);  // the first 5000 by name
}

// pb#85: an example opened read-only. Its runtime reads and runs it, writes where it is (the lease's work
// folder), and a write into the project fails with an error that says it is read-only and to copy it.
TEST_CASE("a read-only project can be read but never written", "[runtime]") {
  const auto runtime = GENERATE(std::string("python"), std::string("julia"));
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  if (backend == "native" && ReadOnlyProject::mechanism().empty()) SKIP("no native sandbox for read-only projects here");
  INFO(runtime << " on " << backend);
  const bool jl = runtime == "julia";

  SECTION("a session") {
    Rig rig(runtime, backend, "session", true);
    RuntimeClient& rt = *rig.rt;
    CHECK(rig.lease["readonly"] == true);
    const fs::path work = rig.lease["work"].get<std::string>();
    if (!jl) rt.request("eval", {{"code", "import os"}});
    // read: the example's own files
    CHECK(text(rt.request("eval", {{"code", jl ? "length(read(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"helper.py\"), String))"
                                               : "len(open(os.path.join(os.environ['PAPERBOAT_PROJECT'], 'helper.py')).read())"}})) == "8");
    // a relative write lands in the working directory: the lease's work folder
    rt.request("eval", {{"code", jl ? "write(\"out.txt\", \"made\")" : "open('out.txt', 'w').write('made')"}});
    CHECK(fs::exists(work / "out.txt"));
    CHECK_FALSE(fs::exists(rig.project / "out.txt"));
    // every way into the project fails, and says why
    const std::vector<std::string> writes =
        jl ? std::vector<std::string>{"write(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"new.txt\"), \"x\")",
                                      "open(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"helper.py\"), \"a\") do io; write(io, \"x\"); end",
                                      "rm(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"helper.py\"))",
                                      "mkdir(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"sub\"))"}
           : std::vector<std::string>{"open(os.path.join(os.environ['PAPERBOAT_PROJECT'], 'new.txt'), 'w')",
                                      "open(os.path.join(os.environ['PAPERBOAT_PROJECT'], 'helper.py'), 'a').write('x')",
                                      "os.remove(os.path.join(os.environ['PAPERBOAT_PROJECT'], 'helper.py'))",
                                      "os.mkdir(os.path.join(os.environ['PAPERBOAT_PROJECT'], 'sub'))"};
    for (const auto& code : writes) {
      INFO(code);
      try {
        rt.request("eval", {{"code", code}});
        FAIL("the write went through");
      } catch (const RuntimeError& e) {
        CHECK_THAT(e.what(), ContainsSubstring("is read-only: it is an example; copy it to change it"));
      }
    }
    CHECK_FALSE(fs::exists(rig.project / "new.txt"));
    CHECK_FALSE(fs::exists(rig.project / "sub"));
    // Malachite QA N5: in a folder of the project (Malachite runs a note's cells in its folder) the working directory is
    // read-only too, so the error offers the lease's work folder instead, never a folder of the project
    try {
      rt.request("eval", {{"code", jl ? "cd(ENV[\"PAPERBOAT_PROJECT\"]); write(\"figure.svg\", \"<svg/>\")"
                                      : "os.chdir(os.environ['PAPERBOAT_PROJECT']); open('figure.svg', 'w')"}});
      FAIL("the write went through");
    } catch (const RuntimeError& e) {
      const std::string what = e.what();
      INFO(what);
      CHECK_THAT(what, ContainsSubstring("is read-only: it is an example; copy it to change it, or write under the lease's work folder, "));
      CHECK_THAT(what, !ContainsSubstring("the working directory"));
    }
    CHECK_FALSE(fs::exists(rig.project / "figure.svg"));
    if (jl) {  // pb#167: the package volume every project shares is read, never written, by an example
      const fs::path shared = fs::path(rig.lease["deps"].get<std::string>()).parent_path() / "shared";
      CHECK(text(rt.request("eval", {{"code", "isdir(DEPOT_PATH[2])"}})) == "true");
      CHECK_THROWS(rt.request("eval", {{"code", "touch(joinpath(DEPOT_PATH[2], \"from-readonly\"))"}}));
      CHECK_FALSE(fs::exists(shared / "from-readonly"));
      rt.request("eval", {{"code", "touch(joinpath(DEPOT_PATH[1], \"mine\"))"}});  // its own volume, first
      CHECK(fs::exists(fs::path(rig.lease["deps"].get<std::string>()) / "mine"));
    }
    std::ifstream helper(rig.project / "helper.py");
    CHECK(std::string(std::istreambuf_iterator<char>(helper), {}) == "TWO = 2\n");
  }

  SECTION("a station loads and runs it") {
    Rig rig(runtime, backend, "station", true);
    RuntimeClient& rt = *rig.rt;
    CHECK(rt.request("load", {{"path", rig.file(runtime)}})["types"][0]["name"] == "gain");
    const int inst = rt.request("new", {{"type", "gain"}, {"params", {{"k", 2.0}}}})["instance"].get<int>();
    CHECK(rt.request("call", {{"instance", inst}, {"method", "step"}, {"args", {{1.0, 2.0}}}}) == json::array({2.0, 4.0}));
    CHECK_FALSE(fs::exists(rig.project / "__pycache__"));
    if (kNoFastPath) SKIP(kNoFastPath);
    rt.open_fast(8);  // its shared memory is in the lease's ipc folder: writable
    CHECK(rt.call_fast(rt.bind(inst, "step"), std::vector<double>{1, 2}) == std::vector<double>{2, 4});
  }
}

// The opened folder is the user's (the owner, 2026-12-08): a Julix session asks for policy.writable_project, so
// `save("figure.svg", fig)` or a CSV a script writes lands beside the script, the user's own file (keep-id in podman,
// the user's own process natively), never root's or a subordinate id's. An example (`readonly`) still refuses.
TEST_CASE("julia: a session with policy.writable_project writes into the opened folder as the user; an example's can't", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  Daemon d;
  const fs::path project = d.root / "opened";
  fs::create_directories(project / "scripts");
  std::ofstream(project / "scripts" / "plot.jl") << "1 + 1\n";
  d.start();
  auto control = d.client();
  const auto owned = [](const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && st.st_uid == ::getuid() && st.st_gid == ::getgid();
  };

  SECTION("the opened folder") {
    const json lease = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}, {"policy", {{"writable_project", true}}}});
    CHECK(lease["readonly"] == false);
    CHECK(lease["weakened"] == json::array({"writable project"}));
    RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
    // as Julix runs a script: in its file's folder, then relative names
    rt.request("eval", {{"code",
                         "cd(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"scripts\")); write(\"figure.svg\", \"<svg/>\"); "
                         "mkpath(\"out\"); write(joinpath(\"out\", \"data.csv\"), \"a,b\\n1,2\\n\"); "
                         "write(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"top.txt\"), \"x\"); nothing"}});
    for (const auto& p : {project / "scripts" / "figure.svg", project / "scripts" / "out", project / "scripts" / "out" / "data.csv",
                          project / "top.txt"}) {
      INFO(p);
      CHECK(fs::exists(p));
      CHECK(owned(p));
    }
    std::ifstream csv(project / "scripts" / "out" / "data.csv");
    CHECK(std::string(std::istreambuf_iterator<char>(csv), {}) == "a,b\n1,2\n");
    // and it can change and remove the user's files, as the user can
    rt.request("eval", {{"code", "rm(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"top.txt\")); nothing"}});
    CHECK_FALSE(fs::exists(project / "top.txt"));
    control->call("release", {{"lease", lease["id"]}});
  }

  SECTION("without the policy, a container keeps it read-only (the default)") {
    if (backend == "native") SKIP("natively a project is the user's own folder, written as the user (docs/control.md)");
    const json lease = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}});
    RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
    CHECK_THROWS(rt.request("eval", {{"code", "write(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"figure.svg\"), \"<svg/>\")"}}));
    CHECK_FALSE(fs::exists(project / "figure.svg"));
    control->call("release", {{"lease", lease["id"]}});
  }

  SECTION("an example, opened in place, refuses every write, and writable_project can't undo that") {
    if (backend == "native" && ReadOnlyProject::mechanism().empty()) SKIP("no native sandbox for read-only projects here");
    CHECK_THROWS_WITH(control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}, {"readonly", true}, {"policy", {{"writable_project", true}}}}),
                      ContainsSubstring("can't also be writable"));
    const json lease = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}, {"readonly", true}});
    RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
    try {
      rt.request("eval", {{"code", "cd(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"scripts\")); write(\"figure.svg\", \"<svg/>\")"}});
      FAIL("the write went through");
    } catch (const RuntimeError& e) {
      CHECK_THAT(e.what(), ContainsSubstring("is read-only: it is an example; copy it to change it"));
    }
    CHECK_FALSE(fs::exists(project / "scripts" / "figure.svg"));
    control->call("release", {{"lease", lease["id"]}});
  }
}

// A Malachite cell writes into the hub the user opened, beside its note (the owner, 2026-12-08), but never into the
// hub's own folder, .paperboat (its id and settings, history bundles, the cells' outputs): readonly_paths, a read-only
// mount over the writable project. Natively the runtime is the user's own process: nothing keeps it, and the lease says so.
TEST_CASE("python: readonly_paths keeps an app's own folder in a writable project read-only", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO("python on " << backend);
  Daemon d;
  const fs::path hub = d.root / "hub";
  fs::create_directories(hub / ".paperboat" / "history");
  fs::create_directories(hub / "notes");
  std::ofstream(hub / ".paperboat" / "hub.toml") << "id = \"h_1\"\n";
  std::ofstream(hub / ".paperboat" / "history" / "m.bundle") << "bundle";
  d.start();
  auto control = d.client();
  const json lease = control->call("acquire", {{"runtime", "python"}, {"mode", "session"}, {"backend", backend}, {"project", hub.string()}, {"policy", {{"writable_project", true}}}, {"readonly_paths", {".paperboat"}}});
  if (backend == "native") {
    CHECK(lease["readonly_paths"] == json::array());
    CHECK(lease["isolation"] == json::array({"native: environment cleaned, no sandbox (readonly_paths not kept)"}));
    control->call("release", {{"lease", lease["id"]}});
    SKIP("natively the runtime is the user's own process: nothing keeps readonly_paths (docs/control.md)");
  }
  CHECK(lease["readonly_paths"] == json::array({".paperboat"}));
  RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  // as Malachite runs a cell: in its note's folder, then relative names
  rt.request("eval", {{"code",
                       "import os; os.chdir(os.path.join(os.environ['PAPERBOAT_PROJECT'], 'notes'))\n"
                       "open('figure.svg', 'w').write('<svg/>')\nos.makedirs('out', exist_ok=True)\n"
                       "open('out/data.csv', 'w').write('a,b\\n')"}});
  CHECK(fs::exists(hub / "notes" / "figure.svg"));
  CHECK(fs::exists(hub / "notes" / "out" / "data.csv"));
  const json r = rt.request("eval", {{"code", R"py(
import os, shutil
refused = []
for what, f in [
    ('new file', lambda: open('../.paperboat/new.txt', 'w').write('x')),
    ('overwrite', lambda: open('../.paperboat/hub.toml', 'w').write('x')),
    ('append', lambda: open('../.paperboat/history/m.bundle', 'a').write('x')),
    ('remove', lambda: os.remove('../.paperboat/hub.toml')),
    ('mkdir', lambda: os.mkdir('../.paperboat/made')),
    ('rename in', lambda: os.rename('figure.svg', '../.paperboat/figure.svg')),
    ('rename it', lambda: os.rename('../.paperboat', '../moved')),
    ('rmtree', lambda: shutil.rmtree('../.paperboat')),
]:
    try:
        f()
    except OSError:
        refused.append(what)
','.join(refused)
)py"}});
  CHECK(text(r) == "'new file,overwrite,append,remove,mkdir,rename in,rename it,rmtree'");
  std::ifstream toml(hub / ".paperboat" / "hub.toml"), bundle(hub / ".paperboat" / "history" / "m.bundle");
  CHECK(std::string(std::istreambuf_iterator<char>(toml), {}) == "id = \"h_1\"\n");
  CHECK(std::string(std::istreambuf_iterator<char>(bundle), {}) == "bundle");
  CHECK_FALSE(fs::exists(hub / ".paperboat" / "new.txt"));
  CHECK(fs::exists(hub / "notes" / "figure.svg"));  // the rename in was refused: it stays where it was
  control->call("release", {{"lease", lease["id"]}});
}

// pb#92: a Julia session has include and eval, as a module has: a relative include resolves against the
// including file, else the working folder.
TEST_CASE("julia: a session has include and eval", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  Rig rig("julia", backend, "session");
  RuntimeClient& rt = *rig.rt;
  fs::create_directories(rig.project / "inc");
  std::ofstream(rig.project / "inc" / "a.jl") << "include(\"b.jl\")\na_val = b_val + 1\n";
  std::ofstream(rig.project / "inc" / "b.jl") << "b_val = 41\n";
  auto check = [&] {
    CHECK(text(rt.request("eval", {{"code", "include(joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"inc\", \"a.jl\"))"}})) == "42");
    CHECK(text(rt.request("eval", {{"code", "cd(mktempdir()); write(\"w.jl\", \"w_val = 5\"); include(\"w.jl\"); w_val"}})) == "5");  // the working folder
    CHECK(text(rt.request("eval", {{"code", "eval(:(e_val = 3)); e_val"}})) == "3");
    CHECK(text(rt.request("eval", {{"code", "include(x -> :(7), \"w.jl\")"}})) == "7");  // with a mapexpr
  };
  check();
  rt.request("reset");
  check();
  // a client sets the file a later eval runs as (Julix's enter): its includes resolve beside it, after a cd too
  fs::create_directories(rig.project / "sub");
  std::ofstream(rig.project / "sub" / "helper.jl") << "9\n";
  rt.request("eval", {{"code", "task_local_storage(:SOURCE_PATH, joinpath(ENV[\"PAPERBOAT_PROJECT\"], \"sub\", \"b.jl\")); nothing"}});
  CHECK(text(rt.request("eval", {{"code", "cd(ENV[\"PAPERBOAT_PROJECT\"]); include(\"helper.jl\")"}})) == "9");
  CHECK(std::ranges::none_of(rt.request("variables"), [](const json& v) { return v["name"] == "include" || v["name"] == "eval"; }));
}

// pb#90: a long PAPERBOAT_HOME (here the state folder) leaves the lease's socket short enough to connect to.
TEST_CASE("a long state folder still gives a socket the runtime can listen on", "[runtime]") {
  const auto runtime = GENERATE(from_range(sessions()));
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  INFO(runtime << " on " << backend);
  Daemon d;
  d.state = d.root / std::string(100, 'h') / "state";
  d.start();
  auto control = d.client();
  const json lease = control->call("acquire", {{"runtime", runtime}, {"mode", "session"}, {"backend", backend}});
  CHECK((fs::path(lease["ipc"].get<std::string>()) / "runtime.sock").string().size() < 108);
  RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");
}

// pb#90: `paperboat package add julia <git url>` adds from the URL, as Pkg does (for you, in every folder: user scope only).
TEST_CASE("julia: package add takes a git URL", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  Daemon d;
  d.start();
  // the repository where the user-scope lease can see it: in the user volume (Julia's shared depot)
  const fs::path project = d.root / "project", tiny = d.state / "deps" / "julia-1-11" / "shared" / "src" / "Tiny";
  fs::create_directories(project);
  fs::create_directories(tiny / "src");
  std::ofstream(tiny / "Project.toml") << "name = \"Tiny\"\nuuid = \"8c0a1a5e-2a66-4bd8-9a6a-6f0c3b8c1e01\"\nversion = \"0.1.0\"\n";
  std::ofstream(tiny / "src" / "Tiny.jl") << "module Tiny\nhello() = 42\nend\n";
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", tiny.string(), "-c", "user.name=t", "-c", "user.email=t@t"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, 30s).ok());
  };
  git({"init", "-q"});
  git({"add", "."});
  git({"commit", "-q", "-m", "tiny"});
  const std::string url = "file://" + (backend == "podman" ? std::string("/work/deps/src/Tiny") : tiny.string());
  const auto home = d.cli_env();
  const auto add = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "package", "add", "julia", url, "--backend", backend,
                                            "--socket", d.socket.string(), "--json"},
                                           {}, home, 10min);
  INFO(add.stdout_text << add.stderr_text);
  REQUIRE(add.ok());
  const json pkgs = json::parse(add.stdout_text)["packages"];
  CHECK(std::ranges::any_of(pkgs, [](const json& p) { return p["name"] == "Tiny"; }));
  auto control = d.client();  // holds the lease
  const json l = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}});
  RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(180));
  CHECK(text(rt.request("eval", {{"code", "using Tiny; Tiny.hello()"}})) == "42");
  // a URL is still only a URL: nothing else goes into the script
  const auto bad = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "package", "add", "julia", "https://x/\"); run(`id`); (\"",
                                            "--socket", d.socket.string()},
                                           {}, home, 30s);
  CHECK(bad.exit_code == 2);
}

// pb#412: a later add moved a version that had been asked for (Pkg's tiered resolve), and the record still said it
TEST_CASE("julia: a version added for every folder stays while later adds resolve (pb#412)", "[runtime]") {
  if (const auto why = unusable("julia", "podman"); !why.empty()) SKIP(why);
  Daemon d;
  d.start();
  const fs::path depot = d.state / "deps" / "julia-1-11" / "shared";
  const auto git = [&](const fs::path& dir, std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t"});
    const auto r = ProcessRunner::run_sync(args, {}, {}, 30s);
    REQUIRE(r.ok());
    return r.stdout_text;
  };
  // a registry of the test's own: PbDep at 1.0.0 and 1.1.0, and PbNewer, which needs PbDep 1.1
  const std::string dep = "a1b2c3d4-0000-4000-8000-000000000412", newer = "a1b2c3d4-0000-4000-8000-000000000413";
  const auto commit = [&](const std::string& name, const std::string& project) {
    const fs::path dir = depot / "src" / name;
    fs::create_directories(dir / "src");
    std::ofstream(dir / "Project.toml") << project;
    std::ofstream(dir / "src" / (name + ".jl")) << "module " << name << "\nend\n";
    if (!fs::exists(dir / ".git")) git(dir, {"init", "-q"});
    git(dir, {"add", "."});
    git(dir, {"commit", "-q", "-m", "x"});
    return git(dir, {"rev-parse", "HEAD^{tree}"}).substr(0, 40);
  };
  const std::string named = "name = \"PbDep\"\nuuid = \"" + dep + "\"\n";
  const std::string one = commit("PbDep", named + "version = \"1.0.0\"\n"), two = commit("PbDep", named + "version = \"1.1.0\"\n");
  const std::string needs = commit("PbNewer", "name = \"PbNewer\"\nuuid = \"" + newer + "\"\nversion = \"0.1.0\"\n[deps]\nPbDep = \"" + dep + "\"\n[compat]\nPbDep = \"1.1\"\n");
  const fs::path reg = depot / "registries" / "PbLocal";
  const auto entry = [&](const std::string& name, const std::string& uuid, const std::string& versions) {
    fs::create_directories(reg / "P" / name);
    std::ofstream(reg / "P" / name / "Package.toml") << "name = \"" << name << "\"\nuuid = \"" << uuid << "\"\nrepo = \"file:///work/deps/src/" << name << "\"\n";
    std::ofstream(reg / "P" / name / "Versions.toml") << versions;
  };
  entry("PbDep", dep, "[\"1.0.0\"]\ngit-tree-sha1 = \"" + one + "\"\n[\"1.1.0\"]\ngit-tree-sha1 = \"" + two + "\"\n");
  entry("PbNewer", newer, "[\"0.1.0\"]\ngit-tree-sha1 = \"" + needs + "\"\n");
  std::ofstream(reg / "P" / "PbNewer" / "Deps.toml") << "[\"0\"]\nPbDep = \"" << dep << "\"\n";
  std::ofstream(reg / "P" / "PbNewer" / "Compat.toml") << "[\"0\"]\nPbDep = \"1.1.0-1\"\n";
  std::ofstream(reg / "Registry.toml") << "name = \"PbLocal\"\nuuid = \"a1b2c3d4-0000-4000-8000-0000000004aa\"\n[packages]\n"
                                       << dep << " = { name = \"PbDep\", path = \"P/PbDep\" }\n"
                                       << newer << " = { name = \"PbNewer\", path = \"P/PbNewer\" }\n";
  const auto paperboat = [&](std::vector<std::string> args) {
    args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
    args.insert(args.end(), {"--backend", "podman", "--socket", d.socket.string()});
    return ProcessRunner::run_sync(args, {}, d.cli_env(), 10min);
  };
  const auto manifest = [&] {
    std::stringstream ss;
    ss << std::ifstream(depot / "environments" / "paperboat" / "Manifest.toml").rdbuf();
    return ss.str();
  };
  auto r = paperboat({"addon", "add", "julia-package", "PbDep@1.0.0"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(manifest(), ContainsSubstring("version = \"1.0.0\""));
  // one that needs a newer PbDep is refused, and the version asked for stays
  r = paperboat({"addon", "add", "julia-package", "PbNewer"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("PbDep"));
  CHECK_THAT(manifest(), ContainsSubstring("version = \"1.0.0\""));
  CHECK_THAT(manifest(), !ContainsSubstring("PbNewer"));
  // another version asked for takes its place, and what needs it then goes in
  r = paperboat({"addon", "add", "julia-package", "PbDep@1.1.0"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(manifest(), ContainsSubstring("version = \"1.1.0\""));
  r = paperboat({"addon", "add", "julia-package", "PbNewer"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  // and a pinned one is removed as any other
  CHECK(paperboat({"addon", "remove", "julia-package", "PbNewer"}).ok());
  CHECK(paperboat({"addon", "remove", "julia-package", "PbDep"}).ok());
  CHECK_THAT(manifest(), !ContainsSubstring("PbDep"));
  // its repository takes the place of the version asked for before
  REQUIRE(paperboat({"addon", "add", "julia-package", "PbDep@1.0.0"}).ok());
  r = paperboat({"addon", "add", "julia-package", "file:///work/deps/src/PbDep"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(manifest(), ContainsSubstring("version = \"1.1.0\""));
  CHECK(paperboat({"addon", "remove", "julia-package", "PbDep"}).ok());
  CHECK_THAT(manifest(), !ContainsSubstring("PbDep"));
}

// pb#257, the user scope: `addon add julia-package` with no --project puts the package in @paperboat, once, and a
// session in any folder (Julix's, Malachite's) loads it with `using`. Natively the depot is the same shared volume.
TEST_CASE("julia: a package added for every folder loads in every folder's session (pb#257)", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  Daemon d;
  d.start();
  // the package's repository where the user-scope lease can see it: in the user volume (Julia's shared depot)
  const fs::path depot = d.state / "deps" / "julia-1-11" / "shared", tiny = depot / "src" / "TinyEvery";
  fs::create_directories(tiny / "src");
  std::ofstream(tiny / "Project.toml") << "name = \"TinyEvery\"\nuuid = \"4f1d6c2a-7b3e-4a9d-8c5f-2e1b0a9d8c7e\"\nversion = \"0.1.0\"\n";
  std::ofstream(tiny / "src" / "TinyEvery.jl") << "module TinyEvery\nhello() = 257\nend\n";
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", tiny.string(), "-c", "user.name=t", "-c", "user.email=t@t"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, 30s).ok());
  };
  git({"init", "-q"});
  git({"add", "."});
  git({"commit", "-q", "-m", "tiny"});
  const std::string url = "file://" + (backend == "podman" ? std::string("/work/deps/src/TinyEvery") : tiny.string());
  const auto add = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "addon", "add", "julia-package", url, "--name", "TinyEvery",
                                            "--backend", backend, "--socket", d.socket.string()},
                                           {}, d.cli_env(), 10min);
  INFO(add.stdout_text << add.stderr_text);
  REQUIRE(add.ok());
  CHECK_THAT(add.stdout_text, ContainsSubstring("TinyEvery"));
  auto control = d.client();  // holds the leases
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const json l = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}});
    RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(180));
    CHECK(text(rt.request("eval", {{"code", "using TinyEvery; TinyEvery.hello()"}})) == "257");
  }
}

// An add that is killed changes nothing: Pkg works on a copy of @paperboat, swapped in once it is done. A package that is in
// the Project.toml only, as an add killed between Pkg's two files left it before that, is said by doctor and taken out.
TEST_CASE("julia: a killed add leaves every folder's packages as they were; one half in is said and taken out", "[runtime]") {
  if (const auto why = unusable("julia", "podman"); !why.empty()) SKIP(why);
  Daemon d;
  d.start();
  const fs::path depot = d.state / "deps" / "julia-1-11" / "shared", env = depot / "environments" / "paperboat", held = depot / "held";
  const auto repo = [&](const std::string& name, const std::string& uuid, const std::string& code) {
    const fs::path dir = depot / "src" / name;
    fs::create_directories(dir / "src");
    std::ofstream(dir / "Project.toml") << "name = \"" << name << "\"\nuuid = \"" << uuid << "\"\nversion = \"1.0.0\"\n";
    std::ofstream(dir / "src" / (name + ".jl")) << "module " << name << "\n"
                                                << code << "\nend\n";
    for (std::vector<std::string> args : {std::vector<std::string>{"init", "-q"}, {"add", "."}, {"commit", "-q", "-m", "x"}}) {
      args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t"});
      REQUIRE(ProcessRunner::run_sync(args, {}, {}, 30s).ok());
    }
    return "file:///work/deps/src/" + name;
  };
  const std::string slow_uuid = "a1b2c3d4-0000-4000-8000-000000000702";
  const std::string one = repo("PbOne", "a1b2c3d4-0000-4000-8000-000000000701", "v() = 1"), two = repo("PbTwo", "a1b2c3d4-0000-4000-8000-000000000703", "v() = 2"),
                    // precompiling it, the last thing an add does, says so and waits
      slow = repo("PbSlow", slow_uuid, "if ccall(:jl_generating_output, Cint, ()) == 1\n  write(joinpath(first(DEPOT_PATH), \"held\"), \"\")\n  sleep(600)\nend");
  const auto argv = [&](std::vector<std::string> args) {
    args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
    args.insert(args.end(), {"--socket", d.socket.string()});
    return args;
  };
  // its state is the daemon's, and no index is asked for
  std::ofstream(d.root / "indexes.toml") << "";
  const std::vector<std::pair<std::string, std::string>> home = {{"PAPERBOAT_HOME", d.root.string()}, {"PAPERBOAT_DATA_DIR", d.root.string()}};
  const auto paperboat = [&](std::vector<std::string> args) { return ProcessRunner::run_sync(argv(std::move(args)), {}, home, 10min); };
  const auto files = [&] {
    std::string text;
    for (const char* f : {"Project.toml", "Manifest.toml"}) {
      std::stringstream ss;
      ss << std::ifstream(env / f).rdbuf();
      text += ss.str() + "\n";
    }
    return text;
  };
  const auto copies = [&] {
    int n = 0;
    for (const auto& e : fs::directory_iterator(env.parent_path())) n += e.path().filename().string().starts_with("jl_");
    return n;
  };
  auto r = paperboat({"addon", "add", "julia-package", one, "--name", "PbOne"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const std::string before = files();
  CHECK_THAT(before, ContainsSubstring("PbOne"));
  CHECK(copies() == 0);

  const pid_t add = ProcessRunner::run_detached(argv({"addon", "add", "julia-package", slow, "--name", "PbSlow"}), {}, home, d.root / "add.log");
  for (int i = 0; i < 3000 && !fs::exists(held); ++i) std::this_thread::sleep_for(100ms);
  REQUIRE(fs::exists(held));
  ::kill(add, SIGKILL);
  ::waitpid(add, nullptr, 0);
  CHECK(files() == before);
  for (int i = 0; i < 600 && !d.client()->call("ps").empty(); ++i) std::this_thread::sleep_for(100ms);  // its runtime goes with it
  CHECK(files() == before);
  r = paperboat({"addon", "add", "julia-package", two, "--name", "PbTwo"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(files(), ContainsSubstring("PbTwo"));
  CHECK_THAT(files(), !ContainsSubstring("PbSlow"));
  CHECK(copies() == 0);

  const std::string whole = files();
  const auto half = [&] {
    std::stringstream ss;
    ss << std::ifstream(env / "Project.toml").rdbuf();
    std::string text = ss.str();
    const auto deps = text.find("[deps]\n");
    REQUIRE(deps != std::string::npos);
    std::ofstream(env / "Project.toml") << text.insert(deps + 7, "PbSlow = \"" + slow_uuid + "\"\n");
  };
  half();
  r = paperboat({"package", "doctor"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("PbSlow is half in among Julia's packages"));
  r = paperboat({"package", "doctor", "--fix"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("PbSlow was half in among Julia's packages"));
  CHECK(files() == whole);
  CHECK(paperboat({"package", "doctor"}).ok());
  half();
  r = paperboat({"addon", "remove", "julia-package", "PbTwo"});  // any change takes it out too
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("PbSlow was half in"));
  CHECK_THAT(files(), ContainsSubstring("PbOne"));
  CHECK_THAT(files(), !ContainsSubstring("PbSlow"));
  CHECK_THAT(files(), !ContainsSubstring("PbTwo"));
}

// The RFC's check (§7; the owner, 2026-12-05): a package for every folder whose dependency can't be had beside what
// @paperboat has is refused by Pkg's resolver on a scratch copy, and @paperboat stays as it was. A folder's own Julia
// environment (its Project.toml, Julia's and not Paperboat's: user scope only, 2026-12-06) still wins in its folder.
TEST_CASE("julia: a conflict with @paperboat is refused and changes nothing; a folder's own Project.toml wins there (pb#257)", "[runtime]") {
  if (const auto why = unusable("julia", "podman"); !why.empty()) SKIP(why);
  Daemon d;
  d.start();
  const fs::path depot = d.state / "deps" / "julia-1-11" / "shared";
  const auto repo = [&](const fs::path& dir, const std::string& project, const std::string& code) {
    fs::create_directories(dir / "src");
    std::ofstream(dir / "Project.toml") << project;
    std::ofstream(dir / "src" / (dir.filename().string() + ".jl")) << code;
    for (std::vector<std::string> args : {std::vector<std::string>{"init", "-q"}, {"add", "."}, {"commit", "-q", "-m", "x"}}) {
      args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t"});
      REQUIRE(ProcessRunner::run_sync(args, {}, {}, 30s).ok());
    }
  };
  const std::string dep_uuid = "a1b2c3d4-0000-4000-8000-000000000257";
  repo(depot / "src" / "PbDep", "name = \"PbDep\"\nuuid = \"" + dep_uuid + "\"\nversion = \"1.0.0\"\n", "module PbDep\nv() = 1\nend\n");
  repo(depot / "src" / "PbNeedsTwo",
       "name = \"PbNeedsTwo\"\nuuid = \"a1b2c3d4-0000-4000-8000-000000000258\"\nversion = \"0.1.0\"\n[deps]\nPbDep = \"" + dep_uuid + "\"\n[compat]\nPbDep = \"2\"\n",
       "module PbNeedsTwo\nusing PbDep\nend\n");
  const auto paperboat = [&](std::vector<std::string> args) {
    args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
    args.insert(args.end(), {"--backend", "podman", "--socket", d.socket.string()});
    return ProcessRunner::run_sync(args, {}, d.cli_env(), 10min);
  };
  auto r = paperboat({"addon", "add", "julia-package", "file:///work/deps/src/PbDep", "--name", "PbDep"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const fs::path env = depot / "environments" / "paperboat";
  std::stringstream before;
  before << std::ifstream(env / "Manifest.toml").rdbuf();
  r = paperboat({"addon", "add", "julia-package", "file:///work/deps/src/PbNeedsTwo", "--name", "PbNeedsTwo"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was changed"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("PbDep"));
  std::stringstream after;
  after << std::ifstream(env / "Manifest.toml").rdbuf();
  CHECK(after.str() == before.str());  // @paperboat as it was

  // a package's add-ons go in together or not at all: PbFine resolves, PbNeedsTwo doesn't, so neither goes in. They
  // come by name from a registry of the test's own in the depot, as a package's add-ons do (from General)
  repo(depot / "src" / "PbFine", "name = \"PbFine\"\nuuid = \"a1b2c3d4-0000-4000-8000-000000000259\"\nversion = \"0.1.0\"\n", "module PbFine\nend\n");
  const auto tree = [](const fs::path& dir) {
    const auto t = ProcessRunner::run_sync({"git", "-C", dir.string(), "rev-parse", "HEAD^{tree}"}, {}, {}, 30s);
    REQUIRE(t.ok());
    return t.stdout_text.substr(0, 40);
  };
  const fs::path reg = depot / "registries" / "PbLocal";
  fs::create_directories(reg);
  std::ofstream(reg / "Registry.toml") << "name = \"PbLocal\"\nuuid = \"a1b2c3d4-0000-4000-8000-0000000002aa\"\n[packages]\n"
                                       << dep_uuid << " = { name = \"PbDep\", path = \"P/PbDep\" }\n"
                                       << "a1b2c3d4-0000-4000-8000-000000000258 = { name = \"PbNeedsTwo\", path = \"P/PbNeedsTwo\" }\n"
                                       << "a1b2c3d4-0000-4000-8000-000000000259 = { name = \"PbFine\", path = \"P/PbFine\" }\n";
  for (const auto& [name, uuid, version] : {std::tuple<std::string, std::string, std::string>{"PbDep", dep_uuid, "1.0.0"},
                                            {"PbNeedsTwo", "a1b2c3d4-0000-4000-8000-000000000258", "0.1.0"},
                                            {"PbFine", "a1b2c3d4-0000-4000-8000-000000000259", "0.1.0"}}) {
    const fs::path e = reg / "P" / name;
    fs::create_directories(e);
    std::ofstream(e / "Package.toml") << "name = \"" << name << "\"\nuuid = \"" << uuid << "\"\nrepo = \"file:///work/deps/src/" << name << "\"\n";
    std::ofstream(e / "Versions.toml") << "[\"" << version << "\"]\ngit-tree-sha1 = \"" << tree(depot / "src" / name) << "\"\n";
  }
  std::ofstream(reg / "P" / "PbNeedsTwo" / "Deps.toml") << "[\"0\"]\nPbDep = \"" << dep_uuid << "\"\n";
  std::ofstream(reg / "P" / "PbNeedsTwo" / "Compat.toml") << "[\"0\"]\nPbDep = \"2\"\n";
  const fs::path pkg = d.root / "pkg-two";
  fs::create_directories(pkg);
  std::ofstream(pkg / "paperboat-package.toml")
      << "paperboat-package = 1\n[package]\nname = \"pb-two\"\nversion = \"1.0.0\"\n"
         "[[addon]]\nkind = \"julia-package\"\nname = \"PbFine\"\nsource = { registry = \"PbLocal\", version = \"0.1.0\" }\n"
         "[[addon]]\nkind = \"julia-package\"\nname = \"PbNeedsTwo\"\nsource = { registry = \"PbLocal\", version = \"0.1.0\" }\n";
  r = paperboat({"package", "install", "--from", pkg.string()});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("PbFine, PbNeedsTwo can't be installed: it conflicts with your packages"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was changed"));
  std::stringstream after_two;
  after_two << std::ifstream(env / "Manifest.toml").rdbuf();
  CHECK(after_two.str() == before.str());  // PbFine isn't in @paperboat either

  // a folder whose own Project.toml has PbDep 1.1.0 (made with Pkg there, as a Julia user would): it wins there
  const fs::path project = d.root / "proj";
  repo(project / "PbDep", "name = \"PbDep\"\nuuid = \"" + dep_uuid + "\"\nversion = \"1.1.0\"\n", "module PbDep\nv() = 11\nend\n");
  auto control = d.client();
  {
    control->call("subscribe");
    std::string lease;
    int code = -999;
    control->on_event = [&](const json& e) {
      if (e["event"] == "runtime.exited" && e["lease"] == lease) {
        code = e["exit_code"].get<int>();
        return false;
      }
      return true;
    };
    lease = control->call("acquire", {{"runtime", "julia"}, {"mode", "exec"}, {"backend", "podman"}, {"project", project.string()}, {"command", {"julia", "--startup-file=no", "-e", "import Pkg; Pkg.activate(\"/work/project\"); Pkg.add(url=\"file:///work/project/PbDep\")"}}, {"policy", {{"network", true}, {"writable_project", true}}}})["id"].get<std::string>();
    control->listen();
    INFO(control->call("logs", {{"lease", lease}})["text"].get<std::string>());
    control->call("release", {{"lease", lease}});
    REQUIRE(code == 0);
  }
  const json l = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", "podman"}, {"project", project.string()}});
  RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(180));
  CHECK(text(rt.request("eval", {{"code", "using PbDep; PbDep.v()"}})) == "11");  // the project's
}

// pip installs a module into the lease's own volume, from a wheel made on the spot: no index, no network
constexpr const char* kPipInstall = R"py(
import os, subprocess, sys, tempfile, zipfile
def install(name, value):
    venv = os.path.join(os.environ['PAPERBOAT_DEPS'], 'venv')
    info = f'{name}-1.0.dist-info'
    files = {f'{name}.py': f'VALUE = {value}\n', f'{info}/METADATA': f'Metadata-Version: 2.1\nName: {name}\nVersion: 1.0\n',
             f'{info}/WHEEL': 'Wheel-Version: 1.0\nGenerator: test\nRoot-Is-Purelib: true\nTag: py3-none-any\n'}
    files[f'{info}/RECORD'] = ''.join(f'{p},,\n' for p in [*files, f'{info}/RECORD'])
    wheel = os.path.join(tempfile.mkdtemp(), f'{name}-1.0-py3-none-any.whl')
    with zipfile.ZipFile(wheel, 'w') as z:
        for path, content in files.items(): z.writestr(path, content)
    if not os.path.exists(os.path.join(venv, 'bin', 'python')):
        subprocess.run([sys.executable, '-m', 'venv', venv], check=True)
    subprocess.run([os.path.join(venv, 'bin', 'python'), '-m', 'pip', 'install', '-q', '--no-index', '--disable-pip-version-check', wheel], check=True)
)py";

TEST_CASE("python: a read-only session keeps the packages it adds to itself", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  if (backend == "native" && ReadOnlyProject::mechanism().empty()) SKIP("no native sandbox for read-only projects here");
  if (backend == "native" && !ProcessRunner::run_sync({"python3", "-c", "import venv, ensurepip"}, {}, {}, 30s).ok()) SKIP("the host's python3 has no venv");
  INFO("python on " << backend);
  Rig rig("python", backend, "session");
  rig.rt->request("eval", {{"code", std::string(kPipInstall) + "install('pb_mine', 1)"}});  // the folder installs
  rig.rt.reset();
  rig.control->call("release", {{"lease", rig.lease["id"]}});
  const auto acquire = [&](bool readonly) {
    return rig.control->call("acquire", {{"runtime", "python"}, {"mode", "session"}, {"backend", backend}, {"project", rig.project.string()}, {"readonly", readonly}});
  };
  const auto eval = [](RuntimeClient& rt, const std::string& code) { return text(rt.request("eval", {{"code", code}})); };
  {
    const json lease = acquire(true);
    RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
    CHECK(eval(rt, "import pb_mine\npb_mine.VALUE") == "1");  // what the folder installed is found
    CHECK_THROWS(rt.request("eval", {{"code", "open(pb_mine.__file__, 'a').write('# more')"}}));  // and only read
    rt.request("eval", {{"code", std::string(kPipInstall) + "install('pb_mine', 2)\ninstall('pb_theirs', 3)"}});
    // its own first
    CHECK(eval(rt, "import importlib\nsys.modules.pop('pb_mine')\nimportlib.invalidate_caches()\nimport pb_mine, pb_theirs\n(pb_mine.VALUE, pb_theirs.VALUE)") == "(2, 3)");
    rig.control->call("release", {{"lease", lease["id"]}});
  }
  // the folder's next session has what it installed, and nothing of the read-only one's
  const json lease = acquire(false);
  RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  CHECK(eval(rt, "import importlib.util, pb_mine\n(pb_mine.VALUE, importlib.util.find_spec('pb_theirs'))") == "(1, None)");
}

// pb#158 (the owner, 2026-12-06: user scope only): Python's packages go into one user venv, in Python's user volume,
// on every Python session's path. The adds are checked first: pip resolves them, with what the user has as
// constraints, all of a package's together, and a conflict changes nothing. Offline: the wheels are the test's own.
TEST_CASE("python: a package for the user imports in every folder's session; a conflict changes nothing (pb#158)", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO(backend);
  if (backend == "native" && !ProcessRunner::run_sync({"python3", "-c", "import venv, ensurepip"}, {}, {}, 30s).ok()) SKIP("the host's python3 has no venv");
  Daemon d;
  d.start();
  auto c = d.client();
  const Manifest& py = *shipped().resolve("python");
  REQUIRE(py.packages);
  REQUIRE(py.packages->user());
  // the wheels, where a user-scope lease sees them ($PAPERBOAT_DEPS/wheels): pip finds them there and nowhere else
  const fs::path wheels = d.state / "deps" / "python-3-12" / "user" / "wheels";
  fs::create_directories(wheels);
  const auto wheel = [&](const std::string& name, const std::string& version, const std::string& requires_ = "") {
    const std::string script = R"py(
import sys, zipfile
out, name, version, req = sys.argv[1:5]
di = f"{name}-{version}.dist-info"
files = {f"{name}/__init__.py": f"V = '{version}'\n",
         f"{di}/METADATA": f"Metadata-Version: 2.1\nName: {name}\nVersion: {version}\n" + (f"Requires-Dist: {req}\n" if req else ""),
         f"{di}/WHEEL": "Wheel-Version: 1.0\nGenerator: test\nRoot-Is-Purelib: true\nTag: py3-none-any\n"}
files[f"{di}/RECORD"] = "".join(f"{p},,\n" for p in [*files, f"{di}/RECORD"])
with zipfile.ZipFile(f"{out}/{name}-{version}-py3-none-any.whl", "w") as z:
    for p, t in files.items(): z.writestr(p, t)
)py";
    REQUIRE(ProcessRunner::run_sync({"python3", "-c", script, wheels.string(), name, version, requires_}, {}, {}, 30s).ok());
  };
  wheel("pbdep", "1.0.0");
  wheel("pbdep", "2.0.0");
  wheel("pbfine", "0.1.0");
  wheel("pbneedstwo", "0.1.0", "pbdep>=2");
  const auto offline = [](std::vector<std::string> argv) {  // pip reads the test's wheels only
    argv.insert(argv.begin(), {"sh", "-c", "PIP_NO_INDEX=1 PIP_FIND_LINKS=\"$PAPERBOAT_DEPS/wheels\" exec \"$@\"", "sh"});
    return argv;
  };
  const auto run = [&](const std::vector<std::string>& argv) {
    c->call("subscribe");
    std::string lease;
    int code = -999;
    c->on_event = [&](const json& e) {
      if (e["event"] == "runtime.exited" && e["lease"] == lease) {
        code = e["exit_code"].get<int>();
        return false;
      }
      return true;
    };
    lease = c->call("acquire", {{"runtime", "python"}, {"mode", "exec"}, {"scope", "user"}, {"backend", backend}, {"command", argv}, {"policy", {{"network", true}}}})["id"].get<std::string>();
    c->listen();
    const std::string out = c->call("logs", {{"lease", lease}})["text"].get<std::string>();
    c->call("release", {{"lease", lease}});
    return std::pair{code, out};
  };
  const auto listed = [&] { return run(package_command(*py.packages, "list", "", "", false, true).first).second; };

  auto [code, out] = run(offline(package_command(*py.packages, "add", "pbdep", "1.0.0", false, true).first));
  INFO(out << d.log());
  REQUIRE(code == 0);
  CHECK_THAT(out, ContainsSubstring("PKG pbdep 1.0.0"));

  // pbfine goes, pbneedstwo can't (it needs pbdep 2, the user has 1.0.0): the check refuses both, and nothing changes
  const auto check = check_command(*py.packages, {{"pbfine", "", false}, {"pbneedstwo", "", false}});
  REQUIRE(check);
  std::tie(code, out) = run(offline(check->first));
  INFO(out);
  CHECK(code == 3);
  CHECK_THAT(out, ContainsSubstring("CONFLICT"));
  CHECK_THAT(out, ContainsSubstring("pbdep"));
  const std::string after = listed();
  CHECK_THAT(after, ContainsSubstring("PKG pbdep 1.0.0"));  // not upgraded behind the user's back
  CHECK_THAT(after, !ContainsSubstring("pbfine"));
  // pbfine alone passes the check
  std::tie(code, out) = run(offline(check_command(*py.packages, {{"pbfine", "", false}})->first));
  CHECK(code == 0);

  // every folder's session imports what the user has
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const json l = c->call("acquire", {{"runtime", "python"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}});
    RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(120));
    CHECK(text(rt.request("eval", {{"code", "import pbdep; pbdep.V"}})) == "'1.0.0'");
    c->call("release", {{"lease", l["id"]}});
  }
}

// pb#258: what the apps tell their users when a package comes while they run. A new package works in a session that is
// already running, with no restart: Julia through `@paperboat` on its load path, Python once its import caches are
// cleared (Malachite does, on the news). An update doesn't reach a session that loaded the old version: the apps say it
// takes effect after a restart.
TEST_CASE("julia: a package added for the user while a session runs loads in it, no restart (pb#258)", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("julia", backend); !why.empty()) SKIP(why);
  INFO("julia on " << backend);
  Daemon d;
  d.start();
  auto control = d.client();
  const fs::path project = d.root / "open";
  fs::create_directories(project);
  const json l = control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}});
  RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(180));
  CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");  // running before the package exists
  const fs::path depot = d.state / "deps" / "julia-1-11" / "shared", tiny = depot / "src" / "TinyLive";
  fs::create_directories(tiny / "src");
  std::ofstream(tiny / "Project.toml") << "name = \"TinyLive\"\nuuid = \"7c2e9a41-3b5d-4f8e-9a1c-6d0b2e4f8a13\"\nversion = \"0.1.0\"\n";
  std::ofstream(tiny / "src" / "TinyLive.jl") << "module TinyLive\nhello() = 258\nend\n";
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", tiny.string(), "-c", "user.name=t", "-c", "user.email=t@t"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, 30s).ok());
  };
  git({"init", "-q"});
  git({"add", "."});
  git({"commit", "-q", "-m", "tiny"});
  const std::string url = "file://" + (backend == "podman" ? std::string("/work/deps/src/TinyLive") : tiny.string());
  const auto add = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "addon", "add", "julia-package", url, "--name", "TinyLive",
                                            "--backend", backend, "--socket", d.socket.string()},
                                           {}, d.cli_env(), 10min);
  INFO(add.stdout_text << add.stderr_text);
  REQUIRE(add.ok());
  CHECK(text(rt.request("eval", {{"code", "using TinyLive; TinyLive.hello()"}})) == "258");  // the same session
  control->call("release", {{"lease", l["id"]}});
}

TEST_CASE("python: a package added for the user while a session runs imports in it once its caches are cleared; an update waits for a restart (pb#258)", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO(backend);
  if (backend == "native" && !ProcessRunner::run_sync({"python3", "-c", "import venv, ensurepip"}, {}, {}, 30s).ok()) SKIP("the host's python3 has no venv");
  Daemon d;
  d.start();
  auto c = d.client();
  const Manifest& py = *shipped().resolve("python");
  REQUIRE(py.packages);
  const fs::path wheels = d.state / "deps" / "python-3-12" / "user" / "wheels";
  fs::create_directories(wheels);
  const auto wheel = [&](const std::string& name, const std::string& version) {
    const std::string script = R"py(
import sys, zipfile
out, name, version = sys.argv[1:4]
di = f"{name}-{version}.dist-info"
files = {f"{name}/__init__.py": f"V = '{version}'\n",
         f"{di}/METADATA": f"Metadata-Version: 2.1\nName: {name}\nVersion: {version}\n",
         f"{di}/WHEEL": "Wheel-Version: 1.0\nGenerator: test\nRoot-Is-Purelib: true\nTag: py3-none-any\n"}
files[f"{di}/RECORD"] = "".join(f"{p},,\n" for p in [*files, f"{di}/RECORD"])
with zipfile.ZipFile(f"{out}/{name}-{version}-py3-none-any.whl", "w") as z:
    for p, t in files.items(): z.writestr(p, t)
)py";
    REQUIRE(ProcessRunner::run_sync({"python3", "-c", script, wheels.string(), name, version}, {}, {}, 30s).ok());
  };
  wheel("pblive", "1.0.0");
  wheel("pblive", "2.0.0");
  const auto run = [&](std::vector<std::string> argv) {
    argv.insert(argv.begin(), {"sh", "-c", "PIP_NO_INDEX=1 PIP_FIND_LINKS=\"$PAPERBOAT_DEPS/wheels\" exec \"$@\"", "sh"});
    c->call("subscribe");
    std::string lease;
    int code = -999;
    c->on_event = [&](const json& e) {
      if (e["event"] == "runtime.exited" && e["lease"] == lease) {
        code = e["exit_code"].get<int>();
        return false;
      }
      return true;
    };
    lease = c->call("acquire", {{"runtime", "python"}, {"mode", "exec"}, {"scope", "user"}, {"backend", backend}, {"command", argv}, {"policy", {{"network", true}}}})["id"].get<std::string>();
    c->listen();
    const std::string out = c->call("logs", {{"lease", lease}})["text"].get<std::string>();
    c->call("release", {{"lease", lease}});
    return std::pair{code, out};
  };
  // the session runs before the user's venv has anything (or exists)
  const fs::path project = d.root / "open";
  fs::create_directories(project);
  const json l = c->call("acquire", {{"runtime", "python"}, {"mode", "session"}, {"backend", backend}, {"project", project.string()}});
  RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(120));
  CHECK(text(rt.request("eval", {{"code", "1 + 1"}})) == "2");
  auto [code, out] = run(package_command(*py.packages, "add", "pblive", "1.0.0", false, true).first);
  INFO(out << d.log());
  REQUIRE(code == 0);
  // what Malachite runs on the news, then the import: the same session has it
  CHECK(text(rt.request("eval", {{"code", "import importlib; importlib.invalidate_caches(); import pblive; pblive.V"}})) == "'1.0.0'");
  // an update: the session keeps the version it imported until it restarts, as the apps say
  std::tie(code, out) = run(package_command(*py.packages, "add", "pblive", "2.0.0", false, true).first);
  REQUIRE(code == 0);
  CHECK(text(rt.request("eval", {{"code", "import importlib; importlib.invalidate_caches(); import pblive; pblive.V"}})) == "'1.0.0'");
  c->call("release", {{"lease", l["id"]}});
}

// Review of #302: what the user venv really has, dependencies too, is what an add is recorded against. A package
// already there as another's dependency, added again, records there_before, so its remove leaves it (pip doesn't check
// what needs it, and the user venv is every folder's).
TEST_CASE("python: re-adding a package another one needs records it was there, and its remove leaves it (pb#158)", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  INFO(backend);
  if (backend == "native" && !ProcessRunner::run_sync({"python3", "-c", "import venv, ensurepip"}, {}, {}, 30s).ok()) SKIP("the host's python3 has no venv");
  Daemon d;
  d.start();
  auto c = d.client();
  const Manifest& py = *shipped().resolve("python");
  const fs::path user = d.state / "deps" / "python-3-12" / "user", wheels = user / "wheels";
  fs::create_directories(wheels);
  const std::string script = R"py(
import sys, zipfile
out, name, version, req = sys.argv[1:5]
di = f"{name}-{version}.dist-info"
files = {f"{name}/__init__.py": f"V = '{version}'\n",
         f"{di}/METADATA": f"Metadata-Version: 2.1\nName: {name}\nVersion: {version}\n" + (f"Requires-Dist: {req}\n" if req else ""),
         f"{di}/WHEEL": "Wheel-Version: 1.0\nGenerator: test\nRoot-Is-Purelib: true\nTag: py3-none-any\n"}
files[f"{di}/RECORD"] = "".join(f"{p},,\n" for p in [*files, f"{di}/RECORD"])
with zipfile.ZipFile(f"{out}/{name}-{version}-py3-none-any.whl", "w") as z:
    for p, t in files.items(): z.writestr(p, t)
)py";
  for (const auto& [n, v, r] : {std::tuple<std::string, std::string, std::string>{"pbdep", "2.0.0", ""}, {"pbuses", "0.1.0", "pbdep"}})
    REQUIRE(ProcessRunner::run_sync({"python3", "-c", script, wheels.string(), n, v, r}, {}, {}, 30s).ok());
  // pbuses, with pbdep as its dependency, put in the user venv by the runtime's own add, offline
  std::vector<std::string> argv = package_command(*py.packages, "add", "pbuses", "", false, true).first;
  argv.insert(argv.begin(), {"sh", "-c", "PIP_NO_INDEX=1 PIP_FIND_LINKS=\"$PAPERBOAT_DEPS/wheels\" exec \"$@\"", "sh"});
  c->call("subscribe");
  std::string lease;
  int code = -999;
  c->on_event = [&](const json& e) {
    if (e["event"] == "runtime.exited" && e["lease"] == lease) {
      code = e["exit_code"].get<int>();
      return false;
    }
    return true;
  };
  lease = c->call("acquire", {{"runtime", "python"}, {"mode", "exec"}, {"scope", "user"}, {"backend", backend}, {"command", argv}, {"policy", {{"network", true}}}})["id"].get<std::string>();
  c->listen();
  INFO(c->call("logs", {{"lease", lease}})["text"].get<std::string>());
  c->call("release", {{"lease", lease}});
  REQUIRE(code == 0);
  // from here the CLI's own commands, still offline: the venv's pip.conf says where the wheels are
  std::ofstream(user / "venv" / "pip.conf") << "[global]\nno-index = true\nfind-links = " << (backend == "podman" ? std::string("/work/deps/wheels") : wheels.string())
                                            << "\n";
  const auto home = d.cli_env();
  const auto pb = [&](std::vector<std::string> args) {
    args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
    args.insert(args.end(), {"--backend", backend, "--socket", d.socket.string()});
    return ProcessRunner::run_sync(args, {}, home, 10min);
  };
  const auto listed = [&] {
    const auto r = pb({"package", "list", "python", "--json"});
    REQUIRE(r.ok());
    const json j = json::parse(r.stdout_text);
    std::vector<std::string> n;
    for (const auto& p : j["packages"]) n.push_back(p["name"].get<std::string>() + " " + p["version"].get<std::string>());
    return n;
  };
  CHECK(listed() == std::vector<std::string>{"pbdep 2.0.0", "pbuses 0.1.0"});  // a dependency is there too

  auto r = pb({"addon", "add", "python-package", "pbdep"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  // addon list reads the CLI's own note, through no runtime: it takes no --backend
  r = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "addon", "list", "python-package", "--json"}, {}, home, 30s);
  REQUIRE(r.ok());
  const json rows = json::parse(r.stdout_text);
  REQUIRE(rows.size() == 1);
  CHECK(rows[0]["name"] == "pbdep");
  CHECK(rows[0]["version"] == "");
  CHECK(rows[0]["there_before"] == "2.0.0");
  r = pb({"addon", "remove", "python-package", "pbdep"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(listed() == std::vector<std::string>{"pbdep 2.0.0", "pbuses 0.1.0"});  // pbuses still has what it needs
}

// pb#111 review: each daemon's lease sockets are its own, even with another daemon's socket in the same folder.
TEST_CASE("two daemons with sockets in one folder keep their leases' sockets apart", "[runtime]") {
  const auto runtime = GENERATE(from_range(sessions()));
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (const auto why = unusable(runtime, backend); !why.empty()) SKIP(why);
  INFO(runtime << " on " << backend);
  Daemon a, b;
  b.socket = a.socket.parent_path() / "b.sock";
  a.start();
  auto control = a.client();
  const json lease = control->call("acquire", {{"runtime", runtime}, {"mode", "session"}, {"backend", backend}});
  RuntimeClient(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  b.start();  // reaps what isn't its own
  RuntimeClient again(lease["ipc"].get<std::string>(), std::chrono::seconds(5));
  CHECK(text(again.request("eval", {{"code", "1 + 1"}})) == "2");
}

// runtime.cancel (paperboat#1): what a run started in the lease's work folder (omc's compiler and simulator) gets SIGTERM,
// natively by the runtime's process group, in a container through one exec (a Mac's processes are in the VM). The
// runtime goes on with what it holds; a process working elsewhere stays; only a client holding the lease may.
TEST_CASE("runtime.cancel stops what a run started in its work folder, never the runtime", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("podman-exec"), std::string("native"));
  if (const auto why = unusable("python", backend); !why.empty()) SKIP(why);
  Rig rig("python", backend, "session");
  const std::string work = backend == "native" ? rig.lease["work"].get<std::string>() : "/work/out";
  rig.rt->request("eval", {{"code",
                            "import subprocess, os\n"
                            "os.makedirs('" +
                                work + "/build', exist_ok=True)\n"
                                       "run = subprocess.Popen(['sleep', '60'], cwd='" +
                                work + "/build')\n"
                                       "other = subprocess.Popen(['sleep', '60'], cwd='/')\n"
                                       "kept = 7"}});
  auto stranger = rig.d.client();
  CHECK_THROWS_WITH(stranger->call("runtime.cancel", {{"lease", rig.lease["id"]}}), ContainsSubstring("only a client holding lease"));
  const json r = rig.control->call("runtime.cancel", {{"lease", rig.lease["id"]}});
  CHECK(r["stopped"] == 1);
  const json after = rig.rt->request("eval", {{"code",
                                               "import time\n"
                                               "for _ in range(50):\n"
                                               "    if run.poll() is not None: break\n"
                                               "    time.sleep(0.1)\n"
                                               "(run.poll(), other.poll(), kept)"}});
  CHECK(text(after) == "(-15, None, 7)");  // the run's process ended on SIGTERM; the other and the session stay
  rig.rt->request("eval", {{"code", "other.kill(); other.wait()"}});
}

// paperboat#1120: the system says where a process works with links resolved, and the lease's work folder may be named
// through one: paperboatd's data folder, or a folder the client gives
TEST_CASE("runtime.cancel stops a run whose work folder is reached through a link", "[runtime]") {
  if (const auto why = unusable("python", "native"); !why.empty()) SKIP(why);
  const bool given = GENERATE(false, true);
  INFO((given ? "the client's work folder" : "the lease's own, under the data folder"));
  Daemon d;
  const fs::path link = d.root / "link";
  fs::create_directories(d.root / "there");
  fs::create_directory_symlink(d.root / "there", link);
  if (!given) d.state = link / "state";
  d.start();
  auto control = d.client();
  json asked = {{"runtime", "python"}, {"mode", "session"}, {"backend", "native"}};
  if (given) asked["work"] = (link / "work").string();
  const json lease = control->call("acquire", asked);
  RuntimeClient rt(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  rt.request("eval", {{"code", "import subprocess\nrun = subprocess.Popen(['sleep', '60'], cwd='" + lease["work"].get<std::string>() + "')"}});
  CHECK(control->call("runtime.cancel", {{"lease", lease["id"]}})["stopped"] == 1);
  CHECK(text(rt.request("eval", {{"code", "run.wait(timeout=10)"}})) == "-15");
}
