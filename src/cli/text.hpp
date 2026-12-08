#pragma once
// Small text helpers of the CLI's, here so its tests reach them.
#include <string>

namespace paperboat::text {

// The end of a command's output for an error message: its last 1500 characters
inline std::string tail_of(const std::string& out) { return out.size() > 1500 ? out.substr(out.size() - 1500) : out; }

}  // namespace paperboat::text
