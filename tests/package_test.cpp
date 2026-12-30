#include "paperboat/package.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdlib>
#include <string>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::string kData = PAPERBOAT_SOURCE_DIR "/tests/data/packages/";

// A minimal package with one add-on whose fields `addon` replaces.
std::string with_addon(const std::string& addon, const std::string& package_extra = "") {
  return "paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n" + package_extra +
         "\n[[addon]]\n" + addon + "\n";
}
const std::string kGit = R"(source = { git = "https://example.org/x.git", commit = "0123456789abcdef0123456789abcdef01234567" })";

void fails(const std::string& toml, const std::string& says) {
  INFO(toml);
  REQUIRE_THROWS_WITH(parse_package(toml), ContainsSubstring(says));
}

}  // namespace

TEST_CASE("package: the RFC's optimization example", "[package]") {
  const PackageManifest p = load_package(kData + "optimization/paperboat-package.toml");
  CHECK(p.name == "optimization");
  CHECK(p.version == "0.2.0");
  CHECK(p.paperboat == ">=0.2.0");
  CHECK(p.publisher == "paperboatlab");
  CHECK_FALSE(p.paid());
  REQUIRE(p.addons.size() == 2);
  CHECK(p.addons[0].kind == "julia-package");
  CHECK(p.addons[0].source.type == "git");
  CHECK(p.addons[0].source.commit == "0123456789abcdef0123456789abcdef01234567");
  CHECK(p.addons[1].kind == "toolkit");
  CHECK(p.addons[1].provides == std::vector<std::string>{"lp", "nlp", "qp"});
  const auto j = to_json(p);
  CHECK(j["addons"][1]["source"]["tag"] == "v0.1.1");
  CHECK(j["paid"] == false);
}

TEST_CASE("package: the RFC's patio example, with its inactive paid fields", "[package]") {
  const PackageManifest p = load_package(kData + "patio/paperboat-package.toml");
  CHECK(p.dependencies.at("optimization") == "^0.2.0");
  CHECK(p.paid());
  CHECK(p.entitlement == std::vector<std::string>{"paperboatlab/patio-pro"});
  CHECK(p.editions == std::vector<std::string>{"community", "pro"});
  REQUIRE(p.addons.size() == 4);
  CHECK(p.addons[0].source.type == "url");
  CHECK(p.addons[1].source.type == "path");
  CHECK(p.addons[2].source.type == "registry");
  CHECK(p.addons[2].optional);
  CHECK(p.addons[3].source.type == "store");
  CHECK(p.addons[3].edition == "pro");
  CHECK(p.addons[3].source.platforms == std::vector<std::string>{"linux-x86_64"});
}

TEST_CASE("package: format 2, which an index's entry that asks for 0.20.0 has, reads as format 1 does", "[package]") {
  const PackageManifest p = parse_package("paperboat-package = 2\n[package]\nname = \"p\"\nversion = \"1.0.0\"\npaperboat = \">=0.20.0\"\n");
  CHECK(p.format == 2);
  CHECK(p.paperboat == ">=0.20.0");
}

TEST_CASE("package: kinds are opaque, so any kind a handler declares reads", "[package]") {
  const PackageManifest p = parse_package(with_addon("kind = \"some-future.kind\"\nname = \"x\"\n" + kGit));
  CHECK(p.addons[0].kind == "some-future.kind");
}

TEST_CASE("package: a bundle may have no add-ons, only dependencies", "[package]") {
  const PackageManifest p = parse_package("paperboat-package = 1\n[package]\nname = \"b\"\nversion = \"1.0.0\"\n[dependencies]\na = \"^1.0.0\"\n");
  CHECK(p.addons.empty());
  CHECK(p.dependencies.size() == 1);
}

