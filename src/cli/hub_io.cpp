// What every writer of a hub's files shares: a file written whole or not at all, a lock between processes, the system's
// reasons in words, JSON that never fails on a name's bytes. hub.cpp, hub_history.cpp and main.cpp (hub.toml's [packages])
// write through here.
#include "hub.hpp"

#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <regex>
#include <system_error>
#include <vector>

namespace paperboat::hub {

std::string plain_errno(int e) {
  switch (e) {
    case ENOSPC: return "the disk is full";
    case EDQUOT: return "the disk quota is used up";
    case EROFS: return "the disk is read-only";
    case EACCES:
    case EPERM: return "permission is denied";
    case EFBIG: return "the file is too big for this disk or limit";
    case EBUSY: return "it is in use";
    case ENAMETOOLONG: return "the name is too long";
    default: {
      std::string s = std::strerror(e);
      if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
      return s;
    }
  }
}

// Malachite's machine(): MALACHITE_MACHINE (or the host name), every run of characters but letters, digits, _ . and - made one "-". The
// log and the history bundle are written under it by both, so it must come out the same.
std::string machine_name() {
  std::string m;
  for (const char* var : {"PAPERBOAT_MACHINE", "MALACHITE_MACHINE"})
    if (const char* v = std::getenv(var); v && *v && m.empty()) m = v;
  if (m.empty()) {
    char buf[256] = {};
    if (::gethostname(buf, sizeof(buf) - 1) == 0) m = buf;
  }
  std::string out;
  bool run = false;
  for (const char c : m) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-') {
      out += c;
      run = false;
    } else if (!run) {
      out += '-';
      run = true;
    }
  }
  return out.empty() ? "machine" : out;
}

std::string dump_json(const json& j, int indent) { return j.dump(indent, ' ', false, json::error_handler_t::replace); }

namespace {
[[noreturn]] void failed(const std::string& name, int e, const char* did = "saved") {
  const std::string said = name + " couldn't be " + did + ": " + plain_errno(e);
  const auto with_reason = [e](auto error) {
    error.reason = plain_errno(e);
    return error;
  };
  if (e == ENOSPC || e == EDQUOT) throw with_reason(DiskFull(said, 1));
  throw with_reason(HubError(said, 1));
}
}  // namespace

// ── the lock ──

