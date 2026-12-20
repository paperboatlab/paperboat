#pragma once
// What the library's sources share and its users don't see.
#include <paperboat/pbr/pbr.hpp>

#include <array>
#include <cstdint>

namespace paperboat::pbr {

// The keys the container names, in its order: a writer writes them so, a reader counts the others as unknown.
const std::map<KeyPath, std::vector<std::string>>& container_keys();
const std::set<std::string>& container_roles();  // source, log, extension

std::pair<int, int> major_minor(const Value* v, const std::string& what);

const Kind& results_kind();  // the registry's results kind (kinds.cpp)
std::vector<std::string> results_unknown(const Container& c);  // what a reader of results 1.0 doesn't know (results.cpp)

// The kinds registry's files, embedded when the library is built (kinds.cpp.in): each kind's name and its TOML.
struct KindFile {
  const char* name;
  const char* toml;
};
extern const KindFile kKindFiles[];
extern const std::size_t kKindFileCount;

class Sha256 {
 public:
  void add(const char* data, std::size_t n);
  void add(std::string_view data) { add(data.data(), data.size()); }
  std::string hex();

 private:
  void compress();
  std::array<std::uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::array<unsigned char, 64> block_{};
  std::size_t used_ = 0;
  std::uint64_t bits_ = 0;
};

// A zip entry as its central directory gives it.
struct ZipEntry {
  std::string name;
  std::uint16_t made_by = 0, flags = 0, method = 0, dos_time = 0, dos_date = 0;
  std::uint32_t crc = 0, external_attr = 0;
  std::uint64_t compressed = 0, size = 0, offset = 0;
};

// Every entry of a zip, in the central directory's order; Refused("not-container") when it is not a zip.
std::vector<ZipEntry> read_zip_directory(const std::filesystem::path& zip);
// An entry's bytes, inflated when deflated, its CRC checked at the end.
std::unique_ptr<Stream> open_zip_entry(const std::filesystem::path& zip, const ZipEntry& e);
// A file's bytes, from `offset`, `length` of them (all when nullopt).
std::unique_ptr<Stream> open_file(const std::filesystem::path& file, std::uint64_t offset = 0,
                                  std::optional<std::uint64_t> length = std::nullopt);

bool is_utf8(std::string_view s);
// A path in lower case, as a case clash is found (container.md 1.2): Unicode's default mapping for ASCII, Latin-1,
// Latin Extended-A, Greek and Cyrillic.
std::u32string folded(std::string_view path);

}  // namespace paperboat::pbr
