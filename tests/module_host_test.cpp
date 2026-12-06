// The precompile cache through Wasmtime (paperboat::module_host; built with PAPERBOAT_WASMTIME)
#include "paperboat/module_cache_wasmtime.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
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

  // another build's, or broken; replaced as every writer must, by a rename: `again` maps the file it replaces
  std::ofstream(root / "broken", std::ios::binary) << "not machine code";
  fs::rename(root / "broken", cwasm);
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
