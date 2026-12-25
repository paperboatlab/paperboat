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
#include <iostream>
#include <iterator>
#include <optional>
#include <thread>
#include <vector>

#include <pwd.h>
#include <sys/socket.h>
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

// What the service and what it starts need to know of this Paperboat.
void set_environment() {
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
  if (!reply) throw said::error("paperboat.msg.share-no-answer", {{"socket", (paths::runtime_dir() / "share.sock").string()}});
  const json said = json::parse(reply->body, nullptr, false);
  throw std::runtime_error(said.is_object() ? said.value("error", "the share service refused") : "the share service refused");
}

/** The status once the service answers, as long as `there` says one is coming. */
std::optional<json> await_service(const std::function<bool()>& there) {
  for (const auto end = std::chrono::steady_clock::now() + 30s; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(100ms)) {
    if (auto said = status()) return said;
    if (!there()) break;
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

/** The computer starts this user's services without a sign-in from now on. False: it may not be asked without root. */
bool linger() {
  const passwd* me = ::getpwuid(::getuid());
  return me && ProcessRunner::run_sync({"loginctl", "--no-ask-password", "enable-linger", me->pw_name}, {}, {}, 30s).ok();
}

// ── a service of this terminal ──

volatile std::sig_atomic_t g_child = 0, g_interrupted = 0;

/** The service as a child that ends with this terminal. */
class Here {
 public:
  explicit Here(const fs::path& script) {
    const pid_t child = ::fork();
    if (child < 0) throw said::error("paperboat.msg.share-not-started", {{"why", "it couldn't be run"}});
    if (child == 0) {
      ::execlp("node", "node", script.c_str(), "--serve", static_cast<char*>(nullptr));
      std::cerr << "paperboat: sharing needs Node 22.18 or later\n";
      ::_exit(127);
    }
    g_child = child;
    // Ctrl C reaches both: the service ends what it started, and this waits for that. The others are handed on.
    std::signal(SIGINT, [](int) { g_interrupted = 1; });
    const auto pass = [](int signal) {
      if (g_child > 0) ::kill(static_cast<pid_t>(g_child), signal);
    };
    std::signal(SIGTERM, pass);
    std::signal(SIGHUP, pass);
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
  set_environment();

  auto said = status();
  const Systemd systemd = systemd_here();
  // a service of another terminal is left as it is: the unit beside it could not start
  const bool unit = systemd == Systemd::ready && (!said || systemctl({"is-active", "--quiet", kUnit}));
  std::optional<Here> here;
  bool lingers = true;
  if (unit) {
    write_drop_in();
    systemctl({"daemon-reload"});
    if (!systemctl({"enable", kUnit})) throw said::error("paperboat.msg.share-not-started", {{"why", "systemctl --user enable failed"}});
    // started, or started again where an upgrade left the one before running
    if (!said || said->value("paperboat", "") != PAPERBOAT_VERSION) {
      if (!systemctl({"restart", kUnit})) throw said::error("paperboat.msg.share-not-started", {{"why", "journalctl --user -u paperboat-share says why"}});
      said = await_service([] { return systemctl({"is-failed", "--quiet", kUnit}).has_value() == false; });
    }
    lingers = linger();
  } else if (!said) {
    here.emplace(script);
    said = await_service([&] { return here->running(); });
  }
  if (!said) {
    if (here) {
      const int code = here->wait();
      return g_interrupted ? 130 : code ? code
                                        : 1;  // it said why
    }
    throw said::error("paperboat.msg.share-not-started", {{"why", "journalctl --user -u paperboat-share says why"}});
  }

  const auto reply = over_socket().Post("/hubs", json{{"folder", folder.string()}, {"open", asked.open}}.dump(), "application/json");
  if (!reply || reply->status != 200) {
    if (here && g_interrupted) return here->wait(), 130;
    if (here) here->end();
    refused(reply);
  }
  const json made = json::parse(reply->body);
  const std::string name = made.at("name"), url = made.at("address").get<std::string>() + "/h/" + made.at("id").get<std::string>() + "/";
  const char* kept = here ? "terminal" : "systemd";
  if (asked.json) {
    std::cout << json{{"id", made["id"]}, {"name", name}, {"url", url}, {"service", unit ? "systemd" : kept}, {"codeFile", made.value("codeFile", "")}}.dump(2) << std::endl;
  } else {
    if (unit) std::cout << "✓ " << name << " is running, and starts again with this computer.\n";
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
  const Systemd systemd = systemd_here();
  std::vector<std::string> names;
  std::size_t left = 0;
  const auto picked = [&](const json& row) { return !wanted || fs::path(row.value("folder", "")) == *wanted; };
  if (const auto said = status()) {
    std::vector<std::string> ids;
    for (const auto& row : (*said)["hubs"]) {
      if (!picked(row)) {
        ++left;
        continue;
      }
      ids.push_back(row.at("id"));
      names.push_back(row.value("name", ""));
    }
    if (wanted && ids.empty()) throw said::error("paperboat.msg.share-not-shared", {{"folder", wanted->string()}});
    if (!wanted) ids = {""};  // every hub at once
    for (const auto& id : ids) {
      const auto reply = over_socket().Delete(id.empty() ? "/hubs" : "/hubs/" + id);
      if (!reply || reply->status != 204) refused(reply);
    }
  } else {
    // no service runs: the list is this command's to change
    const fs::path file = paths::home() / "shared" / "hubs.json";
    std::ifstream in(file);
    json list = in ? json::parse(in, nullptr, false) : json{{"version", 1}, {"hubs", json::array()}};
    if (!list.is_object() || !list.contains("hubs") || !list["hubs"].is_array())
      throw said::error("paperboat.msg.share-list-unreadable", {{"file", file.string()}});
    json kept = json::array();
    for (const auto& row : list["hubs"]) {
      if (picked(row)) names.push_back(fs::path(row.value("folder", "")).filename().string());
      else kept.push_back(row);
    }
    left = kept.size();
    if (wanted && names.empty()) throw said::error("paperboat.msg.share-not-shared", {{"folder", wanted->string()}});
    if (!names.empty()) {
      list["hubs"] = std::move(kept);
      hub::write_file(file, list.dump(2) + "\n", {.mode = 0600, .before_rename = {}});
    }
  }
  // nothing to serve: the computer no longer starts it
  if (!left && systemd == Systemd::ready) systemctl({"disable", "--now", kUnit});
  if (json_out) std::cout << json{{"stopped", names}}.dump(2) << std::endl;
  else if (names.empty()) std::cout << "Nothing was shared." << std::endl;
  else std::cout << "✓ " << listed(names) << (names.size() == 1 ? " is" : " are") << " no longer shared." << std::endl;
  return 0;
}

}  // namespace paperboat::share
