#pragma once
// `paperboat pbr inspect | check | kinds | edit | find | export | convert` (pbr.cpp): through paperboatd's pbr service when it runs, else
// alone.
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace paperboat::pbr_cli {

using Options = std::map<std::string, std::string>;  // the command's flags, `--title` to its value

// The command `sub` on `args` (the words after it); its exit code. A refusal is thrown in the service's words.
int run(const std::string& sub, const std::vector<std::string>& args, const Options& opt, bool json_out,
        const std::filesystem::path& control_socket);

}  // namespace paperboat::pbr_cli
