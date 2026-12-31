#include "paperboat/manager.hpp"
#include "paperboat/exec_relay.hpp"

#include "paperboat/paths.hpp"
#include "paperboat/sandbox.hpp"
#include "paperboat/sha256.hpp"
#include "text_util.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <condition_variable>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <tuple>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/vfs.h>
#endif
#endif

namespace paperboat {

namespace {

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

std::string sanitize(std::string s) {
  for (auto& c : s)
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-') c = '-';
  return s;
}

std::string major_minor(const std::string& version) {
  const auto first = version.find('.');
  if (first == std::string::npos) return version;
  const auto second = version.find_first_of(".-+", first + 1);
  return version.substr(0, second);
}

double seconds_since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

// signal_cell's steps in the container, for the exec transport: "sending N" in `interrupting`, `cell` read, SIGINT to
// the container's init (--init: it passes it on to the runtime) when `cell` is `only` or `only` is "", then "sent N".
// Prints 1 or 0 (sent) and what `cell` read. perl -e <this> <ipc> <N> <only>
constexpr const char* kHandshake =
    "my ($d, $n, $only) = @ARGV;"
    "sub say_ { open(my $f, '>', \"$d/interrupting.tmp\") or return; print $f \"$_[0] $n\"; close $f;"
    " rename \"$d/interrupting.tmp\", \"$d/interrupting\" }"
    "say_('sending'); my $c = ''; if (open(my $f, '<', \"$d/cell\")) { $c = <$f> // ''; chomp $c }"
    "my $sent = ($only eq '' || $c eq $only) ? kill('INT', 1) : 0; say_('sent'); print(($sent ? 1 : 0), \"\\n$c\\n\");";

// Files in a folder a runtime can write (its ipc folder, a package volume, the user's project) are read only when they
// are regular files, never through a link or from a fifo, and written whole as a new file renamed into place, never
// through what was there: a session can't make paperboatd block, or write where the link leads.
std::string read_regular(const fs::path& p, std::size_t limit = 1 << 20) {
#ifndef _WIN32
  const int fd = ::open(p.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return "";
  struct stat st{};
  std::string out;
  if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
    char buf[4096];
    for (ssize_t n; out.size() < limit && (n = ::read(fd, buf, sizeof buf)) > 0;) out.append(buf, static_cast<std::size_t>(n));
  }
  ::close(fd);
  return out;
#else
  std::error_code ec;
  if (!fs::is_regular_file(fs::symlink_status(p, ec))) return "";
  std::ifstream in(p, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str().substr(0, limit);
#endif
}

bool write_replacing(const fs::path& p, const std::string& text) {
  const fs::path tmp = p.string() + ".pb-tmp";
  std::error_code ec;
  fs::remove(tmp, ec);  // whatever is there (a fifo, a link) goes, never opened
#ifndef _WIN32
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
  if (fd < 0) return false;
  const bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
  ::close(fd);
  if (!ok) return fs::remove(tmp, ec), false;
#else
  if (!(std::ofstream(tmp, std::ios::binary) << text)) return false;
#endif
  fs::rename(tmp, p, ec);  // replaces a link itself, never what it points to
  return !ec;
}

// The mount point of the disk `p` is on: the highest folder above it on the same device. Empty when `p` isn't there.
fs::path mount_point(fs::path p) {
#ifndef _WIN32
  struct stat st{}, up{};
  if (::stat(p.c_str(), &st) != 0) return {};
  while (p.has_relative_path() && ::stat(p.parent_path().c_str(), &up) == 0 && up.st_dev == st.st_dev) p = p.parent_path();
  return p;
#else
  std::error_code ec;
  return fs::exists(p, ec) ? p.root_path() : fs::path();
#endif
}

// Whether a volume's project, which isn't there, is on a disk that isn't either (pb#202): the mount point project.txt
// records on its second line is none now. A volume from before that line: the folder the project was in is gone too.
bool disk_away(const fs::path& volume, const fs::path& project) {
  std::istringstream f(read_regular(volume / "project.txt"));
  std::string line, mount;
  std::getline(f, line);
  std::error_code ec;
  if (!std::getline(f, mount) || mount.empty()) return !fs::exists(project.parent_path(), ec);
  return mount_point(mount) != fs::path(mount);
}

std::string running_cell(const fs::path& ipc) {  // the request a runtime runs, "" for none
  std::istringstream in(read_regular(ipc / "cell", 4096));
  std::string cell;
  std::getline(in, cell);
  return cell;
}

// The file in a package volume where a runtime asks for its precompiled image (paperboat#661), then the backend's name
const std::string kRequest = ".paperboat-precompile-";
constexpr int kOwnClient = -1;  // paperboatd itself, as the holder of a lease: no client has this id, so none releases it

// The images built before, by what was asked for: {key: {at, times, ok}}; {} when there are none, or the file isn't whole
json read_tries(const fs::path& file) {
  json out = json::object();
  try {
    const json all = json::parse(read_regular(file));
    for (const auto& [k, v] : all.items())
      if (v.is_object() && v.contains("at") && v["at"].is_number_integer() && v.contains("times") && v["times"].is_number_integer() && v.contains("ok") && v["ok"].is_boolean())
        out[k] = v;
  } catch (const json::exception&) {
  }
  return out;
}

}  // namespace

std::string project_hash(const fs::path& project) {
  if (project.empty()) return "none";
  std::error_code ec;
  const std::string s = fs::weakly_canonical(project, ec).string();
  std::uint64_t h = 1469598103934665603ull;  // FNV-1a: a folder name, not a secret
  for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
  std::ostringstream out;
  out << std::hex << std::setw(12) << std::setfill('0') << (h & 0xFFFFFFFFFFFFull);
  return out.str();
}

json to_json(const Lease& l) {
  return {{"id", l.id},
          {"runtime", l.runtime},
          {"mode", l.mode},
          {"owner", l.owner},
          {"backend", l.backend},
          {"state", l.building && l.state == "running" ? "building" : l.state},
          {"error", l.error},
          {"instance", l.instance.name},
          {"project", l.project.string()},
          {"readonly", l.readonly},
          {"readonly_paths", l.readonly_paths},
          {"work", l.work.string()},
          {"deps", l.deps.string()},
          {"user", l.user.string()},
          {"ipc", l.ipc.string()},
          {"digest", l.digest},
          {"verified", l.verified},
          {"isolation", l.isolation},
          {"policy", to_json(l.policy)},
          {"weakened", l.policy.weakened()},
          {"holders", l.holders.size()},
          {"why_native", l.why_native},
          {"emulated", l.emulated},
          {"checked", [&] {
             std::vector<std::string> out;
             for (const auto& f : l.checked) out.push_back(f.string());
             return out;
           }()},
          {"uptime_s", seconds_since(l.started)},
          {"idle_s", l.holders.empty() && l.state == "idle" ? seconds_since(l.idle_since) : 0.0}};
}

Manager::Manager(Catalog catalog, std::vector<std::unique_ptr<Backend>> backends, ManagerOptions options, EventSink events)
    : catalog_(std::make_shared<const Catalog>(std::move(catalog))), backends_(std::move(backends)), options_(std::move(options)), events_(std::move(events)) {
  for (auto& b : backends_) availability_[b->name()], refreshed_[b->name()];
  if (options_.probe_later) {
    probed_ = ready_ = false;
    return;
  }
  for (auto& b : backends_) availability_[b->name()] = probe_engine(b->name(), *b, true);
}

void Manager::wait_probed() const {
  std::unique_lock lock(probe_mutex_);
  probe_cv_.wait(lock, [&] { return probed_; });
}

void Manager::wait_ready() const {
  std::unique_lock lock(probe_mutex_);
  probe_cv_.wait(lock, [&] { return ready_; });
}

std::vector<std::string> Manager::settle(const std::function<bool(const std::string&)>& daemon_alive) {
  struct Ready {  // whatever happens, nothing waits for ever
    Manager& m;
    ~Ready() {
      std::lock_guard lock(m.probe_mutex_);
      m.probed_ = m.ready_ = true;
      m.probe_cv_.notify_all();
    }
  } ready{*this};
  std::map<std::string, Availability> found;
  for (auto& b : backends_) found[b->name()] = probe_engine(b->name(), *b, true);
  {
    std::lock_guard lock(probe_mutex_);
    std::lock_guard alock(availability_mutex_);
    for (auto& [name, a] : found) availability_[name] = std::move(a);
    probed_ = true;
    probe_cv_.notify_all();
  }
  complete_machine_record();
  return reap(daemon_alive);
}

Manager::~Manager() {
#ifndef _WIN32
  if (build_ && build_->lock >= 0) ::close(build_->lock);
#endif
}

std::shared_ptr<const Catalog> Manager::catalog() {
  std::lock_guard lock(catalog_mutex_);
  if (catalog_->stale()) {
    catalog_ = std::make_shared<const Catalog>(catalog_->reread());
    for (const auto& e : catalog_->errors()) std::cerr << "paperboatd: runtime manifest skipped: " << e << std::endl;
    for (const auto& e : catalog_->kept()) std::cerr << "paperboatd: runtime manifest can't be read any more, so what it said before stays: " << e << std::endl;
  }
  return catalog_;
}

void Manager::emit(Event e) {
  if (events_) events_(e);
}

Backend* Manager::backend_named(const std::string& name) {
  for (auto& b : backends_)
    if (b->name() == name) return b.get();
  return nullptr;
}

namespace {

// "podman, docker or julia"; "docker and podman"
std::string listed(const std::vector<std::string>& names, const std::string& last) {
  std::string out;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i > 0) out += i + 1 == names.size() ? " " + last + " " : ", ";
    out += names[i];
  }
  return out;
}

// An engine with machines (podman's on a Mac) that has none yet: what to run, offered, never done behind the user's back
std::string no_machine_note(const std::string& name) {
  return name + " has no machine yet: run `paperboat runtime machine init` (it downloads 936 MB and takes 11 GB of disk)";
}

}  // namespace

std::string this_system() {
#if defined(__APPLE__)
  return "macos";
#elif defined(_WIN32)
  return "windows";
#else
  return "linux";
#endif
}

NoBackend::NoBackend(std::string runtime_, std::string state_, std::string fix_, std::string detail_)
    : std::runtime_error(runtime_ + " can't run here, as " + state_ + (fix_.empty() ? "" : ": " + fix_)),
      runtime(std::move(runtime_)),
      state(std::move(state_)),
      fix(std::move(fix_)),
      detail(std::move(detail_)) {}

bool Manager::serves(const std::string& backend, const Manifest& m, const std::string& mode) const {
  (void)m;
  if (options_.order_given || options_.system == "linux" || backend == "native") return true;
  return mode != "station" || options_.stations_in_containers;
}

std::string Manager::start_fix(const std::string& name) const {
  const Availability a = availability(name);
  if (a.vm == "Docker Desktop") return "open Docker Desktop";
  if (a.vm == "Colima") return "run `colima start`";
  if (a.vm == "podman machine") return "run `podman machine start`";
  return "start " + name;
}

void Manager::refresh(const std::string& name, Backend& b) {
  // What was probed once goes stale: docker, Colima or podman started or installed as a lease advised, a machine
  // stopped after use. Probed again: an engine marked stopped or not there (its program is looked for again, #692),
  // and, where engines run in a VM, one marked running whose machine isn't. An engine with a machine marked stopped is
  // looked at under machine_mutex_ by start_machines, once for every waiter.
  const auto asked = Clock::now();
  if (availability(name).ok && options_.system == "linux") return;
  Refreshed& last = refreshed_.at(name);
  std::lock_guard one(last.mutex);
  if (last.began >= asked) return;  // another caller's probe, begun after this one asked: its answer is this one's
  const Availability a = availability(name);
  bool again = !a.ok && !a.installed;
  if (!again) {
    const auto machine = b.machine();
    again = machine ? a.ok && !machine->name.empty() && !machine->running : a.installed && !a.ok;
  }
  if (!again) return;
  last.began = Clock::now();
  set_availability(name, probe_engine(name, b));
}

