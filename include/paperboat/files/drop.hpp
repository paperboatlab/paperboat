// What a drop from outside brings to a folder or hub (paperboat::files): the shared name rule, link-resolved
// destination check, and folder/part/stop writes that Articula and Simplicial share. It returns status values only —
// never HTTP status codes or app wording — and needs nothing else of paperboat.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace paperboat::files {

inline constexpr std::uint64_t kDropMax = std::uint64_t{2} << 30;  // a video from a lab camera, not a disk image
// a half left by a window that closed midway goes with the next drop into its folder, an hour on
inline constexpr auto kDropHalfKept = std::chrono::hours(1);
inline constexpr std::string_view kDropHalfPrefix = ".pb-drop-";
inline constexpr std::string_view kDropHalfSuffix = ".part";

// Whether a drop may take or leave `rel`: no way up or aside, no control character, no backslash, and nothing of Git's
// (its hooks and settings run on this computer), Paperboat's, or `app_folder` (e.g. ".simplicial", ".articula"), in any
// case.
bool drop_name(std::string_view rel, std::string_view app_folder = {});

// Whether `id` is a valid part-upload id: 8 to 64 lowercase hex digits or '-'.
bool drop_upload_id(std::string_view id);

enum class DropStatus {
  ok,         // folder created, file whole and in place, or half removed (drop_stop)
  partial,    // part written; more parts remain
  bad_name,   // rel, or the folder a link in rel's parent leads to, fails drop_name
  outside,    // root cannot be resolved, a parent link leaves root, or a link was hit while writing
  bad_id,     // upload id fails drop_upload_id
  bad_range,  // at > size or bytes.size() > size - at
  too_large,  // size > kDropMax
  exists,     // something (including a symlink, wherever it leads) already has the name
  broken,     // non-zero part arrived with a missing or wrong-sized half
  unwritten,  // filesystem error creating, writing, or moving (see error)
};

struct DropResult {
  DropStatus status = DropStatus::ok;
  std::filesystem::path file;  // resolved destination path when status == ok for folder/final part
  std::error_code error;       // set when status == unwritten
};

struct DropPart {
  std::string_view id;
  std::uint64_t at = 0;
  std::uint64_t size = 0;
  std::string_view bytes;
};

// Creates the folder at `rel` beneath `root`, resolving links in its parent only. A symlink that already holds `rel`
// is treated as taken (exists), wherever it leads.
DropResult drop_folder(const std::filesystem::path& root, std::string_view rel, std::string_view app_folder = {});

// Writes one part of the file at `rel` beneath `root` into a hidden sibling `.pb-drop-<id>.part`, sweeping stale halves
// (older than kDropHalfKept) when part.at == 0, and moves it into place only when whole and unoccupied. A symlink that
// already holds `rel` is treated as taken (exists), wherever it leads.
DropResult drop_part(const std::filesystem::path& root, std::string_view rel, const DropPart& part,
                     std::string_view app_folder = {});

// Removes any in-progress `.pb-drop-<id>.part` beside `rel` beneath `root`.
DropResult drop_stop(const std::filesystem::path& root, std::string_view rel, std::string_view id,
                     std::string_view app_folder = {});

}  // namespace paperboat::files
