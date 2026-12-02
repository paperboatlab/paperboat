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

// A runtime the shipped catalog has, on a backend this host has (podman, or the runtime's native interpreter).
bool usable(const std::string& runtime, const std::string& backend) {
  const Manifest* m = shipped().resolve(runtime);
  if (!m) return false;
  if (backend == "podman") return podman_ok();
  return !which(m->native_requires).empty();
}

// A lease and a client for one (runtime, backend, mode).
struct Rig {
  Daemon d;
  std::unique_ptr<ControlClient> control;
  json lease;
  std::unique_ptr<RuntimeClient> rt;
  fs::path project = d.root / "project";

  Rig(const std::string& runtime, const std::string& backend, const std::string& mode, bool readonly = false) {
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
    d.start();
    control = d.client();
    lease = control->call("acquire", {{"runtime", runtime}, {"mode", mode}, {"backend", backend}, {"project", project.string()},
                                      {"readonly", readonly}});
    rt = std::make_unique<RuntimeClient>(lease["ipc"].get<std::string>(), std::chrono::seconds(180));
  }
  std::string file(const std::string& runtime) { return runtime == "julia" ? "blocks.jl" : "blocks.py"; }
};

std::string text(const json& r) { return r["data"].is_object() ? r["data"].value("text/plain", "") : ""; }

}  // namespace

TEST_CASE("an interrupt through a slow podman kill never stops the next cell (pb#114)", "[runtime]") {
  if (!usable("julia", "podman")) SKIP("julia on podman is not available here");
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
    auto first = eval(rt, "f = joinpath(ENV[\"PAPERBOAT_IPC\"], \"interrupting\"); "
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
  if (!usable("julia", "podman")) SKIP("julia on podman is not available here");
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
  if (!usable("julia", "podman")) SKIP("julia on podman is not available here");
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
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable(runtime, backend)) SKIP(runtime + " on " + backend + " is not available here");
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
    busy.get();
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
          for (const auto& e : events) if (e["event"] == "stopped") s.push_back(e);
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
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable(runtime, backend)) SKIP(runtime + " on " + backend + " is not available here");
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

// pb#158: Python figures aren't shown yet, and say so: a figure value (matplotlib, plotly), a figure drawn in the
// cell (pyplot's figure numbers), or one displayed. Faked here: the image has no matplotlib.
TEST_CASE("python: a figure says it isn't shown yet", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable("python", backend)) SKIP("python on " + backend + " is not available here");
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
            "1 + 1").empty());
  CHECK_THAT(err("Figure()"), ContainsSubstring(note));
  CHECK(err("Normalize()").empty());  // matplotlib, but not a figure
  CHECK_THAT(err("figs.append(1)"), ContainsSubstring(note));  // plt.plot or plt.show: a new figure
  CHECK(err("x = 2").empty());                                   // that figure is old news
  CHECK_THAT(err("display(Figure())"), ContainsSubstring(note));
}

// #74: what `paperboat package add python` installed ($PAPERBOAT_DEPS/venv) is importable from a
// session and from a station. A first session plants a module in the venv's site-packages for its own
// interpreter, as pip would; the runtimes started after it import it.
TEST_CASE("python: the package volume's venv is on sys.path", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable("python", backend)) SKIP("python on " + backend + " is not available here");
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

