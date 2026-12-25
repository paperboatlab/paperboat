// A lease's own socket to the pbr service (docs/pbr/api.md 1.1): made, and its folders opened, before its runtime starts.
#include "paperboat/manager.hpp"

#ifndef _WIN32
#include <cstring>
#include <system_error>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "paperboat/sandbox.hpp"
#include "posix.hpp"
#include "text_util.hpp"
#endif

namespace paperboat {

LeaseSocket::~LeaseSocket() {
#ifndef _WIN32
  if (listening >= 0) ::close(listening);
  for (const Folder& f : folders)
    if (f.held >= 0) ::close(f.held);
#endif
}

std::shared_ptr<const LeaseSocket> LeaseSocket::make([[maybe_unused]] const Lease& lease, [[maybe_unused]] const LaunchSpec& spec) {
#ifdef _WIN32
  return nullptr;
#else
  const bool native = lease.backend == "native";
  // Behind a VM no socket of this computer's can be reached from the container.
  if (spec.project.empty() || spec.ipc.empty() || spec.background || spec.relayed || (!native && vm_host())) return nullptr;
  auto s = std::make_shared<LeaseSocket>();
  // Natively, a project that isn't read-only is the user's own process's, all of it: there is nothing to hold.
  s->walled = !native || spec.readonly;
#ifdef __linux__
  if (s->walled && ReadOnlyProject::mechanism().empty()) return nullptr;
#else
  if (s->walled) return nullptr;
#endif
  s->lease = lease.id;
  s->socket = spec.ipc / kPbrSocket;
  const Manifest& m = *spec.manifest;
  const bool write = native ? !spec.readonly : spec.policy.writable_project && !spec.readonly;
  s->folders.push_back({"project", spec.project, native ? spec.project.string() : m.mounts.at("project"), write, lease.readonly_paths});
  if (!spec.work.empty()) s->folders.push_back({"work", spec.work, native ? spec.work.string() : m.mounts.at("work"), true});
  for (Folder& f : s->folders) {
    std::error_code ec;
    f.dir = fs::canonical(f.dir, ec);
    if (ec || !text::valid_utf8(f.dir.string())) return nullptr;  // every name the service says is UTF-8
#ifdef __linux__
    if ((f.held = posix::hold_folder(f.dir.string())) < 0) return nullptr;
#endif
  }
  sockaddr_un at{};
  at.sun_family = AF_UNIX;
  const std::string path = s->socket.string();
  if (path.size() >= sizeof at.sun_path || !text::valid_utf8(path)) return nullptr;
  std::memcpy(at.sun_path, path.c_str(), path.size() + 1);
  s->listening = posix::unix_socket();
  // the user's alone, before anyone may connect to it
  if (s->listening < 0 || ::bind(s->listening, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0 ||
      ::chmod(path.c_str(), 0600) != 0 || ::listen(s->listening, 64) != 0)
    return nullptr;
  return s;
#endif
}

}  // namespace paperboat
