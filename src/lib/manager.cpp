#include "paperboat/manager.hpp"
#include "paperboat/exec_relay.hpp"

#include "paperboat/paths.hpp"
#include "paperboat/sandbox.hpp"

#include <algorithm>
#include <condition_variable>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

#ifndef _WIN32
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

std::string running_cell(const fs::path& ipc) {  // the request a runtime runs, "" for none
  std::ifstream in(ipc / "cell");
  std::string cell;
  std::getline(in, cell);
  return cell;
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
          {"state", l.state},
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
          {"uptime_s", seconds_since(l.started)},
          {"idle_s", l.holders.empty() && l.state == "idle" ? seconds_since(l.idle_since) : 0.0}};
}

Manager::Manager(Catalog catalog, std::vector<std::unique_ptr<Backend>> backends, ManagerOptions options, EventSink events)
    : catalog_(std::move(catalog)), backends_(std::move(backends)), options_(std::move(options)), events_(std::move(events)) {
  for (auto& b : backends_) availability_[b->name()];
  if (options_.probe_later) {
    probed_ = ready_ = false;
    return;
  }
  for (auto& b : backends_) availability_[b->name()] = b->probe();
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
  for (auto& b : backends_) found[b->name()] = b->probe();
  {
    std::lock_guard lock(probe_mutex_);
    for (auto& [name, a] : found) availability_[name] = std::move(a);
    probed_ = true;
    probe_cv_.notify_all();
  }
  return reap(daemon_alive);
}

Manager::~Manager() = default;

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

bool Manager::serves(const std::string& backend, const Manifest& m) const {
  if (options_.order_given || options_.system != "macos" || backend == "native") return true;
  // the socket doesn't cross a Mac's VM (paperboat#1): its sessions run natively, and so does what installs their packages
  return !m.has_mode("session") && !m.has_mode("station");
}

