#include "remove.hpp"

#include <string>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <memory>
#endif

namespace fs = std::filesystem;

namespace paperboat::trash {

#ifdef _WIN32

void remove_under(const fs::path&, const fs::path& path) { fs::remove_all(path); }  // Windows' own: it removes a link as one

#else
namespace {

[[noreturn]] void failed(const std::string& name) { throw std::system_error(errno, std::generic_category(), name); }

/** A folder held open. */
class Held {
 public:
  explicit Held(int fd) : fd_(fd) {}
  ~Held() {
    if (fd_ >= 0) ::close(fd_);
  }
  Held(const Held&) = delete;
  Held& operator=(const Held&) = delete;
  void take(int fd) {
    if (fd_ >= 0) ::close(fd_);
    fd_ = fd;
  }
  int fd() const { return fd_; }

 private:
  int fd_;
};

constexpr int kFolder = O_RDONLY | O_DIRECTORY | O_CLOEXEC;

std::vector<std::string> names_in(int dir, const std::string& of) {
  const int again = ::openat(dir, ".", kFolder);  // closedir closes the one it is given
  if (again < 0) failed(of);
  const std::unique_ptr<DIR, int (*)(DIR*)> listing(::fdopendir(again), ::closedir);
  if (!listing) {
    const int why = errno;
    ::close(again);
    errno = why;
    failed(of);
  }
  std::vector<std::string> out;
  for (;;) {
    errno = 0;
    const dirent* e = ::readdir(listing.get());
    if (!e) break;
    if (const std::string name = e->d_name; name != "." && name != "..") out.push_back(name);
  }
  if (errno) failed(of);
  return out;
}

void remove_in(int dir, const std::string& name) {
  const Held held(::openat(dir, name.c_str(), kFolder | O_NOFOLLOW));
  if (held.fd() < 0) {
    if (errno == ENOENT) return;
    if (errno != ENOTDIR && errno != ELOOP) failed(name);
    if (::unlinkat(dir, name.c_str(), 0) != 0 && errno != ENOENT) failed(name);  // a file, or a link
    return;
  }
  for (const std::string& n : names_in(held.fd(), name)) remove_in(held.fd(), n);
  if (::unlinkat(dir, name.c_str(), AT_REMOVEDIR) == 0 || errno == ENOENT) return;
  if (errno != ENOTDIR || ::unlinkat(dir, name.c_str(), 0) != 0) failed(name);  // a link took its place: only the link goes
}

}  // namespace

void remove_under(const fs::path& base, const fs::path& path) {
  std::vector<std::string> parts;
  for (const fs::path& part : path.lexically_normal().lexically_relative(base.lexically_normal())) parts.push_back(part.string());
  if (parts.empty() || parts.front() == ".." || parts.front() == ".") throw std::system_error(std::make_error_code(std::errc::invalid_argument), path.string());
  Held up(::open(base.c_str(), kFolder));
  if (up.fd() < 0) failed(base.string());
  for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
    const int next = ::openat(up.fd(), parts[i].c_str(), kFolder | O_NOFOLLOW);
    if (next < 0) failed(parts[i]);
    up.take(next);
  }
  remove_in(up.fd(), parts.back());
}
#endif

}  // namespace paperboat::trash
