// native: a runtime as a process group on the host, for Windows/macOS without a VM and for stations
// that need the host's GPU or camera. Same interface, weaker isolation: only the environment is
// cleaned (ARCHITECTURE invariant: no inherited PYTHON*/JULIA_*/CONDA_*/LD_LIBRARY_PATH).
// POSIX for now; the Windows half (job objects) follows with the Windows port.

#include "paperboat/backend.hpp"
#include "paperboat/sandbox.hpp"

#include <algorithm>
#include <array>
#include <csignal>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace paperboat {

namespace {

using json = nlohmann::json;

const std::vector<std::string> kScrubbed = {"PYTHONPATH", "PYTHONHOME", "PYTHONSTARTUP", "VIRTUAL_ENV", "CONDA_PREFIX",
                                            "JULIA_PROJECT", "JULIA_DEPOT_PATH", "JULIA_LOAD_PATH", "LD_LIBRARY_PATH",
                                            "LD_PRELOAD", "DYLD_LIBRARY_PATH"};

// A read-only lease reads, never writes, its project, a shared package volume behind its own and the user's packages.
std::vector<fs::path> readonly_of(const LaunchSpec& spec) {
  std::vector<fs::path> r{spec.project};
  for (const fs::path& p : {spec.shared_deps, spec.user})
    if (!p.empty()) r.push_back(p);
  return r;
}

// The folders a read-only project's runtime may still write: the lease's own, and the temporary folder
// (unless it holds the project: then TMPDIR is the work folder).
std::vector<fs::path> writable_of(const LaunchSpec& spec) {
  std::vector<fs::path> w = {spec.work, spec.deps, spec.ipc};
  std::error_code ec;
  if (const fs::path tmp = fs::temp_directory_path(ec); !ec) w.push_back(tmp);
  return w;
}

bool temp_holds(const fs::path& project) {
  std::error_code ec;
  const fs::path tmp = fs::weakly_canonical(fs::temp_directory_path(ec), ec);
  if (ec) return false;
  const fs::path r = fs::weakly_canonical(project, ec).lexically_relative(tmp);
  return !r.empty() && *r.begin() != "..";
}

#ifndef _WIN32
// In a forked child, before its exec: async-signal-safe only. It runs when nobody else wants the CPU.
void lowest_priority() {
  ::setpriority(PRIO_PROCESS, 0, 19);
#ifdef __linux__
  // its session is a scheduling group of its own (autogroup), weighed as any other whatever the nice value in it
  if (const int fd = ::open("/proc/self/autogroup", O_WRONLY | O_CLOEXEC); fd >= 0) {
    [[maybe_unused]] const auto n = ::write(fd, "19", 2);
    ::close(fd);
  }
#endif
}
#endif

// The last `tail` lines of a log, read from its end: never the whole of it (#201).
std::string last_lines(const fs::path& log, std::size_t tail) {
  std::ifstream in(log, std::ios::binary | std::ios::ate);
  if (!in) return "";
  // backwards a block at a time, until more line breaks are behind than lines asked for
  std::array<char, 1 << 16> block;
  std::streamoff from = in.tellg();
  for (std::size_t breaks = 0; from > 0 && breaks <= tail;) {
    const auto n = std::min(from, static_cast<std::streamoff>(block.size()));
    from -= n;
    in.seekg(from);
    in.read(block.data(), n);
    breaks += static_cast<std::size_t>(std::count(block.begin(), block.begin() + n, '\n'));
  }
  in.clear();
  in.seekg(from);
  std::deque<std::string> lines;  // a first one begun mid-line is dropped here
  for (std::string l; std::getline(in, l);) {
    lines.push_back(std::move(l));
    if (lines.size() > tail) lines.pop_front();
  }
  std::string out;
  for (const auto& l : lines) out += l + "\n";
  return out;
}

class NativeBackend final : public Backend {
 public:
  explicit NativeBackend(fs::path state) : state_(std::move(state)) {}

  std::string name() const override { return "native"; }

  Availability probe() override {
#ifdef _WIN32
    return {false, "the native backend is not ported to Windows yet", false, false, false, "", "", ""};
#else
    std::string why;
    const std::string ro = ReadOnlyProject::mechanism(&why);
    return {true, "processes on this host (environment cleaned, no sandbox; read-only projects: " + (ro.empty() ? "no, " + why : ro) + ")", false, false, true, "", "", ""};
#endif
  }

