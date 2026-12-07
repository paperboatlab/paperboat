// The precompile cache through Wasmtime (paperboat::module_host; built with PAPERBOAT_WASMTIME)
#include "paperboat/module_cache_wasmtime.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <cstdint>
#include <stdexcept>

#include <unistd.h>

namespace fs = std::filesystem;
namespace mc = paperboat::module_cache;

namespace {

fs::path temp_dir() {
  std::string t = (fs::temp_directory_path() / "pb-module-host-XXXXXX").string();
  if (!::mkdtemp(t.data())) throw std::runtime_error("mkdtemp " + t + ": " + std::strerror(errno));
  return t;
}

// The smallest module that does something: (func (export "answer") (result i32) i32.const 42)
const std::string kAnswer{"\0asm\1\0\0\0"
                          "\x01\x05\x01\x60\x00\x01\x7f"           // type: () -> i32
                          "\x03\x02\x01\x00"                       // func 0 of type 0
                          "\x07\x0a\x01\x06" "answer" "\x00\x00"  // export "answer" = func 0
                          "\x0a\x06\x01\x04\x00\x41\x2a\x0b",      // body: i32.const 42
                          39};

// The same module answering 7: another module, another sha256
const std::string kSeven = [] {
  std::string m = kAnswer;
  m[m.size() - 2] = '\x07';
  return m;
}();

std::string read(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
void write_over(const fs::path& p, const std::string& bytes) {  // as a writer must: a temp file, renamed over
  std::ofstream(p.string() + ".new", std::ios::binary) << bytes;
  fs::rename(p.string() + ".new", p);
}

struct Engine {
  wasm_engine_t* e = wasm_engine_new();
  ~Engine() { wasm_engine_delete(e); }
};

int answer(wasm_engine_t* engine, const wasmtime_module_t* m) {
  wasmtime_store_t* store = wasmtime_store_new(engine, nullptr, nullptr);
  wasmtime_context_t* cx = wasmtime_store_context(store);
  wasmtime_instance_t inst;
  wasm_trap_t* trap = nullptr;
  int out = -1;
  if (!wasmtime_instance_new(cx, m, nullptr, 0, &inst, &trap) && !trap) {
    wasmtime_extern_t f;
    if (wasmtime_instance_export_get(cx, &inst, "answer", 6, &f)) {
      wasmtime_val_t r;
      if (!wasmtime_func_call(cx, &f.of.func, nullptr, 0, &r, 1, &trap) && !trap) out = r.of.i32;
    }
  }
  if (trap) wasm_trap_delete(trap);
  wasmtime_store_delete(store);
  return out;
}

}  // namespace

TEST_CASE("module host: compiled once, then loaded from the cache; a refused .cwasm is replaced (pb#300)", "[module_cache]") {
  Engine engine;
  const fs::path root = temp_dir();
  const mc::Key k = mc::key(kAnswer, WASMTIME_VERSION);
  const fs::path cwasm = mc::file(root, k);

  auto first = mc::compile(engine.e, kAnswer, root);
  CHECK(first.from == mc::From::compiled);
  CHECK(answer(engine.e, first.module.get()) == 42);
  REQUIRE(fs::is_regular_file(cwasm));

  auto again = mc::compile(engine.e, kAnswer, root);
  CHECK(again.from == mc::From::cache);
  CHECK(answer(engine.e, again.module.get()) == 42);

  // another build's, or broken; replaced as every writer must, by a rename
  write_over(cwasm, mc::header(k, "not machine code") + "not machine code");
  auto fixed = mc::compile(engine.e, kAnswer, root);
  CHECK(fixed.from == mc::From::recompiled);
  CHECK(answer(engine.e, fixed.module.get()) == 42);
  CHECK(mc::compile(engine.e, kAnswer, root).from == mc::From::cache);  // the replacement loads
  fs::remove_all(root);
}

TEST_CASE("module host: a module that doesn't compile throws and stores nothing; a cache that can't be written still runs", "[module_cache]") {
  Engine engine;
  const fs::path root = temp_dir();
  CHECK_THROWS_WITH(mc::compile(engine.e, std::string("\0asm\1\0\0\0\x01", 9), root),
                    Catch::Matchers::ContainsSubstring("doesn't compile"));
  CHECK(fs::is_empty(root));

  std::ofstream(root / "file") << "x";  // the cache's folder can't be made: a file is in the way
  const auto ran = mc::compile(engine.e, kAnswer, root / "file" / "modules");
  CHECK(ran.from == mc::From::compiled);
  CHECK(answer(engine.e, ran.module.get()) == 42);
  fs::remove_all(root);
}

// Nothing reaches Wasmtime's deserialize unless the file's header matches the module's key and its payload's sha256:
// a .cwasm of another module stored under this one's name would run the other module's code as this one
TEST_CASE("module host: a .cwasm of another module, flipped or truncated is never loaded: compiled again, replaced", "[module_cache]") {
  Engine engine;
  const fs::path root = temp_dir();
  REQUIRE(mc::compile(engine.e, kAnswer, root).from == mc::From::compiled);
  REQUIRE(mc::compile(engine.e, kSeven, root).from == mc::From::compiled);
  const fs::path answer_file = mc::file(root, mc::key(kAnswer, WASMTIME_VERSION)), seven = mc::file(root, mc::key(kSeven, WASMTIME_VERSION));
  const std::string good = read(seven);

  const auto recompiles = [&](const std::string& bytes) {
    write_over(seven, bytes);
    auto got = mc::compile(engine.e, kSeven, root);
    CHECK(got.from == mc::From::recompiled);
    CHECK(answer(engine.e, got.module.get()) == 7);
    CHECK(mc::compile(engine.e, kSeven, root).from == mc::From::cache);  // replaced by a good one
  };
  SECTION("42's .cwasm under 7's name") { recompiles(read(answer_file)); }
  SECTION("one byte flipped in Wasmtime's bytes") {
    std::string flipped = good;
    flipped[flipped.size() / 2 + flipped.size() / 4] ^= 0x01;
    recompiles(flipped);
  }
  SECTION("truncated") { recompiles(good.substr(0, good.size() - 100)); }
  SECTION("another Wasmtime's header") {
    std::string other = good;
    other.replace(other.find(WASMTIME_VERSION), std::string_view(WASMTIME_VERSION).size(), "0.0.1");
    recompiles(other);
  }
  fs::remove_all(root);
}

// The limit of the header (docs/runtime.md): a writer that writes a valid header around the wrong code is believed. No
// check of the file can tell (every field comes from the key or from the payload): the cache trusts its writers, this
// user's programs. This test pins that down, so a change to it is a change to the documented trust.
TEST_CASE("module host: a valid header around another module's code is loaded: the cache trusts its writers", "[module_cache]") {
  Engine engine;
  const fs::path root = temp_dir();
  REQUIRE(mc::compile(engine.e, kAnswer, root).from == mc::From::compiled);
  const mc::Key k42 = mc::key(kAnswer, WASMTIME_VERSION), k7 = mc::key(kSeven, WASMTIME_VERSION);
  const std::string f42 = read(mc::file(root, k42));
  const auto p42 = mc::payload(f42, k42);
  REQUIRE(p42);
  mc::store(root, k7, *p42);  // a writer's bug: 42's code stored under 7's key, with 7's header
  auto got = mc::compile(engine.e, kSeven, root);
  CHECK(got.from == mc::From::cache);
  CHECK(answer(engine.e, got.module.get()) == 42);
  fs::remove_all(root);
}

// So only this user's own files load: the same file in a folder others can write to is compiled again, not loaded
TEST_CASE("module host: a .cwasm in a folder others can write to is never loaded", "[module_cache]") {
  Engine engine;
  const fs::path root = temp_dir();
  REQUIRE(mc::compile(engine.e, kAnswer, root).from == mc::From::compiled);
  const mc::Key k42 = mc::key(kAnswer, WASMTIME_VERSION), k7 = mc::key(kSeven, WASMTIME_VERSION);
  const std::string f42 = read(mc::file(root, k42));
  mc::store(root, k7, *mc::payload(f42, k42));  // as above, but now its folder is open to the group
  const fs::path cpu_dir = mc::file(root, k7).parent_path();
  fs::permissions(cpu_dir, fs::perms::group_write, fs::perm_options::add);
  auto got = mc::compile(engine.e, kSeven, root);
  CHECK(got.from == mc::From::compiled);
  CHECK(answer(engine.e, got.module.get()) == 7);
  CHECK((fs::status(cpu_dir).permissions() & fs::perms::group_all) == fs::perms::none);  // the store closed it again
  CHECK(mc::compile(engine.e, kSeven, root).from == mc::From::cache);
  fs::remove_all(root);
}

namespace {

// Modules made by hand, a byte at a time, for what the station engine allows (pb#301)
std::string leb(std::uint64_t v) {
  std::string out;
  do {
    unsigned char b = v & 0x7f;
    v >>= 7;
    if (v) b |= 0x80;
    out += static_cast<char>(b);
  } while (v);
  return out;
}
std::string bytes(std::initializer_list<int> b) {
  std::string out;
  for (const int c : b) out += static_cast<char>(c);
  return out;
}
std::string vec(std::initializer_list<std::string> items) {
  std::string out = leb(items.size());
  for (const auto& i : items) out += i;
  return out;
}
std::string section(int id, const std::string& body) { return bytes({id}) + leb(body.size()) + body; }
std::string body(const std::string& code) {  // no locals
  const std::string b = bytes({0x00}) + code + bytes({0x0b});
  return leb(b.size()) + b;
}
std::string named(const std::string& name) { return leb(name.size()) + name; }
std::string wasm(std::initializer_list<std::string> sections) {
  std::string out("\0asm\1\0\0\0", 8);
  for (const auto& s : sections) out += s;
  return out;
}
std::string f64(std::uint64_t bits) {
  std::string out = bytes({0x44});
  for (int i = 0; i < 8; ++i) out += static_cast<char>((bits >> (8 * i)) & 0xff);
  return out;
}

// () -> v128: f32x4.relaxed_madd of three zero vectors
const std::string kRelaxed = [] {
  const std::string zero = bytes({0xfd, 0x0c}) + std::string(16, '\0');
  return wasm({section(1, vec({bytes({0x60, 0x00, 0x01, 0x7b})})), section(3, vec({bytes({0x00})})),
               section(10, vec({body(zero + zero + zero + bytes({0xfd, 0x85, 0x02}))}))});
}();
// A shared memory (threads)
const std::string kShared = wasm({section(5, vec({bytes({0x03, 0x01, 0x01})}))});
// A tag and a function that throws it (exceptions)
const std::string kThrows = wasm({section(1, vec({bytes({0x60, 0x00, 0x00})})), section(3, vec({bytes({0x00})})),
                                  section(13, vec({bytes({0x00, 0x00})})), section(7, vec({named("boom") + bytes({0x00, 0x00})})),
                                  section(10, vec({body(bytes({0x08, 0x00}))}))});
// "nan": () -> i64, the bits of a NaN with a payload plus 0
constexpr std::uint64_t kPayloadNaN = 0x7ff4000000000001, kCanonicalNaN = 0x7ff8000000000000;
const std::string kNaN = wasm({section(1, vec({bytes({0x60, 0x00, 0x01, 0x7e})})), section(3, vec({bytes({0x00})})),
                               section(7, vec({named("nan") + bytes({0x00, 0x00})})),
                               section(10, vec({body(f64(kPayloadNaN) + f64(0) + bytes({0xa0, 0xbd}))}))});
// "grow": (pages: i32) -> i32, memory.grow on a memory of one page with no maximum
const std::string kGrow = wasm({section(1, vec({bytes({0x60, 0x01, 0x7f, 0x01, 0x7f})})), section(3, vec({bytes({0x00})})),
                                section(5, vec({bytes({0x00, 0x01})})), section(7, vec({named("grow") + bytes({0x00, 0x00})})),
                                section(10, vec({body(bytes({0x20, 0x00, 0x40, 0x00}))}))});

// `wasm` compiled for `engine`: null with Wasmtime's reason when it refuses it
mc::Module compiled(wasm_engine_t* engine, const std::string& wasm, std::string* why = nullptr) {
  wasmtime_module_t* m = nullptr;
  if (wasmtime_error_t* e = wasmtime_module_new(engine, reinterpret_cast<const std::uint8_t*>(wasm.data()), wasm.size(), &m)) {
    wasm_byte_vec_t msg;
    wasmtime_error_message(e, &msg);
    if (why) *why = std::string(msg.data, msg.size);
    wasm_byte_vec_delete(&msg);
    wasmtime_error_delete(e);
    return nullptr;
  }
  return mc::Module(m);
}

// Calls `name` (one i32 argument when `arg` is given) in a new instance of `m` in `store`: its one result
wasmtime_val_t call(wasmtime_store_t* store, const wasmtime_module_t* m, const char* name, std::optional<std::int32_t> arg = {}) {
  wasmtime_context_t* cx = wasmtime_store_context(store);
  wasmtime_instance_t inst;
  wasm_trap_t* trap = nullptr;
  wasmtime_error_t* e = wasmtime_instance_new(cx, m, nullptr, 0, &inst, &trap);
  REQUIRE(!e);
  REQUIRE(!trap);
  wasmtime_extern_t f;
  REQUIRE(wasmtime_instance_export_get(cx, &inst, name, std::strlen(name), &f));
  wasmtime_val_t in{}, out{};
  if (arg) in.kind = WASMTIME_I32, in.of.i32 = *arg;
  e = wasmtime_func_call(cx, &f.of.func, arg ? &in : nullptr, arg ? 1 : 0, &out, 1, &trap);
  REQUIRE(!e);
  REQUIRE(!trap);
  return out;
}

struct Store {
  wasmtime_store_t* s;
  explicit Store(wasm_engine_t* e) : s(wasmtime_store_new(e, nullptr, nullptr)) {}
  ~Store() { wasmtime_store_delete(s); }
};

}  // namespace

TEST_CASE("module host: the station engine is the pinned one: no relaxed SIMD, no threads, exceptions, NaNs as computed (pb#301)",
          "[module_cache]") {
  const mc::Engine engine = mc::station_engine();
  std::string why;
  // relaxed SIMD and threads could give other bits on another CPU: a module using them doesn't compile
  CHECK_FALSE(compiled(engine.get(), kRelaxed, &why));
  CHECK_THAT(why, Catch::Matchers::ContainsSubstring("relaxed"));
  CHECK_FALSE(compiled(engine.get(), kShared, &why));
  CHECK_THAT(why, Catch::Matchers::ContainsSubstring("thread"));
  // a station module uses exceptions (the new encoding)
  CHECK(compiled(engine.get(), kThrows, &why));
  INFO(why);
  // NaNs as the CPU computes them, not canonicalised (3-5x slower on float code): the host canonicalises what it reads
  const auto nan = compiled(engine.get(), kNaN);
  REQUIRE(nan);
  const Store store(engine.get());
  const auto bits = static_cast<std::uint64_t>(call(store.s, nan.get(), "nan").of.i64);
  CHECK((bits & 0x7ff0000000000000) == 0x7ff0000000000000);  // a NaN
  CHECK(bits != kCanonicalNaN);                              // its payload kept
}

TEST_CASE("module host: a station's store holds its memory to 1 GiB (pb#301)", "[module_cache]") {
  const mc::Engine engine = mc::station_engine();
  const auto grow = compiled(engine.get(), kGrow);
  REQUIRE(grow);
  const Store store(engine.get());
  mc::limit(store.s);
  STATIC_REQUIRE(mc::kStationMemory == std::int64_t(1) << 30);
  CHECK(call(store.s, grow.get(), "grow", 16383).of.i32 == 1);  // to 16384 pages of 64 KiB: 1 GiB, allowed
  const Store other(engine.get());
  mc::limit(other.s);
  CHECK(call(other.s, grow.get(), "grow", 16384).of.i32 == -1);  // past it: memory.grow fails, as in any module out of memory
  const Store unlimited(engine.get());
  CHECK(call(unlimited.s, grow.get(), "grow", 16384).of.i32 == 1);  // the limit is the store's, set by limit()
}
