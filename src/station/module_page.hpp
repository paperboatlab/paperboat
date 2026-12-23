#pragma once

// The Station page over a station's module (pb#301): what paperboat-station serves. Simplicial's SDK keeps the
// protocol (core::Session, core::serve, core::main); every answer that computes a number comes from the module,
// through station ABI 2 (paperboat/system.h, the pb_page_* calls), run in Wasmtime on the station engine
// (module_cache::station_engine) with the module loaded through the precompile cache.

#include <paperboat/core/page.hpp>
#include <paperboat/core/server.hpp>

#include <bit>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "paperboat/module_cache_wasmtime.hpp"

namespace paperboat::station {

namespace fs = std::filesystem;
using json = nlohmann::json;

// A station's module, compiled for the station engine (or loaded from the precompile cache), with the descriptor
// its pb_open takes.
struct StationModule {
  module_cache::Engine engine;
  module_cache::Module module;
  std::string descriptor;  // the descriptor's text
  fs::path dir;            // the descriptor's folder: where the station's own page (station_page) is
};

// Loads `wasm` for the station engine. Throws std::runtime_error saying why it can't: a file it can't read, a module
// that isn't ABI 2, or one Wasmtime refuses (a feature the station engine leaves off: relaxed SIMD, threads).
StationModule load(const fs::path& wasm, const fs::path& descriptor, const fs::path& cache_root = module_cache::root());

// A run's copy of a recording, so that what is hashed is what is read. It is in a new temporary folder that its owner
// alone can read, removed with the snapshot.
struct SeriesSnapshot {
  fs::path root;
  fs::path path;
  std::string bytes;
  std::uint64_t byte_count = 0;
  std::string sha256;
  explicit SeriesSnapshot(fs::path p) : root(std::move(p)) {}
  SeriesSnapshot(const SeriesSnapshot&) = delete;
  SeriesSnapshot& operator=(const SeriesSnapshot&) = delete;
  SeriesSnapshot(SeriesSnapshot&& other) noexcept
      : root(std::move(other.root)),
        path(std::move(other.path)),
        bytes(std::move(other.bytes)),
        byte_count(other.byte_count),
        sha256(std::move(other.sha256)) {}
  SeriesSnapshot& operator=(SeriesSnapshot&& other) noexcept {
    if (this != &other) {
      std::error_code ec;
      fs::remove_all(root, ec);
      root = std::move(other.root);
      path = std::move(other.path);
      bytes = std::move(other.bytes);
      byte_count = other.byte_count;
      sha256 = std::move(other.sha256);
    }
    return *this;
  }
  ~SeriesSnapshot() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};
// Throws std::runtime_error when the recording can't be copied.
SeriesSnapshot snapshot_series_source(const fs::path& source);

// A page over `module`, started as `start` says (station.toml's [run], the flow file). Each page has its own
// instances of the module: one for the session's calls, one for its runs (on the run's thread), each held to the
// station's limits (module_cache::limit). Throws std::runtime_error when the module can't open its station.
std::unique_ptr<core::Page> module_page(const StationModule& module, const core::PageStart& start);

// A page for a station that can't start (its module refused, its station not opening): the handshake with nothing in
// it, and every run failed with `why` as its error, so the page says why where it shows a run's failure.
std::unique_ptr<core::Page> failed_page(std::string engine, std::string why);

// A number as it leaves the module (the hub note's NaN rule): a NaN's bits are the module's arithmetic's and differ by
// CPU, so every NaN becomes the one canonical quiet NaN (0x7ff8000000000000) before a record reaches the session.
inline double canonical(double v) { return v != v ? std::bit_cast<double>(std::uint64_t{0x7ff8000000000000}) : v; }

// What a run's failure says when the module ran out of memory: the station's limit (module_cache::kStationMemory).
std::string out_of_memory();

// What the engine in `app` accepts (QA of 0.6.0, N2): the properties of each definition of its protocol schema that
// takes no others, by name (`hello`, `log`, `ToolkitStatus`…), from <app>/share/paperboat/protocol/schema/
// paperboat-0.schema.json (a release) or <app>/protocol/schema/… (a checkout); Simplicial's core::set_schema_keys.
// Simplicial 0.3.0's refuses the hello's `server`, a toolkit's `plugin` and a log's `msg`, which this host's SDK sends.
// Empty when there is no schema to read: then every message is sent whole.
std::map<std::string, std::vector<std::string>> schema_keys(const fs::path& app);
// The app whose station this host serves: $PAPERBOAT_APP_DIR, which paperboat sets when it runs an app's command or
// session (`paperboat check` runs Simplicial's), so the engine that checks the station reads a hello it accepts.
inline constexpr const char* kAppDirEnv = "PAPERBOAT_APP_DIR";

}  // namespace paperboat::station
