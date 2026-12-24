// Files opened beneath a folder, never through a link (beneath.hpp).
#include "beneath.hpp"

#include <algorithm>
#include <cerrno>
#include <mutex>
#include <set>
#include <system_error>
#include <utility>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#elif defined(__APPLE__)
#include <stdio.h>  // renameatx_np
#endif

#include "internal.hpp"

namespace paperboat::pbr {

namespace fs = std::filesystem;

namespace {

#ifdef O_PATH
constexpr int kWalk = O_PATH | O_DIRECTORY | O_CLOEXEC;  // a folder one may only pass through is passed through
#else
constexpr int kWalk = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
#endif
constexpr int kList = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
constexpr int kDeepest = 256;  // folders in folders: more than any path of container.md 1.2 has

// The folders of no_links_in.
struct Kept {
  std::mutex mutex;
  std::set<fs::path> folders;
};
Kept& kept() {
  static Kept k;
  return k;
}

// The outermost of them that `path` lies in, or an empty path.
fs::path kept_above(const fs::path& path) {
  Kept& k = kept();
  const std::lock_guard lock(k.mutex);
  fs::path found;
  if (!k.folders.empty())
    for (fs::path p = path.parent_path(); !p.empty(); p = p.parent_path()) {
      if (k.folders.contains(p)) found = p;
      if (p == p.parent_path()) break;
    }
  return found;
}

mode_t type_at(int folder, const char* name) {
  struct stat st{};
  return ::fstatat(folder, name, &st, AT_SYMLINK_NOFOLLOW) == 0 ? st.st_mode & S_IFMT : 0;
}

Beneath::What what_of(mode_t type) {
  switch (type) {
    case 0: return Beneath::What::nothing;
    case S_IFREG: return Beneath::What::file;
    case S_IFDIR: return Beneath::What::folder;
    case S_IFLNK: return Beneath::What::link;
    default: return Beneath::What::other;
  }
}

std::vector<Beneath::Entry> entries_of(int open) {
  std::vector<Beneath::Entry> found;
  const int folder = ::openat(open, ".", kList);  // its own place in the list
  DIR* d = ::fdopendir(folder);
  if (!d) {
    if (folder >= 0) ::close(folder);
    return found;
  }
  while (const dirent* e = ::readdir(d)) {
    const std::string name = e->d_name;
    if (name == "." || name == "..") continue;
    const mode_t type = e->d_type == DT_UNKNOWN ? type_at(folder, e->d_name) : static_cast<mode_t>(DTTOIF(e->d_type));
    found.push_back({name, what_of(type)});
  }
  ::closedir(d);
  return found;
}

bool remove_at(int folder, const std::string& name, int deep) {
  if (type_at(folder, name.c_str()) != S_IFDIR) return ::unlinkat(folder, name.c_str(), 0) == 0 || errno == ENOENT;
  const int here = deep < kDeepest ? ::openat(folder, name.c_str(), kList) : -1;
  if (here < 0) return false;
  for (const Beneath::Entry& e : entries_of(here)) remove_at(here, e.name, deep + 1);
  ::close(here);
  return ::unlinkat(folder, name.c_str(), AT_REMOVEDIR) == 0 || errno == ENOENT;
}

}  // namespace

void no_links_in(const fs::path& folder) {
  std::error_code ec;
  const fs::path real = fs::canonical(folder, ec);
  if (ec) throw Error("no folder " + folder.string());
  Kept& k = kept();
  const std::lock_guard lock(k.mutex);
  k.folders.insert(real);
}

// ---- a handle ----

class Beneath::Handle {
 public:
  explicit Handle(int fd) : fd_(fd) {}
  Handle(Handle&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
  Handle& operator=(Handle&& other) noexcept {
    std::swap(fd_, other.fd_);
    return *this;
  }
  ~Handle() {
    const int was = errno;  // what failed is still to be said
    if (fd_ >= 0) ::close(fd_);
    errno = was;
  }
  int get() const { return fd_; }
  explicit operator bool() const { return fd_ >= 0; }
  // The open file by a name of its own, for a stream to open: what it is, whatever its folder holds by then.
  std::string name() const { return "/dev/fd/" + std::to_string(fd_); }

 private:
  int fd_;
};

Beneath::Beneath(std::shared_ptr<const Handle> base, fs::path at, std::vector<std::string> names)
    : base_(std::move(base)), at_(std::move(at)), names_(std::move(names)) {}

Beneath Beneath::from(const fs::path& base, const fs::path& path) {
  auto handle = std::make_shared<const Handle>(::open(base.c_str(), kWalk));
  if (!*handle) throw fs::filesystem_error("cannot open", base, std::error_code(errno, std::generic_category()));
  std::vector<std::string> names;
  for (const fs::path& name : path.lexically_relative(base)) names.push_back(name.string());
  return {std::move(handle), path, std::move(names)};
}

std::optional<Beneath> Beneath::in_kept(const fs::path& path) {
  fs::path given = fs::absolute(path).lexically_normal();
  if (!given.has_filename()) given = given.parent_path();
  const fs::path folder = kept_above(given);
  if (folder.empty()) return std::nullopt;
  return from(folder, given);
}

Beneath Beneath::to_write(const fs::path& path) {
  if (const auto held = in_kept(path)) return *held;
  fs::path given = fs::absolute(path);
  if (!given.has_filename()) given = given.parent_path();
  // the folder that is there, where its links lead; the folders still to be made are beneath it
  fs::path there = given.parent_path(), rest = given.filename();
  std::error_code ec;
  while (!fs::exists(there, ec) && there != there.parent_path()) {
    rest = there.filename() / rest;
    there = there.parent_path();
  }
  there = fs::canonical(there);
  return from(there, there / rest);
}

Beneath Beneath::to_read(const fs::path& path) {
  if (const auto held = in_kept(path)) return *held;
  std::error_code ec;
  const fs::path real = fs::canonical(path, ec);
  if (ec) throw Error("cannot read " + path.string());
  return from(real.parent_path(), real);
}

Beneath Beneath::in(const std::string& path) const {
  std::vector<std::string> names = names_;
  fs::path at = at_;
  for (std::size_t from = 0; from <= path.size();) {
    const std::size_t end = std::min(path.find('/', from), path.size());
    const std::string name = path.substr(from, end - from);
    if (name.empty() || name == "." || name == "..") throw Refused("path", path + ": not a path in the folder", path);
    at /= fs::path(name);
    names.push_back(name);
    from = end + 1;
  }
  return {base_, std::move(at), std::move(names)};
}

Beneath Beneath::beside(const std::string& name) const {
  std::vector<std::string> names = names_;
  names.back() = name;
  return {base_, at_.parent_path() / fs::path(name), std::move(names)};
}

// ---- opening ----

void Beneath::refuse(std::size_t name) const {
  std::string path;
  for (std::size_t i = 0; i <= name; ++i) path += (i ? "/" : "") + names_[i];
  throw Refused("link", path + " is a symbolic link", path);
}

// The folder it is in, opened name by name; none, and errno, when that is not there.
Beneath::Handle Beneath::parent(bool make) const {
  Handle here(::fcntl(base_->get(), F_DUPFD_CLOEXEC, 0));
  for (std::size_t i = 0; here && i + 1 < names_.size(); ++i) {
    const char* name = names_[i].c_str();
    int next = ::openat(here.get(), name, kWalk | O_NOFOLLOW);
    if (next < 0 && errno == ENOENT && make && (::mkdirat(here.get(), name, 0777) == 0 || errno == EEXIST))
      next = ::openat(here.get(), name, kWalk | O_NOFOLLOW);
    const int why = errno;
    if (next < 0 && type_at(here.get(), name) == S_IFLNK) refuse(i);
    here = Handle(next);
    errno = why;
  }
  return here;
}

// The file itself: a plain one, never a pipe or a device, which could hold whoever opens it for ever.
Beneath::Handle Beneath::open(int flags) const {
  const Handle folder = parent();
  if (!folder) return Handle(-1);
  const char* name = names_.back().c_str();
  Handle file(::openat(folder.get(), name, flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0666));
  const int why = errno;
  if (!file && type_at(folder.get(), name) == S_IFLNK) refuse(names_.size() - 1);
  errno = why;
  struct stat st{};
  if (file && (::fstat(file.get(), &st) != 0 || !S_ISREG(st.st_mode))) {
    errno = EINVAL;
    return Handle(-1);
  }
  return file;
}

std::ifstream Beneath::read() const {
  const Handle file = open(O_RDONLY);
  std::ifstream in;
  if (file) in.open(file.name(), std::ios::binary);
  if (!in.is_open()) throw Error("cannot read " + at_.string());
  return in;
}

std::ofstream Beneath::write(bool on) const {
  const Handle file = open(O_WRONLY | O_CREAT | (on ? O_APPEND : O_TRUNC));
  std::ofstream out;
  if (file) out.open(file.name(), std::ios::binary | (on ? std::ios::app : std::ios::trunc));
  if (!out.is_open()) throw Error("cannot write " + at_.string());
  return out;
}

std::fstream Beneath::remake() const {
  const Handle file = open(O_RDWR | O_CREAT | O_TRUNC);
  std::fstream out;
  if (file) out.open(file.name(), std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
  if (!out.is_open()) throw Error("cannot write " + at_.string());
  return out;
}

// ---- looking ----

Beneath::What Beneath::what() const {
  const Handle folder = parent();
  return what_of(folder ? type_at(folder.get(), names_.back().c_str()) : 0);
}

std::uint64_t Beneath::bytes() const {
  const Handle folder = parent();
  struct stat st{};
  if (!folder || ::fstatat(folder.get(), names_.back().c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode))
    throw Error("cannot read " + at_.string());
  return static_cast<std::uint64_t>(st.st_size);
}

Beneath::Handle Beneath::folder() const {
  const Handle in = parent();
  const char* name = names_.back().c_str();
  if (in && type_at(in.get(), name) == S_IFLNK) refuse(names_.size() - 1);
  return Handle(in ? ::openat(in.get(), name, kList) : -1);
}

std::vector<Beneath::Entry> Beneath::list() const {
  const Handle self = folder();
  return self ? entries_of(self.get()) : std::vector<Entry>();
}

std::vector<std::string> Beneath::files() const {
  std::vector<std::string> found;
  const auto walk = [&](const auto& self, int in, const std::string& path, int deep) -> void {
    if (deep >= kDeepest) throw Error("cannot read " + (at_ / fs::path(path)).string());
    for (const Entry& e : entries_of(in)) {
      const std::string here = path.empty() ? e.name : path + "/" + e.name;
      if (e.what == What::link) throw Refused("link", here + " is a symbolic link", here);
      if (e.what == What::file) found.push_back(here);
      if (e.what != What::folder) continue;
      const Handle next(::openat(in, e.name.c_str(), kList));
      if (!next) throw Error("cannot read " + (at_ / fs::path(here)).string());
      self(self, next.get(), here, deep + 1);
    }
  };
  const Handle self = folder();
  if (!self) throw Error("cannot read " + at_.string());
  walk(walk, self.get(), "", 0);
  return found;
}

// ---- changing ----

namespace {

[[noreturn]] void failed(const char* what, const fs::path& at, const fs::path& to = {}) {
  throw fs::filesystem_error(what, at, to, std::error_code(errno, std::generic_category()));
}

}  // namespace

void Beneath::make_parents() const {
  if (!parent(true)) failed("cannot make a folder", at_.parent_path());
}

bool Beneath::make_folder() const {
  const Handle folder = parent(true);
  if (!folder) failed("cannot make a folder", at_);
  if (::mkdirat(folder.get(), names_.back().c_str(), 0777) == 0) return true;
  if (errno != EEXIST) failed("cannot make a folder", at_);
  const mode_t type = type_at(folder.get(), names_.back().c_str());
  if (type == S_IFLNK) refuse(names_.size() - 1);
  if (type != S_IFDIR) {
    errno = ENOTDIR;
    failed("cannot make a folder", at_);
  }
  return false;
}

void Beneath::rename(const Beneath& to) const {
  const Handle from = parent(), onto = to.parent();
  if (!from || !onto || ::renameat(from.get(), names_.back().c_str(), onto.get(), to.names_.back().c_str()) != 0)
    failed("rename", at_, to.at_);
}

bool Beneath::exchange([[maybe_unused]] const Beneath& with) const {
#if defined(__linux__) && defined(SYS_renameat2)
  constexpr unsigned kExchange = 2;
  const Handle a = parent(), b = with.parent();
  return a && b &&
         ::syscall(SYS_renameat2, a.get(), names_.back().c_str(), b.get(), with.names_.back().c_str(), kExchange) == 0;
#elif defined(__APPLE__)
  const Handle a = parent(), b = with.parent();
  return a && b && ::renameatx_np(a.get(), names_.back().c_str(), b.get(), with.names_.back().c_str(), RENAME_SWAP) == 0;
#else
  return false;
#endif
}

bool Beneath::remove() const {
  const Handle folder = parent();
  return folder ? remove_at(folder.get(), names_.back(), 0) : errno == ENOENT;
}

void Beneath::mode_of(const Beneath& was) const {
  const auto itself = [](const Beneath& b) {
    const Handle folder = b.parent();
    return Handle(folder ? ::openat(folder.get(), b.names_.back().c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1);
  };
  const Handle old = itself(was), now = itself(*this);
  struct stat st{};
  if (!old || !now || ::fstat(old.get(), &st) != 0) return;
  [[maybe_unused]] const int done = ::fchmod(now.get(), st.st_mode & 07777);  // what cannot be kept is no reason to fail
}

}  // namespace paperboat::pbr
