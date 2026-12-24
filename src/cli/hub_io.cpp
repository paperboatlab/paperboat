// What every writer of a hub's files shares: a file written whole or not at all, a lock between processes, the system's
// reasons in words, JSON that never fails on a name's bytes. hub.cpp, hub_history.cpp and main.cpp (hub.toml's [packages])
// write through here.
#include "hub.hpp"

#include "paperboat/paths.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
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

bool disk_full(int e) { return e == ENOSPC || e == EDQUOT; }

std::map<std::string, int>& held() {
  static std::map<std::string, int> h;
  return h;
}

bool alive(long pid) { return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM; }

// A lock whose owner is gone (its pid isn't running), or that is older than two minutes, is nobody's.
bool stale_lock(const fs::path& dir) {
  struct stat st{};
  if (::stat(dir.c_str(), &st) != 0) return false;  // gone meanwhile
  if (std::time(nullptr) - st.st_mtime > 120) return true;
  std::ifstream in(dir / "pid");
  long pid = 0;
  if (!(in >> pid)) return false;  // no pid yet: its owner is between mkdir and writing it
  return pid != static_cast<long>(::getpid()) && !alive(pid);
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
  for (int wait = 5;; wait = std::min(wait * 2, 50)) {
    if (::mkdir(dir.c_str(), 0777) == 0) break;
    const int e = errno;
    if (disk_full(e)) return;
    if (e != EEXIST) throw HubError("can't lock " + dir.string() + ": " + plain_errno(e), 1);
    if (stale_lock(dir)) {
      fs::remove_all(dir, ec);
      continue;
    }
    ::usleep(static_cast<useconds_t>(wait) * 1000);
  }
  std::ofstream(dir / "pid") << ::getpid();  // a lock without its pid is still a lock: it ages out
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
  fs::remove_all(key_, ec);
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
