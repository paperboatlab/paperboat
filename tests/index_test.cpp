// Indexes (pb#256): a folder (or a git repository) of packages/<name>/<version>.toml manifests, read and checked.
#include "paperboat/index.hpp"
#include "paperboat/manifest.hpp"
#include "paperboat/package.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <random>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

struct TempIndex {
  fs::path root = fs::temp_directory_path() / ("pb-index-test-" + std::to_string(std::random_device{}()));
  TempIndex() {
    fs::create_directories(root / "packages");
    put("index.toml", "paperboat-index = 1\nname = \"lab\"\ndescription = \"A test index\"\n");
  }
  ~TempIndex() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  void put(const fs::path& rel, const std::string& text) {
    fs::create_directories((root / rel).parent_path());
    std::ofstream(root / rel) << text;
  }
  void package(const std::string& name, const std::string& version, const std::string& extra = "") {
    put(fs::path("packages") / name / (version + ".toml"),
        "paperboat-package = 1\n[package]\nname = \"" + name + "\"\nversion = \"" + version + "\"\ndescription = \"" + name + " blocks\"\n" + extra +
            "[[addon]]\nkind = \"toolkit\"\nname = \"" + name + "\"\nprovides = [\"" + name +
            "_block\"]\n"
            "source = { git = \"https://example.org/" +
            name + ".git\", tag = \"v" + version + "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n");
  }
};

}  // namespace

TEST_CASE("an index reads: every version of every package, checked", "[index]") {
  TempIndex t;
  t.package("control", "0.2.0");
  t.package("control", "0.3.0", "[dependencies]\noptimization = \"^0.1.0\"\n");
  t.package("optimization", "0.1.1");
  const Index i = load_index(t.root);
  CHECK(i.name == "lab");
  CHECK(i.description == "A test index");
  CHECK(i.entries.size() == 3);
  const auto* newest = i.newest("control", "", "");
  REQUIRE(newest);
  CHECK(newest->version == "0.3.0");
  CHECK(i.newest("control", "<0.3.0", "")->version == "0.2.0");
  CHECK(i.newest("control", "^1.0.0", "") == nullptr);
  CHECK(i.newest("nothing", "", "") == nullptr);
}

TEST_CASE("a version with no build for this computer waits: the newest with one is taken, and the newest when none has", "[index]") {
  TempIndex t;
  const std::string elsewhere = host_platform() == "darwin-x86_64" ? "linux-arm64" : "darwin-x86_64";
  const auto version = [&](const std::string& v, const std::string& platforms, const std::string& optional = "") {
    t.package("control", v,
              "[[addon]]\nkind = \"app\"\nname = \"scope\"\n" + optional + "source = [{ url = \"https://example.org/s.tar.gz\", sha256 = \"" +
                  std::string(64, 'a') + "\", platforms = [\"" + platforms + "\"] }]\n");
  };
  version("1.0.0", host_platform());
  version("1.1.0", elsewhere);
  Index i = load_index(t.root);
  CHECK(i.newest("control", "", "")->version == "1.0.0");
  CHECK(i.newest("control", "^1.1.0", "")->version == "1.1.0");  // the only one asked for: it says it has no build here
  version("1.2.0", elsewhere, "optional = true\n");  // a part it can go without holds nothing back
  i = load_index(t.root);
  CHECK(i.newest("control", "", "")->version == "1.2.0");
}

TEST_CASE("a version for a newer Paperboat waits: the newest that fits this one is taken, and that one is said", "[index]") {
  TempIndex t;
  const auto version = [&](const std::string& v, const std::string& range) {
    t.put("packages/control/" + v + ".toml", "paperboat-package = 1\n[package]\nname = \"control\"\nversion = \"" + v + "\"\npaperboat = \"" + range + "\"\n");
  };
  version("1.0.0", ">=0.19.0");
  version("1.1.0", ">=0.21.0");
  Index i = load_index(t.root);
  CHECK(i.newest("control", "", "0.20.0")->version == "1.0.0");
  CHECK(i.newest("control", "", "0.21.0")->version == "1.1.0");
  CHECK(i.newest("control", "^1.1.0", "0.20.0")->version == "1.1.0");  // the only one asked for: it says what it needs
  CHECK(i.newest("control", "", "0.18.0")->version == "1.1.0");       // none fits: the newest, which says so
  REQUIRE(i.held("control", "1.0.0", "0.20.0"));
  CHECK(i.held("control", "1.0.0", "0.20.0")->version == "1.1.0");
  CHECK(i.held("control", "1.1.0", "0.20.0") == nullptr);  // you have it: nothing waits
  CHECK(i.held("control", "", "0.21.0") == nullptr);
  version("1.2.0", "<0.20.0");  // made for an older one: updating Paperboat doesn't bring it
  version("1.3.0-beta.1", ">=0.21.0");
  i = load_index(t.root);
  CHECK(i.newest("control", "", "0.20.0")->version == "1.0.0");
  CHECK(i.held("control", "1.0.0", "0.20.0")->version == "1.1.0");  // and no pre-release
}

