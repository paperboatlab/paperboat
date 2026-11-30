#include "paperboat/backend.hpp"
#include "paperboat/catalog.hpp"
#include "paperboat/manifest.hpp"
#include "paperboat/process.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <tuple>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
using json = nlohmann::json;

namespace {

const char* kMinimal = R"(
name = "tiny"
version = "1.2.3"
protocol = "paperboat-runtime/0"
modes = ["station", "exec"]
[image]
ref = "example.org/tiny:1.2.3"
digest = "sha256:0000000000000000000000000000000000000000000000000000000000000000"
[entry]
station = ["tiny", "--serve", "{ipc}/control.sock", "--lease={lease}"]
)";

bool has(const std::vector<std::string>& v, const std::string& s) { return std::ranges::find(v, s) != v.end(); }

// The CLI's package commands before they moved into runtime.toml (pb main 9ad60aa), verbatim: the manifests must give the same.
std::pair<std::vector<std::string>, json> before(const std::string& lang, const std::string& op, const std::string& name, const std::string& version, bool url) {
  json policy = json::object();
  std::vector<std::string> cmd;
  if (lang == "julia") {
    // the project's Project.toml/Manifest.toml change, so the project is writable for add and remove
    std::string body = "import Pkg; Pkg.activate(ENV[\"PAPERBOAT_PROJECT\"]; io=devnull); ";
    if (op == "add") {
      body += url ? "Pkg.add(url=\"" + name + "\"); "
                  : "Pkg.add(Pkg.PackageSpec(name=\"" + name + "\"" + (version.empty() ? "" : ", version=\"" + version + "\"") + ")); ";
      policy = {{"network", true}, {"writable_project", true}};
    } else if (op == "remove") {
      body += "Pkg.offline(true); Pkg.rm(\"" + name + "\"); ";
      policy = {{"writable_project", true}};
    }
    body += "for p in values(Pkg.dependencies()); p.is_direct_dep && println(\"PKG \", p.name, \" \", something(p.version, \"\")); end";
    cmd = {"julia", "--startup-file=no", "-e", body};
  } else if (lang == "omc") {
    // Modelica libraries: omc's package manager into ~/.openmodelica/libraries (HOME is the package
    // volume in the image; natively the user's own). omc can't uninstall: remove deletes the folders.
    std::string body = "L=\"$HOME/.openmodelica/libraries\"; ";
    if (op == "add") {
      body += "printf '%s\\n' 'if not installPackage(" + name + ", \"" + version + "\", exactMatch=" + (version.empty() ? "false" : "true") +
              ") then print(getErrorString()); exit(1); end if;' > /tmp/pb-add.mos && omc /tmp/pb-add.mos || exit 1; ";
      policy = {{"network", true}};
    } else if (op == "remove") {
      const std::string glob = "\"$L/" + name + " " + version + "\"*";
      body += "ls -d " + glob + " >/dev/null 2>&1 || { echo 'no " + name + (version.empty() ? "" : " " + version) + " installed'; exit 1; }; rm -rf " + glob + " || exit 1; ";
    }
    body += "[ -d \"$L\" ] && for d in \"$L\"/*/; do d=${d%/}; d=${d##*/}; echo \"PKG ${d%% *} ${d#* }\"; done; exit 0";
    cmd = {"sh", "-c", body};
  } else {
    // a venv in the project's package volume, made inside the image so wheels match its libc
    std::string body = "V=\"$PAPERBOAT_DEPS/venv\"; ";
    if (op == "add") {
      body += "[ -x \"$V/bin/python\" ] || python3 -m venv \"$V\" || exit 1; \"$V/bin/python\" -m pip install --disable-pip-version-check -q \"" +
              name + (version.empty() ? "" : "==" + version) + "\" || exit 1; ";
      policy = {{"network", true}};
    } else if (op == "remove") {
      body += "\"$V/bin/python\" -m pip uninstall -y -q \"" + name + "\" || exit 1; ";
    }
    body += "[ -x \"$V/bin/python\" ] && \"$V/bin/python\" -m pip list --not-required --format freeze --disable-pip-version-check | grep -v -i -E '^(pip|setuptools|wheel)==' | sed 's/^/PKG /;s/==/ /'; exit 0";
    cmd = {"sh", "-c", body};
  }
  return {cmd, policy};
}

}  // namespace

TEST_CASE("a manifest parses with defaults", "[manifest]") {
  const Manifest m = parse_manifest(kMinimal);
  CHECK(m.id() == "tiny@1.2.3");
  CHECK(m.pinned());
  CHECK(m.image() == "example.org/tiny@sha256:0000000000000000000000000000000000000000000000000000000000000000");
  CHECK(m.mounts.at("ipc") == "/run/pb");
  CHECK(m.mounts.at("project") == "/work/project");
  CHECK(m.has_mode("station"));
  CHECK_FALSE(m.has_mode("session"));
}

