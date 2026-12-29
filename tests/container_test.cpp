// Against real podman: a paperboatd per test case (its own socket and state), real images. Each case
// is skipped with a message when podman is not available.

#include "daemon.hpp"
#include "paperboat/catalog.hpp"
#include "paperboat/runtime.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <csignal>
#include <fstream>
#include <functional>
#include <future>
#include <regex>
#include <sstream>
#include <thread>

#include <sys/wait.h>
#include <unistd.h>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
using json = nlohmann::json;
using namespace std::chrono_literals;

using namespace test;

namespace {

// Run a command in exec mode and wait for it: {exit code, output}.
std::pair<int, std::string> exec(ControlClient& c, json args) {
  args["mode"] = "exec";
  c.call("subscribe");
  std::string lease;
  int code = -999;
  c.on_event = [&](const json& e) {
    if (e["event"] == "runtime.exited" && e["lease"] == lease) {
      code = e["exit_code"].get<int>();
      return false;
    }
    return true;
  };
  lease = c.call("acquire", args)["id"].get<std::string>();
  c.listen();
  const std::string text = c.call("logs", {{"lease", lease}})["text"].get<std::string>();
  c.call("release", {{"lease", lease}});
  return {code, text};
}

// What an instance may do, in sh: every runtime's image has it (and bash, timeout, id, grep, cut).
const char* kProbe = R"sh(
attempt() { if (eval "$2") 2>/dev/null; then echo "$1 allowed"; else echo "$1 denied"; fi; }
attempt network 'timeout 5 bash -c "exec 3<>/dev/tcp/1.1.1.1/53"'
attempt rootfs ': > /etc/pb-probe'
attempt project-write ': > /work/project/new.txt'
attempt ipc-write 'echo x > /run/pb/ok'
attempt work-write 'echo x > /work/out/ok'
attempt tmp-write 'echo x > /tmp/ok'
echo "project-read $(cat /work/project/data.txt)"
echo "uid $(id -u) caps $(grep CapEff /proc/self/status | cut -f2)"
)sh";

// The generic cases run on the first shipped runtime that runs commands (exec mode), whichever that is.
const Manifest& any_runtime() {
  static const Catalog c = [] {
    Catalog shipped;
    shipped.add_dir(PAPERBOAT_RUNTIMES_DIR);
    return shipped;
  }();
  const auto m = std::ranges::find_if(c.all(), [](const Manifest& x) { return x.has_mode("exec") && !x.image_ref.empty(); });
  REQUIRE(m != c.all().end());
  return *m;
}

}  // namespace

TEST_CASE("isolation defaults hold inside a real container", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  const fs::path project = d.root / "project";
  fs::create_directories(project);
  std::ofstream(project / "data.txt") << "42\n";
  auto c = d.client();
  const auto [code, out] = exec(*c, {{"runtime", any_runtime().name}, {"project", project.string()}, {"command", {"sh", "-c", kProbe}}});
  INFO(out << d.log());
  CHECK(code == 0);
  CHECK_THAT(out, ContainsSubstring("network denied"));
  CHECK_THAT(out, ContainsSubstring("rootfs denied"));
  CHECK_THAT(out, ContainsSubstring("project-write denied"));
  CHECK_THAT(out, ContainsSubstring("ipc-write allowed"));
  CHECK_THAT(out, ContainsSubstring("work-write allowed"));
  CHECK_THAT(out, ContainsSubstring("tmp-write allowed"));
  CHECK_THAT(out, ContainsSubstring("project-read 42"));
  CHECK_THAT(out, ContainsSubstring("uid " + std::to_string(::getuid())));  // files it writes are the user's
  CHECK_THAT(out, ContainsSubstring("caps 0000000000000000"));
  CHECK_FALSE(fs::exists(project / "new.txt"));
}

TEST_CASE("a project whose path has a ':' is mounted (pb#204)", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  const fs::path project = d.root / R"(lab: "A", run 2)";  // the ',' and '"' too: --mount reads its fields as CSV
  fs::create_directories(project / ".paperboat");
  std::ofstream(project / "data.txt") << "42\n";
  auto c = d.client();
  const auto [code, out] = exec(*c, {{"runtime", any_runtime().name},
                                     {"project", project.string()},
                                     {"policy", {{"writable_project", true}}},
                                     {"readonly_paths", {".paperboat"}},
                                     {"command", {"sh", "-c",
                                                  "cat /work/project/data.txt; echo > /work/project/new.txt; "
                                                  "echo > /work/project/.paperboat/x || echo kept"}}});
  INFO(out << d.log());
  CHECK(code == 0);
  CHECK_THAT(out, ContainsSubstring("42"));
  CHECK_THAT(out, ContainsSubstring("kept"));
  CHECK(fs::exists(project / "new.txt"));
  CHECK_FALSE(fs::exists(project / ".paperboat" / "x"));
}

TEST_CASE("julia and omc run from their pinned images", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  CHECK_THAT(exec(*c, {{"runtime", "julia@1.11"}, {"command", {"julia", "--startup-file=no", "-e", "println(VERSION)"}}}).second,
             ContainsSubstring("1.11.9"));
  CHECK_THAT(exec(*c, {{"runtime", "omc"}, {"command", {"omc", "--version"}}}).second, ContainsSubstring("1.27.1"));
}

TEST_CASE("omc serves a session through its bridge, network off", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"owner", "test"}});
  RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);  // the first start may pull the image
  CHECK(rt.hello()["runtime"]["name"] == "omc");
  CHECK(rt.request("eval", {{"code", "1+1"}})["data"]["text/plain"] == "2");
  CHECK(rt.request("eval", {{"code", "loadString(\"model M Real x(start=1); equation der(x) = -x; end M;\")"}})["data"]["text/plain"] == "true");
  CHECK(rt.request("eval", {{"code", "getClassNames()"}})["data"]["text/plain"] == "{M}");
  CHECK_THROWS_AS(rt.request("nope"), RuntimeError);
  c->call("release", {{"lease", lease["id"]}});
}

TEST_CASE("omc's text is UTF-8 both ways", "[podman]") {
  // serve.pl reads requests as characters and omc speaks UTF-8 bytes: an expression with é or 😀 reached omc
  // as Latin-1 or not at all ("Wide character in syswrite"), and every reply came back encoded twice.
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"owner", "test"}});
  RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);
  const auto eval = [&](const std::string& code) { return rt.request("eval", {{"code", code}})["data"]["text/plain"].get<std::string>(); };
  CHECK(eval(R"(loadString("model Uni \"Température °C – Ω 😀\"\n  Real x \"α 中文\";\nequation\n  der(x) = -x;\nend Uni;"))") == "true");
  CHECK(eval("getClassComment(Uni)") == "\"Température °C – Ω 😀\"");
  CHECK_THAT(eval("list(Uni)"), ContainsSubstring("Real x \\\"α 中文\\\";"));
  // a file whose name is not ASCII: written, loaded and read back through omc
  CHECK(eval("writeFile(\"/tmp/naïve 😀.mo\", \"model N \\\"ü\\\" end N;\")") == "true");
  CHECK(eval("loadFile(\"/tmp/naïve 😀.mo\")") == "true");
  CHECK(eval("getClassComment(N)") == "\"ü\"");
  CHECK_THAT(eval("checkModel(Uni)"), ContainsSubstring("Check of Uni completed successfully"));
  c->call("release", {{"lease", lease["id"]}});
}

