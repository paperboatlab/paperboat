// podman and docker: one backend, driven through their CLIs (ProcessRunner). The flags are the same
// apart from user mapping (podman --userns=keep-id, docker --user) and GPU syntax.

#include "paperboat/backend.hpp"
#include "paperboat/network.hpp"
#include "text_util.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <iostream>
#include <mutex>
#include <optional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace paperboat {

namespace {

using json = nlohmann::json;
constexpr auto kQuick = std::chrono::seconds(20);

// sh -c <this> paperboat-check <path>... -- <entry>...: LaunchSpec::checks, then the entry
constexpr const char* kFolderCheck =
    "while [ \"$1\" != -- ]; do [ -e \"$1\" ] || [ -L \"$1\" ] || exit 86; shift; done; shift; : > /tmp/.paperboat-checked; exec \"$@\"";

using text::trim;

// A command as a person can read it and run it again: an argument a shell would split or change is quoted.
std::string written(const std::vector<std::string>& argv) {
  std::string out;
  for (const auto& a : argv) {
    if (!out.empty()) out += ' ';
    if (!a.empty() && a.find_first_of(" \t\n\"'$;&|<>()*?") == std::string::npos) {
      out += a;
      continue;
    }
    out += '\'';
    for (const char ch : a)
      if (ch == '\'') out += "'\\''";
      else out += ch;
    out += '\'';
  }
  return out;
}

std::string last_line(const std::string& text) {
  const std::string t = trim(text);
  const auto nl = t.rfind('\n');
  return nl == std::string::npos ? t : t.substr(nl + 1);
}

// docker's `ps` has no ExitCode, only its Status: "Exited (137) 5 seconds ago" -> 137; anything else -> none
std::optional<int> exited_with(const std::string& status) {
  static const std::regex re(R"(^Exited \((-?\d+)\))");
  std::smatch m;
  if (!std::regex_search(status, m, re)) return std::nullopt;
  try {
    return std::stoi(m[1].str());
  } catch (...) {
    return std::nullopt;
  }
}

// "12.5%" -> 12.5; "1.2GB / 4GB" -> bytes of the first; "--" -> -1
double percent(const std::string& s) {
  try {
    return std::stod(s);
  } catch (...) {
    return -1;
  }
}

long long bytes(const std::string& s) {
  std::istringstream in(s);
  double v = 0;
  std::string unit;
  if (!(in >> v)) return -1;
  in >> unit;
  if (const auto slash = unit.find('/'); slash != std::string::npos) unit.erase(slash);
  std::ranges::transform(unit, unit.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  double k = 1;
  if (unit.starts_with("ki")) k = 1024.0;
  else if (unit.starts_with("mi")) k = 1024.0 * 1024;
  else if (unit.starts_with("gi")) k = 1024.0 * 1024 * 1024;
  else if (unit.starts_with("k")) k = 1e3;
  else if (unit.starts_with("m")) k = 1e6;
  else if (unit.starts_with("g")) k = 1e9;
  return static_cast<long long>(v * k);
}

// Images and engines name a CPU "arm64"/"amd64"; docker's info says the kernel's ("aarch64", "x86_64")
std::string image_cpu(std::string a) {
  if (a == "aarch64") return "arm64";
  if (a == "x86_64") return "amd64";
  return a;
}

// What docker runs in on a Mac, when it can't say itself (its daemon isn't running): its context's socket, else what is
// installed. "" when nothing tells.
std::string docker_vm(const std::string& exe) {
#ifdef __APPLE__
  const auto r = ProcessRunner::run_sync({exe, "context", "inspect", "--format", "{{.Endpoints.docker.Host}}"}, {}, {}, kQuick);
  const std::string host = r.ok() ? r.stdout_text : "";
  if (host.find(".colima") != std::string::npos) return "Colima";
  if (host.find("/.docker/run/") != std::string::npos) return "Docker Desktop";
  if (!which("colima").empty()) return "Colima";
  std::error_code ec;
  if (fs::exists("/Applications/Docker.app", ec)) return "Docker Desktop";
#else
  (void)exe;
#endif
  return "";
}

// A field of --mount's, which reads them as CSV: one with a ',' or a '"' is quoted, its quotes doubled
std::string csv_field(std::string f) {
  if (f.find_first_of(",\"") == std::string::npos) return f;
  for (auto at = f.find('"'); at != std::string::npos; at = f.find('"', at + 2)) f.insert(at, 1, '"');
  return '"' + f + '"';
}

std::map<std::string, std::string> labels_of(const json& j) {
  std::map<std::string, std::string> out;
  if (j.is_object()) {
    for (const auto& [k, v] : j.items())
      if (v.is_string()) out[k] = v.get<std::string>();
  } else if (j.is_string()) {  // docker: "k=v,k=v"
    std::string s = j.get<std::string>();
    std::istringstream in(s);
    for (std::string kv; std::getline(in, kv, ',');)
      if (const auto eq = kv.find('='); eq != std::string::npos) out[kv.substr(0, eq)] = kv.substr(eq + 1);
  }
  return out;
}

class OciBackend final : public Backend {
 public:
  OciBackend(std::string engine, std::string exe, bool relay, bool machines, std::chrono::seconds start_time)
      : engine_(std::move(engine)), found_(std::move(exe)), relay_(relay), machines_(machines && engine_ == "podman"), start_time_(start_time) {}

  std::string name() const override { return engine_; }

  Availability probe() override {
    Availability a;
    if (exe().empty()) {
      a.detail = engine_ + " is not installed";
      return a;
    }
    auto r = ProcessRunner::run_sync({exe(), "info", "--format", "{{json .}}"}, {}, {}, kQuick);
    // Rootless podman racing another podman command that sets up its user namespace: gone a moment later.
    for (int i = 0; i < 4 && !r.ok() && r.stderr_text.find("pause process") != std::string::npos; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
      r = ProcessRunner::run_sync({exe(), "info", "--format", "{{json .}}"}, {}, {}, kQuick);
    }
    if (machines_) a.vm = "podman machine";
    else if (engine_ == "docker") a.vm = docker_vm(exe());  // refined below from its info when it answers
    if (!r.ok()) {  // here, but its daemon (docker) or machine (podman on a Mac) isn't running
      a.installed = true;
      a.detail = engine_ + " is installed but not running";
      a.reason = engine_ + " info failed: " + last_line(r.stderr_text.empty() ? r.stdout_text : r.stderr_text);
      if (r.timed_out) a.timed_out = true, a.reason = engine_ + " info timed out";
      return a;
    }
    try {
      const json info = json::parse(r.stdout_text);
      if (engine_ == "podman") {
        a.rootless = info["host"]["security"].value("rootless", false);
        a.selinux = info["host"]["security"].value("selinuxEnabled", false);
        a.detail = "podman " + info["version"].value("Version", std::string("?"));
        a.arch = image_cpu(info["host"].value("arch", std::string()));
      } else {
        for (const auto& opt : info.value("SecurityOptions", json::array())) {
          const std::string o = opt.get<std::string>();
          if (o.find("name=rootless") != std::string::npos) a.rootless = true;
          if (o.find("name=selinux") != std::string::npos) a.selinux = true;
        }
        a.detail = "docker " + info.value("ServerVersion", std::string("?"));
        a.arch = image_cpu(info.value("Architecture", std::string()));
        if (info.value("OperatingSystem", std::string()).find("Docker Desktop") != std::string::npos) a.vm = "Docker Desktop";
        else if (info.value("Name", std::string()).find("colima") != std::string::npos) a.vm = "Colima";
      }
      a.ok = true;
      selinux_ = a.selinux;
      rootless_ = a.rootless;
    } catch (const std::exception& e) {
      a.detail = engine_ + " info: " + e.what();
    }
    return a;
  }

  // podman on Linux has no daemon: it looks its helpers up on our PATH (docker's daemon and a Mac's machine look on
  // theirs). runc says a command missing inside the container the same way, and names the container process.
  std::string missing_program(const std::string& words) const override {
    static const std::regex re(R"re(exec: "([^"/]+)": executable file not found in \$PATH)re");
    std::smatch m;
    if (engine_ != "podman" || machines_ || words.find("container process") != std::string::npos || !std::regex_search(words, m, re)) return "";
    return m[1].str();
  }

  bool can_run(const Manifest& m) const override { return !m.image_ref.empty(); }

  bool has_image(const Manifest& m) override {
    return !m.image_ref.empty() && ProcessRunner::run_sync({exe(), "image", "inspect", m.image()}, {}, {}, kQuick).ok();
  }

  ProcessResult pull(const Manifest& m, ProcessOutputCallback progress) override {
    ProcessResult r;
    std::string err;
    r.exit_code = ProcessRunner::run_stream({exe(), "pull", m.image()}, {}, {}, [&](std::string_view stream, std::string_view line) {
      if (stream == "stderr") err.append(line).append("\n");
      if (progress) progress(stream, line);
    });
    r.stderr_text = err;
    return r;
  }

  std::vector<std::string> command(const LaunchSpec& spec) const override {
    const Manifest& m = *spec.manifest;
    std::vector<std::string> a = {exe(), "run", "-d", "--init", "--name", spec.name};
    for (const auto& [k, v] : spec.labels) a.insert(a.end(), {"--label", k + "=" + v});
    for (auto& f : isolation_flags(spec, engine_, selinux_, rootless_)) a.push_back(std::move(f));
    for (const auto& [k, v] : m.env) a.insert(a.end(), {"-e", k + "=" + v});
    a.insert(a.end(), {"-e", "PAPERBOAT_IPC=" + m.mounts.at("ipc"), "-e", "PAPERBOAT_MODE=" + spec.mode});
    if (spec.pbr) a.insert(a.end(), {"-e", "PAPERBOAT_PBR=" + m.mounts.at("ipc") + "/" + kPbrSocket});
    if (!spec.project.empty()) a.insert(a.end(), {"-e", "PAPERBOAT_PROJECT=" + m.mounts.at("project")});
    if (spec.readonly) a.insert(a.end(), {"-e", "PAPERBOAT_READONLY=1"});
    if (!spec.deps.empty()) a.insert(a.end(), {"-e", "PAPERBOAT_DEPS=" + m.mounts.at("deps")});
    if (!spec.source.empty()) a.insert(a.end(), {"-e", "PAPERBOAT_SOURCE=" + m.mounts.at("source")});
    if (spec.relayed) a.insert(a.end(), {"-e", "PAPERBOAT_TRANSPORTS=uds"});  // no shared memory across the VM
    if (!spec.precompile_request.empty() && !spec.deps.empty())
      a.insert(a.end(), {"-e", "PAPERBOAT_PRECOMPILE=" + m.mounts.at("deps") + "/" + spec.precompile_request});
    a.push_back(m.image());
    const std::map<std::string, std::string> vars = {{"ipc", m.mounts.at("ipc")}, {"project", m.mounts.at("project")}, {"deps", m.mounts.at("deps")}, {"work", m.mounts.at("work")}, {"lib", m.mounts.at("lib")}, {"lease", spec.name}};
    const auto argv = spec.mode == "exec" ? spec.command : expand(m.entry.at(spec.mode), vars);
    if (!spec.checks.empty()) {
      // The folder check (paperboat#1): each path is an argument, never shell text; a missing one (a folder the VM
      // doesn't share mounts empty) ends the container with kFolderNotShared before the runtime starts. Passed, it says
      // so in the container's /tmp (Manager waits for that before it removes a probe) and runs the entry in its place.
      a.insert(a.end(), {"sh", "-c", kFolderCheck, "paperboat-check"});
      a.insert(a.end(), spec.checks.begin(), spec.checks.end());
      a.emplace_back("--");
    }
    a.insert(a.end(), argv.begin(), argv.end());
    return a;
  }

  Instance start(const LaunchSpec& spec) override {
    if (spec.mode == "exec" && spec.command.empty()) throw std::runtime_error("exec mode needs a command");
    if (spec.mode != "exec" && !spec.manifest->entry.contains(spec.mode))
      throw std::runtime_error(spec.manifest->id() + " has no " + spec.mode + " entry");
    const auto run = command(spec);
    const auto r = ProcessRunner::run_sync(run, {}, {}, start_time_);
    if (!r.ok()) {
      ProcessRunner::run_sync({exe(), "rm", "-f", spec.name}, {}, {}, kQuick);  // a created-but-failed container
      const std::string failed = engine_ + " could not start " + spec.manifest->id() + ": ";
      if (!r.timed_out) throw std::runtime_error(failed + last_line(r.stderr_text.empty() ? r.stdout_text : r.stderr_text));
      // One that hangs has said nothing that tells why. The command names folders of this computer and the error is read
      // in apps, by a shared hub's guests too: it goes to the log only.
      const std::string waited = "it didn't answer in " + network::time_words(start_time_);
      std::cerr << "paperboatd: " << failed << waited << " to: " << written(run) << std::endl;
      throw std::runtime_error(failed + waited + ". paperboatd's log has the command.");
    }
    Instance i;
    i.backend = engine_;
    i.name = spec.name;
    i.state = "running";
    i.labels = spec.labels;
    return i;
  }

  bool stop(const std::string& name) override {
    // podman's rm takes the stop timeout (-t); docker's rm has no -t and refused the whole command, so the container
    // stayed (pb#657): on docker the same 2 s go to docker stop, then rm -f
    if (engine_ != "podman") ProcessRunner::run_sync({exe(), "stop", "-t", "2", name}, {}, {}, std::chrono::seconds(30));
    const auto r = ProcessRunner::run_sync(engine_ == "podman" ? std::vector<std::string>{exe(), "rm", "-f", "-t", "2", name}
                                                               : std::vector<std::string>{exe(), "rm", "-f", name},
                                           {}, {}, std::chrono::seconds(30));
    return r.ok() || r.stderr_text.find("no such container") != std::string::npos ||
           r.stderr_text.find("No such container") != std::string::npos;
  }

  std::optional<std::vector<Instance>> list() override {
    std::vector<Instance> out;
    const auto r = ProcessRunner::run_sync(
        {exe(), "ps", "-a", "--filter", "label=paperboat.daemon", "--format", engine_ == "podman" ? "json" : "{{json .}}"},
        {}, {}, kQuick);
    if (!r.ok()) return std::nullopt;
    std::vector<json> rows;
    try {
      if (engine_ == "podman") {
        for (auto& row : json::parse(r.stdout_text)) rows.push_back(row);
      } else {
        std::istringstream in(r.stdout_text);
        for (std::string line; std::getline(in, line);)
          if (!trim(line).empty()) rows.push_back(json::parse(line));
      }
    } catch (...) {
      return std::nullopt;
    }
    for (const auto& row : rows) {
      Instance i;
      i.backend = engine_;
      const auto& names = row["Names"];
      i.name = names.is_array() && !names.empty() ? names[0].get<std::string>() : names.is_string() ? names.get<std::string>()
                                                                                                    : "";
      std::string state = row.value("State", std::string("unknown"));
      std::ranges::transform(state, state.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      i.state = state;
      if (row.contains("ExitCode") && row["ExitCode"].is_number()) i.exit_code = row["ExitCode"].get<int>();
      else if (const auto code = exited_with(row.value("Status", std::string()))) i.exit_code = *code;  // docker's (pb#627)
      if (row.contains("Pid") && row["Pid"].is_number()) i.pid = row["Pid"].get<int>();
      i.labels = labels_of(row["Labels"]);
      if (!i.name.empty()) out.push_back(std::move(i));
    }
    return out;
  }

  Stats stats(const std::string& name) override {
    Stats s;
    const auto r = ProcessRunner::run_sync(
        {exe(), "stats", "--no-stream", "--format", engine_ == "podman" ? "json" : "{{json .}}", name}, {}, {}, kQuick);
    if (!r.ok()) return s;
    try {
      json row = json::parse(trim(r.stdout_text));
      if (row.is_array()) row = row.empty() ? json::object() : row[0];
      s.cpu_percent = percent(row.value("cpu_percent", row.value("CPUPerc", std::string("-1"))));
      s.memory_bytes = bytes(row.value("mem_usage", row.value("MemUsage", std::string(""))));
      const auto pids = row.value("pids", row.value("PIDs", std::string("-1")));
      s.pids = std::atoll(pids.c_str());
    } catch (...) {
    }
    return s;
  }

  std::function<void()> waiter(const std::string& name) override {
    std::vector<std::string> argv = {exe(), "wait"};
    // podman looks every 250 ms unless told; docker is told of the end
    if (engine_ == "podman") argv.insert(argv.end(), {"--interval", "50ms"});
    argv.push_back(name);
    return [argv] { ProcessRunner::run_sync(argv); };
  }

  std::string logs(const std::string& name, int tail) override {
    const auto r = ProcessRunner::run_sync({exe(), "logs", "--tail", std::to_string(tail), name}, {}, {}, kQuick);
    return r.stdout_text + r.stderr_text;
  }

  bool signal(const std::string& name, int sig) override {
    // --init: the container's PID 1 is podman's init, which forwards the signal to the runtime
    const auto r = ProcessRunner::run_sync({exe(), "kill", "--signal", std::to_string(sig), name}, {}, {}, kQuick);
    if (!r.ok())
      std::cerr << "paperboatd: " << engine_ << " kill " << name << " failed: "
                << (r.timed_out ? "timed out" : last_line(r.stderr_text.empty() ? r.stdout_text : r.stderr_text)) << std::endl;
    return r.ok();
  }

  std::vector<std::string> remove_command(const Instance& i) const override {
    if (engine_ != "podman") return {exe(), "rm", "-f", i.name};  // docker's rm has no -t (pb#657)
    return {exe(), "rm", "-f", "-t", "1", i.name};
  }

  bool relays() const override { return relay_; }

  std::string image_arch(const Manifest& m) override {
    if (m.image_ref.empty()) return "";
    const auto r = ProcessRunner::run_sync({exe(), "image", "inspect", "--format", "{{.Architecture}}", m.image()}, {}, {}, kQuick);
    return r.ok() ? image_cpu(trim(r.stdout_text)) : "";
  }

  std::optional<Machine> machine() override {
    if (!machines_ || exe().empty()) return std::nullopt;
    const auto r = ProcessRunner::run_sync({exe(), "machine", "list", "--format", "json"}, {}, {}, kQuick);
    if (!r.ok()) return std::nullopt;
    try {
      const json all = json::parse(r.stdout_text);
      if (!all.is_array() || all.empty()) return Machine{};  // none made yet
      json pick = all[0];
      for (const auto& x : all)
        if (x.value("Default", false)) pick = x;
      // a machine still starting isn't running: its start may yet fail, or hang (a SIGKILL at the timeout can leave
      // podman's Starting set for good)
      return Machine{pick.value("Name", std::string()), pick.value("Running", false), pick.value("LastUp", std::string())};
    } catch (...) {
      return std::nullopt;
    }
  }

  std::string start_machine(const std::string& name) override {
    // at the timeout SIGTERM first, so podman can undo its start (a SIGKILL leaves the machine marked Starting)
    const auto r = ProcessRunner::run_sync({exe(), "machine", "start", name}, {}, {}, std::chrono::seconds(180), SIGTERM);
    if (r.ok()) return "";
    if (r.timed_out) return "podman machine start " + name + " timed out";
    const std::string why = last_line(r.stderr_text.empty() ? r.stdout_text : r.stderr_text);
    return why.empty() ? "podman machine start failed with code " + std::to_string(r.exit_code) : why;
  }

  std::string stop_machine(const std::string& name) override {
    const auto r = ProcessRunner::run_sync({exe(), "machine", "stop", name}, {}, {}, std::chrono::seconds(60));
    return r.ok() ? "" : last_line(r.stderr_text.empty() ? r.stdout_text : r.stderr_text);
  }

  std::string init_machine(ProcessOutputCallback progress) override {
    if (!machines_) return "podman has no machines here";
    std::string err;
    const int code = ProcessRunner::run_stream({exe(), "machine", "init"}, {}, {}, [&](std::string_view stream, std::string_view line) {
      if (stream == "stderr" && !trim(std::string(line)).empty()) err.assign(line);
      if (progress) progress(stream, line);
    });
    return code == 0 ? "" : err.empty() ? "podman machine init failed with code " + std::to_string(code)
                                        : err;
  }

  std::string machine_boot_id(const std::string& name) override {
    if (!machines_) return "";
    const auto r = ProcessRunner::run_sync({exe(), "machine", "ssh", name, "cat", "/proc/sys/kernel/random/boot_id"}, {}, {}, kQuick);
    const std::string id = r.ok() ? trim(r.stdout_text) : "";
    return id.size() == 36 && id.find_first_not_of("0123456789abcdef-") == std::string::npos ? id : "";
  }

  std::optional<int> others_running(const std::string& own, const std::string& machine) override {
    // -a --external: a `podman build` shows only there (state "storage"); exited and created ones hold no work
    std::vector<std::vector<std::string>> asks = {{exe(), "ps", "-a", "--format", engine_ == "podman" ? "json" : "{{json .}}"}};
    if (engine_ == "podman") {
      asks[0].insert(asks[0].begin() + 3, "--external");
      // the rootful store of this machine: its own connection, "<machine>-root", when podman lists one. Never another
      // machine's: a stopped one can't answer, and this one would never be stopped
      const auto c = ProcessRunner::run_sync({exe(), "system", "connection", "list", "--format", "json"}, {}, {}, kQuick);
      if (!c.ok()) return std::nullopt;
      try {
        for (const auto& conn : json::parse(c.stdout_text))
          if (const std::string n = conn.value("Name", std::string()); n == machine + "-root")
            asks.push_back({exe(), "--connection", n, "ps", "-a", "--external", "--format", "json"});
      } catch (...) {
        return std::nullopt;
      }
    }
    int others = 0;
    for (const auto& argv : asks) {
      const auto r = ProcessRunner::run_sync(argv, {}, {}, kQuick);
      if (!r.ok()) return std::nullopt;  // in doubt: it isn't stopped
      try {
        std::vector<json> rows;
        if (engine_ == "podman") {
          for (auto& row : json::parse(r.stdout_text)) rows.push_back(row);
        } else {
          std::istringstream in(r.stdout_text);
          for (std::string line; std::getline(in, line);)
            if (!trim(line).empty()) rows.push_back(json::parse(line));
        }
        for (const auto& row : rows) {
          std::string state = row.value("State", std::string("unknown"));
          std::ranges::transform(state, state.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
          if (state == "exited" || state == "created" || state == "stopped" || state == "configured") continue;
          const auto labels = labels_of(row.contains("Labels") ? row["Labels"] : json());
          const auto it = labels.find("paperboat.daemon");
          if (it == labels.end() || it->second != own) ++others;  // another paperboatd's counts too
        }
      } catch (...) {
        return std::nullopt;
      }
    }
    return others;
  }

  std::vector<std::string> machine_shares() override {
    if (!machines_) return {};
    const auto r = ProcessRunner::run_sync({exe(), "machine", "init", "--help"}, {}, {}, kQuick);
    static const std::regex re(R"(--volume[^\n]*\(default \[([^\]]*)\]\))");
    std::smatch m;
    if (!r.ok() || !std::regex_search(r.stdout_text, m, re)) return {};
    std::vector<std::string> out;
    std::istringstream in(m[1].str());
    for (std::string v; std::getline(in, v, ',');)
      if (!trim(v).empty()) out.push_back(trim(v));
    return out;
  }

  std::optional<int> cancel(const Instance& i, const std::string& work, const std::vector<std::string>& keep) override {
    // One exec in the container (its processes are in the VM on a Mac): SIGTERM to every process working in `work`,
    // but init (1), the runtime (init's oldest child), its own named in `keep` (by comm), and what `exec` started
    // (parent 0: the relays, this script)
    static const char* kCancel =
        "my ($w, @keep) = @ARGV; my %keep = map { $_ => 1 } @keep; my (%ppid, %start);"
        "opendir(my $d, '/proc') or exit 1;"
        "for my $p (grep { /^\\d+$/ } readdir $d) {"
        " open(my $s, '<', \"/proc/$p/stat\") or next; my $t = <$s> // next; $t =~ s/^.*\\) //;"
        " my @f = split / /, $t; $ppid{$p} = $f[1]; $start{$p} = $f[19] }"
        "my ($rt) = sort { $start{$a} <=> $start{$b} } grep { $ppid{$_} == 1 } keys %ppid; my $n = 0;"
        "for my $p (keys %ppid) {"
        " next if $p == 1 || $p == $$ || $ppid{$p} == 0 || (defined $rt && $p == $rt);"
        " my $c = readlink(\"/proc/$p/cwd\") // next; next unless $c eq $w || index($c, \"$w/\") == 0;"
        " if (open(my $n, '<', \"/proc/$p/comm\")) { my $m = <$n> // ''; chomp $m; next if $keep{$m} }"
        " $n += kill('TERM', $p) }"
        "print \"$n\\n\";";
    std::vector<std::string> argv = {"perl", "-e", kCancel, work};
    argv.insert(argv.end(), keep.begin(), keep.end());
    const auto r = ProcessRunner::run_sync(exec_command(i.name, argv), {}, {}, kQuick);
    if (!r.ok()) return std::nullopt;
    try {
      return std::stoi(trim(r.stdout_text));
    } catch (...) {
      return std::nullopt;
    }
  }

  std::vector<std::string> exec_command(const std::string& instance, const std::vector<std::string>& argv) const override {
    std::vector<std::string> a = {exe(), "exec", "-i", instance};
    a.insert(a.end(), argv.begin(), argv.end());
    return a;
  }

 private:
  // The engine's program: the one given, else found on PATH, looked for until it is there (one installed while
  // paperboatd runs, #692). Empty: it isn't.
  std::string exe() const {
    std::lock_guard lock(found_mutex_);
    if (found_.empty()) found_ = which(engine_);
    return found_;
  }

  std::string engine_;
  mutable std::string found_;
  mutable std::mutex found_mutex_;
  bool relay_ = false;
  bool machines_ = false;
  std::chrono::seconds start_time_;
  bool selinux_ = false;
  bool rootless_ = false;
};

}  // namespace

std::vector<std::string> isolation_flags(const LaunchSpec& spec, const std::string& engine, bool selinux, bool rootless) {
  const Manifest& m = *spec.manifest;
  const Policy& p = spec.policy;
  std::vector<std::string> a;
  if (!p.network) a.emplace_back("--network=none");
  a.insert(a.end(), {"--read-only", "--tmpfs", "/tmp:rw,size=512m,mode=1777", "--cap-drop=all",
                     "--security-opt", "no-new-privileges"});
  a.insert(a.end(), {"--pids-limit", std::to_string(m.limits.pids > 0 ? m.limits.pids : 512)});
  if (!m.limits.memory.empty()) a.insert(a.end(), {"--memory", m.limits.memory});
  if (m.limits.cpus > 0) {
    std::ostringstream c;
    c << m.limits.cpus;
    a.insert(a.end(), {"--cpus", c.str()});
  }
  // the least weight: nice only orders the processes of one container. Stopped, it has nothing to end well
  if (spec.background) a.insert(a.end(), {"--cpu-shares", "2", "--stop-signal", "KILL"});
  if (engine == "podman") {
    // keep-id has crun mount as a subuid, which a FUSE mount without allow_other refuses ("cannot stat
    // self/fd/N: Permission denied"); podman's own mapping runs as the user too, as container root.
    if (!spec.project_on_fuse) a.emplace_back("--userns=keep-id");
  } else if (rootless) {
    // Rootless docker: its container root is the user on the host, and any other id one of the user's subordinate ids,
    // so --user uid:gid would write the project, work and package folders as a number that isn't the user (and couldn't
    // write them at all). Root in the container, with no capabilities and no new privileges, is the user's own files'
    // owner. Named, not left to the image: an image with its own USER would run as a subordinate id too.
    a.insert(a.end(), {"--user", "0:0"});
  } else {
#ifndef _WIN32
    a.insert(a.end(), {"--user", std::to_string(getuid()) + ":" + std::to_string(getgid())});
#endif
  }
  // SELinux: the daemon's own folders are relabelled (:Z, private to this container); a user's project
  // never is, so a project mount turns labelling off for this container (as Squero MX#73 found).
  const bool user_files = !spec.project.empty() || !spec.source.empty();  // a source folder is the user's too
  if (selinux && user_files) a.insert(a.end(), {"--security-opt", "label=disable"});
  const bool relabel = selinux && !user_files;
  // A host folder at `at`: -v, but for a path with a ':' in it (a drive's aside), which -v would split there (pb#204),
  // --mount. z: SELinux's label for every container that mounts it, Z: for this one alone.
  const auto mount = [&a](const fs::path& host, const std::string& at, bool ro, char label = 0) {
    const std::string from = host.string();
    if (host.relative_path().string().find(':') == std::string::npos)
      a.insert(a.end(), {"-v", from + ":" + at + (ro ? ":ro" : ":rw") + (label ? std::string(",") + label : "")});
    else
      a.insert(a.end(), {"--mount", "type=bind," + csv_field("src=" + from) + "," + csv_field("dst=" + at) + (ro ? ",ro" : "") +
                                        (label ? std::string(",relabel=") + (label == 'z' ? "shared" : "private") : "")});
  };
  const char z = relabel ? 'z' : 0, big_z = relabel ? 'Z' : 0;
  if (!spec.project.empty()) mount(spec.project, m.mounts.at("project"), !p.writable_project);
  // a hub's own metadata folder in a writable project (.paperboat): read-only over it, so the runtime can't change,
  // remove or rename it (a mount point can't be). A read-only project holds them already.
  if (!spec.project.empty() && p.writable_project)
    for (const auto& r : spec.readonly_paths) mount(spec.project / r, m.mounts.at("project") + "/" + r, true);
  // The deps volume is the project's, shared by every instance of the runtime for it: ":z" too. ":Z" relabels
  // it for the newest instance alone, and the one already running loses its packages (pb#168).
  if (!spec.deps.empty()) mount(spec.deps, m.mounts.at("deps"), false, z);
  // every project's packages, or the folder's: a read-only lease (always with a project, so never relabelled) reads them only
  if (!spec.shared_deps.empty()) mount(spec.shared_deps, m.mounts.at("shared_deps"), true);
  // the user's packages (pb#257), shared by every instance of the runtime: read-only, ":z" as the deps volume
  if (!spec.user.empty()) mount(spec.user, m.mounts.at("user"), true, z);
  // a part of a package volume kept apart for this system (a Python venv on a Mac: venv-linux, paperboat#1), over it
  for (const auto& o : spec.overlays) mount(o.host, o.container, o.readonly, z);
  // a folder a user-scope lease installs from (paperboat#259): the user's, read-only, never relabelled
  if (!spec.source.empty()) mount(spec.source, m.mounts.at("source"), true);
  if (!spec.work.empty()) mount(spec.work, m.mounts.at("work"), false, big_z);
  if (!spec.ipc.empty() && spec.relayed) {
    // The exec transport: the ipc folder is the container's own, in the VM, for the runtime's socket and its files
    // (Julia's `cell`), owned by the user the runtime runs as. podman: U, its own option, chowns it to the container's
    // user (it refuses uid=). docker: root in a rootless docker's container (the user outside), else the user.
    std::string ids = "U";
#ifndef _WIN32
    if (engine != "podman") ids = rootless ? "uid=0,gid=0" : "uid=" + std::to_string(getuid()) + ",gid=" + std::to_string(getgid());
#else
    if (engine != "podman") ids = "uid=0,gid=0";
#endif
    a.insert(a.end(), {"--tmpfs", m.mounts.at("ipc") + ":rw,size=16m,mode=0700," + ids});
  } else if (!spec.ipc.empty()) {
    mount(spec.ipc, m.mounts.at("ipc"), false, big_z);
  }
  // The library is the daemon's copy, shared by every instance of the runtime: ":z", not ":Z".
  if (!spec.lib.empty()) mount(spec.lib, m.mounts.at("lib"), true, z);
  for (const auto& d : p.devices) a.insert(a.end(), {"--device", d});
  if (p.gpu) {
    if (engine == "podman") a.insert(a.end(), {"--device", "nvidia.com/gpu=all"});
    else a.insert(a.end(), {"--gpus", "all"});
  }
  if (p.ipc_host) a.emplace_back("--ipc=host");
  // A read-only project: the mount above is :ro (writable_project is refused with it), and writes go to
  // the lease's work folder, the working directory (natively it always is).
  if (spec.readonly && !spec.work.empty()) a.insert(a.end(), {"--workdir", m.mounts.at("work")});
  return a;
}

std::unique_ptr<Backend> make_oci_backend(const std::string& engine, const std::string& exe, bool relay, bool machines,
                                          std::chrono::seconds start_time) {
  return std::make_unique<OciBackend>(engine, exe, relay, machines, start_time);
}

bool vm_host() {
#if defined(__APPLE__) || defined(_WIN32)
  return true;
#else
  return false;
#endif
}

bool exec_transport(const std::string& system) {
  const char* given = std::getenv("PAPERBOAT_RUNTIME_TRANSPORT");
  if (given && std::string(given) == "exec") return true;
  if (given && std::string(given) == "mount") return false;
  return system == "macos";
}

std::string which(const std::string& program) {
  if (program.empty()) return {};
  if (program.find('/') != std::string::npos) return fs::exists(program) ? program : "";
  const char* path = std::getenv("PATH");
  if (!path) return {};
  std::istringstream in(path);
#ifdef _WIN32
  const char sep = ';';
  const std::vector<std::string> exts = {".exe", ".cmd", ".bat", ""};
#else
  const char sep = ':';
  const std::vector<std::string> exts = {""};
#endif
  for (std::string dir; std::getline(in, dir, sep);) {
    if (dir.empty()) continue;
    for (const auto& ext : exts) {
      const fs::path p = fs::path(dir) / (program + ext);
      std::error_code ec;
      if (fs::is_regular_file(p, ec)) return p.string();
    }
  }
  return {};
}

nlohmann::json to_json(const Instance& i) {
  return {{"backend", i.backend}, {"name", i.name}, {"state", i.state}, {"exit_code", i.exit_code}, {"pid", i.pid}, {"labels", i.labels}};
}

nlohmann::json to_json(const Stats& s) {
  return {{"cpu_percent", s.cpu_percent}, {"memory_bytes", s.memory_bytes}, {"pids", s.pids}};
}

}  // namespace paperboat