TEST_CASE("package: what it refuses, and says why", "[package]") {
  fails("[package]\nname = \"p\"\nversion = \"1.0.0\"\n", "paperboat-package: missing");
  fails("paperboat-package = 3\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n", "format 3");
  fails("paperboat-package = 0\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n", "format 0");
  fails("paperboat-package = 1\n[package]\nname = \"P q\"\nversion = \"1.0.0\"\n", "package.name");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"latest\"\n", "package.version");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0\"\npaperboat = \"newest\"\n", "package.paperboat");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0\"\npaperbaot = \">=9.0.0\"\n", "package.paperbaot: unknown");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n[permissions]\nnetwork = false\n", "permissions: unknown");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n[dependencies]\nq = \"soon\"\n", "dependencies.q");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n[dependencies]\np = \"^1.0.0\"\n", "itself");
  fails(with_addon("name = \"x\"\n" + kGit), "addon[0].kind: missing");
  fails(with_addon("kind = \"a b\"\nname = \"x\"\n" + kGit), "addon[0].kind");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\n"), "addon[0].source: missing");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { git = \"https://example.org/x.git\", tag = \"v1.0.0\" }"),
        "addon[0].source.commit: missing");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { git = \"https://example.org/x.git\", commit = \"main\" }"),
        "addon[0].source.commit");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { url = \"https://example.org/x.tar.gz\" }"), "addon[0].source.sha256: missing");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { path = \"../outside\" }"), "addon[0].source.path");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { path = \"/etc\" }"), "addon[0].source.path");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { path = \"a\", url = \"https://example.org/x\" }"), "only one of");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { registry = \"General\" }"), "addon[0].source.version: missing");
  // review of pb#265: a registry source is pinned to one version, never "latest" or a range
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { registry = \"General\", version = \"latest\" }"), "addon[0].source.version");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { registry = \"General\", version = \"^1.0.0\" }"), "addon[0].source.version");
  // a package's version names folders (<home>/packages/src/<name>/<version>): strictly a version, nothing else
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0/../../etc\"\n", "package.version");
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \"1.0.0 \"\n", "package.version");
  // review of pb#265, for P2 (pb#254): [package] of the wrong type says so; editions are unique
  fails("paperboat-package = 1\npackage = \"p\"\n", "package: must be a table");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit, "editions = [\"pro\", \"pro\"]\n"), "package.editions: 'pro' is listed twice");
  // a git source can't smuggle options into ssh, and a published package never points at someone's disk
  for (const char* url : {"ssh://-oProxyCommand=touch%20x/r", "-oProxyCommand=x@host:r", "git@-oProxyCommand=x:r", "git@host:-r",
                          "file:///etc", "ext::sh -c x", "https://-host/r",
                          // review of pb#268: a user before an option-like host, an option as the port (defence in depth)
                          "ssh://a@-oProxyCommand=x/r", "ssh://host:-oX/r", "https://u@-h/r", "ssh://a@b@-h/r"})
    fails(with_addon(std::string("kind = \"toolkit\"\nname = \"x\"\nsource = { git = \"") + url +
                     "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }"),
          "addon[0].source.git");
  // a foreign registry's own version scheme is a pin (PyPI 2024.2, 1.0rc1, 1!2.0; OpenModelica 4.0.0+maint.om); a word
  // or a range is not
  for (const char* v : {"latest", "*", ">=1.0", "1.0, <2", "1.0 2.0", "", "~1.0", "^1.0"})
    fails(with_addon(std::string("kind = \"toolkit\"\nname = \"x\"\nsource = { registry = \"PyPI\", version = \"") + v + "\" }"),
          "addon[0].source.version");
  for (const char* v : {"2024.2", "1.0rc1", "1!2.0", "4.0.0+maint.om", "0.9.0"})
    CHECK_NOTHROW(parse_package(with_addon(std::string("kind = \"toolkit\"\nname = \"x\"\nsource = { registry = \"PyPI\", version = \"") + v + "\" }")));
  for (const char* url : {"https://github.com/a/b.git", "ssh://git@github.com/a/b.git", "git@github.com:a/b.git", "git://example.org/b.git",
                          "ssh://git@github.com:22/a/b.git", "https://gitlab.example.org:8443/g/p.git"})
    CHECK_NOTHROW(parse_package(with_addon(std::string("kind = \"toolkit\"\nname = \"x\"\nsource = { git = \"") + url +
                                           "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }")));
  // a format number that overflows an int is not 1
  fails("paperboat-package = 4294967297\n[package]\nname = \"p\"\nversion = \"1.0.0\"\n", "format 4294967297");
  // a TOML error says where
  fails("paperboat-package = 1\n[package]\nname = \"p\"\nversion = \n", "line 4");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { git = \"https://example.org/x.git\", commit = \"0123456789abcdef0123456789abcdef01234567\", branch = \"main\" }"),
        "addon[0].source.branch: unknown");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nhost = \"soon\"\n" + kGit), "addon[0].host");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nscript = \"rm -rf ~\"\n" + kGit), "addon[0].script: unknown");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nedition = \"pro\"\n" + kGit), "addon[0].edition");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { store = \"https://store.example\", artifact = \"sha256:" + std::string(64, 'a') + "\" }"),
        "entitlement");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit, "entitlement = \"no-slash\"\n"), "package.entitlement");
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit) + "[[addon]]\nkind = \"toolkit\"\nname = \"x\"\n" + kGit,
        "addon[1]: toolkit x is listed twice");
}