TEST_CASE("omc says a write into a read-only project is refused and why", "[podman]") {
  // pb#90: omc's "Error writing to file <path>." into an example carried no hint, so each client added its own.
  NEED_PODMAN();
  Daemon d;
  d.start();
  const fs::path project = d.root / "project";
  fs::create_directories(project);
  auto c = d.client();
  const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"owner", "test"}, {"project", project.string()}, {"readonly", true}});
  RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);
  const auto eval = [&](const std::string& code) { return rt.request("eval", {{"code", code}})["data"]["text/plain"].get<std::string>(); };
  CHECK(eval("writeFile(getEnvironmentVar(\"PAPERBOAT_PROJECT\") + \"/x.txt\", \"a\")") == "false");
  const std::string error = eval("getErrorString()");
  CHECK_THAT(error, ContainsSubstring("x.txt. (the project "));
  CHECK_THAT(error, ContainsSubstring(" is read-only: it is an example; copy it to change it, or write under the working directory, "));
  CHECK(error.ends_with(")\n\""));  // still one string literal
  CHECK(eval("writeFile(\"/x.txt\", \"a\")") == "false");  // outside the project: omc's own words only
  CHECK(eval("getErrorString()") == "\"Error: Error writing to file /x.txt.\n\"");
  // a sibling whose path only starts with the project's (a copy) is not the project
  CHECK(eval("writeFile(getEnvironmentVar(\"PAPERBOAT_PROJECT\") + \"-copy/x.txt\", \"a\")") == "false");
  CHECK_THAT(eval("getErrorString()"), !ContainsSubstring("is read-only"));
  CHECK_FALSE(fs::exists(project / "x.txt"));
  c->call("release", {{"lease", lease["id"]}});
}

TEST_CASE("a crashing runtime fails its lease with its exit code", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const auto [code, out] = exec(*c, {{"runtime", any_runtime().name}, {"command", {"sh", "-c", "echo bye; exit 3"}}});
  CHECK(code == 3);
  CHECK_THAT(out, ContainsSubstring("bye"));
}

TEST_CASE("two instances of a runtime share the project's deps volume (pb#168)", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c1 = d.client(), c2 = d.client();
  // the first writes to the volume once the second has started: on SELinux, relabelled for the second alone
  // (:Z), it would be the second's only
  auto first = std::async(std::launch::async, [&] {
    return exec(*c1, {{"runtime", any_runtime().name}, {"command", {"sh", "-c", "sleep 4; touch /work/deps/first && echo wrote"}}});
  });
  std::this_thread::sleep_for(1s);
  CHECK(exec(*c2, {{"runtime", any_runtime().name}, {"command", {"true"}}}).first == 0);
  const auto [code, out] = first.get();
  INFO(out);
  CHECK(code == 0);
  CHECK_THAT(out, ContainsSubstring("wrote"));
}

// User scope (pb#257): written once by a user-scope lease, read (never written) by every folder's lease of the runtime.
TEST_CASE("a user-scope lease writes the user volume; every folder reads it, none writes it (pb#257)", "[podman]") {
  NEED_PODMAN();
  static const Catalog shipped = [] {
    Catalog x;
    x.add_dir(PAPERBOAT_RUNTIMES_DIR);
    return x;
  }();
  const auto m = std::ranges::find_if(shipped.all(), [](const Manifest& x) { return x.has_mode("exec") && !x.image_ref.empty() && !x.deps_shared; });
  if (m == shipped.all().end()) SKIP("no shipped runtime keeps a volume per project");
  Daemon d;
  d.start();
  auto c = d.client();
  const auto [wrote, wout] = exec(*c, {{"runtime", m->name}, {"scope", "user"}, {"command", {"sh", "-c", "echo 7 > /work/deps/mine && echo wrote"}}});
  INFO(wout << d.log());
  CHECK(wrote == 0);
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const auto [code, out] = exec(*c, {{"runtime", m->name}, {"project", project.string()}, {"command", {"sh", "-c", "echo \"read $(cat /work/user/mine)\"; (: > /work/user/new) 2>/dev/null && echo written || echo refused"}}});
    INFO(out);
    CHECK(code == 0);
    CHECK_THAT(out, ContainsSubstring("read 7"));
    CHECK_THAT(out, ContainsSubstring("refused"));
  }
}

// @paperboat (pb#257): a Julia package added for every folder, in a user-scope lease, loads with `using` in any folder's
// runtime, behind the folder's own environment. A local package written into the environment by hand: no registry, offline.
TEST_CASE("a Julia package in @paperboat loads with using in every folder (pb#257)", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const char* add = R"sh(
set -e
u=6b3a9f8e-2c1d-4e5f-9a7b-3c2d1e0f9a8b
mkdir -p /work/deps/dev/PbHello/src /work/deps/environments/paperboat
printf 'name = "PbHello"\nuuid = "%s"\nversion = "0.1.0"\n' $u > /work/deps/dev/PbHello/Project.toml
printf 'module PbHello\ngreet() = "hello from every folder"\nend\n' > /work/deps/dev/PbHello/src/PbHello.jl
printf '[deps]\nPbHello = "%s"\n' $u > /work/deps/environments/paperboat/Project.toml
printf 'manifest_format = "2.0"\n\n[[deps.PbHello]]\npath = "/work/deps/dev/PbHello"\nuuid = "%s"\nversion = "0.1.0"\n' $u > /work/deps/environments/paperboat/Manifest.toml
echo added
)sh";
  const auto [code, out] = exec(*c, {{"runtime", "julia@1.11"}, {"scope", "user"}, {"command", {"sh", "-c", add}}});
  INFO(out << d.log());
  REQUIRE(code == 0);
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const auto [uc, uout] = exec(*c, {{"runtime", "julia@1.11"}, {"project", project.string()}, {"command", {"julia", "--startup-file=no", "--project=/work/project", "-e", "using PbHello; println(PbHello.greet())"}}});
    INFO(uout);
    CHECK(uc == 0);
    CHECK_THAT(uout, ContainsSubstring("hello from every folder"));
  }
}

// pb#257: a Modelica library for every folder, written by a user-scope lease, loads in any folder's omc session
TEST_CASE("a Modelica library in the user volume loads in every folder's omc session (pb#257)", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const char* add = "mkdir -p \"$HOME/.openmodelica/libraries/PbTiny\" && printf 'package PbTiny\\n  model M Real x(start=1); equation der(x) = -x; end M;\\nend PbTiny;\\n' > \"$HOME/.openmodelica/libraries/PbTiny/package.mo\" && echo added";
  const auto [code, out] = exec(*c, {{"runtime", "omc"}, {"scope", "user"}, {"command", {"sh", "-c", add}}});
  INFO(out << d.log());
  REQUIRE(code == 0);
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"project", project.string()}, {"owner", "test"}});
    RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);
    CHECK(rt.request("eval", {{"code", "loadModel(PbTiny)"}})["data"]["text/plain"] == "true");
    CHECK(rt.request("eval", {{"code", "getClassNames(PbTiny)"}})["data"]["text/plain"] == "{M}");
    c->call("release", {{"lease", lease["id"]}});
  }
}

