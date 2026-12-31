#pragma once

// The daemon's core, without sockets: leases over runtime instances. A lease is ref-counted by the
// clients that hold it; a station-mode instance whose last holder leaves stays warm for the idle
// timeout and is reused by the next acquire with the same key; session and exec instances stop when
// released. Instances carry the daemon's identity as a label, and a daemon that finds instances of a
// daemon that is gone removes them (reap). Thread-safe: every public call takes the manager's lock,
// except that starting or pulling an image happens outside it.

#include "paperboat/backend.hpp"
#include "paperboat/catalog.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/policy.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace paperboat {

class ExecRelay;

using Event = nlohmann::json;  // {"event": "runtime.started", ...}
using EventSink = std::function<void(const Event&)>;

// No backend can run a runtime: what() is one sentence a user can act on, "julia 1.11.9 can't run here, as there is no
// podman, docker or julia: install podman (podman.io) or julia 1.11.9" (the catalogue's paperboat.msg.no-backend, its
// {why} why()). Each backend's own reason is in `detail`, for paperboatd's log.
struct NoBackend : std::runtime_error {
  NoBackend(std::string runtime_, std::string state_, std::string fix_, std::string detail_);
  std::string runtime;  // "julia 1.11.9"
  std::string state;    // "docker is installed but not running and there is no podman or julia"
  std::string fix;      // "start docker, or install podman (podman.io) or julia 1.11.9"; "" when there is nothing to do
  std::string detail;   // "podman: podman is not installed; docker: docker info failed: …; native: julia is not on PATH"
  std::string why() const { return state + (fix.empty() ? "" : ": " + fix); }
};

// The system paperboatd runs on: "macos", "linux" or "windows" (ManagerOptions::system).
std::string this_system();

struct AcquireRequest {
  std::string runtime;                  // "julia@1.11"
  std::string mode = "station";
  std::vector<std::string> command;     // exec mode only
  fs::path project;                     // optional; mounted read-only unless policy says otherwise
  fs::path work;                        // optional; default: the lease's own work folder
  Policy policy;
  // A read-only project (an example, pb#85), enforced on every backend: the container's mount, or a
  // sandbox around the native process (Landlock, sandbox-exec); a backend that can't is passed over.
  // Not with policy.writable_project. The runtime's working directory is the lease's work folder.
  bool readonly = false;
  // Paths in the project, relative to it, that the runtime can't write even when the project is writable
  // (policy.writable_project): a hub's own metadata folder in it, as `.paperboat/`. In a container each one that
  // exists is mounted read-only over the read-write project; natively nothing keeps them (no sandbox). One that is
  // missing is passed over; one that leaves the project or is (or lies under) a symbolic link is refused.
  std::vector<std::string> readonly_paths;
  // "user" (pb#257): the runtime's user volume as its deps, writable: what installs a package once for every folder.
  // Exec only, with no project. "": a project's volume (or none), with the user volume read-only beside it.
  std::string scope;
  // A user-scope lease only: a folder to install from (a package made from the user's files, paperboat#259), read-only at
  // mounts.source, $PAPERBOAT_SOURCE.
  fs::path source;
  // A station's runtime that nobody else gets, and that ends with its release (pb#917): a warm one, or one that others
  // use, keeps the station's modules as it first read them.
  bool own = false;
  std::string backend;                  // "" = the manager's preference
  std::string owner;                    // "simplicial", "articula", "cli": shown in ps
  bool allow_unpinned = false;
  // paperboatd's own, never a client's (paperboat#661): the package volume to build the runtime's precompiled image in.
  // An exec, user-scope lease of a named backend, which is up already: nothing is started or pulled for it.
  fs::path precompile;
};

