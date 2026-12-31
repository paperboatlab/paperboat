// Shared file-drop rules and writes beneath a folder (drop.hpp).
#include "paperboat/files/drop.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <fstream>
#include <string>

#include "paperboat/files/files.hpp"

namespace paperboat::files {

namespace fs = std::filesystem;

namespace {

std::string ascii_lower(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return out;
}

struct Place {
  DropStatus status = DropStatus::ok;
  fs::path base = {};
  fs::path parent = {};
  fs::path file = {};
  std::string rel = {};  // under base, with /
};

Place place_err(DropStatus status) { return {status, {}, {}, {}, {}}; }
DropResult result(DropStatus status, fs::path file = {}, std::error_code error = {}) {
  return {status, std::move(file), error};
}

// Resolves `root` and `rel`'s parent (never `rel`'s final name, so a symlink already holding `rel` is seen as
// Beneath::What::link and reported as taken rather than followed or refused).
Place drop_place(const fs::path& root, std::string_view rel, std::string_view app_folder) {
  if (!drop_name(rel, app_folder)) return place_err(DropStatus::bad_name);
  std::error_code ec;
  const fs::path base = fs::weakly_canonical(root, ec);
  if (ec) return place_err(DropStatus::outside);

  const std::size_t slash = rel.rfind('/');
  const std::string_view parent_rel = slash == std::string_view::npos ? std::string_view{} : rel.substr(0, slash);
  const std::string_view leaf = slash == std::string_view::npos ? rel : rel.substr(slash + 1);

  const fs::path parent = parent_rel.empty() ? base : fs::weakly_canonical(base / fs::path(parent_rel), ec);
  if (ec) return place_err(DropStatus::outside);

  const fs::path rel_parent = parent.lexically_relative(base);
  if (rel_parent.empty() || *rel_parent.begin() == "..") return place_err(DropStatus::outside);

  std::string resolved;
  if (rel_parent != ".") {
    const std::string parent_str = rel_parent.generic_string();
    if (!drop_name(parent_str, app_folder)) return place_err(DropStatus::bad_name);
    resolved = parent_str + "/";
  }
  resolved.append(leaf);
  return {DropStatus::ok, base, parent, base / fs::path(resolved), std::move(resolved)};
}

void sweep_stale(const Beneath& file, const fs::path& folder) {
  std::error_code ec;
  const auto old = fs::file_time_type::clock::now() - kDropHalfKept;
  for (const auto& entry : fs::directory_iterator(folder, ec)) {
    const std::string name = entry.path().filename().string();
    if (!name.starts_with(kDropHalfPrefix) || !name.ends_with(kDropHalfSuffix)) continue;
    std::error_code gone;
    if (entry.is_symlink(gone)) continue;
    if (const auto at = entry.last_write_time(gone); !gone && at < old) file.beside(name).remove();
  }
}

std::string half_name(std::string_view id) {
  std::string name;
  name.reserve(kDropHalfPrefix.size() + id.size() + kDropHalfSuffix.size());
  name.append(kDropHalfPrefix).append(id).append(kDropHalfSuffix);
  return name;
}

}  // namespace

bool drop_name(std::string_view rel, std::string_view app_folder) {
  if (rel.empty()) return false;
  const std::string app_lower = ascii_lower(app_folder);
  for (std::size_t from = 0; from <= rel.size();) {
    const std::size_t to = std::min(rel.find('/', from), rel.size());
    std::string part;
    part.reserve(to - from);
    for (std::size_t i = from; i < to; ++i) {
      const auto byte = static_cast<unsigned char>(rel[i]);
      if (byte < 0x20 || byte == 0x7f || rel[i] == '\\') return false;
      part.push_back(static_cast<char>(std::tolower(byte)));
    }
    if (part.empty() || part == "." || part == "..") return false;
    if (part == ".git" || part == ".paperboat" || (!app_lower.empty() && part == app_lower)) return false;
    from = to + 1;
  }
  return true;
}

bool drop_upload_id(std::string_view id) {
  return id.size() >= 8 && id.size() <= 64 &&
         std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-'; });
}

DropResult drop_folder(const fs::path& root, std::string_view rel, std::string_view app_folder) {
  const Place place = drop_place(root, rel, app_folder);
  if (place.status != DropStatus::ok) return result(place.status);
  try {
    const Beneath at = Beneath::under(place.base, place.rel);
    if (at.what() != Beneath::What::nothing || !at.make_folder()) return result(DropStatus::exists);
    return result(DropStatus::ok, place.file);
  } catch (const Refused&) {
    return result(DropStatus::outside);
  } catch (const fs::filesystem_error& e) {
    return result(DropStatus::unwritten, {}, e.code());
  }
}

DropResult drop_part(const fs::path& root, std::string_view rel, const DropPart& part, std::string_view app_folder) {
  const Place place = drop_place(root, rel, app_folder);
  if (place.status != DropStatus::ok) return result(place.status);
  if (!drop_upload_id(part.id)) return result(DropStatus::bad_id);
  if (part.size > kDropMax) return result(DropStatus::too_large);
  if (part.at > part.size || part.bytes.size() > part.size - part.at) return result(DropStatus::bad_range);
  try {
    const Beneath at = Beneath::under(place.base, place.rel);
    const Beneath half = at.beside(half_name(part.id));
    if (at.what() != Beneath::What::nothing) {
      if (part.at > 0) half.remove();
      return result(DropStatus::exists);
    }
    if (part.at == 0) {
      at.make_parents();
      sweep_stale(at, place.parent);
    } else if (half.what() != Beneath::What::file || half.bytes() != part.at) {
      half.remove();
      return result(DropStatus::broken);
    }
    errno = 0;
    std::ofstream out = half.write(part.at > 0);
    if (!part.bytes.empty()) out.write(part.bytes.data(), static_cast<std::streamsize>(part.bytes.size()));
    out.close();
    if (!out) {
      const std::error_code why(errno, std::generic_category());
      half.remove();
      return result(DropStatus::unwritten, {}, why);
    }
    if (part.at + part.bytes.size() < part.size) return result(DropStatus::partial);
    if (!half.rename_new(at)) {
      half.remove();
      return result(DropStatus::exists);
    }
    return result(DropStatus::ok, place.file);
  } catch (const Refused&) {
    return result(DropStatus::outside);
  } catch (const fs::filesystem_error& e) {
    return result(DropStatus::unwritten, {}, e.code());
  } catch (const Error&) {
    return result(DropStatus::unwritten, {}, std::make_error_code(std::errc::invalid_argument));
  }
}

DropResult drop_stop(const fs::path& root, std::string_view rel, std::string_view id, std::string_view app_folder) {
  const Place place = drop_place(root, rel, app_folder);
  if (place.status != DropStatus::ok) return result(place.status);
  if (!drop_upload_id(id)) return result(DropStatus::bad_id);
  try {
    const Beneath at = Beneath::under(place.base, place.rel);
    at.beside(half_name(id)).remove();
    return result(DropStatus::ok);
  } catch (const Refused&) {
    return result(DropStatus::outside);
  } catch (const fs::filesystem_error& e) {
    return result(DropStatus::unwritten, {}, e.code());
  }
}

}  // namespace paperboat::files
