// The Station page over a station's module (module_page.hpp, pb#301).
#include "module_page.hpp"

#include <paperboat/core/board_step.hpp>
#include <paperboat/core/run.hpp>
#include <paperboat/core/sample.hpp>
#include <paperboat/paths.hpp>
#include <paperboat/sha256.hpp>
#include <paperboat/pbr/results.hpp>
#include <paperboat/system.h>
#include <paperboat/toolkit/descriptor.hpp>
#include <paperboat/toolkit/registry.hpp>
#include <paperboat/toolkit/variables.hpp>

#include <unistd.h>
#include <wasi.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace paperboat::station {

SeriesSnapshot snapshot_series_source(const fs::path& source) {
  // mkdtemp makes the folder readable by its owner alone (0700), so it is that before anything is copied in
  std::string made = (fs::temp_directory_path() / "paperboat-series-XXXXXX").string();
  if (!::mkdtemp(made.data())) throw std::runtime_error("cannot create a temporary source snapshot");
  SeriesSnapshot snapshot{fs::path(made)};
  std::error_code ec;
  if (fs::is_regular_file(source, ec)) {
    snapshot.path = snapshot.root / "source.pbr";
    fs::copy_file(source, snapshot.path, fs::copy_options::none, ec);
    if (ec) throw std::runtime_error("cannot snapshot source bytes");
    snapshot.byte_count = fs::file_size(snapshot.path, ec);
    if (ec) throw std::runtime_error("cannot measure source bytes");
    snapshot.sha256 = "sha256:" + paperboat::sha256_file(snapshot.path);
    return snapshot;
  }
  if (!fs::is_directory(source, ec)) throw std::runtime_error("the PBR source is not a file or folder");

  snapshot.path = snapshot.root / "container";
  fs::create_directory(snapshot.path);
  std::vector<fs::path> files;
  for (const auto& entry : fs::recursive_directory_iterator(source)) {
    if (entry.is_symlink()) throw std::runtime_error("the PBR source folder contains a symbolic link");
    if (entry.is_regular_file()) files.push_back(entry.path());
  }
  std::sort(files.begin(), files.end(), [&](const fs::path& a, const fs::path& b) {
    return a.lexically_relative(source).generic_string() < b.lexically_relative(source).generic_string();
  });
  const auto append_file = [&](const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read source bytes");
    std::string contents{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) throw std::runtime_error("cannot read source bytes");
    snapshot.bytes += contents;
    snapshot.byte_count += contents.size();
    const fs::path copy = snapshot.path / file.lexically_relative(source);
    fs::create_directories(copy.parent_path());
    std::ofstream out(copy, std::ios::binary | std::ios::trunc);
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!out) throw std::runtime_error("cannot snapshot source bytes");
  };
  const auto manifest = std::find(files.begin(), files.end(), source / "manifest.toml");
  if (manifest == files.end()) throw std::runtime_error("the PBR source folder has no manifest.toml");
  // A folder-form PBR has no archive byte stream; the manifest's named parts followed by their exact bytes form its
  // stable source byte sequence.
  append_file(*manifest);
  for (const fs::path& file : files)
    if (file != *manifest) append_file(file);
  snapshot.sha256 = "sha256:" + pbr::sha256_hex(snapshot.bytes);
  return snapshot;
}