Backend* Manager::pick_backend(const Manifest& m, const std::string& want, bool readonly) {
  std::vector<std::string> order = want.empty() ? options_.backend_order : std::vector<std::string>{want};
  if (want.empty()) std::erase_if(order, [&](const std::string& name) { return !serves(name, m); });
  // what the sentence says: engines installed but not running, ones that stopped answering, what isn't here at all
  std::vector<std::string> details, stopped, failing, absent, refusing;
  std::string install_engine, install_native, cannot;
  for (const auto& name : order) {
    Backend* b = backend_named(name);
    if (!b) {
      details.push_back(name + ": not configured");
      continue;
    }
    if (const std::string no = unavailable(name); !no.empty()) {
      const auto& a = availability_[name];
      details.push_back(name + ": " + (a.reason.empty() ? no : a.reason));
      if (!b->can_run(m)) continue;       // nothing to say of it: it couldn't run this one anyway
      if (a.ok) failing.push_back(name);  // it worked, then its listings failed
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
        cannot = it->second;  // nothing to install on this system ("OpenModelica can't run on a Mac yet")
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
    return b;
  }
  std::string detail;
  for (const auto& d : details) detail += (detail.empty() ? "" : "; ") + d;
  if (!cannot.empty() && stopped.empty() && failing.empty() && absent.empty() && refusing.empty())
    throw NoBackend(m.name + " " + m.version, cannot, "", detail);
  if (!cannot.empty()) absent.push_back(m.native_requires);
  std::vector<std::string> state;
  if (!stopped.empty()) state.push_back(listed(stopped, "and") + (stopped.size() == 1 ? " is" : " are") + " installed but not running");
  if (!failing.empty()) state.push_back(listed(failing, "and") + (failing.size() == 1 ? " isn't" : " aren't") + " answering");
  if (!refusing.empty()) state.push_back(listed(refusing, "and") + " can't keep a read-only folder read-only here");
  if (!absent.empty()) state.push_back("there is no " + listed(absent, "or"));
  if (state.empty()) state.push_back(m.image_ref.empty() ? "nothing here can run it" : "it runs only in podman or docker");  // no backend in the order has a recipe for it
  std::vector<std::string> fixes;
  if (!stopped.empty()) fixes.push_back("start " + listed(stopped, "or"));
  else if (!failing.empty()) fixes.push_back("restart " + listed(failing, "or"));
  if (refusing.empty() && !install_native.empty() && !install_engine.empty()) fixes.push_back("install " + install_engine + " or " + install_native);
  else if (!install_engine.empty()) fixes.push_back("install " + install_engine);
  else if (refusing.empty() && !install_native.empty()) fixes.push_back("install " + install_native);
  if (fixes.empty()) fixes.push_back("install podman (podman.io)");  // the engine Paperboat runs its images in first
  throw NoBackend(m.name + " " + m.version, listed(state, "and"), fixes.size() == 2 ? fixes[0] + ", or " + fixes[1] : fixes[0], detail);
}

json Manager::acquire(const AcquireRequest& req, int client) {
  wait_ready();  // the backends probed and the dead daemons' instances reaped (probe_later)
  Later later{*this, {}};  // declared first: emits after the lock is let go
  std::unique_lock lock(mutex_);
  const Manifest* m = catalog_.resolve(req.runtime);
  if (!m) {
    std::string known;
    for (const auto& x : catalog_.all()) known += (known.empty() ? "" : ", ") + x.id();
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

  Backend* backend = pick_backend(*m, req.backend, req.readonly);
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
  // `.malachite`. A deeper one could be undone from inside: the runtime renames its parent, mount and all, and makes a
  // new one where it was. One that is a symbolic link is refused (a mount follows it, wherever it leads); one not there
  // yet is passed over. A container keeps them (isolation_flags); natively nothing does, and the lease says so.
  if (!req.readonly_paths.empty() && project.empty()) throw std::runtime_error("readonly_paths needs a project");
  std::vector<std::string> readonly_paths;
  for (const auto& r : req.readonly_paths) {
    fs::path rel = fs::path(r).lexically_normal();
    if (!rel.empty() && !rel.has_filename()) rel = rel.parent_path();  // ".malachite/"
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
  key << m->id() << '|' << req.mode << '|' << backend->name() << '|' << project.string() << '|' << to_json(req.policy).dump()
      << (req.readonly ? "|readonly" : "") << (user ? "|user" : "") << (source.empty() ? "" : "|source:" + source.string());
  for (const auto& r : readonly_paths) key << "|ro:" << r;

  // A warm station-mode instance for the same key is reused; one still starting is waited for.
  if (req.mode == "station") {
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
  l.key = key.str();
  l.runtime = m->id();
  l.mode = req.mode;
  l.owner = req.owner.empty() ? "unknown" : req.owner;
  l.backend = backend->name();
  l.project = project;
  l.policy = req.policy;
  l.readonly = req.readonly;
  // what is kept: a container keeps each (a read-only project already holds them); natively only a read-only project does
  if (backend->name() != "native" || req.readonly) l.readonly_paths = readonly_paths;
  l.digest = m->image_digest;
  l.dir = options_.state / "leases" / l.id;
  l.work = req.work.empty() ? l.dir / "work" : req.work;
  // a runtime whose packages are shared (a Julia depot) has one volume for every project: what one installed, the
  // next finds (and its precompiled code), each project's environment staying in its folder. A read-only lease
  // (an example) reads it only, behind a volume of its own that takes what it adds: never every project's.
  // The user volume (pb#257) holds what is installed once for every folder: the shared one where there is one (Julia's
  // @paperboat environment lives in the depot), else a volume of its own that every other lease reads at /work/user.
  const fs::path volumes = options_.state / "deps" / sanitize(m->name + "-" + major_minor(m->version));
  const fs::path user_volume = volumes / (m->deps_shared ? "shared" : "user");
  const bool shared = m->deps_shared && !project.empty() && !req.readonly && m->mounts_allow("deps");
  const fs::path shared_deps =
      m->deps_shared && !project.empty() && req.readonly && m->mounts_allow("shared_deps") ? volumes / "shared" : fs::path();
  if (m->mounts_allow("deps"))
    l.deps = user ? user_volume : volumes / (shared ? std::string("shared") : project_hash(project) + (shared_deps.empty() ? "" : "-ro"));
  // /work/user is the user volume in every lease of a runtime that has one apart (in a user-scope lease too, where it
  // is also the deps): one path names the user's packages everywhere. A shared runtime's is its shared volume.
  const fs::path user_ro = m->deps_shared || !m->mounts_allow("user") ? fs::path() : user_volume;
  l.user = user_ro;
  l.ipc = options_.ipc.empty() ? l.dir / "ipc" : options_.ipc / l.id;
  l.started = Clock::now();
  l.holders.insert(client);
  fs::create_directories(l.ipc);
  fs::create_directories(l.work);
  if (!l.deps.empty()) fs::create_directories(l.deps);
  if (!shared_deps.empty()) fs::create_directories(shared_deps);
  if (!user_ro.empty()) fs::create_directories(user_ro);
  if (shared) {  // its projects, one a line, for volumes() (Packages' folders); each once
    std::ifstream in(l.deps / "projects.txt");
    bool listed = false;
    for (std::string line; !listed && std::getline(in, line);) listed = line == project.string();
    if (!listed) std::ofstream(l.deps / "projects.txt", std::ios::app) << project.string() << "\n";
  } else if (!project.empty() && !l.deps.empty()) {
    std::ofstream(l.deps / "project.txt") << project.string() << "\n";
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
  spec.readonly = req.readonly;
  spec.readonly_paths = readonly_paths;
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
      libs_copied_.insert(m->id());
    }
  }
  spec.labels = {{"paperboat.daemon", options_.daemon_id}, {"paperboat.lease", l.id}, {"paperboat.runtime", m->id()}, {"paperboat.mode", req.mode}, {"paperboat.owner", l.owner}, {"paperboat.digest", m->image_digest}};
  l.instance.name = spec.name;
  l.isolation = backend->name() == "native"
                    ? std::vector<std::string>{req.readonly ? "native: environment cleaned, project read-only (" +
                                                                  ReadOnlyProject::mechanism() + ")"
                                               : readonly_paths.empty()
                                                   ? "native: environment cleaned, no sandbox"
                                                   : "native: environment cleaned, no sandbox (readonly_paths not kept)"}
                    : isolation_flags(spec, backend->name(), availability_[backend->name()].selinux,
                                      availability_[backend->name()].rootless);
  for (const auto& w : req.policy.weakened()) later({{"event", "policy.weakened"}, {"lease", l.id}, {"runtime", l.runtime}, {"what", w}});
  leases_[l.id] = std::move(lease);

  // Pull and start outside the lock: a pull can take minutes, a start about a second.
  lock.unlock();
  later.flush();
  std::string error, verified;
  Instance instance;
  try {
    // The image is pulled by its sha256 digest, which fixes its content. Its signer is checked once, in CI, when the
    // digest is pinned (scripts/check_runtime_signers.py), never on a user's machine: no cosign here (pb#300)
    verified = backend->name() == "native" ? "native" : m->pinned() ? "digest"
                                                                    : "unpinned";
    if (!backend->has_image(*m)) {
      emit({{"event", "runtime.pulling"}, {"runtime", m->id()}, {"backend", backend->name()}});
      const auto r = backend->pull(*m);
      if (!r.ok()) throw std::runtime_error("pull of " + m->image() + " failed: " + r.stderr_text);
      emit({{"event", "runtime.pulled"}, {"runtime", m->id()}, {"backend", backend->name()}, {"digest", m->image_digest}});
    }
    instance = backend->start(spec);
    if (on_instance) on_instance(instance, *backend, true);
  } catch (const std::exception& e) {
    error = e.what();
  }
  lock.lock();
  Lease& done = *leases_.at(spec.labels["paperboat.lease"]);
  if (!error.empty()) {
    done.state = "failed";
    done.error = error;
    later({{"event", "runtime.failed"}, {"lease", done.id}, {"runtime", done.runtime}, {"error", error}});
    std::error_code ec;
    fs::remove_all(done.dir, ec);
    fs::remove_all(done.ipc, ec);
    done.holders.erase(client);
    if (done.holders.empty()) leases_.erase(done.id);  // else the last waiter removes it
    started_.notify_all();
    throw std::runtime_error(error);
  }
  done.instance = instance;
  done.verified = verified;
  if (spec.relayed && spec.mode != "exec")  // a session's or a station's socket, relayed once the runtime listens
    done.relay = std::make_shared<ExecRelay>(backend->exec_command(instance.name, {}), done.ipc / "runtime.sock",
                                             done.inner_ipc + "/runtime.sock",
                                             [](const std::string& line) { std::cerr << "paperboatd: " << line << std::endl; });
  done.state = "running";
  started_.notify_all();
  later({{"event", "runtime.started"}, {"lease", done.id}, {"runtime", done.runtime}, {"backend", done.backend}, {"instance", done.instance.name}, {"mode", done.mode}, {"owner", done.owner}});
  return to_json(done);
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

std::string Manager::unavailable(const std::string& name) {
  const auto& a = availability_[name];
  if (!a.ok) return a.detail;
  std::lock_guard lock(unlisted_mutex_);
  const auto it = unlisted_.find(name);
  if (it == unlisted_.end() || it->second < kUnlistedLimit) return "";
  return "its last " + std::to_string(it->second) + " listings of its instances (" + name + " ps) failed or timed out; it is used again once one works";
}

void Manager::stop_lease(Lease& l, const std::string& why) {
  l.relay.reset();  // its clients read EOF, and its execs end before the container does
  Backend* b = backend_named(l.backend);
  if (b && !l.instance.name.empty()) {
    b->stop(l.instance.name);
    if (on_instance) on_instance(l.instance, *b, false);
  }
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
    if (!stop && l.mode == "station" && l.state == "running" && options_.idle_timeout.count() > 0) {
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
    Later later{*this, {}};
    {
      std::lock_guard lock(mutex_);
      if (const auto it = leases_.find(e.lease); it != leases_.end() && it->second->state == "running") {
        auto& l = it->second;
        // An exec runtime that finished with 0 did its job; anything else ending on its own failed.
        l->state = e.code == 0 && l->mode == "exec" ? "exited" : "failed";
        l->error = l->state == "exited" ? "" : l->runtime + " exited" + (e.code >= 0 ? " with code " + std::to_string(e.code) : "") + (e.code == 137 ? " (killed: out of memory or SIGKILL)" : "");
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
}

std::vector<std::string> Manager::reap(const std::function<bool(const std::string&)>& daemon_alive) {
  wait_probed();
  std::vector<std::string> removed;
  for (auto& b : backends_) {
    if (!availability_[b->name()].ok) continue;
    for (const auto& i : listing(*b).value_or(std::vector<Instance>{})) {  // unlisted: nothing reaped, and said
      const auto it = i.labels.find("paperboat.daemon");
      if (it == i.labels.end() || it->second == options_.daemon_id || daemon_alive(it->second)) continue;
      b->stop(i.name);
      removed.push_back(i.name);
      emit({{"event", "runtime.reaped"}, {"instance", i.name}, {"backend", b->name()}, {"daemon", it->second}});
    }
  }
  // Lease folders no live lease owns (a previous daemon's).
  std::error_code ec;
  for (const auto& dir : {options_.state / "leases", options_.ipc})
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      const std::string id = e.path().filename().string();
      std::lock_guard lock(mutex_);
      if (!leases_.contains(id)) fs::remove_all(e.path(), ec);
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
  return leases_.empty();
}

std::size_t Manager::running() const {
  std::lock_guard lock(mutex_);
  return static_cast<std::size_t>(std::ranges::count_if(leases_, [](const auto& l) { return l.second->state == "running" || l.second->state == "starting"; }));
}

json Manager::backends() {
  json out = json::array();
  if (!probed()) {  // hello and ping answer at once: what each can do isn't known yet
    for (auto& b : backends_) out.push_back({{"name", b->name()}, {"available", false}, {"installed", false}, {"detail", "still being probed"}, {"probing", true}, {"rootless", false}, {"selinux", false}, {"listed", true}});
    return out;
  }
  for (auto& b : backends_) {
    const auto& a = availability_[b->name()];
    const std::string no = unavailable(b->name());
    std::lock_guard lock(unlisted_mutex_);
    out.push_back({{"name", b->name()}, {"available", no.empty()}, {"installed", no.empty() || a.ok || a.installed}, {"detail", no.empty() ? a.detail : no}, {"rootless", a.rootless}, {"selinux", a.selinux}, {"listed", !unlisted_.contains(b->name())}});
  }
  return out;
}

json Manager::runtimes() {
  wait_probed();
  json out = json::array();
  for (const auto& m : catalog_.all()) {
    json j = to_json(m);
    json on = json::object();
    for (auto& b : backends_) {
      const bool ok = unavailable(b->name()).empty() && b->can_run(m);
      const std::string key = b->name() + " " + m.id() + " " + m.image();
      bool ready = false;
      if (ok) {
        {
          std::lock_guard lock(have_image_mutex_);
          ready = have_image_.contains(key);
        }
        if (!ready && (ready = b->has_image(m))) {
          std::lock_guard lock(have_image_mutex_);
          have_image_.insert(key);
        }
      }
      // sessions: whether it runs this runtime's sessions and stations here (not a container on a Mac)
      on[b->name()] = {{"usable", ok}, {"ready", ready}, {"sessions", serves(b->name(), m)}};
      // natively the host's own interpreter runs, not the version the manifest pins: the one a user sees run
      if (ready) {
        if (const std::string v = b->host_version(m); !v.empty()) on[b->name()]["version"] = v;
      }
    }
    j["backends"] = on;
    out.push_back(std::move(j));
  }
  json errors = json::array();
  for (const auto& e : catalog_.errors()) errors.push_back(e);
  return {{"runtimes", out}, {"errors", errors}};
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
    std::error_code ec;
    std::ofstream(ipc / "interrupting.tmp") << what << ' ' << n;
    fs::rename(ipc / "interrupting.tmp", ipc / "interrupting", ec);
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
  const Manifest* m = catalog_.resolve(runtime);
  if (!m) throw std::runtime_error("unknown runtime \"" + runtime + "\"");
  Backend* b = pick_backend(*m, backend);  // on a Mac a runtime with sessions has no image to pull: they run natively
  emit({{"event", "runtime.pulling"}, {"runtime", m->id()}, {"backend", b->name()}});
  const auto r = b->pull(*m, progress);
  if (!r.ok()) {
    emit({{"event", "runtime.pull_failed"}, {"runtime", m->id()}, {"backend", b->name()}, {"error", r.stderr_text}});
    throw std::runtime_error("pull of " + m->image() + " failed: " + r.stderr_text);
  }
  emit({{"event", "runtime.pulled"}, {"runtime", m->id()}, {"backend", b->name()}, {"digest", m->image_digest}});
  return {{"runtime", m->id()}, {"backend", b->name()}, {"image", m->image()}};
}

json Manager::volumes() {
  json out = json::array();
  std::error_code ec;
  for (const auto& runtime : fs::directory_iterator(options_.state / "deps", ec))
    for (const auto& vol : fs::directory_iterator(runtime.path(), ec)) {
      std::ifstream f(vol.path() / "project.txt");
      std::string project;
      if (std::getline(f, project))  // the one without a project ("none") has none
        out.push_back({{"runtime", runtime.path().filename().string()}, {"project", project}, {"path", vol.path().string()}, {"exists", fs::exists(project, ec)}});
      std::ifstream many(vol.path() / "projects.txt");  // a shared volume: a row per project it serves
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
  // A dependency volume whose project is gone, or that a shared one replaced (a project's own, from before its
  // runtime shared them; a read-only lease's is "-ro"). The shared ones and those in use stay.
  std::error_code ec;
  for (const auto& v : volumes()) {
    const fs::path path = v["path"].get<std::string>();
    const bool replaced = fs::exists(path.parent_path() / "shared", ec) && !path.filename().string().ends_with("-ro");
    if (v.value("shared", false) || (v["exists"].get<bool>() && !replaced) || in_use.contains(path.string())) continue;
    removed.push_back({{"path", v["path"]}, {"project", v["project"]}});
    if (!dry_run) fs::remove_all(v["path"].get<std::string>(), ec);
  }
  return {{"removed", removed}, {"dry_run", dry_run}};
}

}  // namespace paperboat
