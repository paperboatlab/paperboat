#include "paperboat/backend.hpp"
#include "paperboat/catalog.hpp"
#include "paperboat/manifest.hpp"
#include "paperboat/process.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <sstream>
#include <tuple>

#include <unistd.h>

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

// The CLI's package commands before they moved into runtime.toml (pb main 9ad60aa), verbatim but for what changed since:
// the manifests must give the same. A remove of what isn't there is done, and Julia's list says what was deleted by hand.
std::pair<std::vector<std::string>, json> before(const std::string& lang, const std::string& op, const std::string& name, const std::string& version, bool url) {
  json policy = json::object();
  std::vector<std::string> cmd;
  if (lang == "julia") {
    // the project's Project.toml/Manifest.toml change, so the project is writable for add and remove
    std::string body = "import Pkg; Pkg.activate(ENV[\"PAPERBOAT_PROJECT\"]; io=devnull); ";
    if (op == "add") {
      // since pb#412: a version asked for is pinned, so an add of that package frees it first
      const std::string n = url ? "n" : "\"" + name + "\"";
      const std::string freed = "any(p -> p.name == " + n + " && p.is_pinned, values(Pkg.dependencies())) && Pkg.free(" + n + "); ";
      body += url ? "let n = replace(basename(rstrip(\"" + name + "\", '/')), r\"(\\.jl)?(\\.git)?$\" => \"\"); " + freed + "end; Pkg.add(url=\"" + name + "\"); "
                  : freed + "Pkg.add(Pkg.PackageSpec(name=" + n + (version.empty() ? ")); " : ", version=\"" + version + "\")); Pkg.pin(" + n + "); ");
      policy = {{"network", true}, {"writable_project", true}};
    } else if (op == "remove") {
      body += "Pkg.offline(true); haskey(Pkg.project().dependencies, \"" + name + "\") && Pkg.rm(\"" + name + "\"); ";
      policy = {{"writable_project", true}};
    }
    body +=
        "for p in values(Pkg.dependencies()); p.is_direct_dep || continue; println(\"PKG \", p.name, \" \", something(p.version, \"\")); "
        "(p.source === nothing || isdir(p.source)) || println(\"GONE \", p.name); "
        "p.is_tracking_path && println(\"FROM \", p.name, \" folder \", p.source); "
        "p.is_tracking_repo && println(\"FROM \", p.name, \" git \", something(p.git_source, \"\")); end";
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
      body += "rm -rf " + glob + " || exit 1; ";
    }
    // since pb#257: a folder with no library lists none, not "*" (the glob that matched nothing)
    body += "[ -d \"$L\" ] && for d in \"$L\"/*/; do [ -d \"$d\" ] || continue; d=${d%/}; d=${d##*/}; echo \"PKG ${d%% *} ${d#* }\"; done; exit 0";
    cmd = {"sh", "-c", body};
  } else {
    // a venv in the project's package volume, made inside the image so wheels match its libc
    std::string body = "V=\"$PAPERBOAT_DEPS/venv\"; ";
    if (op == "add") {
      body += "[ -x \"$V/bin/python\" ] || python3 -m venv \"$V\" || exit 1; \"$V/bin/python\" -m pip install --disable-pip-version-check -q \"" +
              name + (version.empty() ? "" : "==" + version) + "\" || exit 1; ";
      policy = {{"network", true}};
    } else if (op == "remove") {
      // and one whose venv's Python can't be asked says where the files still are, and fails
      std::string remove = R"sh(if [ -x "$V/bin/python" ] && "$V/bin/python" -m pip --version >/dev/null 2>&1; then "$V/bin/python" -m pip uninstall -y -q "{name}" || exit 1; fi
n=$(echo "{name}" | tr 'A-Z_.' 'a-z--')
for d in "$V"/lib/python*/site-packages/*.dist-info; do
  b=${d##*/}; b=${b%.dist-info}; [ -d "$d" ] && [ "$(echo "${b%-*}" | tr 'A-Z_.' 'a-z--')" = "$n" ] || continue
  left=; [ -f "$d/RECORD" ] || left=1
  [ -n "$left" ] || while IFS=, read -r f rest; do case $f in ""|..*|*.pyc|*.dist-info/*) ;; *) [ ! -e "${d%/*}/$f" ] || left=1 ;; esac; done < "$d/RECORD"
  [ -z "$left" ] || { echo "{name} still stands in $V, whose Python can't take it out: delete that folder (paperboat package doctor --fix installs the others again), then remove it again"; exit 1; }
done; )sh";
      for (auto at = remove.find("{name}"); at != std::string::npos; at = remove.find("{name}", at + name.size())) remove.replace(at, 6, name);
      body += remove;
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
  CHECK(m.label == "tiny");  // what a client shows: the name, until the manifest says it better (paperboat#164)
  const auto shown = to_json(parse_manifest("label = \"Tiny Lang\"\n" + std::string(kMinimal)));
  CHECK(shown["name"] == "tiny");
  CHECK(shown["label"] == "Tiny Lang");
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

TEST_CASE("a key a newer Paperboat added is passed over, and noted; one that limits something is refused", "[manifest]") {
  const Manifest m = parse_manifest("summary = \"Small\"\n" + std::string(kMinimal) + "\n[healthcheck]\nretries = 3\n[[examples]]\nname = \"x\"\nrun = \"y\"\n");
  CHECK(m.name == "tiny");
  CHECK(m.unknown == std::vector<std::string>{"examples", "summary", "healthcheck.retries"});
  CHECK(parse_manifest(kMinimal).unknown.empty());

  for (const char* key : {"permissions", "permisions", "network", "netwrok", "allow-network", "allow_hosts", "allowNetwork", "net-work", "mouts", "mount", "folders",
                          "sandbox", "signature", "singer", "signr", "SHA256", "lauch", "user", "requires", "paperbaot", "repo"}) {
    INFO(key);
    CHECK(decides(key));
  }
  for (const char* key : {"alias", "description", "actions", "types", "on", "keywords", "homepage", "screenshots", "colour", "tags", "order", "summary", "examples", "category", ""}) {
    INFO(key);
    CHECK_FALSE(decides(key));
  }
  const std::string base = "name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\n";
  CHECK_THROWS_WITH(parse_manifest(base + "[image]\nref='r'\n[mouts]\nonly=['work']\n"), ContainsSubstring("mouts: unknown key"));
  CHECK_THROWS_WITH(parse_manifest(base + "[image]\nref='r'\nsignr='us'\n"), ContainsSubstring("image.signr: unknown key"));
  CHECK_THROWS_WITH(parse_manifest(base + "[native]\nrequires='x'\n[imgae]\nref='r'\n"), ContainsSubstring("imgae: unknown key"));  // else it would run natively
}

TEST_CASE("a runtime's sentence and other words: plain text, and short", "[manifest]") {
  const auto with = [](const std::string& keys) { return parse_manifest(keys + std::string(kMinimal)); };
  const Manifest m = with("description = \"Rust code in notes and stations.\"\nalias = [\"rs\", \"cargo\"]\n");
  CHECK(m.odd.empty());
  CHECK(to_json(m)["description"] == "Rust code in notes and stations.");
  CHECK(to_json(m)["alias"] == nlohmann::json{"rs", "cargo"});
  CHECK(to_json(with(""))["description"] == "");
  CHECK(to_json(with(""))["alias"] == nlohmann::json::array());

  // past the limits: cut, or not counted, and never refused. Characters are counted, not bytes
  const std::string e80 = [] { std::string s; for (int i = 0; i < 80; ++i) s += "é"; return s; }();
  CHECK(with("description = \"" + e80 + "\"\n").description == e80);
  const Manifest cut = with("description = \"" + e80 + "é\"\n");
  CHECK(cut.description == e80.substr(0, 79 * 2) + "…");
  REQUIRE(cut.odd.size() == 1);
  CHECK_THAT(cut.odd[0], ContainsSubstring("description: 81 characters, and 80 are shown"));
  const Manifest many = with("alias = [\"a\", \"" + std::string(24, 'b') + "\", \"" + std::string(25, 'c') + "\", \" \", \"d\", \"e\", \"f\", \"g\", \"h\", \"i\", \"j\"]\n");
  CHECK(many.alias == std::vector<std::string>{"a", std::string(24, 'b'), "d", "e", "f", "g", "h", "i"});
  CHECK(many.odd.size() == 3);

  // what isn't text: a line break, a terminal's escape, a mark that turns the direction around
  for (const char* bad : {"a\\nb", "\\u001b[31mred", "a\\u202Eb", "a\\u200Bb", "\\u0085"}) {
    INFO(bad);
    const Manifest odd = with("description = \"" + std::string(bad) + "\"\nalias = [\"" + bad + "\", \"ok\"]\n");
    CHECK(odd.description.empty());
    CHECK(odd.alias == std::vector<std::string>{"ok"});
    CHECK(odd.odd.size() == 2);
  }
  CHECK_THROWS_WITH(with("alias = \"rs\"\n"), ContainsSubstring("alias: must be an array of strings"));
  CHECK_THROWS_WITH(with("description = 3\n"), ContainsSubstring("description: must be a string"));

  for (const char* ours : {"julia", "omc", "python"}) {
    const Manifest r = load_manifest(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / ours / "runtime.toml");
    INFO(ours);
    CHECK_FALSE(r.description.empty());
    CHECK(r.alias.size() >= 4);
    CHECK(r.odd.empty());
  }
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
  // a nightly of main is above every beta and rc of its version, below the release; each night above the last
  CHECK(compare_versions("0.7.0-nightly.202612130215.g1", "0.7.0-beta.9") > 0);
  CHECK(compare_versions("0.7.0-nightly.202612130215.g1", "0.7.0-rc1") > 0);
  CHECK(compare_versions("0.7.0-nightly.202612130215.g1", "0.7.0-rc.2") > 0);
  CHECK(compare_versions("0.7.0-rc1", "0.7.0-nightly.202612130215.g1") < 0);
  CHECK(compare_versions("0.7.0-nightly.202612130215.g1", "0.7.0") < 0);
  CHECK(compare_versions("0.7.0-nightly.202612130215.g1", "0.8.0-rc1") < 0);
  CHECK(compare_versions("0.7.0-nightly.202612140215.g0", "0.7.0-nightly.202612130215.gf") > 0);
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
  std::ofstream(dir / "off.runtime.toml") << "enabled = false\n"
                                          << std::string(kMinimal).replace(std::string(kMinimal).find("tiny"), 4, "off");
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
    CHECK(m.unknown.empty());  // no key of ours is a typo
    if (m.modes != std::vector<std::string>{"exec"}) CHECK_FALSE(m.native_requires.empty());  // the build image has none
  }
}

TEST_CASE("[cancel] keep names the runtime's own processes, which runtime.cancel never stops (#1)", "[manifest]") {
  const std::string base = "name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\n[native]\nrequires='x'\n";
  CHECK(parse_manifest(base).cancel_keep.empty());
  CHECK(parse_manifest(base + "[cancel]\nkeep=['omc']\n").cancel_keep == std::vector<std::string>{"omc"});
  CHECK_THROWS_WITH(parse_manifest(base + "[cancel]\nkill=['x']\n"), ContainsSubstring("cancel.kill: unknown key (keep)"));
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* omc = c.resolve("omc");
  REQUIRE(omc);
  CHECK(omc->cancel_keep == std::vector<std::string>{"omc"});  // omc, behind serve.pl, works in the work folder too
}

TEST_CASE("[image] cannot: omc says it can't run in rootless Docker, in one place (pb#695)", "[manifest]") {
  CHECK(parse_manifest(kMinimal).cannot_rootless_docker.empty());
  const std::string base = "name='x'\nversion='1'\nprotocol='p'\nmodes=['exec']\n[image]\nref='x:1'\n";
  CHECK(parse_manifest(base + "cannot={rootless_docker='no'}\n").cannot_rootless_docker == "no");
  CHECK_THROWS_WITH(parse_manifest(base + "cannot={docker='no'}\n"), ContainsSubstring("image.cannot.docker: unknown key (rootless_docker)"));
  CHECK_THROWS_WITH(parse_manifest(base + "cannot='no'\n"), ContainsSubstring("image.cannot"));
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* omc = c.resolve("omc");
  REQUIRE(omc);
  CHECK(omc->cannot_rootless_docker == "OpenModelica can't run in rootless Docker, which runs it as root. Use Podman, or Docker with its own daemon.");
}

TEST_CASE("the build image is an exec-only runtime, container only, and offered only once pinned (pb#300)", "[catalog]") {
  const Manifest m = load_manifest(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "wasm-build" / "runtime.toml");
  CHECK(m.name == "wasm-build");
  CHECK(m.modes == std::vector<std::string>{"exec"});
  CHECK(m.native_requires.empty());  // a module is the same bytes everywhere: built in the image only
  CHECK(m.image_ref.starts_with("ghcr.io/paperboatlab/paperboat-runtime-wasm-build:" + m.version + "-r"));
  CHECK(m.arch == std::vector<std::string>{"amd64", "arm64"});
  // listed and pulled: its published image pinned by digest, and signed by the image workflow on main
  CHECK(m.enabled);
  CHECK(m.pinned());
  CHECK(m.image_issuer == "https://token.actions.githubusercontent.com");
  const std::regex signer(m.image_signer);
  CHECK(std::regex_search("https://github.com/paperboatlab/paperboat/.github/workflows/runtime-image.yml@refs/heads/main", signer));
  CHECK_FALSE(std::regex_search("https://github.com/paperboatlab/paperboat/.github/workflows/runtime-image.yml@refs/heads/feature", signer));
  CHECK_FALSE(std::regex_search("https://github.com/someone/paperboat/.github/workflows/runtime-image.yml@refs/heads/main", signer));
  CHECK(fs::is_regular_file(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "wasm-build" / "lib" / "build-module.sh"));
  // the station read-only and the work folder, nothing else of the host's: no package volumes, no ipc, and the image's
  // own /opt/pb/build-module.sh, the one it was built and parity-tested with, never the installation's copy
  CHECK(m.mounts_only == std::vector<std::string>{"project", "work"});
}

// The signer is checked in CI for a manifest that names one, and passed over for one that doesn't
// (scripts/check_runtime_signers.py): an image of ours must not be passed over (pb#208, Julia's, Python's and omc's to come)
TEST_CASE("a shipped image of ours names its signer and issuer (pb#208)", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  int ours = 0;
  for (const Manifest& m : c.all()) {
    if (!m.image_ref.starts_with("ghcr.io/paperboatlab/")) continue;
    INFO(m.name);
    ++ours;
    CHECK_FALSE(m.image_signer.empty());
    CHECK(m.image_issuer == "https://token.actions.githubusercontent.com");  // where our workflow's signatures come from
  }
  CHECK(ours > 0);  // the build image at least
}

// The build image's build-module.sh (paperboat#452): beside the module, the web part of each toolkit it links that has
// one (the image bundles it at <SDK>/toolkits/<name>/web-dist/), in <out>/web-parts/<name>/, for `module build` to put
// in the paperboat home. Here CMake is a stand-in that writes the module and its record.
TEST_CASE("build-module.sh: the web parts of the toolkits a module links, beside it", "[manifest]") {
  const fs::path tmp = fs::temp_directory_path() / ("pb-build-module-" + std::to_string(::getpid()));
  fs::remove_all(tmp);
  const fs::path station = tmp / "station", out = tmp / "out", sdk = tmp / "sdk", bin = tmp / "bin";
  for (const auto& d : {station, out, sdk / "toolkits" / "opencv" / "web-dist", sdk / "toolkits" / "optimization", bin}) fs::create_directories(d);
  std::ofstream(station / "main.cpp") << "int main() {}\n";
  std::ofstream(sdk / "toolkits" / "opencv" / "web-dist" / "index.js") << "export function register() {}\n";
  std::ofstream(sdk / "toolkits" / "opencv" / "web-dist" / "index.css") << ".x {}\n";
  std::ofstream(bin / "cmake") << "#!/bin/sh\nif [ \"$1\" = --build ]; then echo wasm > \"$2/station.wasm\"; echo '{}' > \"$2/station.wasm.json\"; fi\n";
  fs::permissions(bin / "cmake", fs::perms::owner_all, fs::perm_options::add);
  const auto build = [&](const std::string& kits) {
    return ProcessRunner::run_sync({"sh", (fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "wasm-build" / "lib" / "build-module.sh").string(), station.string(), out.string()}, {},
                                   {{"PATH", bin.string() + ":/usr/bin:/bin"}, {"PAPERBOAT_SDK", sdk.string()}, {"WASI_SDK_PREFIX", (tmp / "wasi").string()}, {"STATION_TOOLKITS", kits}, {"TMPDIR", tmp.string()}});
  };
  auto r = build("optimization;opencv");
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::is_regular_file(out / "station.wasm"));
  CHECK(fs::is_regular_file(out / "web-parts" / "opencv" / "index.js"));
  CHECK(fs::is_regular_file(out / "web-parts" / "opencv" / "index.css"));
  CHECK_FALSE(fs::exists(out / "web-parts" / "optimization"));  // no web part
  // none linked: none
  fs::remove_all(out / "web-parts");
  r = build("");
  REQUIRE(r.ok());
  CHECK_FALSE(fs::exists(out / "web-parts"));
  fs::remove_all(tmp);
}

TEST_CASE("[mounts] only: the host folders a lease gets, all of them by default", "[manifest]") {
  CHECK(parse_manifest(kMinimal).mounts_only.empty());
  const Manifest m = parse_manifest(std::string(kMinimal) + "[mounts]\nonly = [\"project\", \"work\", \"ipc\"]\nwork = \"/out\"\n");
  CHECK(m.mounts_only == std::vector<std::string>{"project", "work", "ipc"});
  CHECK(m.mounts.at("work") == "/out");
  CHECK(m.mounts_allow("work"));
  CHECK_FALSE(m.mounts_allow("deps"));
  CHECK(parse_manifest(kMinimal).mounts_allow("deps"));
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[mounts]\nonly = [\"project\", \"home\"]\n"), ContainsSubstring("mounts.only"));
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[mounts]\nonly = \"project\"\n"), ContainsSubstring("mounts.only"));
  // a station talks to the daemon through its ipc folder
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[mounts]\nonly = [\"project\"]\n"), ContainsSubstring("ipc"));
}

TEST_CASE("[toolkits]: the optional toolkits a build image carries for station modules (pb#392)", "[manifest]") {
  CHECK(parse_manifest(kMinimal).toolkits.empty());
  const std::string a(64, 'a'), b(64, 'b');
  const Manifest m = parse_manifest(std::string(kMinimal) + "[toolkits]\noptimization = { version = \"0.1.1\", sources = \"" + a +
                                    "\" }\ncontrol = { version = \"0.3.0\", sources = \"" + b + "\", needs = [\"optimization\"] }\n");
  REQUIRE(m.toolkits.size() == 2);
  CHECK(m.toolkits.at("control").version == "0.3.0");
  CHECK(m.toolkits.at("control").sources == b);
  CHECK(m.toolkits.at("control").needs == std::vector<std::string>{"optimization"});
  CHECK(m.toolkits.at("optimization").needs.empty());
  const auto bad = [&](const std::string& t) { return std::string(kMinimal) + "[toolkits]\n" + t + "\n"; };
  CHECK_THROWS_WITH(parse_manifest(bad("control = { version = \"1\", sources = \"abc\" }")), ContainsSubstring("toolkits.control.sources"));
  CHECK_THROWS_WITH(parse_manifest(bad("control = { version = \"1\", sources = \"" + a + "\", needs = [\"optimization\"] }")),
                    ContainsSubstring("toolkits.control.needs"));
  CHECK_THROWS_WITH(parse_manifest(bad("control = { version = \"1\", sources = \"" + a + "\", from = \"x\" }")), ContainsSubstring("toolkits.control.from"));
  CHECK_THROWS_WITH(parse_manifest(bad("Control = { version = \"1\", sources = \"" + a + "\" }")), ContainsSubstring("toolkits.Control"));
  CHECK_THROWS_WITH(parse_manifest(bad("control = \"0.3.0\"")), ContainsSubstring("toolkits.control"));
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
  SECTION("rootless docker runs as its container root, which is the user: a file written in the project is theirs") {
    // --user uid:gid under rootless docker is one of the user's subordinate ids on the host: a file it writes is owned
    // by a number, not the user, and it can't write the user's folders at all
    spec.project = "/home/u/project";
    spec.policy.writable_project = true;
    const auto f = isolation_flags(spec, "docker", false, true);
    const auto user = std::ranges::find(f, std::string("--user"));
    REQUIRE(user != f.end());
    CHECK(*std::next(user) == "0:0");  // container root, named: an image's own USER would be a subordinate id
    CHECK_FALSE(has(f, "--userns=keep-id"));
    CHECK(has(f, "/home/u/project:/work/project:rw"));
    for (const char* x : {"--network=none", "--read-only", "--cap-drop=all", "no-new-privileges"}) CHECK(has(f, x));
    CHECK(has(isolation_flags(spec, "docker", false, false), "--user"));  // rootful docker: the user's own ids
    CHECK(has(isolation_flags(spec, "podman", false, true), "--userns=keep-id"));  // podman: keep-id, rootless or not
  }
  SECTION("a project on FUSE is mounted under podman's own user mapping, not keep-id") {
    spec.project = "/home/u/Cloud/Drive/hub";
    spec.project_on_fuse = true;
    const auto f = isolation_flags(spec, "podman", true);
    CHECK_FALSE(has(f, "--userns=keep-id"));
    CHECK(has(f, "/home/u/Cloud/Drive/hub:/work/project:ro"));
    CHECK(has(f, "--cap-drop=all"));
  }
  SECTION("a folder with a ':' in its path is mounted with --mount: -v would split the path there (pb#204)") {
    spec.project = "/home/u/lab: run 2";
    spec.policy.writable_project = true;
    spec.readonly_paths = {".paperboat"};
    const auto f = isolation_flags(spec, "podman", false);
    CHECK(has(f, "type=bind,src=/home/u/lab: run 2,dst=/work/project"));
    CHECK(has(f, "type=bind,src=/home/u/lab: run 2/.paperboat,dst=/work/project/.paperboat,ro"));
    CHECK(has(f, "/state/leases/L/ipc:/run/pb:rw"));  // no ':', no change
    spec.project = "/home/u/a:\"b\",c";               // --mount reads its fields as CSV
    CHECK(has(isolation_flags(spec, "docker", false), "type=bind,\"src=/home/u/a:\"\"b\"\",c\",dst=/work/project"));
    spec.project.clear();  // SELinux's label is --mount's relabel
    spec.deps = "/data: 1/deps/tiny/none";
    spec.ipc = "/data: 1/leases/L/ipc";
    const auto g = isolation_flags(spec, "podman", true);
    CHECK(has(g, "type=bind,src=/data: 1/deps/tiny/none,dst=/work/deps,relabel=shared"));
    CHECK(has(g, "type=bind,src=/data: 1/leases/L/ipc,dst=/run/pb,relabel=private"));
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
LIBS = "/work/user/libraries"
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
  spec.user = "/state/deps/user";  // the user's packages (pb#257): the user mount natively too
  CHECK(has(b->command(spec), "LIBS=/state/deps/user/libraries"));
  // a lease without that mount (a shared runtime's): an entry in it is dropped whole, never left as a path at the root
  spec.user.clear();
  const auto none = b->command(spec);
  CHECK(std::ranges::none_of(none, [](const std::string& a) { return a.starts_with("LIBS="); }));  // nothing left of it
  CHECK(has(none, "DEPOT=/state/deps/n:/state/deps/shared:"));
  Manifest two = m;
  two.env = {{"LIBS", "/work/deps/a:/work/user/x"}, {"MORE", "/work/user/x:/work/deps/b"}};
  spec.manifest = &two;
  CHECK(has(b->command(spec), "LIBS=/state/deps/n/a"));
  CHECK(has(b->command(spec), "MORE=/state/deps/n/b"));
}

// pb#257: a variable naming a container's folders (omc's library path) means nothing on the host, where the
// program's own default is right: [native] host_env leaves those to the host.
TEST_CASE("[native] host_env: natively the host's own values of those variables; in a container the manifest's", "[backend]") {
  const std::string text = R"(
name = "n"
version = "1"
protocol = "p"
modes = ["session"]
[image]
ref = "example.org/n:1"
[entry]
session = ["x"]
[env]
LIBS = "/work/deps/libs:/work/user/libs"
KEPT = "/work/deps/k"
[native]
requires = "sh"
entry.session = ["sh"]
host_env = ["LIBS"]
)";
  const Manifest m = parse_manifest(text);
  CHECK(m.native_host_env == std::vector<std::string>{"LIBS"});
  LaunchSpec spec;
  spec.manifest = &m;
  spec.mode = "session";
  spec.deps = "/state/deps/n";
  spec.user = "/state/deps/user";
  const auto native = make_native_backend(fs::temp_directory_path())->command(spec);
  CHECK(std::ranges::none_of(native, [](const std::string& a) { return a.starts_with("LIBS="); }));
  CHECK(has(native, "KEPT=/state/deps/n/k"));
  spec.name = "pb-n";
  CHECK(has(make_oci_backend("podman", "/usr/bin/podman")->command(spec), "LIBS=/work/deps/libs:/work/user/libs"));
  // a name that isn't one of [env]'s is a typo: refused
  std::string typo = text;
  typo.replace(typo.find("host_env = [\"LIBS\"]"), 19, "host_env = [\"LIB\"]");
  CHECK_THROWS_WITH(parse_manifest(typo), ContainsSubstring("native.host_env") && ContainsSubstring("LIB"));
  std::string bad = text;
  bad.replace(bad.find("host_env = [\"LIBS\"]"), 19, "host_env = \"LIBS\"");
  CHECK_THROWS_WITH(parse_manifest(bad), ContainsSubstring("native.host_env"));
}

// pb#257: omc's libraries for every folder, on its library path after the project's, which a read-only session has behind
// its own; natively, the host's own path
TEST_CASE("omc: the user's libraries after the project's on its library path; natively its own", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* m = c.resolve("omc");
  REQUIRE(m);
  REQUIRE(m->packages->user());
  CHECK(m->packages->scripts.at("user_start") == m->packages->scripts.at("start"));  // HOME is the user volume there
  CHECK(std::ranges::find(m->env, std::pair<std::string, std::string>{"OPENMODELICALIBRARY",
                                                                      "/work/deps/.openmodelica/libraries:/work/shared-deps/.openmodelica/libraries:"
                                                                      "/work/user/.openmodelica/libraries"}) != m->env.end());
  CHECK(std::ranges::find(m->native_host_env, "OPENMODELICALIBRARY") != m->native_host_env.end());
  // the last library removed: the list is empty, never a "*" (the glob that matched nothing)
  const fs::path home = fs::temp_directory_path() / ("pb-omc-list-" + std::to_string(::getpid()));
  fs::create_directories(home / ".openmodelica" / "libraries");
  std::ofstream(home / ".openmodelica" / "libraries" / "index.json") << "{}";
  const auto list = package_command(*m->packages, "list", "", "", false, true).first;
  const auto empty = ProcessRunner::run_sync(list, {}, {{"HOME", home.string()}});
  CHECK(empty.ok());
  CHECK(empty.stdout_text.find("PKG") == std::string::npos);
  fs::create_directories(home / ".openmodelica" / "libraries" / "Modelica 4.0.0");
  CHECK(ProcessRunner::run_sync(list, {}, {{"HOME", home.string()}}).stdout_text == "PKG Modelica 4.0.0\n");
  fs::remove_all(home);
}

// Pkg goes on listing a package whose folder was deleted by hand, so the list says GONE; and removing one that isn't there
// is done (Pkg.rm refuses a name its project doesn't have). Only where julia is on PATH; the environment is written by hand,
// so nothing is resolved or fetched.
TEST_CASE("julia: a package whose folder was deleted is said GONE, and removing one that isn't there is done", "[catalog]") {
  if (!ProcessRunner::run_sync({"julia", "--version"}, {}, {}, std::chrono::minutes(1)).ok()) SKIP("no julia on PATH");
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* m = c.resolve("julia");
  REQUIRE(m);
  const fs::path depot = fs::temp_directory_path() / ("pb-julia-gone-" + std::to_string(::getpid()));
  const fs::path paperboat = depot / "environments" / "paperboat", probe = depot / "dev" / "PbProbe";
  const std::string uuid = "6f9a3b1e-1c2d-4e5f-8a9b-0c1d2e3f4a5b";
  fs::remove_all(depot);
  fs::create_directories(paperboat);
  fs::create_directories(probe / "src");
  std::ofstream(paperboat / "Project.toml") << "[deps]\nPbProbe = \"" << uuid << "\"\n";
  std::ofstream(paperboat / "Manifest.toml") << "julia_version = \"1.11.9\"\nmanifest_format = \"2.0\"\n\n[[deps.PbProbe]]\npath = \"../../dev/PbProbe\"\nuuid = \""
                                             << uuid << "\"\nversion = \"0.1.0\"\n";
  std::ofstream(probe / "Project.toml") << "name = \"PbProbe\"\nuuid = \"" << uuid << "\"\nversion = \"0.1.0\"\n";
  std::ofstream(probe / "src" / "PbProbe.jl") << "module PbProbe\nend\n";
  const auto run = [&](const std::string& op, const std::string& name) {
    const auto r = ProcessRunner::run_sync(package_command(*m->packages, op, name, "", false, true).first, {},
                                           {{"JULIA_DEPOT_PATH", depot.string() + ":"}, {"JULIA_PKG_OFFLINE", "true"}, {"JULIA_PKG_SERVER", ""}, {"JULIA_PKG_PRECOMPILE_AUTO", "0"}, {"JULIA_PKG_GC_AUTO", "false"}},
                                           std::chrono::minutes(5));
    UNSCOPED_INFO(r.stdout_text << r.stderr_text);
    return r;
  };
  auto r = run("list", "");
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("PKG PbProbe 0.1.0\n"));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("GONE"));

  fs::remove_all(probe);
  r = run("list", "");
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("GONE PbProbe\n"));

  CHECK(run("remove", "PbProbe").ok());  // listed still, so it comes out
  r = run("remove", "PbProbe");          // not there any more: done all the same
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, !ContainsSubstring("PbProbe"));
  fs::remove_all(depot);
}

// Python's user scope (pb#158): one venv in Python's user volume, on every session's path after the folder's own; its
// adds pinned to what the user has, checked first by a dry run of pip that says why it can't (CONFLICT lines).
TEST_CASE("python: the user's venv on every session's path; adds checked with what the user has (pb#158)", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* m = c.resolve("python");
  REQUIRE(m);
  REQUIRE(m->packages->user());
  CHECK(std::ranges::find(m->env, std::pair<std::string, std::string>{"PAPERBOAT_USER_VENV", "/work/user/venv"}) != m->env.end());
  const auto& s = m->packages->scripts;
  CHECK(s.at("user_start").find("$PAPERBOAT_DEPS/venv") != std::string::npos);  // a user-scope lease has the user volume as deps
  CHECK(s.at("user_add").find("-c \"$V/.pb-pins\"") != std::string::npos);     // never moves what the user has
  CHECK(s.at("user_add_version").find("{name}=={version}") != std::string::npos);
  // its list is everything the venv has, a dependency too: what an add is recorded against (review of #302)
  CHECK(s.at("user_list").find("--not-required") == std::string::npos);
  CHECK(s.at("user_check_end").find("--dry-run") != std::string::npos);
  CHECK(s.at("user_check_end").find("CONFLICT") != std::string::npos);
  CHECK(s.at("user_check_end").find("exit 3") != std::string::npos);
  const auto check = check_command(*m->packages, {{"a", "", false}, {"b", "2.0", false}});
  REQUIRE(check);
  CHECK(check->first.back().find("A=\"$A a\"") != std::string::npos);
  CHECK(check->first.back().find("A=\"$A b==2.0\"") != std::string::npos);
  // a plain add for the user: user_start, then its add, then the list (no project written)
  const auto add = package_command(*m->packages, "add", "a", "", false, true);
  CHECK(add.first.back().starts_with(s.at("user_start")));
  CHECK_FALSE(add.second.contains("writable_project"));
}

// A repository URL and its commit go into Julia's script as they are (add_url, add_url_rev, pb#260): one that could
// end the string is refused before a script is made, in an add and in the check of a user's adds.
TEST_CASE("julia: a URL or commit that could leave the script's string is refused (add_url, add_url_rev)", "[catalog]") {
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest* m = c.resolve("julia");
  REQUIRE(m);
  const auto& pk = *m->packages;
  const std::string sha = "0123456789abcdef0123456789abcdef01234567";
  for (const std::string ok : {"https://github.com/paperboatlab/JulixOptim.jl.git", "https://github.com/a/b", "git@github.com:a/b.jl.git",
                               "ssh://git@example.com:22/a/b.git", "https://example.com/x%20y/~me/a+b.git",
                               "file:///work/deps/src/Tiny", "file:///home/me/repos/a_b.jl"}) {
    INFO(ok);
    const auto add = package_command(pk, "add", ok, sha, true, true).first.back();
    CHECK_THAT(add, ContainsSubstring("Pkg.add(url=\"" + ok + "\", rev=\"" + sha + "\")"));
    CHECK_NOTHROW(package_command(pk, "add", ok, "", true, true));
    CHECK(check_command(pk, {{ok, sha, true}}));
  }
  // what would end the string: a quote, a backslash, $( ) interpolation, a space, ;, a newline, a leading -
  for (const std::string bad : {"https://x.org/a\"); run(`id`); (\"", "https://x.org/$(run(`id`))", "https://x.org/a\\\"b", "https://x.org/a b",
                                "https://x.org/a;b", "https://x.org/a\nb", "-https://x.org/a", "file:///a\"b", "file:///a b", "file://relative", "file:///", "ext::sh -c id", ""}) {
    INFO(bad);
    CHECK_THROWS_WITH(package_command(pk, "add", bad, sha, true, true), ContainsSubstring("not a repository URL"));
    CHECK_THROWS_WITH(package_command(pk, "add", bad, "", true, true), ContainsSubstring("not a repository URL"));
    CHECK_THROWS(check_command(pk, {{bad, sha, true}}));
  }
  // the pinned commit: a commit or tag, never one that replaces it (", rev=\"main) or ends the string
  for (const std::string bad : {"main\", rev=\"dev", "a\"b", "$(x)", "-x", "a b", "a\\b"}) {
    INFO(bad);
    CHECK_THROWS_WITH(package_command(pk, "add", "https://github.com/a/b.git", bad, true, true), ContainsSubstring("not a commit or tag"));
    CHECK_THROWS(check_command(pk, {{"https://github.com/a/b.git", bad, true}}));
  }
  CHECK_NOTHROW(package_command(pk, "add", "https://github.com/a/b.git", "v1.2.0", true, true));
  CHECK_NOTHROW(package_command(pk, "add", "Crayons", "1.0", false, true));  // a name from General: not a URL, not checked here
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
             {"list", "", "", false}, {"add", "Pkg_1", "", false}, {"add", "Pkg_1", "1.2.3", false}, {"remove", "Pkg_1", "", false}, {"remove", "Pkg_1", "1.2.3", false}, {"add", "https://example.org/x/Tiny.jl.git", "", true}}) {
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
  CHECK(c.resolve("python")->packages->note.find("installed for you on this computer only") != std::string::npos);
  CHECK(c.resolve("python")->packages->note.find("this folder") == std::string::npos);  // for the user too (pb#158)
}

// User scope (pb#257): user_start says a runtime has one, and how its scripts start there; user_add, user_remove and
// user_list (and their _version, _url forms) replace the project's part where they are given.
TEST_CASE("[packages] user_start: the user scope's scripts, the project's parts unless user_ ones replace them", "[manifest]") {
  const std::string base = std::string(kMinimal) +
                           "[packages]\nrun = ['sh', '-c', '{script}']\nwrites_project = true\nstart = 'P; '\n"
                           "add = 'add {name}; '\nremove = 'rm {name}; '\nlist = 'ls'\n";
  const Manifest none = parse_manifest(base);
  CHECK_FALSE(none.packages->user());
  const Manifest m = parse_manifest(base + "user_start = 'U; '\nuser_list = 'ls-user'\n");
  CHECK(m.packages->user());
  const auto [cmd, policy] = package_command(*m.packages, "add", "X", "", false, true);
  CHECK(cmd == std::vector<std::string>{"sh", "-c", "U; add X; ls-user"});
  CHECK(policy == nlohmann::json{{"network", true}});  // no project to write
  CHECK(package_command(*m.packages, "list", "", "", false, true).first.back() == "U; ls-user");
  CHECK(package_command(*m.packages, "add", "X", "", false).first.back() == "P; add X; ls");  // a project's, as before
  CHECK_THROWS_WITH(parse_manifest(base + "user_add = 'x'\n"), ContainsSubstring("packages.user_start"));  // a user_ part needs it
  // Julia's: @paperboat, the shared depot's stacked environment, after the project's and before the standard library
  const Manifest julia = load_manifest(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "julia" / "runtime.toml");
  REQUIRE(julia.packages->user());
  CHECK(julia.packages->scripts.at("user_start").find(R"(Pkg.activate("paperboat"; shared=true)") != std::string::npos);
  CHECK(std::ranges::find(julia.env, std::pair<std::string, std::string>{"JULIA_LOAD_PATH", "@:@paperboat:@v#.#:@stdlib"}) != julia.env.end());
}

// A made package (paperboat#259, P7.3): `make` names the file endings a runtime takes into its kind's add-ons, and
// add_path installs one from a folder (a user-scope lease's read-only source, $PAPERBOAT_SOURCE), named {name} at {version}.
TEST_CASE("[packages] make and add_path: the files a runtime takes, installed from a folder", "[manifest]") {
  const std::string base = std::string(kMinimal) +
                           "[packages]\nrun = ['sh', '-c', '{script}']\nstart = 'P; '\nuser_start = 'U; '\n"
                           "add = 'add {name}; '\nremove = 'rm {name}; '\nlist = 'ls'\n";
  CHECK(parse_manifest(base).packages->make.empty());
  const Manifest m = parse_manifest(base + "make = ['.x']\nadd_path = 'from {name} {version}; '\n");
  CHECK(m.packages->make == std::vector<std::string>{".x"});
  const auto [cmd, policy] = package_command(*m.packages, "add", "N", "0.1.0", false, true, true);
  CHECK(cmd == std::vector<std::string>{"sh", "-c", "U; from N 0.1.0; ls"});
  CHECK(policy == nlohmann::json{{"network", true}});
  CHECK(package_command(*m.packages, "add", "N", "", false, true).first.back() == "U; add N; ls");  // by name, as before
  CHECK_THROWS_WITH(parse_manifest(base + "make = ['.x']\n"), ContainsSubstring("packages.add_path"));  // takes files: installs them
  CHECK_THROWS_WITH(parse_manifest(base + "make = ['x']\nadd_path = 'p'\n"), ContainsSubstring("packages.make"));  // an ending: ".x"
  CHECK_THROWS_WITH(package_command(*parse_manifest(base).packages, "add", "N", "", false, true, true), ContainsSubstring("from a folder"));
  // the shipped ones: Julia takes .jl, omc .mo
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  CHECK(c.resolve("julia")->packages->make == std::vector<std::string>{".jl"});
  CHECK(c.resolve("omc")->packages->make == std::vector<std::string>{".mo"});
  for (const char* r : {"julia", "omc"}) CHECK(c.resolve(r)->packages->scripts.contains("add_path"));
}

// The RFC's check (§7, the owner 2026-12-05): before anything goes into the user scope, the adds run on a scratch copy
// (user_check switches to it), so a conflict changes nothing.
TEST_CASE("[packages] user_check: the adds on a scratch copy first", "[manifest]") {
  const std::string base = std::string(kMinimal) +
                           "[packages]\nrun = ['sh', '-c', '{script}']\nstart = 'P; '\nuser_start = 'U; '\n"
                           "add = 'add {name}; '\nadd_version = 'addv {name} {version}; '\nremove = 'rm {name}; '\nlist = 'ls'\n";
  const Manifest none = parse_manifest(base);
  CHECK_FALSE(check_command(*none.packages, {{"X", "", false}}));  // nothing to check with
  CHECK(package_command(*none.packages, "list", "", "", false).first.back() == "P; ls");
  const Manifest m = parse_manifest(base + "user_check = 'SCRATCH; '\nuser_check_end = 'END'\n");
  const auto check = check_command(*m.packages, {{"X", "", false}, {"Y", "1.2", false}});
  REQUIRE(check);
  CHECK(check->first == std::vector<std::string>{"sh", "-c", "U; SCRATCH; add X; addv Y 1.2; END"});
  CHECK(check->second == nlohmann::json{{"network", true}});
  CHECK(package_command(*m.packages, "add", "X", "", false, true).first.back() == "U; add X; ls");
  // user scope only (the owner, 2026-12-06): nothing is shadowed by a project's own any more
  CHECK_THROWS_WITH(parse_manifest(base + "shadows = 'SH; '\n"), ContainsSubstring("packages.shadows"));
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[packages]\nrun = ['sh']\nadd = 'a'\nremove = 'r'\nlist = 'l'\nuser_check = 'x'\n"),
                    ContainsSubstring("packages.user_start"));
  // one opens what the other closes (Julia's try … catch): never one alone
  CHECK_THROWS_WITH(parse_manifest(base + "user_check = 'S; '\n"), ContainsSubstring("packages.user_check_end"));
  CHECK_THROWS_WITH(parse_manifest(base + "user_check_end = 'E'\n"), ContainsSubstring("packages.user_check"));
  // the shipped ones: Julia resolves on a copy of @paperboat, beside it, so a made package's relative path resolves (#402)
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const auto& julia = *c.resolve("julia")->packages;
  CHECK(julia.scripts.at("user_start").find("mktempdir(e)") != std::string::npos);
  CHECK(julia.scripts.at("user_check").find("pb_copy()") != std::string::npos);
  CHECK(julia.scripts.at("user_check_end").find("CONFLICT") != std::string::npos);  // Pkg's words, not its stack
  CHECK(julia.scripts.at("user_check").find("JULIA_PKG_PRECOMPILE_AUTO") != std::string::npos);  // a resolve: the real add precompiles
}

// A change for every folder that is killed half way changes nothing where the runtime makes it on a copy: user_change
// before its part, user_change_end after it.
TEST_CASE("[packages] user_change: an add or remove for the user goes between its start and its end", "[manifest]") {
  const std::string base = std::string(kMinimal) +
                           "[packages]\nrun = ['sh', '-c', '{script}']\nstart = 'P; '\nuser_start = 'U; '\n"
                           "add = 'add {name}; '\nremove = 'rm {name}; '\nlist = 'ls'\n";
  const std::string check = "user_check = 'SCRATCH; '\nuser_check_end = 'END'\n";
  const Manifest m = parse_manifest(base + check + "user_change = 'COPY; '\nuser_change_end = 'SWAP; '\n");
  const auto script = [](const Manifest& of, const char* op, bool user = true) { return package_command(*of.packages, op, "X", "", false, user).first.back(); };
  CHECK(script(m, "add") == "U; COPY; add X; SWAP; ls");
  CHECK(script(m, "remove") == "U; COPY; rm X; SWAP; ls");
  CHECK(script(m, "mend") == "U; COPY; SWAP; ls");  // nothing but what the copy leaves out
  CHECK(script(m, "list") == "U; ls");
  CHECK(script(m, "add", false) == "P; add X; ls");
  CHECK(check_command(*m.packages, {{"X", "", false}})->first.back() == "U; SCRATCH; add X; END");
  CHECK_THROWS_WITH(parse_manifest(base + "user_change = 'C; '\n"), ContainsSubstring("packages.user_change_end"));
  CHECK_THROWS_WITH(parse_manifest(base + "user_change_end = 'C; '\n"), ContainsSubstring("packages.user_change"));
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  CHECK(c.resolve("julia")->packages->scripts.contains("user_change"));
}

TEST_CASE("[precompile]: what builds the runtime's own image, with the entries' program and flags", "[manifest][precompile]") {
  CHECK(parse_manifest(kMinimal).precompile.empty());
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[precompile]\n"), ContainsSubstring("precompile.run"));
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[precompile]\nrun = ['x']\nwhen = 1\n"), ContainsSubstring("precompile.when"));
  // an image made with other flags isn't loaded: Julia's is made by the julia and the flags its sessions and stations run
  // with, natively and in the container (the thread count isn't part of an image)
  Catalog c;
  c.add_dir(PAPERBOAT_SOURCE_RUNTIMES);
  const Manifest& julia = *c.resolve("julia");
  const auto program = [](const std::vector<std::string>& argv) {
    std::vector<std::string> out;
    for (const auto& a : argv) {
      if (!a.starts_with("--threads=")) out.push_back(a);
      if (a == "{lib}/serve.jl") break;
    }
    return out;
  };
  REQUIRE(julia.precompile.size() == 5);
  for (const auto* entry : {&julia.entry, &julia.native_entry})
    for (const char* mode : {"session", "station"}) CHECK(program(entry->at(mode)) == program(julia.precompile));
}

TEST_CASE("[deps] shared: one package volume for every project; off by default", "[manifest]") {
  CHECK_FALSE(parse_manifest(kMinimal).deps_shared);
  CHECK(parse_manifest(std::string(kMinimal) + "[deps]\nshared = true\n").deps_shared);
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[deps]\nshared = 'yes'\n"), ContainsSubstring("deps.shared"));
  CHECK_THROWS_WITH(parse_manifest(std::string(kMinimal) + "[deps]\nmode = 1\n"), ContainsSubstring("deps.mode"));
  // the Julia runtime's: shared, as ~/.julia is
  CHECK(load_manifest(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "julia" / "runtime.toml").deps_shared);
}

// natively the host's own interpreter runs: its version as it says it, not the one the manifest pins (QA on a Mac)
TEST_CASE("native: the version that runs is the host's interpreter's", "[manifest]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-native-version-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const fs::path python = dir / "python3";
  std::ofstream(python) << "#!/bin/sh\necho 'Python 3.9.6'\n";
  fs::permissions(python, fs::perms::owner_all);
  Manifest m = parse_manifest(R"(
name = "python"
version = "3.12"
protocol = "p"
modes = ["session"]
[native]
requires = "python3"
entry.session = ["python3"]
)");
  m.native_requires = python.string();
  auto b = make_native_backend(dir);
  CHECK(b->host_version(m) == "3.9.6");
  m.native_requires = (dir / "nowhere").string();
  CHECK(b->host_version(m).empty());
  fs::remove_all(dir);
}

// [native] cannot: what to say where the program can't be installed (omc on a Mac)
TEST_CASE("native: cannot says by system what to say instead of install", "[manifest]") {
  const auto with = [](const std::string& cannot) {
    return parse_manifest(
        "name = \"omc\"\nversion = \"1\"\nprotocol = \"p\"\nmodes = [\"session\"]\n[native]\nrequires = \"omc\"\n"
        "entry.session = [\"omc\"]\n" +
        cannot);
  };
  CHECK(with("cannot = { macos = \"OpenModelica can't run on a Mac yet\" }").native_cannot.at("macos") == "OpenModelica can't run on a Mac yet");
  CHECK(with("").native_cannot.empty());
  CHECK_THROWS_WITH(with("cannot = { beos = \"no\" }"), Catch::Matchers::ContainsSubstring("not a system"));
  CHECK_THROWS_WITH(with("cannot = \"no\""), Catch::Matchers::ContainsSubstring("a table"));
  // the shipped omc says it for a Mac
  CHECK(load_manifest(PAPERBOAT_SOURCE_RUNTIMES "/omc/runtime.toml").native_cannot.count("macos") == 1);
}

#ifndef _WIN32
// docker's `ps --format '{{json .}}'` has no ExitCode, only "Status": "Exited (N) …": every exec lease on docker ended
// failed with -1, so `package add` always failed there (pb#627). podman's json has ExitCode.
TEST_CASE("oci: docker's exit code is read from its Status", "[manifest]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-docker-ps-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const fs::path docker = dir / "docker";
  std::ofstream(docker) << "#!/bin/sh\n[ \"$1\" = ps ] || exit 1\n"
                           "echo '{\"Names\":\"pb-ok\",\"State\":\"exited\",\"Status\":\"Exited (0) 5 seconds ago\",\"Labels\":\"paperboat.daemon=d\"}'\n"
                           "echo '{\"Names\":\"pb-bad\",\"State\":\"exited\",\"Status\":\"Exited (3) 1 second ago\",\"Labels\":\"paperboat.daemon=d\"}'\n"
                           "echo '{\"Names\":\"pb-odd\",\"State\":\"exited\",\"Status\":\"Exited a while ago\",\"Labels\":\"paperboat.daemon=d\"}'\n"
                           "echo '{\"Names\":\"pb-up\",\"State\":\"running\",\"Status\":\"Up 2 minutes\",\"Labels\":\"paperboat.daemon=d\"}'\n";
  fs::permissions(docker, fs::perms::owner_all);
  const auto listed = make_oci_backend("docker", docker.string())->list();
  REQUIRE(listed);
  std::map<std::string, Instance> by;
  for (const auto& i : *listed) by[i.name] = i;
  REQUIRE(by.size() == 4);
  CHECK(by["pb-ok"].state == "exited");
  CHECK(by["pb-ok"].exit_code == 0);
  CHECK(by["pb-bad"].exit_code == 3);
  CHECK(by["pb-odd"].exit_code == -1);  // a Status it can't read stays a failure, never 0
  CHECK(by["pb-up"].state == "running");
  CHECK(by["pb-up"].exit_code == -1);  // still running: none yet
  fs::remove_all(dir);
}

// docker's rm has no -t (podman's --time): `docker rm -f -t 2` failed with "unknown shorthand flag", so on docker no lease's
// container was ever removed, neither when its lease ended nor by the cleaner and the reap (pb#657).
TEST_CASE("oci: docker removes a lease's container (its rm has no -t)", "[manifest]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-docker-rm-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const fs::path docker = dir / "docker", calls = dir / "calls";
  // a stand-in docker: it logs its arguments, and its rm refuses -t as docker's does
  std::ofstream(docker) << "#!/bin/sh\necho \"$*\" >> '" << calls.string() << "'\n"
                        << "if [ \"$1\" = rm ]; then\n"
                        << "  for a in \"$@\"; do [ \"$a\" = -t ] && { echo \"unknown shorthand flag: 't' in -t\" >&2; exit 125; }; done\n"
                        << "  touch '" << (dir / "removed").string() << "'\nfi\nexit 0\n";
  fs::permissions(docker, fs::perms::owner_all);
  const auto read_calls = [&] {
    std::ifstream in(calls);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const auto b = make_oci_backend("docker", docker.string());
  CHECK(b->stop("pb-lease"));
  CHECK(fs::exists(dir / "removed"));
  CHECK(read_calls() == "stop -t 2 pb-lease\nrm -f pb-lease\n");  // the runtime still gets its 2 s, from docker stop

  fs::remove(dir / "removed");
  Instance i;
  i.name = "pb-left";
  const auto cmd = b->remove_command(i);  // what the cleaner and the reap run
  CHECK(ProcessRunner::run_sync(cmd, {}, {}, std::chrono::seconds(10)).ok());
  CHECK(fs::exists(dir / "removed"));

  // podman's rm takes -t, as before
  const auto podman = make_oci_backend("podman", "/usr/bin/podman")->remove_command(i);
  CHECK(podman == std::vector<std::string>{"/usr/bin/podman", "rm", "-f", "-t", "1", "pb-left"});
  fs::remove_all(dir);
}

TEST_CASE("oci: an engine whose run hangs is said in short, and the log has the command", "[manifest]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-run-hangs-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const fs::path podman = dir / "podman";
  // a stand-in podman: its run says nothing and does not end
  std::ofstream(podman) << "#!/bin/sh\nif [ \"$1\" = run ]; then exec sleep 30; fi\nexit 0\n";
  fs::permissions(podman, fs::perms::owner_all);
  const Manifest m = load_manifest(fs::path(PAPERBOAT_SOURCE_RUNTIMES) / "julia" / "runtime.toml");
  LaunchSpec spec;
  spec.manifest = &m;
  spec.mode = "exec";
  spec.command = {"julia", "-e", "println(1 + 1)"};
  spec.name = "pb-hangs";
  spec.project = dir / "a hub";
  const auto b = make_oci_backend("podman", podman.string(), false, false, std::chrono::seconds(1));
  std::string said;
  std::ostringstream log;
  auto* const was = std::cerr.rdbuf(log.rdbuf());
  try {
    b->start(spec);
  } catch (const std::exception& e) {
    said = e.what();
  }
  std::cerr.rdbuf(was);
  CHECK(said == "podman could not start " + m.id() + ": it didn't answer in 1 second. paperboatd's log has the command.");
  CHECK(said.find(dir.string()) == std::string::npos);
  const std::string line = log.str();
  INFO(line);
  CHECK(line.starts_with("paperboatd: podman could not start " + m.id() + ": it didn't answer in 1 second to: " +
                         podman.string() + " run -d --init --name pb-hangs "));
  CHECK_THAT(line, ContainsSubstring("'" + spec.project.string() + ":"));  // quoted: it has a space
  CHECK(line.ends_with(" julia -e 'println(1 + 1)'\n"));
  fs::remove_all(dir);
}
#endif