namespace {

namespace tk = paperboat::toolkit;

std::string message_of(wasmtime_error_t* error, wasm_trap_t* trap) {
  wasm_byte_vec_t text;
  if (error) {
    wasmtime_error_message(error, &text);
    wasmtime_error_delete(error);
  } else {
    wasm_trap_message(trap, &text);
    wasm_trap_delete(trap);
  }
  std::string out(text.data, text.size);
  wasm_byte_vec_delete(&text);
  while (!out.empty() && (out.back() == '\0' || out.back() == '\n')) out.pop_back();
  return out;
}

void check(wasmtime_error_t* error, const std::string& what) {
  if (error) throw std::runtime_error(what + ": " + message_of(error, nullptr));
}

std::string read_file(const fs::path& path, const char* what) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error(std::string("can't read the station's ") + what + " " + path.string());
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A station's folder may have come with a hub: neither file is read through a link out of that folder. It is the nearest
// one above the descriptor with a station.toml (a descriptor may lie in a folder of its own), else the descriptor's. A
// module kept elsewhere (a read-only station's) is the caller's own.
void refuse_links_out(const fs::path& wasm, const fs::path& descriptor) {
  const fs::path file = fs::absolute(descriptor).lexically_normal();
  fs::path folder = file.parent_path();
  std::error_code ec;
  for (fs::path at = folder; at != at.parent_path(); at = at.parent_path())
    if (fs::is_regular_file(at / "station.toml", ec)) {
      folder = at;
      break;
    }
  for (const fs::path& f : {file, fs::absolute(wasm).lexically_normal()}) {
    const fs::path rel = f.lexically_relative(folder);
    if (rel.empty() || *rel.begin() == "..") continue;
    if (const fs::path link = paths::link_out(folder, rel); !link.empty())
      throw std::runtime_error((folder / link).string() + " is a link that leads out of the station's folder");
  }
}

// The module stopped inside a call (a trap: out of bounds, unreachable, its stack), or Wasmtime refused the call.
struct Trapped : std::runtime_error {
  using std::runtime_error::runtime_error;
};

wasmtime_val_t I(int32_t v) {
  wasmtime_val_t x;
  x.kind = WASMTIME_I32;
  x.of.i32 = v;
  return x;
}
wasmtime_val_t F(double v) {
  wasmtime_val_t x;
  x.kind = WASMTIME_F64;
  x.of.f64 = v;
  return x;
}

// What a page's run gives the module as it goes, and what it hears back (the host's imports, during pb_page_run).
struct RunHooks {
  const core::Emit& emit;
  const core::Records& records;
  const core::LiveRun& live;
  const std::stop_token& stop;
  std::optional<tk::KeySet> keys_sent = std::nullopt;
  bool out_of_memory = false;
  // where a model runs behind a board's pins (live.board): the pins that the board's block reads and writes
  std::size_t board_reads = 0, board_writes = 0;
  // What the run's samples point into, alive while the run lasts: a core::Sample's node and port are views
  // (simplicial#410), and its components a pointer. The module's names by their index in the run, once read; a
  // vector's component names and units by theirs; and the series of each (node, port), by their names' indices.
  std::map<uint32_t, std::string> names = {};
  std::deque<tk::PortDef> components = {};
  std::map<uint32_t, const tk::PortDef*> component_of = {};
  std::map<std::pair<uint32_t, uint32_t>, uint32_t> series = {};
};

// The station's files, as a module sees them (pb#392): its folder read-only as /, so a file param named relative to
// the station (data/in.json: the module's catalog has no folder of its own, and WASI's working folder is /) reads
// it, and its output/ folder read-write as /output, made when the station starts if it can be (a read-only station,
// an example's, has none, and writing there fails). Nothing else: a path outside the folder, absolute, with .. or
// through a symlink that leads out, is one WASI can't open, and the block's own error names it. An output/ that is a
// symlink isn't given (it could lead anywhere, writable): writing there fails, and the host says why on stderr.
void preopen_station(wasi_config_t* wasi, const fs::path& dir) {
  if (dir.empty()) return;
  std::error_code ec;
  const fs::path folder = fs::weakly_canonical(fs::absolute(dir, ec), ec);
  if (ec || !fs::is_directory(folder, ec)) return;
  if (!wasi_config_preopen_dir(wasi, folder.string().c_str(), "/", false))
    throw std::runtime_error("can't give the station's module its folder " + folder.string());
  const fs::path output = folder / "output";
  if (fs::is_symlink(output, ec)) {
    std::cerr << "paperboat-station: " << output.string() << " is a symlink, so the station's module can't write there: make it a folder\n";
    return;
  }
  fs::create_directories(output, ec);
  if (fs::is_directory(output, ec) && !wasi_config_preopen_dir(wasi, output.string().c_str(), "/output", true))
    throw std::runtime_error("can't give the station's module its folder " + (folder / "output").string());
}

// One instance of a station's module in a store of its own (Wasmtime's stores are one thread's at a time): opened on
// its station, with one page.
class Instance {
 public:
  Instance(const StationModule& m, const core::PageStart& start) {
    store_ = wasmtime_store_new(m.engine.get(), nullptr, nullptr);
    cx_ = wasmtime_store_context(store_);
    module_cache::limit(store_);
    // WASI with stderr, the clocks and the station's files (pb#392), nothing else: no environment, no arguments
    wasi_config_t* wasi = wasi_config_new();
    wasi_config_inherit_stderr(wasi);
    preopen_station(wasi, m.dir);
    check(wasmtime_context_set_wasi(cx_, wasi), "WASI");
    linker_ = wasmtime_linker_new(m.engine.get());
    check(wasmtime_linker_define_wasi(linker_), "WASI");
    define("input", {WASM_I32, WASM_I32, WASM_F64}, {WASM_F64}, &on_input);
    define("emit", {WASM_I32, WASM_I32, WASM_I32}, {}, &on_emit);
    define("records", {WASM_I32, WASM_I32}, {}, &on_records);
    define("poll", {WASM_I32}, {WASM_I32}, &on_poll);
    wasm_trap_t* trap = nullptr;
    check(wasmtime_linker_instantiate(linker_, cx_, m.module.get(), &instance_, &trap), "the station's module can't start");
    if (trap) throw std::runtime_error("the station's module can't start: " + message_of(nullptr, trap));
    wasmtime_extern_t memory;
    if (!wasmtime_instance_export_get(cx_, &instance_, "memory", 6, &memory) || memory.kind != WASMTIME_EXTERN_MEMORY)
      throw std::runtime_error("the station's module has no memory: it isn't a station module");
    memory_ = memory.of.memory;
    call("_initialize", {});
    if (const int32_t abi = i32("pb_abi", {}); abi < 2)
      throw std::runtime_error("the station's module was built for station ABI " + std::to_string(abi) +
                               "; paperboat-station needs ABI 2: build it again (paperboat module build <station>)");
    const int32_t d = put(m.descriptor);
    if (i32("pb_open", {I(d), I(static_cast<int32_t>(m.descriptor.size()))}) != PB_OK)
      throw std::runtime_error("the station didn't open: " + error());
    free(d);
    const std::string psf = start.psf.is_null() ? "" : start.psf.dump(), run = start.run.is_null() ? "" : start.run.dump();
    const int32_t p = put(psf), r = put(run);
    page_ = i32("pb_page_new", {I(p), I(static_cast<int32_t>(psf.size())), I(r), I(static_cast<int32_t>(run.size()))});
    free(p);
    free(r);
    if (page_ <= 0) throw std::runtime_error("the station's page didn't start: " + error());
  }
  ~Instance() {
    if (linker_) wasmtime_linker_delete(linker_);
    if (store_) wasmtime_store_delete(store_);
  }
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;

  int32_t page() const { return page_; }
  bool broken() const { return broken_; }

  bool runs_behind_pins() { return has_function("pb_run_board"); }

  bool has_page_data() {
    return has_function("pb_page_data") && has_function("pb_page_data_discard");
  }

