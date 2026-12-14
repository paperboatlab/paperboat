// A CSV part: its rows read in the container's dialect, each cell decoded as every column type a results file has.
#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>

namespace pbr = paperboat::pbr;

namespace {

class Bytes : public pbr::Stream {
 public:
  Bytes(const std::uint8_t* d, std::size_t n) : d_(d), n_(n) {}
  std::size_t read(char* out, std::size_t n) override {
    const std::size_t m = std::min(n, std::min<std::size_t>(n_ - at_, 7));  // small reads: the buffer's edges too
    std::memcpy(out, d_ + at_, m);
    at_ += m;
    return m;
  }

 private:
  const std::uint8_t* d_;
  std::size_t n_, at_ = 0;
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  try {
    pbr::Rows rows("tables/main.csv", std::make_unique<Bytes>(data, size));
    pbr::Row row;
    while (rows.next(row))
      for (const auto& cell : row) {
        (void)pbr::format_cell(cell);
        for (const char* type : {"f64", "i64", "bool", "text"}) {
          try {
            (void)pbr::decode(cell, type);
          } catch (const pbr::Error&) {
          }
        }
      }
  } catch (const pbr::Error&) {
  }
  return 0;
}