TEST_CASE("an image ref with a registry port keeps it", "[manifest]") {
  Manifest m;
  m.image_ref = "localhost:5000/x/tiny:1";
  m.image_digest = "sha256:ab";
  CHECK(m.image() == "localhost:5000/x/tiny@sha256:ab");
  m.image_ref = "localhost:5000/x/tiny";
  CHECK(m.image() == "localhost:5000/x/tiny@sha256:ab");
}

TEST_CASE("manifest errors name the key", "[manifest]") {
  CHECK_THROWS_WITH(parse_manifest("name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\n"),
                    ContainsSubstring("a runtime needs an [image] or a [native] recipe"));
  CHECK_THROWS_WITH(parse_manifest("name='X'\nversion='1'\nprotocol='p'\nmodes=['exec']\n[native]\nrequires='x'\n"),
                    ContainsSubstring("name"));
  CHECK_THROWS_WITH(parse_manifest("name='x'\nversion='1'\nprotocol='p'\nmodes=['fly']\n[native]\nrequires='x'\n"),
                    ContainsSubstring("unknown mode"));
  CHECK_THROWS_WITH(parse_manifest("name='x'\nversion='1'\nprotocol='p'\nmodes=['station']\n[image]\nref='r'\n"),
                    ContainsSubstring("entry.station"));
  CHECK_THROWS_WITH(parse_manifest("name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\n[image]\nref='r'\ndigest='sha256:XY'\n"),
                    ContainsSubstring("image.digest"));
  CHECK_THROWS_WITH(parse_manifest("name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\nshell=true\n[image]\nref='r'\n"),
                    ContainsSubstring("shell: unknown key"));
  CHECK_THROWS_WITH(parse_manifest("name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\n[image]\nref='r'\n[mounts]\nipc='rel'\n"),
                    ContainsSubstring("mounts.ipc"));
}

TEST_CASE("versions compare numerically and match by prefix", "[manifest]") {
  CHECK(compare_versions("1.11.6", "1.9.3") > 0);
  CHECK(compare_versions("1.11", "1.11.0") < 0);
  CHECK(compare_versions("3.12", "3.12") == 0);
  // a beta channel's releases: the part after the - orders them, and the release comes after its betas
  CHECK(compare_versions("0.1.0-beta.3", "0.1.0-beta.2") > 0);
  CHECK(compare_versions("0.1.0-beta.10", "0.1.0-beta.9") > 0);
  CHECK(compare_versions("0.1.0", "0.1.0-beta.3") > 0);
  CHECK(compare_versions("0.1.0-beta.1", "0.1.0-alpha.5") > 0);
  CHECK(compare_versions("0.1.0-beta", "0.1.0-beta.1") < 0);
  CHECK(compare_versions("0.1.0-beta.2", "0.1.0-beta.2") == 0);
  CHECK(compare_versions("0.2.0-beta.1", "0.1.0") > 0);
  CHECK(version_matches("1.11", "1.11.6"));
  CHECK(version_matches("1.11", "1.11.6-r2"));
  CHECK_FALSE(version_matches("1.1", "1.11.6"));
  CHECK_FALSE(version_matches("1.11.6.1", "1.11.6"));
  CHECK(version_matches("", "anything"));
}

TEST_CASE("placeholders expand", "[manifest]") {
  const auto out = expand({"a", "{ipc}/s.sock", "--x={lease}-{lease}", "{nope}"}, {{"ipc", "/run/pb"}, {"lease", "L"}});
  CHECK(out == std::vector<std::string>{"a", "/run/pb/s.sock", "--x=L-L", "{nope}"});
}

TEST_CASE("a runtime is added by file alone", "[catalog]") {
  const fs::path dir = fs::temp_directory_path() / "pb-catalog-test";
  fs::remove_all(dir);
  fs::create_directories(dir / "tiny");
  std::ofstream(dir / "tiny" / "runtime.toml") << kMinimal;
  std::ofstream(dir / "newer.runtime.toml") << std::string(kMinimal).replace(std::string(kMinimal).find("1.2.3"), 5, "1.10.0");
  std::ofstream(dir / "broken.runtime.toml") << "name = ";
  std::ofstream(dir / "off.runtime.toml") << "enabled = false\n" << std::string(kMinimal).replace(std::string(kMinimal).find("tiny"), 4, "off");
  Catalog c;
  c.add_dir(dir);
  REQUIRE(c.all().size() == 2);
  CHECK(c.errors().size() == 1);
  CHECK(c.resolve("tiny")->version == "1.10.0");  // newest
  CHECK(c.resolve("tiny@1.2")->version == "1.2.3");
  CHECK(c.resolve("tiny@2") == nullptr);
  CHECK(c.resolve("other") == nullptr);
  CHECK(c.resolve("off") == nullptr);  // enabled = false: kept in the tree, not offered
  CHECK_THROWS_WITH(parse_manifest("enabled = \"no\"\n" + std::string(kMinimal)), ContainsSubstring("enabled"));
  fs::remove_all(dir);
}

