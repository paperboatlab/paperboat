// paperboat-station (pb#301): a station's Station page and its headless --run, served from the station's module.
//
//   paperboat-station --module <station.wasm> --descriptor <descriptor.toml> [the station's own options]
//
// The station's own options are a station program's (Simplicial's core::main): --port N, --run, --duration S,
// --psf <flow file>, --var name=value, --catalog; PAPERBOAT_RUN is station.toml's [run]. Every number comes from the
// module (station ABI 2); this host serves the protocol. A flow for a board is written and built here too
// (Simplicial's board_run), and runs on the board's real pins, or with the station's model behind them, computed in the
// module. A module that can't run here (a feature the station engine leaves off, a module for an older ABI) still gets
// a page, which says why when a run is asked for.
#include <paperboat/board_run/board_session.hpp>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "module_page.hpp"

namespace core = paperboat::core;
namespace station = paperboat::station;

int main(int argc, char** argv) {
  core::remember_args(argc, argv);  // station.restart starts this command again, --module and all
  std::filesystem::path module, descriptor;
  std::vector<char*> rest = {argv[0]};
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--module" && i + 1 < argc) module = argv[++i];
    else if (arg == "--descriptor" && i + 1 < argc) descriptor = argv[++i];
    else if (arg == "--help" || arg == "-h") {
      std::cout << "usage: paperboat-station --module <station.wasm> --descriptor <descriptor.toml> [--port N] [--run] [--duration S]"
                   " [--psf <flow file>] [--var name=value] [--catalog]\n";
      return 0;
    } else rest.push_back(argv[i]);
  }
  if (module.empty() || descriptor.empty()) {
    std::cerr << "paperboat-station: give --module <station.wasm> and --descriptor <descriptor.toml>\n";
    return 2;
  }
  const std::string name = descriptor.parent_path().filename().string();
  std::optional<station::StationModule> loaded;
  std::string why;
  try {
    loaded.emplace(station::load(module, descriptor));
  } catch (const std::exception& e) {
    why = e.what();
    std::cerr << "paperboat-station: " << why << '\n';
  }
  const core::PageMaker pages = [&](const core::PageStart& start) -> std::unique_ptr<core::Page> {
    if (!loaded) return station::failed_page(name, why);
    try {
      return station::module_page(*loaded, start);
    } catch (const std::exception& e) {
      std::cerr << "paperboat-station: " << e.what() << '\n';
      return station::failed_page(name, e.what());
    }
  };
  // only what the engine that runs this station accepts (QA of 0.6.0, N2: Simplicial 0.3.0 refuses the hello's
  // `server`, a toolkit's `plugin` and a log's `msg`)
  if (const char* app = std::getenv(station::kAppDirEnv); app && *app)
    if (auto keys = station::schema_keys(app); !keys.empty()) core::set_schema_keys(std::move(keys));
  rest.push_back(nullptr);
  core::use_boards();  // its flows can run on a board plugged into this computer
  return core::main(pages, static_cast<int>(rest.size() - 1), rest.data(), 8790);
}