namespace {

constexpr long kLockWait = 120;  // seconds a lock is waited for, and after which one that says no owner is nobody's

bool disk_full(int e) { return e == ENOSPC || e == EDQUOT; }

std::map<std::string, int>& held() {
  static std::map<std::string, int> h;
  return h;
}

bool alive(long pid) { return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM; }

// Whether the process `pid` was there when a lock made at `made` was, and so is its owner: a pid is given again (after a restart
// of the computer, soon). False too when the system doesn't say.
bool there_at(long pid, std::time_t made) {
  static std::map<std::pair<long, std::time_t>, bool> known;  // the answer stays, and a lock is asked about every 50 ms
  const auto [it, fresh] = known.try_emplace({pid, made}, false);
  if (!fresh) return it->second;
  const auto r = ProcessRunner::run_sync({"/bin/ps", "-o", "etime=", "-p", std::to_string(pid)}, "/", {}, std::chrono::seconds(10));
  long days = 0, sum = 0, part = 0;  // how long it has run: [[dd-]hh:]mm:ss
  bool any = false;
  for (const char c : r.stdout_text) {
    if (std::isdigit(static_cast<unsigned char>(c))) part = part * 10 + (c - '0'), any = true;
    else if (c == '-') days = part, part = 0;
    else if (c == ':') sum = (sum + part) * 60, part = 0;
  }
  return it->second = r.ok() && any && std::time(nullptr) - (days * 86400 + sum + part) <= made + 10;
}

// A link that leads nowhere: what it led to is gone, and it still stands. Read twice, as whoever lets a lock go removes the
// link before the folder.
bool leads_nowhere(const fs::path& dir) {
  std::error_code ec;
  const fs::path to = fs::read_symlink(dir, ec);
  if (ec) return false;
  struct stat st{};
  if (::stat(dir.c_str(), &st) == 0 || errno != ENOENT) return false;
  return fs::read_symlink(dir, ec) == to && !ec;
}

// Whether a lock is nobody's: its owner is gone, or it is older than two minutes and doesn't say whose it is, or names a
// process that wasn't there yet when it was made. `pid`: whose it is, 0 when it doesn't say.
bool stale_lock(const fs::path& dir, long& pid) {
  struct stat st{};
  pid = 0;
  if (::stat(dir.c_str(), &st) != 0) return leads_nowhere(dir);  // else gone meanwhile
  std::ifstream in(dir / "pid");
  if (!(in >> pid) || pid < 0) pid = 0;  // none: left so by an older version, or a disk that takes no links
  if (pid && pid != static_cast<long>(::getpid()) && !alive(pid)) return true;
  return std::time(nullptr) - st.st_mtime > kLockWait && (!pid || !there_at(pid, st.st_mtime));
}

// This process's pid in the folder `dir`: 0, or why it couldn't be written.
int say_owner(const fs::path& dir) {
  const std::string pid = std::to_string(::getpid());
  const int fd = ::open((dir / "pid").c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
  if (fd < 0) return errno;
  const ssize_t wrote = ::write(fd, pid.data(), pid.size());
  const int e = wrote == static_cast<ssize_t>(pid.size()) ? 0 : wrote < 0 ? errno
                                                                          : ENOSPC;
  ::close(fd);
  return e;
}

// Makes the lock `dir` with its owner in it from the first moment, so that a command killed on the way leaves none that says no
// owner: the folder is made beside it and linked into place, which no two can do, and an older version finds there the folder
// it knows. 0: made. EEXIST: somebody has it. Else why not.
int make_lock(const fs::path& dir) {
  struct stat st{};
  if (::lstat(dir.c_str(), &st) == 0) return EEXIST;
  const std::string name = dir.filename().string() + "." + std::to_string(::getpid()) + "-" + std::to_string(std::random_device{}());
  const fs::path beside = dir.parent_path() / name;
  int e = ::mkdir(beside.c_str(), 0777) == 0 ? say_owner(beside) : errno;
  if (!e && ::symlink(name.c_str(), dir.c_str()) == 0) return 0;
  if (!e) e = errno;
  std::error_code ec;
  fs::remove_all(beside, ec);
  if (e == EEXIST || disk_full(e)) return e;
  // a disk that takes no links (FAT): the folder is made in place, its owner written after
  if (::mkdir(dir.c_str(), 0777) != 0) return errno;
  say_owner(dir);
  return 0;
}

// Removes the lock `dir`: a link and the folder it leads to, or an older version's folder. The link goes first, so that no lock
// is left that says no owner.
void remove_lock(const fs::path& dir, std::error_code& stuck) {
  std::error_code folder;
  const std::string beside = fs::read_symlink(dir, folder).filename().string();
  if (folder) {
    // its own file first: a Mac's remove_all goes on after a file it can't remove, and says only that the folder isn't empty
    fs::remove(dir / "pid", stuck);
    if (!stuck) fs::remove_all(dir, stuck);
    return;
  }
  fs::remove(dir, stuck);
  std::error_code left;  // what nothing leads to is nobody's lock
  if (!stuck && beside.starts_with(dir.filename().string() + ".")) fs::remove_all(dir.parent_path() / beside, left);
}

}  // namespace

DirLock::DirLock(const fs::path& dir) : key_(dir.string()) {
  int& n = held()[key_];
  if (n > 0) {
    ++n;
    return;
  }
  held().erase(key_);
  std::error_code ec;
  fs::create_directories(dir.parent_path(), ec);
  if (ec) {
    if (disk_full(ec.value())) return;  // no room for the lock: the work goes on without it
    throw HubError("can't make " + dir.parent_path().string() + ": " + plain_errno(ec.value()), 1);
  }
  const auto began = std::chrono::steady_clock::now();
  bool said = false;
  long pid = 0;
  for (int wait = 5;; wait = std::min(wait * 2, 50)) {
    const int e = make_lock(dir);
    if (!e) break;
    if (disk_full(e)) return;
    if (e != EEXIST) throw HubError("can't lock " + dir.string() + ": " + plain_errno(e), 1);
    if (stale_lock(dir, pid)) {
      // several commands can find it so at one moment, and one that removed it a little later would take away the lock another
      // had just made in its place: one at a time removes it, under a lock for that alone, and looks at it again first
      const DirLock one(dir.string() + ".free");
      std::error_code stuck;
      if (stale_lock(dir, pid)) remove_lock(dir, stuck);
      if (disk_full(stuck.value())) return;
      // a command run as root left it, say: the next try would find the same, for ever
      if (stuck && stale_lock(dir, pid)) throw HubError("can't remove " + dir.string() + ": " + plain_errno(stuck.value()), 1);
      continue;
    }
    const auto waited = std::chrono::steady_clock::now() - began;
    const std::string in_use = (dir.filename().string().starts_with("hubs.lock") ? "the list of hubs" : "the hub's history") + std::string(" is in use by ") +
                               (pid ? "process " + std::to_string(pid) : "another command or app");
    if (waited > std::chrono::seconds(kLockWait)) throw HubError(in_use + " · try again when it is done", 1);
    if (!said && waited > std::chrono::seconds(2)) {
      std::cerr << "paperboat: " << in_use << ": waiting for it\n";
      said = true;
    }
    ::usleep(static_cast<useconds_t>(wait) * 1000);
  }
  held()[key_] = 1;
  owner_ = true;
}

DirLock::~DirLock() {
  auto it = held().find(key_);
  if (it == held().end()) return;
  if (!owner_) {
    --it->second;  // a lock this process held already
    return;
  }
  held().erase(it);
  std::error_code ec;
  remove_lock(key_, ec);
}

// ── what a command is in the middle of ──

namespace {
const std::regex kNote(R"re((move|restore)-([0-9]{1,18})\.json)re");
}

UnderWay::UnderWay(const std::string& hub_id, const std::string& what, const json& says)
    : file_(paths::home() / "hubs" / hub_id / (what + "-" + std::to_string(::getpid()) + ".json")) {
  say(says);
  // each looks once its own note is there: of two at once, one at least sees the other
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(file_.parent_path(), ec)) {
    const std::string name = e.path().filename().string();
    std::smatch m;
    if (e.path() == file_ || !std::regex_match(name, m, kNote)) continue;
    const int fd = ::open(e.path().c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    const bool works = fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) != 0;
    if (fd >= 0) ::close(fd);
    if (!works) continue;
    if (fd_ >= 0) ::unlink(file_.c_str()), ::close(fd_);
    throw HubError(says.value("name", hub_id) + (m[1] == "move" ? " is being moved" : " is being restored") + " by process " + m[2].str() + " · try again when it is done", 1);
  }
}