struct Lease {
  std::string id, key, runtime, mode, owner, backend;
  std::shared_ptr<const Manifest> manifest;  // as it was started: its runtime.toml may change or go meanwhile
  fs::path dir, project, work, deps, ipc;
  fs::path user;  // the runtime's user volume, read at mounts.user (none for a [deps] shared runtime: its deps is it)
  Policy policy;
  bool readonly = false;
  bool own = false;  // never reused, and stopped by its release
  std::vector<std::string> readonly_paths;  // those kept read-only, relative to the project (a container's only)
  Instance instance;
  std::set<int> holders;                // client ids
  std::chrono::steady_clock::time_point started, idle_since;
  std::string digest;
  // What fixes the image's content: "digest" (pulled by its pinned sha256), "unpinned" (allowed), "native". A
  // manifest's signer is checked in CI when its digest is pinned (scripts/check_runtime_signers.py), never here
  std::string verified;
  std::vector<std::string> isolation;   // the flags in effect
  std::string state = "starting";       // starting | running | idle | exited | failed
  std::string error;
  std::string last_log;                 // the tail of its output once it has ended
  // The exec transport (exec_relay.hpp): the ipc folder in the container, which only `exec` reaches ("": a shared
  // folder, `ipc`), and the relay listening at <ipc>/runtime.sock for a session or a station
  std::string inner_ipc;
  std::shared_ptr<ExecRelay> relay;
  // Natively although an engine comes first in the order: why ("Colima isn't running: run `colima start`"), for the user
  std::string why_native;
  std::string emulated;                 // "amd64 on arm64": the image isn't for the engine's CPU; "" when it is
  // The folder check (paperboat#1): the user's folders the container checked, and the probes written into empty ones
  std::vector<fs::path> checked, probes;
  std::vector<fs::path> check_entries;  // what the check looked for in each, on the host
  // The runtime's precompiled image (paperboat#661): the volume it is built in when this session or station asks for it
  // ("": a runtime without one, or an exec lease), and whether it has
  fs::path image_in;
  bool image_asked = false;
  bool building = false;                // paperboatd's own lease that builds one: nobody's work, "building" to clients
  std::shared_ptr<void> pbr;            // its socket to the pbr service, open while this is there (ManagerOptions::pbr)
};

nlohmann::json to_json(const Lease& l);

// A lease's own socket to the pbr service (docs/pbr/api.md 1.1), which gives its project and its work folder with the
// lease's rights: the socket itself, listening, and those folders, open, from before its runtime starts.
struct LeaseSocket {
  struct Folder {
    std::string root;  // "project", "work"
    fs::path dir;
    std::string seen;  // where the runtime has it
    bool write = false;
    std::vector<std::string> readonly_paths = {};
    int held = -1;  // open (O_PATH), for a wall round it; -1 on a system without one
  };
  std::string lease;
  fs::path socket;
  int listening = -1;
  std::vector<Folder> folders;
  // The runtime itself is held to less than the user's rights, so what serves it must be held to these folders too
  bool walled = true;

  LeaseSocket() = default;
  LeaseSocket(const LeaseSocket&) = delete;
  LeaseSocket& operator=(const LeaseSocket&) = delete;
  ~LeaseSocket();
  // None for a lease without a project, one whose container is in a VM, or where a wall is needed and there is none:
  // its libraries read and write by themselves then, with the runtime's own rights.
  static std::shared_ptr<const LeaseSocket> make(const Lease& lease, const LaunchSpec& spec);
};

