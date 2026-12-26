#pragma once

// Where a runtime runs. Backends are plugins behind one interface: podman and docker (one OCI CLI
// backend, two engines) and native (a process on the host). A remote host or Kubernetes is another
// implementation, and callers do not change.

#include "paperboat/manifest.hpp"
#include "paperboat/policy.hpp"
#include "paperboat/process.hpp"

#include <nlohmann/json.hpp>

#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace paperboat {

struct Availability {
  bool ok = false;
  std::string detail;   // why not, or the engine's version
  bool rootless = false;
  bool selinux = false;
  bool installed = false;  // not ok, yet its program is here: an engine whose daemon or VM isn't running
  std::string reason;      // what the probe said, for paperboatd's log ("" when detail says it all)
  // What the engine runs in on this host, for what a user is told to do: "podman machine", "Colima", "Docker Desktop";
  // "" when it runs on the host itself (Linux) or can't be told
  std::string vm;
  std::string arch;        // the engine's CPU, as images name it ("arm64", "amd64"); "" when unknown
  bool timed_out = false;  // the probe got no answer in time (a machine that hangs): not asked again for a while
};

// A VM engine's machine (podman machine on a Mac, paperboat#1): what paperboatd starts, offers to make and stops.
struct Machine {
  std::string name;        // "podman-machine-default"
  bool running = false;
  std::string started;     // podman's LastUp, shown only: podman writes it when the machine stops, not when it starts
};

// The exit code of a container whose folder check failed (LaunchSpec::checks): a folder of the user's that the engine's
// VM doesn't share, so the container would see it empty.
constexpr int kFolderNotShared = 86;

// A lease's socket to the pbr service, in its ipc folder (docs/pbr/api.md 1.1).
inline constexpr const char* kPbrSocket = "pbr.sock";

// Everything a backend needs to start one runtime instance.
struct LaunchSpec {
  const Manifest* manifest = nullptr;
  std::string mode;                     // a mode the manifest has
  std::vector<std::string> command;     // exec mode: the command to run
  std::string name;                     // the instance name: pb-<runtime>-<ver>-<projecthash>-<n>
  fs::path project, deps, work, ipc;    // host folders (project may be empty)
  fs::path shared_deps;                 // a read-only lease: the shared runtime's volume, else its folder's, read-only behind deps
  fs::path user;                        // the runtime's user volume, read-only (pb#257); empty: none, or it is deps
  fs::path source;                      // a user-scope lease's folder to install from, read-only (paperboat#259); empty: none
  fs::path lib;                         // the runtime library (empty: none)
  Policy policy;
  bool readonly = false;                // the project can't be written (pb#85): :ro, or a sandbox natively
  std::vector<std::string> readonly_paths;  // in a writable project, relative to it: each mounted :ro over it (they exist)
  bool project_on_fuse = false;         // rclone, sshfs, gvfs…: podman can't mount it under --userns=keep-id
  // The exec transport (paperboat#1, exec_relay.hpp): the ipc folder is a tmpfs in the container, not the host's `ipc`,
  // and the runtime offers its socket alone (PAPERBOAT_TRANSPORTS=uds): paperboatd relays it through `exec`.
  bool relayed = false;
  bool pbr = false;                     // the lease has a socket to the pbr service, <ipc>/pbr.sock ($PAPERBOAT_PBR)
  // Folders mounted over a part of a package volume (host, container): a container on a host of another system gets
  // `<name>-linux` where the host keeps its own (a Python venv on a Mac, paperboat#1; the manifest's [deps] per_system).
  struct Overlay {
    fs::path host;          // <state>/deps-linux/…: beside the volume, never in it
    std::string container;
    bool readonly = false;
    fs::path own;           // the host's own one it stands for (the Mac's venv, in the volume)
  };
  std::vector<Overlay> overlays;
  // The folder check (paperboat#1): paths in the container that must exist (or be a link) before the entry runs, one per
  // folder of the user's the lease mounts; the container exits 86 when one is missing (a folder its VM doesn't share).
  std::vector<std::string> checks;
  // paperboatd's own work (a runtime's image, paperboat#661): the same sandbox and limits, the CPU only when nobody else
  // wants it
  bool background = false;
  // A session or a station of a runtime with an image of its own ([precompile]): the file in the deps volume where it
  // asks for one when it found none that loads ($PAPERBOAT_PRECOMPILE). "": it asks nobody.
  std::string precompile_request;
  std::map<std::string, std::string> labels;
  fs::path log;                         // native: where output goes
};

struct Instance {
  std::string backend, name;
  std::string state;                    // running | exited | created | unknown
  int exit_code = -1;
  int pid = -1;                         // native: the process group leader
  std::map<std::string, std::string> labels;
};

struct Stats {
  double cpu_percent = -1;              // -1: unavailable
  long long memory_bytes = -1;
  long long pids = -1;
};

// The engine didn't find a program it needs on paperboatd's PATH, which is that of whatever first started paperboatd
// (pb#388). what() is the sentence the user reads (the catalogue's paperboat.msg.not-on-path); `detail` the engine's words.
struct NotOnPath : std::runtime_error {
  NotOnPath(const std::string& program_, std::string detail_)
      : std::runtime_error("paperboatd didn't find " + program_ + " on its PATH: run `paperboat daemon stop`, then try again"),
        program(program_),
        detail(std::move(detail_)) {}
  std::string program, detail;
};

