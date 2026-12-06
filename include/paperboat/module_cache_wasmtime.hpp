#pragma once

// A station module through the precompile cache (module_cache.hpp): Wasmtime's compiled module, loaded from the
// cache when this machine compiled it before, else compiled and stored. Built with PAPERBOAT_WASMTIME (Wasmtime's C
// API, scripts/wasmtime.sh): the library paperboat::module_host, which a station host links (pb#300, W4).

#include "paperboat/module_cache.hpp"

#include <wasmtime.h>

#include <memory>
#include <string_view>

namespace paperboat::module_cache {

enum class From {
  cache,       // the .cwasm this machine compiled before
  compiled,    // compiled now, and stored (when the cache can be written)
  recompiled,  // the .cwasm was refused (another Wasmtime build, CPU or engine config): compiled again, replaced
};

struct ModuleDelete {
  void operator()(wasmtime_module_t* m) const { wasmtime_module_delete(m); }
};
using Module = std::unique_ptr<wasmtime_module_t, ModuleDelete>;

struct Compiled {
  Module module;
  From from = From::compiled;
};

// `wasm`'s module for `engine`. Throws (storing nothing) when Wasmtime can't compile it. A cache that can't be
// written doesn't fail the run: the module is compiled each time instead. Engines whose config differs from the
// default (the one JulixBase uses too) recompile over each other's .cwasm: use the default.
Compiled compile(wasm_engine_t* engine, std::string_view wasm, const fs::path& root = module_cache::root());

}  // namespace paperboat::module_cache