TEST_CASE("the shipped runtimes parse and are pinned", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  CHECK(c.errors().empty());
  REQUIRE_FALSE(c.all().empty());
  for (const Manifest& m : c.all()) {
    INFO(m.name);
    CHECK(m.pinned());
    CHECK(m.has_mode("exec"));
    CHECK_FALSE(m.native_requires.empty());
  }
}

TEST_CASE("isolation defaults are the strictest", "[policy]") {
  const Manifest m = parse_manifest(kMinimal);
  LaunchSpec spec;
  spec.manifest = &m;
  spec.mode = "station";
  spec.ipc = "/state/leases/L/ipc";
  spec.deps = "/state/deps/tiny/none";

  const auto podman = isolation_flags(spec, "podman", false);
  for (const char* f : {"--network=none", "--read-only", "--cap-drop=all", "no-new-privileges", "--userns=keep-id"})
    CHECK(has(podman, f));
  CHECK(has(podman, "/state/leases/L/ipc:/run/pb:rw"));
  CHECK_FALSE(has(podman, "label=disable"));

  const auto docker = isolation_flags(spec, "docker", false);
  CHECK(has(docker, "--user"));
  CHECK_FALSE(has(docker, "--userns=keep-id"));

  SECTION("SELinux relabels only the daemon's own folders") {
    const auto f = isolation_flags(spec, "podman", true);
    CHECK(has(f, "/state/leases/L/ipc:/run/pb:rw,Z"));
    CHECK(has(f, "/state/deps/tiny/none:/work/deps:rw,z"));  // shared by every instance for the project
    CHECK_FALSE(has(f, "label=disable"));
    spec.project = "/home/u/project";
    const auto g = isolation_flags(spec, "podman", true);
    CHECK(has(g, "label=disable"));
    CHECK(has(g, "/home/u/project:/work/project:ro"));
    CHECK(has(g, "/state/leases/L/ipc:/run/pb:rw"));  // no relabel once labelling is off
  }
  SECTION("a project on FUSE is mounted under podman's own user mapping, not keep-id") {
    spec.project = "/home/u/Cloud/Drive/hub";
    spec.project_on_fuse = true;
    const auto f = isolation_flags(spec, "podman", true);
    CHECK_FALSE(has(f, "--userns=keep-id"));
    CHECK(has(f, "/home/u/Cloud/Drive/hub:/work/project:ro"));
    CHECK(has(f, "--cap-drop=all"));
  }
  SECTION("a policy only weakens what it names") {
    spec.policy.network = true;
    spec.policy.devices = {"/dev/video0"};
    spec.project = "/p";
    spec.policy.writable_project = true;
    const auto f = isolation_flags(spec, "podman", false);
    CHECK_FALSE(has(f, "--network=none"));
    CHECK(has(f, "--read-only"));
    CHECK(has(f, "/dev/video0"));
    CHECK(has(f, "/p:/work/project:rw"));
    CHECK(spec.policy.weakened() == std::vector<std::string>{"network", "device /dev/video0", "writable project"});
  }
}

TEST_CASE("the OCI command carries labels, env and the entry", "[backend]") {
  const Manifest m = parse_manifest(kMinimal);
  auto b = make_oci_backend("podman", "/usr/bin/podman");
  LaunchSpec spec;
  spec.manifest = &m;
  spec.mode = "station";
  spec.name = "pb-tiny-1-2-3-none-1";
  spec.labels = {{"paperboat.daemon", "boot:1"}};
  const auto cmd = b->command(spec);
  CHECK(cmd[0] == "/usr/bin/podman");
  CHECK(has(cmd, "--init"));
  CHECK(has(cmd, "paperboat.daemon=boot:1"));
  CHECK(has(cmd, "PAPERBOAT_IPC=/run/pb"));
  CHECK(has(cmd, m.image()));
  CHECK(cmd.back() == "--lease=pb-tiny-1-2-3-none-1");
  CHECK(has(cmd, "/run/pb/control.sock"));
}