struct ManagerOptions {
  std::chrono::seconds idle_timeout{300};
  std::vector<std::string> backend_order{"podman", "docker", "native"};  // container first
  // A Mac behaves as Linux does (owner, 2026-12-15, paperboat#1): sessions, stations and their exec leases go to podman,
  // then docker, then natively, the containers reached through the exec transport. The system says what a user is told
  // ("on this Mac") and whether a container's folders are checked (check_folders) and its venv kept apart.
  std::string system = this_system();
  bool order_given = false;  // PAPERBOAT_BACKENDS: obeyed as given
  // The one place that decides whether stations run in containers on a host whose engines run in a VM (a Mac): true,
  // as sessions do (owner, 2026-12-15). false sends them natively there, unless the order was given.
  bool stations_in_containers = true;
  // The folder check (LaunchSpec::checks): on a host whose engines run in a VM, which may not share a folder; nullopt:
  // where the system isn't Linux
  std::optional<bool> check_folders;
  // How long acquire waits for a container's check to have run before it removes a probe (an empty folder's)
  std::chrono::milliseconds check_wait{10000};
  // A machine start that failed, and an engine probe that timed out, are remembered this long: every lease meanwhile
  // is told the same, and none pays for another start or probe (a hung start took up to 180 s each)
  std::chrono::seconds remember_failure{60};
  // A folder the machine shares that it can't find yet (one removed and made again at the same path: podman's machine
  // sees the new one about 5 s later) is looked for once more after this
  std::chrono::milliseconds share_wait{6000};
  // This computer's boot id (paths::boot_id): a machine.json from before a restart is no start of this paperboatd's
  std::function<std::string()> host_boot = paths::boot_id;
  std::string daemon_id;                // "<boot id>:<pid>"; the label every instance carries
  fs::path state;                       // lease folders, deps volumes
  // Lease ipc folders (<ipc>/<lease>): a short path, as a socket's holds 108 bytes and state can be long; this manager's
  // alone (reap removes what it doesn't hold). "": in the lease folder
  fs::path ipc;
  std::chrono::milliseconds reinterrupt_after{1000};  // the least time between the SIGINTs of one interrupt
  std::chrono::milliseconds reinterrupt_for{30000};   // how long one interrupt is sent again (a loaded host infers slowly)
  // The clock those two are timed by: tests drive it rather than sleep (pb#241)
  std::function<std::chrono::steady_clock::time_point()> now = std::chrono::steady_clock::now;
  // The runtimes' precompiled images (paperboat#661), built by tick() once a runtime asked for one
  // A build starts this long after it was asked for, or as soon as no session or station runs: the one that asked is
  // starting, and a build beside it would slow it
  std::chrono::seconds precompile_after{10};
  std::chrono::seconds precompile_limit{600};      // a build that takes longer is stopped and failed
  std::uintmax_t precompile_room = 256ull << 20;   // the free space under which none is started
  std::chrono::seconds precompile_again{3600};     // the same one asked for again: tried after this, then once a day
  std::function<std::int64_t()> wall = [] { return std::int64_t{std::time(nullptr)}; };  // what outlives a restart is timed by it
  // The daemon listens first: the backends are probed (podman info, docker info: up to 20 s each) by settle(), on a thread
  // of its own, and what needs them waits for it. false: the constructor probes, as a test has it.
  bool probe_later = false;
  // Serves a lease's socket until what it returns goes, with the lease; none: no lease has one
  std::function<std::shared_ptr<void>(std::shared_ptr<const LeaseSocket>)> pbr;
};

class Manager {
 public:
  Manager(Catalog catalog, std::vector<std::unique_ptr<Backend>> backends, ManagerOptions options,
          EventSink events = nullptr);
  ~Manager();

  // Throws std::runtime_error with a message a user can act on.
  nlohmann::json acquire(const AcquireRequest& request, int client);
  // `stop`: end it now even when the pool would keep it warm (a station that ends its runtime with itself).
  void release(const std::string& lease, int client, bool stop = false);
  void drop_client(int client);         // a client went away: release everything it held

  // Housekeeping, called every few seconds: idle expiry, instances that exited on their own.
  void tick();
  // The daemon's sleep between those: `for_`, or less when an exec runtime's instance ends meanwhile (true). Its holder
  // waits for that end, so tick() is due at once.
  bool wait_exit(std::chrono::milliseconds for_);
  // A backend whose listings fail this many times in a row is passed over until one works (pb#109).
  static constexpr int kUnlistedLimit = 3;
  // A VM engine's machine that this paperboatd (or an earlier one: the record is in the state folder) started, stopped
  // when paperboatd exits idle: only while it is still the start paperboatd made (the user hasn't restarted it since) and
  // nothing but paperboat's containers runs in it. Returns what it did, for the log ("" when nothing was recorded).
  std::string stop_started_machine();
  // podman machine init, for `paperboat runtime machine init`: progress lines to `progress`. Throws with the error.
  nlohmann::json init_machine(ProcessOutputCallback progress);
  // Remove instances labelled with a daemon that is no longer running. Returns their names.
  std::vector<std::string> reap(const std::function<bool(const std::string& daemon_id)>& daemon_alive);
  // With ManagerOptions::probe_later: probe every backend, then reap, then let the leases start (acquire waits for it,
  // runtimes and pull for the probe). Returns what reap removed. Called once, off the thread that listens (QA of 0.7.0, P5).
  std::vector<std::string> settle(const std::function<bool(const std::string& daemon_id)>& daemon_alive);
  void stop_all();