TEST_CASE("package: other words for it and for each add-on, plain text and short", "[package]") {
  const PackageManifest p = parse_package(with_addon("kind = \"toolkit\"\nname = \"x\"\nalias = [\"tracking\"]\n" + kGit, "alias = [\"solver\", \"" + std::string(25, 'x') + "\"]\n"));
  CHECK(p.alias == std::vector<std::string>{"solver"});
  CHECK(p.addons[0].alias == std::vector<std::string>{"tracking"});
  REQUIRE(p.odd.size() == 1);
  CHECK_THAT(p.odd[0], ContainsSubstring("package.alias: 'xxx") && ContainsSubstring("longer than 24 characters"));
  CHECK(to_json(p)["alias"] == nlohmann::json{"solver"});
  CHECK(to_json(p)["addons"][0]["alias"] == nlohmann::json{"tracking"});
  fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nalias = \"tracking\"\n" + kGit), "addon[0].alias: must be a list of strings");
}

TEST_CASE("package: the words of a block, beside the list of an add-on's blocks", "[package]") {
  const std::string toolkit = "kind = \"toolkit\"\nname = \"x\"\nprovides = [\"kalman\", \"pid\"]\n" + kGit + "\n";
  const auto block = [](const std::string& rest) { return "[[addon.blocks]]\n" + rest; };
  const PackageManifest p = parse_package(with_addon(toolkit + block("type = \"kalman\"\nlabel = \"Kalman filter\"\ndescription = \"Estimates a state.\"\nalias = [\"observer\", \"<b>" + std::string(25, 'x') + "\"]\ncolour = \"red\"\n") +
                                                     block("type = \"kalman\"\nlabel = \"Again\"\n") + block("type = \"lqr\"\nlabel = \"Of another one\"\n")));
  REQUIRE(p.addons.size() == 1);
  REQUIRE(p.addons[0].blocks.size() == 1);  // its first words, and only of a block it provides
  CHECK(p.addons[0].blocks[0].type == "kalman");
  CHECK(p.addons[0].blocks[0].label == "Kalman filter");
  CHECK(p.addons[0].blocks[0].description == "Estimates a state.");
  CHECK(p.addons[0].blocks[0].alias == std::vector<std::string>{"observer"});
  CHECK(p.unknown == std::vector<std::string>{"addon[0].blocks[0].colour"});
  REQUIRE(p.odd.size() == 3);
  CHECK_THAT(p.odd[0], ContainsSubstring("addon[0].blocks[0].alias: '<b>") && ContainsSubstring("longer than 24 characters"));
  CHECK(p.odd[1] == "addon[0].blocks[1].type: 'kalman' has its words already: it doesn't count");
  CHECK(p.odd[2] == "addon[0].blocks[2].type: 'lqr' isn't in this add-on's provides: it doesn't count");
  const nlohmann::json said = to_json(p)["addons"][0];
  REQUIRE(said["blocks"].size() == 1);
  CHECK(said["blocks"][0]["type"] == "kalman");
  CHECK(said["blocks"][0]["alias"] == nlohmann::json::array({"observer"}));
  CHECK_FALSE(to_json(parse_package(with_addon(toolkit)))["addons"][0].contains("blocks"));

  fails(with_addon(toolkit + "blocks = [\"kalman\"]\n"), "addon[0].blocks[0]: must be a table");
  fails(with_addon(toolkit + "blocks = \"kalman\"\n"), "addon[0].blocks: must be a list");
  fails(with_addon(toolkit + block("label = \"Kalman filter\"\n")), "addon[0].blocks[0].type: missing");
  fails(with_addon(toolkit + block("type = \"kalman\"\nalias = \"observer\"\n")), "addon[0].blocks[0].alias: must be a list of strings");
}

