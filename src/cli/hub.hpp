#pragma once

// Native hub management and #732 read-only overview (`paperboat hub ...`).
// Unified hub metadata lives in `.paperboat/hub.toml`; history git store lives in
// `$PAPERBOAT_HOME/hubs/<id>/git` (no `.git` inside hub folders).

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace paperboat::hub {

namespace fs = std::filesystem;
using json = nlohmann::json;

inline constexpr const char* kMetaDir = ".paperboat";
inline constexpr const char* kConfigFile = "hub.toml";
inline constexpr int kSchema = 3;

inline fs::path config_path(const fs::path& root) { return root / kMetaDir / kConfigFile; }

// What a hub keeps and leaves out when its hub.toml says nothing (Malachite's defaults, which a hub made here has too):
// versions and trash for ever, and what apps export into out/ (made again from the hub) not versioned.
inline constexpr const char* kDefaultKeep = "always";
inline constexpr const char* kDefaultIgnore = ".paperboat/out/ out/ *.tmp";

struct HubConfig {
  std::string id;
  std::string name;
  std::string author;
  std::string created;
  std::string keep = kDefaultKeep;  // 90d | 1y | always
  std::string ignore = kDefaultIgnore;
  int schema = kSchema;
  std::string notice;  // not empty: hub.toml isn't strict TOML, and only its top-level settings were read (why)
};

struct KnownHub {
  std::string id;
  std::string path;
  std::string place;  // local | google-drive | onedrive | dropbox | icloud
};

struct OverviewStats {
  std::size_t notes = 0;
  std::size_t models = 0;
  std::size_t runs = 0;
  std::size_t media = 0;
  std::size_t others = 0;
  std::size_t files = 0;
  std::uint64_t bytes = 0;
};

struct HubError : std::runtime_error {
  int code;
  json extra;  // what --json adds to {"error": …}: {"missing": true}, {"notHub": true}, {"problem": "…"}
  std::string reason;  // of a write that failed (write_file) or a hub.toml that can't be read (hub_text): why, without the file's name
  explicit HubError(const std::string& msg, int c = 1, json x = json::object()) : std::runtime_error(msg), code(c), extra(std::move(x)) {}
};
// A write that found no room: a history is still made without its lock, and a failed restore says so.
struct DiskFull : HubError {
  using HubError::HubError;
};

// ── what the verbs and the Launcher's hub files share (hub.cpp, hub_history.cpp, main.cpp) ──

// A file as it must be written: its new bytes in a temporary file beside it (same folder, so the rename is one file system's),
// every write, the flush and the close checked and the file synced, and only then renamed over the old one; then its folder
// is synced. A failure up to the rename removes the temporary file, leaves the old file whole and says why in words
// (HubError, exit 1). A link in the file's place is replaced, never written through; a file with no write permission is
// refused. `mode` is the new file's (else the old file's, else the umask's); `before_rename` runs once the bytes are safe,
// to make room.
struct WriteOptions {
  std::optional<mode_t> mode;
  std::function<void()> before_rename;
};
void write_file(const fs::path& file, std::string_view bytes, const WriteOptions& options = {});
inline void write_whole(const fs::path& file, const std::string& text) { write_file(file, text); }

// A lock between processes: a folder holding the owner's pid, made beside the lock's place and linked there, so that it never
// stands without its owner (Malachite's fileLock.ts, which takes the same ones): one left by a process that died is taken
// over, never one whose owner still runs, however long it works; it is waited for up to two minutes, said on stderr after two
// seconds, then refused (HubError, exit 1). A dead one is removed only under a second lock, `<dir>.free`, by Malachite as
// well. Held again by this process, it is not waited for twice; where the disk has no room for it, the work goes on without.
class DirLock {
 public:
  explicit DirLock(const fs::path& dir);
  ~DirLock();
  DirLock(const DirLock&) = delete;
  DirLock& operator=(const DirLock&) = delete;

 private:
  std::string key_;
  bool owner_ = false;
};

// What a command is in the middle of doing to a hub (a move, a restore), in <home>/hubs/<id>/<what>-<pid>.json until it is done.
// The process holds a lock on that file, and so does every Git it runs; the system drops it when the last of them has ended. A
// note nobody holds is of a command that was stopped part way.
class UnderWay {
 public:
  // Where the disk has no room for the note, the work goes on without. HubError while another command moves or restores the
  // same hub: a restore would write into the folder a move took away, and make it again.
  UnderWay(const std::string& hub_id, const std::string& what, const json& says);
  ~UnderWay();
  UnderWay(const UnderWay&) = delete;
  UnderWay& operator=(const UnderWay&) = delete;
  void say(const json& says);

 private:
  fs::path file_;
  int fd_ = -1;
};
// Each note of a command that was stopped, with what it says ("what" and "pid" added). A note goes once `settled` is true for it.
void each_stopped(const std::function<bool(const json& says)>& settled);

// The system's reason for a failed write, in words ("the disk is full").
std::string plain_errno(int error);

// JSON as the verbs print it: a name that isn't UTF-8 (a Latin-1 file) is shown with replacement characters, never an error.
std::string dump_json(const json& j, int indent = 2);

// This machine's name in the files only it writes (its log, its history bundle).
std::string machine_name();

// The text of the hub.toml in `root`, in three answers (paperboat#751): the text; nothing, when it isn't there (`root` is no hub);
// a HubError naming the file and why, when it is there and can't be read or is empty (a drive that hasn't loaded it yet). A
// folder with such a file is never "no hub", and nothing is written over it.
std::optional<std::string> hub_text(const fs::path& root);

// Refused (HubError, `msg` paperboat.msg.hub-link) where the hub in `root` has its `.paperboat` or its hub.toml as a link,
// or, for a command that writes there too, its packages/. A command that writes into a hub asks this first.
void refuse_linked(const fs::path& root, bool packages = false);

// The name the hub in `root` goes by, as its hub.toml says it; empty when it says none.
std::string name_of(const fs::path& root);
// Its id, which stays the same where the folder is moved; empty when it says none.
std::string id_of(const fs::path& root);

// Whether `name` is what a hub's name is: a word for people, never a path.
bool valid_hub_name(const std::string& name);

// Whether `id` is what a hub's id is: letters, digits, `_` and `-`, up to 64. It becomes a folder under <home>/hubs/ and a Git directory.
bool valid_hub_id(const std::string& id);

// The example a folder is, as "<group>/<example>", when it is one where examples open from, else "". A copy is the user's: none.
std::string example_at(const fs::path& folder);
// The example a folder is in or is, else "": an example is read-only, so no hub is made in it or listed from it.
std::string example_above(const fs::path& folder);

// Strictly read-only classification per #732 / #591 (case-insensitive POSIX path):
// 1. runs   : /(?:^|\/)runs\/.+/i or *.pbr
// 2. notes  : *.md
// 3. models : *.mo, *.psf, *.pst, *.pss
// 4. media  : images, video, audio (*.png, *.webp, *.svg incl. *.diagram.svg, ...)
// 5. others : all remaining visible files
std::string classify_category(const std::string& posix_rel);

// Whether a hub's disk takes `A` and `a` for one name, as a Mac's does: its settings are there by another name, too. Git finds it out
// the same way.
bool folds(const fs::path& root);
// Those of the hub's `files` that have another name by now on such a disk (`tank.md`, renamed `Tank.md`; or a folder one is in), which
// still finds them by the old one.
std::vector<std::string> other_case(const fs::path& root, const std::vector<std::string>& files);
// What leaves a path out by a hub's `ignore` (Git-style patterns, Malachite's ignoreTest rules): the highest folder above it that is
// left out, or the path itself; "" when nothing does. The patterns are read once, for any number of paths. `folding`: in either case.
std::function<std::string(const std::string& posix_rel, bool is_dir)> left_out(const std::string& patterns, bool folding);
// What of a hub's `ignore` Git is given for the history (info/exclude), as Malachite's gitIgnore says it. Git leaves nothing out by it
// that `left_out` doesn't, or a file would have no versions and nothing would say so; what it misses, the history names to it. Git's
// `?` is a byte: here a character of one byte. `[` and `\` are letters in `ignore`. What a `!` with a `?` or `**` takes back can't be
// said by bytes, so nothing before it is given; nor, where the disk is `folding`, what one with an accent does: Git has `A` and `a`
// as one there, but not `É` and `é`.
std::vector<std::string> git_ignore(const std::string& patterns, bool folding);

// Cloud sync client detection from folder path.
std::string place_of(const std::string& path);

// Conflict copy detection (Dropbox, Syncthing, rclone bisync).
bool is_conflict_copy(const std::string& filename);

// Read-only overview scan (`paperboat hub show <hub> --json`).
// Never writes hub.toml, .gitignore, or any file in the hub. What it counts, and in what order the recent files come, is one
// rule for the desktop, the shared session and Malachite: tests/data/hub-overview.json holds each of them to it.
// `fileTypes` counts the files of each of the five categories; `holds` is the totals line from before them: .md files, the runs
// (each folder, or single file, straight under runs/), .mo, .psf and .pst files, files and bytes. `recent` lists the files with
// a date a Date holds, up to an hour ahead of the clock; the others are counted, never listed.
json compute_overview(const fs::path& root, std::size_t recent_limit = 20);

// The hub's activity log line: Malachite's, appended to .paperboat/log/<machine>/<year-month>.jsonl.
void log_event(const fs::path& root, const HubConfig& cfg, const std::string& action, const json& details = nullptr);

// The hubs on your list, and the one a word names (its id, folder or name), as the hub verbs find it: what `hub remove`
// (main.cpp, where the packages are) needs of them.
struct Listed {
  std::string id, name, path, shown;
  json info;  // as --json says a hub
};
std::vector<Listed> listed_hubs();  // no hub's files are read: info has no counts
Listed listed_hub(const std::string& word, bool counted);
// Off the list and no longer trusted; its files stay.
void forget_listed(const Listed& hub);

// Dispatch `paperboat hub <verb> ...`. Returns process exit code.
int run_command(const std::string& id, const std::vector<std::string>& pos, const std::string& in_dir,
                const std::string& limit_str, bool json_out, bool no_counts);

}  // namespace paperboat::hub