TEST_CASE("an index refuses what isn't one", "[index]") {
  {
    TempIndex t;
    t.put("index.toml", "paperboat-index = 2\nname = \"lab\"\n");
    CHECK_THROWS_WITH(load_index(t.root), ContainsSubstring("format 2"));
  }
  {
    TempIndex t;  // a signed index is never read unchecked; once its caller checked the signature, it reads
    t.put("index.toml", "paperboat-index = 1\nname = \"lab\"\n[signing]\nkey = \"ssh-ed25519 AAAAabc\"\n");
    CHECK_THROWS_WITH(load_index(t.root), ContainsSubstring("signed"));
    CHECK(load_index(t.root, "", {}, true).signing_key == "ssh-ed25519 AAAAabc");
  }
  {
    TempIndex t;
    t.put("index.toml", "paperboat-index = 1\nname = \"Not A Name\"\n");
    CHECK_THROWS_WITH(load_index(t.root), ContainsSubstring("name"));
  }
}

TEST_CASE("a bad entry is skipped and said, the rest of the index is kept (review of pb#282)", "[index]") {
  TempIndex t;
  t.package("control", "0.3.0");
  t.put("packages/control/0.4.0.toml", "paperboat-package = 1\n[package]\nname = \"control\"\nversion = \"0.5.0\"\n");  // says another version
  t.put("packages/x/1.0.0.toml",
        "paperboat-package = 1\n[package]\nname = \"x\"\nversion = \"1.0.0\"\n"
        "[[addon]]\nkind = \"toolkit\"\nname = \"x\"\nsource = { path = \"x\" }\n");  // a path
  t.put("packages/y/1.0.0.toml", "not toml at all [");
  const Index i = load_index(t.root);
  REQUIRE(i.entries.size() == 1);
  CHECK(i.entries[0].name() == "control");
  REQUIRE(i.warnings.size() == 3);
  std::string all;
  for (const auto& w : i.warnings) all += w + "\n";
  CHECK_THAT(all, ContainsSubstring("0.4.0.toml says control 0.5.0"));
  CHECK_THAT(all, ContainsSubstring("a path source"));
  CHECK_THAT(all, ContainsSubstring("y/1.0.0.toml"));
}

TEST_CASE("links in an index are never followed (review of pb#282)", "[index]") {
  TempIndex t;
  t.package("control", "0.3.0");
  t.put("../secret.toml", "paperboat-package = 1\n[package]\nname = \"leak\"\nversion = \"1.0.0\"\n");
  fs::create_directories(t.root / "packages" / "leak");
  fs::create_symlink(t.root.parent_path() / "secret.toml", t.root / "packages" / "leak" / "1.0.0.toml");  // an entry that is a link
  fs::create_symlink(t.root.parent_path(), t.root / "packages" / "linked");                              // a package folder that is one
  const Index i = load_index(t.root);
  REQUIRE(i.entries.size() == 1);
  CHECK(i.entries[0].name() == "control");
  std::string all;
  for (const auto& w : i.warnings) all += w + "\n";
  CHECK_THAT(all, ContainsSubstring("leak/1.0.0.toml is a link"));
  CHECK_THAT(all, ContainsSubstring("packages/linked is a link"));
  fs::remove(t.root.parent_path() / "secret.toml");
  // index.toml or packages/ itself a link: the whole index is refused
  TempIndex u;
  fs::rename(u.root / "index.toml", u.root / "real.toml");
  fs::create_symlink(u.root / "real.toml", u.root / "index.toml");
  CHECK_THROWS_WITH(load_index(u.root), ContainsSubstring("is a link"));
}

TEST_CASE("an index's size is capped, and one package's folder can be read alone (review of pb#282)", "[index]") {
  TempIndex t;
  t.package("control", "0.3.0");
  t.package("optimization", "0.1.1");
  t.put("packages/huge/1.0.0.toml", std::string(5000, '#'));
  IndexLimits small;
  small.entry_bytes = 4096;
  Index i = load_index(t.root, "", small);
  CHECK(i.entries.size() == 2);
  std::string all;
  for (const auto& w : i.warnings) all += w + "\n";
  CHECK_THAT(all, ContainsSubstring("huge/1.0.0.toml is bigger than 4096 bytes"));
  small.index_bytes = 1;  // past the whole index's cap, nothing more is read
  i = load_index(t.root, "", small);
  CHECK(i.entries.size() < 2);
  i = load_index(t.root, "optimization");  // only packages/optimization/
  REQUIRE(i.entries.size() == 1);
  CHECK(i.entries[0].name() == "optimization");
}