  void page_data(const std::string& node, const std::vector<double>& times, const std::vector<double>& values,
                 uint32_t rows, uint32_t columns, int32_t interpolation) {
    if (rows == 0 || columns == 0 || rows > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
        columns > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) || rows != times.size() ||
        static_cast<std::size_t>(rows) > std::numeric_limits<std::size_t>::max() / columns ||
        values.size() != static_cast<std::size_t>(rows) * columns)
      throw std::runtime_error("the station's module input has invalid dimensions");
    std::vector<int32_t> allocated;
    struct Release {
      Instance& instance;
      std::vector<int32_t>& addresses;
      ~Release() {
        for (const int32_t address : addresses) {
          try {
            instance.free(address);
          } catch (...) {
            // A trapped module is replaced before another run; its store owns these allocations meanwhile.
          }
        }
      }
    } release{*this, allocated};
    const auto put_bytes = [&](const void* bytes, size_t count) {
      const int32_t address = put(std::string_view(static_cast<const char*>(bytes), count));
      if (address) allocated.push_back(address);
      return address;
    };
    const int32_t name = put(node);
    if (name) allocated.push_back(name);
    const int32_t t = put_bytes(times.data(), times.size() * sizeof(double));
    const int32_t v = put_bytes(values.data(), values.size() * sizeof(double));
    const int32_t status = i32("pb_page_data", {I(page_), I(name), I(static_cast<int32_t>(node.size())), I(t), I(v),
                                                I(static_cast<int32_t>(rows)), I(static_cast<int32_t>(columns)),
                                                I(interpolation)});
    if (status != PB_OK) throw std::runtime_error("pb_page_data: " + error());
  }

  void discard_page_data() {
    if (i32("pb_page_data_discard", {I(page_)}) != PB_OK) throw std::runtime_error("pb_page_data_discard: " + error());
  }

  // A pb_page_* call whose answer is text, parsed. Throws Trapped, or std::runtime_error with pb_error for a refusal.
  json answer(const char* name, std::initializer_list<std::string_view> texts, std::initializer_list<wasmtime_val_t> after = {}) {
    std::vector<int32_t> placed;
    std::vector<wasmtime_val_t> args = {I(page_)};
    for (const auto t : texts) {
      placed.push_back(put(t));
      args.push_back(I(placed.back()));
      args.push_back(I(static_cast<int32_t>(t.size())));
    }
    args.insert(args.end(), after.begin(), after.end());
    const int32_t at = call(name, args)->of.i32;
    for (const int32_t p : placed) free(p);
    if (at == 0) throw std::runtime_error(error());
    return json::parse(text(at));
  }

  // pb_page_run, its hooks given to the host's imports as it goes. Returns its status.
  int32_t run(RunHooks& hooks, const std::string& id, const std::string& graph, const std::string& station, const std::string& variables,
              const std::string& settings, bool paced) {
    hooks_ = &hooks;
    struct Clear {
      RunHooks*& h;
      ~Clear() { h = nullptr; }
    } clear{hooks_};
    std::vector<int32_t> placed;
    std::vector<wasmtime_val_t> args = {I(page_)};
    for (const std::string* t : {&id, &graph, &station, &variables, &settings}) {
      placed.push_back(put(*t));
      args.push_back(I(placed.back()));
      args.push_back(I(static_cast<int32_t>(t->size())));
    }
    args.push_back(I(paced ? 1 : 0));
    const int32_t status = call("pb_page_run", args)->of.i32;
    for (const int32_t p : placed) free(p);
    return status;
  }

  std::string error() { return text(i32("pb_error", {})); }

 private:
  using Callback = wasm_trap_t* (*)(void*, wasmtime_caller_t*, const wasmtime_val_t*, size_t, wasmtime_val_t*, size_t);

  void define(const char* name, std::initializer_list<wasm_valkind_t> params, std::initializer_list<wasm_valkind_t> results, Callback fn) {
    wasm_valtype_vec_t p, r;
    wasm_valtype_vec_new_uninitialized(&p, params.size());
    wasm_valtype_vec_new_uninitialized(&r, results.size());
    size_t i = 0;
    for (const auto k : params) p.data[i++] = wasm_valtype_new(k);
    i = 0;
    for (const auto k : results) r.data[i++] = wasm_valtype_new(k);
    wasm_functype_t* type = wasm_functype_new(&p, &r);
    wasmtime_error_t* e = wasmtime_linker_define_func(linker_, "paperboat_host", 14, name, std::strlen(name), type, fn, this, nullptr);
    wasm_functype_delete(type);
    check(e, std::string("paperboat_host.") + name);
  }

  std::optional<wasmtime_val_t> call(const char* name, std::span<const wasmtime_val_t> args) {
    wasmtime_extern_t f;
    if (!wasmtime_instance_export_get(cx_, &instance_, name, std::strlen(name), &f) || f.kind != WASMTIME_EXTERN_FUNC)
      throw std::runtime_error(std::string("the station's module has no ") + name + ": it isn't a station module");
    wasm_functype_t* type = wasmtime_func_type(cx_, &f.of.func);
    const size_t n = wasm_functype_results(type)->size;
    wasm_functype_delete(type);
    wasmtime_val_t result{};
    wasm_trap_t* trap = nullptr;
    if (wasmtime_error_t* e = wasmtime_func_call(cx_, &f.of.func, args.data(), args.size(), &result, n, &trap)) {
      broken_ = true;
      throw Trapped(message_of(e, nullptr));
    }
    if (trap) {
      broken_ = true;
      throw Trapped(message_of(nullptr, trap));
    }
    if (n == 0) return std::nullopt;
    return result;
  }
  bool has_function(const char* name) {
    wasmtime_extern_t function;
    return wasmtime_instance_export_get(cx_, &instance_, name, std::strlen(name), &function) &&
           function.kind == WASMTIME_EXTERN_FUNC;
  }
  std::optional<wasmtime_val_t> call(const char* name, std::initializer_list<wasmtime_val_t> args) {
    return call(name, std::span<const wasmtime_val_t>(args.begin(), args.size()));
  }
  int32_t i32(const char* name, std::initializer_list<wasmtime_val_t> args) { return call(name, args)->of.i32; }

