#include "share.hpp"

#include "../lib/posix.hpp"
#include "hub.hpp"
#include "share_ask.hpp"
#include "said.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace paperboat::share {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace std::chrono_literals;

constexpr const char* kUnit = "paperboat-share.service";

std::string variable(const char* name) {
  const char* value = std::getenv(name);
  return value ? value : "";
}

// A shell without XDG_RUNTIME_DIR (cron, su, some remote logins): the user's folder under /run/user, where it is there and
// theirs. The service the computer starts has it, and both sides have to look in the same place.
void find_runtime_dir() {
  if (!variable("XDG_RUNTIME_DIR").empty()) return;
  const std::string users = variable("PAPERBOAT_USER_RUNTIME_DIRS");  // the tests' stand-in for /run/user
  const fs::path dir = fs::path(users.empty() ? "/run/user" : users) / std::to_string(::getuid());
  struct stat found{};
  if (::lstat(dir.c_str(), &found) == 0 && S_ISDIR(found.st_mode) && found.st_uid == ::getuid()) ::setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);
}

// ── the socket (control.ts) ──

httplib::Client over_socket(std::chrono::seconds wait = std::chrono::minutes(5)) {  // a hub is answered for once its apps serve it
  httplib::Client http((paths::runtime_dir() / "share.sock").string());
  http.set_address_family(AF_UNIX);
  http.set_socket_options([](socket_t s) { posix::cloexec_nosigpipe(s); });  // a service that went: no answer, not SIGPIPE
  http.set_read_timeout(wait);
  return http;
}

/** What the running service says of itself and its hubs; nothing when none answers. */
std::optional<json> status(std::chrono::seconds wait = std::chrono::minutes(5)) {
  const auto reply = over_socket(wait).Get("/");
  if (!reply || reply->status != 200) return std::nullopt;
  json said = json::parse(reply->body, nullptr, false);
  if (!said.is_object() || !said.contains("hubs") || !said["hubs"].is_array()) return std::nullopt;
  return said;
}

[[noreturn]] void refused(const httplib::Result& reply) {
  if (!reply) throw said::error("paperboat.msg.share-lost", {{"socket", (paths::runtime_dir() / "share.sock").string()}});
  const json said = json::parse(reply->body, nullptr, false);
  throw std::runtime_error(said.is_object() ? said.value("error", "the share service refused") : "the share service refused");
}

// ── the signals that would end this command ──

volatile std::sig_atomic_t g_child = 0, g_signal = 0;

/** Ctrl C, a terminal that is closed and SIGTERM are noted instead of ending the command: a share that isn't served yet
 *  takes back what it switched on first. */
class Noted {
 public:
  Noted() {
    for (const int signal : kEnding) std::signal(signal, note);
  }
  ~Noted() {
    for (const int signal : kEnding) std::signal(signal, SIG_DFL);
  }
  Noted(const Noted&) = delete;
  Noted& operator=(const Noted&) = delete;

 private:
  static constexpr int kEnding[] = {SIGINT, SIGHUP, SIGTERM};
  // A service of this terminal ends with it. Ctrl C reaches both by itself; the others are handed on.
  static void note(int signal) {
    g_signal = signal;
    if (signal != SIGINT && g_child > 0) ::kill(static_cast<pid_t>(g_child), signal);
  }
};

/** The status once the service answers, as long as `there` says one is coming. */
std::optional<json> await_service(const std::function<bool()>& there) {
  for (const auto end = std::chrono::steady_clock::now() + 30s; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(100ms)) {
    if (auto said = status()) return said;
    if (!there() || g_signal) break;
  }
  return std::nullopt;
}

// ── the user's systemd ──

/** `systemctl --user …`: what it printed, or nothing when it failed (no systemd of the user, no such unit). */
std::optional<std::string> systemctl(std::vector<std::string> args) {
  args.insert(args.begin(), {"systemctl", "--user"});
  const auto r = ProcessRunner::run_sync(args, {}, {}, 60s);
  if (!r.ok()) return std::nullopt;
  return r.stdout_text;
}

enum class Systemd { none,
                     no_unit,
                     ready };

Systemd systemd_here() {
#ifdef __APPLE__
  return Systemd::none;
#else
  if (!systemctl({"show", "--property=Version"})) return Systemd::none;
  return systemctl({"cat", kUnit}) ? Systemd::ready : Systemd::no_unit;
#endif
}

/** The unit's environment from the shell this was typed in, in a drop-in beside it: where Node is, and the data folders when
 *  they aren't the usual ones. */
void write_drop_in() {
  const std::string home = variable("HOME"), config = variable("XDG_CONFIG_HOME");
  const fs::path file = (config.empty() ? fs::path(home) / ".config" : fs::path(config)) / "systemd/user" / (std::string(kUnit) + ".d") / "environment.conf";
  std::string text = "# Written by `paperboat share`: what the service takes from the shell it was typed in.\n[Service]\n";
  for (const char* name : {"PATH", "PAPERBOAT_HOME", "XDG_DATA_HOME", "PAPERBOAT_RUNTIME_DIR"}) {
    const std::string value = variable(name);
    if (value.empty() || value.find('\n') != std::string::npos) continue;
    std::string quoted;
    for (const char c : value) {
      if (c == '\\' || c == '"') quoted += '\\';
      quoted += c;
      if (c == '%') quoted += c;  // systemd's own: a single one names a part of the unit
    }
    text += std::string("Environment=\"") + name + "=" + quoted + "\"\n";
  }
  fs::create_directories(file.parent_path());
  hub::write_file(file, text);
}

/** `loginctl <verb> <this user>`, which never asks for a password. */
ProcessResult loginctl(const std::string& verb, const std::vector<std::string>& more = {}) {
  const passwd* me = ::getpwuid(::getuid());
  std::vector<std::string> args = {"loginctl", "--no-ask-password", verb, me ? me->pw_name : std::to_string(::getuid())};
  args.insert(args.end(), more.begin(), more.end());
  return ProcessRunner::run_sync(args, {}, {}, 30s);
}