class Backend {
 public:
  virtual ~Backend() = default;
  virtual std::string name() const = 0;           // podman | docker | native
  virtual Availability probe() = 0;
  virtual bool can_run(const Manifest& m) const = 0;
  virtual bool has_image(const Manifest& m) = 0;  // native: true when `requires` is on PATH
  // The version that runs the manifest here when it isn't the manifest's own (native: the host's interpreter, as
  // `<requires> --version` says it); "" for an image, or when it can't be read.
  virtual std::string host_version(const Manifest&) { return ""; }
  virtual ProcessResult pull(const Manifest& m, ProcessOutputCallback progress = nullptr) = 0;
  // The exact command start() runs: shown by the Launcher, asserted by tests.
  virtual std::vector<std::string> command(const LaunchSpec& spec) const = 0;
  virtual Instance start(const LaunchSpec& spec) = 0;  // throws std::runtime_error
  virtual bool stop(const std::string& name) = 0;      // stop and remove; true if gone
  // every instance with a paperboat.daemon label; nullopt when the backend could not say (podman ps failed or timed out)
  virtual std::optional<std::vector<Instance>> list() = 0;
  virtual Stats stats(const std::string& name) = 0;
  virtual std::string logs(const std::string& name, int tail = 200) = 0;
  // Deliver a signal to the runtime process (SIGINT interrupts a session's running cell).
  virtual bool signal(const std::string& name, int sig) = 0;
  // What blocks until the instance ends, so that an exec runtime's end is seen at once and not only by the next list().
  // Run on a thread of its own, which may outlive the backend: it holds all it needs. {} when there is none.
  virtual std::function<void()> waiter(const std::string& /*instance*/) { return {}; }
  // The command a cleaner runs to remove an instance after the daemon is gone.
  virtual std::vector<std::string> remove_command(const Instance& i) const = 0;
  // The exec transport: whether a session's or a station's socket is reached through `exec` (LaunchSpec::relayed).
  virtual bool relays() const { return false; }
  // What runs `argv` in the instance with its stdin attached (`podman exec -i <name> argv…`); {} when it can't.
  virtual std::vector<std::string> exec_command(const std::string& /*instance*/, const std::vector<std::string>& /*argv*/) const {
    return {};
  }
  // runtime.cancel (paperboat#1): SIGTERM to what the runtime started for a run, the processes whose working folder is
  // `work` (as the instance sees it) or one in it: never the runtime itself, a container's init or a relay. How many
  // were sent it; nullopt when the backend can't say.
  // `keep`: names of the runtime's own processes, never stopped (Manifest::cancel_keep).
  virtual std::optional<int> cancel(const Instance& /*instance*/, const std::string& /*work*/,
                                    const std::vector<std::string>& /*keep*/) {
    return std::nullopt;
  }
  // The image's CPU as the engine has it ("amd64"); "" when unknown. Compared with Availability::arch: emulated or not.
  virtual std::string image_arch(const Manifest&) { return ""; }
  // The program that `words`, a failure of this engine, say it didn't find on this process's PATH ("pasta"); "" else.
  virtual std::string missing_program(const std::string& /*words*/) const { return ""; }

  // Machines (paperboat#1): an engine that runs in a VM of its own that paperboatd may start (podman machine on a Mac).
  // nullopt: this engine has none to manage here (docker, podman on Linux) or the program isn't there; a Machine with
  // no name: it has none yet.
  virtual std::optional<Machine> machine() { return std::nullopt; }
  // "" when it started (or was running), else the engine's error, its last line.
  virtual std::string start_machine(const std::string& /*name*/) { return "not supported"; }
  virtual std::string stop_machine(const std::string& /*name*/) { return "not supported"; }
  // Make one (podman machine init): its download's progress to `progress`. "" when made, else the error.
  virtual std::string init_machine(ProcessOutputCallback /*progress*/) { return "not supported"; }
  // The running machine's boot id (/proc/sys/kernel/random/boot_id in the VM): a new one after every boot, however the
  // machine went down. "" when it can't be read.
  virtual std::string machine_boot_id(const std::string& /*name*/) { return ""; }
  // What runs in the engine that isn't this paperboatd's (its paperboat.daemon label `own`): running, paused or being
  // built containers, in every store the machine `machine` has (its rootful one too, never another machine's). nullopt
  // when it can't say.
  virtual std::optional<int> others_running(const std::string& /*own*/, const std::string& /*machine*/) { return std::nullopt; }
  // The folders a new machine shares by default ("/Users:/Users", …), as `podman machine init` has them; {} unknown.
  virtual std::vector<std::string> machine_shares() { return {}; }
};

// Whether this host's engines run in a VM (macOS, Windows): podman has machines there.
bool vm_host();
// engine = "podman" or "docker"; exe = its path ("" = found on PATH); relay: the exec transport (LaunchSpec::relayed);
// machines: podman's machines are managed (Backend::machine), as on a Mac or Windows, where podman runs in one.
// start_time: how long the engine's `run` is waited for.
std::unique_ptr<Backend> make_oci_backend(const std::string& engine, const std::string& exe = "", bool relay = false,
                                          bool machines = vm_host(),
                                          std::chrono::seconds start_time = std::chrono::seconds(120));
// Whether paperboatd's OCI engines use the exec transport: PAPERBOAT_RUNTIME_TRANSPORT ("exec" or "mount") when it is
// set, else on a Mac, whose engines run in a VM that a socket in a shared folder doesn't cross ("macos": this_system()).
bool exec_transport(const std::string& system);
// state = where native instances keep their pid records.
std::unique_ptr<Backend> make_native_backend(const fs::path& state);

// The isolation flags a spec turns into for an OCI engine (also in the run record). rootless: the engine runs as the
// user (Availability::rootless), so its container root is the user on the host.
std::vector<std::string> isolation_flags(const LaunchSpec& spec, const std::string& engine, bool selinux, bool rootless = false);

std::string which(const std::string& program);  // "" when not on PATH

nlohmann::json to_json(const Instance& i);
nlohmann::json to_json(const Stats& s);

}  // namespace paperboat
