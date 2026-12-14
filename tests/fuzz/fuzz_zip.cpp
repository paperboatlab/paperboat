// A file as a container: the zip's directory, its entries inflated, the manifest, every part read, a results file's
// tables decoded. A reader may refuse it (pbr::Error), never crash, hang or read past what it holds. A part the zip
// says is over 16 MiB is not read: a few bytes may inflate to gigabytes, which is time, not a bug (the service stops
// it at the size the manifest lists, api.md 6).
#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/results.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

namespace pbr = paperboat::pbr;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  static const std::filesystem::path file =
      std::filesystem::temp_directory_path() / ("pbr-fuzz-" + std::to_string(::getpid()) + ".pbr");
  std::ofstream(file, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
  try {
    const auto c = pbr::Container::open(file);
    constexpr std::uint64_t most = std::uint64_t{1} << 24;
    bool big = false;
    for (const auto& [path, part] : c.parts) {
      if (c.size(path) > most) {
        big = true;
        continue;
      }
      try {
        (void)c.check(path);
        auto in = c.open_part(path);
        char buf[4096];
        while (in->read(buf, sizeof buf) > 0) {
        }
      } catch (const pbr::Error&) {
      }
    }
    (void)pbr::marks(c.manifest);
    if (!big && c.opens == pbr::Opens::kind && c.kind == "results") {
      const auto r = pbr::Results::open(file);
      for (const auto* t : r.tables) {
        try {
          (void)r.columns(t->string_or("id"));
        } catch (const pbr::Error&) {
        }
      }
      try {
        (void)r.events();
        (void)r.parameters();
        (void)r.log();
      } catch (const pbr::Error&) {
      }
    }
  } catch (const pbr::Error&) {
  }
  return 0;
}