Availability Manager::probe_engine(const std::string& name, Backend& b, bool fresh) {
  {
    std::lock_guard lock(availability_mutex_);
    if (const auto it = probe_timed_out_.find(name); it != probe_timed_out_.end()) {
      // a probe that timed out is remembered for a while: every lease meanwhile would wait as long again
      if (!fresh && Clock::now() - it->second < options_.remember_failure) return availability_[name];
      probe_timed_out_.erase(it);
    }
  }
  Availability a = b.probe();
  if (a.timed_out) {
    std::lock_guard lock(availability_mutex_);
    probe_timed_out_[name] = Clock::now();
  }
  return a;
}

bool Manager::would_start(const std::string& name, Backend& b) {
  if (name == "native" || options_.system == "linux") return false;
  const Availability a = availability(name);
  if (a.ok || !a.installed) return false;
  {
    std::lock_guard lock(availability_mutex_);
    if (making_.contains(name)) return false;
    if (const auto it = start_failed_.find(name); it != start_failed_.end() && Clock::now() - it->second < options_.remember_failure) return false;
  }
  const auto machine = b.machine();
  return machine && !machine->name.empty() && !machine->running;
}

void Manager::start_machines(const Manifest& m, const std::string& want, const std::string& mode) {
  if (options_.system != "linux") complete_machine_record();
  std::vector<std::string> order = want.empty() ? options_.backend_order : std::vector<std::string>{want};
  if (want.empty()) std::erase_if(order, [&](const std::string& name) { return !serves(name, m, mode); });
  // On Linux an engine marked stopped is looked at again only when none runs: a lease waits for no probe otherwise. One
  // that gave no answer (20 s) is left to runtimes() when the host's own program can run it meanwhile.
  bool engine_runs = false, natively = false;
  for (const auto& name : order) {
    Backend* b = backend_named(name);
    if (options_.system != "linux" || !b || !b->can_run(m) || !unavailable(name).empty()) continue;
    if (name == "native") natively = b->has_image(m);
    else engine_runs = true;
  }
  for (const auto& name : order) {
    Backend* b = backend_named(name);
    if (!b || !b->can_run(m)) continue;
    if (name != "native" && (options_.system != "linux" || (!engine_runs && !(natively && availability(name).timed_out)))) refresh(name, *b);
    if (unavailable(name).empty()) {  // the first that can run it runs now: nothing to start
      if (name != "native" || b->has_image(m)) return;
      continue;  // natively its program isn't here: the next in the order is started (PAPERBOAT_BACKENDS=native,podman)
    }
    if (!availability(name).installed) continue;
    {
      std::lock_guard lock(availability_mutex_);
      if (making_.contains(name)) continue;  // `runtime machine init` downloads it: passed over, its note says so
    }
    if (!b->machine()) continue;  // not an engine with machines here (docker: paperboatd never starts it)
    std::lock_guard one(machine_mutex_);
    if (availability(name).ok) return;  // another acquire started it while this one waited
    {
      // one that failed (or hung) a moment ago, for this lease or another waiting meanwhile, isn't started again for a
      // while: each is told the same error (its note), and the order goes on
      std::lock_guard lock(availability_mutex_);
      if (const auto it = start_failed_.find(name); it != start_failed_.end()) {
        if (Clock::now() - it->second < options_.remember_failure) continue;
        start_failed_.erase(it);
      }
    }
    const auto machine = b->machine();
    if (!machine) continue;
    if (machine->name.empty()) {  // offered, never made behind the user's back: a 936 MB download and 11 GB of disk
      {
        std::lock_guard lock(availability_mutex_);
        engine_notes_[name] = no_machine_note(name);
      }
      emit({{"event", "engine.machine_missing"}, {"engine", name}, {"download", "936 MB"}, {"disk", "11 GB"}, {"command", "paperboat runtime machine init"}});
      continue;
    }
    std::string error;
    if (!machine->running) {
      emit({{"event", "engine.starting"}, {"engine", name}, {"machine", machine->name}});
      // recorded before the start, so a paperboatd stopped meanwhile (or a podman info that fails after) never leaves a
      // machine it started running for good; completed with the VM's boot id once it runs
      // podman's LastUp, written when the machine stops: a stop and start by the user before the record is completed
      // changes it, so a user's start is never taken for paperboatd's
      json record = {{"engine", name}, {"machine", machine->name}, {"state", "starting"}, {"mac_boot", options_.host_boot()}, {"last_up", machine->started}};
      write_machine_record(record);
      error = b->start_machine(machine->name);
      if (error.empty()) {
        record["state"] = "started";
        record["vm_boot"] = b->machine_boot_id(machine->name);
        if (record["vm_boot"] == "") record["state"] = "starting";  // read at the idle exit instead
        write_machine_record(record);
      } else {
        std::error_code ec;
        fs::remove(machine_record(), ec);
      }
    }
    // right after a start, asked whatever; a machine that was running already, not again while a time-out is remembered
    Availability now = probe_engine(name, *b, !machine->running);
    if (error.empty() && !now.ok) error = now.reason.empty() ? now.detail : now.reason;
    set_availability(name, now);
    if (!error.empty()) {
      std::lock_guard lock(availability_mutex_);
      engine_notes_[name] = name + "'s machine " + machine->name + (machine->running ? " isn't answering: " : " didn't start: ") + error;
      start_failed_[name] = Clock::now();
    }
    if (!error.empty()) {
      emit({{"event", "engine.start_failed"}, {"engine", name}, {"machine", machine->name}, {"error", error}});
      continue;  // the order goes on: docker, then native
    }
    if (!machine->running) {
      emit({{"event", "engine.started"}, {"engine", name}, {"machine", machine->name}});
      // what dead paperboatds left in it: the reap at paperboatd's start passed it over while it was stopped
      if (daemon_alive_)
        for (const auto& gone : reap_engine(*b, daemon_alive_)) std::cerr << "paperboatd: reaped " << gone << " (its daemon is gone)" << std::endl;
    }
    return;
  }
}

Backend* Manager::pick_backend(const Manifest& m, const std::string& want, const std::string& mode, bool readonly,
                               std::string* why_native) {
  std::vector<std::string> order = want.empty() ? options_.backend_order : std::vector<std::string>{want};
  if (want.empty()) std::erase_if(order, [&](const std::string& name) { return !serves(name, m, mode); });
  std::vector<std::string> engines_why, engines_absent;  // the engines passed over, for why_native
  // what the sentence says: engines installed but not running, ones that stopped answering, what isn't here at all
  std::vector<std::string> details, stopped, failing, absent, refusing, machines;
  std::string install_engine, install_native, cannot;
  for (const auto& name : order) {
    Backend* b = backend_named(name);
    if (!b) {
      details.push_back(name + ": not configured");
      continue;
    }
    if (const std::string no = unavailable(name); !no.empty()) {
      const Availability a = availability(name);
      std::string note;
      {
        std::lock_guard lock(availability_mutex_);
        if (const auto it = engine_notes_.find(name); it != engine_notes_.end()) note = it->second;
      }
      details.push_back(name + ": " + (!note.empty() ? note : a.reason.empty() ? no
                                                                               : a.reason));
      if (!b->can_run(m)) continue;       // nothing to say of it: it couldn't run this one anyway
      if (name != "native") {
        if (!note.empty()) engines_why.push_back(note);
        else if (a.ok) engines_why.push_back(name + " isn't answering: " + no);
        else if (a.installed) engines_why.push_back((a.vm.empty() ? name : a.vm) + " isn't running: " + start_fix(name));
        else engines_absent.push_back(name);
      }
      if (!note.empty()) machines.push_back(note);  // no machine yet, or it didn't start: said as it is
      else if (a.ok) failing.push_back(name);  // it worked, then its listings failed
      else if (a.installed) stopped.push_back(name);
      else if (name == "native") failing.push_back(name);
      else {
        absent.push_back(name);
        if (install_engine.empty()) install_engine = name == "podman" ? "podman (podman.io)" : name;
      }
      continue;
    }
    if (!b->can_run(m)) {
      details.push_back(name + ": " + m.id() + " has no recipe for it");
      continue;
    }
    if (name == "native" && !b->has_image(m)) {
      details.push_back("native: " + m.native_requires + " is not on PATH");
      if (const auto it = m.native_cannot.find(options_.system); it != m.native_cannot.end()) {
        cannot = it->second;  // no release for this system: what to do instead (omc on a Mac)
        continue;
      }
      absent.push_back(m.native_requires);
      install_native = m.name + " " + m.version;
      continue;
    }
    std::string no;
    if (name == "native" && readonly && ReadOnlyProject::mechanism(&no).empty()) {
      details.push_back("native: cannot keep a read-only project read-only here (" + no + "); podman or docker can");
      refusing.push_back(m.native_requires);
      continue;
    }
    if (name == "native" && why_native && (!engines_why.empty() || !engines_absent.empty())) {
      std::string why;
      for (const auto& w : engines_why) why += (why.empty() ? "" : "; ") + w;
      if (why.empty())  // none is installed
        why = "no " + listed(engines_absent, "or") + " is installed: install podman (podman.io)";
      *why_native = why;
    }
    return b;
  }
  std::string detail;
  for (const auto& d : details) detail += (detail.empty() ? "" : "; ") + d;
  if (!cannot.empty()) {
    // no release for this system (omc on a Mac): its manifest's word says what to install (#680). An engine that is
    // here is said as it is, podman's machine first; of the ones that aren't, podman alone, and only beside another
    std::erase_if(absent, [](const std::string& name) { return name != "podman"; });
    install_engine = absent.empty() ? "" : "podman (podman.io)";
    if (stopped.empty() && failing.empty() && refusing.empty() && machines.empty()) throw NoBackend(m.name + " " + m.version, cannot, "", detail);
  }
  std::vector<std::string> state;
  for (const auto& note : machines) state.push_back(note);
  if (!stopped.empty()) state.push_back(listed(stopped, "and") + (stopped.size() == 1 ? " is" : " are") + " installed but not running");
  if (!failing.empty()) state.push_back(listed(failing, "and") + (failing.size() == 1 ? " isn't" : " aren't") + " answering");
  if (!refusing.empty()) state.push_back(listed(refusing, "and") + " can't keep a read-only folder read-only here");
  if (!absent.empty()) state.push_back("there is no " + listed(absent, "or"));
  if (state.empty()) state.push_back(m.image_ref.empty() ? "nothing here can run it" : "it runs only in podman or docker");  // no backend in the order has a recipe for it
  std::vector<std::string> fixes;
  if (!stopped.empty()) {
    std::vector<std::string> starts;
    for (const auto& name : stopped) starts.push_back(start_fix(name));
    // "start docker or podman" as before; a VM engine's own words ("open Docker Desktop") one by one
    const bool plain = std::ranges::all_of(stopped, [&](const std::string& name) { return start_fix(name) == "start " + name; });
    fixes.push_back(plain ? "start " + listed(stopped, "or") : listed(starts, "or"));
  } else if (!failing.empty()) fixes.push_back("restart " + listed(failing, "or"));
  if (refusing.empty() && !install_native.empty() && !install_engine.empty()) fixes.push_back("install " + install_engine + " or " + install_native);
  else if (!install_engine.empty()) fixes.push_back("install " + install_engine);
  else if (refusing.empty() && !install_native.empty()) fixes.push_back("install " + install_native);
  if (fixes.empty() && cannot.empty()) fixes.push_back("install podman (podman.io)");  // the engine Paperboat runs its images in first
  std::string fix = fixes.empty() ? "" : fixes[0];  // none: podman's machine note says what to run
  if (fixes.size() == 2) fix += ", or " + fixes[1];
  throw NoBackend(m.name + " " + m.version, listed(state, "and"), fix, detail);
}

json Manager::acquire(const AcquireRequest& req, int client) { return acquire_once(req, client, false); }

