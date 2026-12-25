#include "share.hpp"

#include "hub.hpp"
#include "said.hpp"
#include "paperboat/paths.hpp"
#include "paperboat/process.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <iterator>
#include <optional>
#include <set>
#include <thread>
#include <vector>

#include <fcntl.h>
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

// What the service and what it starts need to know of this Paperboat.
void set_environment() {
  find_runtime_dir();
  ::setenv("PAPERBOAT_BIN", (paths::exe_dir() / "paperboat").c_str(), 1);
  ::setenv("PAPERBOAT_HOME", paths::home().c_str(), 1);
  ::setenv("PAPERBOAT_SHARE_VERSION", PAPERBOAT_VERSION, 1);
}

// ── the socket (control.ts) ──

httplib::Client over_socket() {
  httplib::Client http((paths::runtime_dir() / "share.sock").string());
  http.set_address_family(AF_UNIX);
  http.set_read_timeout(std::chrono::minutes(5));  // a hub is answered for once its apps serve it
  return http;
}

/** What the running service says of itself and its hubs; nothing when none answers. */
std::optional<json> status() {
  const auto reply = over_socket().Get("/");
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

std::string folder_in(const json& row) { return row.is_object() && row.contains("folder") && row["folder"].is_string() ? row["folder"].get<std::string>() : ""; }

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

// ── a service of this terminal ──

/** The service as a child that ends with this terminal. */
class Here {
 public:
  explicit Here(const fs::path& script) {
    const pid_t child = ::fork();
    if (child < 0) throw said::error("paperboat.msg.share-not-started", {{"why", "it couldn't be run"}});
    if (child == 0) {
      // --terminal: it serves what this command asks of it and leaves the list of hubs alone
      ::execlp("node", "node", script.c_str(), "--serve", "--terminal", static_cast<char*>(nullptr));
      std::cerr << "paperboat: sharing needs Node 22.18 or later\n";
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
  for (std::size_t i = 0; i < names.size(); ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and "
                                                                                             : ", ") +
                                                        names[i];
  return out;
}

}  // namespace

void serve(const fs::path& script) {
  set_environment();
  ::execlp("node", "node", script.c_str(), "--serve", static_cast<char*>(nullptr));
}

int share(const fs::path& script, const Asked& asked) {
  if (asked.open != "anywhere" && asked.open != "tailscale") throw said::error("paperboat.msg.share-open", {{"open", asked.open}});
  std::error_code ec;
  if (!fs::is_directory(asked.folder, ec)) throw said::error("paperboat.msg.not-a-folder", {{"path", asked.folder.string()}});
  const fs::path folder = fs::canonical(asked.folder);
  // before anything is switched on for it
  if (!hub::hub_text(folder)) throw said::error("paperboat.msg.share-not-a-hub", {{"folder", folder.string()}});
  set_environment();

  Switching switching;
  const Noted noted;
  auto said = status();
  const Systemd systemd = systemd_here();
  // a service of a terminal is left as it is: the unit beside it could not start
  const bool unit = systemd == Systemd::ready && (!said || said->value("service", "") == "systemd");
  std::optional<Here> here;
  bool lingers = true, switched_linger = false;
  // ends the service this share uses: the terminal's own, or the unit, with the lingering this command switched on
  const auto end_service = [&] {
    if (here) here->end();
    else if (unit) {
      systemctl({"disable", "--now", kUnit});
      if (switched_linger) loginctl("disable-linger");
    }
  };
  // nothing comes of this share: what it switched on goes again, unless the service has other hubs
  const auto give_up = [&] {
    if (here || serves_nothing()) end_service();
  };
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
  }
  if (g_signal) return give_up(), 128 + g_signal;
  if (!said) {
    if (here) {
      const int code = here->wait();
      return code ? code : 1;  // it said why
    }
    give_up();
    throw said::error("paperboat.msg.share-not-started", {{"why", "journalctl --user -u paperboat-share says why"}});
  }

  // what there was before this share: an interrupted one leaves that, and takes back the rest
  const bool nothing_served = serves_nothing();
  bool shared_before = false;
  if (const auto now = status())
    for (const auto& row : (*now)["hubs"]) shared_before = shared_before || folder_in(row) == folder.string();
  json request = {{"folder", folder.string()}, {"open", asked.open}};
  // where the apps that are started for it look for programs: a service that runs keeps its own otherwise
  if (const std::string path = variable("PATH"); !path.empty()) request["path"] = path;
  auto asking = std::async(std::launch::async, [body = request.dump(-1, ' ', false, json::error_handler_t::replace)] {
    return over_socket().Post("/hubs", body, "application/json");
  });
  bool ended = false;
  while (asking.wait_for(100ms) != std::future_status::ready)
    // with nothing else to serve, the service is ended while it still starts the hub
    if (g_signal && nothing_served && !ended) {
      end_service();
      ended = true;
    }
  const auto reply = asking.get();
  if (g_signal) {
    if (!ended) {
      // served before this was noticed: a hub that was not shared before is let go again
      if (!shared_before && reply && reply->status == 200) over_socket().Delete("/hubs/" + json::parse(reply->body).value("id", ""));
      give_up();
    }
    return 128 + g_signal;
  }
  if (!reply || reply->status != 200) {
    give_up();
    refused(reply);
  }
  switching.release();  // it is served: the next command may go ahead
  const json made = json::parse(reply->body);
  const std::string name = made.at("name"), url = made.at("address").get<std::string>() + "/h/" + made.at("id").get<std::string>() + "/";
  const bool computers = said->value("service", "") == "systemd";  // the service says itself how it runs
  if (asked.json) {
    std::cout << json{{"id", made["id"]}, {"name", name}, {"url", url}, {"service", computers ? "systemd" : "terminal"}, {"codeFile", made.value("codeFile", "")}}.dump(2) << std::endl;
  } else {
    if (computers) std::cout << "✓ " << name << " is running, and starts again with this computer.\n";
    else if (here)
      std::cout << "✓ " << name << " is running while this terminal stays open (Ctrl C ends it): "
                << (systemd == Systemd::none ? "this computer has no systemd for your user." : "Paperboat's service isn't installed here.") << "\n";
    else std::cout << "✓ " << name << " is running while the terminal that started sharing stays open.\n";
    if (!lingers)
      std::cout << "It runs while you are signed in here: an administrator keeps it running with loginctl enable-linger "
                << ::getpwuid(::getuid())->pw_name << ".\n";
    std::cout << "\n  " << url << "\n  Developer code "
              << (::isatty(1) ? made.value("code", "") : "in " + made.value("codeFile", "")) << std::endl;
  }
  return here ? here->wait() : 0;
}

int stop(const std::string& folder, bool json_out) {
  const std::optional<fs::path> wanted = folder.empty() ? std::nullopt : std::optional(fs::weakly_canonical(fs::absolute(folder)));
  set_environment();
  const Switching switching;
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
      const auto reply = over_socket().Delete(id.empty() ? "/hubs" : "/hubs/" + id);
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
  if (wanted && names.empty()) throw said::error("paperboat.msg.share-not-shared", {{"folder", wanted->string()}});
  // nothing to serve: the computer no longer starts it
  if (!left && systemd == Systemd::ready) systemctl({"disable", "--now", kUnit});
  if (json_out) std::cout << json{{"stopped", names}}.dump(2) << std::endl;
  else if (names.empty()) std::cout << "Nothing was shared." << std::endl;
  else std::cout << "✓ " << listed(names) << (names.size() == 1 ? " is" : " are") << " no longer shared." << std::endl;
  return 0;
}

}  // namespace paperboat::share