TEST_CASE("a native runtime keeps the user's HOME, USER and PATH", "[backend]") {
  Manifest m = parse_manifest(R"(
name = "n"
version = "1"
protocol = "p"
modes = ["session"]
[env]
HOME = "/tmp"
USER = "omc"
DEPOT = "/work/deps:/work/shared-deps:"
[native]
requires = "sh"
entry.session = ["sh", "{lib}/x"]
)");
  auto b = make_native_backend(fs::temp_directory_path());
  LaunchSpec spec;
  spec.manifest = &m;
  spec.mode = "session";
  spec.deps = "/state/deps/n";
  spec.lib = "/state/lib/n";
  const auto cmd = b->command(spec);
  CHECK_FALSE(has(cmd, "HOME=/tmp"));
  CHECK_FALSE(has(cmd, "USER=omc"));
  CHECK(has(cmd, "DEPOT=/state/deps/n:"));  // container paths become host paths; no shared volume: no entry
  CHECK(cmd.back() == "/state/lib/n/x");
  spec.shared_deps = "/state/deps/shared";  // a read-only lease of a shared runtime
  CHECK(has(b->command(spec), "DEPOT=/state/deps/n:/state/deps/shared:"));
}

// omc's server is unauthenticated TCP on the loopback: natively, only where no one else uses the computer (pb#184)
TEST_CASE("native omc is refused where other users could reach its port", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* m = c.resolve("omc");
  REQUIRE(m);
  REQUIRE(m->native_entry.at("session").back() == "--native");  // the container's entry has no --native
  CHECK(std::ranges::find(m->entry.at("session"), "--native") == m->entry.at("session").end());
  if (!ProcessRunner::run_sync({"perl", "-MJSON::PP", "-e", "1"}).ok()) SKIP("no perl with its core modules (omc's image has one)");
  const std::string serve = std::string(PAPERBOAT_SOURCE_RUNTIMES) + "/omc/lib/serve.pl", sock = (std::filesystem::temp_directory_path() / "pb-omc-test.sock").string();
  const auto run = [&](std::vector<std::string> args, const std::string& others) {
    args.insert(args.begin(), {"perl", serve, sock});
    return ProcessRunner::run_sync(args, {}, {{"PAPERBOAT_OTHER_USERS", others}, {"PAPERBOAT_OMC", "/bin/false"}}, std::chrono::seconds(30));
  };
  const auto shared = run({"--native"}, "alice bob");
  CHECK(shared.exit_code != 0);
  CHECK_THAT(shared.stderr_text, ContainsSubstring("other users of this computer (alice, bob)"));
  // alone, or in a container: on to omc (here one that exits at once)
  CHECK_THAT(run({"--native"}, "").stderr_text, ContainsSubstring("omc exited at start"));
  CHECK_THAT(run({}, "alice").stderr_text, ContainsSubstring("omc exited at start"));
}

TEST_CASE("each shipped runtime's [packages] runs what the CLI ran before, byte for byte", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  for (const char* lang : {"julia", "omc", "python"}) {
    const Manifest* m = c.resolve(lang);
    REQUIRE(m);
    REQUIRE(m->packages);
    for (const auto& [op, name, version, url] : std::vector<std::tuple<std::string, std::string, std::string, bool>>{
             {"list", "", "", false}, {"add", "Pkg_1", "", false}, {"add", "Pkg_1", "1.2.3", false}, {"remove", "Pkg_1", "", false},
             {"remove", "Pkg_1", "1.2.3", false}, {"add", "https://example.org/x/Tiny.jl.git", "", true}}) {
      if (url && std::string(lang) != "julia") continue;  // only Pkg adds from a URL
      INFO(lang << " " << op << " " << name << "@" << version);
      const auto [cmd, policy] = package_command(*m->packages, op, name, version, url);
      const auto [cmd0, policy0] = before(lang, op, name, version, url);
      CHECK(cmd == cmd0);
      CHECK(policy == policy0);
    }
  }
  CHECK(c.resolve("julia")->packages->scripts.contains("add_url"));
  CHECK_FALSE(c.resolve("python")->packages->scripts.contains("add_url"));
  CHECK(c.resolve("python")->packages->note.find("aren't recorded in the project") != std::string::npos);
}

TEST_CASE("[deps] shared: one package volume for every project; off by default", "[manifest]") {
  CHECK_FALSE(parse_manifest(kMinimal).deps_shared);
  CHECK(parse_manifest(std::string(kMinimal) + "[deps]\nshared = true\n").deps_shared);
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[deps]\nshared = 'yes'\n"), ContainsSubstring("deps.shared"));
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[deps]\nmode = 1\n"), ContainsSubstring("deps.mode"));
  // the Julia runtime's: shared, as ~/.julia is
  CHECK(load_manifest(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "julia" / "runtime.toml").deps_shared);
}