json Manager::acquire_once(const AcquireRequest& req, int client, bool again) {
  wait_ready();  // the backends probed and the dead daemons' instances reaped (probe_later)
  // a stopped podman machine first in the order is started before the lock: about 10 s
  const bool building = !req.precompile.empty();  // an image's build: on an engine that is up, or not at all
  const auto cat = catalog();  // this request's, whatever its folders hold by the end of it
  if (const Manifest* first = cat->resolve(req.runtime); first && first->has_mode(req.mode) && !building) start_machines(*first, req.backend, req.mode);
  Later later{*this, {}};  // declared first: emits after the lock is let go
  std::unique_lock lock(mutex_);
  const Manifest* m = cat->resolve(req.runtime);
  if (!m) {
    std::string known;
    for (const auto& x : cat->all()) known += (known.empty() ? "" : ", ") + x.id();
    throw std::runtime_error("unknown runtime \"" + req.runtime + "\" (known: " + (known.empty() ? "none" : known) + ")");
  }
  if (!m->has_mode(req.mode)) throw std::runtime_error(m->id() + " has no " + req.mode + " mode");
  if (req.mode == "exec" && req.command.empty()) throw std::runtime_error("exec mode needs a command");
  if (req.mode != "exec" && !req.command.empty()) throw std::runtime_error("only exec mode takes a command");

  if (req.readonly && req.project.empty()) throw std::runtime_error("a read-only lease needs a project");
  if (!req.scope.empty() && req.scope != "user") throw std::runtime_error("unknown scope \"" + req.scope + "\" (user, or none)");
  const bool user = req.scope == "user";
  if (user && req.mode != "exec") throw std::runtime_error("a user-scope lease is exec only: it runs a package script");
  if (user && (!req.project.empty() || req.readonly)) throw std::runtime_error("a user-scope lease has no project: it writes every folder's packages");
  if (!req.source.empty() && !user) throw std::runtime_error("only a user-scope lease takes a source folder: it installs from it");
  // [mounts] only (the build image's, pb#300): a lease gets those host folders and no other
  const auto only = [&] {
    std::string list;
    for (const auto& x : m->mounts_only) list += (list.empty() ? "" : ", ") + x;
    return m->id() + "'s leases get only " + list;
  };
  if (user && !m->mounts_allow("deps")) throw std::runtime_error(m->id() + " has no package folders (" + only() + ")");
  if (!req.project.empty() && !m->mounts_allow("project")) throw std::runtime_error(m->id() + " takes no project (" + only() + ")");
  if (!req.source.empty() && !m->mounts_allow("source")) throw std::runtime_error(m->id() + " takes no source folder (" + only() + ")");
  fs::path source;
  if (!req.source.empty()) {
    std::error_code ec;
    source = fs::canonical(req.source, ec);
    if (ec || !fs::is_directory(source)) throw std::runtime_error("source folder not found: " + req.source.string());
  }
  if (req.readonly && req.policy.writable_project)
    throw std::runtime_error("a read-only project can't also be writable (policy.writable_project)");

  std::string why_native;
  Backend* backend = pick_backend(*m, req.backend, req.mode, req.readonly, &why_native);
  // refused before anything is pulled or started (pb#695): a rootless docker's container runs as its root
  if (req.mode != "exec" && backend->name() == "docker" && !m->cannot_rootless_docker.empty() && availability("docker").rootless)
    throw std::runtime_error(m->cannot_rootless_docker);
  if (backend->name() != "native" && !m->pinned() && !req.allow_unpinned)
    throw std::runtime_error(m->id() + " is not pinned to an image digest (" + m->source.string() +
                             "); refusing to run a moving tag");

  fs::path project;
  if (!req.project.empty()) {
    std::error_code ec;
    project = fs::canonical(req.project, ec);
    if (ec || !fs::is_directory(project)) throw std::runtime_error("project folder not found: " + req.project.string());
  }
  if (req.readonly && !req.work.empty()) {  // the work folder is writable: it can't be the project, hold it or be in it
    std::error_code ec;
    const fs::path work = fs::weakly_canonical(req.work, ec);
    const auto within = [](const fs::path& inner, const fs::path& outer) {
      const fs::path r = inner.lexically_relative(outer);
      return !r.empty() && *r.begin() != "..";
    };
    if (within(project, work))
      throw std::runtime_error("the work folder " + req.work.string() + " holds the read-only project; give it a folder of its own");
    if (within(work, project))
      throw std::runtime_error("the work folder " + req.work.string() + " is inside the read-only project; give it a folder of its own");
  }

  // Paths kept read-only in a writable project (an app's own folder in it): each a name directly in the project, as
  // `.paperboat`. A deeper one could be undone from inside: the runtime renames its parent, mount and all, and makes a
  // new one where it was. One that is a symbolic link is refused (a mount follows it, wherever it leads); one not there
  // yet is passed over. A container keeps them (isolation_flags); natively nothing does, and the lease says so.
  if (!req.readonly_paths.empty() && project.empty()) throw std::runtime_error("readonly_paths needs a project");
  std::vector<std::string> readonly_paths;
  for (const auto& r : req.readonly_paths) {
    fs::path rel = fs::path(r).lexically_normal();
    if (!rel.empty() && !rel.has_filename()) rel = rel.parent_path();  // ".paperboat/"
    if (rel.empty() || rel.has_root_path() || rel == "." || rel == ".." || rel.has_parent_path() ||
        r.find_first_of(":,") != std::string::npos)
      throw std::runtime_error("readonly_paths: \"" + r + "\" is not a name directly in the project");
    const fs::path at = project / rel;
    std::error_code ec;
    const auto st = fs::symlink_status(at, ec);
    if (fs::is_symlink(st)) throw std::runtime_error("readonly_paths: \"" + r + "\" is a symbolic link; name the folder itself");
    if (!fs::exists(st)) continue;
    if (std::ranges::find(readonly_paths, rel.generic_string()) == readonly_paths.end()) readonly_paths.push_back(rel.generic_string());
  }

  std::ostringstream key;
  key << m->id() << '|' << m->image() << '|' << req.mode << '|' << backend->name() << '|' << project.string() << '|' << to_json(req.policy).dump()
      << (req.readonly ? "|readonly" : "") << (user ? "|user" : "")
      << (source.empty() ? "" : "|source:" + source.string());
  for (const auto& r : readonly_paths) key << "|ro:" << r;

  // A warm station-mode instance for the same key is reused; one still starting is waited for.
  if (req.mode == "station" && !req.own) {
    std::set<std::string> unknown;  // idle, and podman can't say: start another, and leave it to tick()
    for (;;) {
      const auto it = std::ranges::find_if(leases_, [&](const auto& kv) {
        const Lease& l = *kv.second;
        return l.key == key.str() && !unknown.contains(l.id) && (l.state == "running" || l.state == "idle" || l.state == "starting");
      });
      if (it == leases_.end()) break;
      Lease* lease = it->second.get();
      if (lease->state == "idle") {
        // Is it still up? Asked outside the lock (podman ps can take seconds, pb#109), so it is looked up again.
        const std::string id = lease->id, on = lease->backend, instance = lease->instance.name;
        lock.unlock();
        const auto up = instance_running(on, instance);
        lock.lock();
        const auto now = leases_.find(id);
        if (now == leases_.end() || now->second->state != "idle") continue;  // taken or ended meanwhile: look again
        if (!up) {
          unknown.insert(id);
          continue;
        }
        if (!*up) {  // ended since its release (a shutdown): never handed out
          std::unique_ptr<Lease> dead = std::move(now->second);
          leases_.erase(now);
          lock.unlock();
          stop_lease(*dead, "exited");
          lock.lock();
          continue;
        }
        lease = now->second.get();
      }
      lease->holders.insert(client);
      if (lease->state == "starting") started_.wait(lock, [&] { return lease->state != "starting"; });
      if (lease->state == "failed") {  // the start it waited for failed; the last one out removes it
        lease->holders.erase(client);
        const std::string error = lease->error;
        if (lease->holders.empty()) leases_.erase(lease->id);
        throw std::runtime_error(error);
      }
      lease->state = "running";
      later({{"event", "lease.acquired"}, {"lease", lease->id}, {"runtime", lease->runtime}, {"reused", true}});
      return to_json(*lease);
    }
  }

  auto lease = std::make_unique<Lease>();
  Lease& l = *lease;
  std::ostringstream id;
#ifndef _WIN32
  id << std::hex << getpid() << '-' << ++next_;
#else
  id << std::hex << ++next_;
#endif
  l.id = id.str();
  l.key = key.str() + (req.own ? "|own:" + l.id : "");
  l.own = req.own;
  l.runtime = m->id();
  l.manifest = std::shared_ptr<const Manifest>(cat, m);
  l.mode = req.mode;
  l.owner = req.owner.empty() ? "unknown" : req.owner;
  l.backend = backend->name();
  l.why_native = why_native;
  l.project = project;
  l.policy = req.policy;
  l.readonly = req.readonly;
  // what is kept: a container keeps each (a read-only project already holds them); natively only a read-only project does
  if (backend->name() != "native" || req.readonly) l.readonly_paths = readonly_paths;
  l.digest = m->image_digest;
  l.dir = options_.state / "leases" / l.id;
  l.work = req.work.empty() ? l.dir / "work" : req.work;
  // a runtime whose packages are shared (a Julia depot) has one volume for every project: what one installed, the
  // next finds (and its precompiled code), each project's environment staying in its folder. Any other has one per
  // folder. A read-only lease (an example) reads that volume only, behind one of its own that takes what it adds: it
  // never writes every project's, nor its folder's. Nothing is made for a folder that has none.
  // The user volume (pb#257) holds what is installed once for every folder: the shared one where there is one (Julia's
  // @paperboat environment lives in the depot), else a volume of its own that every other lease reads at /work/user.
  const fs::path volumes = options_.state / "deps" / sanitize(m->name + "-" + major_minor(m->version));
  const fs::path user_volume = volumes / (m->deps_shared ? "shared" : "user");
  const bool shared = m->deps_shared && !project.empty() && !req.readonly && m->mounts_allow("deps");
  std::error_code volume_ec;
  const fs::path behind = m->deps_shared ? user_volume : volumes / project_hash(project);
  const fs::path shared_deps = !project.empty() && req.readonly && m->mounts_allow("shared_deps") &&
                                       (m->deps_shared || fs::is_directory(behind, volume_ec))
                                   ? behind
                                   : fs::path();
  if (m->mounts_allow("deps"))
    l.deps = building ? req.precompile
             : user   ? user_volume
                      : volumes / (shared ? std::string("shared") : project_hash(project) + (req.readonly ? "-ro" : ""));
  // /work/user is the user volume in every lease of a runtime that has one apart (in a user-scope lease too, where it
  // is also the deps): one path names the user's packages everywhere. A shared runtime's is its shared volume.
  const fs::path user_ro = m->deps_shared || !m->mounts_allow("user") ? fs::path() : user_volume;
  l.user = user_ro;
  l.building = building;
  // a shared runtime's read-only lease's own volume only asks: the image goes where every project's leases find it, and
  // its own too. Any other's is built in the lease's own: never in the folder's, which it only reads
  if (!m->precompile.empty() && req.mode != "exec") l.image_in = m->deps_shared && !shared_deps.empty() ? shared_deps : l.deps;
  l.ipc = options_.ipc.empty() ? l.dir / "ipc" : options_.ipc / l.id;
  l.started = Clock::now();
  l.holders.insert(client);
  fs::create_directories(l.ipc);
  fs::create_directories(l.work);
  // with its links resolved, as the system says where a process works: runtime.cancel compares the two (paperboat#1120)
  l.work = fs::canonical(l.work);
  if (!l.deps.empty()) fs::create_directories(l.deps);
  if (!shared_deps.empty()) fs::create_directories(shared_deps);
  if (!user_ro.empty()) fs::create_directories(user_ro);
  if (shared) {  // its projects, one a line, for volumes() (Packages' folders); each once
    const std::string had = read_regular(l.deps / "projects.txt");
    std::istringstream in(had);
    bool listed = false;
    for (std::string line; !listed && std::getline(in, line);) listed = line == project.string();
    if (!listed) write_replacing(l.deps / "projects.txt", had + (had.empty() || had.ends_with('\n') ? "" : "\n") + project.string() + "\n");
  } else if (!project.empty() && !l.deps.empty()) {
    write_replacing(l.deps / "project.txt", project.string() + "\n" + mount_point(project).string() + "\n");
  }

  LaunchSpec spec;
  spec.manifest = m;
  spec.mode = req.mode;
  spec.command = req.command;
  spec.name = "pb-" + sanitize(m->name) + "-" + sanitize(m->version) + "-" + project_hash(project) + "-" + sanitize(l.id);
  spec.project = project;
  spec.deps = l.deps;
  spec.shared_deps = shared_deps;
  spec.user = user_ro;
  spec.source = source;
  if (m->mounts_allow("work")) spec.work = l.work;
  if (m->mounts_allow("ipc")) spec.ipc = l.ipc;
  spec.relayed = backend->relays() && !spec.ipc.empty();
  if (spec.relayed) l.inner_ipc = m->mounts.at("ipc");
  spec.policy = req.policy;
  spec.background = building;
  if (!l.image_in.empty()) spec.precompile_request = kRequest + backend->name();
  spec.readonly = req.readonly;
  spec.readonly_paths = readonly_paths;
  if (backend->name() != "native" && options_.system != "linux") {
    // a part of a package volume built for one system (a Python venv): the container's is <name>-linux, mounted over
    // the host's own, which stays for the host's native sessions (paperboat#1)
    const std::vector<std::tuple<fs::path, std::string, bool>> volumes_mounted = {
        {spec.deps, "deps", false}, {spec.shared_deps, "shared_deps", true}, {spec.user, "user", true}};
    // Beside the volume, never in it: a session writes its volume, and a link it left there would take the next
    // lease's mount anywhere. <state>/deps-linux/<runtime>/<volume>/<name>
    for (const auto& name : m->deps_per_system)
      for (const auto& [host, mount, ro] : volumes_mounted) {
        if (host.empty() || !m->mounts.contains(mount)) continue;
        fs::path linux_dir = linux_beside(host) / name;
        std::error_code ec;
        if (mount == "shared_deps" && !m->deps_shared) {
          // the folder's, behind a read-only lease's own: nothing is made in it or beside it. Where it has no container's
          // part yet, an empty folder of the lease's hides the host's own, which isn't for this system
          if (!fs::is_directory(fs::symlink_status(host / name, ec))) continue;
          if (!fs::exists(fs::symlink_status(linux_dir, ec))) linux_dir = l.dir / "none";
        }
        fs::create_directories(linux_dir, ec);
        if (!fs::is_directory(fs::symlink_status(linux_dir, ec)))
          throw std::runtime_error(linux_dir.string() + " isn't a folder: remove it, and it is made again");
        // the mount point, in the volume: the engine can't make it in a read-only one. Made only where nothing is.
        if (!fs::exists(fs::symlink_status(host / name, ec))) fs::create_directory(host / name, ec);
        spec.overlays.push_back({linux_dir, m->mounts.at(mount) + "/" + name, ro, host / name});
      }
  }
#ifdef __linux__
  struct statfs sf{};
  spec.project_on_fuse = !project.empty() && statfs(project.c_str(), &sf) == 0 && sf.f_type == 0x65735546;  // FUSE_SUPER_MAGIC
#endif
  spec.log = l.dir / "log.txt";
  if (m->mounts_allow("lib") && fs::is_directory(m->lib_dir())) {
    // The daemon's own copy: relabelled for containers on SELinux, never the user's (or the
    // installation's) files, and unchanged under a running instance if paperboat is updated.
    spec.lib = options_.state / "lib" / sanitize(m->id());
    if (!libs_copied_.contains(m->id())) {
      std::error_code ec;
      fs::remove_all(spec.lib, ec);
      fs::create_directories(spec.lib);
      fs::copy(m->lib_dir(), spec.lib, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
      if (ec) throw std::runtime_error("cannot copy " + m->lib_dir().string() + ": " + ec.message());
      // with their times: Julia before 1.11 tells by them whether an image is of this source
      for (const auto& f : fs::recursive_directory_iterator(m->lib_dir(), ec))
        if (f.is_regular_file(ec)) fs::last_write_time(spec.lib / f.path().lexically_relative(m->lib_dir()), f.last_write_time(ec), ec);
      libs_copied_.insert(m->id());
    }
  }
  if (building) spec.command = expand(m->precompile, {{"lib", backend->name() == "native" ? spec.lib.string() : m->mounts.at("lib")}});
  spec.labels = {{"paperboat.daemon", options_.daemon_id}, {"paperboat.lease", l.id}, {"paperboat.runtime", m->id()}, {"paperboat.mode", req.mode}, {"paperboat.owner", l.owner}, {"paperboat.digest", m->image_digest}};
  l.instance.name = spec.name;
  l.isolation = backend->name() == "native"
                    ? std::vector<std::string>{req.readonly ? "native: environment cleaned, project read-only (" +
                                                                  ReadOnlyProject::mechanism() + ")"
                                               : readonly_paths.empty()
                                                   ? "native: environment cleaned, no sandbox"
                                                   : "native: environment cleaned, no sandbox (readonly_paths not kept)"}
                    : isolation_flags(spec, backend->name(), availability(backend->name()).selinux,
                                      availability(backend->name()).rootless);
  for (const auto& w : req.policy.weakened()) later({{"event", "policy.weakened"}, {"lease", l.id}, {"runtime", l.runtime}, {"what", w}});
  if (options_.pbr)
    if (auto pbr = LeaseSocket::make(l, spec)) {
      spec.pbr = true;
      l.pbr = options_.pbr(std::move(pbr));
    }
  leases_[l.id] = std::move(lease);

  const std::string lease_id = l.id;
  const fs::path lease_dir = l.dir;
  Check check;  // the folder check, chosen just before the start (after the pull: a probe isn't left there meanwhile)
  // Pull and start outside the lock: a pull can take minutes, a start about a second.
  lock.unlock();
  later.flush();
  std::string error, verified, emulated;
  bool retry = false;
  Instance instance;
  try {
    // The image is pulled by its sha256 digest, which fixes its content. Its signer is checked once, in CI, when the
    // digest is pinned (scripts/check_runtime_signers.py), never on a user's machine: no cosign here (pb#300)
    verified = backend->name() == "native" ? "native" : m->pinned() ? "digest"
                                                                    : "unpinned";
    if (!backend->has_image(*m)) {
      if (building) throw std::runtime_error(m->id() + "'s image is gone from " + backend->name());
      emit({{"event", "runtime.pulling"}, {"runtime", m->id()}, {"backend", backend->name()}});
      const auto r = backend->pull(*m);
      if (!r.ok()) {  // never run natively behind the user's back: the download failed, and the engine's last line says why
        std::string why = r.stderr_text;
        while (!why.empty() && std::isspace(static_cast<unsigned char>(why.back()))) why.pop_back();
        if (const auto nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
        if (why.empty()) why = "exit " + std::to_string(r.exit_code);
        emit({{"event", "runtime.pull_failed"}, {"runtime", m->id()}, {"backend", backend->name()}, {"error", why}});
        throw std::runtime_error("pull of " + m->image() + " failed: " + why);
      }
      emit({{"event", "runtime.pulled"}, {"runtime", m->id()}, {"backend", backend->name()}, {"digest", m->image_digest}});
    }
    if (backend->name() != "native") {  // nothing runs emulated without saying so
      const std::string image_key = backend->name() + " " + m->image();
      std::string arch;
      {
        std::lock_guard tl(told_mutex_);
        if (const auto it = image_arch_.find(image_key); it != image_arch_.end()) arch = it->second;
      }
      if (arch.empty() && !(arch = backend->image_arch(*m)).empty()) {
        std::lock_guard tl(told_mutex_);
        image_arch_[image_key] = arch;
      }
      const std::string host = availability(backend->name()).arch;
      if (!arch.empty() && !host.empty() && arch != host) emulated = arch + " on " + host;
    }
    if (backend->name() != "native" && check_folders()) {
      choose_checks(spec, project, source, req.readonly, lease_id, lease_dir, check);
      // the lease holds its probes before the start: a paperboatd stopped meanwhile (stop_all) removes them with it
      std::lock_guard held(mutex_);
      if (const auto it = leases_.find(lease_id); it != leases_.end()) it->second->probes = check.probes;
    }
    try {
      instance = backend->start(spec);
    } catch (const std::exception& e) {
      // a folder the machine shares that it can't find yet: one removed and made again at the same path, which podman's
      // machine sees about 5 s later ("statfs <folder>: no such file or directory" meanwhile). Looked for once more.
      const std::string said = e.what();
      const auto in_share = [&](const fs::path& folder) {
        for (const auto& share : backend->machine_shares()) {
          const std::string host = share.substr(0, share.find(':'));
          if (!host.empty() && (folder.string() == host || folder.string().starts_with(host + "/"))) return true;
        }
        return false;
      };
      const bool late = std::ranges::any_of(std::vector<fs::path>{spec.project, spec.source}, [&](const fs::path& folder) {
        return !folder.empty() && said.find("statfs " + folder.string() + ":") != std::string::npos && in_share(folder);
      });
      if (!late) throw;
      std::this_thread::sleep_for(options_.share_wait);
      instance = backend->start(spec);
    }
    if (on_instance) on_instance(instance, *backend, true);
  } catch (const std::exception& e) {
    error = e.what();
    // On a VM host an engine stopped after it was probed (`colima stop`) fails its pull or start: probed again, and if it
    // no longer runs, that is kept and the order gone through once more, natively saying why
    if (!again && backend->name() != "native" && options_.system != "linux") {
      const Availability now = probe_engine(backend->name(), *backend);
      if (!now.ok) {
        set_availability(backend->name(), now);
        retry = true;
      }
    }
    // podman machine refuses a folder it doesn't share at the start ("statfs <folder>: no such file or directory"),
    // where Colima mounts it empty: the same sentence as the check's (paperboat#1)
    for (const auto& folder : check.folders)
      if (error.find("statfs " + folder.string() + ":") != std::string::npos)
        error = not_shared(m->name + " " + m->version, backend->name(), {folder}, backend->machine_shares());
  }
  // a helper the engine didn't find (its download's or its start's failure): what to do, not the engine's words (pb#388)
  std::optional<NotOnPath> missing;
  if (const std::string program = backend->missing_program(error); !program.empty()) {
    missing.emplace(program, error);
    error = missing->what();
  }
  lock.lock();
  Lease& done = *leases_.at(spec.labels["paperboat.lease"]);
  if (!error.empty()) {
    done.state = "failed";
    done.error = error;
    later({{"event", "runtime.failed"}, {"lease", done.id}, {"runtime", done.runtime}, {"error", error}});
    std::error_code ec;
    for (const auto& p : check.probes) fs::remove(p, ec);
    fs::remove(lease_dir / "probes.txt", ec);
    fs::remove_all(done.dir, ec);
    fs::remove_all(done.ipc, ec);
    done.holders.erase(client);
    if (done.holders.empty()) leases_.erase(done.id);  // else the last waiter removes it
    started_.notify_all();
    if (retry) {
      lock.unlock();
      later.flush();
      return acquire_once(req, client, true);
    }
    if (missing) throw *missing;
    throw std::runtime_error(error);
  }
  done.instance = instance;
  done.verified = verified;
  done.checked = check.folders;
  done.check_entries = check.entries;
  done.probes = check.probes;
  done.emulated = emulated;
  if (spec.relayed && spec.mode != "exec")  // a session's or a station's socket, relayed once the runtime listens
    done.relay = std::make_shared<ExecRelay>(backend->exec_command(instance.name, {}), done.ipc / "runtime.sock",
                                             done.inner_ipc + "/runtime.sock",
                                             [](const std::string& line) { std::cerr << "paperboatd: " << line << std::endl; });
  done.state = "running";
  started_.notify_all();
  later({{"event", "runtime.started"}, {"lease", done.id}, {"runtime", done.runtime}, {"backend", done.backend}, {"instance", done.instance.name}, {"mode", done.mode}, {"owner", done.owner}, {"why_native", done.why_native}, {"emulated", done.emulated}});
  json out = to_json(done);
  const std::vector<fs::path> probes = check.probes;
  lock.unlock();
  later.flush();

  if (!emulated.empty()) {  // once per runtime: "julia runs emulated (amd64 on this arm64 Mac): slower"
    bool first = false;
    {
      std::lock_guard tl(told_mutex_);
      first = told_.insert("emulated " + m->id() + " " + backend->name()).second;
    }
    if (first) {
      const auto on = emulated.find(" on ");
      const std::string where = options_.system == "macos" ? "Mac" : "computer";
      emit({{"event", "runtime.emulated"}, {"lease", lease_id}, {"runtime", m->id()}, {"backend", backend->name()}, {"emulated", emulated}, {"message", m->name + " runs emulated (" + emulated.substr(0, on) + " on this " + emulated.substr(on + 4) + " " + where + "): slower"}});
    }
  }
  if (!probes.empty()) {  // removed once the container's check has run, whatever it found
    const auto until = Clock::now() + options_.check_wait;
    const auto probe_argv = backend->exec_command(instance.name, {"test", "-e", "/tmp/.paperboat-checked"});
    while (!probe_argv.empty() && Clock::now() < until) {
      if (ProcessRunner::run_sync(probe_argv, {}, {}, std::chrono::seconds(10)).ok()) break;
      if (const auto up = instance_running(backend->name(), instance.name); up && !*up) break;  // it ended: the check failed
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::error_code ec;
    for (const auto& p : probes) fs::remove(p, ec);
    std::lock_guard relock(mutex_);
    if (const auto it = leases_.find(lease_id); it != leases_.end()) {
      it->second->probes.clear();
      fs::remove(it->second->dir / "probes.txt", ec);
    }
  }
  if (!spec.overlays.empty() && req.mode != "exec") tell_native_only(*m, spec, lease_id);
  // last: the holder knows its lease before it can be told the lease ended
  if (req.mode == "exec") watch(*backend, instance.name);
  return out;
}

void Manager::watch(Backend& b, const std::string& instance) {
  auto wait = b.waiter(instance);
  if (!wait) return;
  std::thread([exits = exits_, wait = std::move(wait)] {
    wait();
    std::lock_guard lock(exits->mutex);
    exits->seen = true;
    exits->cv.notify_all();
  }).detach();
}

bool Manager::wait_exit(std::chrono::milliseconds for_) {
  std::unique_lock lock(exits_->mutex);
  exits_->cv.wait_for(lock, for_, [&] { return exits_->seen; });
  return std::exchange(exits_->seen, false);
}

namespace {

// The packages a Python venv holds, by its dist-info folders (PEP 376), named as pip compares them; pip, setuptools and
// wheel, which every venv has, left out. requested: only those installed by name (pip's REQUESTED, PEP 376), not what
// they brought with them
std::set<std::string> venv_packages(const fs::path& venv, bool requested = false) {
  std::set<std::string> out;
  std::error_code ec;
  for (const auto& lib : fs::directory_iterator(venv / "lib", ec))
    for (const auto& e : fs::directory_iterator(lib.path() / "site-packages", ec)) {
      const std::string n = e.path().filename().string();
      if (!n.ends_with(".dist-info")) continue;
      if (requested && !fs::exists(e.path() / "REQUESTED", ec)) continue;
      std::string name = n.substr(0, n.find('-'));
      std::ranges::transform(name, name.begin(), [](unsigned char c) { return c == '_' || c == '.' ? '-' : static_cast<char>(std::tolower(c)); });
      if (name != "pip" && name != "setuptools" && name != "wheel") out.insert(name);
    }
  return out;
}

}  // namespace

void Manager::choose_checks(LaunchSpec& spec, const fs::path& project, const fs::path& source, bool readonly, const std::string& lease,
                            const fs::path& lease_dir, Check& check) {
  // The folder check (paperboat#1): a folder the engine's VM doesn't share mounts empty, with no error. The first entry
  // the folder gives (not sorted: a folder of 400,000 files is read once; a broken link counts) must
  // be seen in the container, its name an argument; a name that isn't UTF-8 is passed over. Only an empty folder that
  // can be written gets a probe, removed once the check has run. One that can't be listed isn't checked.
  const Manifest& m = *spec.manifest;
  const std::vector<std::tuple<fs::path, std::string, bool>> folders = {{project, "project", readonly}, {source, "source", true}};
  for (const auto& [folder, mount, ro] : folders) {
    if (folder.empty() || !m.mounts.contains(mount)) continue;
    std::error_code ec;
    std::string first;
    bool listed_ok = true, any = false;
    fs::directory_iterator it(folder, ec), end;
    if (ec) listed_ok = false;
    for (; listed_ok && it != end; it.increment(ec)) {
      if (ec) {
        listed_ok = false;
        break;
      }
      any = true;
      if (const std::string n = it->path().filename().string(); text::valid_utf8(n)) {
        first = n;
        break;
      }
    }
    if (!listed_ok || (any && first.empty())) continue;  // can't be listed, or no name it can pass
    if (first.empty()) {
#ifndef _WIN32
      if (ro || ::access(folder.c_str(), W_OK) != 0) continue;  // empty and not to be written: not checked
#else
      if (ro) continue;
#endif
      first = ".paperboat-probe-" + lease;
      const fs::path probe = folder / first;
      if (!write_replacing(probe, "")) continue;
      check.probes.push_back(probe);
      fs::create_directories(lease_dir, ec);
      std::string listed;
      for (const auto& p : check.probes) listed += p.string() + "\n";
      write_replacing(lease_dir / "probes.txt", listed);  // for the reap, if paperboatd dies
    }
    spec.checks.push_back(m.mounts.at(mount) + "/" + first);
    check.folders.push_back(folder);
    check.entries.push_back(folder / first);
  }
}

void Manager::tell_native_only(const Manifest& m, const LaunchSpec& spec, const std::string& lease) {
  // what was added natively (the Mac's venv) and the container's venv lacks: said once, never installed, no network
  std::vector<std::string> missing;
  for (const auto& o : spec.overlays) {
    // what the user added natively, against everything the container's venv holds (a dependency there counts)
    const auto here = venv_packages(o.own, true), there = venv_packages(o.host);
    for (const auto& p : here)
      if (!there.contains(p) && std::ranges::find(missing, p) == missing.end()) missing.push_back(p);
  }
  if (missing.empty()) return;
  std::string key = "native-only " + m.id() + " " + spec.project.string();
  for (const auto& p : missing) key += " " + p;
  {
    std::lock_guard tl(told_mutex_);
    if (!told_.insert(key).second) return;
  }
  const std::string kind = m.packages ? m.packages->kind : std::string();
  const std::string add = kind.empty() ? "paperboat package add " + m.name : "paperboat addon add " + kind;
  std::string commands;  // one for each package: the command takes one
  for (const auto& p : missing) commands += (commands.empty() ? "" : " && ") + add + " " + p;
  const std::string where = options_.system == "macos" ? "on this Mac" : "on this computer";
  emit({{"event", "packages.native_only"}, {"lease", lease}, {"runtime", m.id()}, {"project", spec.project.string()}, {"packages", missing}, {"message", listed(missing, "and") + (missing.size() == 1 ? " was" : " were") + " added for sessions " + where + ", not for containers: " + commands}});
}

std::optional<bool> Manager::instance_running(const std::string& backend, const std::string& instance) {
  Backend* b = backend_named(backend);
  if (!b) return false;
  const auto instances = listing(*b);
  if (!instances) return std::nullopt;
  for (const auto& i : *instances)
    if (i.name == instance) return i.state == "running";
  return false;
}

std::optional<std::vector<Instance>> Manager::listing(Backend& b) {
  auto out = b.list();
  int failed = 0;
  bool changed;
  {
    std::lock_guard lock(unlisted_mutex_);
    if (out) changed = unlisted_.erase(b.name()) > 0;
    else changed = (failed = ++unlisted_[b.name()]) == 1;
  }
  if (changed) emit({{"event", out ? "backend.listed" : "backend.unlisted"}, {"backend", b.name()}});
  if (failed == kUnlistedLimit) emit({{"event", "backend.unavailable"}, {"backend", b.name()}, {"reason", unavailable(b.name())}});
  return out;
}

void Manager::set_availability(const std::string& name, const Availability& a) {
  {
    std::lock_guard lock(availability_mutex_);
    availability_[name] = a;
    if (a.ok) engine_notes_.erase(name);
  }
  // an engine that answers its probe again lists again: its failed listings are forgotten
  if (a.ok) {
    std::lock_guard lock(unlisted_mutex_);
    unlisted_.erase(name);
  }
}

Availability Manager::availability(const std::string& backend) const {
  std::lock_guard lock(availability_mutex_);
  const auto it = availability_.find(backend);
  return it == availability_.end() ? Availability{} : it->second;
}

std::string Manager::unavailable(const std::string& name) {
  const Availability a = availability(name);
  if (!a.ok) return a.detail;
  std::lock_guard lock(unlisted_mutex_);
  const auto it = unlisted_.find(name);
  if (it == unlisted_.end() || it->second < kUnlistedLimit) return "";
  return "its last " + std::to_string(it->second) + " listings of its instances (" + name + " ps) failed or timed out; it is used again once one works";
}

std::string Manager::not_shared(const std::string& runtime, const std::string& backend, const std::vector<fs::path>& folders,
                                const std::vector<std::string>& shares) const {
  std::vector<std::string> names;
  for (const auto& f : folders) names.push_back(f.string());
  const std::string what = listed(names, "or");
  const std::string vm = availability(backend).vm;
  const std::string who = vm == "podman machine" ? "podman's machine" : vm.empty() ? backend + "'s VM"
                                                                                   : vm;
  // First the move every engine shares: the home folder. Then the engine's own way, with what it costs (podman machine
  // init -v replaces the default shares, and a machine can't be made again while it exists)
  std::string how = "move it under your home folder, which " + who + " shares";
  if (vm == "Colima")
    how +=
        ", or list it under `mounts:` in ~/.colima/default/colima.yaml beside your home folder (a list there replaces the "
        "default one), then run `colima restart`";
  else if (vm == "podman machine") {
    // the command only with the machine's own default shares: without them it would share this folder alone. Each path
    // quoted for a shell.
    const auto quoted = [](const std::string& x) {
      if (x.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/._-:+@%,") == std::string::npos) return x;
      std::string q = "'";
      for (const char c : x) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
      return q + "'";
    };
    if (shares.empty())
      how +=
          ", or make the machine again sharing it beside its default shares (`podman machine rm` removes the machine and "
          "every image in it)";
    else {
      std::string v;
      for (const auto& share : shares) v += " -v " + quoted(share);
      for (const auto& n : names) v += " -v " + quoted(n + ":" + n);
      how +=
          ", or make the machine again sharing it: `podman machine rm` (it removes the machine and every image in it), then "
          "`podman machine init" +
          v + "`";
    }
  } else if (vm == "Docker Desktop")
    how += ", or add it in Docker Desktop's Settings › Resources › File sharing";
  return runtime + " can't see " + what + ": " + who + " doesn't share it with its containers; " + how;
}

void Manager::stop_lease(Lease& l, const std::string& why) {
  {
    std::error_code ec;
    for (const auto& p : l.probes) fs::remove(p, ec);
  }
  l.relay.reset();  // its clients read EOF, and its execs end before the container does
  Backend* b = backend_named(l.backend);
  if (b && !l.instance.name.empty()) {
    b->stop(l.instance.name);
    if (on_instance) on_instance(l.instance, *b, false);
  }
  l.pbr.reset();
  note_request(l);  // a station may end before a tick saw it ask
  std::error_code ec;
  fs::remove_all(l.dir, ec);
  fs::remove_all(l.ipc, ec);
  {
    std::lock_guard lock(signal_mutex_);
    signalling_.erase(l.ipc);
  }
  emit({{"event", "runtime.stopped"}, {"lease", l.id}, {"runtime", l.runtime}, {"reason", why}});
}

void Manager::release(const std::string& id, int client, bool stop) {
  Later later{*this, {}};
  std::unique_ptr<Lease> gone;
  {
    std::lock_guard lock(mutex_);
    const auto it = leases_.find(id);
    if (it == leases_.end() || !it->second->holders.erase(client)) return;
    Lease& l = *it->second;
    later({{"event", "lease.released"}, {"lease", l.id}, {"runtime", l.runtime}, {"holders", l.holders.size()}});
    if (!l.holders.empty()) return;
    if (!stop && !l.own && l.mode == "station" && l.state == "running" && options_.idle_timeout.count() > 0) {
      l.state = "idle";
      l.idle_since = Clock::now();
      return;
    }
    gone = std::move(it->second);
    leases_.erase(it);
  }
  later.flush();
  stop_lease(*gone, "released");
}

void Manager::drop_client(int client) {
  std::vector<std::string> held;
  {
    std::lock_guard lock(mutex_);
    for (const auto& [id, l] : leases_)
      if (l->holders.contains(client)) held.push_back(id);
  }
  for (const auto& id : held) release(id, client);
}

void Manager::tick() {
  {
    std::lock_guard lock(probe_mutex_);
    if (!ready_) return;  // no lease yet, and nothing to list before the probe
  }
  std::vector<std::unique_ptr<Lease>> expired;
  std::set<std::string> used;
  // The leases running or idle before the backends are listed: one that starts while they are (its container
  // still being created) is missing from the list or not running yet, and is not checked until next tick.
  std::set<std::string> listed;
  {
    std::lock_guard lock(mutex_);
    for (auto it = leases_.begin(); it != leases_.end();) {
      Lease& l = *it->second;
      if (l.state == "running" || l.state == "idle") note(l);
      if (l.state == "idle" && seconds_since(l.idle_since) >= static_cast<double>(options_.idle_timeout.count())) {
        expired.push_back(std::move(it->second));
        it = leases_.erase(it);
        continue;
      }
      if (l.state == "running" || l.state == "idle") used.insert(l.backend), listed.insert(l.id);
      ++it;
    }
  }
  {
    std::lock_guard lock(unlisted_mutex_);
    for (const auto& [name, failed] : unlisted_)
      if (failed >= kUnlistedLimit) used.insert(name);  // listed until it answers again, leases or not
  }
  for (auto& l : expired) stop_lease(*l, "idle");

  // Instances that ended on their own: a crash, an OOM kill, a runtime that exited.
  std::map<std::string, Instance> seen;
  for (auto name = used.begin(); name != used.end();) {
    Backend* b = backend_named(*name);
    auto instances = b ? listing(*b) : std::nullopt;
    if (b && !instances) {  // `podman ps` failed or timed out: its leases are unknown, not ended; next tick asks again
      name = used.erase(name);
      continue;
    }
    for (auto& i : instances.value_or(std::vector<Instance>{})) seen[i.name] = std::move(i);
    ++name;
  }
  struct Ended {
    std::string lease, backend;
    Instance instance;
    int code;
  };
  std::vector<Ended> ended;
  std::vector<std::unique_ptr<Lease>> dead;  // idle, nobody holds them: gone at once, never handed out again
  {
    std::lock_guard lock(mutex_);
    for (auto it = leases_.begin(); it != leases_.end();) {
      auto& l = it->second;
      const auto found = used.contains(l->backend) ? seen.find(l->instance.name) : seen.end();
      const bool alive = !listed.contains(l->id) || !used.contains(l->backend) || (found != seen.end() && found->second.state == "running");
      if (l->state == "idle" && !alive) {
        dead.push_back(std::move(l));
        it = leases_.erase(it);
        continue;
      }
      if (l->state == "running" && !alive)
        ended.push_back({l->id, l->backend, l->instance, found == seen.end() ? -1 : found->second.exit_code});
      ++it;
    }
  }
  for (auto& l : dead) stop_lease(*l, "exited");  // a station runtime that ended once released (a shutdown)
  // The instance was kept until here so its exit code and output could be read. The output is read
  // before the lease says it ended: a holder that sees "exited" asks for the logs next and must get them.
  // The lease stays for its holders to see until they release it.
  for (auto& e : ended) {
    Backend* b = backend_named(e.backend);
    const std::string log = b ? b->logs(e.instance.name, 200) : "";
    const auto shares = e.code == kFolderNotShared && b ? b->machine_shares() : std::vector<std::string>{};
    Later later{*this, {}};
    {
      std::lock_guard lock(mutex_);
      if (const auto it = leases_.find(e.lease); it != leases_.end() && it->second->state == "running") {
        auto& l = it->second;
        // An exec runtime that finished with 0 did its job; anything else ending on its own failed.
        l->state = e.code == 0 && l->mode == "exec" ? "exited" : "failed";
        l->error = l->state == "exited" ? "" : l->runtime + " exited" + (e.code >= 0 ? " with code " + std::to_string(e.code) : "") + (e.code == 137 ? " (killed: out of memory or SIGKILL)" : "");
        if (e.code == kFolderNotShared && !l->checked.empty()) {
          const std::string rt = l->manifest->name + " " + l->manifest->version;
          // an entry gone meanwhile (a lock file) is no unshared folder: said as it is
          std::string gone;
          for (const auto& entry : l->check_entries) {
            std::error_code ec;
            if (!entry.filename().string().starts_with(".paperboat-probe-") && !fs::exists(fs::symlink_status(entry, ec))) gone = entry.string();
          }
          l->error = gone.empty() ? not_shared(rt, l->backend, l->checked, shares)
                                  : rt + " didn't start: " + gone +
                                        " was removed while its container started, so its folder couldn't be "
                                        "checked; start it again";
        }
        l->last_log = log;
        later({{"event", "runtime.exited"}, {"lease", e.lease}, {"runtime", l->runtime}, {"exit_code", e.code}, {"state", l->state}, {"error", l->error}});
      }
    }
    later.flush();
    if (b) {
      b->stop(e.instance.name);
      if (on_instance) on_instance(e.instance, *b, false);
    }
  }
  build_images();
}

// ── the runtimes' precompiled images (paperboat#661) ──

void Manager::note(Lease& l) {
  // an lstat: a link, a fifo or a folder there asks for nothing, and what it says is read when a build starts
  std::error_code ec;
  if (l.image_in.empty() || l.image_asked || l.mode == "exec") return;
  const fs::path request = l.deps / (kRequest + l.backend);
  if (!fs::is_regular_file(fs::symlink_status(request, ec))) return;
  l.image_asked = true;  // once a lease: what can't be built now is asked again by the next
  if (std::ranges::none_of(wanted_, [&](const Wanted& w) { return w.request == request; }))
    wanted_.push_back({l.runtime, l.backend, l.image_in, request, options_.now()});
}

void Manager::note_request(Lease& l) {
  std::lock_guard lock(mutex_);
  note(l);
}

void Manager::build_images() {
  if (build_) {
    std::string state, error, log;
    {
      std::lock_guard lock(mutex_);
      const auto it = leases_.find(build_->lease);
      if (it == leases_.end()) return;  // stopped with every other (stop_all): no failure
      state = it->second->state, error = it->second->error, log = it->second->last_log;
    }
    if (state == "running" && options_.now() - build_->since < options_.precompile_limit) return;
    if (state == "running") error = "it ran for more than " + std::to_string(options_.precompile_limit.count()) + " s";
    // what it said: its error's line, else its last (a stack trace follows an error)
    while (!log.empty() && std::isspace(static_cast<unsigned char>(log.back()))) log.pop_back();
    const auto said = log.rfind("\nERROR: ");
    if (const auto from = said != std::string::npos ? said : log.rfind('\n'); from != std::string::npos) log.erase(0, from + 1);
    log.resize(std::min(log.size(), log.find('\n')));
    release(build_->lease, kOwnClient, true);
    finish_build(state == "exited", log.empty() || state == "running" ? error : error + ": " + log);
  }
  for (;;) {
    Wanted w;
    {
      std::lock_guard lock(mutex_);
      if (wanted_.empty()) return;
      const bool runs = std::ranges::any_of(leases_, [](const auto& l) { return l.second->mode != "exec" && (l.second->state == "starting" || l.second->state == "running"); });
      if (runs && options_.now() - wanted_.front().asked < options_.precompile_after) return;
      w = wanted_.front();  // kept until its build holds a lease: empty() says no meanwhile
    }
    const bool started = start_build(w);
    std::lock_guard lock(mutex_);
    wanted_.erase(wanted_.begin());
    if (started) return;
  }
}

bool Manager::start_build(const Wanted& w) {
  const auto no = [&](const std::string& why) {
    bool first;
    {
      std::lock_guard tl(told_mutex_);
      first = told_.insert("precompile " + w.request.string() + " " + why).second;
    }
    if (first) emit({{"event", "precompile.skipped"}, {"runtime", w.runtime}, {"backend", w.backend}, {"reason", why}});
    return false;
  };
  const std::string asked = read_regular(w.request, 4096);  // which Julia, flags, CPU and source: only compared
  if (asked.empty()) return false;
  std::error_code ec;
#ifndef _WIN32
  if (::access(w.depot.c_str(), W_OK) != 0) return no(w.depot.string() + " can't be written");
#endif
  if (const auto space = fs::space(w.depot, ec); ec || space.available < options_.precompile_room)
    return no("the disk of " + w.depot.string() + " is almost full");

  Build b;
  b.runtime = w.runtime;
  b.backend = w.backend;
  b.asked = asked;
  b.request = w.request;
  b.key = sha256_hex((w.backend == "native" ? "native " : "container ") + w.depot.string() + "\n" + asked);
  const fs::path dir = options_.state / "precompile";
  fs::create_directories(dir, ec);
#ifndef _WIN32
  b.lock = ::open((dir / (project_hash(w.depot) + ".lock")).c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (b.lock < 0) return no(dir.string() + " can't be written");
  if (::flock(b.lock, LOCK_EX | LOCK_NB) != 0) {  // another paperboatd builds in this volume
    ::close(b.lock);
    return false;
  }
#endif
  const json tried = read_tries(dir / "tries.json");
  if (const auto t = tried.find(b.key); t != tried.end()) {
    const std::int64_t since = options_.wall() - (*t)["at"].get<std::int64_t>();
    const std::int64_t wait = (*t)["times"].get<int>() > 1 ? 24 * 3600 : options_.precompile_again.count();
    if (since >= 0 && since < wait) {
#ifndef _WIN32
      ::close(b.lock);
#endif
      return no((*t)["ok"].get<bool>() ? "the one built last isn't loaded" : "its last build failed");
    }
  }
  b.since = options_.now();
  build_ = b;
  const auto cat = catalog();
  const Manifest* m = cat->resolve(w.runtime);
  AcquireRequest r;
  r.runtime = w.runtime;
  r.mode = "exec";
  r.command = m ? m->precompile : std::vector<std::string>{};
  r.scope = "user";
  r.backend = w.backend;
  r.owner = "paperboatd";
  r.precompile = w.depot;
  try {
    build_->lease = acquire_once(r, kOwnClient, true)["id"].get<std::string>();
  } catch (const NoBackend&) {  // the engine stopped meanwhile: no fault of the build's
#ifndef _WIN32
    ::close(b.lock);
#endif
    build_.reset();
    return false;
  } catch (const std::exception& e) {
    finish_build(false, e.what());
    return false;
  }
  emit({{"event", "precompile.started"}, {"runtime", w.runtime}, {"backend", w.backend}, {"lease", build_->lease}});
  return true;
}

void Manager::finish_build(bool ok, const std::string& why) {
  const Build b = *build_;
  build_.reset();
  const fs::path file = options_.state / "precompile" / "tries.json";
  json tried = read_tries(file);
  const std::int64_t now = options_.wall();
  const int times = tried.contains(b.key) ? tried[b.key]["times"].get<int>() : 0;
  for (auto it = tried.begin(); it != tried.end();)  // what no runtime asked for in a month is forgotten
    it = now - (*it)["at"].get<std::int64_t>() > 30 * 24 * 3600 ? tried.erase(it) : std::next(it);
  tried[b.key] = {{"at", now}, {"times", std::min(times + 1, 1000)}, {"ok", ok}};
  write_replacing(file, tried.dump() + "\n");
  // answered: asked again only by a runtime that starts from now on and can't load it
  std::error_code ec;
  if (ok && read_regular(b.request, 4096) == b.asked) fs::remove(b.request, ec);
#ifndef _WIN32
  if (b.lock >= 0) ::close(b.lock);
#endif
  json e = {{"event", ok ? "precompile.done" : "precompile.failed"}, {"runtime", b.runtime}, {"backend", b.backend}, {"seconds", std::chrono::duration<double>(options_.now() - b.since).count()}};
  if (!ok) e["error"] = why;
  emit(e);
}

std::vector<std::string> Manager::reap_engine(Backend& b, const std::function<bool(const std::string&)>& daemon_alive) {
  std::vector<std::string> removed;
  for (const auto& i : listing(b).value_or(std::vector<Instance>{})) {  // unlisted: nothing reaped, and said
    const auto it = i.labels.find("paperboat.daemon");
    if (it == i.labels.end() || it->second == options_.daemon_id || daemon_alive(it->second)) continue;
    b.stop(i.name);
    removed.push_back(i.name);
    emit({{"event", "runtime.reaped"}, {"instance", i.name}, {"backend", b.name()}, {"daemon", it->second}});
  }
  return removed;
}

std::vector<std::string> Manager::reap(const std::function<bool(const std::string&)>& daemon_alive) {
  wait_probed();
  {
    std::lock_guard one(machine_mutex_);
    daemon_alive_ = daemon_alive;  // an engine whose machine is stopped now is reaped once it is started
  }
  std::vector<std::string> removed;
  for (auto& b : backends_) {
    if (!availability(b->name()).ok) continue;
    for (auto& name : reap_engine(*b, daemon_alive)) removed.push_back(std::move(name));
  }
  // Lease folders no live lease owns (a previous daemon's). One of another daemon that still runs (its socket's folder
  // went, so this one was started) is in use: its job's results can be in it (#947).
  const auto another_runs = [&](const std::string& lease) {  // "<its daemon's pid in hex>-<n>" (acquire)
    int pid = 0;
    const char* const end = lease.data() + lease.size();
    const auto [at, bad] = std::from_chars(lease.data(), end, pid, 16);
    if (bad != std::errc() || at == end || *at != '-') return false;
    const std::string id = options_.daemon_id.substr(0, options_.daemon_id.rfind(':') + 1) + std::to_string(pid);
    return id != options_.daemon_id && daemon_alive(id);
  };
  std::error_code ec;
  for (const auto& dir : {options_.state / "leases", options_.ipc})
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      const std::string id = e.path().filename().string();
      if (another_runs(id)) continue;
      std::lock_guard lock(mutex_);
      if (leases_.contains(id)) continue;
      // a folder check's probes in the user's folders: never left there. Read only from the lease folders under the
      // state, which no runtime can write, and only a regular file (an ipc folder is the runtime's: a fifo there would
      // hold this paperboatd for good)
      if (dir == options_.state / "leases") {
        std::istringstream probes(read_regular(e.path() / "probes.txt"));
        for (std::string p; std::getline(probes, p);)
          if (fs::path(p).filename().string().starts_with(".paperboat-probe-") && fs::is_regular_file(fs::symlink_status(p, ec)))
            fs::remove(p, ec);
      }
      fs::remove_all(e.path(), ec);
    }
  return removed;
}

void Manager::stop_all() {
  std::map<std::string, std::unique_ptr<Lease>> all;
  {
    std::lock_guard lock(mutex_);
    all.swap(leases_);
  }
  for (auto& [id, l] : all) stop_lease(*l, "daemon stopping");
}

bool Manager::empty() const {
  std::lock_guard lock(mutex_);
  return leases_.empty() && wanted_.empty();  // an image asked for is built before paperboatd exits idle
}

std::size_t Manager::running() const {
  std::lock_guard lock(mutex_);
  return static_cast<std::size_t>(std::ranges::count_if(leases_, [](const auto& l) { return !l.second->building && (l.second->state == "running" || l.second->state == "starting"); }));
}

json Manager::backends() {
  json out = json::array();
  if (!probed()) {  // hello and ping answer at once: what each can do isn't known yet
    for (auto& b : backends_) out.push_back({{"name", b->name()}, {"available", false}, {"installed", false}, {"detail", "still being probed"}, {"probing", true}, {"rootless", false}, {"selinux", false}, {"listed", true}});
    return out;
  }
  for (auto& b : backends_) {
    const Availability a = availability(b->name());
    const std::string no = unavailable(b->name());
    // podman installed on a Mac with no machine yet: said so, with its command, before a lease first asks for it (its
    // info only fails); asked before the lock, as podman answers
    bool no_machine = false;
    if (!no.empty() && a.installed && options_.system != "linux")
      if (const auto machine = b->machine(); machine && machine->name.empty()) no_machine = true;
    std::lock_guard lock(unlisted_mutex_);
    json row = {{"name", b->name()}, {"available", no.empty()}, {"installed", no.empty() || a.ok || a.installed}, {"detail", no.empty() ? a.detail : no}, {"rootless", a.rootless}, {"selinux", a.selinux}, {"listed", !unlisted_.contains(b->name())}};
    // engine health (paperboat#1): what it runs in, its CPU, and why it can't run now, word for word
    row["vm"] = a.vm;
    row["arch"] = a.arch;
    {
      std::lock_guard alock(availability_mutex_);
      const auto note = engine_notes_.find(b->name());
      row["reason"] = note != engine_notes_.end() ? note->second : no_machine ? no_machine_note(b->name())
                                                               : no.empty()   ? ""
                                                                              : a.reason;
    }
    out.push_back(std::move(row));
  }
  // the machine paperboatd started, which it stops when it exits idle
  if (const auto started = read_machine_record())
    for (auto& row : out)
      if (row["name"] == (*started)["engine"])
        row["machine"] = {{"name", (*started)["machine"]}, {"started_by_paperboatd", true}, {"stops_when_idle", true}};
  return out;
}

json Manager::runtimes(const std::string& only) {
  wait_probed();
  // an engine whose stopped machine a lease would start: it runs the runtime, not the next in the order (a Mac's podman)
  std::map<std::string, bool> starts;
  for (auto& b : backends_) {
    if (b->name() != "native") refresh(b->name(), *b);
    starts[b->name()] = would_start(b->name(), *b);
  }
  json out = json::array();
  const auto cat = catalog();
  for (const auto& m : cat->all()) {
    if (!only.empty() && m.id() != only) continue;  // each image asked for takes an engine's run
    json j = to_json(m);
    json on = json::object();
    for (auto& b : backends_) {
      // natively it needs the host's own program: without it nothing runs there, and there is nothing to pull
      const bool ok = unavailable(b->name()).empty() && b->can_run(m) && (b->name() != "native" || b->has_image(m));
      const bool starting = !ok && starts[b->name()] && b->can_run(m);
      const std::string key = b->name() + " " + m.id() + " " + m.image();
      bool ready = false;
      if (ok || starting) {
        {
          std::lock_guard lock(have_image_mutex_);
          ready = have_image_.contains(key);
        }
        if (ok && !ready && (ready = b->has_image(m))) {
          std::lock_guard lock(have_image_mutex_);
          have_image_.insert(key);
        }
      }
      // sessions: whether it runs this runtime's sessions and stations here (not a container on a Mac)
      on[b->name()] = {{"usable", ok || starting}, {"ready", ready}, {"sessions", serves(b->name(), m, "session")}};
      if (starting) on[b->name()]["starts_machine"] = true;  // its machine is stopped: a lease starts it
      // natively the host's own interpreter runs, not the version the manifest pins: the one a user sees run
      if (ready) {
        if (const std::string v = b->host_version(m); !v.empty()) on[b->name()]["version"] = v;
      }
    }
    j["backends"] = on;
    out.push_back(std::move(j));
  }
  json errors = json::array();
  for (const auto& e : cat->errors()) errors.push_back(e);
  return {{"runtimes", out}, {"errors", errors}, {"order", options_.backend_order}};  // the order leases try them
}

json Manager::ps() {
  std::lock_guard lock(mutex_);
  json out = json::array();
  std::lock_guard unlisted(unlisted_mutex_);
  for (const auto& [id, l] : leases_) {
    json j = to_json(*l);
    j["unlisted"] = unlisted_.contains(l->backend);  // its state may be stale: the backend can't list its instances
    out.push_back(std::move(j));
  }
  return out;
}

json Manager::stats(const std::string& id) {
  std::string backend, name;
  {
    std::lock_guard lock(mutex_);
    const auto it = leases_.find(id);
    if (it == leases_.end()) throw std::runtime_error("no lease " + id);
    backend = it->second->backend;
    name = it->second->instance.name;
  }
  Backend* b = backend_named(backend);
  return {{"lease", id}, {"stats", to_json(b ? b->stats(name) : Stats{})}};
}

std::string Manager::logs(const std::string& id, int tail) {
  std::string backend, name;
  {
    std::lock_guard lock(mutex_);
    const auto it = leases_.find(id);
    if (it == leases_.end()) throw std::runtime_error("no lease " + id);
    if (it->second->state == "exited" || it->second->state == "failed") return it->second->last_log;
    backend = it->second->backend;
    name = it->second->instance.name;
  }
  Backend* b = backend_named(backend);
  return b ? b->logs(name, tail) : "";
}

bool Manager::interrupt(const std::string& id) {
  std::string backend, name, inner;
  fs::path ipc;
  {
    std::lock_guard lock(mutex_);
    const auto it = leases_.find(id);
    if (it == leases_.end()) throw std::runtime_error("no lease " + id);
    if (it->second->state != "running") return false;
    backend = it->second->backend;
    name = it->second->instance.name;
    ipc = it->second->ipc;
    inner = it->second->inner_ipc;
  }
  std::string cell;
  const bool delivered = signal_cell(ipc, inner, backend, name, "", cell);
  emit({{"event", "runtime.interrupted"}, {"lease", id}, {"cell", cell}, {"delivered", delivered}});
  std::lock_guard lock(mutex_);
  if (delivered && !cell.empty()) {
    const auto now = options_.now();
    interrupted_[id] = {cell, now + options_.reinterrupt_for, now + options_.reinterrupt_after};
  }
  return delivered;
}

json Manager::cancel(const std::string& id, int client) {
  std::string backend, work;
  std::vector<std::string> keep;
  Instance instance;
  {
    std::lock_guard lock(mutex_);
    const auto it = leases_.find(id);
    if (it == leases_.end()) throw std::runtime_error("no lease " + id);
    const Lease& l = *it->second;
    if (!l.holders.contains(client)) throw std::runtime_error("only a client holding lease " + id + " can cancel its run");
    if (l.state != "running") return {{"lease", id}, {"stopped", 0}};
    backend = l.backend;
    instance = l.instance;
    // the work folder as the runtime sees it: the host's natively, its mount in a container
    const Manifest& m = *l.manifest;
    work = backend == "native" ? l.work.string() : m.mounts.contains("work") ? m.mounts.at("work")
                                                                             : "";
    keep = m.cancel_keep;
  }
  Backend* b = backend_named(backend);
  const auto stopped = b && !work.empty() ? b->cancel(instance, work, keep) : std::nullopt;
  if (!stopped) throw std::runtime_error(backend + " couldn't cancel the run of lease " + id);
  emit({{"event", "runtime.cancelled"}, {"lease", id}, {"stopped", *stopped}});
  return {{"lease", id}, {"stopped", *stopped}};
}

bool Manager::signal_cell(const fs::path& ipc, const std::string& inner, const std::string& backend, const std::string& instance,
                          const std::string& only, std::string& cell) {
  std::shared_ptr<std::mutex> lease;
  {
    std::lock_guard lock(signal_mutex_);
    auto& m = signalling_[ipc];
    if (!m) m = std::make_shared<std::mutex>();
    lease = m;
  }
  std::lock_guard one(*lease);
  std::string n;
  {
    std::lock_guard lock(signal_mutex_);
    n = std::to_string(++signals_);
  }
  if (!inner.empty()) {  // the exec transport: the same steps where the files are, in the container
    Backend* b = backend_named(backend);
    const auto argv = b ? b->exec_command(instance, {"perl", "-e", kHandshake, inner, n, only}) : std::vector<std::string>{};
    if (argv.empty()) return false;
    const auto r = ProcessRunner::run_sync(argv, {}, {}, std::chrono::seconds(20));
    std::istringstream out(r.stdout_text);
    std::string sent;
    std::getline(out, sent);
    std::getline(out, cell);
    if (!r.ok())
      std::cerr << "paperboatd: interrupting " << instance << " failed: "
                << (r.timed_out ? "timed out" : r.stderr_text.empty() ? "exit " + std::to_string(r.exit_code)
                                                                      : r.stderr_text)
                << std::endl;
    return r.ok() && sent == "1";
  }
  const auto say = [&](const std::string& what) {  // replaced whole: the runtime reads it at any time
    write_replacing(ipc / "interrupting", what + " " + n);  // the runtime's folder: never through what it left there
  };
  say("sending");
  cell = running_cell(ipc);
  Backend* b = only.empty() || cell == only ? backend_named(backend) : nullptr;
  const bool sent = b && b->signal(instance, 2 /*SIGINT*/);
  say("sent");
  return sent;
}

void Manager::reinterrupt() {
  struct Again {
    std::string lease, cell, backend, name;
    fs::path ipc;
    std::string inner;
  };
  std::vector<Again> again;
  {
    std::lock_guard lock(mutex_);
    for (auto it = interrupted_.begin(); it != interrupted_.end();) {
      const auto l = leases_.find(it->first);
      if (l == leases_.end() || l->second->state != "running" || options_.now() >= it->second.until) {
        it = interrupted_.erase(it);
        continue;
      }
      if (options_.now() >= it->second.next) again.push_back({it->first, it->second.cell, l->second->backend, l->second->instance.name, l->second->ipc,
                                                              l->second->inner_ipc});
      ++it;
    }
  }
  for (const auto& a : again) {
    std::string cell;
    signal_cell(a.ipc, a.inner, a.backend, a.name, a.cell, cell);  // never to a request that ended, nor the next
    Later later{*this, {}};
    std::lock_guard lock(mutex_);
    const auto it = interrupted_.find(a.lease);
    if (it == interrupted_.end() || it->second.cell != a.cell) continue;  // interrupted again meanwhile: that one counts
    if (cell != a.cell) {
      interrupted_.erase(it);
      continue;
    }
    it->second.next = options_.now() + options_.reinterrupt_after;
    later({{"event", "runtime.reinterrupted"}, {"lease", a.lease}, {"cell", a.cell}});
  }
}

json Manager::pull(const std::string& runtime, const std::string& backend, ProcessOutputCallback progress) {
  wait_probed();
  const auto cat = catalog();
  const Manifest* m = cat->resolve(runtime);
  if (!m) throw std::runtime_error("unknown runtime \"" + runtime + "\"");
  start_machines(*m, backend, "session");  // a stopped podman machine is started to pull into it, as for a session
  Backend* b = pick_backend(*m, backend, "session");
  emit({{"event", "runtime.pulling"}, {"runtime", m->id()}, {"backend", b->name()}});
  const auto r = b->pull(*m, progress);
  if (!r.ok()) {
    emit({{"event", "runtime.pull_failed"}, {"runtime", m->id()}, {"backend", b->name()}, {"error", r.stderr_text}});
    if (const std::string program = b->missing_program(r.stderr_text); !program.empty()) throw NotOnPath(program, r.stderr_text);
    throw std::runtime_error("pull of " + m->image() + " failed: " + r.stderr_text);
  }
  emit({{"event", "runtime.pulled"}, {"runtime", m->id()}, {"backend", b->name()}, {"digest", m->image_digest}});
  return {{"runtime", m->id()}, {"backend", b->name()}, {"image", m->image()}};
}

std::optional<json> Manager::read_machine_record() {
  std::error_code ec;
  if (!fs::exists(fs::symlink_status(machine_record(), ec))) return std::nullopt;
  json record;
  try {
    record = json::parse(read_regular(machine_record()));
  } catch (...) {
  }
  const auto text = [&](const char* k) { return record.is_object() && record.contains(k) && record[k].is_string(); };
  if (!text("engine") || !text("machine") || !text("state") || !text("mac_boot")) {  // empty, cut short, hand-made: gone
    fs::remove(machine_record(), ec);
    return std::nullopt;
  }
  return record;
}

void Manager::write_machine_record(const json& record) {
  std::error_code ec;
  fs::create_directories(options_.state, ec);
  write_replacing(machine_record(), record.dump() + "\n");  // whole or not at all: a temp file renamed
}

void Manager::complete_machine_record() {
  // A start whose VM boot id couldn't be read (paperboatd stopped during it, or the machine not yet answering): read
  // again at the next lease or the next paperboatd's start, while this computer hasn't restarted and it still runs
  const auto record = read_machine_record();
  if (!record || (*record)["state"] != "starting" || (*record)["mac_boot"] != options_.host_boot()) return;
  Backend* b = backend_named((*record)["engine"]);
  const auto machine = b ? b->machine() : std::nullopt;
  if (!machine || machine->name != (*record)["machine"].get<std::string>() || !machine->running) return;
  std::error_code ec;
  if (machine->started != record->value("last_up", "")) {  // stopped and started since: the user's start, left running
    fs::remove(machine_record(), ec);
    return;
  }
  const std::string id = b->machine_boot_id(machine->name);
  if (id.empty()) return;
  json done = *record;
  done["state"] = "started";
  done["vm_boot"] = id;
  write_machine_record(done);
}

std::string Manager::stop_started_machine() {
  const auto record = read_machine_record();
  if (!record) return "";
  std::error_code ec;
  const auto forget = [&](const std::string& why) {
    fs::remove(machine_record(), ec);
    return why;
  };
  const std::string engine = (*record)["engine"], name = (*record)["machine"], state = (*record)["state"];
  const std::string vm_boot = record->value("vm_boot", "");
  Backend* b = backend_named(engine);
  const auto machine = b ? b->machine() : std::nullopt;
  if (!machine) return "";  // can't say now: kept for the next exit
  if (machine->name != name || !machine->running) return forget(engine + "'s machine " + name + " isn't running: nothing to stop");
  if ((*record)["mac_boot"] != options_.host_boot())  // this computer started again since: the machine running now isn't paperboatd's start
    return forget(engine + "'s machine " + name + " was started since this computer started again: left running");
  // the VM's boot id tells a start apart from any other, however the machine went down between (podman's LastUp doesn't:
  // it is written when the machine stops)
  // never stopped without a VM boot id that matches the one recorded after paperboatd's start: a
  // "starting" record is completed at the next lease or paperboatd start (complete_machine_record), never here
  if (state != "started") return engine + "'s machine " + name + ": its start was never completed with its boot id, so it is left running";
  const std::string now = b->machine_boot_id(name);
  if (now.empty()) return engine + "'s machine " + name + ": its boot id can't be read, so it is left running";
  if (now != vm_boot) return forget(engine + "'s machine " + name + " was started again since paperboatd started it: left running");
  const auto others = b->others_running(options_.daemon_id, name);
  if (!others) return engine + "'s machine " + name + ": what runs in it can't be listed, so it is left running";
  if (*others > 0) return engine + "'s machine " + name + " runs " + std::to_string(*others) + " container(s) not this paperboatd's: left running";
  const std::string error = b->stop_machine(name);
  if (!error.empty()) return engine + "'s machine " + name + " didn't stop: " + error;
  return forget("stopped " + engine + "'s machine " + name + ", which paperboatd started");
}

json Manager::init_machine(ProcessOutputCallback progress) {
  wait_probed();
  std::unique_lock one(init_mutex_, std::try_to_lock);
  if (!one.owns_lock()) throw std::runtime_error("a machine is being made already");
  for (auto& b : backends_) {
    const auto machine = b->machine();
    if (!machine) continue;
    if (!machine->name.empty()) return {{"engine", b->name()}, {"machine", machine->name}, {"made", false}};
    // sessions meanwhile pass it over at once, never waiting for the download
    {
      std::lock_guard lock(availability_mutex_);
      making_.insert(b->name());
      engine_notes_[b->name()] = b->name() + "'s machine is being made";
    }
    struct Done {
      Manager& m;
      std::string name;
      ~Done() {
        std::lock_guard lock(m.availability_mutex_);
        m.making_.erase(name);
        m.engine_notes_.erase(name);
      }
    } done{*this, b->name()};
    const std::string error = b->init_machine(std::move(progress));
    if (!error.empty()) throw std::runtime_error(b->name() + " machine init failed: " + error);
    const auto made = b->machine();
    emit({{"event", "engine.machine_made"}, {"engine", b->name()}, {"machine", made ? made->name : ""}});
    return {{"engine", b->name()}, {"machine", made ? made->name : ""}, {"made", true}};
  }
  throw std::runtime_error("no engine here has machines: podman makes one on a Mac or Windows (install podman from podman.io)");
}

json Manager::volumes() {
  json out = json::array();
  std::error_code ec;
  for (const auto& runtime : fs::directory_iterator(options_.state / "deps", ec))
    for (const auto& vol : fs::directory_iterator(runtime.path(), ec)) {
      std::istringstream f(read_regular(vol.path() / "project.txt"));  // the volume is the runtime's: a regular file only
      std::string project;
      if (std::getline(f, project))  // the one without a project ("none") has none
        out.push_back({{"runtime", runtime.path().filename().string()}, {"project", project}, {"path", vol.path().string()}, {"exists", fs::exists(project, ec)}});
      std::istringstream many(read_regular(vol.path() / "projects.txt"));  // a shared volume: a row per project it serves
      for (std::string p; std::getline(many, p);)
        if (!p.empty())
          out.push_back({{"runtime", runtime.path().filename().string()}, {"project", p}, {"path", vol.path().string()}, {"exists", fs::exists(p, ec)}, {"shared", true}});
    }
  return out;
}

json Manager::prune(bool dry_run) {
  wait_ready();  // the reap's: it removes lease folders no live lease owns
  json removed = json::array();
  std::set<std::string> in_use;
  {
    std::lock_guard lock(mutex_);
    for (const auto& [id, l] : leases_) in_use.insert(l->deps.string());
  }
  // A dependency volume whose project is gone (not merely on a disk that isn't mounted), or that a shared one replaced
  // (a project's own, from before its runtime shared them; a read-only lease's is "-ro"). The shared ones and those in
  // use stay.
  std::error_code ec;
  for (const auto& v : volumes()) {
    const fs::path path = v["path"].get<std::string>();
    const bool replaced = fs::exists(path.parent_path() / "shared", ec) && !path.filename().string().ends_with("-ro");
    if (v.value("shared", false) || in_use.contains(path.string())) continue;
    const bool gone = !v["exists"].get<bool>() && !disk_away(path, v["project"].get<std::string>());
    if (!replaced && !gone) continue;
    removed.push_back({{"path", v["path"]}, {"project", v["project"]}, {"reason", gone ? "gone" : "replaced by the shared volume"}});
    if (!dry_run) fs::remove_all(v["path"].get<std::string>(), ec), fs::remove_all(linux_beside(path), ec);  // and its venv-linux
  }
  // a container's part kept beside a volume that is gone (<state>/deps-linux/<runtime>/<volume>)
  for (const auto& runtime : fs::directory_iterator(options_.state / "deps-linux", ec))
    for (const auto& vol : fs::directory_iterator(runtime.path(), ec)) {
      const fs::path volume = options_.state / "deps" / runtime.path().filename() / vol.path().filename();
      if (fs::exists(volume, ec) && !std::ranges::any_of(removed, [&](const json& r) { return r["path"] == volume.string(); })) continue;
      if (std::ranges::any_of(removed, [&](const json& r) { return r["path"] == volume.string(); })) continue;  // said above
      removed.push_back({{"path", vol.path().string()}, {"project", ""}, {"reason", "its volume is gone"}});
      if (!dry_run) fs::remove_all(vol.path(), ec);
    }
  return {{"removed", removed}, {"dry_run", dry_run}};
}

}  // namespace paperboat
