#include "paperboat/process.hpp"
#include "posix.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <optional>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>
#ifdef __APPLE__
#include <libproc.h>     // proc_listallpids
#include <sys/proc.h>    // SZOMB
#include <sys/sysctl.h>  // KERN_PROCARGS2
#endif
#ifdef __linux__
#include <sys/syscall.h>  // pidfd_open, pidfd_send_signal
#endif

extern char** environ;

namespace paperboat {
namespace {

namespace fs = std::filesystem;

static std::atomic<pid_t> g_active_child_pgid{0};
static std::atomic<int> g_signal{0};  // the last one that came while a SignalsTo lived

void signal_handler(int sig) {
  g_signal.store(sig);
  pid_t pgid = g_active_child_pgid.load();
  if (pgid > 1) {
    kill(-pgid, sig);
  }
}

// The handlers are the process's: taken by the first SignalsTo that lives, put back by the last.
std::mutex g_forwarding;
int g_forwarders = 0;
struct sigaction g_was_int{}, g_was_term{};

// This process's SIGINT and SIGTERM passed to a child's group while this lives; the handlers it found are put back.
// Several may live at once (several children run beside each other): each call that waits ends its own child.
class SignalsTo {
 public:
  explicit SignalsTo(pid_t pgid = 0) {
    const std::lock_guard lock(g_forwarding);
    if (g_forwarders++ == 0) {
      g_signal.store(0);
      struct sigaction forward{};
      forward.sa_handler = signal_handler;
      sigemptyset(&forward.sa_mask);
      sigaction(SIGINT, &forward, &g_was_int);
      sigaction(SIGTERM, &forward, &g_was_term);
    }
    to(pgid);
  }
  ~SignalsTo() {
    const std::lock_guard lock(g_forwarding);
    g_active_child_pgid.store(0);
    if (--g_forwarders == 0) {
      sigaction(SIGINT, &g_was_int, nullptr);
      sigaction(SIGTERM, &g_was_term, nullptr);
    }
  }
  // the child, once it is started: a signal that came before is in got()
  void to(pid_t pgid) { g_active_child_pgid.store(pgid); }
  int got() const { return g_signal.load(); }
  SignalsTo(const SignalsTo&) = delete;
  SignalsTo& operator=(const SignalsTo&) = delete;
};

using Env = std::vector<std::pair<std::string, std::string>>;

// Build environment vector for execvpe / execve: `custom_env` first, then every inherited
// variable it doesn't override.
std::vector<std::string> prepare_env(const Env& custom_env) {
  std::vector<std::string> env_strings;
  std::vector<std::string> overridden;
  for (const auto& [k, v] : custom_env) {
    overridden.push_back(k);
    env_strings.push_back(k + "=" + v);
  }

  if (environ) {
    for (char** env = environ; *env != nullptr; ++env) {
      std::string entry = *env;
      auto eq = entry.find('=');
      if (eq != std::string::npos && std::ranges::find(overridden, entry.substr(0, eq)) == overridden.end()) {
        env_strings.push_back(entry);
      }
    }
  }
  return env_strings;
}

std::string trim_trailing_newlines(std::string_view s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
    s.remove_suffix(1);
  }
  return std::string(s);
}

void process_buffer_lines(std::string& buffer, std::string_view stream_name, const ProcessOutputCallback& cb) {
  std::size_t pos = 0;
  while ((pos = buffer.find('\n')) != std::string::npos) {
    std::string line = buffer.substr(0, pos);
    while (!line.empty() && line.back() == '\r') line.pop_back();
    if (cb) cb(stream_name, line);
    buffer.erase(0, pos + 1);
  }
}

// A command line and its environment, made before fork: the forked child of a threaded process (paperboatd) may
// only call async-signal-safe functions, so it allocates nothing.
struct Exec {
  std::vector<std::string> args, env_strings;
  std::vector<char*> argv, envp;
  Exec(const std::vector<std::string>& a, const Env& env) : args(a), env_strings(prepare_env(env)) {
    for (auto& x : args) argv.push_back(x.data());
    argv.push_back(nullptr);
    for (auto& x : env_strings) envp.push_back(x.data());
    envp.push_back(nullptr);
  }
};

// In a forked child: move to `cwd`, then replace the process with `e`. Never returns.
[[noreturn]] void exec_child(const Exec& e, const fs::path& cwd) {
  // A signal mask and ignored signals survive exec: a parent that blocks SIGINT for a signal thread,
  // or ignores SIGPIPE, would hand both to every child (a runtime that can never be interrupted).
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, nullptr);
  for (int s : {SIGINT, SIGTERM, SIGHUP, SIGPIPE, SIGQUIT}) signal(s, SIG_DFL);
  if (!cwd.empty() && chdir(cwd.c_str()) != 0) {
  }  // as before: a folder that isn't there leaves the working directory as it was
#ifdef __APPLE__
  // macOS has no execvpe: we are the forked child, so swap in the new environment and let
  // execvp search PATH
  environ = const_cast<char**>(e.envp.data());
  execvp(e.argv[0], e.argv.data());
#else
  execvpe(e.argv[0], e.argv.data(), e.envp.data());
#endif
  _exit(127);
}

