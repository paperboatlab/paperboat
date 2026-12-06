#pragma once

// The precompile cache (pb#300): a station module's machine code, compiled by Wasmtime once per machine and kept as
//   <root>/<wasmtime version>/<cpu>/<sha256 of the module>.cwasm
// so a first run compiles (under a second) and later runs load it (milliseconds). JulixBase's Wasmtime reads and
// writes the same files: the layout and the CPU key are documented in docs/runtime.md ("The precompile cache").
// This part has no Wasmtime in it; module_cache_wasmtime.hpp compiles and loads through it (PAPERBOAT_WASMTIME).

#include "paperboat/paths.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace paperboat::module_cache {

namespace fs = std::filesystem;

fs::path root();  // paths::home()/cache/modules

// "<arch>-<16 hex>": the architecture and a hash of what the CPU offers, so a home two machines share keeps a
// .cwasm for each instead of each recompiling over the other's. Wasmtime checks a .cwasm against the CPU it
// loads on all the same (a refused one is recompiled): the key avoids the thrash, it doesn't make anything safe.
std::string cpu();
// cpu()'s parts: the words of `features`, sorted, once each, one space between; the first 16 hex of their SHA-256
std::string cpu_key(std::string_view arch, std::string_view features);
// Linux's /proc/cpuinfo: the first processor's "flags" (x86) or "Features" (arm64) line; "" when it has neither
std::string cpu_features(std::string_view cpuinfo);

struct Key {
  std::string wasmtime;  // Wasmtime's version: another version's .cwasm never loads
  std::string cpu;       // cpu()
  std::string sha256;    // the module's bytes
};
Key key(std::string_view module, std::string_view wasmtime);  // this machine's key for a module's bytes

fs::path file(const fs::path& root, const Key& k);  // throws on a key that isn't a version, a cpu() and a SHA-256

// The .cwasm, marked used now (prune keeps it): its file (for Wasmtime to map), or its bytes; nothing when there is none
std::optional<fs::path> find(const fs::path& root, const Key& k);
std::optional<std::string> load(const fs::path& root, const Key& k);
// Written to a temp file beside it, then renamed: a reader sees all of it or none; folders 0700, the file 0600
fs::path store(const fs::path& root, const Key& k, std::string_view cwasm);
void forget(const fs::path& root, const Key& k);  // one Wasmtime refused, before it is stored again

struct Removed {
  fs::path path;
  std::uintmax_t bytes = 0;
};
// The .cwasm files unused for `unused` (whatever their Wasmtime: JulixBase's may be another version), temp files a
// writer left a day ago, and the folders that leaves empty. Nothing when there is no cache.
std::vector<Removed> prune(const fs::path& root, std::chrono::hours unused = std::chrono::hours(24 * 30), bool dry_run = false);

}  // namespace paperboat::module_cache