TEST_CASE("an entry in packages/<name>/<version>/paperboat-package.toml reads, where 0.5.0 never looks (QA of 0.6.0, NB3)", "[index]") {
  TempIndex t;
  t.package("optimization", "0.2.0");
  t.package("optimization", "0.2.3");
  fs::rename(t.root / "packages/optimization/0.2.3.toml", t.root / "packages/optimization/0.2.3.tmp");
  fs::create_directories(t.root / "packages/optimization/0.2.3");
  fs::rename(t.root / "packages/optimization/0.2.3.tmp", t.root / "packages/optimization/0.2.3/paperboat-package.toml");
  Index i = load_index(t.root);
  CHECK(i.warnings.empty());
  REQUIRE(i.entries.size() == 2);
  CHECK(i.newest("optimization", "", "")->version == "0.2.3");
  CHECK(i.entries[1].file == t.root / "packages/optimization/0.2.3/paperboat-package.toml");

  t.package("optimization", "0.2.3");  // both for one version: one entry, the folder's said and skipped
  i = load_index(t.root);
  CHECK(i.entries.size() == 2);
  CHECK(i.entries[1].file == t.root / "packages/optimization/0.2.3.toml");
  REQUIRE(i.warnings.size() == 1);
  CHECK_THAT(i.warnings[0], ContainsSubstring("0.2.3/paperboat-package.toml is also packages/optimization/0.2.3.toml"));

  fs::remove(t.root / "packages/optimization/0.2.3.toml");  // named after another version
  fs::rename(t.root / "packages/optimization/0.2.3", t.root / "packages/optimization/0.2.4");
  i = load_index(t.root);
  CHECK(i.entries.size() == 1);
  REQUIRE(i.warnings.size() == 1);
  CHECK_THAT(i.warnings[0], ContainsSubstring("says optimization 0.2.3"));
}

TEST_CASE("packages-2/ is read beside packages/: one list of a name's versions, packages-2's for a version in both (P9)", "[index]") {
  TempIndex t;
  t.package("control", "0.2.0");
  t.package("control", "0.3.0");
  fs::create_directories(t.root / "packages-2/control");
  fs::rename(t.root / "packages/control/0.3.0.toml", t.root / "packages-2/control/0.3.0.toml");
  t.put("packages-2/control/0.3.0/app.toml", "name = \"control\"\n");
  t.package("optimization", "0.1.1");
  Index i = load_index(t.root);
  CHECK(i.warnings.empty());
  REQUIRE(i.entries.size() == 3);
  CHECK(i.newest("control", "", "")->version == "0.3.0");
  CHECK(i.entries[1].file == t.root / "packages-2/control/0.3.0.toml");
  CHECK(i.entries[1].app_toml == t.root / "packages-2/control/0.3.0/app.toml");

  t.package("control", "0.3.0");  // in both, a fault of the index: packages-2/'s, with nothing said
  i = load_index(t.root, "control");
  CHECK(i.warnings.empty());
  REQUIRE(i.entries.size() == 2);
  CHECK(i.entries[1].file == t.root / "packages-2/control/0.3.0.toml");

  // links are never followed there either
  fs::create_symlink(t.root / "packages/optimization", t.root / "packages-2/linked");
  i = load_index(t.root);
  REQUIRE(i.warnings.size() == 1);
  CHECK_THAT(i.warnings[0], ContainsSubstring("packages-2/linked is a link"));
  fs::remove_all(t.root / "packages-2");
  fs::create_directory_symlink(t.root / "packages", t.root / "packages-2");
  CHECK_THROWS_WITH(load_index(t.root), ContainsSubstring("is a link"));
}

TEST_CASE("an entry of a later format is passed over without a warning, and kept count of (P9)", "[index]") {
  TempIndex t;
  t.package("control", "0.3.0");
  t.put("packages-2/later/2.0.0/paperboat-package.toml", "paperboat-package = 2\n[shape]\nof = \"another\"\n");
  t.put("packages/control/0.4.0.toml", "paperboat-package = 3\n");
  Index i = load_index(t.root);
  CHECK(i.warnings.empty());
  REQUIRE(i.entries.size() == 1);
  CHECK(i.newest("control", "", "")->version == "0.3.0");
  REQUIRE(i.newer.size() == 2);
  CHECK(i.newer[0].package == "control");
  CHECK(i.newer[1].package == "later");

  // one that doesn't read, or whose number isn't a later one, is still said
  t.put("packages-2/broken/1.0.0.toml", "paperboat-package = \n");
  t.put("packages-2/zero/1.0.0.toml", "paperboat-package = 0\n");
  i = load_index(t.root);
  CHECK(i.warnings.size() == 2);
  CHECK(i.newer.size() == 2);
}