// The code a waitpid status reports: the exit status, or 128 + the signal; else `fallback`.
int exit_code_of(int status, int fallback) {
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
  return fallback;
}

struct Pipes {
  int out = -1;
  int err = -1;
};

// The read end of a pipe that holds all of `text` and then ends, or -1. Written while nobody reads yet, so text that
// does not fit fails here instead of waiting.
int filled_pipe(const std::string& text) {
  int fds[2];
  if (posix::pipe_cloexec(fds) != 0) return -1;
  fcntl(fds[1], F_SETFL, O_NONBLOCK);
  const bool whole = write(fds[1], text.data(), text.size()) == static_cast<ssize_t>(text.size());
  close(fds[1]);
  if (whole) return fds[0];
  close(fds[0]);
  return -1;
}

// Fork `args` in its own process group with stdout and stderr on pipes, and `input`, if any, on stdin. Returns the child
// pid and the read ends (non-blocking), or -1.
pid_t spawn_piped(const std::vector<std::string>& args, const fs::path& cwd, const Env& env, const std::string& input,
                  Pipes& pipes) {
  const Exec e(args, env);
  // close-on-exec: a child another thread forks meanwhile must not keep our write ends (we would wait for its end)
  int pipe_out[2];
  int pipe_err[2];
  if (posix::pipe_cloexec(pipe_out) != 0) return -1;
  if (posix::pipe_cloexec(pipe_err) != 0) {
    close(pipe_out[0]);
    close(pipe_out[1]);
    return -1;
  }
  const int in = input.empty() ? -1 : filled_pipe(input);

  pid_t pid = !input.empty() && in < 0 ? -1 : posix::fork_in_turn();
  if (pid < 0) {
    if (in >= 0) close(in);
    close(pipe_out[0]);
    close(pipe_out[1]);
    close(pipe_err[0]);
    close(pipe_err[1]);
    return -1;
  }

  if (pid == 0) {
    // Put child and all descendants into a new process group
    setpgid(0, 0);
    close(pipe_out[0]);
    close(pipe_err[0]);
    if (in >= 0) dup2(in, STDIN_FILENO);  // `in` is never 0 itself: a free 0 went to the pipes above
    dup2(pipe_out[1], STDOUT_FILENO);
    dup2(pipe_err[1], STDERR_FILENO);
    close(pipe_out[1]);
    close(pipe_err[1]);
    exec_child(e, cwd);
  }

  if (in >= 0) close(in);
  close(pipe_out[1]);
  close(pipe_err[1]);
  fcntl(pipe_out[0], F_SETFL, O_NONBLOCK);
  fcntl(pipe_err[0], F_SETFL, O_NONBLOCK);
  pipes = {.out = pipe_out[0], .err = pipe_err[0]};
  return pid;
}