  uint8_t* data() { return wasmtime_memory_data(cx_, &memory_); }
  size_t size() { return wasmtime_memory_data_size(cx_, &memory_); }
  void bounds(int64_t at, size_t n) {
    if (at < 0 || static_cast<size_t>(at) > size() || n > size() - static_cast<size_t>(at))
      throw std::runtime_error("the station's module gave a place outside its memory");
  }
  // Text into the module's memory (pb_alloc): its address there, 0 for none.
  int32_t put(std::string_view t) {
    if (t.empty()) return 0;
    if (t.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max()))
      throw std::runtime_error("the station's module input is too large");
    const int32_t at = i32("pb_alloc", {I(static_cast<int32_t>(t.size()))});
    if (at == 0) throw std::runtime_error("the station's module has no memory left for " + std::to_string(t.size()) + " bytes");
    bounds(at, t.size());
    std::memcpy(data() + at, t.data(), t.size());
    return at;
  }
  void free(int32_t at) {
    if (at) call("pb_free", {I(at)});
  }
  std::string text(int32_t at) {
    if (at == 0) return {};
    bounds(at, 0);
    const auto* begin = reinterpret_cast<const char*>(data() + at);
    const auto* end = static_cast<const char*>(std::memchr(begin, '\0', size() - static_cast<size_t>(at)));
    if (!end) throw std::runtime_error("the station's module gave text with no end");
    return {begin, end};
  }

  // A host function's caller: calls back into the module go through its context while the host function runs.
  struct Inside {
    Instance& in;
    wasmtime_context_t* outer;
    Inside(Instance& instance, wasmtime_caller_t* caller) : in(instance), outer(instance.cx_) { in.cx_ = wasmtime_caller_context(caller); }
    ~Inside() { in.cx_ = outer; }
  };
  template <class F>
  static wasm_trap_t* guarded(void* env, wasmtime_caller_t* caller, F&& f) {
    auto& self = *static_cast<Instance*>(env);
    try {
      const Inside inside(self, caller);
      f(self);
      return nullptr;
    } catch (const std::exception& e) {
      const std::string why = std::string("paperboat-station: ") + e.what();
      return wasmtime_trap_new(why.data(), why.size());
    }
  }

  // paperboat_host.input: a system run's callback input, which a page never asks for, or, as input PB_INPUT_BOARD, a
  // step of the board while the module computes the model behind its pins (paperboat/system.h): 0, the step is done.
  static wasm_trap_t* on_input(void* env, wasmtime_caller_t* caller, const wasmtime_val_t* args, size_t, wasmtime_val_t* results, size_t) {
    const bool board = args[1].of.i32 == PB_INPUT_BOARD;
    results[0] = F(board ? 1.0 : 0.0);
    if (!board) return nullptr;
    return guarded(env, caller, [&](Instance& self) {
      if (!self.hooks_ || !self.hooks_->live.board) return;
      const RunHooks& h = *self.hooks_;
      const int32_t at = self.i32("pb_run_board", {I(args[0].of.i32)});
      if (at == 0) throw std::runtime_error("pb_run_board: " + self.error());
      std::vector<double> step(h.board_reads + h.board_writes);
      self.bounds(at, step.size() * sizeof(double));
      std::memcpy(step.data(), self.data() + at, h.board_reads * sizeof(double));
      if (!h.live.board(args[2].of.f64, std::span(step).first(h.board_reads), std::span(step).subspan(h.board_reads))) return;
      std::memcpy(self.data() + at + h.board_reads * sizeof(double), step.data() + h.board_reads, h.board_writes * sizeof(double));
      results[0] = F(0.0);
    });
  }

  static wasm_trap_t* on_emit(void* env, wasmtime_caller_t* caller, const wasmtime_val_t* args, size_t, wasmtime_val_t*, size_t) {
    return guarded(env, caller, [&](Instance& self) {
      if (!self.hooks_) return;
      const int32_t at = args[1].of.i32, n = args[2].of.i32;
      self.bounds(at, static_cast<size_t>(n));
      json m = json::parse(std::string_view(reinterpret_cast<const char*>(self.data() + at), static_cast<size_t>(n)));
      // memory the module couldn't have, in a module its 1 GiB: the engine's words for it, or the C++ library's in a module
      // built with an older SDK
      const std::string text = m.value("type", "") == "log" && m.value("level", "") == "error" ? m.value("text", "") : "";
      if (text == core::kOutOfMemory || text.find("bad_alloc") != std::string::npos) {
        m["text"] = out_of_memory();
        self.hooks_->out_of_memory = true;
      }
      if (m.value("type", "") == "run.finished" && self.hooks_->out_of_memory) m["error"] = out_of_memory();
      self.hooks_->emit(m);
    });
  }

  static wasm_trap_t* on_records(void* env, wasmtime_caller_t* caller, const wasmtime_val_t* args, size_t, wasmtime_val_t*, size_t) {
    return guarded(env, caller, [&](Instance& self) {
      if (!self.hooks_) return;
      const int32_t run = args[0].of.i32, count = args[1].of.i32;
      if (count <= 0) return;
      const int32_t records = self.i32("pb_run_record_data", {I(run)}), values = self.i32("pb_run_values", {I(run)});
      const std::string text = self.text(self.i32("pb_run_text", {I(run)}));
      self.bounds(records, static_cast<size_t>(count) * sizeof(pb_record));
      RunHooks& h = *self.hooks_;
      const auto name = [&](uint32_t i) -> const std::string& {
        auto it = h.names.find(i);
        if (it == h.names.end()) it = h.names.emplace(i, self.text(self.i32("pb_run_name", {I(run), I(static_cast<int32_t>(i))}))).first;
        return it->second;
      };
      std::vector<core::Sample> samples;
      samples.reserve(static_cast<size_t>(count));
      for (int32_t i = 0; i < count; ++i) {
        pb_record r;
        std::memcpy(&r, self.data() + records + static_cast<size_t>(i) * sizeof r, sizeof r);
        // one name index is one name in a run, so a (node, port) pair of indices is its series
        const uint32_t series = h.series.try_emplace({r.node, r.port}, static_cast<uint32_t>(h.series.size())).first->second;
        core::Sample s{.node = name(r.node), .port = name(r.port), .t = r.t, .index = (r.kind & PB_RECORD_INDEX) != 0, .series = series};
        const uint32_t kind = r.kind & ~PB_RECORD_INDEX;
        if (kind == PB_RECORD_NUMBER) {
          self.bounds(values + static_cast<int64_t>(r.first) * 8, 8);
          double v;
          std::memcpy(&v, self.data() + values + static_cast<size_t>(r.first) * 8, 8);
          s.v = canonical(v);
        } else if (kind == PB_RECORD_VECTOR) {
          self.bounds(values + static_cast<int64_t>(r.first) * 8, static_cast<size_t>(r.count) * 8);
          std::vector<double> v(r.count);
          std::memcpy(v.data(), self.data() + values + static_cast<size_t>(r.first) * 8, static_cast<size_t>(r.count) * 8);
          for (double& x : v) x = canonical(x);
          s.v = std::move(v);
        } else {
          if (static_cast<size_t>(r.first) + r.count > text.size()) throw std::runtime_error("a record's text is outside the run's");
          s.v = text.substr(r.first, r.count);
        }
        if (r.components != PB_NONE) {
          auto it = h.component_of.find(r.components);
          if (it == h.component_of.end()) {
            tk::PortDef& port = h.components.emplace_back();
            for (const auto& c : json::parse(name(r.components))) port.components.push_back({.id = c.value("id", ""), .unit = c.value("unit", "")});
            it = h.component_of.emplace(r.components, &port).first;
          }
          s.components = it->second;
        }
        samples.push_back(std::move(s));
      }
      if (h.records) h.records(samples);
      else
        for (const auto& s : samples) h.emit(core::signal_message(s));
    });
  }

  // paperboat_host.poll: what the page sent since (the keys held down, changed variables, a new speed), given back into
  // the run; non-zero when the session stopped it.
  static wasm_trap_t* on_poll(void* env, wasmtime_caller_t* caller, const wasmtime_val_t* args, size_t, wasmtime_val_t* results, size_t) {
    results[0] = I(0);
    return guarded(env, caller, [&](Instance& self) {
      if (!self.hooks_) return;
      RunHooks& h = *self.hooks_;
      const int32_t run = args[0].of.i32;
      const auto give = [&](const char* name, const std::string& text) {
        const int32_t at = self.put(text);
        const int32_t status = self.i32(name, {I(run), I(at), I(static_cast<int32_t>(text.size()))});
        self.free(at);
        if (status != PB_OK) throw std::runtime_error(std::string(name) + ": " + self.error());
      };
      if (h.live.keys) {
        tk::KeySet keys = h.live.keys();
        if (!h.keys_sent || *h.keys_sent != keys) {
          give("pb_page_keys", json(keys).dump());
          h.keys_sent = std::move(keys);
        }
      }
      if (h.live.tune)
        if (const auto vars = h.live.tune()) give("pb_page_tune", vars->dump());
      if (h.live.speed)
        if (const auto speed = h.live.speed()) {
          if (self.i32("pb_page_speed", {I(run), F(*speed)}) != PB_OK) throw std::runtime_error("pb_page_speed: " + self.error());
        }
      results[0] = I(h.stop.stop_requested() ? 1 : 0);
    });
  }

  wasmtime_store_t* store_ = nullptr;
  wasmtime_context_t* cx_ = nullptr;
  wasmtime_linker_t* linker_ = nullptr;
  wasmtime_instance_t instance_{};
  wasmtime_memory_t memory_{};
  int32_t page_ = 0;
  bool broken_ = false;
  RunHooks* hooks_ = nullptr;
};

