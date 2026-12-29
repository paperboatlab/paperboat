// ProcessRunner on every platform: the same checks run on POSIX (process.cpp) and Windows (process_win.cpp).
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "../src/lib/posix.hpp"
#include "paperboat/process.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>  // CommandLineToArgvW
#pragma comment(lib, "shell32.lib")
#endif

using paperboat::ProcessRunner;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

// A command line for the platform's shell.
std::vector<std::string> sh(const std::string& posix, const std::string& windows) {
#ifdef _WIN32
  (void)posix;
  return {"cmd", "/c", windows};
#else
  (void)windows;
  return {"sh", "-c", posix};
#endif
}

// A process that stays alive for about `seconds`.
std::vector<std::string> sleeper(int seconds) {
  return sh("sleep " + std::to_string(seconds), "ping -n " + std::to_string(seconds + 1) + " 127.0.0.1 >nul");
}

bool wait_for(const std::function<bool()>& done, std::chrono::milliseconds limit = 5s) {
  const auto start = std::chrono::steady_clock::now();
  while (!done()) {
    if (std::chrono::steady_clock::now() - start > limit) return false;
    std::this_thread::sleep_for(20ms);
  }
  return true;
}

// A long-lived process that is not our child, as a station is not the child of the `paperboat stop` that ends it
// (a zombie child would still look alive). `own_group`: it leads a process group of its own. Returns its pid.
int daemon_sleeper(bool own_group) {
#ifdef _WIN32
  (void)own_group;
  return ProcessRunner::run_detached(sleeper(30));  // no zombies here: a finished process is gone
#else
  // macOS has no setsid command; there `set -m` (job control) gives the background job a
  // process group of its own, as setsid does
  const std::string job = "sleep 30 >/dev/null 2>&1 &";
  const auto r = ProcessRunner::run_sync(
      {"sh", "-c",
       own_group ? "if command -v setsid >/dev/null 2>&1; then setsid " + job + " else set -m; " + job + " fi; echo $!"
                 : job + " echo $!"});
  const int pid = std::atoi(r.stdout_text.c_str());
  if (own_group) wait_for([&] { return kill(-pid, 0) == 0; });  // setsid runs a moment after the shell has exited
  return pid;
#endif
}

std::string trimmed(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}

}  // namespace

TEST_CASE("process: run_sync captures stdout, stderr and the exit code") {
  const auto r = ProcessRunner::run_sync(sh("echo out; echo err >&2; exit 3", "echo out& echo err 1>&2& exit /b 3"));
  CHECK(trimmed(r.stdout_text) == "out");
  CHECK(trimmed(r.stderr_text) == "err");
  CHECK(r.exit_code == 3);
  CHECK_FALSE(r.timed_out);
}

TEST_CASE("process: a missing program is a failure, not a crash") {
  const auto r = ProcessRunner::run_sync({"paperboat-no-such-program-xyz"});
  CHECK_FALSE(r.ok());
}

TEST_CASE("process: run_sync passes the working directory and the environment") {
  const fs::path dir = fs::temp_directory_path() / "pb_process_cwd";
  fs::create_directories(dir);
  const auto cwd = ProcessRunner::run_sync(sh("pwd", "cd"), dir);
  CHECK(fs::equivalent(fs::path(trimmed(cwd.stdout_text)), dir));
  const auto env = ProcessRunner::run_sync(sh("echo $PB_PROCESS_TEST", "echo %PB_PROCESS_TEST%"), {}, {{"PB_PROCESS_TEST", "yes"}});
  CHECK(trimmed(env.stdout_text) == "yes");
  fs::remove_all(dir);
}

TEST_CASE("process: run_sync gives the child its input on stdin, and the end of it") {
  const auto r = ProcessRunner::run_sync(sh("cat", "findstr x*"), {}, {}, 10s, SIGKILL, "a line\n");
  CHECK(trimmed(r.stdout_text) == "a line");
  CHECK(r.ok());
}

TEST_CASE("process: run_sync stops a command that runs past its timeout") {
  const auto start = std::chrono::steady_clock::now();
  const auto r = ProcessRunner::run_sync(sleeper(20), {}, {}, 300ms);
  CHECK(r.timed_out);
  CHECK(std::chrono::steady_clock::now() - start < 10s);
}