// Read both pipes until both close. Each round: `before()` (false stops), a poll of up to
// 100 ms, each chunk read to `on_data` (stream 0 stdout, 1 stderr), then `after()` (false
// stops, once what the pipes hold by then is read). Closes the pipes.
void pump(Pipes pipes,
          const std::function<bool()>& before,
          const std::function<void(int, std::string_view)>& on_data,
          const std::function<bool()>& after) {
  std::array<pollfd, 2> fds{};
  fds[0].fd = pipes.out;
  fds[0].events = POLLIN;
  fds[1].fd = pipes.err;
  fds[1].events = POLLIN;
  const std::array<int, 2> owned{pipes.out, pipes.err};
  std::array<bool, 2> closed{false, false};

  std::array<char, 4096> buf{};
  while (!closed[0] || !closed[1]) {
    if (!before()) break;

    int ret = poll(fds.data(), 2, 100);
    if (ret < 0 && errno == EINTR) continue;

    if (ret > 0) {
      for (int i = 0; i < 2; ++i) {
        const auto at = static_cast<std::size_t>(i);
        if (!closed[at] && (fds[at].revents & POLLIN)) {
          ssize_t n = read(owned[at], buf.data(), buf.size());
          if (n > 0) on_data(i, {buf.data(), static_cast<std::size_t>(n)});
        }
        if (!closed[at] && (fds[at].revents & (POLLHUP | POLLERR))) {
          ssize_t n = 0;
          while ((n = read(owned[at], buf.data(), buf.size())) > 0) {
            on_data(i, {buf.data(), static_cast<std::size_t>(n)});
          }
          close(owned[at]);
          closed[at] = true;
          fds[at].fd = -1;
        }
      }
    }

    if (!after()) {
      // What the pipes hold by now was written before the child ended: read that, and no more, as a process it left
      // behind may go on writing.
      for (std::size_t i = 0; i < 2; ++i) {
        int left = 0;
        if (closed[i] || ioctl(owned[i], FIONREAD, &left) != 0) continue;
        while (left > 0) {
          const ssize_t n = read(owned[i], buf.data(), std::min(buf.size(), static_cast<std::size_t>(left)));
          if (n <= 0) break;
          on_data(static_cast<int>(i), {buf.data(), static_cast<std::size_t>(n)});
          left -= static_cast<int>(n);
        }
      }
      break;
    }
  }

  for (std::size_t i = 0; i < 2; ++i) {
    if (!closed[i]) close(owned[i]);
  }
}

// Wait up to `timeout_ms` for `alive()` to turn false; past it, `signal(SIGKILL)`.
bool wait_or_kill(const std::function<bool()>& alive, const std::function<void(int)>& signal, int timeout_ms) {
  auto start = std::chrono::steady_clock::now();
  while (alive()) {
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    if (elapsed.count() >= timeout_ms) {
      signal(SIGKILL);
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      return !alive();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return true;
}

}  // namespace

ProcessResult ProcessRunner::run_sync(
    const std::vector<std::string>& args,
    const fs::path& cwd,
    const Env& env,
    std::chrono::milliseconds timeout,
    int timeout_signal,
    const std::string& input,
    bool forward_signals) {
  ProcessResult result;
  if (args.empty()) return result;

  std::optional<SignalsTo> signals;  // before the child: one that comes while it starts is not this process's end, with the child left
  if (forward_signals) signals.emplace();
  Pipes pipes;
  pid_t pid = spawn_piped(args, cwd, env, input, pipes);
  if (pid < 0) {
    result.exit_code = -1;
    return result;
  }

  if (signals) signals->to(pid);
  std::optional<std::chrono::steady_clock::time_point> signalled;

  auto start_time = std::chrono::steady_clock::now();
  pump(
      pipes,
      [&] {
        if (signals && signals->got() != 0) {
          const auto now = std::chrono::steady_clock::now();
          if (!signalled) signalled = now, kill(-pid, signals->got());  // again: one that came before to() reached nobody
          if (now - *signalled >= std::chrono::seconds(1)) {
            kill_pgid(pid, SIGKILL, 500);
            return false;
          }
        }
        if (timeout.count() > 0) {
          auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now() - start_time);
          if (elapsed >= timeout) {
            result.timed_out = true;
            kill_pgid(pid, timeout_signal, timeout_signal == SIGKILL ? 500 : 10000);
            return false;
          }
        }
        return true;
      },
      [&](int stream, std::string_view chunk) { (stream == 0 ? result.stdout_text : result.stderr_text).append(chunk); },
      [&] {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) result.exit_code = exit_code_of(status, result.exit_code);
        return true;
      });

  int status = 0;
  if (waitpid(pid, &status, 0) == pid) result.exit_code = exit_code_of(status, result.exit_code);
  if (signals) result.signal = signals->got();
  return result;
}

