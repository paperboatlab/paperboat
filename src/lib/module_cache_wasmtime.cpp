#include "paperboat/module_cache_wasmtime.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace paperboat::module_cache {

namespace {

// The error's message, the error freed
std::string message(wasmtime_error_t* e) {
  wasm_byte_vec_t m;
  wasmtime_error_message(e, &m);
  std::string s(m.data, m.size);
  wasm_byte_vec_delete(&m);
  wasmtime_error_delete(e);
  return s;
}

}  // namespace

Compiled compile(wasm_engine_t* engine, std::string_view wasm, const fs::path& root) {
  const Key k = key(wasm, WASMTIME_VERSION);
  From from = From::compiled;
  bool refused = false;
  // Only a payload whose header matches k (this module, this Wasmtime, this cpu, its own sha256) reaches deserialize
  if (const auto payload = load(root, k, &refused)) {
    wasmtime_module_t* m = nullptr;
    if (wasmtime_error_t* e = wasmtime_module_deserialize(engine, reinterpret_cast<const std::uint8_t*>(payload->data()), payload->size(), &m))
      message(e), refused = true;  // Wasmtime's own refusal: another build or engine config
    else
      return {Module(m), From::cache};
  }
  if (refused) {  // compiled again below, and replaced
    forget(root, k);
    from = From::recompiled;
  }
  wasmtime_module_t* m = nullptr;
  if (wasmtime_error_t* e = wasmtime_module_new(engine, reinterpret_cast<const std::uint8_t*>(wasm.data()), wasm.size(), &m))
    throw std::runtime_error("the station's module doesn't compile: " + message(e));
  Module module(m);
  wasm_byte_vec_t bytes;
  if (wasmtime_error_t* e = wasmtime_module_serialize(m, &bytes)) {
    message(e);
    return {std::move(module), from};
  }
  try {
    store(root, k, std::string_view(bytes.data, bytes.size));
  } catch (const std::exception&) {  // a cache that can't be written: compiled each run instead
  }
  wasm_byte_vec_delete(&bytes);
  return {std::move(module), from};
}

}  // namespace paperboat::module_cache
