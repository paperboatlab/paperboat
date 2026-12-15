#include "paperboat/exec_relay.hpp"

#include "paperboat/process.hpp"

#ifndef _WIN32
#include "posix.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace paperboat {

namespace {

// Waits until the runtime listens: its socket appears only once it can be connected to (each runtime binds a .tmp and
// renames it). Ends with the container, or when paperboatd stops waiting.
constexpr const char* kWait = "until (-S $ARGV[0]) { select undef, undef, undef, 0.05 }";

// One client's connection: stdin to the runtime's socket and it to stdout, each way through a buffer of its own (up to
// 4 MB), never blocking on one side while the other waits: a client sending a large request as the runtime streams
// its output would otherwise wait for each other for ever. At stdin's end it shuts the socket's sending side once its
// buffer is out, and reads on, so a reply under way still arrives; it ends when the runtime's side has ended and every
// byte of it is out. Core Perl only (IO::Socket::UNIX, Fcntl, Errno: perl-base).
constexpr const char* kRelay =
    "use strict; use IO::Socket::UNIX; use Fcntl; use Errno qw(EAGAIN EINTR);"
    "my $s = IO::Socket::UNIX->new(Peer => $ARGV[0]) or do { print STDERR \"relay: $ARGV[0]: $!\\n\"; exit 2 };"
    "my ($i, $o, $k) = (fileno(STDIN), fileno(STDOUT), fileno($s));"
    "for my $h (\\*STDIN, \\*STDOUT, $s) { binmode $h; fcntl($h, F_SETFL, fcntl($h, F_GETFL, 0) | O_NONBLOCK) }"
    "my ($up, $down, $in, $rt, $max) = ('', '', 1, 1, 1 << 22);"
    "while ($rt || length $down) {"
    " my ($r, $w) = ('', '');"
    " vec($r, $i, 1) = 1 if $in && length($up) < $max; vec($r, $k, 1) = 1 if $rt && length($down) < $max;"
    " vec($w, $k, 1) = 1 if length $up; vec($w, $o, 1) = 1 if length $down;"
    " if (select($r, $w, undef, undef) < 0) { next if $! == EINTR; exit 1 }"
    " if (vec($r, $i, 1)) { my $n = sysread(STDIN, $up, 1 << 20, length $up);"
    "  if (!defined $n ? $! != EAGAIN : !$n) { $in = 0; shutdown($s, 1) unless length $up } }"
    " if (vec($r, $k, 1)) { my $n = sysread($s, $down, 1 << 20, length $down); $rt = 0 if !defined $n ? $! != EAGAIN : !$n }"
    " if (vec($w, $k, 1)) { my $n = syswrite($s, $up);"
    "  if (defined $n) { substr($up, 0, $n) = ''; shutdown($s, 1) if !$in && !length $up } elsif ($! != EAGAIN) { exit 0 } }"
    " if (vec($w, $o, 1)) { my $n = syswrite(STDOUT, $down);"
    "  if (defined $n) { substr($down, 0, $n) = '' } elsif ($! != EAGAIN) { exit 0 } } }";

}  // namespace

const char* ExecRelay::script() { return kRelay; }

#ifdef _WIN32

ExecRelay::ExecRelay(std::vector<std::string>, fs::path, std::string, std::function<void(const std::string&)>) {}
ExecRelay::~ExecRelay() = default;
std::size_t ExecRelay::connections() const { return 0; }
void ExecRelay::run() {}
void ExecRelay::reap(bool) {}

#else

ExecRelay::ExecRelay(std::vector<std::string> exec, fs::path socket, std::string inner, std::function<void(const std::string&)> log)
    : exec_(std::move(exec)), socket_(std::move(socket)), inner_(std::move(inner)), log_(std::move(log)) {
  if (posix::pipe_cloexec(wake_) != 0) throw std::runtime_error(std::string("exec relay: pipe: ") + std::strerror(errno));
  thread_ = std::thread([this] { run(); });
}

ExecRelay::~ExecRelay() {
  stop_.request_stop();
  [[maybe_unused]] const auto n = ::write(wake_[1], "x", 1);
  if (thread_.joinable()) thread_.join();
  ::close(wake_[0]);
  ::close(wake_[1]);
}

