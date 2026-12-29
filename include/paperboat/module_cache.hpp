#pragma once

// The precompile cache (pb#300): a station module's machine code, compiled by Wasmtime once per machine and kept as
//   <root>/<wasmtime version>/<cpu>/<sha256 of the module>.cwasm
// so a first run compiles (under a second) and later runs load it (milliseconds). JulixBase's Wasmtime reads and
// writes the same files: the layout, the CPU key and the header are documented in docs/runtime.md ("The precompile cache").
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

// A .cwasm file is this header, then Wasmtime's bytes (the payload): it ties the file to its name, and nothing goes to
// Wasmtime's deserialize (unsafe on bytes it didn't write) unless all of it matches. ASCII lines, the last one empty:
//   paperboat-cwasm 1 / wasmtime <version> / cpu <cpu> / module <sha256> / payload <sha256> / bytes <size> / (empty)
std::string header(const Key& k, std::string_view payload);
// The payload of a .cwasm file's bytes when its header is exactly header(k, payload); nothing otherwise
std::optional<std::string_view> payload(std::string_view file, const Key& k);

// The header stops a file under another module's name, a torn or flipped one, and another Wasmtime's or cpu's. It can't
// tell a valid header around the wrong code (every field comes from the key or from the payload; only a compile ties the
// code to its module): the cache trusts its writers, this user's programs, as the station's own files are trusted.
// So nothing loads unless the .cwasm and its folders up to root are this user's and writable by no one else.
//
// The .cwasm, marked used now (prune keeps it): its file, or its payload once its header is checked (`refused` set when
// there is a file but it isn't k's, whole: another module's, Wasmtime's or cpu's, or torn); nothing when there is none
// (or not this user's alone: then a miss, and the next store makes its folders 0700 or fails)
std::optional<fs::path> find(const fs::path& root, const Key& k);
std::optional<std::string> load(const fs::path& root, const Key& k, bool* refused = nullptr);
// header(k, cwasm) and cwasm, written to a new temp file beside it (write_new), then renamed: a reader sees all of it
// or none; folders 0700
fs::path store(const fs::path& root, const Key& k, std::string_view cwasm);
// `bytes` into a file that must not exist yet (O_CREAT | O_EXCL, never through a symlink), 0600, synced to disk before
// it returns; throws, leaving no file of its own, when it can't
void write_new(const fs::path& p, std::string_view bytes);
void forget(const fs::path& root, const Key& k);  // one Wasmtime refused, before it is stored again

// A cache of builds is held to this as it takes a new one: of each group the kKept used last, and none unused for kUnused
constexpr std::size_t kKept = 20;
constexpr std::chrono::hours kUnused{24 * 30};
struct Entry {
  std::string group;
  fs::file_time_type used;
  fs::path path;
};
std::vector<fs::path> over_limit(std::vector<Entry> entries);  // the paths of those that go

struct Removed {
  fs::path path;
  std::uintmax_t bytes = 0;
  bool temp = false;  // a temp file a writer left, not a module unused
};
// The .cwasm files unused for `unused` (whatever their Wasmtime: JulixBase's may be another version), temp files a
// writer left a day ago, and the folders that leaves empty. Nothing when there is no cache.
std::vector<Removed> prune(const fs::path& root, std::chrono::hours unused = std::chrono::hours(24 * 30), bool dry_run = false);

}  // namespace paperboat::module_cache
