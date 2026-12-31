// ProcessRunner on Windows (process.cpp is the POSIX one): CreateProcessW with pipes for output, a job
// object per child standing in for the process group, and taskkill for processes we did not start.
#include "paperboat/process.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <map>
#include <sstream>
#include <mutex>
#include <thread>

namespace paperboat {
namespace {

namespace fs = std::filesystem;
using Env = std::vector<std::pair<std::string, std::string>>;

std::wstring widen(std::string_view s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

// One argument as CommandLineToArgvW reads it back ("Everyone quotes command line arguments the wrong way").
template <class Ch>
void append_quoted(std::basic_string<Ch>& out, const std::basic_string<Ch>& arg) {
  constexpr Ch quote = '"', backslash = '\\';
  constexpr Ch special[] = {' ', '\t', '\n', '\v', '"', 0};
  if (!arg.empty() && arg.find_first_of(special) == std::basic_string<Ch>::npos) {
    out += arg;
    return;
  }
  out += quote;
  for (auto it = arg.begin();; ++it) {
    std::size_t backslashes = 0;
    while (it != arg.end() && *it == backslash) {
      ++it;
      ++backslashes;
    }
    if (it == arg.end()) {
      out.append(backslashes * 2, backslash);
      break;
    }
    if (*it == quote) {
      out.append(backslashes * 2 + 1, backslash);
      out += quote;
    } else {
      out.append(backslashes, backslash);
      out += *it;
    }
  }
  out += quote;
}

bool on_path(const std::wstring& name, const wchar_t* ext) {
  wchar_t found[MAX_PATH];
  return SearchPathW(nullptr, name.c_str(), ext, MAX_PATH, found, nullptr) != 0;
}

// Git for Windows' bash: bash.exe next to git's cmd\ (..\bin\bash.exe). Not the bash.exe in
// System32, which is WSL's and would run the script inside Linux.
std::string git_bash() {
  wchar_t git[MAX_PATH];
  if (SearchPathW(nullptr, L"git", L".exe", MAX_PATH, git, nullptr) == 0) return {};
  // <Git>\cmd\git.exe from a Windows PATH, <Git>\mingw64\bin\git.exe from Git Bash's own: walk up to <Git>
  for (fs::path root = fs::path(git).parent_path().parent_path(); root.has_relative_path(); root = root.parent_path()) {
    for (const fs::path& bash : {root / "bin" / "bash.exe", root / "usr" / "bin" / "bash.exe"}) {
      std::error_code ec;
      if (fs::is_regular_file(bash, ec)) return bash.string();
    }
  }
  return {};
}

// A script with a #! line (bin/squero-mx: `#!/usr/bin/env node`), which CreateProcess cannot run:
// its interpreter and the script. node, python3 and the like by name from PATH; sh and bash
// through Git for Windows' bash. Empty when `path` is not such a script.
std::vector<std::string> shebang_command(const std::string& path) {
  const fs::path p(widen(path));
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return {};
  std::wstring ext = p.extension().wstring();
  std::ranges::transform(ext, ext.begin(), ::towlower);
  if (ext == L".exe" || ext == L".com" || ext == L".cmd" || ext == L".bat") return {};
  std::ifstream in(p, std::ios::binary);
  std::string line;
  if (!std::getline(in, line) || !line.starts_with("#!")) return {};
  if (!line.empty() && line.back() == '\r') line.pop_back();
  std::vector<std::string> words;
  std::istringstream split(line.substr(2));
  for (std::string w; split >> w;) words.push_back(w);
  if (!words.empty() && fs::path(words[0]).filename() == "env") words.erase(words.begin());  // #!/usr/bin/env node
  if (!words.empty() && words[0] == "-S") words.erase(words.begin());                          // #!/usr/bin/env -S node --flag
  if (words.empty()) return {};
  std::string interpreter = fs::path(words[0]).filename().string();  // /bin/bash -> bash
  if (interpreter == "sh" || interpreter == "bash") {
    interpreter = git_bash();
    if (interpreter.empty()) return {};
  }
  std::vector<std::string> command = {interpreter};
  command.insert(command.end(), words.begin() + 1, words.end());
  command.push_back(path);
  return command;
}

// npm, npx and friends are .cmd files, which CreateProcess runs only through cmd.exe; a #! script
// runs through its interpreter.
std::vector<std::string> with_cmd_for_scripts(const std::vector<std::string>& args) {
  if (auto command = shebang_command(args[0]); !command.empty()) {
    command.insert(command.end(), args.begin() + 1, args.end());
    return with_cmd_for_scripts(command);  // the interpreter may itself be a .cmd
  }
  const std::wstring name = widen(args[0]);
  if (on_path(name, L".exe")) return args;
  if (on_path(name, L".cmd") || on_path(name, L".bat")) {
    std::vector<std::string> wrapped = {"cmd.exe", "/c"};
    wrapped.insert(wrapped.end(), args.begin(), args.end());
    return wrapped;
  }
  return args;
}

std::wstring command_line(const std::vector<std::string>& args) {
  std::wstring line;
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (i) line += L' ';
    append_quoted(line, widen(args[i]));
  }
  return line;
}

bool same_name(const std::wstring& a, const std::wstring& b) {
  return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

// `custom_env` first, then every inherited variable it doesn't override, as a double-NUL block.
std::wstring environment_block(const Env& custom) {
  std::vector<std::wstring> entries;
  std::vector<std::wstring> names;
  for (const auto& [k, v] : custom) {
    names.push_back(widen(k));
    entries.push_back(widen(k) + L"=" + widen(v));
  }
  if (wchar_t* env = GetEnvironmentStringsW()) {
    for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
      std::wstring entry = p;
      const auto eq = entry.find(L'=', 1);  // entries like "=C:=C:\" begin with '='
      if (eq == std::wstring::npos) continue;
      const std::wstring name = entry.substr(0, eq);
      if (std::ranges::none_of(names, [&](const std::wstring& n) { return same_name(n, name); })) entries.push_back(entry);
    }
    FreeEnvironmentStringsW(env);
  }
  std::wstring block;
  for (const auto& e : entries) {
    block += e;
    block += L'\0';
  }
  block += L'\0';
  return block;
}

// Jobs of the children this process started, so kill_pgid(pid) can end a whole tree.
std::mutex g_jobs_mutex;
std::map<DWORD, HANDLE> g_jobs;
std::atomic<HANDLE> g_active_job{nullptr};

HANDLE make_job() {
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (!job) return nullptr;
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;  // children die with us
  SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
  return job;
}

struct Child {
  HANDLE process = nullptr;
  HANDLE job = nullptr;
  DWORD pid = 0;
  HANDLE out = nullptr;  // read ends
  HANDLE err = nullptr;
};

void close_handle(HANDLE& h) {
  if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
  h = nullptr;
}

HANDLE open_nul(DWORD access) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  return CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// Start `args` with the given standard handles (all inheritable). Returns false on failure.
// The child inherits those three handles and nothing else (PROC_THREAD_ATTRIBUTE_HANDLE_LIST): with plain
// bInheritHandles it would get every inheritable handle we hold, such as our own redirected stdout, so a
// detached server kept a CI step's output pipe open, or another thread's pipe ends, so that pipe never closed.
bool create(const std::vector<std::string>& args, const fs::path& cwd, const Env& env, HANDLE in, HANDLE out, HANDLE err,
            DWORD flags, bool in_job, Child& child) {
  const std::wstring dir = cwd.empty() ? std::wstring{} : cwd.wstring();
  std::wstring line = command_line(with_cmd_for_scripts(args));
  const std::wstring block = environment_block(env);

  std::vector<HANDLE> inherit;  // each once: the list refuses duplicates (out and err are often the same)
  for (HANDLE h : {in, out, err})
    if (h && h != INVALID_HANDLE_VALUE && std::find(inherit.begin(), inherit.end(), h) == inherit.end()) inherit.push_back(h);
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<char> storage(size);
  auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if (!InitializeProcThreadAttributeList(attrs, 1, 0, &size)) return false;
  struct Cleanup {
    LPPROC_THREAD_ATTRIBUTE_LIST a;
    ~Cleanup() { DeleteProcThreadAttributeList(a); }
  } cleanup{attrs};
  if (!inherit.empty() &&
      !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit.data(), inherit.size() * sizeof(HANDLE), nullptr, nullptr))
    return false;

  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = in;
  si.StartupInfo.hStdOutput = out;
  si.StartupInfo.hStdError = err;
  si.lpAttributeList = attrs;
  PROCESS_INFORMATION pi{};
  if (in_job) flags |= CREATE_SUSPENDED;  // joins its job before running a line of code
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, !inherit.empty(),
                      flags | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, const_cast<wchar_t*>(block.c_str()),
                      dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi))
    return false;
  child.process = pi.hProcess;
  child.pid = pi.dwProcessId;
  if (in_job) {
    child.job = make_job();
    if (child.job) AssignProcessToJobObject(child.job, pi.hProcess);
    ResumeThread(pi.hThread);
    std::lock_guard lock(g_jobs_mutex);
    g_jobs[child.pid] = child.job;
  }
  CloseHandle(pi.hThread);
  return true;
}