std::size_t ExecRelay::connections() const {
  std::lock_guard lock(mutex_);
  return children_.size();
}

void ExecRelay::reap(bool all) {
  std::set<int> children;
  {
    std::lock_guard lock(mutex_);
    children = children_;
  }
  if (all) {  // each exec's end closes its connection: the client reads EOF, the relay in the container its stdin's end
    for (const int pid : children) ::kill(-pid, SIGTERM);
    for (int i = 0; i < 40; ++i) {
      bool any = false;
      for (const int pid : children) any |= ::waitpid(pid, nullptr, WNOHANG) == 0;
      if (!any) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    for (const int pid : children) {
      if (::waitpid(pid, nullptr, WNOHANG) == 0) {
        ::kill(-pid, SIGKILL);
        ::waitpid(pid, nullptr, 0);
      }
    }
    std::lock_guard lock(mutex_);
    children_.clear();
    return;
  }
  for (const int pid : children) {
    if (::waitpid(pid, nullptr, WNOHANG) == 0) continue;
    std::lock_guard lock(mutex_);
    children_.erase(pid);
  }
}

void ExecRelay::run() {
  const auto say = [&](const std::string& line) {
    if (log_) log_(line);
  };
  // 1. the runtime's socket in the container
  std::vector<std::string> wait = exec_;
  wait.insert(wait.end(), {"perl", "-e", kWait, inner_});
  std::string err;
  const int waited = ProcessRunner::run_stream(wait, {}, {}, [&](std::string_view stream, std::string_view line) {
    if (stream == "stderr") err.assign(line); }, stop_.get_token());
  if (stop_.stop_requested()) return;
  if (waited != 0) {
    say("exec relay: the runtime never listened on " + inner_ + (err.empty() ? "" : ": " + err));
    return;
  }

  // 2. listen in its place, as the runtime does: a .tmp renamed, so the socket appears only once it can be connected to
  const int listen_fd = posix::unix_socket();
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  const std::string tmp = socket_.string() + ".tmp";
  if (listen_fd < 0 || tmp.size() >= sizeof sa.sun_path) {
    if (listen_fd >= 0) ::close(listen_fd);
    say("exec relay: can't listen on " + socket_.string());
    return;
  }
  std::memcpy(sa.sun_path, tmp.c_str(), tmp.size() + 1);
  ::unlink(tmp.c_str());
  // The user's alone, as every socket of paperboatd's: chmod before the rename, never the umask, which is the process's
  // and would change the mode of what paperboatd's other threads make meanwhile.
  const bool bound = ::bind(listen_fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0 &&
                     ::chmod(tmp.c_str(), 0600) == 0 && ::listen(listen_fd, 64) == 0;
  std::error_code ec;
  if (bound) fs::rename(tmp, socket_, ec);
  if (!bound || ec) {
    ::close(listen_fd);
    ::unlink(tmp.c_str());
    say("exec relay: can't listen on " + socket_.string() + ": " + (ec ? ec.message() : std::strerror(errno)));
    return;
  }
  listening_ = true;

  // 3. one exec per connection
  std::vector<std::string> relay = exec_;
  relay.insert(relay.end(), {"perl", "-e", kRelay, inner_});
  while (!stop_.stop_requested()) {
    pollfd fds[2] = {{listen_fd, POLLIN, 0}, {wake_[0], POLLIN, 0}};
    const int n = ::poll(fds, 2, 500);
    reap(false);
    if (n <= 0 || stop_.stop_requested()) continue;
    if (!(fds[0].revents & POLLIN)) continue;
    const int fd = posix::accept_cloexec(listen_fd);
    if (fd < 0) continue;
    const int size = kBuffer;
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof size);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
    const int pid = ProcessRunner::spawn_on(relay, fd);
    ::close(fd);  // the exec holds it: its end is the connection's
    if (pid < 0) {
      say(std::string("exec relay: can't start ") + exec_.front() + ": " + std::strerror(errno));
      continue;
    }
    std::lock_guard lock(mutex_);
    children_.insert(pid);
  }
  listening_ = false;
  ::close(listen_fd);
  ::unlink(socket_.c_str());
  reap(true);
}

#endif

}  // namespace paperboat