  nlohmann::json runtimes(const std::string& only = {});  // catalog + image state per backend; `only`: that id's alone
  nlohmann::json backends();
  nlohmann::json ps();
  nlohmann::json stats(const std::string& lease);
  std::string logs(const std::string& lease, int tail);
  // SIGINT to the lease's runtime: interrupts a running cell whatever the runtime is doing. A runtime that
  // names the request it runs (<ipc>/cell) is sent it again by reinterrupt() while that request goes on:
  // a signal can be lost (Julia drops one that comes during type inference, pb#114).
  bool interrupt(const std::string& lease);
  // runtime.cancel (paperboat#1): SIGTERM to what the lease's runtime started for a run (a compiler, a simulator: the
  // processes working in its work folder), never the runtime itself, so the session and what it loaded stay. Only a
  // client holding the lease may; it touches that lease's processes alone. {lease, stopped}.
  nlohmann::json cancel(const std::string& lease, int client);
  // Called every second: SIGINT again to an interrupted request still running a second after the last one,
  // for up to 30 s; never to the next request (another number, or none).
  void reinterrupt();
  nlohmann::json pull(const std::string& runtime, const std::string& backend, ProcessOutputCallback progress);
  nlohmann::json volumes();             // [{runtime, project, path, exists}]: the package volumes and their projects
  nlohmann::json prune(bool dry_run);   // unused deps volumes, lease folders of dead leases
  bool empty() const;
  // Leases that hold someone's work: running or starting (a warm one idling, one that ended or paperboatd's own build of
  // a runtime's image holds nobody's).
  std::size_t running() const;

  // Called with every instance the manager starts or stops: the cleaner keeps this list.
  std::function<void(const Instance&, const Backend&, bool started)> on_instance;

  // The runtimes as their folders hold them now: read again when a manifest in one was added, removed or changed
  // (#478). A Manifest* in it is good while the caller holds what this returned.
  std::shared_ptr<const Catalog> catalog();

