#pragma once
// How paperboatd tells its helper which leases have a pbr socket of their own (docs/pbr/api.md 1.1), on the socket
// between the two (--parent), a line for each:
//
//   door {"lease":"…","socket":"…/pbr.sock","walled":true,"folders":[{"root":"project","dir":"…","seen":"…",
//         "write":true,"readonly_paths":[…]}, …]}
//   leave <lease>
//
// With a `door` line go the socket itself, listening, and its folders, open. paperboatd makes and opens them before the
// lease's runtime starts and keeps them, so a helper that is started again is handed the same ones: no socket is ever
// made in a folder a runtime writes, and no folder is looked for by a name it could have changed.
#include "service.hpp"

#include <paperboat/manager.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

namespace paperboat::pbrd {

inline constexpr std::size_t kMostHanded = 8;  // open files with one line

// Sends `line` whole, and with its first byte the open files `with`. False when the helper doesn't take it: it is stuck,
// or gone.
inline bool send_line(int to, const std::string& line, const std::vector<int>& with = {}) {
  std::size_t sent = 0;
  while (sent < line.size()) {
    iovec bytes{const_cast<char*>(line.data()) + sent, line.size() - sent};
    msghdr message{};
    message.msg_iov = &bytes;
    message.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(kMostHanded * sizeof(int))] = {};
    if (sent == 0 && !with.empty()) {
      if (with.size() > kMostHanded) return false;
      message.msg_control = control;
      message.msg_controllen = static_cast<socklen_t>(CMSG_SPACE(with.size() * sizeof(int)));
      cmsghdr* head = CMSG_FIRSTHDR(&message);
      head->cmsg_level = SOL_SOCKET;
      head->cmsg_type = SCM_RIGHTS;
      head->cmsg_len = static_cast<socklen_t>(CMSG_LEN(with.size() * sizeof(int)));
      std::memcpy(CMSG_DATA(head), with.data(), with.size() * sizeof(int));
    }
    const ssize_t n = ::sendmsg(to, &message, MSG_DONTWAIT);  // SIGPIPE is ignored on both sides
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

inline bool send_door(int to, const LeaseSocket& s) {
  std::vector<int> with = {s.listening};
  ojson folders = ojson::array();
  for (const LeaseSocket::Folder& f : s.folders) {
    folders.push_back({{"root", f.root}, {"dir", f.dir.string()}, {"seen", f.seen}, {"write", f.write}, {"readonly_paths", f.readonly_paths}});
    if (f.held >= 0) with.push_back(f.held);
  }
  const ojson door = {{"lease", s.lease}, {"socket", s.socket.string()}, {"walled", s.walled}, {"folders", folders}};
  return send_line(to, "door " + door.dump() + "\n", with);
}

// A lease's socket as the helper is to serve it.
struct Opening {
  Door door;
  int listening = -1;
  std::vector<int> held = {};  // its folders, open, in their order; none where the system has no use for them
  bool walled = true;          // to be shut where what serves it can't be held to these folders
};

// The helper's end: reads what paperboatd says, as it comes.
class Doorbell {
 public:
  explicit Doorbell(int from) : from_(from) {}
  ~Doorbell() {
    for (const auto& files : handed_) close_all(files);
  }
  Doorbell(const Doorbell&) = delete;
  Doorbell& operator=(const Doorbell&) = delete;

  // Waits for some of it; false when paperboatd is gone.
  bool next(const std::function<void(Opening)>& open, const std::function<void(const std::string& lease)>& leave) {
    char chunk[4096];
    alignas(cmsghdr) char control[CMSG_SPACE(kMostHanded * sizeof(int))];
    iovec bytes{chunk, sizeof chunk};
    msghdr message{};
    message.msg_iov = &bytes;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof control;
#ifdef MSG_CMSG_CLOEXEC
    const ssize_t n = ::recvmsg(from_, &message, MSG_CMSG_CLOEXEC);
#else
    const ssize_t n = ::recvmsg(from_, &message, 0);
#endif
    if (n < 0 && errno == EINTR) return true;
    if (n <= 0) return false;
    for (cmsghdr* head = CMSG_FIRSTHDR(&message); head; head = CMSG_NXTHDR(&message, head)) {
      if (head->cmsg_level != SOL_SOCKET || head->cmsg_type != SCM_RIGHTS) continue;
      std::vector<int> files((head->cmsg_len - CMSG_LEN(0)) / sizeof(int));
      std::memcpy(files.data(), CMSG_DATA(head), files.size() * sizeof(int));
      for (const int fd : files) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
      if (!files.empty()) handed_.push_back(std::move(files));
    }
    said_.append(chunk, static_cast<std::size_t>(n));
    for (std::size_t end; (end = said_.find('\n')) != std::string::npos;) {
      const std::string line = said_.substr(0, end);
      said_.erase(0, end + 1);
      if (line.starts_with("leave ")) leave(line.substr(6));
      if (line.starts_with("door ")) opened(line.substr(5), open);
    }
    return true;
  }

 private:
  static void close_all(const std::vector<int>& files) {
    for (const int fd : files) ::close(fd);
  }

  static std::string bound_at(int socket) {
    sockaddr_un at{};
    socklen_t length = sizeof at;
    if (::getsockname(socket, reinterpret_cast<sockaddr*>(&at), &length) != 0 || at.sun_family != AF_UNIX) return {};
    return {at.sun_path, ::strnlen(at.sun_path, sizeof at.sun_path)};
  }

  void opened(const std::string& text, const std::function<void(Opening)>& open) {
    const ojson said = ojson::parse(text, nullptr, false);
    if (!said.is_object()) return;
    // The files that came with this line, known by the socket's own name: were some lost on the way, another lease's
    // would be next.
    const std::string socket = said.value("socket", "");
    const auto mine = std::find_if(handed_.begin(), handed_.end(), [&](const auto& files) { return !socket.empty() && bound_at(files.front()) == socket; });
    if (mine == handed_.end()) return;
    Opening o;
    o.listening = mine->front();
    o.held.assign(mine->begin() + 1, mine->end());
    handed_.erase(mine);
    o.door.lease = said.value("lease", "");
    o.walled = said.value("walled", true);
    for (const ojson& f : said.value("folders", ojson::array()))
      o.door.folders.push_back({{.id = f.value("root", ""),
                                 .dir = f.value("dir", ""),
                                 .write = f.value("write", false),
                                 .readonly_paths = f.value("readonly_paths", std::vector<std::string>()),
                                 .lease = o.door.lease},
                                f.value("seen", "")});
    if (o.door.lease.empty() || o.door.folders.empty() || (o.walled && o.held.size() != o.door.folders.size())) {
      ::close(o.listening);
      close_all(o.held);
      return;
    }
    open(std::move(o));
  }

  int from_;
  std::string said_;
  std::vector<std::vector<int>> handed_;
};

}  // namespace paperboat::pbrd