  bool can_run(const Manifest& m) const override { return !m.native_requires.empty(); }
  bool has_image(const Manifest& m) override { return can_run(m) && !which(m.native_requires).empty(); }

  // What runs natively is the host's own interpreter, whatever version the manifest pins: `python3 --version` says
  // "Python 3.9.6", `julia --version` "julia version 1.11.9". Read once per program.
  std::string host_version(const Manifest& m) override {
    if (!can_run(m)) return "";
    const std::string exe = which(m.native_requires);
    if (exe.empty()) return "";
#ifdef __APPLE__
    // /usr/bin's python3 is a stub of the Command Line Tools: without them, running it asks the user to install them
    if (exe.starts_with("/usr/bin/") && !ProcessRunner::run_sync({"/usr/bin/xcode-select", "-p"}, {}, {}, std::chrono::seconds(5)).ok()) return "";
#endif
    std::lock_guard lock(versions_mutex_);
    if (const auto it = versions_.find(exe); it != versions_.end()) return it->second;
    const auto r = ProcessRunner::run_sync({exe, "--version"}, {}, {}, std::chrono::seconds(20));
    std::smatch v;
    const std::string said = r.stdout_text + "\n" + r.stderr_text;
    static const std::regex number(R"(\d+(\.\d+)+)");
    return versions_[exe] = r.ok() && std::regex_search(said, v, number) ? v.str() : "";
  }

  ProcessResult pull(const Manifest& m, ProcessOutputCallback) override {
    ProcessResult r;
    r.exit_code = has_image(m) ? 0 : 1;
    if (r.exit_code) r.stderr_text = m.native_requires + " is not on PATH";
    return r;
  }

  std::vector<std::string> command(const LaunchSpec& spec) const override {
    const Manifest& m = *spec.manifest;
    std::vector<std::string> a;
#ifdef __APPLE__
    if (spec.readonly) a = sandbox_exec_prefix(readonly_of(spec), writable_of(spec));
#endif
    a.push_back("env");
    for (const auto& k : kScrubbed) a.insert(a.end(), {"-u", k});
    const std::map<std::string, std::string> vars = {{"ipc", spec.ipc.string()}, {"project", spec.project.string()}, {"deps", spec.deps.string()}, {"work", spec.work.string()}, {"lease", spec.name}, {"runtime", m.source.parent_path().string()}, {"lib", spec.lib.string()}};
    // The image's env names container paths; natively the same variables point at host folders.
    for (const auto& [k, v] : m.env) {
      // The image's identity variables describe the container, not this host: a native runtime keeps
      // the user's (HOME=/tmp would send juliaup and pip to the wrong place).
      if (k == "HOME" || k == "USER" || k == "PATH" || std::ranges::find(m.native_host_env, k) != m.native_host_env.end()) continue;
      const auto host_of = [&](const std::string& mount) {
        return mount == "ipc" ? spec.ipc.string() : mount == "project"   ? spec.project.string()
                                                : mount == "deps"        ? spec.deps.string()
                                                : mount == "lib"         ? spec.lib.string()
                                                : mount == "shared_deps" ? spec.shared_deps.string()
                                                : mount == "user"        ? spec.user.string()
                                                : mount == "source"      ? spec.source.string()
                                                                         : spec.work.string();
      };
      // a folder this lease hasn't (the shared volume, when its own is the shared one; the user volume of a shared
      // runtime): each path-list entry in it is dropped whole, never left as a path at the host's root
      std::string value;
      bool dropped = false, kept = false;
      std::size_t from = 0;
      for (;;) {
        const std::size_t colon = v.find(':', from);
        const std::string entry = v.substr(from, colon == std::string::npos ? std::string::npos : colon - from);
        const bool gone = std::ranges::any_of(m.mounts, [&](const auto& mi) {
          return host_of(mi.first).empty() && (entry == mi.second || entry.starts_with(mi.second + "/"));
        });
        if (gone) dropped = true;
        else value += (kept ? ":" : "") + entry, kept = true;
        if (colon == std::string::npos) break;
        from = colon + 1;
      }
      if (dropped && value.empty()) continue;  // nothing of it is here
      for (const auto& [mount, inside] : m.mounts) {
        const std::string host = host_of(mount);
        if (host.empty()) continue;
        for (auto at = value.find(inside); at != std::string::npos; at = value.find(inside, at + host.size()))
          value.replace(at, inside.size(), host);
      }
      a.push_back(k + "=" + value);
    }
    a.push_back("PAPERBOAT_IPC=" + spec.ipc.string());
    a.push_back("PAPERBOAT_MODE=" + spec.mode);
    if (!spec.project.empty()) a.push_back("PAPERBOAT_PROJECT=" + spec.project.string());
    if (!spec.deps.empty()) a.push_back("PAPERBOAT_DEPS=" + spec.deps.string());
    if (!spec.source.empty()) a.push_back("PAPERBOAT_SOURCE=" + spec.source.string());
    if (!spec.precompile_request.empty() && !spec.deps.empty()) a.push_back("PAPERBOAT_PRECOMPILE=" + (spec.deps / spec.precompile_request).string());
    if (spec.readonly) {
      a.push_back("PAPERBOAT_READONLY=1");
      if (temp_holds(spec.project) && !spec.work.empty()) a.push_back("TMPDIR=" + spec.work.string());
    }
    std::vector<std::string> argv;
    if (spec.mode == "exec") argv = spec.command;
    else if (const auto it = m.native_entry.find(spec.mode); it != m.native_entry.end()) argv = expand(it->second, vars);
    a.insert(a.end(), argv.begin(), argv.end());
    return a;
  }

