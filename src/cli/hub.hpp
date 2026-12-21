#pragma once

// Native hub management and #732 read-only overview (`paperboat hub ...`).
// Unified hub metadata lives in `.paperboat/hub.toml`; history git store lives in
// `$PAPERBOAT_HOME/hubs/<id>/git` (no `.git` inside hub folders).

#include <nlohmann/json.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace paperboat::hub {

namespace fs = std::filesystem;
using json = nlohmann::json;

inline constexpr const char* kMetaDir = ".paperboat";
inline constexpr const char* kConfigFile = "hub.toml";
inline constexpr int kSchema = 3;

inline fs::path config_path(const fs::path& root) { return root / kMetaDir / kConfigFile; }

struct HubConfig {
  std::string id;
  std::string name;
  std::string author;
  std::string created;
  std::string keep = "1y";  // 90d | 1y | always
  std::string ignore;
  int schema = kSchema;
  bool inherit_user = true;
};

struct KnownHub {
  std::string id;
  std::string path;
  std::string place;  // local | google-drive | onedrive | dropbox | icloud
};

struct OverviewStats {
  std::size_t notes = 0;
  std::size_t models = 0;
  std::size_t runs = 0;
  std::size_t media = 0;
  std::size_t others = 0;
  std::size_t files = 0;
  std::uint64_t bytes = 0;
};

struct HubError : std::runtime_error {
  int code;
  explicit HubError(const std::string& msg, int c = 1) : std::runtime_error(msg), code(c) {}
};

// Strictly read-only classification per #732 / #591 (case-insensitive POSIX path):
// 1. runs   : /(?:^|\/)runs\/.+/i or *.pbr
// 2. notes  : *.md
// 3. models : *.mo, *.psf, *.pst, *.pss
// 4. media  : images, video, audio (*.png, *.webp, *.svg incl. *.diagram.svg, ...)
// 5. others : all remaining visible files
std::string classify_category(const std::string& posix_rel);

// Git-style ignore pattern matcher (matches Malachite's ignoreTest rules).
bool is_ignored(const std::string& patterns, const std::string& posix_rel, bool is_dir = false);

// Cloud sync client detection from folder path.
std::string place_of(const std::string& path);

// Conflict copy detection (Dropbox, Syncthing, rclone bisync).
bool is_conflict_copy(const std::string& filename);

// Read-only overview scan (`paperboat hub show <hub> --json`).
// Never writes hub.toml, .gitignore, or any file in the hub. What it counts, and in what order the recent files come, is one
// rule for the desktop, the shared session and Malachite: tests/data/hub-overview.json holds each of them to it.
// `fileTypes` counts the files of each of the five categories; `holds` is the totals line from before them: .md files, the runs
// (each folder, or single file, straight under runs/), .mo, .psf and .pst files, files and bytes. `recent` lists the files with
// a date a Date holds, up to an hour ahead of the clock; the others are counted, never listed.
json compute_overview(const fs::path& root, std::size_t recent_limit = 20);

// Dispatch `paperboat hub <verb> ...`. Returns process exit code.
int run_command(const std::string& id, const std::vector<std::string>& pos, const std::string& in_dir,
                const std::string& limit_str, bool json_out);

}  // namespace paperboat::hub