// The pins that the board's block of a run reads and writes: the ports that its params `names` and `gives` list.
std::pair<std::size_t, std::size_t> board_pins(const json& graph) {
  if (graph.is_object())
    for (const json& node : graph.value("nodes", json::array()))
      if (node.value("type", "") == core::kBoardType) {
        const json& params = node.at("params");
        return {tk::parse_names(params.value("names", "")).size(), tk::parse_names(params.value("gives", "")).size()};
      }
  return {};
}

core::PageError page_error(const json& out) {
  const auto kind = out.value("kind", "") == "variables" ? core::PageError::Kind::variables : core::PageError::Kind::station;
  return core::PageError(kind, out.value("error", ""), out.value("at", json()));
}

// The run settings pb_page_info gives, as the session keeps them.
core::RunSettings run_settings(const json& run) {
  core::RunSettings s = core::with_overrides(core::RunSettings{}, run);
  s.mode = run.value("mode", "clock") == "once" ? core::RunSettings::Mode::Once : core::RunSettings::Mode::Clock;
  return s;
}

void say_failed(const core::Emit& emit, const std::string& id, const std::string& why) {
  emit({{"type", "log"}, {"level", "error"}, {"text", why}});
  emit({{"type", "run.finished"}, {"run", id}, {"status", "failed"}, {"error", why}});
}

struct PageSeriesData {
  std::string node, file, signal, source_sha256;
  fs::path source_file;
  std::uint64_t source_bytes = 0;
  std::vector<double> times, values;
  uint32_t rows = 0, columns = 0;
  int32_t interpolation = PB_TABLE_LINEAR;
};

bool under(const fs::path& path, const fs::path& root) {
  const fs::path relative = path.lexically_relative(root);
  return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}

// The hub a flow is in (the nearest folder above with .paperboat/hub.toml), else its own folder
fs::path hub_or_folder(const fs::path& folder) {
  std::error_code ec;
  for (fs::path at = folder; !at.empty(); at = at.parent_path()) {
    if (fs::is_regular_file(at / ".paperboat" / "hub.toml", ec)) return at;
    if (at == at.parent_path()) break;
  }
  return folder;
}

// The file a From series names, from its flow's folder (`base`), and only inside `within`. The flow's folder and the
// file get the one answer when either can't be resolved or is outside, whether or not anything is there.
fs::path series_file(const fs::path& base, const fs::path& within, const std::string& file, const std::string& node,
                     const std::string& signal) {
  const std::string what = "From series " + node + ": file '" + file + "' for signal '" + signal + "'";
  const fs::path requested(file);
  if (requested.empty() || requested.is_absolute()) throw std::runtime_error(what + " must be a relative path");
  std::error_code ec;
  const fs::path root = fs::canonical(within, ec);
  if (ec) throw std::runtime_error(what + " cannot be read: its hub is unavailable");
  const std::string outside = what + " must be in the hub";
  const fs::path from = fs::canonical(base, ec);
  if (ec || !under(from, root) || !fs::is_directory(from, ec)) throw std::runtime_error(outside);
  const fs::path path = fs::weakly_canonical(from / requested, ec);
  if (ec || !under(path, root)) throw std::runtime_error(outside);
  if (!fs::is_regular_file(path, ec) && !fs::is_directory(path, ec)) throw std::runtime_error(what + " cannot be read");
  return path;
}