  Instance start(const LaunchSpec& spec) override {
#ifdef _WIN32
    throw std::runtime_error("the native backend is not ported to Windows yet");
#else
    const Manifest& m = *spec.manifest;
    if (!has_image(m)) throw std::runtime_error(m.id() + " natively needs " + m.native_requires + " on PATH");
    if (spec.mode == "exec" ? spec.command.empty() : !m.native_entry.contains(spec.mode))
      throw std::runtime_error(m.id() + " has no native " + spec.mode + " entry");
    const auto argv = command(spec);
    // A read-only project: Landlock on Linux (the ruleset lives until the child has restricted itself),
    // sandbox-exec on macOS (already in argv). Neither: refused, never run with a writable project.
    std::unique_ptr<ReadOnlyProject> sandbox;
    if (spec.readonly) sandbox = std::make_unique<ReadOnlyProject>(readonly_of(spec), writable_of(spec));
    std::function<void()> in_child = sandbox ? sandbox->in_child() : nullptr;
    if (spec.background) in_child = [then = std::move(in_child)] { lowest_priority(), then ? then() : void(); };
    const int pid = ProcessRunner::run_detached(argv, spec.work.empty() ? fs::path() : spec.work, {}, spec.log, in_child);
    if (pid <= 0) throw std::runtime_error("could not start " + m.id() + " natively");
    Instance i{"native", spec.name, "running", -1, pid, spec.labels};
    {
      std::lock_guard lock(mutex_);
      fs::create_directories(state_);
      std::ofstream(state_ / (spec.name + ".json")) << to_json(i).dump() << "\n";
      logs_[spec.name] = spec.log;
      if (spec.background) background_.insert(spec.name);
    }
    return i;
#endif
  }

