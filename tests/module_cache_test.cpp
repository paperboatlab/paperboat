#include "paperboat/module_cache.hpp"
#include "paperboat/sha256.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <regex>
#include <stdexcept>

#include <unistd.h>

namespace fs = std::filesystem;
namespace mc = paperboat::module_cache;
using namespace std::chrono_literals;

namespace {

fs::path temp_dir() {
  std::string t = (fs::temp_directory_path() / "pb-module-cache-XXXXXX").string();
  if (!::mkdtemp(t.data())) throw std::runtime_error("mkdtemp " + t + ": " + std::strerror(errno));
  return t;
}

void age(const fs::path& p, std::chrono::hours by) { fs::last_write_time(p, fs::file_time_type::clock::now() - by); }

std::size_t files_in(const fs::path& d) {
  std::size_t n = 0;
  for (const auto& e : fs::recursive_directory_iterator(d)) n += e.is_regular_file();
  return n;
}

const mc::Key kKey{"48.0.11", "x86_64-bf17f8520e471888", std::string(64, 'a')};

}  // namespace

// The key JulixBase computes too (docs/runtime.md): the words sorted, once each, one space between, SHA-256's first 16 hex
TEST_CASE("module cache: the CPU key is the architecture and a hash of what the CPU offers (pb#300)", "[module_cache]") {
  CHECK(mc::cpu_key("x86_64", "fpu sse2 avx2") == "x86_64-bf17f8520e471888");
  CHECK(mc::cpu_key("x86_64", "  avx2\tfpu sse2 sse2\n") == "x86_64-bf17f8520e471888");  // order, repeats, spaces
  CHECK(mc::cpu_key("aarch64", "fpu sse2 avx2") == "aarch64-bf17f8520e471888");
  CHECK(mc::cpu_key("aarch64", "Apple M2") == "aarch64-749c9420ba960221");
  CHECK(mc::cpu_key("x86_64", "fpu sse2") != mc::cpu_key("x86_64", "fpu sse2 avx2"));

  // Linux: the first processor's flags (x86) or Features (arm64) line of /proc/cpuinfo
  CHECK(mc::cpu_features("processor\t: 0\nmodel name\t: Some CPU\nflags\t\t: fpu sse2 avx2\n\nprocessor\t: 1\nflags\t\t: fpu\n") ==
        "fpu sse2 avx2");
  CHECK(mc::cpu_features("processor\t: 0\nBogoMIPS\t: 48.00\nFeatures\t: fp asimd evtstrm aes\nCPU implementer\t: 0x41\n") ==
        "fp asimd evtstrm aes");
  CHECK(mc::cpu_features("processor\t: 0\n").empty());

  static const std::regex form("^(x86_64|aarch64|[a-z0-9_]+)-[0-9a-f]{16}$");
  const std::string here = mc::cpu();
  CHECK(std::regex_match(here, form));
  CHECK(mc::cpu() == here);
}

TEST_CASE("module cache: <root>/<wasmtime version>/<cpu>/<sha256>.cwasm, keyed by the module's bytes", "[module_cache]") {
  const std::string_view empty_module("\0asm\1\0\0\0", 8);
  const auto k = mc::key(empty_module, "48.0.11");
  CHECK(k.wasmtime == "48.0.11");
  CHECK(k.cpu == mc::cpu());
  CHECK(k.sha256 == paperboat::sha256_hex(empty_module));
  CHECK(mc::file("/c", kKey) == fs::path("/c") / "48.0.11" / "x86_64-bf17f8520e471888" / (std::string(64, 'a') + ".cwasm"));
  CHECK(mc::root() == paperboat::paths::home() / "cache" / "modules");

  // what goes into a path is checked: a key from elsewhere can't name a file outside the cache
  CHECK_THROWS(mc::file("/c", {"../48", kKey.cpu, kKey.sha256}));
  CHECK_THROWS(mc::file("/c", {kKey.wasmtime, "x86_64/..", kKey.sha256}));
  CHECK_THROWS(mc::file("/c", {kKey.wasmtime, kKey.cpu, "../../etc"}));
}

TEST_CASE("module cache: a miss, a store, a hit; written whole or not at all", "[module_cache]") {
  const fs::path root = temp_dir();
  CHECK_FALSE(mc::load(root, kKey));
  CHECK_FALSE(mc::find(root, kKey));
  const fs::path f = mc::store(root, kKey, "machine code");
  CHECK(f == mc::file(root, kKey));
  CHECK(mc::find(root, kKey) == f);
  REQUIRE(mc::load(root, kKey));
  CHECK(*mc::load(root, kKey) == "machine code");
  CHECK(files_in(root) == 1);  // no temp file left beside it

  mc::store(root, kKey, "recompiled");  // a refused one is replaced
  CHECK(*mc::load(root, kKey) == "recompiled");
  CHECK(files_in(root) == 1);

  // closed to others: what is in it runs as it is
  CHECK((fs::status(root / "48.0.11").permissions() & fs::perms::others_all) == fs::perms::none);
  CHECK((fs::status(f).permissions() & (fs::perms::group_write | fs::perms::others_write)) == fs::perms::none);

  mc::forget(root, kKey);
  CHECK_FALSE(mc::load(root, kKey));
  mc::forget(root, kKey);  // twice is fine
  fs::remove_all(root);
}

TEST_CASE("module cache: a hit marks the module used; prune removes what wasn't for 30 days (runtime prune)", "[module_cache]") {
  const fs::path root = temp_dir();
  const mc::Key fresh = kKey, used = {kKey.wasmtime, kKey.cpu, std::string(64, 'b')}, old = {"47.0.0", kKey.cpu, std::string(64, 'c')};
  mc::store(root, fresh, "f");
  const fs::path u = mc::store(root, used, "u"), o = mc::store(root, old, "o");
  age(u, 24h * 40), age(o, 24h * 31);
  REQUIRE(mc::load(root, used));  // used now: kept
  CHECK((fs::last_write_time(u) > fs::file_time_type::clock::now() - 1h));  // one bool: Catch can't print a file time on macOS
  // a temp file a crashed writer left, a day old; one being written now is kept
  const fs::path stale = mc::file(root, fresh).parent_path() / ".x.cwasm.tmp-1", writing = stale.parent_path() / ".y.cwasm.tmp-2";
  std::ofstream(stale) << "half", std::ofstream(writing) << "half";
  age(stale, 25h);

  const auto dry = mc::prune(root, 24h * 30, true);
  REQUIRE(dry.size() == 2);
  CHECK(files_in(root) == 5);  // a dry run removes nothing

  const auto gone = mc::prune(root);
  REQUIRE(gone.size() == 2);
  CHECK(gone[0].bytes + gone[1].bytes == 5);  // "o" and "half"
  CHECK_FALSE(fs::exists(o));
  CHECK_FALSE(fs::exists(root / "47.0.0"));  // the folder it left empty
  CHECK_FALSE(fs::exists(stale));
  CHECK(fs::exists(writing));
  CHECK(mc::load(root, fresh));
  CHECK(mc::load(root, used));
  CHECK(mc::prune(fs::path(root) / "none").empty());  // no cache yet: nothing to do
  fs::remove_all(root);
}
