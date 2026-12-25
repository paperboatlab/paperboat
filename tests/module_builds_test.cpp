// module_builds.hpp on its own: the modules `paperboat module build` keeps, so the same build doesn't run twice.

#include "module_builds.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <fstream>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace paperboat;

namespace {

void write(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::trunc) << text;
}

std::string read(const fs::path& p) {
  std::ifstream in(p);
  return {std::istreambuf_iterator<char>(in), {}};
}

struct Folder {
  fs::path path = fs::temp_directory_path() / ("pb-module-builds-" + std::to_string(::getpid()));
  Folder() { fs::remove_all(path); }
  ~Folder() { fs::remove_all(path); }
};

}  // namespace

TEST_CASE("module builds: the key is the image, the command, the toolkits and every source file") {
  const Folder dir;
  write(dir.path / "main.cpp", "int main() {}\n");
  write(dir.path / "domain" / "a.cpp", "// a\n");
  const auto of = [&](const std::string& image, const std::string& toolkit) {
    return module_builds::key(image, {"sh", "/opt/pb/build-module.sh"}, {toolkit}, dir.path);
  };
  const std::string first = of("image@sha256:1", "opencv");
  CHECK(first.size() == 64);
  CHECK(of("image@sha256:1", "opencv") == first);
  CHECK(of("image@sha256:2", "opencv") != first);
  CHECK(of("image@sha256:1", "control") != first);
  write(dir.path / "domain" / "a.cpp", "// b\n");
  CHECK(of("image@sha256:1", "opencv") != first);
  write(dir.path / "domain" / "a.cpp", "// a\n");
  CHECK(of("image@sha256:1", "opencv") == first);
  fs::rename(dir.path / "domain" / "a.cpp", dir.path / "domain" / "b.cpp");  // a name is a source too
  CHECK(of("image@sha256:1", "opencv") != first);
}

TEST_CASE("module builds: kept without links, taken while whole, pruned once unused") {
  const Folder dir;
  const fs::path root = dir.path / "builds", work = dir.path / "work", out = dir.path / "out";
  CHECK_FALSE(module_builds::take(root, "k", out));
  write(work / "station.wasm", "module");
  write(work / "station.wasm.json", "{}\n");
  write(work / "web-parts" / "opencv" / "index.js", "register\n");
  write(dir.path / "secret", "not the build's\n");
  fs::create_symlink(dir.path / "secret", work / "web-parts" / "opencv" / "index.css");
  module_builds::keep(root, "k", work, {"opencv"});
  REQUIRE(module_builds::take(root, "k", out));
  CHECK(read(out / "station.wasm") == "module");
  CHECK(read(out / "station.wasm.json") == "{}\n");
  CHECK(read(out / "web-parts" / "opencv" / "index.js") == "register\n");
  CHECK_FALSE(fs::exists(out / "web-parts" / "opencv" / "index.css"));
  CHECK_FALSE(module_builds::take(root, "other", dir.path / "none"));

  using std::chrono::hours;
  CHECK(module_builds::prune(root, hours(1), false).empty());  // just taken
  fs::last_write_time(root / "k" / "station.wasm", fs::file_time_type::clock::now() - hours(2));
  CHECK(module_builds::prune(root, hours(1), true).size() == 1);
  CHECK(fs::exists(root / "k"));  // a dry run removes nothing
  CHECK(module_builds::prune(root, hours(1), false).size() == 1);
  CHECK_FALSE(fs::exists(root / "k"));

  module_builds::keep(root, "k", work, {});
  write(root / "k" / "station.wasm", "modul");  // cut short
  CHECK_FALSE(module_builds::take(root, "k", dir.path / "cut"));
}

TEST_CASE("module builds: a new one keeps the 20 used last, and drops what wasn't used for 30 days") {
  const Folder dir;
  const fs::path root = dir.path / "builds", work = dir.path / "work";
  write(work / "station.wasm", "module");
  write(work / "station.wasm.json", "{}\n");
  using std::chrono::hours;
  const auto used = [&](const std::string& key, hours ago) {
    fs::last_write_time(root / key / "station.wasm", fs::file_time_type::clock::now() - ago);
  };
  const auto kept = [&] { return std::distance(fs::directory_iterator(root), fs::directory_iterator()); };
  for (int i = 0; i < 20; ++i) {
    module_builds::keep(root, "k" + std::to_string(i), work, {});
    used("k" + std::to_string(i), hours(i + 1));
  }
  CHECK(kept() == 20);
  module_builds::keep(root, "new", work, {});
  CHECK(kept() == 20);
  CHECK_FALSE(fs::exists(root / "k19"));  // the one used longest ago
  CHECK(fs::exists(root / "k18"));
  used("k0", hours(24 * 31));
  used("k1", hours(24 * 31));
  module_builds::keep(root, "newer", work, {});
  CHECK(kept() == 19);
  CHECK_FALSE(fs::exists(root / "k0"));
  CHECK_FALSE(fs::exists(root / "k1"));
}
