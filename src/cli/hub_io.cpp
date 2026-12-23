// What every writer of a hub's files shares: a file written whole or not at all, the system's reasons in words, JSON that
// never fails on a name's bytes. hub.cpp, hub_history.cpp and main.cpp (hub.toml's [packages]) write through here.
#include "hub.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <system_error>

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
