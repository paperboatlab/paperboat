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

// The cache trusts its writers, so only this user's own files load: a .cwasm, or a folder from root down to it, that
// another user owns, that the group or others can write, or that is a symlink, is a miss (not a refusal: nothing is
// removed), and the next store closes the folders again. (Another owner needs root to set up: not tested here.)
TEST_CASE("module cache: only a .cwasm in folders that are this user's alone loads", "[module_cache]") {
  const fs::path root = temp_dir();
  const fs::path f = mc::store(root, kKey, "machine code");
  const fs::path cpu_dir = f.parent_path(), version_dir = cpu_dir.parent_path();
  REQUIRE(mc::load(root, kKey));
  const auto miss = [&] {
    bool refused = true;
    CHECK_FALSE(mc::load(root, kKey, &refused));
    CHECK_FALSE(refused);
    CHECK_FALSE(mc::find(root, kKey));
    CHECK(fs::exists(f));
  };
  SECTION("the file writable by others") {
    fs::permissions(f, fs::perms::others_write, fs::perm_options::add);
    miss();
  }
  SECTION("the file writable by the group") {
    fs::permissions(f, fs::perms::group_write, fs::perm_options::add);
    miss();
  }
  SECTION("the cpu folder writable by the group") {
    fs::permissions(cpu_dir, fs::perms::group_write, fs::perm_options::add);
    miss();
  }
  SECTION("the version folder writable by others") {
    fs::permissions(version_dir, fs::perms::others_write | fs::perms::others_exec, fs::perm_options::add);
    miss();
  }
  SECTION("the root writable by the group") {
    fs::permissions(root, fs::perms::group_all, fs::perm_options::add);
    miss();
  }
  SECTION("the file a symlink to a good one") {
    const fs::path real = root / "real.cwasm";
    fs::rename(f, real);
    fs::create_symlink(real, f);
    miss();
  }
  SECTION("a folder a symlink to a good one") {
    const fs::path real = root / "real-cpu";
    fs::rename(cpu_dir, real);
    fs::create_directory_symlink(real, cpu_dir);
    miss();
  }
  SECTION("a store closes the folders and the file again") {
    fs::permissions(root, fs::perms::group_all, fs::perm_options::add);
    fs::permissions(cpu_dir, fs::perms::others_all, fs::perm_options::add);
    fs::permissions(f, fs::perms::group_write, fs::perm_options::add);
    mc::store(root, kKey, "machine code");
    REQUIRE(mc::load(root, kKey));
    CHECK(*mc::load(root, kKey) == "machine code");
  }
  fs::remove_all(root);
}

TEST_CASE("module cache: a hit marks the module used; prune removes what wasn't for 30 days (runtime prune)", "[module_cache]") {
  const fs::path root = temp_dir();
  const mc::Key fresh = kKey, used = {kKey.wasmtime, kKey.cpu, std::string(64, 'b')}, old = {"47.0.0", kKey.cpu, std::string(64, 'c')};
  mc::store(root, fresh, "f");
  const fs::path u = mc::store(root, used, "u"), o = mc::store(root, old, "o");
  age(u, 24h * 40), age(o, 24h * 31);
  const auto o_bytes = fs::file_size(o);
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
  CHECK(gone[0].bytes + gone[1].bytes == o_bytes + 4);  // o's .cwasm and "half"
  CHECK_FALSE(fs::exists(o));
  CHECK_FALSE(fs::exists(root / "47.0.0"));  // the folder it left empty
  CHECK_FALSE(fs::exists(stale));
  CHECK(fs::exists(writing));
  CHECK(mc::load(root, fresh));
  CHECK(mc::load(root, used));
  CHECK(mc::prune(fs::path(root) / "none").empty());  // no cache yet: nothing to do
  fs::remove_all(root);
}

TEST_CASE("module cache: a store keeps the 20 used last of each Wasmtime version, and drops what wasn't used for 30 days",
          "[module_cache]") {
  const fs::path root = temp_dir();
  const auto of = [](const std::string& wasmtime, int i) {
    return mc::Key{wasmtime, kKey.cpu, std::string(62, '0') + std::to_string(10 + i)};
  };
  for (int i = 0; i < 20; ++i) age(mc::store(root, of("48.0.11", i), "m"), std::chrono::hours(i + 1));
  age(mc::store(root, of("47.0.0", 0), "m"), 100h);
  CHECK(files_in(root) == 21);
  const fs::path newest = mc::store(root, of("48.0.11", 20), "m");
  CHECK(files_in(root) == 21);  // 20 of the one version, and the other's
  CHECK(fs::exists(newest));
  CHECK_FALSE(fs::exists(mc::file(root, of("48.0.11", 19))));  // used longest ago
  CHECK(fs::exists(mc::file(root, of("48.0.11", 18))));
  CHECK(fs::exists(mc::file(root, of("47.0.0", 0))));
  age(mc::file(root, of("48.0.11", 0)), 24h * 31);
  age(mc::file(root, of("47.0.0", 0)), 24h * 31);
  mc::store(root, of("48.0.11", 21), "m");
  CHECK_FALSE(fs::exists(mc::file(root, of("48.0.11", 0))));
  CHECK_FALSE(fs::exists(mc::file(root, of("47.0.0", 0))));
  fs::remove_all(root);
}

