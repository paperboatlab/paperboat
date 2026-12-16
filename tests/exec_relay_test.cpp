// The exec transport's relay (paperboat#1) with no engine: its "exec" is `env`, so `perl -e <relay> <socket>` runs here,
// against a stand-in runtime of this test's own (an echo server on a socket of its own). What a container adds (podman
// exec, the VM) is in runtime_test.cpp ("[runtime]", PAPERBOAT_RUNTIME_TRANSPORT=exec).

#include "paperboat/exec_relay.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <mutex>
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

// What the last connect_to that failed said, for a failure to tell.
std::string connect_error;

int connect_to(const fs::path& p) {
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  const auto sa = address(p);
  if (::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof sa) != 0) {
    connect_error = "connect to " + p.string() + ": " + std::strerror(errno);
    ::close(fd);
    return -1;
  }
  return fd;
}

// The client connections a test holds: those still open when it ends, as when a failed REQUIRE leaves it, are closed, or the
// stand-in runtime would wait for them for ever.
struct Held {
  std::vector<int> fds;
  int connect(const fs::path& p) {
    const int fd = connect_to(p);
    if (fd >= 0) fds.push_back(fd);
    return fd;
  }
  void close(int fd) {
    ::close(fd);
    fds.erase(std::remove(fds.begin(), fds.end(), fd), fds.end());
  }
  ~Held() {
    for (const int fd : fds) ::close(fd);
  }
};

// What the relay said (its log lines), kept for a failure to show.
struct Said {
  std::mutex mutex;
  std::string text;
  void add(const std::string& line) {
    std::lock_guard lock(mutex);
    text += line + "\n";
  }
  std::string get() {
    std::lock_guard lock(mutex);
    return text.empty() ? "nothing" : text;
  }
};

// What a read of the connection gave within the limit, in words: "end of stream" is the one an end should give.
std::string read_one(int fd, std::chrono::milliseconds limit = 10s) {
  pollfd p{fd, POLLIN, 0};
  const int ready = ::poll(&p, 1, static_cast<int>(limit.count()));
  if (ready == 0) return "nothing for " + std::to_string(limit.count()) + " ms";
  if (ready < 0) return std::string("poll: ") + std::strerror(errno);
  char c;
  const ssize_t n = ::read(fd, &c, 1);
  if (n == 0) return "end of stream";
  if (n < 0) return std::string("read: ") + std::strerror(errno);
  return std::string("the byte '") + c + "'";
}

// "" when the bytes that came back are those sent, else where they were not, without printing 50 MB.
std::string mismatch(const std::string& back, const std::string& sent) {
  if (back == sent) return "";
  std::size_t i = 0;
  while (i < back.size() && i < sent.size() && back[i] == sent[i]) ++i;
  return "sent " + std::to_string(sent.size()) + " bytes, " + std::to_string(back.size()) + " came back, the first difference at " + std::to_string(i);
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
        pollfd ready{fd, POLLIN, 0};
        if (::poll(&ready, 1, 100) <= 0) continue;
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

// Waits for the execs the relay runs and the connections the runtime holds to be these, and says what each had when they
// weren't. The relay counts an exec once it has spawned it, so right after a reply that is not yet certain.
void settles(ExecRelay& relay, const Echo& runtime, std::size_t execs, int open, Said& said) {
  const bool reached = eventually([&] { return relay.connections() == execs && runtime.open == open; });
  INFO("wanted " << execs << " execs in the relay and " << open << " connections at the runtime; it had " << relay.connections() << " and "
                 << runtime.open << "; the relay said: " << said.get());
  REQUIRE(reached);
}

}  // namespace

TEST_CASE("exec relay: listens once the runtime does, and copies each connection both ways", "[exec-relay]") {
  const fs::path dir = fs::temp_directory_path() / ("pb-relay-" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const fs::path inner = dir / "inner.sock", outer = dir / "runtime.sock";
  {
    Said said;
    auto relay = std::make_unique<ExecRelay>(std::vector<std::string>{"env"}, outer, inner.string(), [&](const std::string& line) { said.add(line); });
    std::this_thread::sleep_for(300ms);  // a chance to listen too early: nothing to wait for, it must not
    CHECK_FALSE(fs::exists(outer));  // the runtime doesn't listen yet: nor does the relay, so a client keeps retrying
    CHECK_FALSE(relay->listening());
    Echo runtime(inner);
    Held held;  // after the runtime: closed before it, which waits for its connections to end
    {
      const bool up = eventually([&] { return relay->listening() && fs::exists(outer); });
      INFO("the relay listens: " << relay->listening() << ", its socket is there: " << fs::exists(outer) << "; it said: " << said.get());
      REQUIRE(up);
    }
    CHECK((fs::status(outer).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);

    const int a = held.connect(outer);
    INFO(connect_error << "; the relay said: " << said.get());
    REQUIRE(a >= 0);
    CHECK(mismatch(roundtrip(a, "hello"), "hello") == "");
    std::string big(50 * 1000 * 1000, 'x');  // a large result, both ways
    big[123] = 'y';
    CHECK(mismatch(roundtrip(a, big), big) == "");

    std::vector<int> many;  // several clients at once, each with its own exec
    for (int i = 0; i < 8; ++i) {
      many.push_back(held.connect(outer));
      INFO(connect_error << "; the relay said: " << said.get());
      REQUIRE(many.back() >= 0);
    }
    for (int i = 0; i < 8; ++i) {
      const std::string text = "c" + std::to_string(i);
      CHECK(mismatch(roundtrip(many[static_cast<std::size_t>(i)], text), text) == "");
    }
    settles(*relay, runtime, 9, 9, said);
    for (const int fd : many) held.close(fd);
    // a client that goes: its exec ends, and so does its connection to the runtime
    settles(*relay, runtime, 1, 1, said);

    // a client that shuts its sending side: the relay passes that on, the runtime ends the connection, the client reads EOF
    const int b = held.connect(outer);
    INFO(connect_error << "; the relay said: " << said.get());
    REQUIRE(b >= 0);
    CHECK(mismatch(roundtrip(b, "b"), "b") == "");  // its exec is running, not only counted
    settles(*relay, runtime, 2, 2, said);
    held.close(a);
    ::shutdown(b, SHUT_WR);
    CHECK(read_one(b) == "end of stream");
    held.close(b);
    settles(*relay, runtime, 0, 0, said);

    const int last = held.connect(outer);  // one still open as the relay ends: it reads EOF, and nothing is left
    INFO(connect_error << "; the relay said: " << said.get());
    REQUIRE(last >= 0);
    CHECK(mismatch(roundtrip(last, "last"), "last") == "");  // its exec is running: the relay ends it with a signal, not before it began
    std::string ended;
    std::thread reader([&] { ended = read_one(last); });
    relay.reset();
    reader.join();
    CHECK(ended == "end of stream");
    held.close(last);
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
