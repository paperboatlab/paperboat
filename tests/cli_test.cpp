// The CLI against its registry: the real binary, a home of its own, no daemon needed.

#include "paperboat/process.hpp"
#include "update.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <nlohmann/json.hpp>
#include <toml++/toml.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <random>
#include <regex>
#include <set>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

const fs::path kHome = fs::temp_directory_path() / ("pb-cli-test-" + std::to_string(std::random_device{}()));

ProcessResult cli(std::vector<std::string> args, const fs::path& data = {}, std::vector<std::pair<std::string, std::string>> env = {}) {
  args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
  env.insert(env.end(), {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()}, {"XDG_DATA_HOME", (kHome / "xdg").string()},
                          {"PAPERBOAT_LAUNCHER_SOCKET", ""}});  // never a running Launcher's (a test's own, given first, wins)
  if (!data.empty()) env.emplace_back("PAPERBOAT_DATA_DIR", data.string());
  return ProcessRunner::run_sync(args, {}, env, std::chrono::seconds(30));
}

}  // namespace

TEST_CASE("help lists every command of the registry", "[cli]") {
  const auto r = cli({"help"});
  REQUIRE(r.ok());
  const toml::table reg = toml::parse_file(std::string(PAPERBOAT_SOURCE_DIR) + "/src/cli/commands.toml");
  int n = 0;
  for (const auto& node : *reg["command"].as_array()) {
    const auto& c = *node.as_table();
    if (c["tui"].value_or(false)) continue;
    CHECK_THAT(r.stdout_text, ContainsSubstring(c["name"].value_or(std::string())));
    ++n;
  }
  CHECK(n > 20);
  const auto j = json::parse(cli({"help", "--json"}).stdout_text);
  CHECK(j.size() == reg["command"].as_array()->size());  // the TUI's own commands too
}

TEST_CASE("aliases are the same command", "[cli]") {
  CHECK(cli({"apps", "--json"}).stdout_text == cli({"app", "list", "--json"}).stdout_text);
  CHECK(cli({"toolkits", "--json"}).stdout_text == cli({"toolkit", "list", "--json"}).stdout_text);
}

TEST_CASE("the platform names no app: an installed app brings its commands", "[cli]") {
  CHECK(cli({"run", "pendulum"}).exit_code == 2);  // nobody offers `run` yet
  const fs::path app = kHome / "apps" / "demo";
  fs::create_directories(app / "bin");
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n[[command]]\nid = \"demo.run\"\nname = \"run\"\n"
                                          "args = \"<station>\"\ndesc = \"Run a station\"\ngroup = \"Stations\"\n";
  std::ofstream(app / "bin" / "demo") << "#!/bin/sh\necho \"demo got: $*\"\n";
  fs::permissions(app / "bin" / "demo", fs::perms::owner_all);
  const auto r = cli({"run", "pendulum", "--port", "7400"});
  CHECK(r.ok());
  CHECK(r.stdout_text == "demo got: run pendulum --port 7400\n");
  CHECK_THAT(cli({"help"}).stdout_text, ContainsSubstring("run <station>"));
  CHECK(json::parse(cli({"help", "run", "--json"}).stdout_text)["app"] == "demo");
  fs::remove_all(app);
}

TEST_CASE("unknown commands and apps fail cleanly", "[cli]") {
  const auto r = cli({"frobnicate"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat help lists them"));
  CHECK_THAT(cli({"app", "install", "frobnicator"}).stderr_text, ContainsSubstring("no app named frobnicator"));
  CHECK_THAT(cli({"app", "open", "malachite"}).stderr_text, ContainsSubstring("paperboat app install malachite"));
  // every first word an app's commands.toml adds is in its apps.toml `commands`: Articula's Export station runs
  // `paperboat pack`, and without Simplicial that must say to install it
  for (const char* w : {"station", "run", "build", "deps", "check", "pack", "new", "open"})
    CHECK_THAT(cli({w, "x"}).stderr_text, ContainsSubstring("paperboat app install simplicial"));
}

TEST_CASE("settings: a patch merged under a lock (null drops a key); twenty writers at once all land, rev counts them", "[cli]") {
  const fs::path file = kHome / "settings.json";
  fs::create_directories(kHome);
  std::ofstream(file) << R"({"version": 1, "theme": "dark", "launcher": {"tray": true}})";
  const json one = json::parse(cli({"settings", "set", R"({"scale": 1.25, "editor.themes": {"mine": {"base": "fleet"}}, "theme": null, "rev": 99})"}).stdout_text);
  CHECK_FALSE(one.contains("theme"));     // null drops a key
  CHECK(one["launcher"]["tray"] == true); // what it doesn't name stays
  CHECK(one["scale"] == 1.25);
  CHECK(one["editor.themes"]["mine"]["base"] == "fleet");  // a table too
  CHECK(one["rev"] == 1);                 // the file's own count, never the patch's
  CHECK(cli({"settings", "set", "[1]"}).exit_code == 2);
  std::vector<std::thread> writers;
  for (int i = 0; i < 20; ++i)
    writers.emplace_back([i] { cli({"settings", "set", json{{"k" + std::to_string(i), i}}.dump()}); });
  for (auto& w : writers) w.join();
  const json all = json::parse(cli({"settings"}).stdout_text);
  for (int i = 0; i < 20; ++i) CHECK(all["k" + std::to_string(i)] == i);
  CHECK(all["rev"] == 21);
  fs::remove(file);
}

// `script` in sh with the CLI's environment ($1 the CLI, then `args`): for stdin and limits cli() can't give
ProcessResult cli_sh(const std::string& script, std::vector<std::string> args = {}) {
  args.insert(args.begin(), {"sh", "-c", script, "sh", std::string(PAPERBOAT_BIN_DIR) + "/paperboat"});
  return ProcessRunner::run_sync(args, {}, {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()},
                                            {"XDG_DATA_HOME", (kHome / "xdg").string()}, {"PAPERBOAT_LAUNCHER_SOCKET", ""}}, std::chrono::seconds(30));
}

TEST_CASE("settings: nothing written over a file it can't read, nor a cut file on a failed write; a patch on stdin", "[cli]") {
  const fs::path file = kHome / "settings.json";
  fs::create_directories(kHome);
  // a file that isn't JSON: refused, kept aside as settings.json.bad-<time>, never overwritten; the next change starts afresh
  std::ofstream(file) << R"({"theme": "dark", "editor.keymap": "vim",)";
  const auto r = cli({"settings", "set", R"({"scale": 1.25})"});
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text + r.stdout_text, ContainsSubstring("isn't JSON: kept as"));
  CHECK_FALSE(fs::exists(file));
  int kept = 0;
  for (const auto& e : fs::directory_iterator(kHome))
    if (e.path().filename().string().starts_with("settings.json.bad-")) {
      ++kept;
      std::ifstream in(e.path());
      CHECK(std::string((std::istreambuf_iterator<char>(in)), {}) == R"({"theme": "dark", "editor.keymap": "vim",)");
      fs::remove(e.path());
    }
  CHECK(kept == 1);
  CHECK(json::parse(cli({"settings", "set", R"({"scale": 1.25})"}).stdout_text)["scale"] == 1.25);
  // a write cut short (a full disk: here a file size limit) leaves the file as it was, and says so
  const std::string before = [&] { std::ifstream in(file); return std::string((std::istreambuf_iterator<char>(in)), {}); }();
  const std::string big = json{{"editor.themes", {{"mine", {{"base", std::string(4000, 'x')}}}}}}.dump();
  const auto cut = cli_sh(R"(trap '' XFSZ; ulimit -f 1; exec "$1" settings set "$2")", {big});
  CHECK(cut.exit_code != 0);
  CHECK_THAT(cut.stderr_text + cut.stdout_text, ContainsSubstring("the file stays as it was"));
  { std::ifstream in(file); CHECK(std::string((std::istreambuf_iterator<char>(in)), {}) == before); }
  // stdin, past any argument's limit (128 KiB)
  const std::string huge = json{{"editor.themes", {{"mine", {{"base", std::string(200000, 'y')}}}}}}.dump();
  std::ofstream(kHome / "patch.json") << huge;
  const auto in = cli_sh(R"("$1" settings set < "$2")", {(kHome / "patch.json").string()});
  CHECK(in.exit_code == 0);
  CHECK(json::parse(cli({"settings"}).stdout_text)["editor.themes"]["mine"]["base"].get<std::string>().size() == 200000);
  // a killed writer's temp file goes with the next write; a patch nested 100 000 deep is refused, never a crash
  std::ofstream(kHome / "settings.json.4242.tmp") << "{\"cut";
  CHECK(cli({"settings", "set", R"({"scale": 1})"}).exit_code == 0);
  CHECK_FALSE(fs::exists(kHome / "settings.json.4242.tmp"));
  std::ofstream(kHome / "patch.json") << "{\"a\":" << std::string(100000, '[') << std::string(100000, ']') << "}";
  const auto deep = cli_sh(R"("$1" settings set < "$2")", {(kHome / "patch.json").string()});
  CHECK(deep.exit_code == 2);
  CHECK_THAT(deep.stderr_text + deep.stdout_text, ContainsSubstring("nested more than 64 deep"));
  // a hand-edited file nested 100 000 deep: read as none (never a crash), kept aside by the next write
  std::ofstream(file) << "{\"a\":" << std::string(100000, '[') << std::string(100000, ']') << "}";
  const auto deep_read = cli({"settings"});
  CHECK(deep_read.exit_code == 0);
  CHECK(json::parse(deep_read.stdout_text) == json::object());
  CHECK(cli({"settings", "set", R"({"scale": 1})"}).exit_code != 0);   // "isn't JSON: kept as …"
  CHECK_FALSE(fs::exists(file));
  for (const auto& e : fs::directory_iterator(kHome))
    if (e.path().filename().string().starts_with("settings.json.bad-")) fs::remove(e.path());
  fs::remove(file);
  fs::remove(kHome / "patch.json");
}

