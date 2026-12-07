#pragma once

// WebAssembly modules made by hand, a byte at a time (pb#301): what the station engine allows and refuses.
#include <cstdint>
#include <initializer_list>
#include <string>

namespace wasm_bytes {

// Modules made by hand, a byte at a time, for what the station engine allows (pb#301)
inline std::string leb(std::uint64_t v) {
  std::string out;
  do {
    unsigned char b = v & 0x7f;
    v >>= 7;
    if (v) b |= 0x80;
    out += static_cast<char>(b);
  } while (v);
  return out;
}
inline std::string bytes(std::initializer_list<int> b) {
  std::string out;
  for (const int c : b) out += static_cast<char>(c);
  return out;
}
inline std::string vec(std::initializer_list<std::string> items) {
  std::string out = leb(items.size());
  for (const auto& i : items) out += i;
  return out;
}
inline std::string section(int id, const std::string& body) { return bytes({id}) + leb(body.size()) + body; }
inline std::string body(const std::string& code) {  // no locals
  const std::string b = bytes({0x00}) + code + bytes({0x0b});
  return leb(b.size()) + b;
}
inline std::string named(const std::string& name) { return leb(name.size()) + name; }
inline std::string wasm(std::initializer_list<std::string> sections) {
  std::string out("\0asm\1\0\0\0", 8);
  for (const auto& s : sections) out += s;
  return out;
}
inline std::string f64(std::uint64_t bits) {
  std::string out = bytes({0x44});
  for (int i = 0; i < 8; ++i) out += static_cast<char>((bits >> (8 * i)) & 0xff);
  return out;
}

// () -> v128: f32x4.relaxed_madd of three zero vectors
inline const std::string kRelaxed = [] {
  const std::string zero = bytes({0xfd, 0x0c}) + std::string(16, '\0');
  return wasm({section(1, vec({bytes({0x60, 0x00, 0x01, 0x7b})})), section(3, vec({bytes({0x00})})),
               section(10, vec({body(zero + zero + zero + bytes({0xfd, 0x85, 0x02}))}))});
}();

}  // namespace wasm_bytes
