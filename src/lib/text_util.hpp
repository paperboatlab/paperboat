// The small text helpers that the library, the daemon and the command line share (internal: not installed).
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

namespace paperboat::text {

inline std::string lower(std::string s) {
  std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// Without the white space around it.
inline std::string trim(std::string s) {
  const auto not_space = [](unsigned char c) { return !std::isspace(c); };
  s.erase(s.begin(), std::ranges::find_if(s, not_space));
  s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
  return s;
}

// Whether `s` is UTF-8 text, as TOML and JSON need it (no overlong form, no surrogate, nothing past U+10FFFF).
inline bool valid_utf8(std::string_view s) {
  for (std::size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const std::size_t n = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2
                                     : (c >= 0xE0 && c <= 0xEF)   ? 3
                                     : (c >= 0xF0 && c <= 0xF4)   ? 4
                                                                  : 0;
    if (n == 0 || i + n > s.size()) return false;
    for (std::size_t k = 1; k < n; ++k)
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
    if (n == 3 && ((c == 0xE0 && static_cast<unsigned char>(s[i + 1]) < 0xA0) || (c == 0xED && static_cast<unsigned char>(s[i + 1]) >= 0xA0))) return false;
    if (n == 4 && ((c == 0xF0 && static_cast<unsigned char>(s[i + 1]) < 0x90) || (c == 0xF4 && static_cast<unsigned char>(s[i + 1]) >= 0x90))) return false;
    i += n;
  }
  return true;
}

// The first whole line of what was read so far, taken out of `buf` without its line break: false when none is whole yet.
inline bool take_line(std::string& buf, std::string& line) {
  const auto end = buf.find('\n');
  if (end == std::string::npos) return false;
  line.assign(buf, 0, end);
  buf.erase(0, end + 1);
  return true;
}

// The last `n` lines of a file, read from its end: never the whole of it (#201).
inline std::string last_lines(const std::filesystem::path& file, std::size_t n) {
  std::ifstream in(file, std::ios::binary | std::ios::ate);
  if (!in) return "";
  // backwards a block at a time, until more line breaks are behind than lines asked for
  std::array<char, 1 << 16> block;
  std::streamoff from = in.tellg();
  for (std::size_t breaks = 0; from > 0 && breaks <= n;) {
    const auto part = std::min(from, static_cast<std::streamoff>(block.size()));
    from -= part;
    in.seekg(from);
    in.read(block.data(), part);
    breaks += static_cast<std::size_t>(std::count(block.begin(), block.begin() + part, '\n'));
  }
  in.clear();
  in.seekg(from);
  std::deque<std::string> lines;  // a first one begun mid-line is dropped here
  for (std::string l; std::getline(in, l);) {
    lines.push_back(std::move(l));
    if (lines.size() > n) lines.pop_front();
  }
  std::string out;
  for (const auto& l : lines) out += l + "\n";
  return out;
}

}  // namespace paperboat::text