TEST_CASE("process: run_stream hands over output a line at a time and returns the exit code") {
  std::vector<std::string> lines;
  const int code = ProcessRunner::run_stream(sh("echo one; echo two; exit 4", "echo one& echo two& exit /b 4"), {}, {},
                                             [&](std::string_view stream, std::string_view line) {
                                               if (stream == "stdout") lines.emplace_back(line);
                                             });
  CHECK(code == 4);
  REQUIRE(lines.size() == 2);
  CHECK(lines[0] == "one");
  CHECK(lines[1] == "two");
}

#ifndef _WIN32
// A child that has ended can have left more in its pipe than one read takes: all of it is read, as a failed build's last
// lines are its reason
TEST_CASE("process: run_stream hands over all a child wrote before it ended, however slowly it is read") {
  int lines = 0;
  std::string last;
  const int code = ProcessRunner::run_stream(sh("i=0; while [ $i -lt 2000 ]; do echo \"line $i\"; i=$((i+1)); done; exit 3", ""), {}, {},
                                             [&](std::string_view, std::string_view line) {
                                               if (++lines == 1) std::this_thread::sleep_for(1s);  // it ends meanwhile
                                               last = line;
                                             });
  CHECK(code == 3);
  CHECK(lines == 2000);
  CHECK(last == "line 1999");
}
#endif

TEST_CASE("process: run_stream ends its child when asked to stop") {
  std::stop_source stop;
  std::jthread asker([&] {
    std::this_thread::sleep_for(300ms);
    stop.request_stop();
  });
  const auto start = std::chrono::steady_clock::now();
  ProcessRunner::run_stream(sleeper(20), {}, {}, nullptr, stop.get_token());
  CHECK(std::chrono::steady_clock::now() - start < 10s);
}

#ifndef _WIN32
// #203: paperboatd streams on its clients' threads (a pull), where swapping the process's handlers raced
TEST_CASE("process: run_stream leaves the signal handlers alone") {
  struct sigaction before{}, during{};
  sigaction(SIGINT, nullptr, &before);
  ProcessRunner::run_stream(sh("echo x", ""), {}, {}, [&](std::string_view, std::string_view) { sigaction(SIGINT, nullptr, &during); });
  CHECK(during.sa_handler == before.sa_handler);
}

TEST_CASE("process: run_stream passes a SIGINT to its child when asked, and puts the handler back") {
  struct sigaction before{}, after{};
  sigaction(SIGINT, nullptr, &before);
  std::vector<std::string> lines;
  const int code = ProcessRunner::run_stream(
      sh("trap 'echo interrupted; sleep 0.3; exit 3' INT; echo ready; for i in $(seq 100); do sleep 0.1; done; exit 9", ""), {}, {},
      [&](std::string_view, std::string_view line) {
        lines.emplace_back(line);
        if (line == "ready") std::raise(SIGINT);
      },
      {}, /*forward_signals=*/true);
  CHECK(code == 3);
  CHECK(lines == std::vector<std::string>{"ready", "interrupted"});
  sigaction(SIGINT, nullptr, &after);
  CHECK(after.sa_handler == before.sa_handler);
}
#endif

TEST_CASE("process: run_detached logs to a file, and a detached process can be found and killed") {
  const fs::path log = fs::temp_directory_path() / "pb_process_detached.log";
  fs::remove(log);
  const int quick = ProcessRunner::run_detached(sh("echo detached", "echo detached"), {}, {}, log);
  REQUIRE(quick > 0);
  CHECK(wait_for([&] {
    std::ifstream in(log);
    std::stringstream text;
    text << in.rdbuf();
    return text.str().find("detached") != std::string::npos;
  }));

  const int pid = daemon_sleeper(false);
  REQUIRE(pid > 0);
  CHECK(ProcessRunner::is_alive(pid));
  CHECK(ProcessRunner::kill_pid(pid, 15, 3000));
  CHECK(wait_for([&] { return !ProcessRunner::is_alive(pid); }));

  const int group = daemon_sleeper(true);
  REQUIRE(group > 0);
  CHECK(ProcessRunner::kill_pgid(group, 15, 3000));
  CHECK(wait_for([&] { return !ProcessRunner::is_alive(group); }));
  fs::remove(log);
}