TEST_CASE("package: a key a newer Paperboat added is passed over, and noted", "[package]") {
  const PackageManifest p = parse_package("summary = \"x\"\n" + with_addon("kind = \"toolkit\"\nname = \"x\"\ncolours = [\"y\"]\n" + kGit, "keywords = [\"z\"]\n"));
  CHECK(p.unknown == std::vector<std::string>{"summary", "package.keywords", "addon[0].colours"});
  CHECK(p.addons[0].name == "x");
  CHECK(parse_package(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit)).unknown.empty());
}

// simplicial#412: an add-on's prebuilt plugin (a toolkit's <name>.plugin.wasm), the same bytes on every platform,
// pinned by its sha256: paperboat fetches and checks it, and gives it to the app that installs the add-on.
TEST_CASE("package: an add-on's plugin, an https URL and its sha256 (simplicial#412)", "[package]") {
  const std::string sha(64, 'a');
  const PackageManifest p = parse_package(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit +
                                                     "\nplugin = { url = \"https://example.org/x.plugin.wasm\", sha256 = \"" + sha + "\" }"));
  REQUIRE(p.addons.size() == 1);
  CHECK(p.addons[0].plugin.url == "https://example.org/x.plugin.wasm");
  CHECK(p.addons[0].plugin.sha256 == sha);
  CHECK(to_json(p)["addons"][0]["plugin"]["sha256"] == sha);
  CHECK(parse_package(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit)).addons[0].plugin.url.empty());
  CHECK_FALSE(to_json(parse_package(with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit)))["addons"][0].contains("plugin"));
  const auto with_plugin = [&](const std::string& plugin) { return with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit + "\nplugin = " + plugin); };
  fails(with_plugin("\"https://example.org/x.plugin.wasm\""), "addon[0].plugin");
  fails(with_plugin("{ url = \"https://example.org/x.plugin.wasm\" }"), "addon[0].plugin.sha256: missing");
  fails(with_plugin("{ sha256 = \"" + sha + "\" }"), "addon[0].plugin.url: missing");
  fails(with_plugin("{ url = \"http://example.org/x.plugin.wasm\", sha256 = \"" + sha + "\" }"), "addon[0].plugin.url");
  fails(with_plugin("{ url = \"https://example.org/x.plugin.wasm\", sha256 = \"" + std::string(64, 'A') + "\" }"), "addon[0].plugin.sha256");
  fails(with_plugin("{ url = \"https://example.org/x.plugin.wasm\", sha256 = \"" + sha + "\", size = 3 }"), "addon[0].plugin.size: unknown");
}

TEST_CASE("package: its own icon, a square SVG or PNG inside the package (RFC §4, pb#258)", "[package]") {
  const std::string kit = "kind = \"toolkit\"\nname = \"k\"\n" + kGit;
  CHECK(parse_package(with_addon(kit, "icon = \"icon.svg\"\n")).icon == "icon.svg");
  CHECK(parse_package(with_addon(kit, "icon = \"art/icon.png\"\n")).icon == "art/icon.png");
  CHECK(parse_package(with_addon(kit)).icon.empty());  // none: the generic package icon
  CHECK(to_json(parse_package(with_addon(kit, "icon = \"icon.svg\"\n")))["icon"] == "icon.svg");
  fails(with_addon(kit, "icon = \"/etc/icon.svg\"\n"), "package.icon");
  fails(with_addon(kit, "icon = \"../icon.svg\"\n"), "package.icon");
  fails(with_addon(kit, "icon = \"icon.gif\"\n"), "package.icon");
  fails(with_addon(kit, "icon = \"https://example.org/icon.svg\"\n"), "package.icon");
}