double series_value(const pbr::Datum& value, const std::string& file, const std::string& signal, std::size_t row) {
  if (const auto* x = std::get_if<double>(&value)) return *x;
  if (const auto* x = std::get_if<std::int64_t>(&value)) {
    constexpr int64_t kLargestExactInteger = INT64_C(9007199254740992);
    if (*x < -kLargestExactInteger || *x > kLargestExactInteger)
      throw std::runtime_error("file '" + file + "' signal '" + signal + "' row " + std::to_string(row) +
                               " has an integer that cannot be represented exactly by the station ABI");
    return static_cast<double>(*x);
  }
  if (const auto* x = std::get_if<bool>(&value)) return *x ? 1.0 : 0.0;
  throw std::runtime_error("file '" + file + "' signal '" + signal + "' row " + std::to_string(row) +
                           " has a missing or non-numeric value");
}

PageSeriesData read_page_series(const fs::path& path, std::string node, std::string file, std::string signal) {
  PageSeriesData out;
  out.node = std::move(node);
  out.file = std::move(file);
  out.source_file = path;
  out.signal = std::move(signal);
  try {
    const SeriesSnapshot snapshot = snapshot_series_source(path);
    out.source_bytes = snapshot.byte_count;
    out.source_sha256 = snapshot.sha256;
    const pbr::Results results = pbr::Results::open(snapshot.path);
    const pbr::Value* entry = results.signal(out.signal);
    if (!entry) throw std::runtime_error("no signal '" + out.signal + "'");
    const pbr::Series series = results.series(out.signal);
    if (series.t.empty() || series.value.empty()) throw std::runtime_error("signal '" + out.signal + "' has no samples");
    const std::size_t width = series.value.front().size();
    if (width == 0 || width > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()) ||
        series.t.size() > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
      throw std::runtime_error("signal '" + out.signal + "' has dimensions the station ABI cannot represent");
    if (series.value.size() != series.t.size()) throw std::runtime_error("signal '" + out.signal + "' has inconsistent row counts");
    if (series.t.size() > std::numeric_limits<std::size_t>::max() / width)
      throw std::runtime_error("signal '" + out.signal + "' is too large for the station ABI");
    out.columns = static_cast<uint32_t>(width);
    out.times.reserve(series.t.size());
    out.values.reserve(series.t.size() * width);
    for (std::size_t row = 0; row < series.value.size(); ++row) {
      const auto& cells = series.value[row];
      if (cells.size() != width) throw std::runtime_error("signal '" + out.signal + "' has inconsistent row widths");
      // a row of its table where only the table's other signals were sampled
      if (std::ranges::all_of(cells, [](const pbr::Datum& v) { return std::holds_alternative<std::monostate>(v); })) continue;
      out.times.push_back(series.t[row]);
      for (const pbr::Datum& value : cells) out.values.push_back(series_value(value, out.file, out.signal, row));
    }
    if (out.times.empty()) throw std::runtime_error("signal '" + out.signal + "' has no samples");
    out.rows = static_cast<uint32_t>(out.times.size());
    const std::string interpolation = entry->string_or("interpolation", "linear");
    if (interpolation == "linear") out.interpolation = PB_TABLE_LINEAR;
    else if (interpolation == "hold" || interpolation == "zoh") out.interpolation = PB_TABLE_HOLD;
    else throw std::runtime_error("signal '" + out.signal + "' has unsupported interpolation '" + interpolation + "'");
  } catch (const std::exception& e) {
    const std::string detail = e.what();
    if (detail.find("From series ") == 0) throw;
    throw std::runtime_error("From series " + out.node + ": file '" + out.file + "', signal '" + out.signal + "': " + detail);
  }
  return out;
}

std::vector<PageSeriesData> series_inputs(const json& graph, const json& variables, const fs::path& descriptor_dir, const fs::path& initial_flow) {
  if (!graph.is_object()) return {};
  fs::path base;  // the saved flow's folder; a flow never saved reads the station's own files
  if (const auto it = graph.find("flow_dir"); it != graph.end() && it->is_string() && !it->get<std::string>().empty()) {
    base = it->get<std::string>();
    if (!base.is_absolute()) throw std::runtime_error("the saved flow folder is not an absolute path");
  } else if (!initial_flow.empty()) {
    base = initial_flow.parent_path();
  }
  // A flow reads inside its hub. A shared station (PAPERBOAT_STATION_TOKEN) is told the hub by the share app
  // (PAPERBOAT_STATION_ROOT): the folder of the flow it is sent is a guest's word.
  fs::path within;
  if (base.empty()) {
    base = within = descriptor_dir;
  } else if (std::getenv("PAPERBOAT_STATION_TOKEN")) {
    const char* shared = std::getenv("PAPERBOAT_STATION_ROOT");
    within = shared ? shared : "";
  } else {
    within = hub_or_folder(base);
  }
  std::vector<PageSeriesData> out;
  for (const auto& node : graph.value("nodes", json::array())) {
    if (!node.is_object() || node.value("commented", false)) continue;
    const std::string id = node.value("id", "");
    const std::string type = node.value("type", "");
    const json params = node.value("params", json::object());
    if (!params.is_object()) continue;
    const bool named_source = type == "from_series" || type == "base/from_series";
    if (!named_source) continue;
    // either may be a station variable's, resolved here as the module resolves a block's params (#36)
    const auto text = [&](const char* param, const char* kind) -> std::string {
      const auto given = params.find(param);
      json value = given == params.end() ? json() : *given;
      if (paperboat::toolkit::is_reference(value)) {
        const paperboat::toolkit::ParamDef def{.id = param, .type = kind};
        value = paperboat::toolkit::Variables(variables.is_null() ? json::array() : variables).value_for(value, def, id);
      }
      if (!value.is_string()) throw std::runtime_error("From series " + id + ": file and signal must both be text values");
      return value.get<std::string>();
    };
    const std::string file_name = text("file", "file"), signal_name = text("signal", "text");
    const fs::path path = series_file(base, within, file_name, id, signal_name);
    out.push_back(read_page_series(path, id, file_name, signal_name));
  }
  return out;
}