int ProcessRunner::run_stream(
    const std::vector<std::string>& args,
    const fs::path& cwd,
    const Env& env,
    ProcessOutputCallback on_output,
    std::stop_token stop,
    bool forward_signals) {
  if (args.empty()) return -1;

  Pipes pipes;
  pid_t pid = spawn_piped(args, cwd, env, {}, pipes);
  if (pid < 0) return -1;

  std::optional<SignalsTo> signals;
  if (forward_signals) signals.emplace(pid);

  int status = 0;
  bool reaped = false;
  std::array<std::string, 2> line_bufs;  // stdout, stderr: the part after the last newline
  constexpr std::array<std::string_view, 2> names{"stdout", "stderr"};
  pump(
      pipes,
      [&] {
        if (stop.stop_requested()) {
          kill_pgid(pid, SIGTERM, 1000);
          return false;
        }
        return true;
      },
      [&](int stream, std::string_view chunk) {
        const auto at = static_cast<std::size_t>(stream);
        line_bufs[at].append(chunk);
        process_buffer_lines(line_bufs[at], names[at], on_output);
      },
      [&] {
        if (waitpid(pid, &status, WNOHANG) != pid) return true;
        reaped = true;  // keep its status: a second waitpid would find no child
        return false;
      });

  // Drain remaining buffers
  for (std::size_t i = 0; i < 2; ++i) {
    if (!line_bufs[i].empty() && on_output) on_output(names[i], trim_trailing_newlines(line_bufs[i]));
  }

  // Clean termination of process group
  kill_pgid(pid, SIGTERM, 1000);

  if (!reaped) reaped = waitpid(pid, &status, 0) == pid;
  return reaped ? exit_code_of(status, -1) : -1;
}

int ProcessRunner::spawn_on(const std::vector<std::string>& args, int fd) {
  if (args.empty() || fd < 0) return -1;
  const Exec e(args, {});
  const pid_t pid = posix::fork_in_turn();
  if (pid != 0) return pid;  // the parent: its pid, or -1
  setpgid(0, 0);
  dup2(fd, STDIN_FILENO);
  dup2(fd, STDOUT_FILENO);
  // no other descriptor, close-on-exec or not: an exec that kept another client's connection open would keep that
  // client from ever reading its end
#if defined(__linux__) && defined(SYS_close_range)
  if (syscall(SYS_close_range, 3u, ~0u, 0u) != 0)
#endif
    for (int i = 3, n = getdtablesize(); i < n; ++i) close(i);
  exec_child(e, {});
}

