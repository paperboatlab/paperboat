// A manifest's text: parsed, its marks read, written again canonically and that read back.
#include <paperboat/pbr/pbr.hpp>

#include <cstdint>
#include <string_view>

namespace pbr = paperboat::pbr;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  try {
    const auto v = pbr::parse_manifest(std::string_view(reinterpret_cast<const char*>(data), size));
    (void)pbr::marks(v);
    const std::string again = pbr::dump_manifest(v);
    (void)pbr::parse_manifest(again);
  } catch (const pbr::Error&) {
  }
  return 0;
}
