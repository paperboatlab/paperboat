// The exec transport's relay (paperboat#1) with no engine: its "exec" is `env`, so `perl -e <relay> <socket>` runs here,
// against a stand-in runtime of this test's own (an echo server on a socket of its own). What a container adds (podman
// exec, the VM) is in runtime_test.cpp ("[runtime]", PAPERBOAT_RUNTIME_TRANSPORT=exec).

#include "paperboat/exec_relay.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

using namespace paperboat;
using namespace std::chrono_literals;

namespace {

bool eventually(const std::function<bool()>& f, std::chrono::milliseconds limit = 10s) {
  for (auto t0 = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - t0 < limit;) {
    if (f()) return true;
    std::this_thread::sleep_for(20ms);
  }
  return f();
}

sockaddr_un address(const fs::path& p) {
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  std::memcpy(sa.sun_path, p.c_str(), p.string().size() + 1);
  return sa;
}

int connect_to(const fs::path& p) {
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  const auto sa = address(p);
  if (::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) != 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

// The stand-in runtime: every connection's bytes back to it, on a thread each, until stop.
struct Echo {
  fs::path path;
  int fd = -1;
  std::atomic<bool> stop{false};
  std::atomic<int> open{0};
  std::thread thread;
  std::vector<std::thread> conns;

  explicit Echo(fs::path p) : path(std::move(p)) {
    fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    const auto sa = address(path);
    REQUIRE(::bind(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) == 0);
    REQUIRE(::listen(fd, 16) == 0);
    thread = std::thread([this] {
      while (!stop) {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 100) <= 0) continue;
        const int c = ::accept(fd, nullptr, nullptr);
        if (c < 0) continue;
        ++open;
        conns.emplace_back([this, c] {
          std::vector<char> buf(1 << 16);
          for (ssize_t n; (n = ::read(c, buf.data(), buf.size())) > 0;)
            for (ssize_t off = 0; off < n;) {
              const ssize_t w = ::write(c, buf.data() + off, static_cast<std::size_t>(n - off));
              if (w <= 0) break;
              off += w;
            }
          ::close(c);
          --open;
        });
      }
    });
  }
  ~Echo() {
    stop = true;
    thread.join();
    ::close(fd);
    for (auto& t : conns) t.join();
    ::unlink(path.c_str());
  }
};

std::string roundtrip(int fd, const std::string& text) {
  std::string back;
  std::thread writer([&] {
    for (std::size_t off = 0; off < text.size();) {
      const ssize_t w = ::write(fd, text.data() + off, text.size() - off);
      if (w <= 0) return;
      off += static_cast<std::size_t>(w);
    }
  });
  std::vector<char> buf(1 << 20);
  while (back.size() < text.size()) {
    const ssize_t n = ::read(fd, buf.data(), buf.size());
    if (n <= 0) break;
    back.append(buf.data(), static_cast<std::size_t>(n));
  }
  writer.join();
  return back;
}

}  // namespace