int ProcessRunner::run_detached(
    const std::vector<std::string>& args,
    const fs::path& cwd,
    const Env& env,
    const fs::path& log_file,
    const std::function<void()>& in_child) {
  if (args.empty()) return -1;
  const Exec e(args, env);
  if (!log_file.empty()) {
    std::error_code ec;
    fs::create_directories(log_file.parent_path(), ec);
  }

  pid_t pid = posix::fork_in_turn();
  if (pid < 0) return -1;
  if (pid > 0) {
    // Parent returns child pid
    return pid;
  }

  // Child: a session of its own, detached from the terminal
  setsid();

  int devnull = open("/dev/null", O_RDONLY);
  if (devnull >= 0) {
    dup2(devnull, STDIN_FILENO);
    close(devnull);
  }

  int out_fd = -1;
  if (!log_file.empty()) out_fd = open(log_file.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (out_fd < 0) {
    out_fd = open("/dev/null", O_WRONLY);
  }

  if (out_fd >= 0) {
    dup2(out_fd, STDOUT_FILENO);
    dup2(out_fd, STDERR_FILENO);
    close(out_fd);
  }

  if (in_child) in_child();
  // nothing else of its starter's: a daemon the Launcher's CLI started kept the Launcher's descriptors, among them
  // Playwright's pipes to Electron, so the e2e's close (and its worker) waited on paperboatd (pb#289)
#ifdef __linux__
  if (close_range(3, ~0U, 0) != 0)
#endif
    for (int fd = 3, n = static_cast<int>(sysconf(_SC_OPEN_MAX)); fd < n; ++fd) close(fd);
  exec_child(e, cwd);
}

bool ProcessRunner::is_alive(int pid) {
  if (pid <= 0) return false;
  return kill(pid, 0) == 0;
}

bool ProcessRunner::kill_pid(int pid, int sig, int timeout_ms) {
  if (!is_alive(pid)) return true;
  kill(pid, sig);
  return wait_or_kill([pid] { return is_alive(pid); }, [pid](int s) { kill(pid, s); }, timeout_ms);
}

bool ProcessRunner::kill_pgid(int pgid, int sig, int timeout_ms) {
  if (pgid <= 1) return true;
  kill(-pgid, sig);
  // and its leader: macOS stops counting a zombie in its group, but the zombie still answers kill() until reaped
  // (pb#131). Our own child that ended is gone: its zombie stays for us to reap, with its status (run_stream)
  auto alive = [pgid] {
    if (kill(-pgid, 0) == 0) return true;
    siginfo_t ended{};
    if (waitid(P_PID, static_cast<id_t>(pgid), &ended, WEXITED | WNOHANG | WNOWAIT) == 0 && ended.si_pid == pgid) return false;
    return kill(pgid, 0) == 0;
  };
  return wait_or_kill(alive, [pgid](int s) { kill(-pgid, s); }, timeout_ms);
}

namespace {

#ifdef __APPLE__
// KERN_PROCARGS2 of `pid`: argc, the exec path, padding NULs, argv, then the environment it was started with; empty
// when it isn't ours to read (another user's, or gone).
std::string procargs(int pid) {
  int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid};
  int argmax_mib[2] = {CTL_KERN, KERN_ARGMAX};
  int argmax = 0;
  std::size_t len = sizeof(argmax);
  if (sysctl(argmax_mib, 2, &argmax, &len, nullptr, 0) != 0 || argmax <= 0) return {};
  std::string buf(static_cast<std::size_t>(argmax), '\0');
  len = buf.size();
  if (sysctl(mib, 3, buf.data(), &len, nullptr, 0) != 0 || len < sizeof(int)) return {};
  buf.resize(len);
  return buf;
}
#endif

// Every process's pid.
std::vector<int> all_pids() {
  std::vector<int> out;
#ifdef __APPLE__
  const int n = proc_listallpids(nullptr, 0);
  if (n <= 0) return out;
  out.resize(static_cast<std::size_t>(n) + 64);  // room for those started meanwhile
  const int got = proc_listallpids(out.data(), static_cast<int>(out.size() * sizeof(int)));
  out.resize(got > 0 ? static_cast<std::size_t>(got) : 0);
#else
  std::error_code ec;
  for (const auto& e : fs::directory_iterator("/proc", ec)) {
    const std::string name = e.path().filename().string();
    if (!name.empty() && std::ranges::all_of(name, [](char c) { return c >= '0' && c <= '9'; })) out.push_back(std::stoi(name));
  }
#endif
  return out;
}

// Whether `entry` is one of the variables `pid` was started with.
// macOS (27 and later): for Apple's own binaries (/bin/sh, /usr/bin/python3, /bin/sleep) KERN_PROCARGS2 gives the exec
// path and argv only, no environment, so such a process is never found by its tag. A session's platform binary in a
// process group of its own (setsid) is then not ended by session stop; one in the server's group still ends with the
// group (docs/develop/architecture.md, paperboat#541).
// Each variable `pid` was started with, until `seen` says it has what it looked for; whether it did.
bool each_variable(int pid, const std::function<bool(std::string_view)>& seen) {
#ifdef __APPLE__
  const std::string buf = procargs(pid);
  if (buf.size() < sizeof(int)) return false;
  int argc = 0;
  std::memcpy(&argc, buf.data(), sizeof(argc));
  std::size_t i = sizeof(argc);
  while (i < buf.size() && buf[i] != '\0') ++i;  // the exec path
  while (i < buf.size() && buf[i] == '\0') ++i;  // its padding
  for (int n = 0; n < argc && i < buf.size(); ++n) {  // argv
    const std::size_t end = buf.find('\0', i);
    if (end == std::string::npos) return false;
    i = end + 1;
  }
  while (i < buf.size()) {  // the environment, to its first empty string
    const std::size_t end = std::min(buf.find('\0', i), buf.size());
    if (end == i) return false;
    if (seen(std::string_view(buf).substr(i, end - i))) return true;
    i = end + 1;
  }
  return false;
#else
  std::ifstream f("/proc/" + std::to_string(pid) + "/environ", std::ios::binary);
  for (std::string var; std::getline(f, var, '\0');)
    if (seen(var)) return true;
  return false;
#endif
}

bool started_with_entry(int pid, std::string_view entry) {
  return each_variable(pid, [entry](std::string_view var) { return var == entry; });
}

// Alive and not a zombie: a process that ended stays one until its parent reaps it, and answers kill(pid, 0) until then.
bool running(int pid) {
  if (pid <= 0 || ::kill(pid, 0) != 0) return false;
#ifdef __APPLE__
  proc_bsdinfo info{};
  if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == static_cast<int>(sizeof(info))) return info.pbi_status != SZOMB;
#else
  std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
  std::string line;
  if (std::getline(stat, line))
    if (const auto close = line.rfind(')'); close != std::string::npos && close + 2 < line.size()) return line[close + 2] != 'Z';
#endif
  return true;
}