TEST_CASE("settings set with $fill: only what the file hasn't, a table merged by name, in one locked write", "[cli]") {
  const fs::path file = kHome / "settings.json";
  fs::create_directories(kHome);
  std::ofstream(file) << R"({"version": 1, "editor.keymap": "vim", "editor.themes": {"mine": {"base": "fleet"}}})";
  const json s = json::parse(cli({"settings", "set", R"({"$fill": true, "editor.keymap": "helix", "editor.lineHeight": 24,
    "editor.themes": {"mine": {"base": "paperboat"}, "paper2": {"base": "paperboat"}}, "moved.malachite.toml": true})"}).stdout_text);
  CHECK(s["editor.keymap"] == "vim");                              // there already: stays
  CHECK(s["editor.lineHeight"] == 24);                             // missing: filled
  CHECK(s["editor.themes"]["mine"]["base"] == "fleet");            // a name there stays
  CHECK(s["editor.themes"]["paper2"]["base"] == "paperboat");      // a new name joins
  CHECK(s["moved.malachite.toml"] == true);                        // marked in the same write
  CHECK_FALSE(s.contains("$fill"));
  // two apps moving at once: both land (the lock), each table name kept
  std::vector<std::thread> both;
  for (const std::string name : {"a", "b"})
    both.emplace_back([name] { cli({"settings", "set", json{{"$fill", true}, {"editor.themes", {{name, {{"base", "fleet"}}}}}, {"moved." + name, true}}.dump()}); });
  for (auto& t : both) t.join();
  const json after = json::parse(cli({"settings"}).stdout_text);
  CHECK(after["editor.themes"].contains("a"));
  CHECK(after["editor.themes"].contains("b"));
  CHECK(after["moved.a"] == true);
  CHECK(after["moved.b"] == true);
  fs::remove(file);
}

TEST_CASE("apps.toml opens: a bad extension or one in two apps fails, saying which", "[cli]") {
  const fs::path data = kHome / "opens-data";
  fs::create_directories(data);
  const auto with = [&](const std::string& opens) {
    std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"a\"\nlabel = \"A\"\nopens = [\"md\"]\n[[apps]]\nname = \"b\"\nlabel = \"B\"\nopens = " << opens << "\n";
    return cli({"app", "list", "--json"}, data);
  };
  CHECK(json::parse(with(R"(["psf", "pst"])").stdout_text)[1]["opens"] == json::array({"psf", "pst"}));
  const auto error = [&](const std::string& opens) { return json::parse(with(opens).stdout_text)["error"].get<std::string>(); };
  CHECK_THAT(error(R"(["md"])"), ContainsSubstring(".md is in both a's and b's opens"));
  CHECK_THAT(error(R"([".psf"])"), ContainsSubstring("b's opens has \".psf\""));
  CHECK_THAT(error(R"(["PSF"])"), ContainsSubstring("lower case"));
  CHECK_THAT(error("[3]"), ContainsSubstring("a value that isn't a string"));
  CHECK_THAT(error(R"("md")"), ContainsSubstring("b's opens is a list"));  // a string alone is no list
  CHECK(with("[3]").exit_code != 0);
  fs::remove_all(data);
}

TEST_CASE("the registries: the apps, the five toolkits", "[cli]") {
  const auto apps = json::parse(cli({"apps", "--json"}).stdout_text);
  REQUIRE(apps.size() >= 3);
  CHECK(apps[0]["name"] == "malachite");
  CHECK(apps[1]["name"] == "julix");
  CHECK(apps[2]["name"] == "articula");
  for (const auto& a : apps) {
    CHECK(a["installed"].is_null());
    CHECK(a["label"].is_string());
    CHECK(a["opens"].is_array());
  }
  CHECK(apps[0]["opens"] == json::array({"md"}));  // who opens a file comes from the manifest (paperboat-ui#116)
  std::set<std::string> seen;  // the shipped registry: bare lower-case extensions, each in one app only
  for (const auto& a : apps)
    for (const auto& x : a["opens"]) {
      CHECK(std::regex_match(x.get<std::string>(), std::regex("[a-z0-9]+")));
      CHECK(seen.insert(x.get<std::string>()).second);
    }
  const auto t = json::parse(cli({"toolkits", "--json"}).stdout_text);
  REQUIRE(t.size() == 5);
  for (const auto& k : t)  // the base toolkit is built into Simplicial; the optional ones are their own repositories
    CHECK_THAT(k["repo"].get<std::string>(), ContainsSubstring(k["kind"] == "base" ? "/simplicial.git" : "/simplicial-toolkit-"));
}

// GitHub is a folder here: curl reads file:// URLs and drops their query.
TEST_CASE("toolkit info reads the repository, caches it, and says when it can't", "[cli]") {
  const fs::path gh = kHome / "github", r = gh / "repos" / "paperboatlab" / "simplicial-toolkit-control";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  const std::string src = "engine/toolkit/control/src/";
  put(r / "git" / "trees" / "HEAD", json{{"tree", {{{"path", src + "control/pid/pid.cpp"}, {"type", "blob"}}, {{"path", src + "control/pid"}, {"type", "tree"}},
                                                   {{"path", src + "control/common.hpp"}, {"type", "blob"}}, {{"path", src + "register.cpp"}, {"type", "blob"}},
                                                   {{"path", src + "control/blocks.toml"}, {"type", "blob"}}, {{"path", src + "control/lqr/lqr.cpp"}, {"type", "blob"}}}}}.dump());
  put(r / "contents" / src / "control" / "blocks.toml", "[[blocks]]\nuse = \"control/pid\"\ntype = \"pi\"\n");
  put(r / "contents" / "engine/toolkit/control/toolkit.toml", "name = \"control\"\nversion = \"0.3.0\"\n");
  put(r / "license", R"({"license": {"spdx_id": "GPL-3.0"}})");
  put(r / "readme", "<h1>control</h1>");
  put(r / "releases", R"([{"tag_name": "v0.2.0", "html_url": "u"}, {"tag_name": "v0.3.0-beta.1", "prerelease": true}])");
  const std::pair<std::string, std::string> api{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, gone{"PAPERBOAT_GITHUB_API", "file:///nowhere"};

  const auto t = json::parse(cli({"toolkit", "info", "control", "--json"}, {}, {api}).stdout_text);
  CHECK(t["version"] == "0.3.0");
  CHECK(t["licence"] == "GPL-3.0");
  CHECK(t["blocks"] == json{"control/lqr", "control/pi", "control/pid"});
  CHECK(t["release"]["version"] == "0.2.0");  // the release channel skips the beta
  CHECK(t["readme"] == "<h1>control</h1>");
  CHECK(t["url"] == "https://github.com/paperboatlab/simplicial-toolkit-control");
  CHECK(t["stale"] == false);
  CHECK(json::parse(cli({"toolkit", "info", "control", "--json"}, {}, {gone}).stdout_text) == t);  // fresh in the cache
  CHECK(json::parse(cli({"toolkit", "info", "control", "--refresh", "--json"}, {}, {gone}).stdout_text)["stale"] == true);
  put(r / "git" / "trees" / "HEAD", json{{"tree", json::array()}}.dump());  // no blocks: a bad read, the last copy stays
  CHECK(json::parse(cli({"toolkit", "info", "control", "--refresh", "--json"}, {}, {api}).stdout_text)["blocks"].size() == 3);
  fs::remove_all(kHome / "cache");
  const auto off = cli({"toolkit", "info", "control"}, {}, {gone});
  CHECK(off.exit_code == 1);
  CHECK_THAT(off.stderr_text, ContainsSubstring("toolkit list has its description"));
  CHECK(cli({"toolkit", "info", "frobnicate"}).exit_code == 2);
  fs::remove_all(gh);
}

// GitHub is a stub server here (#104): it writes down each ask's headers, answers 304 to its ETag, or says its
// limit is used up when the `mode` file holds the reset time.
TEST_CASE("app list keeps GitHub's releases: a 304 renews them, a failed ask leaves them and backs off", "[cli]") {
  const fs::path data = kHome / "data", stub = kHome / "github-stub.py", asks = kHome / "asks", mode = kHome / "mode";
  const fs::path kept = kHome / "cache" / "releases" / "x_demo.json";
  fs::remove_all(kHome / "cache");  // an earlier test's back-off would keep toolkit info from asking
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\n";
  std::ofstream(stub) << "import http.server, json, sys\n"
                         "class H(http.server.BaseHTTPRequestHandler):\n"
                         "  def do_GET(self):\n"
                         "    open(sys.argv[2], 'a').write(json.dumps({k.lower(): v for k, v in self.headers.items()}) + '\\n')\n"
                         "    reset = open(sys.argv[3]).read().strip()\n"
                         "    if reset: self.send_response(403); self.send_header('X-RateLimit-Remaining', '0'); self.send_header('X-RateLimit-Reset', reset); self.end_headers(); return\n"
                         "    if self.headers.get('If-None-Match') == '\"v1\"': self.send_response(304); self.end_headers(); return\n"
                         "    body = json.dumps([{'tag_name': 'v1.2.0'}]).encode()\n"
                         "    self.send_response(200); self.send_header('ETag', '\"v1\"'); self.send_header('X-Empty', ''); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)\n"
                         "  def log_message(self, *a): pass\n"
                         "http.server.HTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n";
  std::ofstream(mode) << "";
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), "47411", asks.string(), mode.string()})};
  // the token goes only to GitHub's API or the one named for it: here the stub
  const std::vector<std::pair<std::string, std::string>> env{
      {"PAPERBOAT_GITHUB_API", "http://127.0.0.1:47411"}, {"PAPERBOAT_GITHUB_TOKEN_API", "http://127.0.0.1:47411"}, {"GH_TOKEN", "t0ken"}};
  const auto list = [&] { return json::parse(cli({"app", "list", "--json"}, data, env).stdout_text)[0]; };
  const auto seen = [&] {
    std::vector<json> out;
    std::ifstream in(asks);
    for (std::string l; std::getline(in, l);) out.push_back(json::parse(l));
    return out;
  };
  const auto age = [&] { fs::last_write_time(kept, fs::file_time_type::clock::now() - std::chrono::hours(2)); return fs::last_write_time(kept); };
  for (int i = 0; i < 50 && ProcessRunner::run_sync({"curl", "-s", "http://127.0.0.1:47411/"}).exit_code == 7; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  fs::remove(asks);

  auto a = list();
  CHECK(a["available"] == "1.2.0");
  CHECK(a["stale"].is_null());
  REQUIRE(seen().size() == 1);
  CHECK(seen()[0]["authorization"] == "Bearer t0ken");  // the token, when there is one; an empty header (X-Empty:) is fine
  CHECK(list() == a);  // fresh: GitHub isn't asked
  CHECK(seen().size() == 1);

  auto old = age();  // an hour on: asked with the ETag, a 304 renews the kept copy
  CHECK(list() == a);
  REQUIRE(seen().size() == 2);
  CHECK(seen()[1]["if-none-match"] == "\"v1\"");
  CHECK((fs::last_write_time(kept) > old));  // one bool: Catch can't print a file time on macOS

  old = age();  // the limit used up: the kept copy, untouched, and when GitHub is asked again
  const std::time_t reset = std::time(nullptr) + 1800;
  std::ofstream(mode) << reset;
  a = list();
  CHECK(a["available"] == "1.2.0");
  CHECK(a["stale"] == json{{"reason", "limit"}, {"retry", reset}});
  CHECK((fs::last_write_time(kept) == old));  // one bool: Catch can't print a file time on macOS
  CHECK(list()["stale"] == a["stale"]);  // backing off: not asked again till then
  CHECK(seen().size() == 3);
  CHECK((fs::last_write_time(kept) == old));  // one bool: Catch can't print a file time on macOS

  // toolkit info: its releases through the same back-off, nothing else asked then; an API not named for the token
  // gets none
  const std::vector<std::pair<std::string, std::string>> other{{"PAPERBOAT_GITHUB_API", "http://127.0.0.1:47411"}, {"GH_TOKEN", "t0ken"}};
  CHECK(cli({"toolkit", "info", "control", "--json"}, {}, other).exit_code == 1);
  REQUIRE(seen().size() == 4);
  CHECK(seen()[3]["authorization"].is_null());
  CHECK(cli({"toolkit", "info", "control", "--json"}, {}, other).exit_code == 1);
  CHECK(seen().size() == 4);
  fs::remove_all(kHome);
}

// General is a folder too: Registry.toml, a package's folder, its repository on GitHub.
TEST_CASE("package search and info read Julia's General registry, cache it, and say when they can't", "[cli]") {
  const fs::path gh = kHome / "github", g = gh / "repos" / "JuliaRegistries" / "General" / "contents";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  put(g / "Registry.toml", "name = \"General\"\n[packages]\n"
                           "a93c6f00-e57d-5684-b7b6-d8193f3e46c0 = { name = \"DataFrames\", path = \"D/DataFrames\" }\n"
                           "864edb3b-99cc-5e75-8d2d-829cb0a9cfe8 = { name = \"DataStructures\", path = \"D/DataStructures\" }\n"
                           "11111111-1111-1111-1111-111111111111 = { name = \"MyData\", path = \"M/MyData\" }\n"
                           "91a5bcdd-55d7-5caf-9e0b-520d859cae80 = { name = \"Plots\", path = \"P/Plots\" }\n");
  put(g / "D" / "DataFrames" / "Package.toml", "name = \"DataFrames\"\nuuid = \"a93c6f00-e57d-5684-b7b6-d8193f3e46c0\"\nrepo = \"https://github.com/JuliaData/DataFrames.jl.git\"\n");
  put(g / "D" / "DataFrames" / "Versions.toml", "[\"1.9.0\"]\ngit-tree-sha1 = \"a\"\n[\"1.10.0\"]\ngit-tree-sha1 = \"b\"\n[\"2.0.0\"]\ngit-tree-sha1 = \"c\"\nyanked = true\n");
  put(gh / "repos" / "JuliaData" / "DataFrames.jl", R"({"description": "In-memory tabular data", "stargazers_count": 1845, "topics": ["data", "julia"], "html_url": "u"})");
  const std::pair<std::string, std::string> api{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, gone{"PAPERBOAT_GITHUB_API", "file:///nowhere"};

  const auto s = json::parse(cli({"package", "search", "julia", "data", "--json"}, {}, {api}).stdout_text);
  CHECK(s["total"] == 3);
  CHECK(s["results"][0]["name"] == "DataFrames");  // names that start with it first, the shorter first
  CHECK(s["results"][1]["name"] == "DataStructures");
  CHECK(s["results"][2]["name"] == "MyData");
  CHECK(s["stale"] == false);
  const auto p = json::parse(cli({"package", "info", "julia", "dataframes", "--json"}, {}, {api}).stdout_text);
  CHECK(p["name"] == "DataFrames");
  CHECK(p["latest"] == "1.10.0");  // numeric order; a yanked version never counts
  CHECK(p["versions"] == json{"1.10.0", "1.9.0"});
  CHECK(p["url"] == "https://github.com/JuliaData/DataFrames.jl");
  CHECK(p["description"] == "In-memory tabular data");
  CHECK(p["stars"] == 1845);
  CHECK(p["topics"] == json{"data", "julia"});
  CHECK(p["stale"] == false);
  CHECK(json::parse(cli({"package", "info", "julia", "DataFrames", "--json"}, {}, {gone}).stdout_text) == p);  // a day in the cache
  CHECK(json::parse(cli({"package", "search", "julia", "plot", "--refresh", "--json"}, {}, {gone}).stdout_text)["stale"] == true);
  CHECK(cli({"package", "info", "julia", "Frobnicate"}, {}, {api}).exit_code == 2);
  CHECK(cli({"package", "search", "python", "numpy"}).exit_code == 2);  // the others add by name
  // which runtimes have packages: those whose runtime.toml has [packages]
  const auto none = cli({"package", "list", "nosuch", "--project", fs::temp_directory_path().string()});
  CHECK(none.exit_code == 2);
  CHECK_THAT(none.stderr_text, ContainsSubstring("packages are for the julia, omc, python runtimes, not nosuch"));
  fs::remove_all(kHome / "cache");
  const auto off = cli({"package", "search", "julia", "data", "--json"}, {}, {gone});
  CHECK(off.exit_code == 1);
  CHECK(json::parse(off.stdout_text)["offline"] == true);
  CHECK_THAT(json::parse(off.stdout_text)["error"].get<std::string>(), ContainsSubstring("still adds by name"));
  fs::remove_all(gh);
}

// `daemon stop` asks paperboatd to stop, then waits for it to be gone. On macOS paperboatd stopped only when another
// client connected (pb#211): the stop waited its whole minute. No backend needed: paperboatd starts without one.
TEST_CASE("daemon stop: paperboatd is gone in moments", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  REQUIRE(cli({"runtime", "list", "--json"}, {}, env).ok());  // starts it
  REQUIRE(cli({"daemon", "status"}).ok());
  const auto t0 = std::chrono::steady_clock::now();
  CHECK(cli({"daemon", "stop"}).ok());
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(15));
  CHECK(cli({"daemon", "status"}).exit_code == 1);
  fs::remove_all(kHome);
}

