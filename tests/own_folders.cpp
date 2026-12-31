// A test's own folders, never the person's: the rule of scripts/own-folders.mts, for the test programs without
// sandbox_guard.cpp. Run directly or by ctest, outside scripts/sandbox.sh, one moves what would be the person's to a
// folder of this run's own before the first case starts, and stops where something of the person's is left. Windows has
// other variables and is not covered.
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#ifndef _WIN32
#include <pwd.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

extern char** environ;

namespace {
namespace fs = std::filesystem;

const std::map<std::string, std::string> kGiven{{"HOME", "home"},
                                                {"PAPERBOAT_HOME", "paperboat"},
                                                {"PAPERBOAT_RUNTIME_DIR", "run/paperboat"},
                                                {"XDG_RUNTIME_DIR", "run"}};
// a program or a checkout of the person's, which a test reads
const std::initializer_list<std::string_view> kKept{"PAPERBOATD", "PAPERBOAT_BIN", "PAPERBOAT_EXAMPLES_DIR",
                                                    "PAPERBOAT_DOWNLOADS"};

fs::path real(const fs::path& p) {
  std::error_code ec;
  const fs::path r = fs::weakly_canonical(p, ec);
  return ec ? p.lexically_normal() : r;
}

bool inside(const fs::path& p, const fs::path& dir) {
  const fs::path rel = p.lexically_relative(dir);
  return !rel.empty() && *rel.begin() != "..";
}

// Whether `value` of the variable `name` is one of the person's own places.
bool theirs(const std::string& name, const std::string& value) {
  const passwd* me = getpwuid(getuid());
  const fs::path home = me ? me->pw_dir : "";
  const std::string uid = std::to_string(getuid());
  const fs::path p = real(value), runtime = "/run/user/" + uid;
  if (name == "HOME") return p == real(home);
  if (inside(p, runtime)) return !inside(p, runtime / "pb-sandbox");
  const std::map<std::string, std::string> whole{{"XDG_CONFIG_HOME", ".config"},
                                                 {"XDG_DATA_HOME", ".local/share"},
                                                 {"XDG_STATE_HOME", ".local/state"},
                                                 {"XDG_DOCUMENTS_DIR", "Documents"}};
  if (const auto it = whole.find(name); it != whole.end()) return p == real(home / it->second);
  for (const fs::path& dir : {home / ".local/share/paperboat", home / ".config/paperboat", home / "Documents/paperboat",
                              fs::path("/tmp/paperboat-" + uid)})
    if (inside(p, real(dir))) return true;
  return false;
}

// What of this environment is the person's, by name. Unset is theirs too: the platform falls back to their folders.
std::vector<std::string> personal() {
  std::vector<std::string> found;
  for (const auto& [name, own] : kGiven)
    if (const char* v = std::getenv(name.c_str()); !v || !*v || theirs(name, v)) found.push_back(name);
  for (char** e = environ; *e; ++e) {
    const std::string_view entry = *e;
    const std::string name{entry.substr(0, entry.find('='))};
    const std::string value{entry.substr(entry.find('=') + 1)};
    bool skip = kGiven.contains(name) || !(name.starts_with("XDG_") || name.starts_with("PAPERBOAT_"));
    for (const std::string_view kept : kKept) skip = skip || name == kept;
    if (!skip && value.starts_with('/') && theirs(name, value)) found.push_back(name);
  }
  return found;
}

// What still runs of a run: the programs that name `folder` in their command line, which is this run's alone, and
// the pause process podman keeps for the run's runtime folder, which names nothing and has its number written there.
std::vector<pid_t> naming(const fs::path& folder) {
  std::vector<pid_t> found;
  std::FILE* ps = popen("ps -axww -o pid=,args=", "r");
  if (!ps) return found;
  const std::string under = folder.string() + "/";
  long pause = 0;
  if (std::ifstream file{folder / "run/libpod/tmp/pause.pid"}; !(file >> pause)) pause = 0;
  std::string line;
  for (int c = std::fgetc(ps); c != EOF; c = std::fgetc(ps)) {
    if (c != '\n') {
      line += static_cast<char>(c);
      continue;
    }
    const long pid = std::atol(line.c_str());
    if (line.find(under) != std::string::npos || (pause > 0 && pid == pause)) found.push_back(static_cast<pid_t>(pid));
    line.clear();
  }
  pclose(ps);
  return found;
}

// Stops what the cases' programs left running, a paperboatd above all, and waits a few seconds at most until it is gone:
// one that still ran would write the folder again.
void stop(const fs::path& folder) {
  for (const pid_t pid : naming(folder)) kill(pid, SIGTERM);
  for (int i = 0; i < 100 && !naming(folder).empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
}

struct OwnFolders : Catch::EventListenerBase {
  using EventListenerBase::EventListenerBase;
  fs::path made;
  void testRunStarting(Catch::TestRunInfo const&) override {  // not on --list-tests, which starts nothing
    const std::vector<std::string> move = personal();
    if (move.empty()) return;
    char run[] = "/tmp/pb-test-XXXXXX";  // not the temporary folder: too long for a socket
    if (mkdtemp(run)) made = run;
    // no container from a run outside a sandbox: its image would be pulled into this run's folder, which can't remove it
    for (const std::string& name : move)
      if (name == "HOME") setenv("PAPERBOAT_BACKENDS", "native", 0);
    for (const std::string& name : move) {
      if (const auto it = kGiven.find(name); it != kGiven.end() && !made.empty()) {
        std::error_code ec;
        fs::create_directories(made / it->second, ec);
        fs::permissions(made / it->second, fs::perms::owner_all, ec);
        setenv(name.c_str(), (made / it->second).c_str(), 1);
      } else {
        unsetenv(name.c_str());
      }
    }
    const std::vector<std::string> left = personal();
    if (left.empty()) return;
    std::string names;
    for (const std::string& name : left) names += " " + name;
    std::fprintf(stderr, "this run would use your own folders:%s: run it in scripts/sandbox.sh\n", names.c_str());
    std::exit(2);
  }
  void testRunEnded(Catch::TestRunStats const&) override {
    if (made.empty()) return;
    stop(made);
    std::error_code ec;
    fs::remove_all(made, ec);
  }
};
}  // namespace

CATCH_REGISTER_LISTENER(OwnFolders)
#endif
