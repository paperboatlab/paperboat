// Files opened beneath a folder, never through a link (files.hpp).
#include "paperboat/files/files.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <system_error>
#include <thread>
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

namespace paperboat::files {

namespace fs = std::filesystem;

namespace {

#ifdef O_PATH
constexpr int kWalk = O_PATH | O_DIRECTORY | O_CLOEXEC;  // a folder one may only pass through is passed through
#else
constexpr int kWalk = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
#endif
constexpr int kList = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
constexpr int kDeepest = 256;  // folders in folders: more than a path has names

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
  bool close() { return ::close(std::exchange(fd_, -1)) == 0; }  // what a disk says only now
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

Beneath Beneath::under(const fs::path& folder, const std::string& path) {
  auto handle = std::make_shared<const Handle>(::open(folder.c_str(), kWalk));
  if (!*handle) throw fs::filesystem_error("cannot open", folder, std::error_code(errno, std::generic_category()));
  return Beneath(std::move(handle), folder, {}).in(path);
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

std::string Beneath::whole(std::uint64_t most) const {
  const Handle file = open(O_RDONLY);
  std::string text;
  for (char some[1 << 16]; file && text.size() < most;) {
    const ssize_t n = ::read(file.get(), some, static_cast<std::size_t>(std::min<std::uint64_t>(sizeof some, most - text.size())));
    if (n == 0) return text;
    if (n > 0) text.append(some, static_cast<std::size_t>(n));
    else if (errno != EINTR)
      throw Error("cannot read " + at_.string());
  }
  if (!file) throw Error("cannot read " + at_.string());
  return text;
}

namespace {

[[noreturn]] void failed(const char* what, const fs::path& at, const fs::path& to = {}) {
  throw fs::filesystem_error(what, at, to, std::error_code(errno, std::generic_category()));
}

// Why a file could not be opened to write: what the disk says, or that its name is a pipe's or a device's.
[[noreturn]] void not_opened(const fs::path& at) {
  if (errno == ENXIO || errno == EINVAL) throw Error("cannot write " + at.string() + ": it is no plain file");
  failed("cannot write", at);
}

}  // namespace

std::ofstream Beneath::write(bool on) const {
  const Handle file = open(O_WRONLY | O_CREAT | (on ? O_APPEND : O_TRUNC));
  std::ofstream out;
  if (file) out.open(file.name(), std::ios::binary | (on ? std::ios::app : std::ios::trunc));
  if (!out.is_open()) not_opened(at_);
  return out;
}

std::fstream Beneath::remake() const {
  const Handle file = open(O_RDWR | O_CREAT | O_TRUNC);
  std::fstream out;
  if (file) out.open(file.name(), std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
  if (!out.is_open()) not_opened(at_);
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

// 1: moved to where nothing was. 0: something is there. -1, and errno: it can't be.
int move_new(int from, const char* name, int onto, const char* to) {
#if defined(__linux__) && defined(SYS_renameat2)
  constexpr unsigned kNoReplace = 1;
  if (::syscall(SYS_renameat2, from, name, onto, to, kNoReplace) == 0) return 1;
#elif defined(__APPLE__)
  if (::renameatx_np(from, name, onto, to, RENAME_EXCL) == 0) return 1;
#else
  errno = ENOSYS;
#endif
  if (errno == EEXIST) return 0;
  if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP) return -1;
  // a file system that has no such step: a second name for the file, which is refused where one is, then the first goes
  if (::linkat(from, name, onto, to, 0) == 0) {
    ::unlinkat(from, name, 0);
    return 1;
  }
  if (errno == EEXIST) return 0;
  // nor second names (a memory stick), or it is a folder
  if (type_at(onto, to) != 0) return 0;
  return ::renameat(from, name, onto, to) == 0 ? 1 : -1;
}

// Of this program and no other, one it was forked from too, and new each time: digits and -.
std::string own_words() {
  static std::atomic<unsigned> serial{0};
  static const unsigned seed = std::random_device{}();
  return std::to_string(::getpid()) + "-" + std::to_string(seed) + "-" + std::to_string(serial++);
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

bool Beneath::rename_new(const Beneath& to) const {
  const Handle from = parent(), onto = to.parent();
  if (!from || !onto) failed("rename", at_, to.at_);
  const int moved = move_new(from.get(), names_.back().c_str(), onto.get(), to.names_.back().c_str());
  if (moved < 0) failed("rename", at_, to.at_);
  return moved == 1;
}

bool Beneath::put(std::string_view bytes, const Put& how) const {
  const Handle folder = parent();
  if (!folder) failed("cannot write", at_);
  const char* name = names_.back().c_str();
  struct stat was{};
  const bool there = ::fstatat(folder.get(), name, &was, AT_SYMLINK_NOFOLLOW) == 0;
  if (!there && errno != ENOENT) failed("cannot write", at_);
  if (there && S_ISLNK(was.st_mode)) refuse(names_.size() - 1);
  if (there && how.only_new) return false;
  if (there && !S_ISREG(was.st_mode)) {
    errno = S_ISDIR(was.st_mode) ? EISDIR : EINVAL;
    failed("cannot write", at_);
  }
  // another user's file, or a read-only one: the folder alone would let the last step through
  if (there && ::faccessat(folder.get(), name, W_OK, 0) != 0) failed("cannot write", at_);

  const std::string made = ".saving-" + own_words();
  Handle out(::openat(folder.get(), made.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666));
  if (!out) failed("cannot write", at_.parent_path());
  struct Left {  // it goes, unless it is the file by then
    int folder;
    const char* name;
    ~Left() {
      if (name) ::unlinkat(folder, name, 0);
    }
  } left{folder.get(), made.c_str()};
  if (there) {  // before the bytes go in: what only its owner reads is never open to others
    [[maybe_unused]] const int grouped = ::fchown(out.get(), static_cast<uid_t>(-1), was.st_gid);
    if (::fchmod(out.get(), was.st_mode & 07777) != 0) failed("cannot write", at_);
  }
  while (!bytes.empty()) {
    const ssize_t n = ::write(out.get(), bytes.data(), bytes.size());
    if (n > 0) bytes.remove_prefix(static_cast<std::size_t>(n));
    else if (n == 0 || errno != EINTR) {
      if (n == 0) errno = ENOSPC;
      failed("cannot write", at_);
    }
  }
  // a file system with no sync says so, and there is nothing to wait for
  if (::fsync(out.get()) != 0 && errno != EINVAL && errno != ENOTSUP) failed("cannot write", at_);
  if (!out.close()) failed("cannot write", at_);
  std::unique_ptr<const Hold> held(how.hold ? new Hold(folder.get(), names_.back(), at_) : nullptr);
  if (how.still && !how.still()) return false;
  if (held && !held->stands()) return false;
  const int moved = how.only_new                                                      ? move_new(folder.get(), made.c_str(), folder.get(), name)
                    : ::renameat(folder.get(), made.c_str(), folder.get(), name) == 0 ? 1
                                                                                      : -1;
  if (moved < 0) failed("cannot write", at_);
  if (moved == 0) return false;
  left.name = nullptr;
  held.reset();
  // the last step, on the disk too; the file is in place whatever this says
  if (const Handle listed(::openat(folder.get(), ".", kList)); listed) ::fsync(listed.get());
  return true;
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

// ---- one writer at a time (files.hpp has the agreement) ----

namespace {

constexpr std::string_view kMark = ".writing";
constexpr std::size_t kWords = 100;  // more than any hold says

std::string mark_of(const std::string& name) {
  std::size_t cut = name.size() > 200 ? name.size() - 200 : 0;
  while (cut != 0 && (static_cast<unsigned char>(name[cut]) & 0xC0U) == 0x80U) ++cut;  // within a letter
  return "." + name.substr(cut) + std::string(kMark);
}

bool are_words(const std::string& said) {  // a crash can leave none
  return said.size() < kWords && said.find_first_not_of("0123456789abcdef-") == std::string::npos;
}

// What the file `mark` says; nothing where it is gone, or is no file one may read.
std::optional<std::string> said_in(int folder, const char* mark) {
  const int fd = ::openat(folder, mark, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return std::nullopt;
  char some[kWords];
  struct stat st{};
  ssize_t n = -1;
  if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
    do n = ::read(fd, some, sizeof some);
    while (n < 0 && errno == EINTR);
  }
  ::close(fd);
  if (n < 0) return std::nullopt;
  return std::string(some, static_cast<std::size_t>(n));
}

// The holds of this program, by their words: whose thread's each is, the file it has, and how often it is held.
struct Held {
  std::thread::id by;
  dev_t disk;
  ino_t folder;
  std::string mark;
  int times = 1;
};
struct Holds {
  std::mutex mutex;
  std::map<std::string, Held> all;
};
Holds& holds() {
  static Holds h;
  return h;
}

}  // namespace

Hold::Hold(const Beneath& file) {
  const Beneath::Handle folder = file.parent();
  if (!folder && errno != ENOENT && errno != ENOTDIR) failed("cannot open", file.at_.parent_path());
  if (!folder) return;  // so no file either: what is about to be done says so
  if (type_at(folder.get(), file.names_.back().c_str()) == S_IFLNK) file.refuse(file.names_.size() - 1);
  take(folder.get(), file.names_.back(), file.at_);
}

Hold::Hold(int folder, const std::string& name, const fs::path& at) { take(folder, name, at); }

void Hold::take(int folder, const std::string& name, const fs::path& at) {
  if (name.ends_with(".pbr")) return;
  const std::string mark = mark_of(name);
  auto in = std::make_unique<const Beneath::Handle>(::fcntl(folder, F_DUPFD_CLOEXEC, 0));
  struct stat where{};
  if (!*in || ::fstat(in->get(), &where) != 0) failed("cannot open", at.parent_path());
  // This thread's own, once more: the one it has for this file, or (a Mac's disk has another name for it) with these words.
  // One that was taken away since is still its own: it stands no more.
  const auto own = [&](const std::optional<std::string>& is) {
    Holds& h = holds();
    const std::lock_guard lock(h.mutex);
    for (auto& [said, held] : h.all) {
      if (held.by != std::this_thread::get_id()) continue;
      if (said != is && (held.disk != where.st_dev || held.folder != where.st_ino || held.mark != mark)) continue;
      ++held.times;
      said_ = said;
      mark_ = held.mark;
      return true;
    }
    return false;
  };
  if (own(std::nullopt)) return void(folder_ = std::move(in));

  const std::string mine = own_words();
  std::optional<std::string> theirs;
  for (auto since = std::chrono::steady_clock::now();; std::this_thread::sleep_for(std::chrono::milliseconds(1))) {
    const int fd = ::openat(in->get(), mark.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
    if (fd >= 0) {
      const ssize_t n = ::write(fd, mine.data(), mine.size());
      int why = n == static_cast<ssize_t>(mine.size()) ? 0 : n < 0 ? errno
                                                                   : ENOSPC;
      if (::close(fd) != 0 && why == 0) why = errno;
      if (why == 0) break;
      ::unlinkat(in->get(), mark.c_str(), 0);
      errno = why;
      failed("cannot write", at);
    }
    if (errno != EEXIST) failed("cannot write", at.parent_path());
    const mode_t type = type_at(in->get(), mark.c_str());
    std::optional<std::string> is = said_in(in->get(), mark.c_str());
    if (is && own(is)) return void(folder_ = std::move(in));
    if ((type != 0 && type != S_IFREG) || (is && !are_words(*is))) {  // not a hold's, and not ours to take away
      errno = EEXIST;
      failed("cannot write", at.parent_path() / fs::path(mark));
    }
    const auto now = std::chrono::steady_clock::now();
    if (type == 0 || is != theirs) {
      theirs = std::move(is);
      since = now;
    } else if (now - since > kLeft && ::unlinkat(in->get(), mark.c_str(), 0) != 0 && errno != ENOENT) {
      failed("cannot write", at.parent_path());
    }
  }
  Holds& h = holds();
  const std::lock_guard lock(h.mutex);
  h.all[mine] = {.by = std::this_thread::get_id(), .disk = where.st_dev, .folder = where.st_ino, .mark = mark};
  mark_ = mark;
  said_ = mine;
  folder_ = std::move(in);
}

Hold::~Hold() {
  if (!folder_) return;
  {
    Holds& h = holds();
    const std::lock_guard lock(h.mutex);
    const auto it = h.all.find(said_);
    if (it == h.all.end() || --it->second.times > 0) return;
    h.all.erase(it);
  }
  if (stands()) ::unlinkat(folder_->get(), mark_.c_str(), 0);  // not one that somebody else made since
}

bool Hold::stands() const { return !folder_ || said_in(folder_->get(), mark_.c_str()) == said_; }

bool Hold::is(const Beneath& file) {
  const std::string& name = file.names_.back();
  if (!name.starts_with('.') || !name.ends_with(kMark) || name.size() == kMark.size()) return false;
  const Beneath::Handle folder = file.parent();
  const mode_t type = folder ? type_at(folder.get(), name.c_str()) : 0;
  if (type != 0 && type != S_IFREG) return false;
  return are_words((folder ? said_in(folder.get(), name.c_str()) : std::nullopt).value_or(""));
}

}  // namespace paperboat::files
// trial: a change the C++ tests read
