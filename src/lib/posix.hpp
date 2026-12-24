// The few POSIX calls that differ between Linux and macOS (internal; the library and the daemon).
#pragma once
#ifndef _WIN32

#include <fcntl.h>
#include <mutex>
#include <optional>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0  // macOS: unix_socket and accept_cloexec set SO_NOSIGPIPE instead
#endif

namespace paperboat::posix {

// A Mac makes a pipe or a socket and marks it close-on-exec in two steps. A child another thread starts between them
// keeps its ends, and who reads the pipe then waits for that child's end too, not for its own command's. So those two
// steps and every start of a child take turns there. Elsewhere it is one step, and there is nothing to wait for.
class ForkTurn {
#ifdef __APPLE__
  static inline std::mutex mutex_;
  std::lock_guard<std::mutex> lock_{mutex_};
#endif
 public:
  ForkTurn() {}
};

inline pid_t fork_in_turn() {
  const ForkTurn turn;
  return ::fork();
}

inline void cloexec_nosigpipe([[maybe_unused]] int fd) {
#ifdef __APPLE__
  ::fcntl(fd, F_SETFD, FD_CLOEXEC);
  int on = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
}

// A close-on-exec AF_UNIX stream socket whose writes never raise SIGPIPE.
inline int unix_socket() {
#ifdef __APPLE__
  const ForkTurn turn;
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd >= 0) cloexec_nosigpipe(fd);
  return fd;
#else
  return ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
#endif
}

inline int accept_cloexec(int listen_fd) {
#ifdef __APPLE__
  const int fd = ::accept(listen_fd, nullptr, nullptr);
  if (fd >= 0) cloexec_nosigpipe(fd);
  return fd;
#else
  return ::accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
#endif
}

// A close-on-exec AF_UNIX stream socket pair (macOS has no SOCK_CLOEXEC).
inline int socketpair_cloexec(int sv[2]) {
#ifdef __APPLE__
  const ForkTurn turn;
  if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return -1;
  ::fcntl(sv[0], F_SETFD, FD_CLOEXEC);
  ::fcntl(sv[1], F_SETFD, FD_CLOEXEC);
  return 0;
#else
  return ::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv);
#endif
}

inline int pipe_cloexec(int fds[2]) {
#ifdef __APPLE__
  const ForkTurn turn;
  if (::pipe(fds) != 0) return -1;
  ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
  ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
  return 0;
#else
  return ::pipe2(fds, O_CLOEXEC);
#endif
}

// Which file is at a path, to tell a socket this process bound from one another process has since put there. Asked while
// the bound socket is open: until then its inode is given to no other file.
struct FileId {
  dev_t dev = 0;
  ino_t ino = 0;
  bool operator==(const FileId&) const = default;
};
inline std::optional<FileId> file_id(const char* path) {
  struct stat st{};
  if (::lstat(path, &st) != 0) return std::nullopt;
  return FileId{st.st_dev, st.st_ino};
}

// Removes the socket this process bound at `path`, and never another's: its folder can go while it serves (the last
// logout takes /run/user/<id>, a Mac cleans its temporary folder), and the next daemon then binds the same path.
inline void unlink_own(const char* path, const std::optional<FileId>& own) {
  if (own && file_id(path) == own) ::unlink(path);
}

}  // namespace paperboat::posix
#endif