// pb#258: Articula's claim: a Modelica library added for the user while an omc session runs loads in that session
// (loadModel), with no restart; an update (the old version's folder gone, the new one there) loads again the same way
TEST_CASE("omc: a library added or updated for the user while a session runs loads in it with loadModel (pb#258)", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const fs::path project = d.root / "open";
  fs::create_directories(project);
  const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"project", project.string()}, {"owner", "test"}});
  RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);
  CHECK(rt.request("eval", {{"code", "getVersion()"}})["data"]["text/plain"].get<std::string>().find("OpenModelica") != std::string::npos);
  const auto lib = [&](const std::string& version, const std::string& model) {
    const std::string add = "rm -rf \"$HOME/.openmodelica/libraries/PbLive\"* && mkdir -p \"$HOME/.openmodelica/libraries/PbLive " + version +
                            "\" && printf 'package PbLive\\n  model " + model + " Real x; equation x = 1; end " + model +
                            ";\\nend PbLive;\\n' > \"$HOME/.openmodelica/libraries/PbLive " + version + "/package.mo\" && echo added";
    const auto [code, out] = exec(*c, {{"runtime", "omc"}, {"scope", "user"}, {"command", {"sh", "-c", add}}});
    INFO(out << d.log());
    REQUIRE(code == 0);
  };
  lib("1.0.0", "One");
  CHECK(rt.request("eval", {{"code", "loadModel(PbLive)"}})["data"]["text/plain"] == "true");  // the same session
  CHECK(rt.request("eval", {{"code", "getClassNames(PbLive)"}})["data"]["text/plain"] == "{One}");
  lib("2.0.0", "Two");  // an update: Articula calls loadModel again, and the session has the new version
  CHECK(rt.request("eval", {{"code", "loadModel(PbLive)"}})["data"]["text/plain"] == "true");
  CHECK(rt.request("eval", {{"code", "getClassNames(PbLive)"}})["data"]["text/plain"] == "{Two}");
  c->call("release", {{"lease", lease["id"]}});
}

// A folder's library from before user scope only (2026-12-06) stays in its package volume and still comes first on
// its sessions' library path; nothing is said about it any more (no SHADOW lines): package doctor lists it instead.
TEST_CASE("omc: a folder's library from before still loads first in that folder (user scope only)", "[podman]") {
  NEED_PODMAN();
  static const Catalog shipped = [] {
    Catalog x;
    x.add_dir(PAPERBOAT_RUNTIMES_DIR);
    return x;
  }();
  const Manifest* omc = shipped.resolve("omc");
  REQUIRE(omc);
  Daemon d;
  d.start();
  auto c = d.client();
  const auto lib = [](const std::string& version) {
    return "mkdir -p \"$HOME/.openmodelica/libraries/PbLib " + version + "\" && echo 'package PbLib end PbLib;' > \"$HOME/.openmodelica/libraries/PbLib " + version +
           "/package.mo\"";
  };
  REQUIRE(exec(*c, {{"runtime", "omc"}, {"scope", "user"}, {"command", {"sh", "-c", lib("2.0.0")}}}).first == 0);
  const fs::path project = d.root / "proj";
  fs::create_directories(project);
  REQUIRE(exec(*c, {{"runtime", "omc"}, {"project", project.string()}, {"command", {"sh", "-c", lib("1.0.0")}}}).first == 0);
  const auto [code, out] = exec(*c, {{"runtime", "omc"}, {"project", project.string()}, {"command", package_command(*omc->packages, "list", "", "", false).first}});
  INFO(out);
  CHECK(code == 0);
  CHECK_THAT(out, ContainsSubstring("PKG PbLib 1.0.0"));
  CHECK_THAT(out, !ContainsSubstring("SHADOW"));
  // the folder's comes first on omc's library path, then the user's
  const auto [code2, out2] = exec(*c, {{"runtime", "omc"}, {"project", project.string()}, {"command", {"sh", "-c", "echo \"$OPENMODELICALIBRARY\""}}});
  CHECK(code2 == 0);
  CHECK_THAT(out2, ContainsSubstring("/work/deps/.openmodelica/libraries:/work/shared-deps/.openmodelica/libraries:/work/user/.openmodelica/libraries"));
  // a read-only lease finds the folder's behind its own, can't change it, and keeps what it adds to itself
  const auto readonly = [&](const std::string& script) {
    return exec(*c, {{"runtime", "omc"}, {"project", project.string()}, {"readonly", true}, {"command", {"sh", "-c", script}}});
  };
  const auto [code3, out3] = readonly("echo more >> \"/work/shared-deps/.openmodelica/libraries/PbLib 1.0.0/package.mo\"");
  INFO(out3);
  CHECK(code3 != 0);
  CHECK_THAT(out3, ContainsSubstring("Read-only file system"));
  REQUIRE(readonly(lib("3.0.0")).first == 0);
  const auto [code4, out4] = exec(*c, {{"runtime", "omc"}, {"project", project.string()}, {"command", package_command(*omc->packages, "list", "", "", false).first}});
  CHECK(code4 == 0);
  CHECK_THAT(out4, ContainsSubstring("PKG PbLib 1.0.0"));
  CHECK_THAT(out4, !ContainsSubstring("3.0.0"));
  const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"project", project.string()}, {"readonly", true}, {"owner", "test"}});
  RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);
  CHECK(rt.request("eval", {{"code", "loadModel(PbLib, {\"1.0.0\"})"}})["data"]["text/plain"] == "true");
  CHECK_THAT(rt.request("eval", {{"code", "getSourceFile(PbLib)"}})["data"]["text/plain"].get<std::string>(), ContainsSubstring("/work/shared-deps/"));
  c->call("release", {{"lease", lease["id"]}});
}

// A made package (paperboat#259, P7.3): a user-scope lease reads the package's folder read-only ($PAPERBOAT_SOURCE)
// and the runtime's add_path installs it. Julia: a Project.toml and src/<Name>.jl that includes the files and exports
// their top-level functions, then Pkg.develop; omc: one model wrapped in a package.mo, several within one.
namespace {
const Catalog& shipped_runtimes() {
  static const Catalog shipped = [] {
    Catalog x;
    x.add_dir(PAPERBOAT_RUNTIMES_DIR);
    return x;
  }();
  return shipped;
}
}  // namespace