#ifndef _WIN32
// paperboatd forks from several threads: a child started while a run_sync reads its pipes must not get them (a write
// end it kept would hold that run_sync until the child ended, pb#173). Its descriptors are the same either way.
TEST_CASE("process: a child forked meanwhile gets none of run_sync's pipes") {
  const fs::path dir = fs::temp_directory_path() / ("pb_fds_" + std::to_string(::getpid()));
  fs::create_directories(dir);
  const auto fds = [&](const std::string& name) {  // the descriptors a detached child has, as it lists them
    const int pid = ProcessRunner::run_detached({"ls", "/dev/fd"}, {}, {}, dir / name);
    int st = 0;
    ::waitpid(pid, &st, 0);
    std::ifstream in(dir / name);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const std::string alone = fds("alone");
  std::thread busy([] { CHECK(ProcessRunner::run_sync(sh("sleep 1", ""), {}, {}, 20s).ok()); });
  std::this_thread::sleep_for(200ms);  // run_sync is reading its pipes
  const std::string meanwhile = fds("meanwhile");
  busy.join();
  CHECK(meanwhile == alone);
  fs::remove_all(dir);
}
#endif

#ifndef _WIN32
// A pipe another thread is making stays out of a child started at that moment. On a Mac the child could keep its end, as
// paperboatd's results helper did, and the command the pipe was for was waited for until its time ran out: "podman info
// timed out" (paperboatd's start, 0.15.0).
TEST_CASE("process: a child gets no end of a pipe that another thread is making") {
  const auto fds = [] { return ProcessRunner::run_sync({"ls", "/dev/fd"}, {}, {}, 20s).stdout_text; };
  const std::string alone = fds();
  std::atomic<bool> stop{false};
  std::vector<std::thread> makers;
  for (int i = 0; i < 4; ++i)
    makers.emplace_back([&stop] {
      for (int ends[2]; !stop;)
        if (paperboat::posix::pipe_cloexec(ends) == 0) ::close(ends[0]), ::close(ends[1]);
    });
  int kept = 0;
  for (int i = 0; i < 100; ++i) kept += std::ranges::count(fds(), '\n') > std::ranges::count(alone, '\n');
  stop = true;
  for (auto& m : makers) m.join();
  CHECK(kept == 0);
}
#endif

#ifndef _WIN32
// A detached process outlives its starter and keeps none of its descriptors: paperboatd, started by the Launcher's CLI,
// kept the Launcher's (Playwright's pipes to Electron among them) and held the e2e worker's teardown (pb#289)
TEST_CASE("process: a detached process gets only its stdin, stdout and stderr") {
  const fs::path log = fs::temp_directory_path() / ("pb_inherit_" + std::to_string(::getpid()));
  const int kept = ::dup2(STDERR_FILENO, 200);  // a descriptor without close-on-exec, as a parent's often are
  REQUIRE(kept == 200);
  const int pid = ProcessRunner::run_detached({"sh", "-c", "[ -e /dev/fd/200 ] && echo kept || echo closed"}, {}, {}, log);
  ::close(kept);
  REQUIRE(pid > 0);
  int st = 0;
  ::waitpid(pid, &st, 0);
  std::ifstream in(log);
  CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == "closed\n");
  fs::remove(log);
}
#endif

#ifndef _WIN32
// A group's leader that its parent reaps a moment after it ends, as launchd reaps a stopped app's server: killed means
// gone, never a zombie still answering (macOS stopped counting it in the group first: `app stop` returned early, pb#131)
TEST_CASE("process: kill_pgid returns once the group's leader is gone") {
  const fs::path file = fs::temp_directory_path() / ("pb_leader_" + std::to_string(::getpid()));
  fs::remove(file);
  const int parent = ProcessRunner::run_detached(
      {"python3", "-c",
       "import os, subprocess, sys, time\n"
       "p = subprocess.Popen(['sleep', '30'], start_new_session=True)\n"
       "open(sys.argv[1] + '.tmp', 'w').write(str(p.pid)); os.replace(sys.argv[1] + '.tmp', sys.argv[1])\n"
       "while p.poll() is None: time.sleep(0.3)\n",
       file.string()});
  REQUIRE(parent > 0);
  REQUIRE(wait_for([&] { return fs::exists(file); }));
  int leader = 0;
  std::ifstream(file) >> leader;
  REQUIRE(leader > 0);
  CHECK(ProcessRunner::kill_pgid(leader, 15, 3000));
  CHECK_FALSE(ProcessRunner::is_alive(leader));
  ProcessRunner::kill_pid(parent);
  waitpid(parent, nullptr, 0);
  fs::remove(file);
}
#endif