 private:
  // The first backend of the order (or `want`) that can run m; none: throws NoBackend. When it is native although an
  // engine came first, `why_native` says why that engine couldn't, as a user can act on it.
  Backend* pick_backend(const Manifest& m, const std::string& want, const std::string& mode, bool readonly = false,
                        std::string* why_native = nullptr);
  // Whether a backend serves the runtime's leases of a mode here by default (ManagerOptions::stations_in_containers).
  bool serves(const std::string& backend, const Manifest& m, const std::string& mode) const;
  // Before a lease or a pull: a VM engine first in the order whose machine is stopped is started (engine.starting), one
  // with no machine yet is offered (engine.machine_missing). Outside the manager's lock: a start takes about 10 s.
  void start_machines(const Manifest& m, const std::string& want, const std::string& mode);
  // Probe again an engine that may have started or stopped since. Never under the manager's lock: a probe may take 20 s.
  void refresh(const std::string& name, Backend& b);
  // b.probe(), unless its last probe timed out less than remember_failure ago: then what that probe found
  // fresh: probed whatever (right after a machine's start), the time-out still remembered
  Availability probe_engine(const std::string& name, Backend& b, bool fresh = false);
  // Whether start_machines would start this engine's stopped machine for a lease now (runtimes.list says so)
  bool would_start(const std::string& name, Backend& b);
  // A dead paperboatd's instances in one engine (reap, and after its machine is started)
  std::vector<std::string> reap_engine(Backend& b, const std::function<bool(const std::string&)>& daemon_alive);
  void set_availability(const std::string& name, const Availability& a);  // and forgets failed listings once it answers
  void complete_machine_record();
  // acquire, once more (again) after an engine on a VM host failed its pull or start and no longer runs
  nlohmann::json acquire_once(const AcquireRequest& request, int client, bool again);
  // machine.json: {engine, machine, state ("starting", "started"), mac_boot, last_up, vm_boot}. Read only when whole; anything
  // else is removed. Written as a new file renamed into place.
  std::optional<nlohmann::json> read_machine_record();
  void write_machine_record(const nlohmann::json& record);
  Availability availability(const std::string& backend) const;  // a copy, under availability_mutex_
  // What a user does about an engine that is installed but can't run now ("open Docker Desktop"), for messages
  std::string start_fix(const std::string& backend) const;
  bool check_folders() const { return options_.check_folders.value_or(options_.system != "linux"); }
  // A container's exit kFolderNotShared: the sentence naming the folders and how to share them with the engine's VM
  std::string not_shared(const std::string& runtime, const std::string& backend, const std::vector<fs::path>& folders,
                         const std::vector<std::string>& shares) const;
  // The folder check of one lease: the folders, the entries looked for, the probes written
  struct Check {
    std::vector<fs::path> folders, entries, probes;
  };
  void choose_checks(LaunchSpec& spec, const fs::path& project, const fs::path& source, bool readonly, const std::string& lease,
                     const fs::path& lease_dir, Check& check);
  // Where a container's part of a volume built for its system lives: <state>/deps-linux/<runtime>/<volume>
  fs::path linux_beside(const fs::path& volume) const { return options_.state / "deps-linux" / volume.parent_path().filename() / volume.filename(); }
  // packages.native_only: what the host's venv has that the container's lacks, said once
  void tell_native_only(const Manifest& m, const LaunchSpec& spec, const std::string& lease);
  Backend* backend_named(const std::string& name);
  // Wake wait_exit when an exec runtime's instance ends (Backend::waiter)
  void watch(Backend& b, const std::string& instance);
  struct Exits {  // shared with the waiting threads, which may outlive the manager
    std::mutex mutex;
    std::condition_variable cv;
    bool seen = false;
  };
  std::shared_ptr<Exits> exits_ = std::make_shared<Exits>();
  void stop_lease(Lease& l, const std::string& why);
  std::optional<bool> instance_running(const std::string& backend, const std::string& instance);  // listed as running; nullopt: can't say
  // "" when the backend can start runtimes, else why not: its probe failed, or its last kUnlistedLimit listings did
  std::string unavailable(const std::string& backend);
  // b.list(), saying once when the backend stops or starts answering (backend.unlisted, backend.listed)
  std::optional<std::vector<Instance>> listing(Backend& b);
  // The runtimes' precompiled images (paperboat#661; tick()'s thread, but for note_request). A runtime that finds none
  // it can load asks for it in its volume; tick() has it built there, one at a time, by a lease of paperboatd's own.
  struct Wanted {
    std::string runtime, backend;
    fs::path depot, request;  // the volume it goes in, and the file that asks for it (in the lease's own volume)
    std::chrono::steady_clock::time_point asked;
  };
  void note(Lease& l);  // whether a lease's runtime asked; mutex_ held
  void note_request(Lease& l);
  void build_images();
  bool start_build(const Wanted& w);
  void finish_build(bool ok, const std::string& why);
  void emit(Event e);
  // The events of a section that holds mutex_, emitted once it is let go: the sink can block (a client that stops
  // reading) and must never hold the lock while it does (pb#174). Emits what it has when it goes out of scope.
  struct Later {
    Manager& m;
    std::vector<Event> events;
    void operator()(Event e) { events.push_back(std::move(e)); }
    void flush() {
      for (auto& e : std::exchange(events, {})) m.emit(std::move(e));
    }
    ~Later() {
      try {
        flush();
      } catch (...) {
      }
    }
  };

