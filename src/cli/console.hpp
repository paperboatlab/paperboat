// The Console's lines (docs/control.md "Console"): a command says what it does to a paperboatd that already runs, for the
// Launcher's Console. Nothing here starts a daemon, waits for one or changes what the command does: the socket is written
// without blocking, and what it can't take is left out. What could hold a password or a token is struck out here, before
// it leaves the command.
#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace console {

// A word of the command as typed. `name`: the command's own words and its flags' names, shown as they are. Else an
// argument, shown only when commands.toml's `told` says so (`told`).
struct Word {
  std::string text;
  bool told = false;
  bool name = false;
};

struct Run {
  std::filesystem::path socket;
  std::string from;          // who started it (PAPERBOAT_FROM, else "terminal")
  std::string of;            // what who started it knows the run by (PAPERBOAT_RUN)
  std::vector<Word> words;   // the command, as typed
  bool output = false;       // what it prints is said too
  bool errors_only = false;  // ... but not to stdout: that is a document (--json)
};

// Says the command and, from here on, what it prints. Nothing where no paperboatd answers.
void start(const Run& run);
// How it ended, `why` where it didn't go well. Once: what the command prints afterwards is its own.
void end(bool ok, std::string_view why = {});
// What it changed or was refused (report_change, report_refusal): the end line carries it.
void changed(const nlohmann::json& change);
// A progress line, said without being printed: it takes the place of the one before it under `key`.
void progress(const std::string& key, std::string_view line);

// While one lives, each line the command prints takes the place of the one before it under `key`: a download.
class Progress {
 public:
  explicit Progress(std::string key);
  ~Progress();
  Progress(const Progress&) = delete;
  Progress& operator=(const Progress&) = delete;

 private:
  std::string was_;
};

}  // namespace console
