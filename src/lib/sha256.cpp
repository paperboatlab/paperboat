#include "paperboat/sha256.hpp"

#include <array>
#include <fstream>
#include <stdexcept>

#include "../pbr/internal.hpp"  // Sha256: src/pbr/sha256.cpp, compiled into each library that has this file

namespace paperboat {

std::string sha256_hex(std::string_view data) { return pbr::sha256_hex(data); }

std::string sha256_file(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) throw std::runtime_error("can't read " + file.string());
  pbr::Sha256 h;
  std::array<char, 1 << 16> buf{};
  while (in.read(buf.data(), buf.size()) || in.gcount() > 0) h.add(buf.data(), static_cast<std::size_t>(in.gcount()));
  return h.hex();
}

}  // namespace paperboat