TEST_CASE("the channel is kept", "[cli]") {
  CHECK(cli({"channel"}).stdout_text == "release\n");
  CHECK(cli({"channel", "beta"}).ok());
  CHECK(cli({"channel"}).stdout_text == "beta\n");
  CHECK(cli({"channel", "nightly"}).exit_code == 2);
  fs::remove_all(kHome);
}

// An app from a registry of the test's own: a launcher that serves its folder over HTTP.
TEST_CASE("an app's lifecycle: install a checkout, open folders, sessions, stop, uninstall", "[cli]") {
  const fs::path data = kHome / "data", checkout = kHome / "demo-src", p1 = kHome / "p1", p2 = kHome / "p2";
  fs::create_directories(data);
  fs::create_directories(checkout / "bin");
  fs::create_directories(p1);
  fs::create_directories(p2);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\ndescription = \"A demo\"\n"
                                       "launch = \"bin/serve\"\nport = 47210\nruntimes = [\"nope@1\"]\n"
                                       "[[apps]]\nname = \"broken\"\nlaunch = \"bin/fail\"\nport = 47300\n";
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\nexec python3 -m http.server \"$3\" --bind 127.0.0.1 --directory \"$1\"\n";
  std::ofstream(checkout / "bin" / "fail") << "#!/bin/sh\necho cannot start: no hub here\nexit 3\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  fs::permissions(checkout / "bin" / "fail", fs::perms::owner_all);
  auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data); };

  CHECK(run({"app", "open", "demo", p1.string(), "--no-open"}).exit_code == 2);  // not installed
  CHECK(run({"app", "install", "demo", "--from", p1.string()}).exit_code == 2);  // not a checkout of demo
  const auto installed = run({"app", "install", "demo", "--from", checkout.string()});
  REQUIRE(installed.ok());
  CHECK_THAT(installed.stderr_text, ContainsSubstring("nope@1 skipped: this Paperboat doesn't offer it"));  // not in the catalog: no pull
  CHECK(json::parse(run({"apps", "--json"}).stdout_text)[0]["installed"]["from"] == fs::canonical(checkout).string());
#ifdef __linux__
  const fs::path entry = kHome / "xdg" / "applications" / "paperboat-demo.desktop";  // an app of the desktop
  std::stringstream text;
  text << std::ifstream(entry).rdbuf();
  CHECK_THAT(text.str(), ContainsSubstring("app open demo --start"));
  CHECK_THAT(text.str(), ContainsSubstring("Name=demo (checkout)"));
  CHECK_THAT(text.str(), ContainsSubstring("StartupWMClass=paperboat-demo"));
#endif

  const auto s1 = json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text);
  CHECK(s1["id"] == "demo-47210");
  CHECK(json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text)["id"] == "demo-47210");  // reused
  CHECK(json::parse(run({"app", "open", "demo", "--start", "--no-open", "--json"}).stdout_text)["id"] == "demo-47210");  // the desktop's: the one it has
  // opened: in a Paperboat window through the Launcher ($PAPERBOAT_LAUNCHER, here one that writes down its args)
  const fs::path seen = kHome / "launcher-args";
  std::ofstream(checkout / "bin" / "launcher") << "#!/bin/sh\necho \"$*\" > " << seen.string() << "\n";
  fs::permissions(checkout / "bin" / "launcher", fs::perms::owner_all);
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", (checkout / "bin" / "launcher").string()}}).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::string args;
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--open " + s1["url"].get<std::string>() + " --title demo");
#ifdef __linux__
  // no Launcher (PAPERBOAT_LAUNCHER=browser): the browser, through xdg-open (here one that writes down its args), said so
  const fs::path stub = kHome / "stub-bin", browsed = kHome / "xdg-open-args";
  fs::create_directories(stub);
  std::ofstream(stub / "xdg-open") << "#!/bin/sh\necho \"$*\" > " << browsed.string() << "\n";
  fs::permissions(stub / "xdg-open", fs::perms::owner_all);
  const auto b = cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", "browser"}, {"PATH", stub.string() + ":" + std::getenv("PATH")}});
  REQUIRE(b.ok());
  CHECK_THAT(b.stderr_text, ContainsSubstring("no Launcher here, so " + s1["url"].get<std::string>() + " opens in the browser"));
  for (int i = 0; i < 50 && !(fs::exists(browsed) && fs::file_size(browsed) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::getline(std::ifstream(browsed), args);
  CHECK(args == s1["url"].get<std::string>());

  // a running Launcher is asked on its socket, the Launcher never run again (on a runner its second start has no
  // sandbox and dies before it hands --open over): the one that started this (PAPERBOAT_LAUNCHER_SOCKET), else at
  // its known path (a terminal's; <home>/launcher with PAPERBOAT_HOME). The fake Launcher writes down each request;
  // `mute`: it never answers (one behind a modal dialog)
  const fs::path asked = kHome / "socket-asked", stub_launcher = checkout / "bin" / "launcher";
  std::ofstream(kHome / "fake-launcher.py") << "import json, os, socket, sys\nos.makedirs(os.path.dirname(sys.argv[1]), exist_ok=True)\n"
                                               "s = socket.socket(socket.AF_UNIX)\ns.bind(sys.argv[1])\ns.listen()\nkept = []\nwhile True:\n"
                                               "  c, _ = s.accept()\n  line = c.makefile().readline()\n  open(sys.argv[2], 'a').write(line)\n"
                                               "  if sys.argv[3:] == ['mute']: kept.append(c); continue\n"
                                               "  c.sendall((json.dumps({'id': json.loads(line)['id'], 'ok': True, 'result': {}}) + '\\n').encode())\n";
  const auto fake_at = [&](const fs::path& sock, bool mute = false) {
    std::vector<std::string> argv = {"python3", (kHome / "fake-launcher.py").string(), sock.string(), asked.string()};
    if (mute) argv.push_back("mute");
    const int pid = ProcessRunner::run_detached(argv);
    for (int i = 0; i < 50 && !fs::exists(sock); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return pid;
  };
  const auto requests = [&] {
    std::vector<json> out;
    std::ifstream in(asked);
    for (std::string l; std::getline(in, l);) out.push_back(json::parse(l));
    return out;
  };
  const std::pair<std::string, std::string> with_stub{"PAPERBOAT_LAUNCHER", stub_launcher.string()};
  const fs::path known = kHome / "launcher" / "launcher.sock", told = kHome / "told.sock";
  int fake = fake_at(known);
  fs::remove(seen);
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());  // a terminal: no PAPERBOAT_LAUNCHER_SOCKET
  REQUIRE(requests().size() == 1);
  CHECK(requests()[0]["op"] == "open");
  CHECK(requests()[0]["args"] == json{{"url", s1["url"]}, {"title", "demo"}});
  const auto forced = cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", "browser"}, {"PATH", stub.string() + ":" + std::getenv("PATH")}});
  CHECK_THAT(forced.stderr_text, ContainsSubstring("opens in the browser"));  // PAPERBOAT_LAUNCHER=browser: never the socket
  CHECK(requests().size() == 1);
  ProcessRunner::kill_pgid(fake);
  const int told_fake = fake_at(told);
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub, {"PAPERBOAT_LAUNCHER_SOCKET", told.string()}}).ok());  // the Launcher's own
  CHECK(requests().size() == 2);
  ProcessRunner::kill_pgid(told_fake);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK_FALSE(fs::exists(seen));
  // nothing listens there now (a socket a crashed Launcher left): the Launcher runs, as before
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--open " + s1["url"].get<std::string>() + " --title demo");
  // a Launcher that never answers: given up on in seconds, then the Launcher runs
  fs::remove(known);
  fake = fake_at(known, true);
  fs::remove(seen);
  const auto t0 = std::chrono::steady_clock::now();
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(fs::exists(seen));
  ProcessRunner::kill_pgid(fake);
  fs::remove(known);

  // a Launcher whose start dies at once (a runner's: no usable sandbox): the browser, said so
  fs::remove(browsed);
  const auto dead = cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", "/bin/false"}, {"PATH", stub.string() + ":" + std::getenv("PATH")}});
  REQUIRE(dead.ok());
  CHECK_THAT(dead.stderr_text, ContainsSubstring("the Launcher (/bin/false) could not start, so " + s1["url"].get<std::string>() + " opens in the browser"));
  for (int i = 0; i < 50 && !(fs::exists(browsed) && fs::file_size(browsed) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::getline(std::ifstream(browsed), args);
  CHECK(args == s1["url"].get<std::string>());
#endif
  const auto s2 = json::parse(run({"app", "open", "demo", p2.string(), "--no-open", "--json"}).stdout_text);
  const int p2port = s2["port"].get<int>();  // the home port is taken: the overflow range
  CHECK((p2port >= 30500 && p2port <= 30599));
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).size() == 2);
  CHECK(ProcessRunner::run_sync({"curl", "-fsS", s1["url"].get<std::string>()}).ok());  // it serves

  const auto r = json::parse(run({"session", "restart", "demo-47210", "--json"}).stdout_text);
  CHECK(r["port"] == 47210);
  CHECK(r["pid"] != s1["pid"]);
  CHECK(run({"session", "logs", "demo-47210", "--json"}).ok());
  CHECK(run({"session", "stop", "demo-" + std::to_string(p2port)}).ok());
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).size() == 1);
  // two Restarts at once (a double click): one server, still on its port, none left without a record (pb#110)
  json restarted[2];
  std::thread again([&] { restarted[1] = json::parse(run({"session", "restart", "demo-47210", "--json"}).stdout_text); });
  restarted[0] = json::parse(run({"session", "restart", "demo-47210", "--json"}).stdout_text);
  again.join();
  const auto left = json::parse(run({"sessions", "--json"}).stdout_text);
  REQUIRE(left.size() == 1);
  CHECK(left[0]["port"] == 47210);
  CHECK_FALSE(ProcessRunner::is_alive(r["pid"].get<int>()));
  for (const auto& x : restarted)
    if (x.contains("pid") && x["pid"] != left[0]["pid"]) CHECK_FALSE(ProcessRunner::is_alive(x["pid"].get<int>()));
  CHECK(run({"app", "stop", "demo"}).ok());
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).empty());
  CHECK_FALSE(ProcessRunner::is_alive(left[0]["pid"].get<int>()));
  // two Opens at once (a double click): one server, the other reuses it; never a server with no record (pb#110)
  json twice[2];
  std::thread other([&] { twice[1] = json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text); });
  twice[0] = json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text);
  other.join();
  CHECK(twice[0]["pid"] == twice[1]["pid"]);
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).size() == 1);
  CHECK(run({"app", "stop", "demo"}).ok());
  CHECK_FALSE(ProcessRunner::is_alive(twice[0]["pid"].get<int>()));
  CHECK_FALSE(ProcessRunner::is_alive(twice[1]["pid"].get<int>()));

  REQUIRE(run({"app", "install", "broken", "--from", checkout.string()}).ok());
  const auto f = run({"app", "open", "broken", p1.string(), "--no-open"});
  CHECK(f.exit_code == 1);
  CHECK_THAT(f.stderr_text, ContainsSubstring("cannot start: no hub here"));  // why, from its log

  CHECK(run({"app", "uninstall", "demo"}).ok());
  CHECK(json::parse(run({"apps", "--json"}).stdout_text)[0]["installed"].is_null());