bool spawn_piped(const std::vector<std::string>& args, const fs::path& cwd, const Env& env, const std::string& input,
                 Child& child) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr;
  if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&err_r, &err_w, &sa, 0)) return false;
  SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);
  HANDLE in_r = nullptr;
  if (input.empty()) {
    in_r = open_nul(GENERIC_READ);
  } else {  // all of it in the pipe before the child starts: a little (run_sync)
    HANDLE in_w = nullptr;
    DWORD written = 0;
    if (!CreatePipe(&in_r, &in_w, &sa, static_cast<DWORD>(input.size()))) return false;
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    WriteFile(in_w, input.data(), static_cast<DWORD>(input.size()), &written, nullptr);
    close_handle(in_w);
  }
  const bool ok = create(args, cwd, env, in_r, out_w, err_w, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, true, child);
  close_handle(in_r);
  close_handle(out_w);
  close_handle(err_w);
  if (!ok) {
    close_handle(out_r);
    close_handle(err_r);
    return false;
  }
  child.out = out_r;
  child.err = err_r;
  return true;
}

bool finished(const Child& c, int& code) {
  if (WaitForSingleObject(c.process, 0) != WAIT_OBJECT_0) return false;
  DWORD exit = 0;
  GetExitCodeProcess(c.process, &exit);
  code = static_cast<int>(exit);
  return true;
}