// This user's: another user's process is never one of a session's, even for a root CLI that could read its environment.
bool ours(int pid) {
#ifdef __APPLE__
  proc_bsdinfo info{};
  return proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == static_cast<int>(sizeof(info)) && info.pbi_uid == geteuid();
#else
  struct stat st{};
  return ::stat(("/proc/" + std::to_string(pid)).c_str(), &st) == 0 && st.st_uid == geteuid();
#endif
}

// The program's name, as ps has it.
std::string name_of(int pid) {
#ifdef __APPLE__
  char buf[2 * MAXCOMLEN + 1] = {};
  proc_name(pid, buf, sizeof buf);
  return buf;
#else
  std::ifstream comm("/proc/" + std::to_string(pid) + "/comm");
  std::string name;
  std::getline(comm, name);
  return name;
#endif
}

// Whether `pid` has this very file open, whatever its path is by now.
bool has_open(int pid, const struct stat& file) {
#ifdef __APPLE__
  const int size = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, nullptr, 0);
  if (size <= 0) return false;
  std::vector<proc_fdinfo> fds(static_cast<std::size_t>(size) / sizeof(proc_fdinfo) + 16);  // room for those opened meanwhile
  const int got = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, fds.data(), static_cast<int>(fds.size() * sizeof(proc_fdinfo)));
  fds.resize(got > 0 ? static_cast<std::size_t>(got) / sizeof(proc_fdinfo) : 0);
  return std::ranges::any_of(fds, [&](const proc_fdinfo& fd) {
    vnode_fdinfo info{};
    return fd.proc_fdtype == PROX_FDTYPE_VNODE &&
           proc_pidfdinfo(pid, fd.proc_fd, PROC_PIDFDVNODEINFO, &info, sizeof info) == static_cast<int>(sizeof info) &&
           info.pvi.vi_stat.vst_dev == static_cast<std::uint32_t>(file.st_dev) && info.pvi.vi_stat.vst_ino == file.st_ino;
  });