/** Lingering is known to be off: false when it is on, or loginctl doesn't say. */
bool lingering_off() {
  const auto r = loginctl("show-user", {"--property=Linger"});
  return r.ok() && r.stdout_text.starts_with("Linger=no");
}

/** The computer starts this user's services without a sign-in from now on. False: it may not be asked without root. */
bool linger() { return loginctl("enable-linger").ok(); }

// ── the shares that run ──

/** The words of a file of /proc, which ends each with a zero. */
std::vector<std::string> words_in(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::vector<std::string> words;
  for (std::string word; std::getline(in, word, '\0');) words.push_back(word);
  return words;
}

/** A share server of this user's: what it was started by. */
struct Running {
  std::string version, home;
  bool unit;  // the user's paperboat-share.service, else a terminal's
};

/** Each one that runs this installation's `script`, the service's, a terminal's, one of a hub folder alike: none where
 *  there is no /proc. */
std::vector<Running> running(const fs::path& script) {
  const std::string stand_in = variable("PAPERBOAT_PROC");  // the tests'
  std::vector<Running> out;
  if (script.empty()) return out;  // this installation has no share server
  std::error_code ec;
  for (fs::directory_iterator it(stand_in.empty() ? "/proc" : stand_in, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string pid = it->path().filename().string();
    struct stat found{};
    if (pid.find_first_not_of("0123456789") != std::string::npos || ::stat(it->path().c_str(), &found) != 0 || found.st_uid != ::getuid()) continue;
    const auto args = words_in(it->path() / "cmdline");
    if (args.size() < 3 || args[1] != script.string()) continue;
    Running one{.version = {}, .home = {}, .unit = false};
    bool marked = false;
    for (const std::string& set : words_in(it->path() / "environ")) {
      if (set.starts_with("PAPERBOAT_SHARE_VERSION=")) one.version = set.substr(set.find('=') + 1);
      else if (set.starts_with("PAPERBOAT_HOME=")) one.home = set.substr(set.find('=') + 1);
      else if (set.starts_with("PAPERBOAT_SHARE_UNIT=")) marked = true;
    }
    one.unit = marked && args[2] == "--serve" && std::ranges::find(args, "--terminal") == args.end();
    if (!one.version.empty()) out.push_back(std::move(one));
  }
  return out;
}

// ── the list (shared.ts) ──

fs::path list_file() { return paths::home() / "shared" / "hubs.json"; }

/** The list as its file has it, empty when there is none; nothing when it can't be read as one. */
std::optional<json> read_list() {
  std::error_code ec;
  if (!fs::exists(list_file(), ec) && !ec) return json{{"version", 1}, {"hubs", json::array()}};
  std::ifstream in(list_file());
  json list = in ? json::parse(in, nullptr, false) : json();
  if (!list.is_object() || !list.contains("hubs") || !list["hubs"].is_array()) return std::nullopt;
  return list;
}

std::string text_in(const json& row, const char* key) { return row.is_object() && row.contains(key) && row[key].is_string() ? row[key].get<std::string>() : ""; }

std::string folder_in(const json& row) { return text_in(row, "folder"); }

/** The row of the hub in `folder`: by the folder, else by the hub's id, as that of a folder that was moved. */
std::optional<json> row_in(const json& rows, const fs::path& folder, const std::string& id) {
  for (const auto& row : rows)
    if (fs::path(folder_in(row)) == folder) return row;
  for (const auto& row : rows)
    if (!id.empty() && text_in(row, "id") == id) return row;
  return std::nullopt;
}

/** How that hub is shared: as the service that runs says, else as the list has it, which is what is served next. */
std::optional<json> shared_as(const fs::path& folder, const std::string& id) {
  if (const auto said = status())
    if (auto row = row_in((*said)["hubs"], folder, id)) return row;
  const auto list = read_list();
  return list ? row_in((*list)["hubs"], folder, id) : std::nullopt;
}

/** A service of this computer would have no hub to serve: by what the one that runs says, else by the list. */
bool serves_nothing() {
  if (const auto said = status()) return (*said)["hubs"].empty();
  const auto list = read_list();
  return list && (*list)["hubs"].empty();
}

// ── one command at a time ──

/** Held while a command switches the service on or off, and until its hub is served, so that one that gives up doesn't
 *  switch the service off under another. The system frees it when the command ends, however it ends. */
class Switching {
 public:
  Switching() {
    const fs::path dir = paths::home() / "shared";
    std::error_code ec;
    if (fs::create_directories(dir, ec)) fs::permissions(dir, fs::perms::owner_all, ec);
    fd_ = ::open((dir / "command.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd_ < 0 || ::flock(fd_, LOCK_EX | LOCK_NB) == 0) return;  // no room for a lock: the work goes on without
    std::cerr << "paperboat: waiting for another paperboat share to finish\n";
    while (::flock(fd_, LOCK_EX) != 0 && errno == EINTR) {
    }
  }
  ~Switching() { release(); }
  Switching(const Switching&) = delete;
  Switching& operator=(const Switching&) = delete;
  void release() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }

 private:
  int fd_ = -1;
};

// ── what a terminal shows of a share ──

/** The apps of a shared hub print lines of their own, and some run inside the share server. So a share that a terminal
 *  shows has their output in share.log beside its sockets, and the terminal on two descriptors of its own, which the
 *  server is told of for Paperboat's words (apps/share/src/say.ts). Made by the command, before it forks. */
class Apart {
 public:
  Apart() {
    const fs::path log = paths::runtime_dir() / "share.log";
    std::error_code ec;
    fs::create_directories(log.parent_path().parent_path(), ec);
    ::mkdir(log.parent_path().c_str(), 0700);  // fails when it is there
    into_ = ::open(log.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (into_ < 0) return;  // no log: the lines are shown
    // not one of the three, and passed on to Node (which passes them on to nothing)
    out_ = ::fcntl(STDOUT_FILENO, F_DUPFD, 3);
    err_ = ::fcntl(STDERR_FILENO, F_DUPFD, 3);
    if (out_ < 0 || err_ < 0) return;
    ::setenv("PAPERBOAT_SHARE_SAY", (std::to_string(out_) + "," + std::to_string(err_)).c_str(), 1);
    ::setenv("PAPERBOAT_SHARE_LOG", log.c_str(), 1);
  }
  ~Apart() {
    for (const int fd : {into_, out_, err_})
      if (fd >= 0) ::close(fd);
    ::unsetenv("PAPERBOAT_SHARE_SAY");
    ::unsetenv("PAPERBOAT_SHARE_LOG");
  }
  Apart(const Apart&) = delete;
  Apart& operator=(const Apart&) = delete;

  /** In the process that becomes Node, and only calls that are safe after a fork. */
  void enter() const { to(into_, into_); }
  /** Node didn't run: what is said next is for the terminal. */
  void leave() const { to(out_, err_); }

 private:
  void to(int out, int err) const {
    if (out_ < 0 || err_ < 0) return;
    ::dup2(out, STDOUT_FILENO);
    ::dup2(err, STDERR_FILENO);
  }
  int into_ = -1, out_ = -1, err_ = -1;
};

// ── a service of this terminal ──

/** The service as a child that ends with this terminal. */
class Here {
 public:
  explicit Here(const fs::path& script) {
    const Apart apart;
    const pid_t child = ::fork();
    if (child < 0) throw said::error("paperboat.msg.share-not-started", {{"why", "it couldn't be run"}});
    if (child == 0) {
      apart.enter();
      // --terminal: it serves what this command asks of it and leaves the list of hubs alone
      ::execlp("node", "node", script.c_str(), "--serve", "--terminal", static_cast<char*>(nullptr));
      apart.leave();
      static constexpr char no_node[] = "paperboat: sharing needs Node 22.18 or later\n";
      [[maybe_unused]] const auto n = ::write(STDERR_FILENO, no_node, sizeof no_node - 1);  // std::cerr may lock
      ::_exit(127);
    }
    g_child = child;
  }
  bool running() {
    if (status_) return false;
    int status = 0;
    if (::waitpid(static_cast<pid_t>(g_child), &status, WNOHANG) <= 0) return true;
    status_ = status;
    return false;
  }
  /** Its exit code, once it has ended. */
  int wait() {
    int status = status_.value_or(0);
    while (!status_) {
      if (::waitpid(static_cast<pid_t>(g_child), &status, 0) > 0) break;
      if (errno != EINTR) break;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  }
  void end() {
    if (running()) ::kill(static_cast<pid_t>(g_child), SIGTERM);
    wait();
  }

 private:
  std::optional<int> status_;
};

std::string listed(const std::vector<std::string>& names) {
  std::string out;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i) out += i + 1 == names.size() ? " and " : ", ";
    out += names[i];
  }
  return out;
}

// ── the hubs ──

/** The hubs that are shared: what the service says of them. Without one, what the list names, where this computer has the
 *  service that would serve it. */
std::vector<json> shared_hubs() {
  if (const auto said = status()) return (*said)["hubs"].get<std::vector<json>>();
  const auto list = systemd_here() == Systemd::ready ? read_list() : std::nullopt;
  if (!list) return {};
  std::vector<json> hubs;
  for (const auto& row : (*list)["hubs"])
    if (!folder_in(row).empty()) hubs.push_back(row);
  return hubs;
}

fs::path usual_folder(const std::string& name) { return fs::path(variable("HOME")) / "Hubs" / name; }

// root of the computer itself, not of a container's user namespace: user 0 where user ids are the system's own. No
// address can be made for it (address.ts goes by the same test)
bool root_of_the_computer() {
  std::ifstream map("/proc/self/uid_map");
  unsigned long long inside = 1, outside = 1, count = 0;
  return ::geteuid() == 0 && (map >> inside >> outside >> count) && inside == 0 && outside == 0 && count == 4294967295ULL;
}

/** The hub's name as it says it, else its folder's. */
std::string shown_name(const fs::path& folder) {
  const std::string said_in_it = hub::name_of(folder);
  return said_in_it.empty() ? folder.filename().string() : said_in_it;
}

bool is_hub(const fs::path& folder) {
  std::error_code ec;
  return fs::is_directory(folder, ec) && hub::hub_text(folder).has_value();
}

/** A hub that exists already is taken, not made again: ~/Hubs/<name>, else one on your list with that name, else it is
 *  made at ~/Hubs/<name>. */
fs::path folder_of(const std::string& name, const std::vector<hub::Listed>& listed) {
  const fs::path usual = usual_folder(name);
  std::error_code ec;
  if (fs::exists(usual / ".paperboat", ec)) return usual;
  for (const auto& h : listed)
    if (h.name == name && fs::is_directory(h.path, ec)) return h.path;
  return usual;
}

std::string with_tilde(const fs::path& path) {
  const std::string home = variable("HOME"), text = path.string();
  return !home.empty() && text.starts_with(home + "/") ? "~" + text.substr(home.size()) : text;
}

// ── what is run for it ──

/** `args` with what they print kept, in this terminal's process group: Ctrl C reaches them as it reaches this. */
std::pair<bool, std::string> quietly(const std::vector<std::string>& args) {
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  int out[2];
  if (::pipe(out) != 0) return {false, "it couldn't be run"};
  const pid_t child = ::fork();
  if (child == 0) {
    ::dup2(out[1], 1);
    ::dup2(out[1], 2);
    ::close(out[0]);
    ::close(out[1]);
    ::execv(argv[0], argv.data());
    ::_exit(127);
  }
  ::close(out[1]);
  std::string text;
  std::array<char, 4096> buffer{};
  for (;;) {
    const auto n = ::read(out[0], buffer.data(), buffer.size());
    if (n > 0) text.append(buffer.data(), static_cast<std::size_t>(n));
    else if (n == 0 || errno != EINTR) break;
  }
  ::close(out[0]);
  int status = -1;
  while (child > 0 && ::waitpid(child, &status, 0) < 0 && errno == EINTR) {
  }
  return {child > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0, text};
}

std::string self() { return (paths::exe_dir() / "paperboat").string(); }

/** For a hub on this network, where a firewall may keep the others out, as Fedora Server's does: the command that lets
 *  them in, to the port and to the name (mDNS, 5353). An ordinary user may not ask firewalld what is open, only which zone
 *  is the default one, so it is said for every zone but the two known to let them in. Empty with no firewalld. */
std::string firewall_hint(const std::string& open, const std::string& address) {
  if (open != "network") return "";
  const auto zone = ProcessRunner::run_sync({"firewall-cmd", "--get-default-zone"}, {}, {}, std::chrono::seconds(5));
  const std::string name = zone.stdout_text.substr(0, zone.stdout_text.find('\n'));
  if (!zone.ok() || name == "FedoraWorkstation" || name == "trusted") return "";
  return said::words("paperboat.msg.share-firewall", {{"port", address.substr(address.rfind(':') + 1)}});
}

/** For a hub on this network, where nothing answers for this computer's name, as on Ubuntu Server: the command that
 *  installs what does. avahi answers it, else systemd-resolved where mDNS is on for a link. Said only where apt-get is. */
std::string name_hint(const std::string& open, const std::string& address) {
  if (open != "network") return "";
  const auto ran = [](const std::vector<std::string>& argv) { return ProcessRunner::run_sync(argv, {}, {}, std::chrono::seconds(7)); };
  if (ran({"busctl", "--system", "--timeout=5", "call", "org.freedesktop.Avahi", "/", "org.freedesktop.Avahi.Server", "GetHostNameFqdn"}).ok()) return "";
  const std::string mdns = ran({"resolvectl", "mdns"}).stdout_text;
  if (mdns.find("Global: yes") != std::string::npos && mdns.find("): yes") != std::string::npos) return "";
  if (!ran({"apt-get", "--version"}).ok()) return "";
  const std::string host = address.substr(address.find("//") + 2);
  return said::words("paperboat.msg.share-name-unanswered", {{"name", host.substr(0, host.rfind(':'))}});
}

// what a shared hub is served with: the first two are needed, the others are shared where they are
struct App {
  const char *name, *label;
  bool needed;
};
constexpr std::array<App, 4> kApps{{{"malachite", "Malachite", true}, {"julix", "Julix", false}, {"simplicial", "Simplicial", true}, {"articula", "Articula", false}}};

/** Installs the apps that are missing, and says which. */
void install_apps(bool shown, bool turning) {
  std::vector<std::string> installed;
  for (const App& app : kApps) {
    std::error_code ec;
    if (fs::exists(paths::home() / "apps" / (std::string(app.name) + ".toml"), ec)) continue;
    std::pair<bool, std::string> made;
    {
      const Turning turn(std::string("Installing ") + app.label, turning);
      made = quietly({self(), "app", "install", app.name});
    }
    if (g_signal) return;
    if (made.first) installed.push_back(app.label);
    else if (app.needed) throw std::runtime_error(std::string(app.label) + " couldn't be installed:\n" + made.second);
    else std::cerr << app.label << " couldn't be installed, so the hub is shared without it:\n"
                   << made.second;
  }
  if (shown && !installed.empty()) std::cout << "✓ " << listed(installed) << std::endl;
}

/** What was not there before `hub new`. */
struct Before {
  bool parent, folder, data;
};

/** A hub that this run made for itself, taken away again: its .paperboat, and the folders that came with it. */
void unmake(const fs::path& folder, const Before& before) {
  std::optional<hub::Listed> made;
  try {
    made = hub::listed_hub(folder.string(), false);  // one just made brought no packages
  } catch (const hub::HubError&) {  // it never reached your list
  }
  try {
    if (made) hub::forget_listed(*made);
  } catch (const hub::HubError& e) {
    std::cerr << "paperboat: " << folder.string() << " stays on your list of hubs: " << e.what() << "\n";
  }
  std::error_code ec;
  if (before.data) fs::remove_all(folder / ".paperboat", ec);
  if (before.folder) fs::remove(folder, ec);  // only when empty
  if (before.parent) fs::remove(folder.parent_path(), ec);
}

// ── the service of a share ──

/** The service that serves: the user's unit, else one of this terminal (`here`), else the one that answers already. */
struct Service {
  Systemd systemd = Systemd::none;
  bool unit = false, lingers = true, switched_linger = false;
  std::optional<Here> here;
  std::optional<json> said;  // what it says of itself, once it does
  bool ended = false;

  /** Switched on or started, and waited for. With nothing said afterwards, a signal came or `here` said why. */
  void start(const fs::path& script) {
    said = status();
    systemd = systemd_here();
    // a service of a terminal is left as it is: the unit beside it could not start
    unit = systemd == Systemd::ready && (!said || said->value("service", "") == "systemd");
    if (unit) {
      write_drop_in();
      systemctl({"daemon-reload"});
      if (!systemctl({"enable", kUnit})) throw said::error("paperboat.msg.share-not-started", {{"why", "systemctl --user enable failed"}});
      // started, or started again where an upgrade left the one before running
      if (!g_signal && (!said || said->value("paperboat", "") != PAPERBOAT_VERSION)) {
        if (!systemctl({"restart", kUnit})) {
          give_up();
          throw said::error("paperboat.msg.share-not-started", {{"why", "journalctl --user -u paperboat-share says why"}});
        }
        said = await_service([] { return systemctl({"is-failed", "--quiet", kUnit}).has_value() == false; });
      }
      if (said && !g_signal) {
        const bool was_off = lingering_off();
        lingers = linger();
        switched_linger = was_off && lingers;
      }
    } else if (!said) {
      here.emplace(script);
      said = await_service([&] { return here->running(); });
    } else if (said->value("paperboat", "") != PAPERBOAT_VERSION) {
      say_old(script, false);  // a terminal's, which this command talks to and doesn't start again
    }
    if (!said && !here && !g_signal) {
      give_up();
      throw said::error("paperboat.msg.share-not-started", {{"why", "journalctl --user -u paperboat-share says why"}});
    }
  }

  /** Ends the service this share uses: the terminal's own, or the unit, with the lingering this command switched on. */
  void end() {
    if (std::exchange(ended, true)) return;
    if (here) here->end();
    else if (unit) {
      systemctl({"disable", "--now", kUnit});
      if (switched_linger) loginctl("disable-linger");
    }
  }

  /** Nothing comes of this share: what it switched on goes again, unless the service has other hubs. */
  void give_up() {
    if (here || serves_nothing()) end();
  }

  /** The service says itself that it is the one the computer starts. */
  bool computers() const { return said && said->value("service", "") == "systemd"; }

  /** The exit code of the command, once everything is said: a service of this terminal is waited for. */
  int stay() { return here ? here->wait() : 0; }

  /** How long it runs, after "<name> is running". */
  std::string how_long() const {
    if (computers()) return ", and starts again with this computer.";
    if (here)
      return std::string(" while this terminal stays open (Ctrl C ends it): ") +
             (systemd == Systemd::none ? "this computer has no systemd for your user." : "Paperboat's service isn't installed here.");
    return " while the terminal that started sharing stays open.";
  }

  void say_lingering() const {
    if (!lingers)
      std::cout << "It runs while you are signed in here: an administrator keeps it running with loginctl enable-linger "
                << ::getpwuid(::getuid())->pw_name << ".\n";
  }
};

// ── the address (address.ts) ──

/** Waits until this computer has an address for hubs open to `open`, its Tailscale node named after the hub `name`, and
 *  gives it. What Tailscale wants of the person is said once, on `out`, with its page. Nothing: a signal came first. */
std::optional<std::string> await_address(const std::string& open, const std::string& name, std::ostream& out, bool turning) {
  const std::string body = json{{"open", open}, {"name", name}}.dump(-1, ' ', false, json::error_handler_t::replace);
  std::optional<Turning> turn;
  std::string waiting, said_page;
  bool asked_to_sign_in = false;
  while (!g_signal) {
    const auto reply = over_socket().Post("/address", body, "application/json");
    // Ctrl C reaches a service of this terminal too, which then answers no more
    if (g_signal) break;
    if (!reply || reply->status != 200) refused(reply);
    const json step = json::parse(reply->body);
    const std::string state = step.value("state", ""), page = step.value("url", ""), account = step.value("account", "");
    if (asked_to_sign_in && (state == "ready" || state == "allow")) {
      turn.reset();
      out << "✓ Signed in" << (account.empty() ? "" : " as " + account) << std::endl;
      asked_to_sign_in = false;
    }
    if (state == "ready") return step.value("address", "");
    std::string wanted, now = "Reaching Tailscale";
    if (state == "signin") {
      wanted = "Tailscale gives this computer its address. Sign in, once:";
      now = "Waiting for the sign-in";
      asked_to_sign_in = true;
    } else if (state == "approve" || state == "allow") {
      wanted = state == "approve"   ? "Let this computer into your Tailscale network, once:"
               : open == "anywhere" ? "Let people outside your network reach it, once:"
                                    : "Let your network reach it over HTTPS, once:";
      now = "Waiting for your yes";
    }
    if (!page.empty() && page != said_page) {
      turn.reset();
      out << wanted << "\n  " << page << std::endl;
      said_page = page;
    }
    if (!turn || now != waiting) {
      turn.reset();
      turn.emplace(waiting = now, turning);
    }
    std::this_thread::sleep_for(500ms);
  }
  return std::nullopt;
}

/** The address hub `id` loses when it is shared as `open`, or nothing where it keeps it: a hub that is the only one shared
 *  keeps its address, whoever it is open to (service.ts), but for the network's own, which is another. */
std::string address_left(const std::string& id, const std::string& open) {
  const auto said = status();
  if (!said) return "";
  for (const auto& row : (*said)["hubs"])
    if (const std::string before = text_in(row, "open"); text_in(row, "id") == id && before != open &&
                                                         ((*said)["hubs"].size() > 1 || open == "network" || before == "network"))
      return text_in(row, "address");
  return "";
}

/** A line typed at the terminal: nothing when it ends, or a signal comes first (Noted), which reading alone waits past. */
std::optional<std::string> typed_line() {
  pollfd in{.fd = STDIN_FILENO, .events = POLLIN, .revents = 0};
  std::string line;
  while (!g_signal)
    if (::poll(&in, 1, 100) > 0) return std::getline(std::cin, line) ? std::optional(line) : std::nullopt;
  return std::nullopt;
}

json host_link(const std::string& id) {
  const auto reply = over_socket().Post("/hubs/" + id + "/host-link", "", "application/json");
  if (!reply || reply->status != 200) refused(reply);
  return json::parse(reply->body);
}

json row_of(const std::string& id, const std::string& name, const std::string& address, const json& link, const Service& service) {
  return {{"id", id}, {"name", name}, {"url", address + "/h/" + id + "/"}, {"link", link.at("link")}, {"until", link.at("until")}, {"people", link.at("people")}, {"service", service.computers() ? "systemd" : "terminal"}};
}

std::string running_with(const std::string& name, int people) {
  return "✓ " + name + " is running. " +
         (people == 0 ? "Nobody has joined yet." : people == 1 ? "1 person has joined."
                                                               : std::to_string(people) + " people have joined.");
}

/** Takes the hub in `wanted`, or every hub, out of what is shared: their names. With none left the service is off. */
std::vector<std::string> unshare(const std::optional<fs::path>& wanted) {
  const Systemd systemd = systemd_here();
  const auto said = status();
  // a unit that is on and says nothing: its list isn't changed behind it
  if (!said && systemd == Systemd::ready && systemctl({"is-active", "--quiet", kUnit}))
    throw said::error("paperboat.msg.share-no-answer", {{"socket", (paths::runtime_dir() / "share.sock").string()}});
  std::vector<std::string> names;
  std::set<std::string> served;  // the folders a service stops
  std::size_t left = 0;
  const auto picked = [&](const std::string& at) { return !wanted || fs::path(at) == *wanted; };
  if (said) {
    std::vector<std::string> ids;
    for (const auto& row : (*said)["hubs"]) {
      if (!picked(folder_in(row))) {
        ++left;
        continue;
      }
      ids.push_back(row.at("id"));
      names.push_back(row.value("name", ""));
      served.insert(folder_in(row));
    }
    if (!wanted) ids = {""};  // every hub at once
    for (const auto& id : ids) {
      // answered once the hub's apps have ended, which may take as long as they write their files
      auto asked = std::async(std::launch::async, [&id] { return over_socket().Delete(id.empty() ? "/hubs" : "/hubs/" + id); });
      if (asked.wait_for(3s) != std::future_status::ready && !names.empty())
        std::cerr << "paperboat: waiting for the apps of " << listed(names) << " to finish writing\n";
      const auto reply = asked.get();
      if (!reply || reply->status != 204) refused(reply);
    }
  }
  // The computer's service writes its list itself. What a terminal serves isn't in the list, so where none or a terminal's
  // runs, the hubs are taken out of it here.
  if (!said || said->value("service", "") != "systemd") {
    auto list = read_list();
    if (!list && !said) throw said::error("paperboat.msg.share-list-unreadable", {{"file", list_file().string()}});
    if (list) {
      json kept = json::array();
      bool changed = false;
      for (const auto& row : (*list)["hubs"]) {
        const std::string at = folder_in(row);
        if (at.empty() || !picked(at)) {
          kept.push_back(row);
          continue;
        }
        changed = true;
        if (!served.contains(at)) names.push_back(fs::path(at).filename().string());
      }
      left = std::max(left, kept.size());
      if (changed) {
        (*list)["hubs"] = std::move(kept);
        hub::write_file(list_file(), list->dump(2) + "\n", {.mode = 0600, .before_rename = {}});
      }
    }
  }
  // nothing to serve: the computer no longer starts it
  if (!left && systemd == Systemd::ready && !(wanted && names.empty())) systemctl({"disable", "--now", kUnit});
  return names;
}

/** A hub that was shared before, after a share of it that came to nothing: open to whom it was, `before`. `request` is what
 *  the service was asked, which it may have done, all or in part. Where it can't be done, whom it is open to now is said. */
void put_back(json request, const std::string& name, const std::string& before, bool turning) {
  request["open"] = before;
  std::string why;
  {
    const Turning turn("Leaving " + name + " as it was", turning);
    const auto reply = over_socket().Post("/hubs", request.dump(-1, ' ', false, json::error_handler_t::replace), "application/json");
    if (reply && reply->status == 200) return;
    try {
      refused(reply);
    } catch (const std::exception& e) {
      why = e.what();
    }
  }
  const fs::path folder = request.at("folder").get<std::string>();
  const auto row = shared_as(folder, hub::id_of(folder));
  const std::string now = row ? text_in(*row, "open") : "";
  if (now.empty() || now == before) return;  // the service put it back itself, or it is shared no longer
  std::cerr << "paperboat: "
            << said::words("paperboat.msg.share-not-put-back", {{"name", name}, {"now", open_words(now)}, {"before", open_words(before)}, {"why", why}}) << "\n";
}

bool names_folder(const json& rows, const fs::path& folder) {
  return std::ranges::any_of(rows, [&](const json& row) { return fs::path(folder_in(row)) == folder; });
}

/** `paperboat share` typed again: who is in each hub, and a new host link. */
int again(const fs::path& script, bool json_out) {
  Switching switching;
  const Noted noted;
  Service service;
  service.start(script);
  if (g_signal) return service.give_up(), 128 + g_signal;
  if (!service.said) {
    const int code = service.stay();
    return code ? code : 1;  // it said why
  }
  // a service that has just started serves its hubs one after the other
  std::vector<json> hubs = (*service.said)["hubs"].get<std::vector<json>>();
  // each way of sharing needs its address: what Tailscale waits for, a sign-in that ran out too, is said here
  std::map<std::string, std::string> ways;
  for (const auto& hub : hubs)
    if (const std::string open = hub.value("open", ""); open == "anywhere" || open == "tailscale") ways.emplace(open, hub.value("name", ""));
  for (const auto& [open, name] : ways)
    if (!await_address(open, name, json_out ? std::cerr : std::cout, !json_out && ::isatty(0) && ::isatty(1))) return 128 + g_signal;
  if (const auto said = status()) hubs = (*said)["hubs"].get<std::vector<json>>();
  {
    const auto starting = [](const json& hub) { return !hub.value("running", false) && !hub.contains("error"); };
    const Turning turn("Starting", !json_out && ::isatty(0) && ::isatty(1) && std::ranges::any_of(hubs, starting));
    for (const auto end = std::chrono::steady_clock::now() + 2min;
         !g_signal && std::ranges::any_of(hubs, starting) && std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(200ms)) {
      const auto said = status();
      if (!said) break;
      hubs = (*said)["hubs"].get<std::vector<json>>();
    }
  }
  if (g_signal) return 128 + g_signal;
  json rows = json::array();
  bool first = true;
  for (const auto& hub : hubs) {
    const std::string name = hub.value("name", ""), address = hub.value("address", "");
    if (!hub.value("running", false)) {
      if (json_out) rows.push_back({{"id", hub.value("id", "")}, {"name", name}, {"error", hub.value("error", "it is starting")}});
      else std::cout << name << " isn't shared yet: " << hub.value("error", "it is starting.") << std::endl;
      continue;
    }
    const json link = host_link(hub.at("id"));
    if (json_out) {
      rows.push_back(row_of(hub.at("id"), name, address, link, service));
      continue;
    }
    if (!std::exchange(first, false)) std::cout << "\n";
    std::cout << running_with(name, link.value("people", 0)) << "\n"
              << "A link for another computer of yours. It works once and makes you the host there.\n\n  " << link.value("link", "") << std::endl;
  }
  if (json_out) std::cout << rows.dump(2) << std::endl;
  else service.say_lingering();
  switching.release();
  return service.stay();
}

}  // namespace

void set_environment() {
  find_runtime_dir();
  ::setenv("PAPERBOAT_BIN", (paths::exe_dir() / "paperboat").c_str(), 1);
  ::setenv("PAPERBOAT_HOME", paths::home().c_str(), 1);
  ::setenv("PAPERBOAT_SHARE_VERSION", PAPERBOAT_VERSION, 1);
}

void warn_as_root(bool terminal) {
  if (::geteuid() == 0) (terminal ? std::cout : std::cerr) << said::words("paperboat.msg.share-as-root") << std::endl;
}

void serve(const fs::path& script) {
  set_environment();
  ::execlp("node", "node", script.c_str(), "--serve", static_cast<char*>(nullptr));
}

void share_folder(const fs::path& script, const fs::path& folder) {
  set_environment();
  warn_as_root(::isatty(0) && ::isatty(1));
  const Apart apart;
  std::cout << std::flush;
  apart.enter();
  ::execlp("node", "node", script.c_str(), folder.c_str(), "--run-code", static_cast<char*>(nullptr));
  apart.leave();
}

void say_old(const fs::path& script, bool unit) {
  std::string service, terminal;
  for (const Running& one : running(script))
    if (one.version != PAPERBOAT_VERSION) (one.unit ? service : terminal) = one.version;
  if (unit && !service.empty())
    std::cerr << "paperboat: " << said::words("paperboat.msg.share-old", {{"now", PAPERBOAT_VERSION}, {"was", service}}) << std::endl;
  if (!terminal.empty())
    std::cerr << "paperboat: " << said::words("paperboat.msg.share-old-terminal", {{"now", PAPERBOAT_VERSION}, {"was", terminal}}) << std::endl;
}

void apps_updated(const fs::path& script, const std::string& apps) {
  find_runtime_dir();  // where the user's systemd is asked
  bool service = false, terminal = false;
  for (const Running& one : running(script))
    if (one.home == paths::home().string()) (one.unit ? service : terminal) = true;  // another home has apps of its own
  if (service) {
    // not waited for: this command may be one of the service's own, which ends with it
    const bool asked = systemctl({"--no-block", "try-restart", kUnit}).has_value();
    std::cerr << "paperboat: " << said::words(asked ? "paperboat.msg.share-apps-restarting" : "paperboat.msg.share-apps-not-restarted", {{"apps", apps}})
              << std::endl;
  }
  if (terminal) std::cerr << "paperboat: " << said::words("paperboat.msg.share-apps-terminal", {{"apps", apps}}) << std::endl;
}

std::vector<std::pair<std::string, int>> people_here() {
  std::vector<std::pair<std::string, int>> out;
  find_runtime_dir();
  const auto said = status(2s);  // an update doesn't wait on a service that doesn't answer
  if (!said || said->value("service", "") != "systemd") return out;
  for (const json& hub : (*said)["hubs"])
    if (const int here = hub.value("here", 0); here > 0) out.emplace_back(hub.value("name", ""), here);
  return out;
}

int share(const fs::path& script, const Asked& asked) {
  if (asked.open && !is_way(*asked.open)) throw said::error("paperboat.msg.share-open", {{"open", *asked.open}});
  std::error_code ec;
  if (asked.folder && !fs::is_directory(*asked.folder, ec)) throw said::error("paperboat.msg.not-a-folder", {{"path", asked.folder->string()}});
  if (asked.name && !hub::valid_hub_name(*asked.name)) throw said::error("paperboat.msg.share-name", {{"name", *asked.name}});
  // before anything is installed or switched on for it
  if (asked.folder && !is_hub(*asked.folder)) throw said::error("paperboat.msg.share-not-a-hub", {{"folder", fs::canonical(*asked.folder).string()}});
  set_environment();
  // before anything is started, asked or warned of: nothing is shared then. No address from Tailscale can be made for the
  // computer's own root; on this network alone none is needed
  if (root_of_the_computer() && asked.open != "network" && (asked.folder || asked.name || asked.open || shared_hubs().empty()))
    throw said::error("paperboat.msg.share-root-no-address", {});
  const bool terminal = !asked.json && ::isatty(0) && ::isatty(1);
  warn_as_root(terminal);
  if (!asked.folder && !asked.name && !asked.open && !shared_hubs().empty()) return again(script, asked.json);

  // what <hub folder>, --name and --open don't say is asked, on a terminal
  std::optional<std::string> name = asked.name, open = asked.open;
  std::vector<hub::Listed> listed_here;
  if (!asked.folder) listed_here = hub::listed_hubs();
  bool questioned = false;
  if (!open || (!asked.folder && !name)) {
    if (!terminal) throw said::error(asked.folder || name ? "paperboat.msg.share-say-open" : "paperboat.msg.share-say-name", {});
    // a folder says which hub: its name stands, and only who may reach it is asked
    const auto answers = ask({.name = asked.folder ? std::optional(shown_name(fs::canonical(*asked.folder))) : name,
                              .open = open,
                              .proposed = listed_here.size() == 1 ? listed_here.front().name : "",
                              .folder = [&](const std::string& typed) {
                                return with_tilde(asked.folder ? fs::canonical(*asked.folder) : folder_of(typed, listed_here));
                              }});
    if (!answers) return 130;
    name = answers->name;
    open = answers->open;
    questioned = true;
  }

  // one share at a time, and from here on a signal takes back what was made and switched on
  Switching switching;
  const Noted noted;
  install_apps(!asked.json, terminal);
  if (g_signal) return 128 + g_signal;

  fs::path folder = asked.folder ? *asked.folder : folder_of(*name, listed_here);
  std::optional<Before> made;  // a hub this run made
  if (!is_hub(folder)) {
    const Before before{.parent = !fs::exists(folder.parent_path(), ec), .folder = !fs::exists(folder, ec), .data = !fs::exists(folder / ".paperboat", ec)};
    const auto [ok, why] = quietly({self(), "hub", "new", *name, "--in", folder.string()});
    if (g_signal) return unmake(folder, before), 128 + g_signal;
    if (!ok) throw std::runtime_error("the hub couldn't be made:\n" + why);
    made = before;
  }
  folder = fs::canonical(folder);
  // what there was before this share: a share that comes to nothing leaves that, and takes back the rest
  const auto before = status();
  const bool was_served = before && names_folder((*before)["hubs"], folder);
  const auto was = shared_as(folder, hub::id_of(folder));

  Service service;
  json request;  // what the service was asked to share, once it was
  bool served = false;  // the service said that it serves it
  json shared, link;
  const std::string hub_name = shown_name(folder);
  const auto take_back = [&] {
    try {
      if (!was) {
        // where the service was ended under the request, its list may name the hub already
        if (served || service.ended) unshare(folder);
      } else if (const std::string open_before = text_in(*was, "open");
                 // a service of this terminal served nothing before, and ends
                 !request.is_null() && !service.here && !open_before.empty() && open_before != *open) {
        put_back(request, hub_name, open_before, terminal);
      }
    } catch (const std::exception& e) {
      std::cerr << "paperboat: " << e.what() << "\n";
    }
    service.give_up();
    if (made) unmake(folder, *made);
  };
  try {
    {
      const Turning turn("Starting " + hub_name, terminal);
      service.start(script);
    }
    std::optional<std::string> at;
    if (service.said && !g_signal) at = await_address(*open, hub_name, asked.json ? std::cerr : std::cout, terminal);
    // a hub that moves says so before it does: what was saved and sent leads to where it was
    if (const std::string from = at ? address_left(hub::id_of(folder), *open) : ""; !from.empty() && from != *at) {
      (terminal ? std::cout : std::cerr) << said::words("paperboat.msg.share-moves", {{"name", hub_name}, {"from", from}, {"to", *at}}) << std::endl;
      if (terminal) {
        std::cout << "Share it at the new address? [y/N] " << std::flush;
        const auto answer = typed_line();
        if (!g_signal && answer != "y" && answer != "Y" && answer != "yes") throw said::error("paperboat.msg.share-not-moved", {{"name", hub_name}});
      }
    }
    if (at && !g_signal) {
      const Turning turn("Starting " + hub_name, terminal);
      request = {{"folder", folder.string()}, {"open", *open}};
      // where the apps that are started for it look for programs: a service that runs keeps its own otherwise
      if (const std::string path = variable("PATH"); !path.empty()) request["path"] = path;
      const bool nothing_served = serves_nothing();
      auto asking = std::async(std::launch::async, [body = request.dump(-1, ' ', false, json::error_handler_t::replace)] {
        return over_socket().Post("/hubs", body, "application/json");
      });
      while (asking.wait_for(100ms) != std::future_status::ready)
        // with nothing else to serve, the service is ended while it still starts the hub
        if (g_signal && nothing_served) service.end();
      const auto reply = asking.get();
      served = reply && reply->status == 200;
      if (!g_signal) {
        if (!served) refused(reply);
        shared = json::parse(reply->body);
        link = host_link(shared.at("id"));
      }
    }
  } catch (...) {
    take_back();
    if (g_signal) return 128 + g_signal;
    throw;
  }
  if (g_signal) return take_back(), 128 + g_signal;
  if (!service.said) {  // the service of this terminal ended, and said why
    const int code = service.stay();
    take_back();
    return code ? code : 1;
  }
  switching.release();  // it is served: the next command may go ahead

  const std::string id = shared.at("id"), said_name = shared.at("name"), address = shared.at("address");
  // said once: where it was chosen at the questions, it stands above already
  const bool unsaid = *open == "network" && !questioned;
  // what keeps others from a hub on this network, each with its command
  const auto say_hints = [&](std::ostream& out) {
    for (const std::string& hint : {name_hint(*open, address), firewall_hint(*open, address)})
      if (!hint.empty()) out << hint << std::endl;
  };
  if (asked.json) {
    std::cout << row_of(id, said_name, address, link, service).dump(2) << std::endl;
    if (unsaid) std::cerr << said::words("paperboat.msg.share-unencrypted") << std::endl;
    say_hints(std::cerr);
  } else {
    if (was_served) std::cout << running_with(said_name, link.value("people", 0)) << "\n";
    else std::cout << "✓ " << address << "\n✓ " << said_name << " is running" << service.how_long() << "\n";
    service.say_lingering();
    if (unsaid) std::cout << said::words("paperboat.msg.share-unencrypted") << "\n";
    say_hints(std::cout);
    std::cout << "Open this link on your own computer. It works once and makes you the host.\n\n  " << link.value("link", "") << std::endl;
  }
  return service.stay();
}

int stop(const std::string& folder, bool json_out) {
  const std::optional<fs::path> wanted = folder.empty() ? std::nullopt : std::optional(fs::weakly_canonical(fs::absolute(folder)));
  set_environment();
  const Switching switching;
  const std::vector<std::string> names = unshare(wanted);
  if (wanted && names.empty()) throw said::error("paperboat.msg.share-not-shared", {{"folder", wanted->string()}});
  if (json_out) std::cout << json{{"stopped", names}}.dump(2) << std::endl;
  else if (names.empty()) std::cout << "Nothing was shared." << std::endl;
  else std::cout << "✓ " << listed(names) << (names.size() == 1 ? " is" : " are") << " no longer shared." << std::endl;
  return 0;
}

}  // namespace paperboat::share