TEST_CASE("julia: a made package installs from its folder and `using` it works", "[podman]") {
  NEED_PODMAN();
  const Manifest* julia = shipped_runtimes().resolve("julia");
  REQUIRE(julia);
  Daemon d;
  d.start();
  auto c = d.client();
  const fs::path made = d.root / "made" / "julia-package";
  fs::create_directories(made);
  std::ofstream(made / "twice.jl") << "\"Twice x.\"\ntwice(x) = 2x\nfunction half(x)\n  x / 2\nend\n";
  std::ofstream(made / "norms.jl") << "using LinearAlgebra\nnormsq(v::Vector{T}) where {T} = dot(v, v)\nconst K = 3\n";
  const auto install = [&](const std::string& name, const std::string& version) {
    const auto [cmd, policy] = package_command(*julia->packages, "add", name, version, false, true, true);
    return exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"source", made.string()}, {"command", cmd}, {"policy", policy}});
  };
  const auto [code, out] = install("MyTools", "0.1.0");
  INFO(out << d.log());
  REQUIRE(code == 0);
  CHECK_THAT(out, ContainsSubstring("PKG MyTools 0.1.0"));
  CHECK_FALSE(fs::exists(made / "Project.toml"));  // the folder is read-only: the package is made in the depot
  const fs::path folder = d.root / "any-folder";  // every folder has it: a lease of one, as a session is
  fs::create_directories(folder);
  const auto [code2, out2] = exec(*c, {{"runtime", "julia"}, {"project", folder.string()}, {"command", {"julia", "--startup-file=no", "-e", "using MyTools; println(twice(3), \" \", half(3), \" \", normsq([1, 2]), \" \", isdefined(Main, :K))"}}});
  INFO(out2);
  CHECK(code2 == 0);
  CHECK_THAT(out2, ContainsSubstring("6 1.5 5 false"));  // its functions exported, nothing else
  // a read-only lease (an example's) has the shared depot at /work/shared-deps, not /work/deps: @paperboat's Manifest
  // records the package relative to itself, so it is found there too (paperboat#386)
  const auto [code_ro, out_ro] = exec(*c, {{"runtime", "julia"}, {"project", folder.string()}, {"readonly", true}, {"command", {"julia", "--startup-file=no", "-e", "using MyTools; println(twice(4))"}}});
  INFO(out_ro);
  CHECK(code_ro == 0);
  CHECK_THAT(out_ro, ContainsSubstring("8"));
  CHECK_THAT(exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"command", {"cat", "/work/deps/environments/paperboat/Manifest.toml"}}}).second,
             ContainsSubstring("path = \"../../paperboat-made/MyTools\""));
  // with it installed, a registry package still adds: first the check (on a scratch copy of @paperboat, as every add
  // and its --dry-run run it), then the add. The copy sits beside @paperboat, so the relative path resolves (paperboat#402)
  // a check killed before Julia's exit left its copy there (paperboat#410): the next check removes it
  REQUIRE(exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"command", {"sh", "-c", "mkdir /work/deps/environments/jl_K1lLed && cp /work/deps/environments/paperboat/*.toml /work/deps/environments/jl_K1lLed/"}}}).first == 0);
  const auto check = check_command(*julia->packages, {{"Crayons", "", false}});
  REQUIRE(check);
  const auto [code_ck, out_ck] = exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"command", check->first}, {"policy", check->second}});
  INFO(out_ck);
  CHECK(code_ck == 0);
  CHECK_THAT(out_ck, !ContainsSubstring("CONFLICT"));
  const auto [add_cmd, add_policy] = package_command(*julia->packages, "add", "Crayons", "", false, true);
  const auto [code_add, out_add] = exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"command", add_cmd}, {"policy", add_policy}});
  INFO(out_add);
  CHECK(code_add == 0);
  CHECK_THAT(out_add, ContainsSubstring("PKG Crayons"));
  CHECK_THAT(out_add, ContainsSubstring("PKG MyTools 0.1.0"));
  // and the check left nothing beside @paperboat
  CHECK_THAT(exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"command", {"ls", "/work/deps/environments"}}}).second, !ContainsSubstring("jl_"));
  // again, a new version: the same package (its uuid kept), the new files
  std::ofstream(made / "twice.jl") << "twice(x) = 2x + 0\nthrice(x) = 3x\n";
  const auto [code3, out3] = install("MyTools", "0.2.0");
  INFO(out3);
  REQUIRE(code3 == 0);
  CHECK_THAT(out3, ContainsSubstring("PKG MyTools 0.2.0"));
  CHECK_THAT(exec(*c, {{"runtime", "julia"}, {"project", folder.string()}, {"command", {"julia", "--startup-file=no", "-e", "using MyTools; println(thrice(2))"}}}).second,
             ContainsSubstring("6"));
  // a name Julia can't take is refused in its words, nothing installed
  const auto [code4, out4] = install("my-tools", "0.1.0");
  CHECK(code4 != 0);
  CHECK_THAT(out4, ContainsSubstring("isn't a Julia package name"));
}

TEST_CASE("omc: a made library installs from its folder and loadModel takes it", "[podman]") {
  NEED_PODMAN();
  const Manifest* omc = shipped_runtimes().resolve("omc");
  REQUIRE(omc);
  Daemon d;
  d.start();
  auto c = d.client();
  const auto install = [&](const fs::path& made, const std::string& name) {
    const auto [cmd, policy] = package_command(*omc->packages, "add", name, "0.1.0", false, true, true);
    return exec(*c, {{"runtime", "omc"}, {"scope", "user"}, {"source", made.string()}, {"command", cmd}, {"policy", policy}});
  };
  const auto classes = [&](const std::string& name) {
    const std::string mos = "printf 'loadModel(" + name + "); getErrorString(); getClassNames(" + name +
                            ");\\n' > /tmp/l.mos && omc /tmp/l.mos";
    return exec(*c, {{"runtime", "omc"}, {"command", {"sh", "-c", mos}}}).second;
  };
  const fs::path one = d.root / "one" / "modelica-library", two = d.root / "two" / "modelica-library";
  fs::create_directories(one);
  fs::create_directories(two);
  std::ofstream(one / "Tank.mo") << "within;\nmodel Tank\n  Real h(start = 1);\nequation\n  der(h) = -h;\nend Tank;\n";
  // classes of a package have their `within`, which is taken out: two of them in one file can't be read
  std::ofstream(two / "A.mo") << "within Tanks;\nmodel A Real x; equation x = 1; end A;\n";
  std::ofstream(two / "B.mo") << "within Tanks.Parts; // as it was\nmodel B Real y; equation y = 2; end B;\n";
  const auto [code, out] = install(one, "MyTank");
  INFO(out << d.log());
  REQUIRE(code == 0);
  CHECK_THAT(out, ContainsSubstring("PKG MyTank 0.1.0"));
  CHECK_THAT(classes("MyTank"), ContainsSubstring("{Tank}"));  // one model, wrapped in a package.mo
  const auto [code2, out2] = install(two, "MyPair");
  INFO(out2);
  REQUIRE(code2 == 0);
  CHECK_THAT(classes("MyPair"), ContainsSubstring("{A, B}"));  // several, each within the package, in their names' order
  const fs::path alone = d.root / "alone" / "modelica-library";  // one alone, wrapped, its `within` on the class's line
  fs::create_directories(alone);
  std::ofstream(alone / "A.mo") << "within Tanks; model A Real x; equation x = 1; end A;\n";
  const auto [code4, out4] = install(alone, "MyOne");
  INFO(out4);
  REQUIRE(code4 == 0);
  CHECK_THAT(classes("MyOne"), ContainsSubstring("{A}"));
  const auto [code3, out3] = install(two, "my-pair");
  CHECK(code3 != 0);
  CHECK_THAT(out3, ContainsSubstring("isn't a Modelica name"));
}

// P9 PR 3 (pb#261): a package's Julia package from a repository's subfolder or an archive is a folder with its own
// Project.toml and src/: add_path takes it whole (its uuid, its files), and `using` works in every folder's session
TEST_CASE("julia: a package's folder (Project.toml, src/) installs through add_path; using works in two folders", "[podman]") {
  NEED_PODMAN();
  const Manifest* julia = shipped_runtimes().resolve("julia");
  REQUIRE(julia);
  Daemon d;
  d.start();
  auto c = d.client();
  const fs::path pkg = d.root / "patio-0.1.0" / "julia" / "PatioROS";
  fs::create_directories(pkg / "src" / "parts");
  std::ofstream(pkg / "Project.toml") << "name = \"PatioROS\"\nuuid = \"5d0c4a1e-8a7b-4c3d-9e2f-1a0b9c8d7e6f\"\nversion = \"0.1.0\"\n";
  std::ofstream(pkg / "src" / "PatioROS.jl") << "module PatioROS\ninclude(\"parts/topic.jl\")\nexport topic\nend\n";
  std::ofstream(pkg / "src" / "parts" / "topic.jl") << "topic(x) = \"/patio/\" * string(x)\n";
  const auto install = [&](const std::string& name) {
    const auto [cmd, policy] = package_command(*julia->packages, "add", name, "0.1.0", false, true, true);
    return exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"source", pkg.string()}, {"command", cmd}, {"policy", policy}});
  };
  const auto [code, out] = install("PatioROS");
  INFO(out << d.log());
  REQUIRE(code == 0);
  CHECK_THAT(out, ContainsSubstring("PKG PatioROS 0.1.0"));
  CHECK_THAT(exec(*c, {{"runtime", "julia"}, {"scope", "user"}, {"command", {"cat", "/work/deps/environments/paperboat/Manifest.toml"}}}).second,
             ContainsSubstring("5d0c4a1e-8a7b-4c3d-9e2f-1a0b9c8d7e6f"));  // its own uuid, never a fresh one
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const auto [uc, uout] = exec(*c, {{"runtime", "julia"}, {"project", project.string()}, {"command", {"julia", "--startup-file=no", "-e", "using PatioROS; println(topic(:cmd))"}}});
    INFO(uout);
    CHECK(uc == 0);
    CHECK_THAT(uout, ContainsSubstring("/patio/cmd"));
  }
  // a folder whose Project.toml names another package is refused in its words, nothing installed
  const auto [code2, out2] = install("Other");
  CHECK(code2 != 0);
  CHECK_THAT(out2, ContainsSubstring("its Project.toml names PatioROS"));
}

