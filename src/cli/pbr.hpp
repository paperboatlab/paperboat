#pragma once
// `paperboat pbr inspect | check | kinds` (pbr.cpp): through paperboatd's pbr service when it runs, else alone.
#include <filesystem>
#include <string>

namespace paperboat::pbr_cli {

// The command `sub` (inspect, check or kinds) on `file`; its exit code. A refusal is thrown in the service's words.
int run(const std::string& sub, const std::string& file, bool json_out, const std::filesystem::path& control_socket);

}  // namespace paperboat::pbr_cli
