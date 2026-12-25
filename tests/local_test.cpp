// Whose a connection within this computer is (src/local), with connections of this program's and, where sudo or podman
// lets it be somebody else, of a second user's.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "paperboat/local/local.hpp"

namespace fs = std::filesystem;
using paperboat::local::own_connection;
using paperboat::local::refusal;

namespace {

struct Socket {
  int fd = -1;
  explicit Socket(int fd_) : fd(fd_) { REQUIRE(fd >= 0); }
  Socket(Socket&& other) noexcept : fd(std::exchange(other.fd, -1)) {}
  Socket& operator=(Socket&&) = delete;
  ~Socket() { shut(); }
  void shut() {
    if (fd >= 0) ::close(std::exchange(fd, -1));
  }
};

struct Server {
  Socket socket{::socket(AF_INET, SOCK_STREAM, 0)};
  std::uint16_t port = 0;
  Server() {
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof at;
    REQUIRE(::bind(socket.fd, reinterpret_cast<sockaddr*>(&at), size) == 0);
    REQUIRE(::listen(socket.fd, 8) == 0);
    REQUIRE(::getsockname(socket.fd, reinterpret_cast<sockaddr*>(&at), &size) == 0);
    port = ntohs(at.sin_port);
  }
  // The next connection, and the port its client has.
  std::pair<Socket, std::uint16_t> next() const {
    sockaddr_in from{};
    socklen_t size = sizeof from;
    Socket met(::accept(socket.fd, reinterpret_cast<sockaddr*>(&from), &size));
    return {std::move(met), ntohs(from.sin_port)};
  }
  Socket client() const {
    Socket one(::socket(AF_INET, SOCK_STREAM, 0));
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(port);
    REQUIRE(::connect(one.fd, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0);
    return one;
  }
};

// What the server of an app called Example answers, and what its log gets.
std::pair<std::string, std::string> answer(const std::string& client, std::uint16_t client_port, std::uint16_t port) {
  std::ostringstream log;
  auto* const was = std::cerr.rdbuf(log.rdbuf());
  const std::string said = refusal("Example", client, client_port, "127.0.0.1", port);
  std::cerr.rdbuf(was);
  return {said, log.str()};
}

}  // namespace

TEST_CASE("a connection of this user's program is its own") {
  const Server server;
  const Socket client = server.client();
  const auto [met, from] = server.next();
  CHECK(own_connection("127.0.0.1", from, "127.0.0.1", server.port));
  CHECK(own_connection("::ffff:127.0.0.1", from, "::ffff:127.0.0.1", server.port));  // as a server for both sees it
  CHECK(answer("127.0.0.1", from, server.port) == std::pair<std::string, std::string>{});
  // one that isn't there is nobody's
  CHECK_FALSE(own_connection("127.0.0.1", from, "127.0.0.1", 1));
}

TEST_CASE("so is one of a program that speaks IPv6 to 127.0.0.1") {
  const Server server;
  const int fd = ::socket(AF_INET6, SOCK_STREAM, 0);
  if (fd < 0) SKIP("no IPv6 on this computer");
  const Socket client(fd);
  sockaddr_in6 to{};
  to.sin6_family = AF_INET6;
  to.sin6_port = htons(server.port);
  REQUIRE(::inet_pton(AF_INET6, "::ffff:127.0.0.1", &to.sin6_addr) == 1);
  REQUIRE(::connect(client.fd, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0);
  const auto [met, from] = server.next();
  CHECK(own_connection("127.0.0.1", from, "127.0.0.1", server.port));
}

TEST_CASE("a connection its program has closed is nobody's, never root's") {
  const Server server;
  Socket client = server.client();
  REQUIRE(::send(client.fd, "x", 1, 0) == 1);
  client.shut();
  const auto [met, from] = server.next();
  CHECK_FALSE(own_connection("127.0.0.1", from, "127.0.0.1", server.port));
}

TEST_CASE("another user's connection is refused in one sentence, and the log says so once") {
  std::string somebody;
  for (const char* const as : {"sudo -n -u nobody", "podman unshare setpriv --reuid=33 --clear-groups"})
    if (somebody.empty() && std::system((std::string(as) + " true > /dev/null 2>&1").c_str()) == 0) somebody = as;
  if (somebody.empty()) SKIP("neither sudo nor podman lets this be another user");
  const Server server;
  // it says its process, and holds the connection until this closes its end
  const fs::path started = fs::temp_directory_path() / ("local_test_" + std::to_string(::getpid()));
  const std::string held = "echo $$; exec 3<>/dev/tcp/127.0.0.1/" + std::to_string(server.port) + "; read -r _ <&3";
  REQUIRE(std::system((somebody + " bash -c '" + held + "' > '" + started.string() + "' &").c_str()) == 0);
  const auto [met, from] = server.next();
  CHECK_FALSE(own_connection("127.0.0.1", from, "127.0.0.1", server.port));
  const auto [said, log] = answer("127.0.0.1", from, server.port);
  CHECK(said == "This Example belongs to another user of this computer.\n");
  CHECK(log == "Example refused a connection: no program of this user has its other end\n");
  CHECK(answer("127.0.0.1", from, server.port).second.empty());
#ifdef __linux__  // macOS says it of another user to root alone
  // a server that names this user, by its number here, answers it too, and still no other
  struct stat its{};
  long pid = 0;
  std::ifstream(started) >> pid;
  REQUIRE(::stat(("/proc/" + std::to_string(pid)).c_str(), &its) == 0);
  CHECK(own_connection("127.0.0.1", from, "127.0.0.1", server.port, its.st_uid));
  CHECK(refusal("Example", "127.0.0.1", from, "127.0.0.1", server.port, its.st_uid).empty());
  CHECK_FALSE(own_connection("127.0.0.1", from, "127.0.0.1", server.port, its.st_uid + 1));
#endif
  fs::remove(started);
}

TEST_CASE("when the system gives no answer nobody is let in, and the log says why") {
  CHECK_THROWS_WITH(own_connection("192.0.2.1", 5000, "127.0.0.1", 80), "192.0.2.1 is no loopback address");
  const auto [said, log] = answer("192.0.2.1", 5000, 80);
  CHECK(said == "Example can't tell whose connection this is, so it doesn't answer. Its log says why.\n");
  CHECK(log == "Example refused a connection: the system doesn't say whose it is (192.0.2.1 is no loopback address)\n");
}