#ifndef _WIN32
// session stop (QA of 0.5.0, S1): only this user's processes started with the exact entry, each by a handle on that
// process (a pidfd on Linux), so none that merely shares a prefix of the tag, or wasn't started with it, is touched.
// The children are a program built here: macOS 27 hides a platform binary's environment (/bin/sleep's, #541).
TEST_CASE("process: kill_started_with ends only the processes started with that entry") {
  const std::string tag = "PB_TEST_SESSION=t-" + std::to_string(::getpid());
  const int tagged = ProcessRunner::run_detached({PAPERBOAT_TEST_SLEEPER, "60"}, {}, {{"PB_TEST_SESSION", "t-" + std::to_string(::getpid())}});
  const int longer = ProcessRunner::run_detached({PAPERBOAT_TEST_SLEEPER, "60"}, {}, {{"PB_TEST_SESSION", "t-" + std::to_string(::getpid()) + "0"}});
  const int plain = ProcessRunner::run_detached({PAPERBOAT_TEST_SLEEPER, "60"});
  REQUIRE(tagged > 0);
  REQUIRE(longer > 0);
  REQUIRE(plain > 0);
  REQUIRE(wait_for([&] { return ProcessRunner::started_with(tag).size() == 1; }));
  CHECK(ProcessRunner::started_with(tag) == std::vector<int>{tagged});
  CHECK(ProcessRunner::kill_started_with(tag, 15, 3000));
  CHECK(waitpid(tagged, nullptr, 0) == tagged);
  CHECK(ProcessRunner::is_alive(longer));
  CHECK(ProcessRunner::is_alive(plain));
  CHECK(ProcessRunner::started_with(tag).empty());
  CHECK(ProcessRunner::kill_started_with(tag, 15, 3000));  // nothing left: nothing to do
  for (const int pid : {longer, plain}) {
    ProcessRunner::kill_pid(pid);
    waitpid(pid, nullptr, 0);
  }
}
#endif

#ifdef _WIN32
// `paperboat start --daemon` in a CI step: the step's output is an inheritable pipe, and a detached server that
// inherited it kept it open, so the step never saw the end of its output. A child gets its three handles only.
TEST_CASE("process: a detached process does not inherit our other handles") {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE read_end = nullptr, write_end = nullptr;
  REQUIRE(CreatePipe(&read_end, &write_end, &sa, 0));  // both ends inheritable, like a redirected stdout

  const int pid = daemon_sleeper(false);
  REQUIRE(pid > 0);
  CloseHandle(write_end);
  // With no writer left the pipe reports broken; a child holding a copy would keep it open for 30 s.
  CHECK(wait_for([&] {
    DWORD avail = 0;
    return !PeekNamedPipe(read_end, nullptr, 0, nullptr, &avail, nullptr) && GetLastError() == ERROR_BROKEN_PIPE;
  }));
  CloseHandle(read_end);
  CHECK(ProcessRunner::kill_pid(pid, 15, 3000));
}

// The console launch (_spawnvp "node <main.js>") under C:\Users\<name with a space>: node got the path cut
// at the space. Each argument, quoted and joined, must read back as itself.
TEST_CASE("process: quote_command_arg survives the Windows command-line parser") {
  const std::vector<std::string> args = {
      "node", R"(C:\Users\Jane Doe\paperboat\apps\cli\dist\main.js)", "plain", "", R"(ends in a backslash\)",
      R"(say "hi")", R"(C:\dir with space\\)", "tab\there"};
  std::string line;
  for (const auto& a : args) line += (line.empty() ? "" : " ") + paperboat::quote_command_arg(a);
  const int n = MultiByteToWideChar(CP_UTF8, 0, line.c_str(), -1, nullptr, 0);
  std::wstring wide(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, line.c_str(), -1, wide.data(), n);
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(wide.c_str(), &argc);
  REQUIRE(argv);
  REQUIRE(argc == static_cast<int>(args.size()));
  for (int i = 0; i < argc; ++i) {
    const std::wstring expected(args[static_cast<std::size_t>(i)].begin(), args[static_cast<std::size_t>(i)].end());
    CHECK(std::wstring(argv[i]) == expected);
  }
  LocalFree(argv);
}