// pb#89: the first session of a project builds the runtime's precompiled image in its package volume, in
// the background; every session after it loads that and has nothing of the runtime's own to compile.
TEST_CASE("julia: the runtime loads precompiled from the package volume", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable("julia", backend)) SKIP("julia on " + backend + " is not available here");
  INFO("julia on " << backend);
  Rig rig("julia", backend, "session");
  const std::string root_module = "parentmodule(Main.PaperboatRuntime) === Main.PaperboatRuntime";  // a package, not an include
  CHECK(text(rig.rt->request("eval", {{"code", root_module}})) == "false");  // nothing cached yet: from source
  const std::string version = rig.rt->hello()["runtime"]["version"];
  const fs::path cache = fs::path(rig.lease["deps"].get<std::string>()) / "compiled" /
                         ("v" + version.substr(0, version.rfind('.'))) / "PaperboatRuntime";
  auto built = [&] {
    std::error_code ec;
    int done = 0;
    for (const auto& f : fs::directory_iterator(cache, ec))
      if (!f.path().filename().string().starts_with("jl_") && (f.path().extension() == ".ji" || f.path().extension() == ".so")) ++done;
    return done >= 2;
  };
  for (int i = 0; i < 1800 && !built(); ++i) std::this_thread::sleep_for(100ms);  // while this session lives
  REQUIRE(built());
  std::this_thread::sleep_for(1s);
  rig.rt.reset();
  rig.control->call("release", {{"lease", rig.lease["id"]}, {"stop", true}});

  const json l = rig.control->call("acquire", {{"runtime", "julia"}, {"mode", "session"}, {"backend", backend}, {"project", rig.project.string()}});
  RuntimeClient rt(l["ipc"].get<std::string>(), std::chrono::seconds(180));
  CHECK(text(rt.request("eval", {{"code", root_module}})) == "true");
  CHECK(text(rt.request("eval", {{"code", "v = [1.0, 2.0]; v .* 2"}})) == "2-element Vector{Float64}:\n 2.0\n 4.0");
  const json vars = rt.request("variables");
  CHECK(std::ranges::any_of(vars, [](const json& v) { return v["name"] == "v" && v["type"] == "Vector{Float64}" && v["size"] == 2; }));
  CHECK(rt.request("complete", {{"code", "printl"}, {"pos", 6}})["matches"] == json::array({"println"}));
}

// pb#89: variables names each type once and prints no more of a value than its summary shows.
TEST_CASE("julia: variables is the same, and bounded", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable("julia", backend)) SKIP("julia on " + backend + " is not available here");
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
  if (!usable(runtime, backend)) SKIP(runtime + " on " + backend + " is not available here");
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
    rt.open_fast(8);  // its shared memory is in the lease's ipc folder: writable
    CHECK(rt.call_fast(rt.bind(inst, "step"), std::vector<double>{1, 2}) == std::vector<double>{2, 4});
    CHECK_FALSE(fs::exists(rig.project / "__pycache__"));
  }
}

// pb#92: a Julia session has include and eval, as a module has: a relative include resolves against the
// including file, else the working folder.
TEST_CASE("julia: a session has include and eval", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable("julia", backend)) SKIP("julia on " + backend + " is not available here");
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
  if (!usable(runtime, backend)) SKIP(runtime + " on " + backend + " is not available here");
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

// pb#90: `paperboat package add julia <git url>` adds from the URL, as Pkg does.
TEST_CASE("julia: package add takes a git URL", "[runtime]") {
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable("julia", backend)) SKIP("julia on " + backend + " is not available here");
  INFO("julia on " << backend);
  Daemon d;
  d.start();
  const fs::path project = d.root / "project", tiny = project / "Tiny";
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
  const std::string url = "file://" + (backend == "podman" ? std::string("/work/project/Tiny") : tiny.string());
  const auto add = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "package", "add", "julia", url, "--project",
                                            project.string(), "--backend", backend, "--socket", d.socket.string(), "--json"},
                                           {}, {}, 10min);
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
                                            "--project", project.string(), "--socket", d.socket.string()}, {}, {}, 30s);
  CHECK(bad.exit_code == 2);
}

// pb#111 review: each daemon's lease sockets are its own, even with another daemon's socket in the same folder.
TEST_CASE("two daemons with sockets in one folder keep their leases' sockets apart", "[runtime]") {
  const auto runtime = GENERATE(from_range(sessions()));
  const auto backend = GENERATE(std::string("podman"), std::string("native"));
  if (!usable(runtime, backend)) SKIP(runtime + " on " + backend + " is not available here");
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