void UnderWay::say(const json& says) {
  std::error_code ec;
  fs::create_directories(file_.parent_path(), ec);
  const fs::path tmp = file_.string() + ".tmp";
  ::unlink(tmp.c_str());
  // no O_CLOEXEC: a Git that outlives this process still holds the note
  const int fd = ec ? -1 : ::open(tmp.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
  int err = ec ? ec.value() : fd < 0 ? errno
                                     : 0;
  const std::string text = dump_json(says) + "\n";
  // locked before it has its name: never there and not held while the command runs
  if (!err && ::flock(fd, LOCK_EX | LOCK_NB) != 0) err = errno;
  if (const ssize_t n = err ? 0 : ::write(fd, text.data(), text.size()); !err && n != static_cast<ssize_t>(text.size())) err = n < 0 ? errno : ENOSPC;
  if (!err && ::fsync(fd) != 0) err = errno;
  if (!err && ::rename(tmp.c_str(), file_.c_str()) != 0) err = errno;
  if (err) {
    if (fd >= 0) ::close(fd);
    ::unlink(tmp.c_str());
    if (disk_full(err)) return;
    throw HubError(file_.string() + " couldn't be written: " + plain_errno(err), 1);
  }
  if (fd_ >= 0) ::close(fd_);  // the note before, whose name this one took
  fd_ = fd;
}

UnderWay::~UnderWay() {
  if (fd_ < 0) return;
  ::unlink(file_.c_str());
  ::close(fd_);
}

void each_stopped(const std::function<bool(const json& says)>& settled) {
  std::error_code ec;
  std::vector<fs::path> notes;
  for (const auto& hub : fs::directory_iterator(paths::home() / "hubs", ec)) {
    std::error_code hc;
    for (const auto& f : fs::directory_iterator(hub.path(), hc)) notes.push_back(f.path());
  }
  for (const auto& file : notes) {
    const std::string name = file.filename().string();
    std::smatch m;
    if (!std::regex_match(name, m, kNote)) continue;
    const int fd = ::open(file.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) continue;
    struct stat mine{}, there{};
    // held: its command runs, or another one settles it now; another file by now, or none: settled meanwhile
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0 && ::fstat(fd, &mine) == 0 && ::stat(file.c_str(), &there) == 0 && mine.st_ino == there.st_ino) {
      std::ifstream in(file, std::ios::binary);
      json says = json::parse(in, nullptr, false);
      bool done = !says.is_object();
      if (!done) {
        says["what"] = m[1].str(), says["pid"] = std::stoll(m[2].str());
        try {
          done = settled(says);
        } catch (const std::exception&) {
          // not now (a lock is held, a file can't be read): the next command tries again
        }
      }
      if (done) ::unlink(file.c_str());
    }
    ::close(fd);
  }
}