#else
  std::error_code ec;
  for (const auto& e : fs::directory_iterator("/proc/" + std::to_string(pid) + "/fd", ec)) {
    struct stat st{};
    if (::stat(e.path().c_str(), &st) == 0 && st.st_dev == file.st_dev && st.st_ino == file.st_ino) return true;
  }
  return false;
#endif
}

// A process found with a session's tag. On Linux it is held by a pidfd, so a signal never reaches another process that
// took its pid once it ended; elsewhere (macOS, a kernel before 5.3) its pid is looked at again before each signal.
class Tagged {
 public:
  Tagged(int pid, std::string_view entry) : pid_(pid), entry_(entry) {
#if defined(__linux__) && defined(SYS_pidfd_open)
    fd_ = static_cast<int>(::syscall(SYS_pidfd_open, pid, 0));
#endif
  }
  Tagged(Tagged&& o) noexcept : pid_(o.pid_), fd_(std::exchange(o.fd_, -1)), entry_(o.entry_) {}
  Tagged(const Tagged&) = delete;
  Tagged& operator=(const Tagged&) = delete;
  Tagged& operator=(Tagged&&) = delete;
  ~Tagged() {
    if (fd_ >= 0) ::close(fd_);
  }

  int pid() const { return pid_; }
  // Still running, and still that process: with a pidfd, whatever then took its pid doesn't count.
  bool alive() const {
    if (fd_ >= 0) {
      pollfd p{fd_, POLLIN, 0};
      return ::poll(&p, 1, 0) == 0;  // readable once it has ended (a zombie too)
    }
    return running(pid_) && ours(pid_) && started_with_entry(pid_, entry_);
  }
  // The pid's process is one with the tag: read after the pidfd was opened, and true only if the pidfd's process still
  // runs after, so what was read was its own.
  bool tagged() const { return ours(pid_) && started_with_entry(pid_, entry_) && alive(); }
  void signal(int sig) const {
#if defined(__linux__) && defined(SYS_pidfd_send_signal)
    if (fd_ >= 0) {
      ::syscall(SYS_pidfd_send_signal, fd_, sig, nullptr, 0);
      return;
    }
#endif
    if (alive()) ::kill(pid_, sig);
  }

 private:
  int pid_;
  int fd_ = -1;
  std::string_view entry_;
};

// This user's processes but this one and init, started with `entry`.
std::vector<Tagged> find_tagged(std::string_view entry) {
  std::vector<Tagged> out;
  const int self = static_cast<int>(getpid());
  for (const int pid : all_pids())
    if (pid > 1 && pid != self && ours(pid))
      if (Tagged t(pid, entry); t.tagged()) out.push_back(std::move(t));
  return out;
}

}  // namespace

bool ProcessRunner::runs(int pid) { return running(pid); }

