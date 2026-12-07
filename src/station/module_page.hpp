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
#include <memory>
#include <string>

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

}  // namespace paperboat::station