class ModulePage final : public core::Page {
 public:
  ModulePage(const StationModule& m, const core::PageStart& start) : module_(m), start_(start), ui_(std::make_unique<Instance>(m, start)) {
    const json i = ui_->answer("pb_page_info", {});
    info_ = {.engine = i.value("engine", ""),
             .domain = i.value("domain", ""),
             .dir = m.dir,
             .station_page = i.value("station_page", ""),
             .run = run_settings(i.value("run", json::object())),
             .missing_imports = i.value("missing_imports", std::vector<std::string>{}),
             .station = i.value("station", json()),
             .variables = i.value("variables", json::array()),
             .initial_psf = start.psf,
             .initial_psf_name = start.psf_name,
             .rebuilds = false};  // its module is built in Paperboat's build image: a restart only relaunches the host
  }

  const core::PageInfo& info() const override { return info_; }

  core::PageHello hello() override {
    const json h = ui("pb_page_hello", {});
    describe(h.value("catalog", json()));
    return {.station_view = h.value("station_view", json()), .flows = h.value("flows", json()), .catalog = h.value("catalog", json()), .graph = h.value("graph", json())};
  }

  // A board's program is written here, of the built-in blocks and of what the module's catalog says of the station's
  // own: their code is in the module, which computes them when they are the model behind the board's pins.
  const core::Station* station() const override { return board_ ? &*board_ : nullptr; }

  std::vector<json> show(const json& station, const json& variables, bool report) override {
    json out;
    try {
      out = ui("pb_page_show", {station.dump(), variables.dump()}, {I(report ? 1 : 0)});
    } catch (const std::exception& e) {
      throw core::PageError(core::PageError::Kind::station, e.what());
    }
    if (out.contains("error")) throw page_error(out);
    return out.value("messages", std::vector<json>{});
  }

  json values(const json& variables) override {
    json out;
    try {
      out = ui("pb_page_values", {variables.dump()});
    } catch (const std::exception& e) {
      throw core::PageError(core::PageError::Kind::variables, e.what());
    }
    if (out.contains("error")) throw page_error(out);
    return out.value("values", json::object());
  }

  json analyse(const json& request, const json& station, const json& variables) override {
    try {
      return ui("pb_page_analyse", {request.dump(), station.dump(), variables.dump()});
    } catch (const std::exception& e) {
      return {{"type", "analysis.result"}, {"id", request.value("id", json())}, {"analysis", request.value("analysis", json())}, {"error", e.what()}};
    }
  }

  core::FlowStart flow_start(const json& psf) override {
    const json out = ui("pb_page_flow_start", {psf.is_null() ? std::string() : psf.dump()});
    if (out.contains("error")) throw std::invalid_argument(out.value("error", ""));
    return {.graph = out.value("graph", json()), .station = out.value("station", json()), .variables = out.value("variables", json::array()), .run = out.value("run", json()), .misfits = out.value("misfits", std::vector<std::string>{})};
  }

  std::string run(const std::string& id, const json& graph, const json& station, const json& variables, const json& settings,
                  const core::Emit& emit, const core::Records& records, const core::LiveRun& live, const std::stop_token& stop) override {
    std::lock_guard lock(run_mutex_);
    try {
      if (!runner_ || runner_->broken()) {
        runner_.reset();
        runner_ = std::make_unique<Instance>(module_, start_);
      }
    } catch (const std::exception& e) {
      emit({{"type", "run.started"}, {"run", id}});
      say_failed(emit, id, e.what());
      return "failed";
    }
    RunHooks hooks{.emit = emit, .records = records, .live = live, .stop = stop};
    if (live.board) std::tie(hooks.board_reads, hooks.board_writes) = board_pins(graph);
    int32_t status = PB_E_FAILED;
    bool staged = false;
    const auto discard = [&] {
      if (!staged || !runner_ || runner_->broken()) return;
      runner_->discard_page_data();
      staged = false;
    };
    try {
      {
        const std::vector<PageSeriesData> inputs = series_inputs(graph, variables, module_.dir, this->initial_flow);
        if (!inputs.empty() && !runner_->has_page_data())
          throw std::runtime_error(
              "this station module cannot run a From series block: it lacks the optional ABI 3 "
              "pb_page_data and pb_page_data_discard exports; rebuild the module with series page inputs");
        for (const PageSeriesData& input : inputs) {
          runner_->page_data(input.node, input.times, input.values, input.rows, input.columns, input.interpolation);
          staged = true;
        }
        // Report only after the whole batch staged successfully, while the run's results writer is still open.
        for (const PageSeriesData& input : inputs)
          if (live.report_source) live.report_source({input.source_file, input.source_bytes, input.source_sha256});
      }
      status = runner_->run(hooks, id, graph.dump(), station.is_null() ? "" : station.dump(), variables.is_null() ? "" : variables.dump(),
                            settings.is_null() ? "" : settings.dump(), live.paced);
      // The ABI consumes the batch at pb_page_run entry. This also handles a host-side pre-call failure because an
      // empty discard is harmless and keeps the page clean if the ABI implementation changes.
      discard();
    } catch (const Trapped& e) {
      try {
        discard();
      } catch (...) {
      }
      // the module stopped mid-run: its run said nothing more, so the host says how it ended
      say_failed(emit, id, hooks.out_of_memory ? out_of_memory() : std::string("the station's module stopped: ") + e.what());
      return "failed";
    } catch (const std::exception& e) {
      try {
        discard();
      } catch (...) {
      }
      say_failed(emit, id, e.what());
      return "failed";
    }
    if (status == PB_OK) return "done";
    if (status == PB_CANCELLED) return "cancelled";
    if (status != PB_E_FAILED) say_failed(emit, id, runner_->error());  // refused before it ran: nothing said yet
    return "failed";
  }