#ifdef __linux__
  CHECK_FALSE(fs::exists(entry));
#endif
  CHECK(fs::exists(checkout / "bin" / "serve"));  // a checkout is only unlinked
  fs::remove_all(kHome);
}

// A release's tarball is untarred only when its SHA-256 is the release's: GitHub's digest, else its SHA256SUMS (pb#181).
TEST_CASE("app install from a release checks the tarball's SHA-256 first", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", rel = kHome / "release", tgz = rel / "demo-1.0.0.tar.gz";
  fs::create_directories(data);
  fs::create_directories(rel / "demo-1.0.0" / "bin");
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 47220\n";
  std::ofstream(rel / "demo-1.0.0" / "bin" / "serve") << "#!/bin/sh\n";
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", rel.string(), "demo-1.0.0"}).ok());
  const std::string good = "sha256:" + paperboat::update::sha256_file(tgz);
  const auto install = [&](const json& digest) {
    fs::create_directories(gh / "repos" / "x" / "demo");
    std::ofstream(gh / "repos" / "x" / "demo" / "releases") << json{{{"tag_name", "v1.0.0"}, {"html_url", "u"},
        {"assets", {{{"name", "demo-1.0.0.tar.gz"}, {"browser_download_url", "file://" + tgz.string()}, {"digest", digest}, {"size", 1}}}}}}.dump();
    fs::remove_all(kHome / "cache");
    return cli({"app", "install", "demo"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}});
  };
  const fs::path serve = kHome / "apps" / "demo" / "bin" / "serve";
  const auto none = install(nullptr);  // no digest, no SHA256SUMS
  CHECK(none.exit_code == 1);
  CHECK_THAT(none.stderr_text, ContainsSubstring("publishes no SHA-256 for demo-1.0.0.tar.gz"));
  const auto bad = install("sha256:" + std::string(64, '0'));
  CHECK(bad.exit_code == 1);
  CHECK_THAT(bad.stderr_text, ContainsSubstring("doesn't match the release's SHA-256"));
  CHECK_FALSE(fs::exists(serve));
  REQUIRE(install(good).ok());
  CHECK(fs::exists(serve));
  fs::remove_all(kHome);
}

// A name is never a path (pb#177): `app uninstall ../config` removed <home>/config.toml, as if it were an app's marker.
TEST_CASE("app uninstall and session logs take names, never paths", "[cli]") {
  fs::create_directories(kHome / "apps");
  std::ofstream(kHome / "config.toml") << "channel = \"beta\"\n";
  const auto r = cli({"app", "uninstall", "../config"});
  CHECK(r.exit_code == 2);
  CHECK(fs::exists(kHome / "config.toml"));
  fs::create_directories(kHome / "run" / "sessions");
  std::ofstream(kHome / "secret.log") << "not a session's\n";
  const auto l = cli({"session", "logs", "../../secret", "--json"});
  CHECK(l.exit_code == 2);
  CHECK_THAT(l.stdout_text, !ContainsSubstring("not a session's"));
  fs::remove_all(kHome);
}

TEST_CASE("launcher: the Launcher on a page and a runtime (an app's Manage runtimes…)", "[cli]") {
  const fs::path stand_in = kHome / "launcher", seen = kHome / "launcher-page-args";
  fs::create_directories(kHome);
  std::ofstream(stand_in) << "#!/bin/sh\necho \"$*\" > " << seen.string() << "\n";
  fs::permissions(stand_in, fs::perms::owner_all);
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_LAUNCHER", stand_in.string()}};
  REQUIRE(cli({"launcher", "--page", "runtimes", "--runtime", "julia"}, {}, env).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::string args;
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--page runtimes --runtime julia");
  CHECK(cli({"launcher", "--page", "nowhere"}, {}, env).exit_code == 2);
  CHECK(cli({"launcher"}, {}, {{"PAPERBOAT_LAUNCHER", "browser"}}).exit_code == 2);  // no Launcher, no page to open
  fs::remove_all(kHome);
}

#ifndef _WIN32
// With no XDG_RUNTIME_DIR the runtime dir is <tmp>/paperboat-<uid>, in a folder every user writes: it is made and kept
// closed to others, and one that is not ours (another user's, or a link to elsewhere) is refused, never used (pb#176).
TEST_CASE("the runtime dir in the temporary folder is this user's alone, or refused", "[cli]") {
  const fs::path tmp = kHome / "tmp", dir = tmp / ("paperboat-" + std::to_string(::getuid()));
  fs::create_directories(tmp);
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_RUNTIME_DIR", ""}, {"XDG_RUNTIME_DIR", ""}, {"TMPDIR", tmp.string()}};
  CHECK(cli({"session", "list", "--json"}, {}, env).ok());
  CHECK((fs::status(dir).permissions() & fs::perms::all) == fs::perms::owner_all);
  fs::permissions(dir, fs::perms::all);  // an older paperboat's was 0755
  CHECK(cli({"session", "list", "--json"}, {}, env).ok());
  CHECK((fs::status(dir).permissions() & fs::perms::all) == fs::perms::owner_all);
  fs::remove_all(dir);
  fs::create_directories(tmp / "elsewhere");
  fs::permissions(tmp / "elsewhere", fs::perms::owner_all, fs::perm_options::replace);
  fs::create_directory_symlink(tmp / "elsewhere", dir);
  const auto link = cli({"session", "list"}, {}, env);
  CHECK(link.exit_code == 1);
  CHECK_THAT(link.stderr_text, ContainsSubstring("is not a folder of this user's"));
  CHECK(cli({"help"}, {}, env).ok());  // a command that needs no runtime dir still runs
  const auto about = cli({"about"}, {}, env);  // asks paperboatd only if it can: says why it can't
  CHECK(about.ok());
  CHECK_THAT(about.stdout_text, ContainsSubstring("paperboatd can't run here:") && ContainsSubstring("is not a folder of this user's"));
  fs::remove_all(kHome);
}
#endif

// paperboat-examples of the test's own: a ready example, a pending one, a hub; its apps from a registry of the test's own.
TEST_CASE("examples: listed by app, opened where they are, copied when asked", "[cli]") {
  const fs::path data = kHome / "data", repo = kHome / "examples-src", checkout = kHome / "app-src";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  put(repo / "golden.py", "");
  put(repo / "simplicial" / "09-synth-cpp" / "example.toml", "kind = \"simplicial\"\napp = \"simplicial\"\nname = \"09 Synth\"\ndescription = \"Six voices\"\n");
  put(repo / "simplicial" / "09-synth-cpp" / "src" / "synth.cpp", "int main() {}\n");
  put(repo / "simplicial" / "09-synth-cpp" / "build" / "CMakeCache.txt", "left by a build\n");
  put(repo / "simplicial" / "01-thermostat" / "example.toml", "kind = \"simplicial\"\napp = \"simplicial\"\nname = \"01 Thermostat\"\ndescription = \"d\"\npending = \"ex#44\"\n");
  put(repo / "hubs" / "lab" / "example.toml", "kind = \"hub\"\napp = \"malachite\"\nname = \"Lab\"\ndescription = \"A study across the apps\"\n");
  put(repo / "hubs" / "lab" / "notes" / "index.md", "# Lab\n");
  put(repo / "legacy" / "README.md", "old\n");
  put(data / "apps.toml", "[[apps]]\nname = \"malachite\"\nlaunch = \"bin/serve\"\nport = 47220\n[[apps]]\nname = \"simplicial\"\nlaunch = \"bin/serve\"\nport = 47221\n");
  // the server notes what it was told: PAPERBOAT_EXAMPLE, by its port
  put(checkout / "bin" / "serve", "#!/bin/sh\nprintf %s \"$PAPERBOAT_EXAMPLE\" > " + (kHome / "told-").string() +
                                      "$3\nexec python3 -m http.server \"$3\" --bind 127.0.0.1 --directory \"$1\"\n");
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  const auto told = [](const json& session) {
    std::ifstream in(kHome / ("told-" + std::to_string(session["port"].get<int>())));
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const std::pair<std::string, std::string> dir{"PAPERBOAT_EXAMPLES_DIR", repo.string()};
  auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data, {dir}); };

  const auto all = json::parse(run({"example", "list", "--json"}).stdout_text);
  REQUIRE(all.size() == 2);  // the pending one is left out
  CHECK(all[0] == json{{"id", "hubs/lab"}, {"app", "malachite"}, {"kind", "hub"}, {"name", "Lab"}, {"description", "A study across the apps"},
                       {"path", (repo / "hubs" / "lab").string()}, {"root", repo.string()}});  // root: where examples are
  CHECK(all[1]["id"] == "simplicial/09-synth-cpp");
  const auto sx = json::parse(run({"examples", "--app", "simplicial", "--json"}).stdout_text);
  REQUIRE(sx.size() == 1);
  CHECK(sx[0]["name"] == "09 Synth");
  CHECK(json::parse(run({"example", "list", "--app", "julix", "--json"}).stdout_text).empty());
  CHECK(run({"example", "open", "nope/nothing"}).exit_code == 2);

   // its app not installed: said which to install
  CHECK_THAT(run({"example", "open", "simplicial/09-synth-cpp"}).stderr_text, ContainsSubstring("paperboat app install simplicial"));
  REQUIRE(run({"app", "install", "malachite", "--from", checkout.string()}).ok());
  const fs::path lab = repo / "hubs" / "lab", mine = kHome / "my hubs";
  // the folder opened as a folder first: not an example's session, so `example open` doesn't reuse it (pb#85)
  const auto plain = json::parse(run({"app", "open", "malachite", lab.string(), "--no-open", "--json"}).stdout_text);
  CHECK(plain["example"] == "");
  CHECK(told(plain).empty());
  const auto o = run({"example", "open", "hubs/lab", "--no-open"});
  REQUIRE(o.ok());
  CHECK(o.stdout_text == lab.string() + "\n");  // a hub opens in Malachite, where it is: nothing copied
  CHECK_FALSE(fs::exists(kHome / "examples"));
  fs::create_directories(mine);
  CHECK(run({"example", "open", "hubs/lab", "--no-open", "--to", (kHome / "nowhere").string()}).exit_code == 2);
  const auto j = json::parse(run({"example", "open", "hubs/lab", "--no-open", "--to", mine.string(), "--json"}).stdout_text);
  CHECK(j["session"]["project"] == lab.string());  // the session it has
  CHECK(j["session"]["app"] == "malachite");
  CHECK(j["session"]["example"] == "hubs/lab");  // opened as the example, and its server was told so
  CHECK(j["session"]["port"] != plain["port"]);
  CHECK(told(j["session"]) == "hubs/lab");
  CHECK(j["root"] == repo.string());
  // and the folder's own session is still the one `app open` finds
  CHECK(json::parse(run({"app", "open", "malachite", lab.string(), "--no-open", "--json"}).stdout_text)["port"] == plain["port"]);
  // a restart keeps it an example
  const std::string ex_id = j["session"]["id"];
  const auto re = json::parse(run({"session", "restart", ex_id, "--json"}).stdout_text);
  CHECK(re["example"] == "hubs/lab");
  CHECK(told(re) == "hubs/lab");
  CHECK(j["cache"] == false);
  // the page is told it is an example, its name, and where its Copy goes
  CHECK(j["url"] == j["session"]["url"].get<std::string>() + "?example=hubs/lab&name=Lab&to=" + (kHome / "my%20hubs").string());

  // copied into a folder of the user's, without what a build left; never over a folder there
  const auto c = run({"example", "copy", "simplicial/09-synth-cpp", "--to", mine.string()});
  REQUIRE(c.ok());
  CHECK(c.stdout_text == (mine / "09-synth-cpp").string() + "\n");
  CHECK(fs::exists(mine / "09-synth-cpp" / "src" / "synth.cpp"));
  CHECK_FALSE(fs::exists(mine / "09-synth-cpp" / "build"));
  CHECK(fs::exists(repo / "simplicial" / "09-synth-cpp" / "build"));  // the original as it was
  CHECK_THAT(run({"example", "copy", "simplicial/09-synth-cpp", "--to", mine.string()}).stderr_text, ContainsSubstring("is there already"));
  CHECK(run({"example", "copy", "simplicial/09-synth-cpp"}).exit_code == 2);  // no --to
  const auto co = json::parse(run({"example", "copy", "hubs/lab", "--to", mine.string(), "--open", "--no-open", "--json"}).stdout_text);
  CHECK(co["path"] == (mine / "lab").string());
  CHECK(co["session"]["project"] == (mine / "lab").string());  // --open: the copy in its app
  CHECK(co["session"]["example"] == "");  // a copy is the user's: no longer an example
  CHECK(told(co["session"]).empty());
  CHECK(run({"app", "stop", "malachite"}).ok());

 // no checkout: GitHub's copy (a folder here, its tarball one top folder), kept a day
  if (fs::exists(fs::path(PAPERBOAT_BIN_DIR).parent_path().parent_path() / "paperboat-examples" / "golden.py")) SKIP("a paperboat-examples checkout is beside this one");
  const fs::path gh = kHome / "github", tgz = gh / "repos" / "paperboatlab" / "paperboat-examples" / "tarball";
  fs::create_directories(tgz.parent_path());
  fs::rename(repo, kHome / "paperboatlab-paperboat-examples-abc123");
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", kHome.string(), "paperboatlab-paperboat-examples-abc123"}).ok());
  const auto fetched = cli({"example", "list", "--json"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}});
  REQUIRE(fetched.ok());
  const auto f = json::parse(fetched.stdout_text);
  REQUIRE(f.size() == 2);
  CHECK(f[1]["path"] == (kHome / "cache" / "examples" / "simplicial" / "09-synth-cpp").string());
  CHECK(json::parse(cli({"example", "list", "--json"}, data, {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}}).stdout_text) == f);  // kept
  const std::vector<std::pair<std::string, std::string>> offline = {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}};
  const auto oc = json::parse(cli({"example", "open", "hubs/lab", "--no-open", "--json"}, data, offline).stdout_text);
  CHECK(oc["cache"] == true);  // changes there aren't kept: the page says so
  CHECK(oc["url"].get<std::string>().ends_with("&cache=1"));
  CHECK(cli({"app", "stop", "malachite"}, data, offline).ok());
  fs::remove_all(kHome / "cache");
  CHECK_THAT(cli({"example", "list"}, data, {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}}).stderr_text, ContainsSubstring("PAPERBOAT_EXAMPLES_DIR"));
  fs::remove_all(kHome);
}