// P9 PR 3: a Modelica library's folder (package.mo and its classes in files and folders) installs whole through add_path,
// as "<Name> <version>", and loadModel takes it in two folders' omc sessions
TEST_CASE("omc: a library's folder installs through add_path; loadModel takes it in two folders' sessions", "[podman]") {
  NEED_PODMAN();
  const Manifest* omc = shipped_runtimes().resolve("omc");
  REQUIRE(omc);
  Daemon d;
  d.start();
  auto c = d.client();
  const fs::path lib = d.root / "patio-0.1.0" / "modelica" / "PatioROS";
  fs::create_directories(lib / "Topics");
  std::ofstream(lib / "package.mo") << "package PatioROS\nend PatioROS;\n";
  std::ofstream(lib / "package.order") << "Node\nTopics\n";
  std::ofstream(lib / "Node.mo") << "within PatioROS;\nmodel Node\n  Real x(start = 1);\nequation\n  der(x) = -x;\nend Node;\n";
  std::ofstream(lib / "Topics" / "package.mo") << "within PatioROS;\npackage Topics\nend Topics;\n";
  std::ofstream(lib / "Topics" / "Cmd.mo") << "within PatioROS.Topics;\nmodel Cmd\n  Real v = 1;\nend Cmd;\n";
  const auto [cmd, policy] = package_command(*omc->packages, "add", "PatioROS", "0.1.0", false, true, true);
  const auto [code, out] = exec(*c, {{"runtime", "omc"}, {"scope", "user"}, {"source", lib.string()}, {"command", cmd}, {"policy", policy}});
  INFO(out << d.log());
  REQUIRE(code == 0);
  CHECK_THAT(out, ContainsSubstring("PKG PatioROS 0.1.0"));
  for (const char* folder : {"a", "b"}) {
    const fs::path project = d.root / folder;
    fs::create_directories(project);
    const json lease = c->call("acquire", {{"runtime", "omc"}, {"mode", "session"}, {"project", project.string()}, {"owner", "test"}});
    RuntimeClient rt(lease["ipc"].get<std::string>(), 5min);
    CHECK(rt.request("eval", {{"code", "loadModel(PatioROS)"}})["data"]["text/plain"] == "true");
    CHECK(rt.request("eval", {{"code", "getClassNames(PatioROS)"}})["data"]["text/plain"] == "{Node, Topics}");
    CHECK(rt.request("eval", {{"code", "getClassNames(PatioROS.Topics)"}})["data"]["text/plain"] == "{Cmd}");
    c->call("release", {{"lease", lease["id"]}});
  }
}

TEST_CASE("a client that goes away releases its runtime", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  std::string lease;
  {
    auto c = d.client();
    lease = c->call("acquire", {{"runtime", any_runtime().name}, {"mode", "exec"}, {"command", {"sleep", "300"}}})["id"].get<std::string>();
    REQUIRE(containers("paperboat.lease=" + lease).size() == 1);
  }  // the connection closes here
  CHECK(eventually([&] { return containers("paperboat.lease=" + lease).empty(); }));
}

TEST_CASE("no orphan after kill -9 of the daemon", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const std::string lease =
      c->call("acquire", {{"runtime", any_runtime().name}, {"mode", "exec"}, {"command", {"sleep", "300"}}})["id"].get<std::string>();
  REQUIRE(containers("paperboat.lease=" + lease).size() == 1);
  d.kill9();
  INFO(d.log());
  CHECK(eventually([&] { return containers("paperboat.lease=" + lease).empty(); }));  // the cleaner
}

TEST_CASE("a new daemon reaps instances of a daemon that is gone", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  // As if the cleaner never ran: an instance labelled with a daemon pid that is not running.
  const std::string tag = "paperboat.test=" + d.root.filename().string();
  const std::string stale = paths::boot_id() + ":999999999";
  const auto r = ProcessRunner::run_sync({"podman", "run", "-d", "--label", "paperboat.daemon=" + stale, "--label", tag,
                                          "--network=none", any_runtime().image(), "sleep", "300"},
                                         {}, {}, 60s);
  REQUIRE(r.ok());
  REQUIRE(containers(tag).size() == 1);
  d.start();
  INFO(d.log());
  CHECK(eventually([&] { return containers(tag).empty(); }));
  // the daemon listens first and reaps beside the serving (QA of 0.7.0, P5): its log says so when it is done
  CHECK(eventually([&] { return d.log().find("reaped") != std::string::npos; }));
}

TEST_CASE("a runtime added by file alone runs, with no daemon change", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  // A shipped runtime's image, a new name, a station mode with its own entry.
  std::ofstream(d.extra / "echo.runtime.toml") << "name = \"echo\"\nversion = \"0.1\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"station\"]\n"
                                                  "[image]\nref = \""
                                               << any_runtime().image_ref << "\"\ndigest = \"" << any_runtime().image_digest << "\"\n"
                                                                                                                                "[entry]\nstation = [\"sh\", \"-c\", \"printf %s {lease} > {ipc}/hello; exec sleep 300\"]\n";
  d.start();
  auto c = d.client();
  const json l = c->call("acquire", {{"runtime", "echo"}});
  const fs::path hello = fs::path(l["ipc"].get<std::string>()) / "hello";
  CHECK(eventually([&] { return fs::exists(hello) && fs::file_size(hello) > 0; }));
  std::ifstream in(hello);
  std::string name;
  std::getline(in, name);
  CHECK(name == l["instance"].get<std::string>());
  // a second holder shares the warm instance
  auto c2 = d.client();
  CHECK(c2->call("acquire", {{"runtime", "echo"}})["id"] == l["id"]);
  CHECK(containers("paperboat.lease=" + l["id"].get<std::string>()).size() == 1);
}

TEST_CASE("stats come from the backend", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  d.start();
  auto c = d.client();
  const std::string lease =
      c->call("acquire", {{"runtime", any_runtime().name}, {"mode", "exec"}, {"command", {"sleep", "300"}}})["id"].get<std::string>();
  const json s = c->call("stats", {{"lease", lease}})["stats"];
  INFO(s.dump());
  CHECK(s["memory_bytes"].get<long long>() > 0);
  CHECK(s["pids"].get<long long>() >= 1);
}

TEST_CASE("a runtime's image is pulled automatically the first time it is needed", "[podman]") {
  NEED_PODMAN();
  const std::string image = "docker.io/library/busybox@sha256:a7dbc319b1438115a207e11930dc4bb3e643dcb3ec0bdd694bb36cd8fad289ec";
  ProcessRunner::run_sync({"podman", "rmi", "-f", image}, {}, {}, 60s);  // not on this machine
  REQUIRE_FALSE(ProcessRunner::run_sync({"podman", "image", "exists", image}, {}, {}, 20s).ok());
  Daemon d;
  std::ofstream(d.extra / "tiny.runtime.toml") << R"toml(
name = "tiny"
version = "1.37"
protocol = "exec-only"
modes = ["exec"]
[image]
ref = "docker.io/library/busybox:1.37"
digest = "sha256:a7dbc319b1438115a207e11930dc4bb3e643dcb3ec0bdd694bb36cd8fad289ec"
)toml";
  d.start();
  auto c = d.client();
  bool pulled = false;
  c->on_event = [&](const json& e) { pulled |= e["event"] == "runtime.pulled"; return true; };
  const auto [code, out] = exec(*c, {{"runtime", "tiny"}, {"command", {"echo", "pulled and ran"}}});
  CHECK(code == 0);
  CHECK_THAT(out, ContainsSubstring("pulled and ran"));
  CHECK(ProcessRunner::run_sync({"podman", "image", "exists", image}, {}, {}, 20s).ok());
  ProcessRunner::run_sync({"podman", "rmi", "-f", image}, {}, {}, 60s);  // leave the machine as it was
}