void release(Child& c) {
  {
    std::lock_guard lock(g_jobs_mutex);
    g_jobs.erase(c.pid);
  }
  close_handle(c.out);
  close_handle(c.err);
  close_handle(c.process);
  close_handle(c.job);
}

void end_tree(const Child& c, UINT code) {
  if (c.job) TerminateJobObject(c.job, code);
  else TerminateProcess(c.process, code);
}

// Read both pipes until both close. Each round: `before()` (false stops), whatever is waiting on each
// pipe to `on_data` (stream 0 stdout, 1 stderr), then `after()` (false stops).
void pump(Child& c, const std::function<bool()>& before, const std::function<void(int, std::string_view)>& on_data,
          const std::function<bool()>& after) {
  std::array<HANDLE*, 2> pipes{&c.out, &c.err};
  std::array<char, 4096> buf{};
  while (*pipes[0] || *pipes[1]) {
    if (!before()) break;
    bool got = false;
    for (int i = 0; i < 2; ++i) {
      HANDLE& h = *pipes[static_cast<std::size_t>(i)];
      if (!h) continue;
      DWORD avail = 0;
      if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) {  // the writer is gone and the pipe is drained
        close_handle(h);
        continue;
      }
      DWORD n = 0;
      if (avail > 0 && ReadFile(h, buf.data(), static_cast<DWORD>(std::min<std::size_t>(avail, buf.size())), &n, nullptr) && n > 0) {
        on_data(i, {buf.data(), n});
        got = true;
      }
    }
    if (!after()) break;
    if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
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

std::string trim_trailing_newlines(std::string_view s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.remove_suffix(1);
  return std::string(s);
}

BOOL WINAPI on_ctrl(DWORD type) {  // Ctrl-C / Ctrl-Break: end the child we are streaming, then carry on
  if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) return FALSE;
  if (HANDLE job = g_active_job.load()) {
    TerminateJobObject(job, 130);
    return TRUE;
  }
  return FALSE;
}

HANDLE open_process(int pid, DWORD access) { return OpenProcess(access, FALSE, static_cast<DWORD>(pid)); }

bool wait_gone(int pid, int timeout_ms) {
  HANDLE h = open_process(pid, SYNCHRONIZE);
  if (!h) return true;  // no such process
  const bool gone = WaitForSingleObject(h, static_cast<DWORD>(timeout_ms)) == WAIT_OBJECT_0;
  CloseHandle(h);
  return gone;
}

}  // namespace

std::string quote_command_arg(const std::string& arg) {
  std::string out;
  append_quoted(out, arg);
  return out;
}

ProcessResult ProcessRunner::run_sync(const std::vector<std::string>& args, const fs::path& cwd, const Env& env,
                                      std::chrono::milliseconds timeout, int /*timeout_signal: a tree ends at once here*/,
                                      const std::string& input, bool /*forward_signals*/) {
  ProcessResult result;
  if (args.empty()) return result;
  Child child;
  if (!spawn_piped(args, cwd, env, input, child)) {
    result.exit_code = -1;
    return result;
  }
  const auto start = std::chrono::steady_clock::now();
  pump(
      child,
      [&] {
        if (timeout.count() > 0 && std::chrono::steady_clock::now() - start >= timeout) {
          result.timed_out = true;
          end_tree(child, 137);
          return false;
        }
        return true;
      },
      [&](int stream, std::string_view chunk) { (stream == 0 ? result.stdout_text : result.stderr_text).append(chunk); },
      [&] {
        finished(child, result.exit_code);
        return true;
      });
  if (result.timed_out) {
    WaitForSingleObject(child.process, 2000);
    result.exit_code = 137;
  } else {
    WaitForSingleObject(child.process, INFINITE);
    finished(child, result.exit_code);
  }
  release(child);
  return result;
}