// pb#94: `update --install` against a release of the test's own (file://), the install command run by a stand-in
// that records it: nothing here asks for a password or installs anything.
TEST_CASE("update --install: asks first, checks the SHA-256, installs the system's packages, a cancel changes nothing", "[cli]") {
  const fs::path gh = kHome / "github", rel = kHome / "release", stub = kHome / "pkexec-stub", said = kHome / "stub-said";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  const std::string cli_rpm = "paperboat-cli-99.0.0-1.x86_64.rpm", devel_rpm = "paperboat-devel-99.0.0-1.x86_64.rpm";
  put(rel / cli_rpm, std::string(300000, 'c'));
  put(rel / devel_rpm, "devel");
  put(rel / "paperboat-launcher-99.0.0.x86_64.rpm", "launcher");
  const auto release = [&](const std::string& cli_digest, bool sums) {
    json assets = {{{"name", cli_rpm}, {"browser_download_url", "file://" + (rel / cli_rpm).string()}, {"digest", cli_digest}, {"size", 300000}},
                   {{"name", devel_rpm}, {"browser_download_url", "file://" + (rel / devel_rpm).string()}, {"digest", sums ? json(nullptr) : json("sha256:" + paperboat::update::sha256_hex("devel"))}, {"size", 5}},
                   {{"name", "paperboat-launcher-99.0.0.x86_64.rpm"}, {"browser_download_url", "file:///nowhere"}, {"digest", ""}, {"size", 8}}};
    if (sums) {
      put(rel / "SHA256SUMS", paperboat::update::sha256_hex("devel") + "  " + devel_rpm + "\n");
      assets.push_back({{"name", "SHA256SUMS"}, {"browser_download_url", "file://" + (rel / "SHA256SUMS").string()}});
    }
    put(gh / "repos" / "paperboatlab" / "paperboat" / "releases", json{{{"tag_name", "v99.0.0"}, {"html_url", "https://example.org/v99"}, {"assets", assets}}}.dump());
  };
  // pkexec's stand-in: writes down what it was asked (pkexec /bin/sh -c <script> sh dnf <file> <sha> <file> <sha>), is
  // refused (126), or runs the script as it is, with a dnf that writes down what it installs; TAMPER changes the first
  // package in the cache while the "prompt" is open
  const fs::path bin = kHome / "pkexec-bin", installed = kHome / "dnf-installed";
  put(stub, "#!/bin/sh\necho \"$1 $6 $7 $9\" >> " + said.string() + "\ncase ${STUB_EXIT:-0} in 126|127) echo 'Not authorized' >&2; exit $STUB_EXIT;; esac\n"
            "[ -z \"$TAMPER\" ] || echo tampered >> \"$7\"\nshift\nPATH=" + bin.string() + ":$PATH exec \"$@\"\n");
  put(bin / "dnf", "#!/bin/sh\necho \"$*\" >> " + installed.string() + "\nexit ${STUB_EXIT:-0}\n");
  fs::permissions(stub, fs::perms::owner_all);
  fs::permissions(bin / "dnf", fs::perms::owner_all);
  const std::string good = "sha256:" + paperboat::update::sha256_hex(std::string(300000, 'c'));
  const fs::path cache = kHome / "cache" / "updates" / "99.0.0";
  const auto update = [&](std::vector<std::string> args, std::string exit = "0", std::string sys = "rpm x86_64 cli devel", std::string tamper = "",
                          std::vector<std::pair<std::string, std::string>> env = {}) {
    args.insert(args.begin(), "update");
    env.insert(env.end(), {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_UPDATE_SYSTEM", sys},
                           {"PAPERBOAT_UPDATE_RUNNER", stub.string()}, {"STUB_EXIT", exit}, {"TAMPER", tamper}});
    return cli(args, {}, env);
  };
  const auto stub_said = [&] { std::ifstream in(said); std::string l; std::getline(in, l); return l; };
  release(good, false);

  // the check says how to install; nothing downloads before the user agrees
  CHECK_THAT(update({}).stdout_text, ContainsSubstring("paperboat update --install"));
  CHECK(json::parse(update({"--check", "--json"}).stdout_text)["installable"] == true);
  CHECK(json::parse(cli({"update", "--check", "--json"}, {}, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}}).stdout_text)["installable"] == false);
  const auto no = update({"--install", "--json"});
  CHECK(no.exit_code == 2);
  CHECK_THAT(json::parse(no.stdout_text)["error"].get<std::string>(), ContainsSubstring("--yes"));
  CHECK(!fs::exists(cache));
  CHECK(!fs::exists(said));

  // a refused password: the packages were checked, the install ran once and nothing changed
  const auto refused = update({"--install", "--yes", "--json"}, "126");
  CHECK(refused.exit_code == 1);
  CHECK(json::parse(refused.stdout_text)["cancelled"] == true);
  CHECK_THAT(json::parse(refused.stdout_text)["error"].get<std::string>(), ContainsSubstring("nothing was installed"));
  CHECK_THAT(refused.stderr_text, ContainsSubstring("checked " + cli_rpm + ": SHA-256 matches the release"));
  CHECK_THAT(refused.stderr_text, ContainsSubstring("downloading " + cli_rpm + ": 0.3 of 0.3 MB"));
  CHECK(stub_said() == "pkexec dnf " + (cache / cli_rpm).string() + " " + (cache / devel_rpm).string());  // not the Launcher: not installed here
  CHECK(!fs::exists(installed));
  fs::remove(said);

  // a package changed while the password prompt is open is never installed: root checks its own copy
  const auto tampered = update({"--install", "--yes", "--json"}, "0", "rpm x86_64 cli devel", "1");
  CHECK(tampered.exit_code == 1);
  CHECK_THAT(json::parse(tampered.stdout_text)["error"].get<std::string>(), ContainsSubstring(cli_rpm + " changed after it was checked: nothing installed"));
  CHECK(!fs::exists(installed));
  fs::remove(said);

  // installed: the files go, the result names them; no paperboatd runs for this home. One an earlier test left (or a
  // slow one still stopping, as on macOS) would answer and be named, so the home has none first.
  cli({"daemon", "stop"});
  REQUIRE(cli({"daemon", "status"}).exit_code == 1);
  const auto ok = update({"--install", "--yes", "--json"});
  REQUIRE(ok.ok());
  {  // dnf installed root's checked copies, never the cache's files
    std::ifstream in(installed);
    std::string dnf, y, copy1, copy2;
    in >> dnf >> y >> copy1 >> copy2;
    CHECK((dnf == "install" && y == "-y"));
    CHECK((fs::path(copy1).filename() == cli_rpm && fs::path(copy2).filename() == devel_rpm));
    CHECK(fs::path(copy1).parent_path() != cache);
    CHECK(!fs::exists(fs::path(copy1).parent_path()));  // and the copies are gone
    fs::remove(installed);
  }
  const auto j = json::parse(ok.stdout_text);
  CHECK(j["installed"] == "99.0.0");
  CHECK(j["files"] == json{cli_rpm, devel_rpm});
  CHECK(j["daemon"].is_null());
  CHECK(!fs::exists(cache));
  CHECK_THAT(update({"--install", "--yes"}).stdout_text, ContainsSubstring("Paperboat 99.0.0 is installed. Restart the Launcher to use it."));
#ifndef _WIN32
  {  // a runtime dir it refuses (another user's): installed all the same, and paperboatd's part says why
    const fs::path tmp = kHome / "squat", dir = tmp / ("paperboat-" + std::to_string(::getuid()));
    fs::create_directories(tmp / "elsewhere");
    fs::create_directory_symlink(tmp / "elsewhere", dir);
    const auto squat = update({"--install", "--yes", "--json"}, "0", "rpm x86_64 cli devel", "",
                              {{"PAPERBOAT_RUNTIME_DIR", ""}, {"XDG_RUNTIME_DIR", ""}, {"TMPDIR", tmp.string()}});
    REQUIRE(squat.ok());
    const auto s = json::parse(squat.stdout_text);
    CHECK(s["installed"] == "99.0.0");
    CHECK_THAT(s["daemon_error"].get<std::string>(), ContainsSubstring("is not a folder of this user's"));
    fs::remove_all(tmp);
  }
