// Removing a folder without following a link: the trash's own (trash.cpp), and its test.
#pragma once

#include <filesystem>

namespace paperboat::trash {

/** Removes `path` (a file, a folder with all in it, or a link itself) and follows no link from `base` down, not even one that
 *  takes a folder's place meanwhile: each folder is opened from the one that holds it. Throws std::system_error. */
void remove_under(const std::filesystem::path& base, const std::filesystem::path& path);

}  // namespace paperboat::trash