  bool stop(const std::string& name) override {
#ifndef _WIN32
    const auto rec = read(name);
    if (rec && rec->pid > 0) {
      // what it started too: a Julia that compiles may hang on SIGTERM and outlive the one that waited for it (paperboat#661)
      const auto any = [&] { return alive(rec->pid) || ::kill(-rec->pid, 0) == 0; };
      const bool background = [&] {  // it has nothing to end well
        std::lock_guard lock(mutex_);
        return background_.erase(name) > 0;
      }();
      ::kill(-rec->pid, background ? SIGKILL : SIGTERM);
      for (int i = 0; i < 30 && any(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
      if (any()) {
        ::kill(-rec->pid, SIGKILL);
        for (int i = 0; i < 20 && any(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
    }
#endif
    std::lock_guard lock(mutex_);
    std::error_code ec;
    fs::remove(state_ / (name + ".json"), ec);
    exits_.erase(name);
    return true;
  }

  std::optional<std::vector<Instance>> list() override {
    std::vector<Instance> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(state_, ec)) {
      if (e.path().extension() != ".json") continue;
      if (auto i = read(e.path().stem().string())) {
        if (!alive(i->pid)) {
          i->state = "exited";
          std::lock_guard lock(mutex_);
          if (const auto it = exits_.find(i->name); it != exits_.end()) i->exit_code = it->second;
        }
        out.push_back(std::move(*i));
      }
    }
    return out;
  }

  Stats stats(const std::string& name) override {
    Stats s;
#ifdef __linux__
    const auto rec = read(name);
    if (!rec || !alive(rec->pid)) return s;
    std::ifstream statm("/proc/" + std::to_string(rec->pid) + "/statm");
    long long size = 0, resident = 0;
    if (statm >> size >> resident) s.memory_bytes = resident * sysconf(_SC_PAGESIZE);
    // the processes of its group, found from its leader down (each thread's children), not among all of /proc (#201)
    std::vector<int> found{rec->pid};
    for (std::size_t i = 0; i < found.size(); ++i) {
      std::error_code ec;
      for (fs::directory_iterator task("/proc/" + std::to_string(found[i]) + "/task", ec), end; !ec && task != end; task.increment(ec)) {
        std::ifstream children(task->path() / "children");
        for (int child = 0; children >> child;) found.push_back(child);
      }
    }
    s.pids = std::ranges::count_if(found, [&](int pid) { return ::getpgid(pid) == rec->pid; });
#else
    (void)name;
#endif
    return s;
  }

  std::string logs(const std::string& name, int tail) override {
    fs::path log;
    {
      std::lock_guard lock(mutex_);
      if (const auto it = logs_.find(name); it != logs_.end()) log = it->second;
    }
    return last_lines(log, static_cast<std::size_t>(tail));
  }

  bool signal(const std::string& name, int sig) override {
#ifdef _WIN32
    (void)name;
    (void)sig;
    return false;
#else
    const auto rec = read(name);
    return rec && rec->pid > 0 && ::kill(rec->pid, sig) == 0;  // the runtime itself (env execs into it)
#endif
  }

  std::optional<int> cancel(const Instance& i, const std::string& work, const std::vector<std::string>& keep) override {
#ifdef _WIN32
    (void)i;
    (void)work;
    (void)keep;
    return std::nullopt;
#else
    // the runtime leads its process group (run_detached): what it started that works in the lease's work folder
    const auto rec = read(i.name);
    if (!rec || rec->pid <= 0) return std::nullopt;
    int n = 0;
    for (const int pid : ProcessRunner::in_group_under(rec->pid, work, keep)) n += ::kill(pid, SIGTERM) == 0;
    return n;
#endif
  }

  std::vector<std::string> remove_command(const Instance& i) const override {
    return {"kill", "-KILL", "--", "-" + std::to_string(i.pid)};
  }

 private:
  std::optional<Instance> read(const std::string& name) {
    std::ifstream in(state_ / (name + ".json"));
    if (!in) return std::nullopt;
    try {
      const json j = json::parse(in);
      Instance i{"native", j.value("name", name), "running", -1, j.value("pid", -1), {}};
      const json labels = j.value("labels", json::object());
      for (const auto& [k, v] : labels.items()) i.labels[k] = v.get<std::string>();
      return i;
    } catch (...) {
      return std::nullopt;
    }
  }

  bool alive(int pid) {
#ifdef _WIN32
    (void)pid;
    return false;
#else
    if (pid <= 0) return false;
    int status = 0;
    const pid_t r = waitpid(pid, &status, WNOHANG);  // our child: reap it and keep its exit code
    if (r == pid) {
      std::lock_guard lock(mutex_);
      for (const auto& e : fs::directory_iterator(state_)) {
        std::ifstream in(e.path());
        try {
          if (json::parse(in).value("pid", -1) == pid)
            exits_[e.path().stem().string()] = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        } catch (...) {
        }
      }
      return false;
    }
    if (r < 0) return ::kill(pid, 0) == 0;  // not ours (a previous daemon's): it is alive if it answers
    return true;
#endif
  }

  std::mutex versions_mutex_;
  std::map<std::string, std::string> versions_;  // by program path
  fs::path state_;
  std::mutex mutex_;
  std::map<std::string, int> exits_;
  std::map<std::string, fs::path> logs_;
  std::set<std::string> background_;
};

}  // namespace

std::unique_ptr<Backend> make_native_backend(const fs::path& state) { return std::make_unique<NativeBackend>(state); }

}  // namespace paperboat
