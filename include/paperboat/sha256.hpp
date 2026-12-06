#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace paperboat {

// FIPS 180-4 SHA-256, as lowercase hex: a release's files (paperboat update), a station module's key in the
// precompile cache (module_cache.hpp)
std::string sha256_hex(std::string_view data);
std::string sha256_file(const std::filesystem::path& file);

}  // namespace paperboat
