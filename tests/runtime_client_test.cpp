// RuntimeClient against a stand-in runtime of this test's own: a socket that says what a broken one would.

#include "../src/lib/posix.hpp"
#include "paperboat/runtime.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

// A frame's four bytes of length, then what there is of its body, in one send that raises no SIGPIPE: the client may
// have shut the socket by then.
void send_frame(int fd, std::uint32_t length, const std::string& body = "") {
  std::string frame(4, '\0');
  std::memcpy(frame.data(), &length, 4);
  frame += body;
  ::send(fd, frame.data(), frame.size(), MSG_NOSIGNAL);
}

// Listens as a runtime does, takes one connection and gives it to `serve`.
struct StandIn {
  fs::path ipc = fs::temp_directory_path() / ("pb-rc-" + std::to_string(::getpid()));
  int listening = ::socket(AF_UNIX, SOCK_STREAM, 0);
  std::thread runtime;

  explicit StandIn(const std::function<void(int)>& serve) {
    fs::create_directories(ipc);
    sockaddr_un sa{};
    sa.sun_family = AF_UNIX;
    const std::string path = (ipc / "runtime.sock").string();
    std::memcpy(sa.sun_path, path.c_str(), path.size() + 1);
    ::unlink(path.c_str());
    REQUIRE(::bind(listening, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
    REQUIRE(::listen(listening, 1) == 0);
    runtime = std::thread([this, serve] {
      const int c = posix::accept_cloexec(listening);  // on a Mac, a socket that raises no SIGPIPE either
      serve(c);
      ::close(c);
    });
  }
  ~StandIn() {
    runtime.join();
    ::close(listening);
    fs::remove_all(ipc);
  }
};

}  // namespace

TEST_CASE("a frame over 256 MiB from a runtime is refused, its body never read", "[runtime-client]") {
  constexpr std::uint32_t over = (256U << 20) + 1;
  SECTION("in answer to a request") {
    StandIn runtime([](int fd) {
      const std::string hello = R"({"type":"hello","protocol":"paperboat-runtime/0"})";
      send_frame(fd, static_cast<std::uint32_t>(hello.size()), hello);
      char request[256];
      if (::read(fd, request, sizeof request) > 0) send_frame(fd, over);
    });
    RuntimeClient client(runtime.ipc);
    CHECK_THROWS_WITH(client.request("eval"), ContainsSubstring("a frame over 256 MiB"));
    CHECK_THROWS_AS(client.request("eval"), RuntimeError);  // that connection is done with
  }
  SECTION("as its hello") {
    StandIn runtime([](int fd) { send_frame(fd, over); });
    CHECK_THROWS_WITH(RuntimeClient{runtime.ipc}, ContainsSubstring("a frame over 256 MiB"));
  }
}
#endif