  std::shared_ptr<const Catalog> catalog_;  // under catalog_mutex_, held by itself; replaced, never changed
  std::mutex catalog_mutex_;
  std::vector<std::unique_ptr<Backend>> backends_;
  std::map<std::string, Availability> availability_;  // one entry per backend from the constructor on: never grows
  mutable std::mutex availability_mutex_;              // last of all the locks: availability_ and engine_notes_
  std::map<std::string, std::string> engine_notes_;    // why an engine can't run now, beyond its probe (no machine yet…)
  std::mutex machine_mutex_;                           // one machine start at a time
  std::mutex init_mutex_;                              // one machine init at a time
  std::set<std::string> making_;                       // engines whose machine is being made (under availability_mutex_)
  // under availability_mutex_: a machine start that failed (when, and its error), a probe that timed out (when)
  std::map<std::string, std::chrono::steady_clock::time_point> start_failed_, probe_timed_out_;
  struct Refreshed {  // one refresh of an engine at a time, and when its last probe began
    std::mutex mutex;
    std::chrono::steady_clock::time_point began;
  };
  std::map<std::string, Refreshed> refreshed_;  // one entry per backend from the constructor on: never grows
  std::function<bool(const std::string&)> daemon_alive_;  // reap's, kept for an engine started later (under machine_mutex_)
  std::set<std::string> told_;                         // events said once per daemon (an emulated runtime, packages)
  std::mutex told_mutex_;
  std::map<std::string, std::string> image_arch_;      // by backend and image
  fs::path machine_record() const { return options_.state / "machine.json"; }
  mutable std::mutex probe_mutex_;                     // first of all the locks; guards availability_ while probing
  mutable std::condition_variable probe_cv_;
  bool probed_ = true, ready_ = true;  // availability_ is filled; and the reap after it is done
  bool probed() const {
    std::lock_guard lock(probe_mutex_);
    return probed_;
  }
  void wait_probed() const;
  void wait_ready() const;
  ManagerOptions options_;
  EventSink events_;
  mutable std::mutex mutex_;
  std::condition_variable started_;  // a lease left "starting"
  std::map<std::string, std::unique_ptr<Lease>> leases_;
  std::set<std::string> libs_copied_;
  std::vector<Wanted> wanted_;  // under mutex_
  struct Build {
    std::string lease, runtime, backend, key, asked;
    fs::path request;
    std::chrono::steady_clock::time_point since;
    int lock = -1;  // held while it runs: another paperboatd on the same volume leaves it alone
  };
  std::optional<Build> build_;  // tick()'s alone
  struct Interrupted {
    std::string cell;
    std::chrono::steady_clock::time_point until, next;
  };
  std::map<std::string, Interrupted> interrupted_;  // by lease
  // SIGINT with the <ipc>/interrupting handshake ("sending N", then "sent N"): the next request, which writes
  // `cell` first and reads `interrupting` after, either is seen here or waits for this signal and drops it.
  // Sent when `cell` reads `only` ("": always). Returns whether it was, and what `cell` read.
  // On the exec transport (`inner`: the ipc folder in the container) the same steps run in the container, in one `exec`.
  bool signal_cell(const fs::path& ipc, const std::string& inner, const std::string& backend, const std::string& instance,
                   const std::string& only, std::string& cell);
  // One handshake at a time per lease (by ipc folder), so their writes to `interrupting` never interleave; another
  // lease's slow kill holds up none of this one's.
  std::map<fs::path, std::shared_ptr<std::mutex>> signalling_;
  unsigned long long signals_ = 0;     // N
  std::mutex signal_mutex_;            // the two above, never held across a signal
  // Images known to be there, by backend and image (runtimes.list asks for every runtime on every engine, each a
  // `podman image inspect`): a missing one is asked again each time, and acquire always asks the backend itself.
  std::set<std::string> have_image_;
  std::mutex have_image_mutex_;
  mutable std::mutex unlisted_mutex_;  // after mutex_ when both are held
  std::map<std::string, int> unlisted_;  // backends whose last listing failed: how many in a row
  unsigned long long next_ = 0;
};

std::string project_hash(const fs::path& project);  // 12 hex digits of the canonical path

}  // namespace paperboat