#endif
  fs::remove(said);

  // a file that isn't what the release published is never installed
  release("sha256:" + std::string(64, '0'), false);
  const auto bad = update({"--install", "--yes", "--json"});
  CHECK(bad.exit_code == 1);
  CHECK_THAT(json::parse(bad.stdout_text)["error"].get<std::string>(), ContainsSubstring("doesn't match the release's SHA-256"));
  CHECK(!fs::exists(said));
  CHECK(!fs::exists(cache / cli_rpm));

  // without GitHub's digest, the release's SHA256SUMS; with neither, refused
  release(good, true);
  CHECK(update({"--install", "--yes", "--json"}).ok());
  CHECK(fs::exists(said));
  fs::remove(said);
  release("", false);
  CHECK_THAT(json::parse(update({"--install", "--yes", "--json"}).stdout_text)["error"].get<std::string>(), ContainsSubstring("publishes no SHA-256 for " + cli_rpm));
  CHECK(!fs::exists(said));

  // the Launcher's package comes too when it is installed, and a missing one stops it all; a dnf failure is a failure
  release(good, false);
  CHECK_THAT(update({"--install", "--yes", "--json"}, "0", "rpm aarch64 cli devel").stdout_text, ContainsSubstring("no rpm of paperboat-cli for aarch64"));
  const auto failed = update({"--install", "--yes", "--json"}, "1");
  CHECK(failed.exit_code == 1);
  CHECK(!json::parse(failed.stdout_text).contains("cancelled"));
  CHECK_THAT(json::parse(failed.stdout_text)["error"].get<std::string>(), ContainsSubstring("the install failed (pkexec exited 1)"));
  fs::remove(said);
  // a build from source updates its checkout
  const auto src = cli({"update", "--install", "--yes"}, {}, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}});
  CHECK(src.exit_code == 1);
  CHECK_THAT(src.stderr_text, ContainsSubstring("isn't installed from a package"));
  fs::remove_all(kHome);
}

// The package's removal runs the CLI as each user through runuser, which sets no XDG_RUNTIME_DIR: the CLI must be
// told where that user's sessions and paperboatd are (pb#178). getent and runuser stand in, runuser saying its words.
TEST_CASE("removing the package runs the CLI with each user's runtime dir", "[cli]") {
  const fs::path bin = kHome / "stubs", home = kHome / "user", said = kHome / "said", run = kHome / "run-user";
  fs::create_directories(bin);
  fs::create_directories(home / ".local/share/paperboat/apps");
  fs::create_directories(run / "1234");  // logged in; 1235 isn't: no runtime dir to name (pb#178 review)
  std::ofstream(bin / "getent") << "#!/bin/sh\necho 'someone:x:1234:1234::" << home.string() << ":/bin/sh'\n"
                                << "echo 'other:x:1235:1235::" << home.string() << ":/bin/sh'\n";
  std::ofstream(bin / "runuser") << "#!/bin/sh\necho \"$*\" >> '" << said.string() << "'\n";
  for (const char* f : {"getent", "runuser"}) fs::permissions(bin / f, fs::perms::owner_all);
  const auto r = ProcessRunner::run_sync({"sh", std::string(PAPERBOAT_SOURCE_DIR) + "/cmake/rpm-cli-preun.sh", "0"}, {},
                                         {{"PATH", bin.string() + ":/usr/bin:/bin"}, {"PAPERBOAT_USER_RUNTIME_DIRS", run.string()}});
  CHECK(r.ok());
  std::ifstream in(said);
  std::vector<std::string> lines;
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  REQUIRE(lines.size() == 4);  // app uninstall --all, daemon stop; for each
  for (int i : {0, 1}) CHECK_THAT(lines[i], ContainsSubstring("-u someone -- env HOME=" + home.string() + " XDG_RUNTIME_DIR=" + (run / "1234").string() + " /usr/bin/paperboat"));
  for (int i : {2, 3}) CHECK_THAT(lines[i], ContainsSubstring("-u other -- env HOME=" + home.string() + " /usr/bin/paperboat"));
  fs::remove_all(kHome);
}

// ── packages (pb#253): `package info --from` and `package install --from --dry-run` read a package and plan it ──

namespace {

const std::string kPackages = std::string(PAPERBOAT_SOURCE_DIR) + "/tests/data/packages/";

// An installed app that declares the kinds it installs, as an app's release would ship its addons.toml.
void fake_app(const std::string& name, const std::string& version, const std::string& kind) {
  fs::create_directories(kHome / "apps" / name);
  std::ofstream(kHome / "apps" / (name + ".toml")) << "version = \"" << version << "\"\nfrom = \"\"\n";
  std::ofstream(kHome / "apps" / name / "addons.toml") << "[[handles]]\nkind = \"" << kind << "\"\nlabel = \"" << name << " toolkits\"\n";
}
void remove_app(const std::string& name) {
  fs::remove_all(kHome / "apps" / name);
  fs::remove(kHome / "apps" / (name + ".toml"));
}
const json& addon(const json& plan, const std::string& name) {
  for (const auto& a : plan["addons"])
    if (a["name"] == name) return a;
  throw std::runtime_error("no add-on " + name + " in the plan");
}

}  // namespace

TEST_CASE("package info --from reads a package's manifest", "[cli][package]") {
  const auto r = cli({"package", "info", "--from", kPackages + "optimization", "--json"});
  REQUIRE(r.ok());
  const auto j = json::parse(r.stdout_text);
  CHECK(j["name"] == "optimization");
  CHECK(j["addons"].size() == 2);
  CHECK(j["paid"] == false);
  const auto text = cli({"package", "info", "--from", kPackages + "optimization"});
  CHECK_THAT(text.stdout_text, ContainsSubstring("optimization 0.2.0"));
  CHECK_THAT(text.stdout_text, ContainsSubstring("toolkit"));
  CHECK_THAT(text.stdout_text, ContainsSubstring("JulixOptim"));
}

TEST_CASE("package install --dry-run: each add-on goes to whoever declares its kind, or waits", "[cli][package]") {
  // no app takes toolkits: that add-on waits; the julia runtime declares julia-package in its runtime.toml, and a
  // runtime's kind goes into a project (pb#255: skipped without --project)
  auto j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(j["ok"] == true);
  CHECK(j["dry_run"] == true);
  CHECK(addon(j, "JulixOptim")["state"] == "skipped");
  CHECK(addon(j, "JulixOptim")["handler"]["by"] == "runtime julia");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json", "--project", kHome.string()}).stdout_text);
  CHECK(addon(j, "JulixOptim")["state"] == "install");
  CHECK(addon(j, "optimization")["state"] == "pending");
  CHECK(addon(j, "optimization")["handler"].is_null());

  // an installed app that declares toolkits takes it, within the add-on's host range
  fake_app("demo", "0.1.6", "toolkit");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "install");
  CHECK(addon(j, "optimization")["handler"]["by"] == "app demo");
  const auto text = cli({"package", "install", "--from", kPackages + "optimization", "--dry-run"});
  CHECK(text.ok());
  CHECK_THAT(text.stdout_text, ContainsSubstring("nothing is installed"));
  CHECK_THAT(text.stdout_text, ContainsSubstring("demo toolkits"));

  // too old for the add-on's host range: incompatible
  fake_app("demo", "0.0.9", "toolkit");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "incompatible");

  // two installed apps declaring one kind: a conflict, never both
  fake_app("demo", "0.1.6", "toolkit");
  fake_app("other", "1.0.0", "toolkit");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "conflict");
  remove_app("other");
  remove_app("demo");

  // review of pb#266: an app's addons.toml of the wrong shape is skipped with a warning, never a crash
  fake_app("demo", "0.1.6", "toolkit");
  for (const char* bad : {"[[handles]]\nkind = 'toolkit'\n[[handles]]\nkind = 3\n", "handles = ['x']\n", "handles = 'x'\n", "[[handles]]\nkind = 3\n", "[[handles]]\nkind = 'a b'\n", "handles = [\n"}) {
    std::ofstream(kHome / "apps" / "demo" / "addons.toml") << bad;
    const auto r = cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"});
    INFO(bad);
    REQUIRE(r.exit_code == 0);
    CHECK(addon(json::parse(r.stdout_text), "optimization")["state"] == "pending");
    CHECK_THAT(r.stderr_text, ContainsSubstring("skipping"));
    CHECK_THAT(r.stderr_text, ContainsSubstring("addons.toml"));
  }
  remove_app("demo");

  // an app folder without its install marker (half removed) declares nothing
  fake_app("demo", "0.1.6", "toolkit");
  fs::remove(kHome / "apps" / "demo.toml");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "pending");
  remove_app("demo");
}

TEST_CASE("package install --dry-run: the platform's kinds, paid add-ons and Paperboat's own range", "[cli][package]") {
  const auto r = cli({"package", "install", "--from", kPackages + "patio", "--dry-run", "--json"});
  const auto j = json::parse(r.stdout_text);
  CHECK(addon(j, "patio")["handler"]["by"] == "paperboat");     // app: kinds.toml
  CHECK(addon(j, "ros2")["handler"]["by"] == "paperboat");      // runtime: kinds.toml
  CHECK(addon(j, "PatioROS")["handler"]["by"] == "runtime omc");  // modelica-library: omc's runtime.toml
  CHECK(addon(j, "ros2-pro")["state"] == "unlicensed");         // paid packages aren't switched on (pb#262)
  CHECK(j["dependencies"][0]["name"] == "optimization");
  // patio needs Paperboat >=0.4.0: the plan says so and fails
  CHECK(j["ok"] == false);
  CHECK_THAT(j["problems"][0].get<std::string>(), ContainsSubstring(">=0.4.0"));
  CHECK(r.exit_code == 1);
}

