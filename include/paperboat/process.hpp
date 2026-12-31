#pragma once

#include <chrono>
#include <csignal>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <stop_token>
#include <utility>
#include <vector>

#ifndef SIGKILL  // Windows has no SIGKILL; the number keeps the API the same
#define SIGKILL 9
#endif

namespace paperboat {

struct ProcessResult {
  int exit_code = -1;
  std::string stdout_text;
  std::string stderr_text;
  bool timed_out = false;
  int signal = 0;  // with forward_signals: the SIGINT or SIGTERM this process got while the child ran, else 0

  bool ok() const { return exit_code == 0 && !timed_out; }
};

using ProcessOutputCallback = std::function<void(std::string_view stream, std::string_view line)>;

class ProcessRunner {
 public:
  // Synchronous execution: waits for exit, captures stdout and stderr text. At the timeout its process group gets
  // `timeout_signal`, then SIGKILL 10 s later if it is still there (SIGKILL: at once).
  // `input`, if any, is the child's stdin: it waits in a pipe before the child starts, so only a little (a header: a
  // secret that must be in no file and no command line).
  // `forward_signals`: a SIGINT or SIGTERM to this process ends the child's group, and the result says so (`signal`): what
  // the caller then does is its own. For a command line only, as run_stream's (#203).
  static ProcessResult run_sync(
      const std::vector<std::string>& args,
      const std::filesystem::path& cwd = {},
      const std::vector<std::pair<std::string, std::string>>& env = {},
      std::chrono::milliseconds timeout = std::chrono::milliseconds(0),
      int timeout_signal = 9 /*SIGKILL*/,
      const std::string& input = {},
      bool forward_signals = false);

  // Streaming execution: forwards stdout and stderr lines to callback in real-time.
  // Handles process group isolation and ensures children are cleanly reaped on stop.
  // forward_signals: a SIGINT or SIGTERM to this process goes to the child's group while the call lasts, as a
  // terminal's Ctrl-C would. It swaps the process's handlers: for a command line's one call at a time, never for a
  // server's threads (#203).
  static int run_stream(
      const std::vector<std::string>& args,
      const std::filesystem::path& cwd = {},
      const std::vector<std::pair<std::string, std::string>>& env = {},
      ProcessOutputCallback on_output = nullptr,
      std::stop_token stop = {},
      bool forward_signals = false);

  // Detached daemon execution: runs in a new session (setsid), redirecting output to log_file.
  // `in_child` (POSIX) runs in the child just before exec, its output already in the log: a sandbox
  // that applies to the process (paperboat's read-only project, Landlock). Returns the spawned child
  // PID, or -1 on error.
  static int run_detached(
      const std::vector<std::string>& args,
      const std::filesystem::path& cwd = {},
      const std::vector<std::pair<std::string, std::string>>& env = {},
      const std::filesystem::path& log_file = {},
      const std::function<void()>& in_child = nullptr);

  // Start `args` in a process group of its own with `fd` as its stdin and stdout (stderr stays this process's), and
  // signals as a child of a plain shell has them: one connection of an exec relay (paperboat#1). Reap it with waitpid.
  // Returns its pid, or -1 on error. POSIX only (-1 on Windows).
  static int spawn_on(const std::vector<std::string>& args, int fd);
  // Check if a process PID is currently alive.
  static bool is_alive(int pid);

  // Terminate a process: sends SIGTERM, waits up to timeout_ms, escalates to SIGKILL if still alive.
  static bool kill_pid(int pid, int sig = 15 /*SIGTERM*/, int timeout_ms = 1500);

  // Terminate an entire process group (kill -pgid).
  static bool kill_pgid(int pgid, int sig = 15 /*SIGTERM*/, int timeout_ms = 1500);

  // Read process command line from /proc/<pid>/cmdline.
  static std::string read_cmdline(int pid);

  // This user's processes, but this one, whose environment as they were started holds `entry` (NAME=value): what a
  // session's server started even in a session of its own (setsid), out of its process group (QA of 0.5.0, S1).
  // A process that changed it since (unsetenv) is still found; one it started after is not. Empty on Windows.
  static std::vector<int> started_with(std::string_view entry);

  // The same processes, each with the value it was started with of `name`; those without that variable are left out.
  static std::vector<std::pair<int, std::string>> started_with(std::string_view entry, std::string_view name);

  // Alive and not ended: a zombie is not. This user's processes only.
  static bool runs(int pid);

  // Terminate each of them: `sig`, then SIGKILL to those still alive after timeout_ms. True when all are gone.
  static bool kill_started_with(std::string_view entry, int sig = 15 /*SIGTERM*/, int timeout_ms = 1500);

  // This user's processes in process group `pgid`, but its leader, whose working folder is `folder` or one in it: what a
  // runtime started for a run (a compiler, a simulator), not the runtime itself. Empty on Windows.
  // `keep`: names (as the process table has them) never listed.
  static std::vector<int> in_group_under(int pgid, const std::filesystem::path& folder, const std::vector<std::string>& keep = {});

  // This user's processes of the program `name` that have `file` open. None on Windows.
  static std::vector<int> with_open(const std::filesystem::path& file, std::string_view name);
};

#ifdef _WIN32
// One argument quoted so the C runtime (CommandLineToArgvW) reads it back unchanged. For the CRT's
// _spawn*/_exec*, which join their arguments with spaces and quote nothing: a path with a space
// ("C:\Users\Jane Doe\...") arrives as two arguments otherwise.
std::string quote_command_arg(const std::string& arg);
#endif

}  // namespace paperboat