TEST_CASE("paperboat daemon stop returns once paperboatd is gone (pb#142)", "[podman]") {
  Daemon d;
  d.start();
  const auto r = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "daemon", "stop"}, {},
                                         {{"PAPERBOAT_RUNTIME_DIR", d.socket.parent_path().string()}, {"PAPERBOAT_HOME", (d.root / "home").string()}}, 30s);
  CHECK(r.ok());
  CHECK(::waitpid(d.pid, nullptr, WNOHANG) == d.pid);  // exited, not about to
  d.pid = -1;
}

// A subscriber that stops reading (a paused `runtime events | less`, a Launcher stuck in a dialog) filled its socket,
// and paperboatd sent it events while holding its lock: every request of every client then waited for good (pb#174).
// Each weakened device is an event, so one acquire sends it far more than its socket holds. A native runtime: no podman.
TEST_CASE("a subscriber that stops reading holds up no one", "[podman]") {
  Daemon d;
  d.env = {{"PAPERBOAT_BACKENDS", "native"}};
  std::ofstream(d.extra / "shell.runtime.toml") << "name = \"shell\"\nversion = \"1.0\"\nprotocol = \"paperboat-runtime/0\"\n"
                                                   "modes = [\"exec\"]\n[native]\nrequires = \"sh\"\n";
  d.start();
  auto stalled = d.client();
  stalled->call("subscribe");  // and never reads again
  json devices = json::array();
  for (int i = 0; i < 128; ++i) devices.push_back("/dev/null-" + std::to_string(i) + std::string(8000, 'x'));
  std::atomic<bool> answered = false;
  std::thread busy([&] {
    auto c = d.client();
    c->timeout(30000);  // a daemon that never answers fails the test, never hangs it
    try {
      const json l = c->call("acquire", {{"runtime", "shell"}, {"mode", "exec"}, {"command", {"true"}}, {"policy", {{"devices", devices}}}});
      answered = l.contains("id");
    } catch (const std::exception&) {
    }
  });
  std::this_thread::sleep_for(1s);  // the acquire is sending its events
  auto other = d.client();
  other->timeout(3000);
  CHECK_NOTHROW(other->call("ps"));  // the lock is free while events go out
  busy.join();
  CHECK(answered);  // and the stalled subscriber was dropped, so the acquire got its answer
}

// paperboat module build (pb#300): an exec lease of the build runtime with a copy of the station's sources read-only and
// a work folder of its own, nothing else of the host's ([mounts] only); the module and its station.wasm.json land in
// build-wasm/. Here the build runtime is a stand-in: the python image with a build-module.sh in /opt/pb (the real one is
// wasm-build's image), which copies main.cpp as the "module" once it has checked what it was given.
namespace {
const char* kStandInBuild =
    "set -eu\n"
    "[ \"$(id -u)\" != 0 ] || { echo 'built as root' >&2; exit 4; }\n"
    "[ \"$(ls -A /work/project | tr '\\n' ' ')\" = 'domain main.cpp ' ] || { echo \"the project holds $(ls -A /work/project)\" >&2; exit 5; }\n"
    "[ -f /work/project/domain/model.hpp ]\n"
    "if touch /work/project/written 2>/dev/null; then echo 'the project is writable' >&2; exit 3; fi\n"
    "for d in /work/deps /work/user /run/pb/control.sock; do [ ! -e \"$d\" ] || { echo \"$d is mounted\" >&2; exit 6; }; done\n"
    "cp /work/project/main.cpp /work/out/station.wasm\n"
    // linking opencv (paperboat#452): its web part beside the module, as the image's build-module.sh puts it
    "if [ \"${STATION_TOOLKITS:-}\" = opencv ]; then\n"
    "  mkdir -p /work/out/web-parts/opencv && echo 'export function register() {}' > /work/out/web-parts/opencv/index.js\n"
    "  echo '.opencv {}' > /work/out/web-parts/opencv/index.css\n"
    // a build that leaves a link to a file of the host's in its place: never followed
    "  if grep -q LINK_OUT /work/project/main.cpp; then ln -sf /etc/passwd /work/out/web-parts/opencv/index.css; fi\n"
    "  printf '{\"abi\": 1, \"build_image\": \"stand-in\", \"sources\": \"s\", \"toolkits\": [{\"name\": \"opencv\", \"version\": \"0.2.2\", \"sources\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}]}\\n' > /work/out/station.wasm.json\n"
    "else\n"
    "  printf '{\"abi\": 1, \"build_image\": \"stand-in\", \"sources\": \"s\"}\\n' > /work/out/station.wasm.json\n"
    "fi\n";

// The stand-in image, built once from the python runtime's: build-module.sh in it, as wasm-build's own. Its ref and
// the digest it is pinned by.
std::pair<std::string, std::string> stand_in_image() {
  static const std::pair<std::string, std::string> ref = [] {
    const std::string tag = "localhost/pb-test-wasm-build:3";  // 2: the web parts (paperboat#452); 3: a link in them
    const fs::path ctx = fs::temp_directory_path() / ("pb-ct-image-" + std::to_string(::getpid()));
    fs::create_directories(ctx);
    const Manifest py = load_manifest(fs::path(PAPERBOAT_RUNTIMES_DIR) / "python" / "runtime.toml");
    std::ofstream(ctx / "build-module.sh") << kStandInBuild;
    std::ofstream(ctx / "Containerfile") << "FROM " << py.image() << "\nCOPY build-module.sh /opt/pb/build-module.sh\n";
    const auto r = ProcessRunner::run_sync({"podman", "build", "-q", "-t", tag, ctx.string()}, {}, {}, 600s);
    fs::remove_all(ctx);
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    const auto digest = ProcessRunner::run_sync({"podman", "image", "inspect", "--format", "{{.Digest}}", tag}, {}, {}, 60s);
    REQUIRE(digest.ok());
    return std::pair{tag, digest.stdout_text.substr(0, digest.stdout_text.find_last_not_of(" \n") + 1)};
  }();
  return ref;
}

fs::path fake_build_runtime(const fs::path& extra, const std::pair<std::string, std::string>& image) {
  const fs::path dir = extra / "wasm-build";
  fs::create_directories(dir / "lib");
  std::ofstream toml(dir / "runtime.toml");
  // above the shipped wasm-build's version (enabled since its image is pinned): the highest version is the one leased
  toml << "name = \"wasm-build\"\nversion = \"99.0.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
       << "[image]\nref = \"" << image.first << "\"\ndigest = \"" << image.second << "\"\n[mounts]\nonly = [\"project\", \"work\"]\n"
       << "[toolkits]\nopencv = { version = \"0.2.2\", sources = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\" }\n";
  // the installation's copy, never mounted: the image's own build runs
  std::ofstream(dir / "lib" / "build-module.sh") << "echo 'the installation copy ran' >&2; exit 7\n";
  return dir;
}

ProcessResult module_build(const Daemon& d, const std::vector<std::string>& args) {
  std::vector<std::string> argv = {std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "module", "build"};
  argv.insert(argv.end(), args.begin(), args.end());
  return ProcessRunner::run_sync(argv, {}, {{"PAPERBOAT_RUNTIME_DIR", d.socket.parent_path().string()}, {"PAPERBOAT_HOME", (d.root / "home").string()},
                                            // the catalog the daemon reads, which the CLI reads too for what a station links
                                            {"PAPERBOAT_RUNTIMES_PATH", d.extra.string()}},
                                 300s);
}

fs::path a_station(const Daemon& d) {
  const fs::path station = d.root / "station";
  fs::create_directories(station / "domain");
  fs::create_directories(station / "build-wasm" / "cmake");
  std::ofstream(station / "main.cpp") << "int main() { return 0; }\n";
  std::ofstream(station / "domain" / "model.hpp") << "#pragma once\n";
  std::ofstream(station / "notes.txt") << "not a source\n";
  std::ofstream(station / "build-wasm" / "cmake" / "old.txt") << "an earlier build\n";
  return station;
}
}  // namespace