void write_file(const fs::path& to, std::string_view data, const WriteOptions& o) {
  const std::string name = to.filename().string();
  struct stat st{};
  std::optional<mode_t> kept;
  if (::lstat(to.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
    if (!(st.st_mode & 0222)) {
      HubError error(name + " is read-only", 1);
      error.reason = "it is read-only";
      throw error;
    }
    if (::access(to.c_str(), W_OK) != 0) failed(name, errno);
    kept = st.st_mode & 07777;
  }
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  if (ec) failed(name, ec.value());
  const std::string tmp = to.string() + "." + std::to_string(::getpid()) + ".tmp";
  ::unlink(tmp.c_str());  // a leftover, or a link at the temporary name, goes: never written through
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, o.mode ? *o.mode : (kept ? *kept : 0666));
  if (fd < 0) failed(name, errno);
  int err = 0;
  for (std::size_t at = 0; !err && at < data.size();) {
    const ssize_t n = ::write(fd, data.data() + at, data.size() - at);
    if (n < 0) {
      if (errno != EINTR) err = errno;
    } else if (n == 0) {
      err = EIO;
    } else {
      at += static_cast<std::size_t>(n);
    }
  }
  if (!err && !o.mode && kept && ::fchmod(fd, *kept) != 0) err = errno;  // what the umask took
  if (!err && ::fsync(fd) != 0) err = errno;
  if (::close(fd) != 0 && !err) err = errno;
  if (!err && o.before_rename) {
    try {
      o.before_rename();
    } catch (...) {
      ::unlink(tmp.c_str());
      throw;
    }
  }
  if (!err && ::rename(tmp.c_str(), to.c_str()) != 0) err = errno;
  if (err) {
    ::unlink(tmp.c_str());
    failed(name, err);
  }
  // the rename itself on disk too: a crash after it leaves the new file, never a name with nothing behind it. The file is in
  // place by now, so a folder that can't be synced is not a file that wasn't saved: no failure is said
  const std::string dir = to.parent_path().empty() ? "." : to.parent_path().string();
  if (const int d = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); d >= 0) {
    (void)::fsync(d);
    ::close(d);
  }
}

}  // namespace paperboat::hub