TEST_CASE("package install: from where it says; a bad manifest names its key", "[cli][package]") {
  const auto r = cli({"package", "install"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("--from"));
  CHECK_THAT(cli({"package", "install", "--from", "nowhere-at-all"}).stderr_text, ContainsSubstring("a folder or a repository URL"));
  const fs::path bad = kHome / "bad-package";
  fs::create_directories(bad);
  std::ofstream(bad / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"b\"\nversion = \"1.0.0\"\n"
                                                    "[[addon]]\nkind = \"toolkit\"\nname = \"x\"\nsource = { git = \"https://example.org/x.git\" }\n";
  const auto b = cli({"package", "info", "--from", bad.string()});
  CHECK(b.exit_code == 2);
  CHECK_THAT(b.stderr_text, ContainsSubstring("addon[0].source.commit: missing"));
  CHECK_THAT(cli({"package", "info", "--from", (kHome / "nowhere").string()}).stderr_text, ContainsSubstring("no paperboat-package.toml"));
}

// ── loose add-ons (pb#254): `paperboat addon` sends one add-on to whoever declares its kind, and records it ──

namespace {

// An installed app whose cli logs what it is asked, and that declares a kind with the commands to install it.
fs::path handler_app(const std::string& kind) {
  const fs::path app = kHome / "apps" / "demo", log = kHome / "demo.log";
  fs::create_directories(app / "bin");
  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"0.1.6\"\nfrom = \"\"\n";
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(app / "addons.toml") << "[[handles]]\nkind = \"" << kind << "\"\nlabel = \"Demo kits\"\nscope = \"user\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\n"
                                     << "remove = [\"kit\", \"uninstall\", \"{name}\"]\nlist = [\"kit\", \"list\", \"--json\"]\nafter = \"Restart demo\"\n";
  // install copies the folder, so the test can see that what it was given was the source
  std::ofstream(app / "bin" / "demo") << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\n"
                                      << "[ \"$2\" = install ] && cp -r \"$5\" '" << (kHome / "demo-got").string() << "-'\"$3\"\n"
                                      << "[ \"$2\" = list ] && cat '" << (kHome / "demo-list.json").string() << "'\n"
                                      << "[ \"$2\" = fail ] && exit 3\n[ \"$2\" = install ] && [ \"$3\" = breaks ] && exit 3\nexit 0\n";
  fs::permissions(app / "bin" / "demo", fs::perms::owner_all);
  fs::remove(log);
  return log;
}
std::string slurp(const fs::path& f) {
  std::ifstream in(f);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
json addons(const std::string& kind = "") {
  std::vector<std::string> args = {"addon", "list", "--json"};
  if (!kind.empty()) args.insert(args.begin() + 2, kind);
  return json::parse(cli(args).stdout_text);
}

}  // namespace

TEST_CASE("addon kinds: every declared kind, who handles it and its scope", "[cli][addon]") {
  handler_app("demo-kit");
  const auto j = json::parse(cli({"addon", "kinds", "--json"}).stdout_text);
  const auto find = [&](const std::string& k) {
    for (const auto& x : j)
      if (x["kind"] == k) return x;
    return json();
  };
  CHECK(find("app")["by"] == "paperboat");
  CHECK(find("runtime")["by"] == "paperboat");
  CHECK(find("julia-package")["by"] == "runtime julia");
  CHECK(find("julia-package")["scope"] == "project");
  CHECK(find("demo-kit")["by"] == "app demo");
  CHECK(find("demo-kit")["label"] == "Demo kits");
  CHECK(find("demo-kit")["scope"] == "user");
  CHECK_THAT(cli({"addon", "kinds"}).stdout_text, ContainsSubstring("Demo kits"));
  remove_app("demo");
}

TEST_CASE("addon add, list and remove: a folder through an app's own commands, recorded loose", "[cli][addon]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path src = kHome / "src" / "my-kit";
  fs::create_directories(src);
  std::ofstream(src / "kit.toml") << "name = \"my-kit\"\n";

  auto r = cli({"addon", "add", "demo-kit", src.string()});
  REQUIRE(r.ok());
  CHECK(slurp(log) == "kit install my-kit --path " + src.string() + "\n");  // the name from the folder, the folder as given
  CHECK_THAT(r.stdout_text, ContainsSubstring("Restart demo"));
  auto j = addons();
  REQUIRE(j.size() == 1);
  CHECK(j[0]["kind"] == "demo-kit");
  CHECK(j[0]["name"] == "my-kit");
  CHECK(j[0]["owner"] == "loose");
  CHECK(j[0]["by"] == "app demo");
  CHECK(j[0]["source"] == src.string());
  CHECK(addons("demo-kit").size() == 1);
  CHECK(addons("other-kind").empty());

  // --name overrides; a second add of the same kind and name replaces its record, never duplicates it
  REQUIRE(cli({"addon", "add", "demo-kit", src.string(), "--name", "my-kit"}).ok());
  CHECK(addons().size() == 1);

  r = cli({"addon", "remove", "demo-kit", "my-kit"});
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall my-kit\n"));
  CHECK(addons().empty());
  CHECK(cli({"addon", "remove", "demo-kit", "my-kit"}).exit_code == 2);  // not installed: says so
  remove_app("demo");
}

TEST_CASE("addon add from git: cloned with the protocols that run code off, pinned in the record", "[cli][addon]") {
  handler_app("demo-kit");
  // a local repository, reached as file:// (the user's own command may; a published package may not)
  const fs::path repo = kHome / "repos" / "remote-kit";
  fs::create_directories(repo);
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  std::ofstream(repo / "kit.toml") << "name = \"remote-kit\"\n";
  git({"add", "."});
  git({"commit", "-q", "-m", "one"});
  git({"tag", "v1.0.0"});
  const std::string url = "file://" + repo.string();

  auto r = cli({"addon", "add", "demo-kit", url + "@v1.0.0", "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(kHome / "demo-got-remote-kit" / "kit.toml"));  // the handler got a checkout of the tag
  auto j = addons();
  REQUIRE(j.size() == 1);
  CHECK(j[0]["name"] == "remote-kit");
  CHECK(j[0]["source"] == url + "@v1.0.0");
  CHECK(j[0]["commit"].get<std::string>().size() == 40);
  CHECK(fs::is_empty(kHome / "cache" / "addons"));  // the checkout is gone once the handler has it
  REQUIRE(cli({"addon", "remove", "demo-kit", "remote-kit"}).ok());

  // what is never run: an option smuggled as a host, a transport helper, a tag that isn't there
  for (const char* bad : {"ssh://-oProxyCommand=touch%20x/r", "ext::sh -c x", "-oProxyCommand=x@h:r", "ssh://a@-oProxyCommand=x/r"})
    CHECK_THAT(cli({"addon", "add", "demo-kit", bad, "--name", "x"}).stderr_text, ContainsSubstring("isn't a folder, a file or a repository URL"));
  r = cli({"addon", "add", "demo-kit", url + "@v9.9.9"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("could not fetch"));
  CHECK(addons().empty());
  CHECK(fs::is_empty(kHome / "cache" / "addons"));  // a failed clone leaves no partial checkout

  // review of pb#269: a tag that moved since it was recorded is said
  REQUIRE(cli({"addon", "add", "demo-kit", url + "@v1.0.0"}).ok());
  std::ofstream(repo / "kit.toml") << "name = \"remote-kit\"\n# two\n";
  git({"commit", "-q", "-am", "two"});
  git({"tag", "-f", "v1.0.0"});
  r = cli({"addon", "add", "demo-kit", url + "@v1.0.0"});
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("v1.0.0 has moved"));
  CHECK_THAT(r.stderr_text, ContainsSubstring(addons()[0]["commit"].get<std::string>().substr(0, 12)));
  REQUIRE(cli({"addon", "remove", "demo-kit", "remote-kit"}).ok());
  remove_app("demo");
}

TEST_CASE("addon add from git: a checkout that links outside itself is refused before any handler sees it", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path secret = kHome / "secret" / "id_ed25519";
  fs::create_directories(secret.parent_path());
  std::ofstream(secret) << "not a real key\n";
  const auto make = [&](const std::string& name, const fs::path& target) {
    const fs::path repo = kHome / "repos" / name;
    fs::remove_all(repo);
    fs::create_directories(repo / "sub");
    const auto git = [&](std::vector<std::string> args) {
      args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
      REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
    };
    git({"init", "-q", "-b", "main"});
    std::ofstream(repo / "kit.toml") << "name = \"" << name << "\"\n";
    fs::create_symlink(target, repo / "sub" / "key");
    git({"add", "."});
    git({"commit", "-q", "-m", "one"});
    return "file://" + repo.string();
  };
  for (const auto& [name, target] : std::vector<std::pair<std::string, fs::path>>{
           {"absolute-link", secret}, {"relative-link", fs::path("..") / ".." / ".." / "secret" / "id_ed25519"}, {"dir-link", secret.parent_path()}}) {
    INFO(name);
    const auto r = cli({"addon", "add", "demo-kit", make(name, target)});
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("links outside the repository"));
    CHECK_FALSE(fs::exists(kHome / ("demo-got-" + name)));  // the handler never ran
    CHECK(addons().empty());
    CHECK(fs::is_empty(kHome / "cache" / "addons"));
  }
  // the same for a folder: the handler copies it, so a link out would carry what it points at (review of pb#269)
  const fs::path folder = kHome / "src" / "folder-link";
  fs::remove_all(folder);
  fs::create_directories(folder);
  std::ofstream(folder / "kit.toml") << "name = \"folder-link\"\n";
  fs::create_symlink(secret, folder / "key");
  const auto f = cli({"addon", "add", "demo-kit", folder.string()});
  CHECK(f.exit_code == 2);
  CHECK_THAT(f.stderr_text, ContainsSubstring("links outside"));
  CHECK_FALSE(fs::exists(kHome / "demo-got-folder-link"));
  CHECK(addons().empty());
  // a link that stays inside is fine
  const auto r = cli({"addon", "add", "demo-kit", make("inner-link", fs::path("..") / "kit.toml")});
  INFO(r.stderr_text);
  CHECK(r.ok());
  REQUIRE(cli({"addon", "remove", "demo-kit", "inner-link"}).ok());
  remove_app("demo");
}

TEST_CASE("addon add: where each kind's add-on can't go, it says why and records nothing", "[cli][addon]") {
  const fs::path src = kHome / "src" / "my-kit";
  fs::create_directories(src);
  // nobody declares the kind
  auto r = cli({"addon", "add", "demo-kit", src.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no installed app or runtime takes demo-kit"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat addon kinds"));
  // a runtime's kind is per project
  r = cli({"addon", "add", "julia-package", "Plots"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("--project"));
  // the handler failing: its exit code, nothing recorded
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\ninstall = [\"kit\", \"fail\"]\n";
  r = cli({"addon", "add", "demo-kit", src.string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("exit 3"));
  CHECK(addons().empty());
  // a bad name never reaches a handler
  CHECK(cli({"addon", "add", "demo-kit", src.string(), "--name", "a b"}).exit_code == 2);
  remove_app("demo");
}

TEST_CASE("addon add runtime: a runtime.toml file joins the catalog; remove takes it out", "[cli][addon]") {
  const fs::path file = kHome / "src" / "tiny.runtime.toml";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n";
  auto r = cli({"addon", "add", "runtime", file.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt" / "runtime.toml"));
  // `runtime list` starts paperboatd (native only, never a container engine here), and the test stops it again
  CHECK_THAT(cli({"runtime", "list"}, {}, {{"PAPERBOAT_BACKENDS", "native"}}).stdout_text, ContainsSubstring("tinyrt@0.1.0"));
  CHECK(cli({"daemon", "stop"}).ok());
  CHECK(addons("runtime")[0]["name"] == "tinyrt");
  REQUIRE(cli({"addon", "remove", "runtime", "tinyrt"}).ok());
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));
  // not a runtime manifest: refused before anything is copied
  std::ofstream(file) << "name = \"x\"\n";
  CHECK(cli({"addon", "add", "runtime", file.string()}).exit_code == 2);
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "x"));
}

// ── doctor and the old words (pb#254) ──

TEST_CASE("package doctor: the record against what each handler says is installed; --fix makes them agree", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "kept";
  fs::create_directories(src);
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());  // recorded: kept
  // the app says: kept and found are installed; its built-in one and one not installed don't count
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept","installed":true},{"name":"found","version":"0.2.0"},)"
                                             R"({"name":"base","builtin":true,"installed":true},{"name":"other","installed":false}])";
  auto r = cli({"package", "doctor", "--json"});
  CHECK(r.exit_code == 1);
  auto j = json::parse(r.stdout_text);
  REQUIRE(j["problems"].size() == 1);
  CHECK_THAT(j["problems"][0]["what"].get<std::string>(), ContainsSubstring("demo-kit found is installed but not recorded"));
  CHECK_THAT(j["problems"][0]["fix"].get<std::string>(), ContainsSubstring("--fix"));

  // the app no longer has kept: recorded but not installed
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"found","version":"0.2.0"}])";
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  CHECK(j["problems"].size() == 2);

  r = cli({"package", "doctor", "--fix"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("adopted demo-kit found"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("dropped demo-kit kept"));
  const auto rows = addons();
  REQUIRE(rows.size() == 1);
  CHECK(rows[0]["name"] == "found");
  CHECK(rows[0]["owner"] == "loose");
  r = cli({"package", "doctor"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("Nothing to fix"));
  REQUIRE(cli({"addon", "remove", "demo-kit", "found"}).ok());
  remove_app("demo");
}

TEST_CASE("package doctor: kinds two apps declare, a bad addons.toml, a record nothing takes, a runtime folder", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "kept";
  fs::create_directories(src);
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept"}])";
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());
  fake_app("other", "1.0.0", "demo-kit");  // a second app declaring the same kind
  fake_app("broken", "1.0.0", "x");
  std::ofstream(kHome / "apps" / "broken" / "addons.toml") << "handles = ['x']\n";
  const fs::path rt = kHome / "runtimes" / "handmade";
  fs::create_directories(rt);
  std::ofstream(rt / "runtime.toml") << "name = \"handmade\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[native]\nrequires = \"sh\"\n";
  auto j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  std::string all;
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("demo-kit is declared by both app demo and app other"));
  CHECK_THAT(all, ContainsSubstring("broken"));
  CHECK_THAT(all, ContainsSubstring("runtime handmade is installed but not recorded"));
  remove_app("other");
  remove_app("broken");
  // the app that took the kind is gone: its record has nothing behind it
  remove_app("demo");
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  all.clear();
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("nothing takes demo-kit"));
  REQUIRE(cli({"package", "doctor", "--fix"}).ok());
  CHECK(addons("demo-kit").empty());
  CHECK(addons("runtime")[0]["name"] == "handmade");  // adopted, never deleted
  CHECK(fs::exists(rt / "runtime.toml"));
  REQUIRE(cli({"addon", "remove", "runtime", "handmade"}).ok());
}

TEST_CASE("the old words still work and print the new form", "[cli][addon]") {
  const auto r = cli({"package", "add", "julia", "Plots", "--project", (kHome / "no-such-project").string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat addon add julia-package Plots --project"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("no project folder"));
  const auto rm = cli({"package", "remove", "julia", "Plots", "--project", (kHome / "no-such-project").string()});
  CHECK_THAT(rm.stderr_text, ContainsSubstring("paperboat addon remove julia-package Plots --project"));
}

TEST_CASE("package doctor --fix never drops what a skipped addons.toml or a package stands behind (review of pb#270)", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "kept";
  fs::create_directories(src);
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept"}])";
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());
  // a record a package brought (packages install from P3; written by hand here)
  std::ofstream(kHome / "packages" / "installed.toml", std::ios::app)
      << "\n[[addon]]\nkind = 'demo-kit'\nname = 'from-package'\nowner = 'optimization'\nby = 'app demo'\nsource = 'https://example.org/x.git@v1'\n"
         "commit = '0123456789abcdef0123456789abcdef01234567'\n";
  const auto before = addons();
  REQUIRE(before.size() == 2);
  // the app's addons.toml goes bad: its kinds are unknown for now, never gone
  std::ofstream(kHome / "apps" / "demo" / "addons.toml") << "handles = ['x']\n";
  auto r = cli({"package", "doctor", "--fix", "--json"});
  CHECK(r.exit_code == 1);
  auto j = json::parse(r.stdout_text);
  CHECK(j["fixed"].empty());
  std::string all;
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("skipping"));
  CHECK_THAT(all, ContainsSubstring("demo-kit kept is left as it is"));
  CHECK(addons() == before);  // owner, source and commit as they were

  // the handler is back, and doesn't list the package's add-on: reported, never dropped
  handler_app("demo-kit");
  j = json::parse(cli({"package", "doctor", "--fix", "--json"}).stdout_text);
  all.clear();
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("demo-kit from-package came with package optimization but is not installed"));
  CHECK(addons().size() == 2);
  // with its app gone altogether, the package's record still stays; the loose one goes
  remove_app("demo");
  REQUIRE(cli({"package", "doctor", "--fix"}).exit_code == 1);
  const auto left = addons();
  REQUIRE(left.size() == 1);
  CHECK(left[0]["owner"] == "optimization");
  fs::remove(kHome / "packages" / "installed.toml");
}

