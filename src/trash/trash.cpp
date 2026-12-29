// The trash every Paperboat app writes: see paperboat/trash/trash.hpp. Each rule here is one of the kit's trash-server.js.
#include "paperboat/trash/trash.hpp"

#include "remove.hpp"
#ifndef _WIN32
#include "paperboat/files/files.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <random>
#include <regex>
#include <system_error>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using nlohmann::json;
using std::chrono::system_clock;

namespace paperboat::trash {
namespace {

/** An absolute path in its plain form, with no slash at its end. */
fs::path plain(const fs::path& p) {
  const fs::path out = fs::absolute(p).lexically_normal();
  return out.has_filename() || !out.has_relative_path() ? out : out.parent_path();
}

/** `p` is `dir` or inside it. */
bool under(const fs::path& p, const fs::path& dir) {
  const fs::path rel = p.lexically_normal().lexically_relative(dir.lexically_normal());
  return !rel.empty() && *rel.begin() != "..";
}

/** Something is at `p` (a broken link too: it is there, and in the way). */
bool present(const fs::path& p) {
  std::error_code ec;
  return fs::exists(fs::symlink_status(p, ec));
}

/** Where a write at `abs` lands: the real path of its deepest existing parent, with the rest after it (the last part isn't
 *  followed: a link there is moved as the link). */
fs::path landing(const fs::path& abs) {
  std::vector<fs::path> rest{abs.filename()};
  for (fs::path dir = abs.parent_path();;) {
    std::error_code ec;
    fs::path r = fs::canonical(dir, ec);
    if (!ec) {
      for (auto it = rest.rbegin(); it != rest.rend(); ++it) r /= *it;
      return r;
    }
    const fs::path up = dir.parent_path();
    if (up == dir) return abs;
    rest.push_back(dir.filename());
    dir = up;
  }
}

/** A folder's real path, or where it would land while it doesn't exist. */
fs::path real(const fs::path& dir) {
  std::error_code ec;
  const fs::path r = fs::canonical(dir, ec);
  return ec ? landing(dir) : r;
}

/** A real folder is at `p`: not a link to one (nor a junction on Windows). */
bool folder(const fs::path& p) {
  std::error_code ec;
  return fs::symlink_status(p, ec).type() == fs::file_type::directory;
}

/** The same file under two names (a disk blind to case sees `A.csv` as `a.csv`); a link is itself, not what it points to. */
bool same_file(const fs::path& a, const fs::path& b) {
#ifdef _WIN32
  std::error_code ec;
  return fs::equivalent(a, b, ec) && !ec;
#else
  struct stat x{}, y{};
  return ::lstat(a.c_str(), &x) == 0 && ::lstat(b.c_str(), &y) == 0 && x.st_ino == y.st_ino && x.st_dev == y.st_dev;
#endif
}

/** Why `to` can't be gone to from `from` (itself the user's own way in, not looked at): the first name on the way, `to`'s too,
 *  that is there and isn't a real folder. Empty when the way is plain, as far as it exists. */
std::string blocked(const fs::path& from, const fs::path& to) {
  fs::path at = from;
  for (const auto& part : to.lexically_relative(from)) {
    at /= part;
    std::error_code ec;
    const fs::file_type type = fs::symlink_status(at, ec).type();
    if (type == fs::file_type::not_found) break;
    if (type == fs::file_type::directory) continue;
    const std::string name = at.lexically_relative(from).generic_string();
    if (type == fs::file_type::none) return name + " can't be read: " + ec.message();
    return name + (type == fs::file_type::symlink ? " is a link, not a folder" : " isn't a folder");
  }
  return "";
}

/** A name as a disk of Windows or macOS may read it: either case (APFS takes `ſ` for `s`); Windows drops a `:stream` and
 *  trailing dots and spaces; macOS's HFS+ passes over code points that print as nothing (U+200C–F, U+202A–E, U+206A–F, U+FEFF). */
std::string as_read(const std::string& name) {
  std::string out;
  for (std::size_t i = 0; i < name.size();) {
    const auto at = [&](std::size_t k) { return i + k < name.size() ? static_cast<unsigned char>(name[i + k]) : 0; };
    if ((at(0) == 0xEF && at(1) == 0xBB && at(2) == 0xBF) ||
        (at(0) == 0xE2 && at(1) == 0x80 && ((at(2) >= 0x8C && at(2) <= 0x8F) || (at(2) >= 0xAA && at(2) <= 0xAE))) ||
        (at(0) == 0xE2 && at(1) == 0x81 && at(2) >= 0xAA && at(2) <= 0xAF)) {
      i += 3;
    } else if (at(0) == 0xC5 && at(1) == 0xBF) {
      out += 's';
      i += 2;
    } else {
      out += static_cast<char>(std::tolower(at(0)));
      ++i;
    }
  }
  if (const auto colon = out.find(':'); colon != std::string::npos) out.erase(colon);
  while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
  return out;
}

/** A part of `path` is Git's own folder, in any spelling `as_read` takes for `.git`, or its short name on Windows. Either slash
 *  parts a path. */
bool in_git(const std::string& path) {
  std::size_t from = 0;
  for (std::size_t i = 0; i <= path.size(); ++i) {
    if (i < path.size() && path[i] != '/' && path[i] != '\\') continue;
    const std::string part = as_read(path.substr(from, i - from));
    from = i + 1;
    if (part == ".git" || part == "git~1") return true;
  }
  return false;
}

/** The entry's own file, as a disk may read the name. */
bool is_own(const fs::path& name) { return as_read(name.generic_string()) == "trashed.json"; }

/** `p` is `dir` or inside it, in any spelling a disk may take for it: a folder kept out that isn't there yet has no name on the
 *  disk to compare with. */
bool under_as_read(const fs::path& p, const fs::path& dir) {
  auto at = p.begin();
  for (const auto& part : dir) {
    if (at == p.end() || as_read(at->generic_string()) != as_read(part.generic_string())) return false;
    ++at;
  }
  return true;
}

bool id_ok(const std::string& id) {
  return !id.empty() && std::ranges::all_of(id, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
}

long long ms_of(system_clock::time_point t) { return std::chrono::floor<std::chrono::milliseconds>(t.time_since_epoch()).count(); }

std::string iso(long long ms) {
  const long long whole = (ms >= 0 ? ms : ms - 999) / 1000;
  const std::time_t secs = static_cast<std::time_t>(whole);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &secs);
#else
  gmtime_r(&secs, &tm);
#endif
  char day[32], out[48];
  std::strftime(day, sizeof day, "%Y-%m-%dT%H:%M:%S", &tm);
  std::snprintf(out, sizeof out, "%s.%03dZ", day, static_cast<int>(ms - whole * 1000));
  return out;
}

/** When what is at `p` was last changed, in ms since 1970; a link's own. */
long long changed_at(const fs::path& p) {
#ifdef _WIN32
  return ms_of(system_clock::now() + std::chrono::duration_cast<system_clock::duration>(fs::last_write_time(p) - fs::file_time_type::clock::now()));
#else
  struct stat st{};
  if (::lstat(p.c_str(), &st) != 0) throw std::system_error(errno, std::generic_category(), p.string());
#ifdef __APPLE__
  const timespec& t = st.st_mtimespec;
#else
  const timespec& t = st.st_mtim;
#endif
  return static_cast<long long>(t.tv_sec) * 1000 + static_cast<long long>(t.tv_nsec) / 1000000;
#endif
}

std::string generic(const fs::path& p) { return p.generic_string(); }

/** Refuses a link on the way to `abs` beneath `root` where the app lets none be followed (files::no_links_in), as opening it would. */
void no_link_to([[maybe_unused]] const fs::path& root, [[maybe_unused]] const fs::path& abs) {
#ifndef _WIN32
  // Resolve the root itself so files::no_links_in() matches even when opened through a symlink (e.g. /var -> /private/var).
  files::Beneath::to_write(real(root) / abs.lexically_relative(root)).what();
#endif
}

/** Moves `from`, a path below `from_top`, to `to` below `to_top`, where nothing is: false when something is there. The folders
 *  it goes to are made, and from either top on no name of the way may be a link. */
bool move_new(const fs::path& from_top, const fs::path& from, const fs::path& to_top, const fs::path& to) {
#ifdef _WIN32  // no paperboat::files there
  const fs::path at = from_top / from, onto = to_top / to;
  fs::create_directories(onto.parent_path());
  if (present(onto)) return false;
  fs::rename(at, onto);
  return true;
#else
  const auto at = files::Beneath::under(from_top, from.generic_string()), onto = files::Beneath::under(to_top, to.generic_string());
  onto.make_parents();
  return at.rename_new(onto);
#endif
}

/** The names in a folder, sorted. */
std::vector<std::string> names_in(const fs::path& dir) {
  std::vector<std::string> out;
  for (const auto& e : fs::directory_iterator(dir)) out.push_back(e.path().filename().string());
  std::ranges::sort(out);
  return out;
}

/** Why a step on disk failed, in plain words, else the system's own. */
std::string why_of(const std::exception& e) {
  const auto* s = dynamic_cast<const std::system_error*>(&e);  // a filesystem_error is one
  if (!s) return e.what();
  const std::error_code& code = s->code();
  if (code == std::errc::no_space_on_device) return "the disk is full";
#ifdef EDQUOT
  if (code.value() == EDQUOT && (code.category() == std::generic_category() || code.category() == std::system_category())) return "the disk quota is used up";
#endif
  if (code == std::errc::read_only_file_system) return "the disk is read-only";
  if (code == std::errc::permission_denied || code == std::errc::operation_not_permitted) return "permission is denied";
  if (code == std::errc::device_or_resource_busy) return "it is in use";
  return code.message();
}

/** Writes `text` as a new file: never over what is there, nor through a link. */
void write_new(const fs::path& file, const std::string& text) {
#ifdef _WIN32
  std::FILE* out = _wfopen(file.c_str(), L"wbx");
  if (!out) throw std::system_error(errno, std::generic_category());
  const bool wrote = std::fwrite(text.data(), 1, text.size(), out) == text.size() && std::fflush(out) == 0;
  const int why = errno;
  if (std::fclose(out) != 0 || !wrote) throw std::system_error(wrote || !why ? EIO : why, std::generic_category());
#else
  const int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
  if (fd < 0) throw std::system_error(errno, std::generic_category());
  int why = 0;
  for (std::size_t at = 0; !why && at < text.size();) {
    const ssize_t n = ::write(fd, text.data() + at, text.size() - at);
    if (n > 0) at += static_cast<std::size_t>(n);
    else if (n == 0) why = ENOSPC;
    else if (errno != EINTR) why = errno;
  }
  // a file system with no sync says so (EINVAL, ENOTSUP): there is nothing to wait for
  if (!why && ::fsync(fd) != 0 && errno != EINVAL && errno != ENOTSUP) why = errno;
  if (::close(fd) != 0 && !why) why = errno;
  if (why) throw std::system_error(why, std::generic_category());
#endif
}

/** An entry's `trashed.json`, or none; never read through a link. */
std::optional<json> meta_of(const fs::path& at) {
  std::error_code ec;
  if (fs::symlink_status(at / "trashed.json", ec).type() != fs::file_type::regular) return std::nullopt;
  std::ifstream in(at / "trashed.json", std::ios::binary);
  json m = json::parse(in, nullptr, /*allow_exceptions=*/false);
  if (!m.is_object() || !m.contains("path") || !m["path"].is_string()) return std::nullopt;
  return m;
}

/** The entry at `at` as its `trashed.json` says it; a field that isn't what it should be reads as missing. */
json entry_said(const std::string& id, const fs::path& at, const json& m) {
  const auto text = [&](const char* k) { return m.contains(k) && m[k].is_string() ? m[k].get<std::string>() : std::string(); };
  const std::string time = text("time");
  return {{"id", id}, {"path", m["path"]}, {"kind", text("kind") == "folder" ? "folder" : "file"}, {"time", time.empty() ? iso(changed_at(at)) : time}, {"actor", text("actor")}, {"seq", m.contains("seq") && m["seq"].is_number() ? m["seq"] : json(0)}};
}

/** The entry at `at` as its folders say it (an older one, `<time>/<path>`, or one whose `trashed.json` can't be read): the path is
 *  the one thing it holds, down its single folders, never through a link. Null when it holds nothing. */
json entry_held(const std::string& id, const fs::path& at) {
  fs::path rel;
  std::vector<std::string> names = names_in(at);
  if (names.size() > 1) std::erase(names, "trashed.json");
  while (names.size() == 1 && folder(at / rel / names[0])) {
    rel /= names[0];
    names = names_in(at / rel);
  }
  if (names.size() == 1) rel /= names[0];
  if (rel.empty()) return nullptr;
  return {{"id", id}, {"path", generic(rel)}, {"kind", folder(at / rel) ? "folder" : "file"}, {"time", iso(changed_at(at))}, {"actor", ""}, {"seq", 0}};
}

/** The order entries are put in within this process: two of one millisecond share a time, and their ids' random part says nothing
 *  about which came first. */
std::atomic<long long> put_count{0};

}  // namespace

int Refused::status() const {
  if (reason == "taken") return 409;
  if (reason == "missing") return 404;
  return reason == "trash-gone" ? 410 : 403;
}

std::pair<std::string, std::string> split_ext(const std::string& p) {
  static const std::regex dbl(R"(\.tar\.(gz|bz2|xz|zst)$)", std::regex::icase);
  const std::string base = fs::path(p).filename().string();
  std::smatch m;
  const std::string ext = std::regex_search(base, m, dbl) && m.position(0) > 0 ? m.str(0) : fs::path(base).extension().string();
  return {p.substr(0, p.size() - ext.size()), ext};
}

std::optional<std::chrono::milliseconds> kept_in_hub(const fs::path& hub) {
  static const std::regex keep(R"re(^\s*keep\s*=\s*"([^"]*)")re"), table(R"(^\s*\[)");
  std::ifstream in(hub / ".paperboat" / "hub.toml");
  std::smatch m;
  for (std::string line; std::getline(in, line) && !std::regex_search(line, table);)  // the hub's own, before any table
    if (std::regex_search(line, m, keep)) {
      if (m.str(1) == "90d") return std::chrono::hours(24 * 90);
      if (m.str(1) == "1y") return std::chrono::hours(24 * 365);
      break;
    }
  return std::nullopt;
}

json stamp_of(const fs::path& path) {
  std::error_code ec;
  const fs::file_type type = fs::symlink_status(path, ec).type();
  if (type == fs::file_type::not_found || type == fs::file_type::none) return nullptr;
  if (type == fs::file_type::symlink) return {{"link", fs::read_symlink(path).string()}};
  if (type == fs::file_type::directory) return {{"entries", names_in(path)}};
  return {{"size", type == fs::file_type::regular ? fs::file_size(path) : 0}, {"mtime", changed_at(path)}};
}

Folder::Folder(fs::path root, fs::path dir, std::string actor, const std::vector<fs::path>& keep_out)
    : root_(plain(root)), dir_(plain(dir)), actor_(std::move(actor)) {
  for (const auto& d : keep_out) keep_out_.push_back(plain(root_ / d));
  // a hub's trash (`.paperboat/trash`), whichever app holds it: what the hub keeps for itself beside it. Its views are the user's
  const fs::path beside = dir_.parent_path();
  if (dir_.filename() == "trash" && beside.filename() == ".paperboat")
    for (const char* own : {"history", "log", "out"}) keep_out_.push_back(beside / own);
}

/** Where the look for links starts: the root, or for a trash kept outside it, the folder the trash is in. */
fs::path Folder::base() const { return under(dir_, root_) ? root_ : dir_.parent_path(); }

fs::path Folder::inside(const std::string& rel) const {
  const std::string said = rel.c_str();  // up to a zero byte, which no name has
  if (rel.empty() || said != rel || fs::path(rel).has_root_path()) throw Refused(said + " is outside the folder", "refused");
  const fs::path abs = plain(root_ / fs::path(rel)), at = landing(abs);
  if (!under(abs, root_) || (abs != root_ && !under(at, real(root_)))) throw Refused(rel + " is outside the folder", "refused");
  if (under(at, real(dir_))) throw Refused(rel + " is inside the trash", "refused");
  return abs;
}

/** Refuses a Delete or a Restore at `abs` (`rel` as asked): Git's own folder, or one kept out. As it is spelt, and as it lands
 *  through links. */
void Folder::allow(const std::string& rel, const fs::path& abs) const {
  const fs::path at = landing(abs);
  if (in_git(generic(abs.lexically_relative(root_))) || in_git(generic(at.lexically_relative(real(root_))))) throw Refused(rel + " is in Git's own folder (.git)", "refused");
  for (const auto& d : keep_out_)
    if (under_as_read(abs, d) || under_as_read(at, real(d))) throw Refused(rel + " is in a folder the trash stays out of", "refused");
}

json Folder::put(const std::string& rel, const json& expect, system_clock::time_point now) {
  const fs::path abs = inside(rel);
  if (abs == root_) throw Refused("the folder itself can't go to the trash", "refused");
  allow(rel, abs);
  const std::string p = generic(abs.lexically_relative(root_)), no = "couldn't go to the trash";
  if (const std::string why = blocked(base(), dir_); !why.empty()) throw Failed(no, p, why);
  if (under(real(dir_), landing(abs))) throw Refused(rel + " holds the trash", "refused");
  if (!present(abs)) throw Refused(rel + " isn't there now", "missing");
  // the entry's own trashed.json is never what was trashed, nor written through it: that sits one folder down
  const std::string stored = is_own(*fs::path(p).begin()) ? "_/" + p : p;
  // the time, and a random part: an id is never used twice, so an undo step's id can't reach a later entry
  static thread_local std::mt19937 rng{std::random_device{}()};
  const std::string time = iso(ms_of(now));
  std::string id;
  do {
    id = time;
    std::ranges::replace(id, ':', '-');
    std::ranges::replace(id, '.', '-');
    char hex[8];
    std::snprintf(hex, sizeof hex, "%06x", static_cast<unsigned>(rng() & 0xffffff));
    id = id + "-" + hex;
  } while (present(dir_ / id));
  const fs::path at = dir_ / id, dest = at / fs::path(stored);
  // moved by the names they have once every link that was on the way is followed: one that takes a folder's place now is refused
  const fs::path here = landing(abs).lexically_relative(real(root_)), there = dest.lexically_relative(base());
  json out;
  bool moved = false;
  try {
    const json was = stamp_of(abs);
    out = {{"id", id}, {"path", p}, {"kind", folder(abs) ? "folder" : "file"}, {"changed", !expect.is_null() && expect != was}};
    json m{{"path", p}, {"kind", out["kind"]}, {"time", time}, {"actor", actor_}, {"seq", ++put_count}};
    if (stored != p) m["stored"] = stored;
    const std::string text = m.dump() + "\n";
    no_link_to(root_, abs);
    fs::create_directories(base());  // for a trash kept outside the folder, the folder it is in may not be there yet
    if (!move_new(root_, here, base(), there)) throw fs::filesystem_error("rename", dest, std::make_error_code(std::errc::file_exists));
    moved = true;
    write_new(at / "trashed.json", text);
  } catch (const std::exception& e) {
    const Failed failed(no, p, why_of(e));
    // back where it was, and no entry: one with no word of its place could not be restored
    try {
      // not back over what took its name meanwhile: then the entry keeps it
      if ((!moved || move_new(base(), there, root_, here)) && present(at)) remove_under(base(), at);
    } catch (const std::exception&) {
      // it can't go back: the entry keeps it, and is listed by the path it holds
    }
    throw failed;
  }
  return out;
}

json Folder::list() const {
  json out = json::array();
  if (!blocked(base(), dir_).empty() || !folder(dir_)) return out;
  for (const std::string& id : names_in(dir_)) {
    if (!id_ok(id) || !folder(dir_ / id)) continue;
    try {
      const auto m = meta_of(dir_ / id);
      json entry = m ? entry_said(id, dir_ / id, *m) : entry_held(id, dir_ / id);
      if (!entry.is_null()) out.push_back(std::move(entry));
    } catch (const std::system_error&) {
      // gone meanwhile, or a folder in it that can't be read
    }
  }
  std::sort(out.begin(), out.end(), [](const json& a, const json& b) {
    if (a["time"] != b["time"]) return a["time"] > b["time"];
    if (a["seq"] != b["seq"]) return a["seq"] > b["seq"];
    return a["id"] > b["id"];
  });
  return out;
}

/** The entry `id` as `list` says it, and where it keeps what was trashed: inside the entry, never its own trashed.json (a bad or
 *  hand-edited entry). */
std::pair<json, fs::path> Folder::found(const std::string& id) const {
  json t;
  if (id_ok(id))
    for (const auto& x : list())
      if (x["id"] == id) t = x;
  if (t.is_null()) throw Refused("it isn't in the trash any more", "trash-gone");
  const std::string path = t["path"];
  const fs::path at = dir_ / id;
  const auto m = meta_of(at);
  const fs::path stored(m && m->contains("stored") && (*m)["stored"].is_string() ? (*m)["stored"].get<std::string>() : path);
  const fs::path item = stored.has_root_path() || fs::path(path).has_root_path() ? at : plain(at / stored);
  // the entry's own file in another spelling is still it, unless the disk holds it as a file beside it
  const bool own = m && is_own(item.lexically_relative(at)) && (!present(item) || same_file(item, at / "trashed.json"));
  if (item == at || !under(item, at) || own || !under(landing(item), real(at))) throw Refused(path + ": its trash entry names a path outside it", "refused");
  if (!blocked(at, item.parent_path()).empty()) throw Refused(path + ": its trash entry goes through a link", "refused");
  if (!present(item)) throw Refused(path + " isn't in the trash any more", "trash-gone");
  return {t, item};
}

fs::path Folder::held(const std::string& id) const { return found(id).second; }

json Folder::restore(const std::string& id, const std::optional<std::string>& to) {
  const auto [t, item] = found(id);
  const std::string path = t["path"];
  std::string dest = to.value_or(path);
  allow(dest, inside(dest));
  const auto [stem, ext] = split_ext(dest);
  const fs::path at = dir_ / id;
  fs::path abs;
  try {
    for (int n = 0;; ++n) {
      if (n) dest = stem + " (restored" + (n > 1 ? " " + std::to_string(n) : "") + ")" + ext;
      abs = inside(dest);
      if (present(abs)) continue;
      no_link_to(root_, abs);
      // what is made there since the look stays too: the move is over nothing, and the next name is taken
      const fs::path landed = landing(abs);
      const fs::path real_root = real(root_);
      if (!under(landed, real_root)) throw Refused(dest + " is outside the folder", "refused");
      if (move_new(base(), item.lexically_relative(base()), root_, landed.lexically_relative(real_root))) break;
    }
  } catch (const Refused&) {
    throw;
#ifndef _WIN32
  } catch (const files::Refused& e) {
    throw Refused(dest + ": " + e.what(), "refused");
#endif
  } catch (const std::exception& e) {
    throw Failed("couldn't be restored", path, why_of(e));
  }
  std::error_code ec;
  fs::remove(at / "trashed.json", ec);
  for (fs::path d = item.parent_path(); under(d, at) && fs::is_empty(d, ec) && !ec && fs::remove(d, ec);) d = d.parent_path();  // the folders left empty, the entry's too
  // the item is back: a stamp that can't be read (a folder that can't be listed, another program took it meanwhile) is
  // none, and the next step compares nothing
  json stamp;
  try {
    stamp = stamp_of(abs);
  } catch (const std::exception&) {
  }
  return {{"path", generic(abs.lexically_relative(root_))}, {"kind", t["kind"]}, {"expect", std::move(stamp)}};
}

json Folder::purge(const std::optional<std::string>& id) {
  json gone = json::array();
  for (const auto& t : list())
    if (!id || t["id"] == *id) gone.push_back(t);
  if (id && gone.empty()) throw Refused("it isn't in the trash any more", "trash-gone");
  for (const auto& t : gone) {
    try {
      remove_under(base(), dir_ / t["id"].get<std::string>());
    } catch (const std::exception& e) {
      throw Failed("couldn't be deleted", t["path"], why_of(e));
    }
  }
  return gone;
}

int Folder::clear(std::chrono::milliseconds keep, system_clock::time_point now) {
  static const std::regex written(R"(\d{4}-\d\d-\d\dT\d\d:\d\d.*)");
  const std::string cutoff = iso(ms_of(now) - keep.count());  // the same ISO form: older sorts first
  int n = 0;
  for (const auto& t : list()) {
    const std::string time = t["time"];
    if (!std::regex_match(time, written) || time >= cutoff) continue;  // a time nobody can read says nothing of its age
    remove_under(base(), dir_ / t["id"].get<std::string>());
    ++n;
  }
  return n;
}

}  // namespace paperboat::trash