 private:
  // A call on the session's instance, made again after a trap left it broken.
  json ui(const char* name, std::initializer_list<std::string_view> texts, std::initializer_list<wasmtime_val_t> after = {}) {
    std::lock_guard lock(ui_mutex_);
    if (!ui_ || ui_->broken()) {
      ui_.reset();
      ui_ = std::make_unique<Instance>(module_, start_);
    }
    try {
      return ui_->answer(name, texts, after);
    } catch (const Trapped& e) {
      throw std::runtime_error(std::string("the station's module stopped: ") + e.what());
    }
  }

  // Once: a board's job holds what this makes. A module built before it could compute the model behind a board's pins
  // has to be exported again for that.
  void describe(const json& catalog) {
    if (board_ || !catalog.is_object()) return;
    bool runs = false;
    {
      std::lock_guard lock(ui_mutex_);
      runs = ui_ && ui_->runs_behind_pins();
    }
    try {
      catalog_ = tk::described_catalog(catalog.dump(), registry_);
      catalog_.behind_pins = runs ? tk::BehindPins::runs : tk::BehindPins::export_again;
      board_ = core::Station{.engine = info_.engine, .catalog = &catalog_, .run = info_.run};
    } catch (const std::exception& e) {
      std::cerr << "paperboat-station: no flow of this station runs on a board: " << e.what() << '\n';
    }
  }

  const StationModule& module_;
  core::PageStart start_;
  core::PageInfo info_;
  tk::Registry registry_ = tk::builtins();
  tk::Catalog catalog_;
  std::optional<core::Station> board_;
  std::mutex ui_mutex_, run_mutex_;
  std::unique_ptr<Instance> ui_;      // the session's calls, on its socket's thread
  std::unique_ptr<Instance> runner_;  // runs, on the run's thread
};

class FailedPage final : public core::Page {
 public:
  FailedPage(std::string engine, std::string why) : why_(std::move(why)) { info_.engine = std::move(engine); }
  const core::PageInfo& info() const override { return info_; }
  core::PageHello hello() override {
    return {.station_view = {{"view", "scene"}}, .flows = json::array({"signal"}), .catalog = {{"type", "catalog"}, {"blocks", json::array()}}, .graph = {{"nodes", json::array()}, {"edges", json::array()}}};
  }
  std::vector<json> show(const json&, const json&, bool) override { throw core::PageError(core::PageError::Kind::station, why_); }
  json values(const json&) override { return json::object(); }
  json analyse(const json& request, const json&, const json&) override {
    return {{"type", "analysis.result"}, {"id", request.value("id", json())}, {"analysis", request.value("analysis", json())}, {"error", why_}};
  }
  core::FlowStart flow_start(const json&) override {
    return {.graph = {{"nodes", json::array()}, {"edges", json::array()}}, .station = nullptr, .variables = json::array()};
  }
  std::string run(const std::string& id, const json&, const json&, const json&, const json&, const core::Emit& emit, const core::Records&,
                  const core::LiveRun&, const std::stop_token&) override {
    emit({{"type", "run.started"}, {"run", id}});
    say_failed(emit, id, why_);
    return "failed";
  }

 private:
  std::string why_;
  core::PageInfo info_;
};

}  // namespace

std::string out_of_memory() {
  return "the station ran out of memory: a station may use " + std::to_string(module_cache::kStationMemory >> 30) + " GiB";
}

std::map<std::string, std::vector<std::string>> schema_keys(const fs::path& app) {
  std::error_code ec;
  for (const fs::path& f : {app / "share" / "paperboat" / "protocol" / "schema" / "paperboat-0.schema.json", app / "protocol" / "schema" / "paperboat-0.schema.json"}) {
    if (!fs::is_regular_file(f, ec)) continue;
    std::ifstream in(f);
    const json schema = json::parse(in, nullptr, false);
    if (schema.is_discarded() || !schema.is_object()) return {};
    std::map<std::string, std::vector<std::string>> out;
    for (const char* defs : {"$defs", "definitions"}) {
      if (!schema.contains(defs) || !schema[defs].is_object()) continue;
      // each definition that takes no key but its own; one that takes any is sent whole
      for (const auto& [name, def] : schema[defs].items()) {
        if (!def.is_object() || !def.contains("properties") || !def["properties"].is_object() || def.value("additionalProperties", true) != false)
          continue;
        auto& keys = out[name];
        for (const auto& [k, _] : def["properties"].items()) keys.push_back(k);
      }
    }
    return out;
  }
  return {};
}

StationModule load(const fs::path& wasm, const fs::path& descriptor, const fs::path& cache_root) {
  refuse_links_out(wasm, descriptor);
  StationModule m{.engine = module_cache::station_engine(), .module = nullptr, .descriptor = read_file(descriptor, "descriptor"),
                  // absolute: a bare "descriptor.toml" (run from the station's folder) has no parent, and the module
                  // would get no folder (QA of P8, B6: "cannot open beam.qp.json")
                  .dir = fs::absolute(descriptor).parent_path()};
  const std::string bytes = read_file(wasm, "module");
  try {
    m.module = module_cache::compile(m.engine.get(), bytes, cache_root).module;
  } catch (const std::exception& e) {
    throw std::runtime_error(std::string("the station's module can't run here: ") + e.what());
  }
  return m;
}

std::unique_ptr<core::Page> module_page(const StationModule& module, const core::PageStart& start) {
  try {
    return std::make_unique<ModulePage>(module, start);
  } catch (const Trapped& e) {
    throw std::runtime_error(std::string("the station's module stopped as it opened: ") + e.what());
  }
}

std::unique_ptr<core::Page> failed_page(std::string engine, std::string why) {
  return std::make_unique<FailedPage>(std::move(engine), std::move(why));
}

}  // namespace paperboat::station