std::vector<std::pair<int, std::string>> ProcessRunner::started_with(std::string_view entry, std::string_view name) {
  std::vector<std::pair<int, std::string>> out;
  const std::string prefix = std::string(name) + "=";
  for (const Tagged& t : find_tagged(entry))
    each_variable(t.pid(), [&](std::string_view var) {
      if (!var.starts_with(prefix)) return false;
      out.emplace_back(t.pid(), std::string(var.substr(prefix.size())));
      return true;
    });
  return out;
}

std::vector<int> ProcessRunner::started_with(std::string_view entry) {
  std::vector<int> out;
  for (const Tagged& t : find_tagged(entry)) out.push_back(t.pid());
  return out;
}

bool ProcessRunner::kill_started_with(std::string_view entry, int sig, int timeout_ms) {
  const std::vector<Tagged> found = find_tagged(entry);
  for (const Tagged& t : found) t.signal(sig);
  return wait_or_kill([&found] { return std::ranges::any_of(found, [](const Tagged& t) { return t.alive(); }); },
                      [&found](int s) { for (const Tagged& t : found) t.signal(s); }, timeout_ms);
}

std::string ProcessRunner::read_cmdline(int pid) {
  if (pid <= 0) return {};
#ifdef __APPLE__
  // no /proc on macOS: KERN_PROCARGS2 gives argc, the exec path, padding NULs, then argv
  const std::string buf = procargs(pid);
  const std::size_t len = buf.size();
  if (len < sizeof(int)) return {};
  int argc = 0;
  std::memcpy(&argc, buf.data(), sizeof(argc));
  std::size_t i = sizeof(argc);
  while (i < len && buf[i] != '\0') ++i;  // the exec path
  while (i < len && buf[i] == '\0') ++i;  // its padding
  std::string cmd;
  for (int n = 0; n < argc && i < len; ++n) {
    const std::size_t end = buf.find('\0', i);
    if (!cmd.empty()) cmd += ' ';
    cmd.append(buf, i, (end == std::string::npos ? len : end) - i);
    if (end == std::string::npos) break;
    i = end + 1;
  }
  return cmd;
#else
  std::ifstream f("/proc/" + std::to_string(pid) + "/cmdline");
  if (!f) return {};
  std::string cmd;
  char c;
  while (f.get(c)) {
    if (c == '\0') cmd += ' ';
    else cmd += c;
  }
  while (!cmd.empty() && cmd.back() == ' ') cmd.pop_back();
  return cmd;
#endif
}

std::vector<int> ProcessRunner::in_group_under(int pgid, const fs::path& folder, const std::vector<std::string>& keep) {
  std::vector<int> out;
  if (pgid <= 1 || folder.empty()) return out;
  const std::string under = folder.string();
  for (const int pid : all_pids()) {
    if (pid == pgid || ::getpgid(pid) != pgid || !ours(pid)) continue;
    std::string cwd;
#ifdef __APPLE__
    proc_vnodepathinfo vpi{};
    if (proc_pidinfo(pid, PROC_PIDVNODEPATHINFO, 0, &vpi, sizeof vpi) != static_cast<int>(sizeof vpi)) continue;
    cwd = vpi.pvi_cdir.vip_path;
#else
    std::error_code ec;
    cwd = fs::read_symlink("/proc/" + std::to_string(pid) + "/cwd", ec).string();
#endif
    if (cwd != under && !cwd.starts_with(under + "/")) continue;
    if (std::ranges::find(keep, name_of(pid)) == keep.end()) out.push_back(pid);
  }
  return out;
}

std::vector<int> ProcessRunner::with_open(const fs::path& file, std::string_view name) {
  std::vector<int> out;
  struct stat st{};
  if (::stat(file.c_str(), &st) != 0) return out;
  for (const int pid : all_pids())
    if (pid > 1 && ours(pid) && name_of(pid) == name && has_open(pid, st)) out.push_back(pid);
  return out;
}

}  // namespace paperboat