int ProcessRunner::run_stream(const std::vector<std::string>& args, const fs::path& cwd, const Env& env,
                              ProcessOutputCallback on_output, std::stop_token stop, bool forward_signals) {
  if (args.empty()) return -1;
  Child child;
  if (!spawn_piped(args, cwd, env, {}, child)) return -1;

  if (forward_signals) {
    g_active_job.store(child.job);
    SetConsoleCtrlHandler(on_ctrl, TRUE);
  }

  int exit_code = -1;
  bool reaped = false;
  std::array<std::string, 2> line_bufs;  // stdout, stderr: the part after the last newline
  constexpr std::array<std::string_view, 2> names{"stdout", "stderr"};
  pump(
      child,
      [&] {
        if (stop.stop_requested()) {
          end_tree(child, 143);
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
        reaped = finished(child, exit_code);
        return !reaped;
      });

  for (std::size_t i = 0; i < 2; ++i)
    if (!line_bufs[i].empty() && on_output) on_output(names[i], trim_trailing_newlines(line_bufs[i]));

  if (!reaped) {  // the pipes closed first, or we were stopped: end what is left, then take its status
    end_tree(child, 143);
    WaitForSingleObject(child.process, 2000);
    reaped = finished(child, exit_code);
  } else if (child.job) {
    TerminateJobObject(child.job, 143);  // stragglers; the main process already has its status
  }

  if (forward_signals) {
    g_active_job.store(nullptr);
    SetConsoleCtrlHandler(on_ctrl, FALSE);
  }
  release(child);
  return reaped ? exit_code : -1;
}

int ProcessRunner::run_detached(const std::vector<std::string>& args, const fs::path& cwd, const Env& env,
                                const fs::path& log_file, const std::function<void()>&) {
  if (args.empty()) return -1;
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE nul = open_nul(GENERIC_READ);
  HANDLE out = nullptr;
  if (!log_file.empty()) {
    std::error_code ec;
    fs::create_directories(log_file.parent_path(), ec);
    out = CreateFileW(log_file.wstring().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) out = nullptr;
  }
  if (!out) out = open_nul(GENERIC_WRITE);

  Child child;
  const bool ok = create(args, cwd, env, nul, out, out, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, false, child);
  close_handle(nul);
  close_handle(out);
  if (!ok) return -1;
  const int pid = static_cast<int>(child.pid);
  close_handle(child.process);
  return pid;
}

int ProcessRunner::spawn_on(const std::vector<std::string>&, int) { return -1; }  // no exec relay on Windows

bool ProcessRunner::is_alive(int pid) {
  if (pid <= 0) return false;
  HANDLE h = open_process(pid, SYNCHRONIZE);
  if (!h) return false;
  const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
  CloseHandle(h);
  return alive;
}

bool ProcessRunner::kill_pid(int pid, int sig, int timeout_ms) {
  if (!is_alive(pid)) return true;
  if (HANDLE h = open_process(pid, PROCESS_TERMINATE)) {  // Windows has no SIGTERM for a console process
    TerminateProcess(h, static_cast<UINT>(128 + sig));
    CloseHandle(h);
  }
  return wait_gone(pid, timeout_ms);
}

bool ProcessRunner::kill_pgid(int pgid, int sig, int timeout_ms) {
  if (pgid <= 1) return true;
  HANDLE job = nullptr;
  {
    std::lock_guard lock(g_jobs_mutex);
    if (auto it = g_jobs.find(static_cast<DWORD>(pgid)); it != g_jobs.end()) job = it->second;
  }
  if (job) TerminateJobObject(job, static_cast<UINT>(128 + sig));
  else run_sync({"taskkill", "/PID", std::to_string(pgid), "/T", "/F"});  // a process we did not start: its tree
  return wait_gone(pgid, timeout_ms);
}

std::string ProcessRunner::read_cmdline(int) { return {}; }  // not available without WMI; callers treat empty as unknown

// No other process's environment without reading its memory. A session's stop ends its server's tree instead
// (kill_pgid: taskkill /T, by parent pid), which holds what the server started, detached too, while the server runs.
std::vector<int> ProcessRunner::started_with(std::string_view) { return {}; }
std::vector<std::pair<int, std::string>> ProcessRunner::started_with(std::string_view, std::string_view) { return {}; }
bool ProcessRunner::runs(int pid) { return is_alive(pid); }
bool ProcessRunner::kill_started_with(std::string_view, int, int) { return true; }
std::vector<int> ProcessRunner::in_group_under(int, const fs::path&, const std::vector<std::string>&) { return {}; }
std::vector<int> ProcessRunner::with_open(const fs::path&, std::string_view) { return {}; }

}  // namespace paperboat
