#pragma once
// Small text helpers of the CLI's, here so its tests reach them.
#include <string>

namespace paperboat::text {

// The end of a command's output for an error message: its last 1500 characters or so, from the start of a line (a
// tail that began mid-line read as "compiler ABI info…", QA N2). The whole output when it is short, or when its last
// 1500 characters hold no line break.
inline std::string tail_of(const std::string& out) {
  constexpr std::size_t kTail = 1500;
  if (out.size() <= kTail) return out;
  const std::size_t from = out.size() - kTail;
  if (from > 0 && out[from - 1] == '\n') return out.substr(from);
  const std::size_t line = out.find('\n', from);
  return line == std::string::npos || line + 1 == out.size() ? out.substr(from) : out.substr(line + 1);
}

}  // namespace paperboat::text