// `paperboat start squero-studio-mx` launches bin/squero-mx, a `#!/usr/bin/env node` script, and
// squero-om's bin/squero-om is bash: CreateProcess runs neither, so the #! line names the program.
TEST_CASE("process: a #! script runs through its interpreter") {
  const fs::path dir = fs::temp_directory_path() / "pb process shebang";  // a space, as under C:\Users\Jane Doe
  fs::create_directories(dir);
  const fs::path node_script = dir / "hello-node";
  std::ofstream(node_script, std::ios::binary) << "#!/usr/bin/env node\nconsole.log('node ' + process.argv[2]);\n";
  const fs::path sh_script = dir / "hello-sh";
  std::ofstream(sh_script, std::ios::binary) << "#!/bin/sh\necho \"sh $1\"\n";

  const auto node = ProcessRunner::run_sync({node_script.string(), "arg one"});
  CHECK(node.exit_code == 0);
  CHECK(trimmed(node.stdout_text) == "node arg one");
  const auto sh = ProcessRunner::run_sync({sh_script.string(), "arg two"});
  CHECK(sh.exit_code == 0);
  CHECK(trimmed(sh.stdout_text) == "sh arg two");
  fs::remove_all(dir);
}
#endif

TEST_CASE("process: is_alive is false for nothing") {
  CHECK_FALSE(ProcessRunner::is_alive(0));
  CHECK_FALSE(ProcessRunner::is_alive(-5));
}

#ifdef __linux__  // reads /proc; the reset itself is the same POSIX code on macOS
TEST_CASE("a child starts with no blocked or ignored signals", "[process]") {
  // paperboatd blocks SIGINT for its signal thread and ignores SIGPIPE; its runtimes must not inherit either.
  sigset_t block, old;
  sigemptyset(&block);
  sigaddset(&block, SIGINT);
  pthread_sigmask(SIG_BLOCK, &block, &old);
  auto previous = std::signal(SIGPIPE, SIG_IGN);
  const auto r = ProcessRunner::run_sync({"sh", "-c", "grep -E '^Sig(Blk|Ign)' /proc/self/status"});
  pthread_sigmask(SIG_SETMASK, &old, nullptr);
  std::signal(SIGPIPE, previous);
  REQUIRE(r.ok());
  CHECK(r.stdout_text.find("SigBlk:\t0000000000000000") != std::string::npos);
  CHECK(r.stdout_text.find("SigIgn:\t0000000000000000") != std::string::npos);
}
#endif

#ifndef _WIN32
// A command that hangs (podman machine start) gets SIGTERM first at its timeout, so it can undo what it began: a SIGKILL
// left podman's machine marked Starting for good
TEST_CASE("process: a timed-out command can be sent SIGTERM first, and ends on it") {
  const std::filesystem::path said = std::filesystem::temp_directory_path() / ("pb-process-term-" + std::to_string(::getpid()));
  std::filesystem::remove(said);
  const auto r = ProcessRunner::run_sync({"sh", "-c", "trap 'echo term > \"$0\"; exit 0' TERM; while :; do sleep 0.1; done", said.string()}, {}, {},
                                         std::chrono::milliseconds(300), SIGTERM);
  CHECK(r.timed_out);
  CHECK(std::filesystem::exists(said));
  std::filesystem::remove(said);
}
#endif

#ifndef _WIN32
// What runtime.cancel stops natively: a runtime's process group, those working in a folder, never its leader
TEST_CASE("process: in_group_under finds a group's processes working in a folder, not its leader") {
  const std::filesystem::path w = std::filesystem::temp_directory_path() / ("pb-process-group-" + std::to_string(::getpid()));
  std::filesystem::create_directories(w / "sub");
  const std::filesystem::path real = std::filesystem::canonical(w);
  const int leader = ProcessRunner::run_detached(
      {"sh", "-c", "cd /; (cd \"$0/sub\" && exec sleep 30) & (cd \"$0\" && exec sleep 30) & (exec sleep 30) & wait", real.string()},
      real, {}, {});
  REQUIRE(leader > 0);
  std::vector<int> found;
  for (int i = 0; i < 50 && found.size() != 2; ++i) {  // the subshells move to their folders as they start
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    found = ProcessRunner::in_group_under(leader, real);
  }
  CHECK(found.size() == 2);  // the two in it; not the one in /, nor the shell that leads
  CHECK(std::ranges::find(found, leader) == found.end());
  CHECK(ProcessRunner::in_group_under(leader, real, {"sleep"}).empty());  // a runtime's own, by name: never
  ProcessRunner::kill_pgid(leader, SIGKILL, 500);
  ::waitpid(leader, nullptr, 0);
  std::filesystem::remove_all(w);
}
#endif