TEST_CASE("exec relay: listens once the runtime does, and copies each connection both ways", "[exec-relay]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-relay-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const fs::path inner = dir / "inner.sock", outer = dir / "runtime.sock";
  {
    auto relay = std::make_unique<ExecRelay>(std::vector<std::string>{"env"}, outer, inner.string());
    std::this_thread::sleep_for(300ms);
    CHECK_FALSE(fs::exists(outer));  // the runtime doesn't listen yet: nor does the relay, so a client keeps retrying
    CHECK_FALSE(relay->listening());
    Echo runtime(inner);
    REQUIRE(eventually([&] { return relay->listening() && fs::exists(outer); }));
    CHECK((fs::status(outer).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);

    const int a = connect_to(outer);
    REQUIRE(a >= 0);
    CHECK(roundtrip(a, "hello") == "hello");
    std::string big(50 * 1000 * 1000, 'x');  // a large result, both ways
    big[123] = 'y';
    CHECK(roundtrip(a, big) == big);

    std::vector<int> many;  // several clients at once, each with its own exec
    for (int i = 0; i < 8; ++i) many.push_back(connect_to(outer));
    for (int i = 0; i < 8; ++i) CHECK(roundtrip(many[static_cast<std::size_t>(i)], "c" + std::to_string(i)) == "c" + std::to_string(i));
    CHECK(relay->connections() == 9);
    CHECK(runtime.open == 9);
    for (const int fd : many) ::close(fd);
    // a client that goes: its exec ends, and so does its connection to the runtime
    CHECK(eventually([&] { return relay->connections() == 1 && runtime.open == 1; }));

    // a client that shuts its sending side: the relay passes that on, the runtime ends the connection, the client reads EOF
    const int b = connect_to(outer);
    REQUIRE(eventually([&] { return runtime.open == 2; }));
    ::close(a);
    ::shutdown(b, SHUT_WR);
    char c;
    CHECK(::read(b, &c, 1) == 0);
    ::close(b);
    REQUIRE(eventually([&] { return relay->connections() == 0; }));

    const int last = connect_to(outer);  // one still open as the relay ends: it reads EOF, and nothing is left
    REQUIRE(last >= 0);
    REQUIRE(eventually([&] { return relay->connections() == 1; }));
    std::thread reader([&] { CHECK(::read(last, &c, 1) == 0); });
    relay.reset();
    reader.join();
    ::close(last);
    CHECK_FALSE(fs::exists(outer));
  }
  fs::remove_all(dir);
}

TEST_CASE("exec relay: a runtime that never listens leaves no socket, and the relay ends at once", "[exec-relay]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-relay-none-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const auto t0 = std::chrono::steady_clock::now();
  {
    ExecRelay relay({"env"}, dir / "runtime.sock", (dir / "never.sock").string());
    std::this_thread::sleep_for(200ms);
  }
  CHECK(std::chrono::steady_clock::now() - t0 < 3s);  // the wait in the "container" was stopped
  CHECK_FALSE(fs::exists(dir / "runtime.sock"));
  {
    ExecRelay gone({"false"}, dir / "runtime.sock", (dir / "never.sock").string());  // the container is gone: exec fails
    std::this_thread::sleep_for(300ms);
    CHECK_FALSE(gone.listening());
  }
  CHECK_FALSE(fs::exists(dir / "runtime.sock"));
  fs::remove_all(dir);
}
// paperboatd starts a relay on a thread at every lease, while its other threads make folders and files: the relay must
// not change the process's umask (a folder made meanwhile came out 0600, its owner unable to enter it).
TEST_CASE("exec relay: starting leaves the umask alone, so folders made meanwhile have their usual mode", "[exec-relay]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-relay-umask-" + std::to_string(::getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir / "made");
  Echo runtime(dir / "inner.sock");
  const mode_t mask = ::umask(022);
  ::umask(mask);
  const mode_t usual = 0777 & ~mask;

  std::atomic<bool> stop{false};
  std::atomic<int> made{0}, wrong{0};
  std::thread maker([&] {
    while (!stop) {
      const fs::path f = dir / "made" / std::to_string(made++);
      if (::mkdir(f.c_str(), 0777) != 0) continue;
      struct stat st{};
      if (::stat(f.c_str(), &st) == 0 && (st.st_mode & 07777) != usual) ++wrong;
      ::rmdir(f.c_str());
    }
  });
  for (int i = 0; i < 40; ++i) {
    const fs::path outer = dir / ("runtime-" + std::to_string(i) + ".sock");
    ExecRelay relay({"env"}, outer, runtime.path.string());
    REQUIRE(eventually([&] { return relay.listening(); }));
    CHECK((fs::status(outer).permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
  }
  stop = true;
  maker.join();
  CHECK(made > 0);
  CHECK(wrong == 0);
  fs::remove_all(dir);
}
#endif