// pb#415 (the PM, 2026-12-15): a url or store source names the machines it is built for; a url source that names none
// is Linux x86_64's; a git, path or registry source is built or resolved on the machine. An add-on's source may be a
// list of builds; the one for this machine ($PAPERBOAT_TEST_PLATFORM here) is its source.
TEST_CASE("package: builds per platform, and the one for this machine (pb#415)", "[package]") {
  const std::string sha(64, 'a'), sha2(64, 'b');
  const auto url = [](const std::string& file, const std::string& hash, const std::string& platforms) {
    return "{ url = \"https://example.org/" + file + "\", sha256 = \"" + hash + "\"" + (platforms.empty() ? "" : ", platforms = " + platforms) + " }";
  };
  const auto app = [](const std::string& source) { return with_addon("kind = \"app\"\nname = \"x\"\nsource = " + source); };
  const std::string both = app("[" + url("x-linux.tar.gz", sha, R"(["linux-x86_64", "linux-aarch64"])") + ", " + url("x-mac.tar.gz", sha2, R"(["darwin-arm64"])") + "]");
  const auto on = [](const std::string& platform, const std::string& toml) {
    ::setenv("PAPERBOAT_TEST_PLATFORM", platform.c_str(), 1);
    const PackageManifest p = parse_package(toml);
    ::unsetenv("PAPERBOAT_TEST_PLATFORM");
    return p;
  };

  SECTION("a list: this machine's build is its source; aarch64 is read as arm64") {
    const PackageManifest mac = on("darwin-arm64", both);
    REQUIRE(mac.addons[0].sources.size() == 2);
    CHECK(mac.addons[0].built_here);
    CHECK(mac.addons[0].source.url == "https://example.org/x-mac.tar.gz");
    const PackageManifest arm = on("linux-arm64", both);
    CHECK(arm.addons[0].source.url == "https://example.org/x-linux.tar.gz");
    CHECK(arm.addons[0].source.platforms == std::vector<std::string>{"linux-x86_64", "linux-arm64"});
    const PackageManifest intel_mac = on("darwin-x86_64", both);
    CHECK_FALSE(intel_mac.addons[0].built_here);
    const auto j = to_json(intel_mac)["addons"][0];
    CHECK(j["built_here"] == false);
    CHECK(j["sources"].size() == 2);
    CHECK(j["sources"][0]["platforms"] == nlohmann::json{"linux-x86_64", "linux-arm64"});
  }
  SECTION("a url source that names none is Linux x86_64's; any is every machine; git serves every machine") {
    CHECK(on("linux-x86_64", app(url("x.tar.gz", sha, ""))).addons[0].built_here);
    CHECK_FALSE(on("darwin-arm64", app(url("x.tar.gz", sha, ""))).addons[0].built_here);
    CHECK_FALSE(on("linux-arm64", app(url("x.tar.gz", sha, ""))).addons[0].built_here);
    CHECK(on("darwin-arm64", app(url("x.tar.gz", sha, R"(["any"])"))).addons[0].built_here);
    CHECK(on("darwin-arm64", with_addon("kind = \"toolkit\"\nname = \"x\"\n" + kGit)).addons[0].built_here);
    CHECK(on("darwin-arm64", with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { path = \"kit\" }")).addons[0].built_here);
    CHECK(platforms_of(on("darwin-arm64", app(url("x.tar.gz", sha, ""))).addons[0].source) == std::vector<std::string>{"linux-x86_64"});
  }
  SECTION("what it refuses") {
    fails(app(url("x.tar.gz", sha, R"(["macos"])")), "addon[0].source.platforms: 'macos' isn't a platform");
    fails(app(url("x.tar.gz", sha, R"([])")), "addon[0].source.platforms: empty");
    fails(app(url("x.tar.gz", sha, R"(["any", "linux-x86_64"])")), "any stands alone");
    fails(app(url("x.tar.gz", sha, R"(["linux-arm64", "linux-aarch64"])")), "'linux-arm64' is listed twice");
    fails(with_addon("kind = \"toolkit\"\nname = \"x\"\nsource = { git = \"https://example.org/x.git\", commit = \"" + std::string(40, '0') +
                     "\", platforms = [\"linux-x86_64\"] }"),
          "addon[0].source.platforms: unknown");
    fails(app("[]"), "addon[0].source: an empty list");
    fails(app("[" + url("x.tar.gz", sha, "") + "]"), "addon[0].source[0].platforms: missing");
    fails(app("[" + url("x.tar.gz", sha, R"(["linux-x86_64"])") + ", " + url("y.tar.gz", sha2, R"(["linux-x86_64"])") + "]"),
          "addon[0].source[1].platforms: 'linux-x86_64' is served by an earlier source already");
    fails(app("[" + url("x.tar.gz", sha, R"(["linux-x86_64"])") + ", " + url("y.tar.gz", sha2, R"(["any"])") + "]"), "served by an earlier source");
    fails(app("[" + kGit.substr(9) + "]"), "addon[0].source[0]: a list of sources holds builds");
  }
}