TEST_CASE("module build: no podman or docker, no module: it says to install podman", "[podman]") {
  Daemon d;
  d.env = {{"PAPERBOAT_BACKENDS", "native"}};
  fake_build_runtime(d.extra, {"localhost/pb-test-wasm-build:1", "sha256:" + std::string(64, '0')});  // an image, but only the native backend, with no recipe for it
  d.start();
  const fs::path station = d.root / "station";
  fs::create_directories(station);
  std::ofstream(station / "main.cpp") << "int main() {}\n";
  const auto r = module_build(d, {station.string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("needs podman or docker"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("install podman"));
  CHECK_FALSE(fs::exists(station / "build-wasm"));
}

TEST_CASE("module build's lease: the project read-only and the work folder, no other host folder", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  fake_build_runtime(d.extra, stand_in_image());
  d.start();
  const fs::path project = d.root / "sources", work = d.root / "work";
  fs::create_directories(project);
  fs::create_directories(work);
  auto c = d.client();
  const json l = c->call("acquire", {{"runtime", "wasm-build"}, {"mode", "exec"}, {"project", project.string()}, {"readonly", true}, {"work", work.string()}, {"command", {"sleep", "30"}}, {"owner", "test"}});
  json listed;
  for (const auto& x : c->call("ps"))
    if (x["id"] == l["id"]) listed = x;
  c->call("release", {{"lease", l["id"]}});
  INFO(listed.dump());
  std::vector<std::string> mounts;
  const auto& iso = listed["isolation"];
  for (size_t i = 0; i + 1 < iso.size(); ++i)
    if (iso[i] == "-v") mounts.push_back(iso[i + 1].get<std::string>());
  REQUIRE(mounts.size() == 2);
  CHECK(mounts[0].starts_with(project.string() + ":/work/project:ro"));
  CHECK(mounts[1].starts_with(work.string() + ":/work/out:rw"));
}

TEST_CASE("module build: a copy of the sources read-only, as the user; the module and its record in build-wasm/", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  fake_build_runtime(d.extra, stand_in_image());
  d.start();
  const fs::path station = a_station(d);
  const auto r = module_build(d, {station.string(), "--json"});
  INFO(r.stderr_text << d.log());
  REQUIRE(r.exit_code == 0);
  const json out = json::parse(r.stdout_text);
  CHECK(out["module"] == (station / "build-wasm" / "station.wasm").string());
  CHECK(out["abi"] == 1);
  CHECK(out["build_image"] == "stand-in");
  // the digest of the image it was built in, in its record too: Simplicial builds a module from another image again (QA B2)
  CHECK(out["build_digest"] == stand_in_image().second);
  CHECK(json::parse(std::ifstream(station / "build-wasm" / "station.wasm.json"))["build_digest"] == stand_in_image().second);
  CHECK(std::regex_match(out["sha256"].get<std::string>(), std::regex("[0-9a-f]{64}")));
  std::ifstream m(station / "build-wasm" / "station.wasm");
  CHECK(std::string(std::istreambuf_iterator<char>(m), {}) == "int main() { return 0; }\n");
  CHECK(fs::is_regular_file(station / "build-wasm" / "cmake" / "old.txt"));  // the rest of build-wasm/ as it was
  CHECK_FALSE(fs::exists(station / "written"));
  const auto to = module_build(d, {station.string(), "--to", (d.root / "elsewhere").string()});
  CHECK(to.exit_code == 0);
  // the station named by "." from its folder, or with a slash at the end, is said by its name (QA of P8, B8: "building
  // 's module")
  for (const std::string& given : {std::string("."), station.string() + "/"}) {
    std::ofstream(station / "main.cpp", std::ios::app) << "// " << given.size() << "\n";  // or the module comes from the cache
    const auto here = ProcessRunner::run_sync({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "module", "build", given, "--to", (d.root / "here").string()}, station,
                                              {{"PAPERBOAT_RUNTIME_DIR", d.socket.parent_path().string()}, {"PAPERBOAT_HOME", (d.root / "home").string()}}, 300s);
    INFO(given << ": " << here.stderr_text);
    CHECK(here.exit_code == 0);
    CHECK_THAT(here.stderr_text, ContainsSubstring("building station's module in the build image"));
  }
  CHECK(fs::is_regular_file(d.root / "elsewhere" / "station.wasm"));
  CHECK(fs::is_regular_file(d.root / "elsewhere" / "station.wasm.json"));
  // the copy and the work folder are gone
  CHECK((!fs::exists(d.root / "home" / "tmp") || fs::is_empty(d.root / "home" / "tmp")));
}

TEST_CASE("module build: a link that stays in the station's folder is followed, and so is a folder reached through one", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  fake_build_runtime(d.extra, stand_in_image());
  d.start();
  const fs::path station = a_station(d);
  fs::create_directories(station / "src");
  fs::rename(station / "main.cpp", station / "src" / "main.cpp");
  fs::create_symlink("src/main.cpp", station / "main.cpp");  // a file
  fs::rename(station / "domain", station / "shared");
  fs::create_directory_symlink("shared", station / "domain");  // domain/ itself
  fs::create_symlink(station / "src" / "main.cpp", station / "shared" / "again.cpp");  // named from the root
  const auto built = [&](const fs::path& given) {
    const auto r = module_build(d, {given.string(), "--to", (d.root / "out").string()});
    INFO(given << ": " << r.stderr_text << d.log());
    REQUIRE(r.exit_code == 0);
    std::ifstream m(d.root / "out" / "station.wasm");  // the stand-in's module is the main.cpp it was given
    CHECK(std::string(std::istreambuf_iterator<char>(m), {}) == "int main() { return 0; }\n");
  };
  built(station);
  fs::create_directory_symlink(station, d.root / "through");
  built(d.root / "through");
}

// paperboat#452: the web part of each toolkit the module links, which the image bundles beside the toolkit's library,
// goes to the paperboat home as web-parts/<name>@<version>/, where the app that runs the module (Simplicial's page
// server) lists it, as an installed toolkit's; an earlier one of that version is replaced, the module's folder holds none.
TEST_CASE("module build: the linked toolkits' web parts in the paperboat home, by name and version", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  fake_build_runtime(d.extra, stand_in_image());
  d.start();
  const fs::path station = a_station(d);
  std::ofstream(station / "station.toml") << "[station]\nname = \"tracker\"\nlanguage = \"cpp\"\ntoolkits = [\"opencv\"]\n";
  const fs::path part = d.root / "home" / "web-parts" / "opencv@0.2.2";
  fs::create_directories(part);
  std::ofstream(part / "old.js") << "an earlier build's\n";
  const auto r = module_build(d, {station.string(), "--json"});
  INFO(r.stderr_text << d.log());
  REQUIRE(r.exit_code == 0);
  const json out = json::parse(r.stdout_text);
  CHECK(out["web_parts"] == json::array({{{"name", "opencv"}, {"version", "0.2.2"}, {"dir", part.string()}}}));
  std::ifstream js(part / "index.js");
  CHECK(std::string(std::istreambuf_iterator<char>(js), {}) == "export function register() {}\n");
  CHECK(fs::is_regular_file(part / "index.css"));
  CHECK_FALSE(fs::exists(part / "old.js"));
  CHECK_FALSE(fs::exists(station / "build-wasm" / "web-parts"));
  // a link the build left (to the host's /etc/passwd) is not followed: that file isn't copied
  std::ofstream(station / "main.cpp") << "// LINK_OUT\nint main() { return 0; }\n";
  const auto linked = module_build(d, {station.string(), "--json"});
  INFO(linked.stderr_text);
  REQUIRE(linked.exit_code == 0);
  CHECK(fs::is_regular_file(part / "index.js"));
  CHECK_FALSE(fs::exists(part / "index.css"));
  // a module that links none puts none there
  fs::remove(station / "station.toml");
  fs::remove_all(d.root / "home" / "web-parts");
  const auto none = module_build(d, {station.string(), "--json"});
  REQUIRE(none.exit_code == 0);
  CHECK(json::parse(none.stdout_text)["web_parts"] == json::array());
  CHECK_FALSE(fs::exists(d.root / "home" / "web-parts"));
}

TEST_CASE("module build: the same sources in the same image are built once: the module comes from the cache", "[podman]") {
  NEED_PODMAN();
  Daemon d;
  fake_build_runtime(d.extra, stand_in_image());
  d.start();
  const fs::path station = a_station(d);
  std::ofstream(station / "station.toml") << "[station]\nname = \"tracker\"\nlanguage = \"cpp\"\ntoolkits = [\"opencv\"]\n";
  const auto build = [&](const std::string& to) {  // what it said
    const auto r = module_build(d, {station.string(), "--to", (d.root / to).string()});
    INFO(r.stderr_text << d.log());
    REQUIRE(r.exit_code == 0);
    return r.stderr_text;
  };
  const auto ran = [](const std::string& said) { return said.find("building station's module") != std::string::npos; };
  const auto module_of = [&](const std::string& to) {
    std::ifstream m(d.root / to / "station.wasm");
    return std::string(std::istreambuf_iterator<char>(m), {});
  };
  CHECK(ran(build("first")));
  // a file that is no source changed, and the web part gone: nothing runs, and the module and its part are there again
  std::ofstream(station / "notes.txt") << "changed\n";
  fs::remove_all(d.root / "home" / "web-parts");
  const std::string again = build("again");
  CHECK_FALSE(ran(again));
  CHECK_THAT(again, ContainsSubstring("web part opencv 0.2.2 in "));
  CHECK(fs::is_regular_file(d.root / "home" / "web-parts" / "opencv@0.2.2" / "index.js"));
  CHECK(module_of("again") == module_of("first"));
  CHECK(json::parse(std::ifstream(d.root / "again" / "station.wasm.json"))["build_digest"] == stand_in_image().second);
  // a source changed: built again
  std::ofstream(station / "main.cpp", std::ios::app) << "// changed\n";
  CHECK(ran(build("changed")));
  CHECK(module_of("changed") != module_of("first"));
}

// W3's "done when" (pb#300): a station's module from the build image runtimes/wasm-build pins, through `paperboat module
// build`, with nothing on the host to compile with: the CLI's and the daemon's PATH hold podman and what it runs, no
// compiler, CMake or Ninja. The test station is simplicial's engine/tests/module-station at the commit the image's SDK
// is built from (tests/data/module-station); CI's wasm-build-pinned job checks amd64 and arm64 give the same bytes.
TEST_CASE("module build: the pinned build image, simplicial's test station, no compiler or CMake on the host", "[podman]") {
  NEED_PODMAN();
  const Manifest wasm = load_manifest(fs::path(PAPERBOAT_RUNTIMES_DIR) / "wasm-build" / "runtime.toml");
  REQUIRE(wasm.enabled);
  REQUIRE(wasm.pinned());
  Daemon d;
  // a PATH of podman and the helpers rootless podman finds there: never cc, c++, clang, cmake or ninja
  const fs::path tools = d.root / "tools";
  fs::create_directories(tools);
  for (const char* t : {"podman", "newuidmap", "newgidmap", "fuse-overlayfs", "slirp4netns", "pasta"})
    if (const std::string at = which(t); !at.empty()) fs::create_symlink(at, tools / t);
  for (const char* t : {"cc", "c++", "gcc", "g++", "clang", "clang++", "cmake", "ninja"}) CHECK_FALSE(fs::exists(tools / t));
  d.env = {{"PATH", tools.string()}};
  d.start();
  const fs::path station = d.root / "station";
  fs::copy(fs::path(PAPERBOAT_SOURCE_DIR) / "tests" / "data" / "module-station", station, fs::copy_options::recursive);
  const auto build = [&] {
    std::vector<std::string> argv = {std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "module", "build", station.string(), "--json"};
    return ProcessRunner::run_sync(argv, {},
                                   {{"PATH", tools.string()}, {"PAPERBOAT_RUNTIME_DIR", d.socket.parent_path().string()}, {"PAPERBOAT_HOME", (d.root / "home").string()}},
                                   1200s);  // the first pulls the image
  };
  const auto first = build();
  INFO(first.stderr_text << d.log());
  REQUIRE(first.exit_code == 0);
  INFO(first.stdout_text);
  const json out = json::parse(first.stdout_text);
  REQUIRE(out.contains("sha256"));
  const std::string tag = wasm.image_ref.substr(wasm.image_ref.rfind('/') + 1);  // paperboat-runtime-wasm-build:<version>-r<n>
  CHECK(out["build_image"] == tag);
  CHECK(std::regex_match(out["sha256"].get<std::string>(), std::regex("[0-9a-f]{64}")));
  std::ifstream about(station / "build-wasm" / "station.wasm.json");
  const json record = json::parse(about);
  CHECK(record.value("sha256", std::string()) == out["sha256"].get<std::string>());  // what pack checks (simplicial#303)
  CHECK(out["abi"] == record["abi"]);  // the ABI the image's SDK wrote beside the module
  CHECK(out["abi"].get<int>() >= 2);   // paperboat-station runs none older (src/station/module_page.cpp)
  // the same bytes again: nothing of this machine or this run in them
  const auto second = build();
  REQUIRE(second.exit_code == 0);
  CHECK(json::parse(second.stdout_text)["sha256"] == out["sha256"]);

  // a station that links a toolkit sees PAPERBOAT_HAS_<TOOLKIT>, as its native CMakeLists.txt gives it (example 08,
  // the air-hockey tracker: without it, its main.cpp takes the path for no OpenCV, pb#392's QA, B2)
  std::ofstream(station / "station.toml") << "[station]\nname = \"tracker\"\nlanguage = \"cpp\"\ntoolkits = [\"opencv\", \"control\"]\n";
  std::string main_cpp;
  {
    std::ifstream in(station / "main.cpp");
    main_cpp.assign(std::istreambuf_iterator<char>(in), {});
  }
  std::ofstream(station / "main.cpp") << "#if !defined(PAPERBOAT_HAS_OPENCV) || !defined(PAPERBOAT_HAS_CONTROL) || !defined(PAPERBOAT_HAS_OPTIMIZATION)\n"
                                         "#error the toolkits it links aren't defined\n#endif\n#if defined(PAPERBOAT_HAS_MESHOP)\n#error not linked\n#endif\n"
                                      << main_cpp;
  const auto with = build();
  INFO(with.stderr_text);
  REQUIRE(with.exit_code == 0);
  CHECK(json::parse(with.stdout_text)["toolkits"].size() == 3);  // control needs optimization
}