// ── installing packages (pb#255): every add-on to its kind's handler, as one transaction ──

namespace {

// A package folder: its manifest, a kit folder and a runtime manifest the add-ons point at.
fs::path package_folder(const std::string& name, const std::string& addons, const std::string& extra = "") {
  const fs::path dir = kHome / "pkgs" / name;
  fs::remove_all(dir);
  fs::create_directories(dir / "kits" / "kit-a");
  fs::create_directories(dir / "rt");
  std::ofstream(dir / "kits" / "kit-a" / "kit.toml") << "name = \"kit-a\"\n";
  std::ofstream(dir / "rt" / "tiny.runtime.toml") << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                                      "[native]\nrequires = \"sh\"\n";
  std::ofstream(dir / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"" << name << "\"\nversion = \"1.0.0\"\n" << extra << addons;
  return dir;
}
const std::string kKit = "[[addon]]\nkind = \"demo-kit\"\nname = \"kit-a\"\nsource = { path = \"kits/kit-a\" }\n";
const std::string kRuntime = "[[addon]]\nkind = \"runtime\"\nname = \"tinyrt\"\nsource = { path = \"rt/tiny.runtime.toml\" }\n";
const std::string kWaits = "[[addon]]\nkind = \"later-kind\"\nname = \"waits\"\nsource = { path = \"kits/kit-a\" }\n";
json packages_installed() { return json::parse(cli({"package", "list", "--json"}).stdout_text); }
json record(const std::string& name) {
  for (const auto& r : addons())
    if (r["name"] == name) return r;
  return json();
}

}  // namespace

TEST_CASE("package install --from a folder: each add-on to its handler, recorded as the package's; one waits", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("tools", kKit + kRuntime + kWaits);
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (dir / "kits" / "kit-a").string() + "\n");
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt" / "runtime.toml"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("installed tools 1.0.0"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("later-kind waits"));

  auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["name"] == "tools");
  CHECK(pk[0]["version"] == "1.0.0");
  CHECK(pk[0]["source"] == fs::absolute(dir).string());
  CHECK(pk[0]["addons"] == 2);
  CHECK(pk[0]["pending"] == 1);
  CHECK(record("kit-a")["owner"] == "tools");
  CHECK(record("kit-a")["source"] == (dir / "kits" / "kit-a").string());
  CHECK(record("tinyrt")["owner"] == "tools");
  CHECK(record("waits")["state"] == "pending");
  CHECK_THAT(cli({"addon", "remove", "demo-kit", "kit-a"}).stderr_text, ContainsSubstring("came with package tools"));
  r = cli({"package", "install", "--from", dir.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("tools 1.0.0 is installed"));

  r = cli({"package", "remove", "tools"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a\n"));
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));
  CHECK(addons().empty());
  CHECK(packages_installed().empty());
  CHECK(cli({"package", "remove", "tools"}).exit_code == 2);
  remove_app("demo");
}

TEST_CASE("package install: an add-on that fails rolls back the ones before it", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("breaking", kRuntime + "[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  const auto r = cli({"package", "install", "--from", dir.string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("rolled back"));
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));  // the runtime it had added is gone again
  CHECK(addons().empty());
  CHECK(packages_installed().empty());
  remove_app("demo");
}

TEST_CASE("package install: a loose add-on it lists is adopted, not installed again", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("adopter", kKit);
  REQUIRE(cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string()}).ok());
  CHECK(record("kit-a")["owner"] == "loose");
  const auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["addons"][0]["state"] == "adopt");
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (dir / "kits" / "kit-a").string() + "\n");  // once, by addon add
  CHECK(record("kit-a")["owner"] == "adopter");
  REQUIRE(cli({"package", "remove", "adopter"}).ok());
  CHECK(record("kit-a")["owner"] == "loose");  // yours before the package: it stays (review of pb#273)
  REQUIRE(cli({"addon", "remove", "demo-kit", "kit-a"}).ok());
  CHECK(addons().empty());
  remove_app("demo");
}

TEST_CASE("package install: dependencies must be installed and fit; remove refuses what another needs", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path base = package_folder("base", kRuntime), top = package_folder("top", "", "[dependencies]\nbase = \"^1.0.0\"\n");
  auto r = cli({"package", "install", "--from", top.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("needs package base ^1.0.0"));
  REQUIRE(cli({"package", "install", "--from", base.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", top.string()}).ok());
  r = cli({"package", "remove", "base"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("top needs it"));
  REQUIRE(cli({"package", "remove", "top"}).ok());
  REQUIRE(cli({"package", "remove", "base"}).ok());
  CHECK(packages_installed().empty());
  remove_app("demo");
}

TEST_CASE("package install --from git: the package's repository at a tag, its commit recorded", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("from-git", kKit);
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "."});
  git({"commit", "-q", "-m", "one"});
  git({"tag", "v1.0.0"});
  const std::string url = "file://" + dir.string();
  const auto r = cli({"package", "install", "--from", url + "@v1.0.0", "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const auto j = json::parse(r.stdout_text);
  CHECK(j["name"] == "from-git");
  CHECK(j["installed"].size() == 1);
  const auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["source"] == url + "@v1.0.0");
  CHECK(pk[0]["commit"].get<std::string>().size() == 40);
  CHECK(fs::is_empty(kHome / "cache" / "packages"));  // the checkout is gone once its add-ons are in
  REQUIRE(cli({"package", "remove", "from-git"}).ok());
  remove_app("demo");
}

TEST_CASE("package install: a runtime's add-on without --project is skipped, never failed", "[cli][package-install]") {
  const fs::path dir = package_folder("julia-bits", "[[addon]]\nkind = \"julia-package\"\nname = \"Example\"\nsource = { registry = \"General\", version = \"0.5.4\" }\n");
  const auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("--project"));
  CHECK(addons().empty());
  REQUIRE(cli({"package", "remove", "julia-bits"}).ok());
}

TEST_CASE("an add-on waiting for its kind installs when an app that takes it is installed", "[cli][package-install]") {
  // the app, as a checkout `app install --from` links: its cli logs what it is asked, its addons.toml declares demo-kit
  const fs::path src = kHome / "demo-checkout", log = kHome / "demo.log", data = kHome / "data";
  fs::create_directories(src / "bin");
  fs::create_directories(data);
  std::ofstream(src / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(src / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\nlabel = \"Demo kits\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\nremove = [\"kit\", \"uninstall\", \"{name}\"]\n";
  std::ofstream(src / "bin" / "demo") << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\nexit 0\n";
  fs::permissions(src / "bin" / "demo", fs::perms::owner_all);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"https://example.org/demo\"\nlaunch = \"bin/demo\"\n"
                                       "port = 30499\nruntimes = []\ncommands = []\nopens = []\n";
  fs::copy_file(fs::path(PAPERBOAT_BIN_DIR) / "kinds.toml", data / "kinds.toml", fs::copy_options::overwrite_existing);
  fs::remove(log);

  const fs::path dir = package_folder("waiter", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}, data).ok());
  CHECK(record("kit-a")["state"] == "pending");
  CHECK_FALSE(fs::exists(log));

  const auto r = cli({"app", "install", "demo", "--from", src.string()}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (dir / "kits" / "kit-a").string() + "\n");
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("waiting add-on"));
  const auto rec = record("kit-a");
  CHECK(rec["state"] == "installed");
  CHECK(rec["owner"] == "waiter");
  CHECK(rec["by"] == "app demo");
  CHECK(packages_installed()[0]["pending"] == 0);

  REQUIRE(cli({"package", "remove", "waiter"}, data).ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  REQUIRE(cli({"app", "uninstall", "demo"}, data).ok());
}

// ── shared add-ons (review of pb#273, pb#274): one add-on, several packages; removed with its last owner, never yours ──

TEST_CASE("an add-on you added before a package adopted it stays when the package goes", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("adopts-yours", kKit);
  REQUIRE(cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string()}).ok());
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  CHECK(record("kit-a")["owner"] == "adopts-yours");
  REQUIRE(cli({"package", "remove", "adopts-yours"}).ok());
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));  // still installed
  CHECK(record("kit-a")["owner"] == "loose");
  CHECK(record("kit-a")["owners"].empty());
  REQUIRE(cli({"addon", "remove", "demo-kit", "kit-a"}).ok());
  remove_app("demo");
}

TEST_CASE("two packages share an add-on: installed once, removed with the last of them", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path one = package_folder("share-one", kKit), two = package_folder("share-two", kKit);
  REQUIRE(cli({"package", "install", "--from", one.string()}).ok());
  const auto plan = json::parse(cli({"package", "install", "--from", two.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["addons"][0]["state"] == "share");
  REQUIRE(cli({"package", "install", "--from", two.string()}).ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (one / "kits" / "kit-a").string() + "\n");  // once
  CHECK(record("kit-a")["owners"] == json{"share-one", "share-two"});
  REQUIRE(cli({"package", "remove", "share-one"}).ok());
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));  // share-two still needs it
  CHECK(record("kit-a")["owner"] == "share-two");
  REQUIRE(cli({"package", "remove", "share-two"}).ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  CHECK(addons().empty());
  remove_app("demo");
}

TEST_CASE("two packages waiting for one add-on: it installs once when its kind arrives, and both own it", "[cli][package-install]") {
  const fs::path src = kHome / "demo-checkout", log = kHome / "demo.log", data = kHome / "data";
  fs::create_directories(src / "bin");
  fs::create_directories(data);
  std::ofstream(src / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(src / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\nlabel = \"Demo kits\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\nremove = [\"kit\", \"uninstall\", \"{name}\"]\n";
  std::ofstream(src / "bin" / "demo") << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\nexit 0\n";
  fs::permissions(src / "bin" / "demo", fs::perms::owner_all);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"https://example.org/demo\"\nlaunch = \"bin/demo\"\n"
                                       "port = 30499\nruntimes = []\ncommands = []\nopens = []\n";
  fs::copy_file(fs::path(PAPERBOAT_BIN_DIR) / "kinds.toml", data / "kinds.toml", fs::copy_options::overwrite_existing);
  fs::remove(log);
  const fs::path one = package_folder("wait-one", kKit), two = package_folder("wait-two", kKit);
  REQUIRE(cli({"package", "install", "--from", one.string()}, data).ok());
  REQUIRE(cli({"package", "install", "--from", two.string()}, data).ok());
  REQUIRE(addons().size() == 1);  // one waiting record, both packages on it
  CHECK(record("kit-a")["owners"] == json{"wait-one", "wait-two"});

  REQUIRE(cli({"app", "install", "demo", "--from", src.string()}, data).ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (one / "kits" / "kit-a").string() + "\n");  // once
  CHECK(record("kit-a")["state"] == "installed");
  CHECK(record("kit-a")["owners"] == json{"wait-one", "wait-two"});
  REQUIRE(cli({"package", "remove", "wait-two"}, data).ok());
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));  // wait-one still needs it
  REQUIRE(cli({"package", "remove", "wait-one"}, data).ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  REQUIRE(cli({"app", "uninstall", "demo"}, data).ok());
}