namespace {
std::string read(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
void write_over(const fs::path& p, const std::string& bytes) {  // as a writer must: a temp file, renamed over
  std::ofstream(p.string() + ".new", std::ios::binary) << bytes;
  fs::rename(p.string() + ".new", p);
}
}  // namespace

// A .cwasm is bound to its key: a header names the Wasmtime, the cpu, the module and the payload's sha256 and size, and
// nothing reaches Wasmtime's deserialize (unsafe on bytes it didn't write) unless all of it matches (docs/runtime.md)
TEST_CASE("module cache: a .cwasm's header binds it to its key; anything else is refused, never loaded", "[module_cache]") {
  const fs::path root = temp_dir();
  const std::string payload = "machine code";
  const fs::path f = mc::store(root, kKey, payload);
  const std::string bytes = read(f);
  const std::string header = "paperboat-cwasm 1\nwasmtime 48.0.11\ncpu x86_64-bf17f8520e471888\nmodule " + std::string(64, 'a') +
                             "\npayload " + paperboat::sha256_hex(payload) + "\nbytes 12\n\n";
  CHECK(bytes == header + payload);
  CHECK(mc::header(kKey, payload) == header);
  bool refused = true;
  CHECK(mc::load(root, kKey, &refused) == payload);
  CHECK_FALSE(refused);

  const auto refuses = [&](const std::string& what) {
    write_over(f, what);
    bool r = false;
    const auto got = mc::load(root, kKey, &r);
    CHECK_FALSE(got);
    CHECK(r);
  };
  SECTION("another module's, under this one's name") {
    const mc::Key b{kKey.wasmtime, kKey.cpu, std::string(64, 'b')};
    refuses(read(mc::store(root, b, payload)));
  }
  SECTION("another Wasmtime's or cpu's") {
    refuses(read(mc::store(root, {"47.0.0", kKey.cpu, kKey.sha256}, payload)));
    refuses(read(mc::store(root, {kKey.wasmtime, "x86_64-0000000000000000", kKey.sha256}, payload)));
  }
  SECTION("one byte of the payload flipped") {
    std::string flipped = bytes;
    flipped.back() ^= 0x01;
    refuses(flipped);
  }
  SECTION("truncated, in the payload or the header") {
    refuses(bytes.substr(0, bytes.size() - 1));
    refuses(bytes.substr(0, header.size()));
    refuses(bytes.substr(0, 20));
    refuses("");
  }
  SECTION("Wasmtime's bytes alone, as a cache before the header wrote them") { refuses(payload); }
  SECTION("a missing file is a miss, not a refusal") {
    mc::forget(root, kKey);
    bool r = true;
    CHECK_FALSE(mc::load(root, kKey, &r));
    CHECK_FALSE(r);
  }
  fs::remove_all(root);
}

TEST_CASE("module cache: a store's temp file is made anew (O_EXCL), 0600, synced; never one already there", "[module_cache]") {
  const fs::path root = temp_dir();
  const fs::path f = mc::store(root, kKey, "machine code");
  CHECK((fs::status(f).permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
  // what store writes its temp file with: a file or a symlink in the way is never written to, nor through
  const fs::path target = root / "elsewhere", link = root / ".link.cwasm.tmp-1", there = root / ".there.cwasm.tmp-2";
  std::ofstream(target) << "untouched";
  fs::create_symlink(target, link);
  CHECK_THROWS(mc::write_new(link, "replaced"));
  CHECK(read(target) == "untouched");
  std::ofstream(there) << "a writer's";
  CHECK_THROWS(mc::write_new(there, "replaced"));
  CHECK(read(there) == "a writer's");
  const fs::path fresh = root / ".fresh.cwasm.tmp-3";
  mc::write_new(fresh, "written");
  CHECK(read(fresh) == "written");
  CHECK((fs::status(fresh).permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
  fs::remove_all(root);
}
