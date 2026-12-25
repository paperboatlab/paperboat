#include "paperboat/local/local.hpp"

#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <unistd.h>

#include <array>
#include <cstring>
#endif
#ifdef __APPLE__
#include <libproc.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <system_error>
#include <vector>
#elif !defined(_WIN32)
#include <cstdio>
#include <fstream>
#include <sstream>
#endif

namespace paperboat::local {

#ifndef _WIN32
namespace {

// One end of a connection: its address as four words in the network's order, an IPv4 one in the last.
struct End {
  std::array<std::uint32_t, 4> words{};
  std::uint16_t port = 0;
  bool v4 = false;
};

End end_of(std::string_view address, std::uint16_t port) {
  End end;
  end.port = port;
  if (address.starts_with("::ffff:")) address.remove_prefix(7);
  const std::string a(address);
  if (inet_pton(AF_INET, a.c_str(), &end.words[3]) == 1 && (ntohl(end.words[3]) >> 24) == 127) {
    end.v4 = true;
    end.words[2] = htonl(0xffff);
  } else if (a == "::1") {
    end.words = {0, 0, 0, htonl(1)};
  } else {
    throw std::runtime_error(a + " is no loopback address");
  }
  return end;
}

#ifdef __APPLE__
// `user` when one of its programs has the client's end, else nobody: another's files are shown to root alone.
std::optional<uid_t> has(uid_t user, const End& client, const End& server) {
  std::vector<pid_t> pids(static_cast<std::size_t>(std::max(0, proc_listpids(PROC_UID_ONLY, user, nullptr, 0))) / sizeof(pid_t) + 64);
  const int listed = proc_listpids(PROC_UID_ONLY, user, pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
  if (listed <= 0) throw std::system_error(errno, std::generic_category(), "proc_listpids");
  pids.resize(static_cast<std::size_t>(listed) / sizeof(pid_t));
  // a page asks many times in a row, and its browser is looked at first
  static std::atomic<pid_t> last = 0;
  std::stable_partition(pids.begin(), pids.end(), [was = last.load()](pid_t pid) { return pid == was; });
  const auto is = [](const auto& there, int port, const End& end) {
    return ntohs(static_cast<std::uint16_t>(port)) == end.port &&
           (end.v4 ? there.ina_46.i46a_addr4.s_addr == end.words[3] : std::memcmp(&there.ina_6, end.words.data(), 16) == 0);
  };
  for (const pid_t pid : pids) {
    const int size = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, nullptr, 0);
    if (size <= 0) continue;  // gone, or not ours to look at
    std::vector<proc_fdinfo> files(static_cast<std::size_t>(size) / sizeof(proc_fdinfo) + 32);
    const int got = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, files.data(), static_cast<int>(files.size() * sizeof(proc_fdinfo)));
    files.resize(static_cast<std::size_t>(std::max(0, got)) / sizeof(proc_fdinfo));
    for (const proc_fdinfo& file : files) {
      socket_fdinfo s{};
      if (file.proc_fdtype != PROX_FDTYPE_SOCKET ||
          proc_pidfdinfo(pid, file.proc_fd, PROC_PIDFDSOCKETINFO, &s, sizeof s) != static_cast<int>(sizeof s) ||
          s.psi.soi_kind != SOCKINFO_TCP)
        continue;
      const in_sockinfo& in = s.psi.soi_proto.pri_tcp.tcpsi_ini;
      if (!is(in.insi_laddr, in.insi_lport, client) || !is(in.insi_faddr, in.insi_fport, server)) continue;
      last = pid;
      return user;
    }
  }
  return std::nullopt;
}

std::optional<uid_t> user_of(const End& client, const End& server, std::optional<std::uint32_t> also) {
  const auto mine = has(geteuid(), client, server);
  return mine || !also ? mine : has(*also, client, server);
}
#else
// `end` as the kernel's table writes it: each word as this machine reads it, in hex. `six`: in the table of IPv6.
std::string row_end(const End& end, bool six) {
  char text[8 * 4 + 1 + 4 + 1];
  if (six)
    std::snprintf(text, sizeof text, "%08X%08X%08X%08X:%04X", end.words[0], end.words[1], end.words[2], end.words[3], end.port);
  else
    std::snprintf(text, sizeof text, "%08X:%04X", end.words[3], end.port);
  return text;
}

// The user in the row of the client's end. A row without a socket (its inode is 0) is of a connection its program has
// closed: it is listed as root's, and is nobody's.
std::optional<uid_t> look(const End& client, const End& server) {
  // a program that speaks IPv6 to 127.0.0.1 has its end in the second table
  for (const bool six : {false, true}) {
    if (!six && !client.v4) continue;
    const char* const table = six ? "/proc/net/tcp6" : "/proc/net/tcp";
    std::ifstream rows(table);
    if (!rows) {
      if (six && client.v4) continue;  // a computer without IPv6
      throw std::runtime_error(std::string("can't read ") + table);
    }
    const std::string ends = " " + row_end(client, six) + " " + row_end(server, six) + " ";
    for (std::string row; std::getline(rows, row);) {
      if (row.find(ends) == std::string::npos) continue;
      std::istringstream fields(row);
      std::string skipped;
      for (int i = 0; i < 7; ++i) fields >> skipped;
      uid_t user = 0;
      unsigned long long timeout = 0, inode = 0;
      if (!(fields >> user >> timeout >> inode)) throw std::runtime_error(std::string(table) + " has another form");
      return inode == 0 ? std::nullopt : std::optional(user);
    }
  }
  return std::nullopt;
}

// The table can move under its reader, past the one row: only a second look without it says it isn't there.
std::optional<uid_t> user_of(const End& client, const End& server, std::optional<std::uint32_t>) {
  const auto user = look(client, server);
  return user ? user : look(client, server);
}
#endif

}  // namespace

bool own_connection(const std::string& client, std::uint16_t client_port, const std::string& server,
                    std::uint16_t server_port, std::optional<std::uint32_t> also) {
  const auto user = user_of(end_of(client, client_port), end_of(server, server_port), also);
  return user && (*user == geteuid() || *user == 0 || *user == also);
}

std::string refusal(const std::string& app, const std::string& client, std::uint16_t client_port, const std::string& server,
                    std::uint16_t server_port, std::optional<std::uint32_t> also) {
  const auto log = [&](const std::string& why) {
    static std::mutex mutex;
    static std::set<std::string> said;
    const std::lock_guard lock(mutex);
    if (said.insert(app + why).second) std::cerr << app << " refused a connection: " << why << std::endl;
  };
  try {
    if (own_connection(client, client_port, server, server_port, also)) return {};
  } catch (const std::exception& e) {
    log(std::string("the system doesn't say whose it is (") + e.what() + ")");
    return app + " can't tell whose connection this is, so it doesn't answer. Its log says why.\n";
  }
  log("no program of this user has its other end");
  return "This " + app + " belongs to another user of this computer.\n";
}
#else
bool own_connection(const std::string&, std::uint16_t, const std::string&, std::uint16_t, std::optional<std::uint32_t>) {
  throw std::runtime_error("not known on Windows");
}
std::string refusal(const std::string&, const std::string&, std::uint16_t, const std::string&, std::uint16_t,
                    std::optional<std::uint32_t>) {
  return {};
}
#endif

}  // namespace paperboat::local
