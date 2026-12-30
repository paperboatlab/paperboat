// The trash every Paperboat app writes (paperboat::trash): the kit's trash-server.js in C++, the same format and the same
// rules, for an app whose server is C++ (Simplicial, Articula). A trashed file or folder sits at `<trash>/<id>/<path>` with
// `trashed.json` `{ path, kind, time, actor, seq }` beside it (`seq`: the order put in, for a tie in the time); when `<path>`
// starts with a name that a disk may read as `trashed.json` it sits at `<trash>/<id>/_/<path>` and `trashed.json` says
// `stored`. In a hub the trash is the hub's `.paperboat/trash/` whichever app trashed the file; in a plain folder the app's
// own (`.simplicial/trash/`, `.articula/trash/`).
//
//   paperboat::trash::Folder bin(hub, hub / ".paperboat" / "trash", "Ada");
//   const auto gone = bin.put("runs/step.csv");            // { id, path, kind, changed }
//   bin.restore(gone["id"].get<std::string>());            // { path, kind, expect }
//
// Restore never writes over a file that was made meanwhile: what is moved, in or out, is moved where nothing is, beneath
// its folder and through no link that took a folder's place since the look (paperboat::files). Where the app follows no
// link (files::no_links_in), one on the way refuses the step.
//
// The trash never goes through a link: with one as the trash folder or on the way to it, nothing is read, moved, removed or
// written there; an entry that is a link isn't one; removing an entry follows none inside it. Delete and Restore stay out of
// `.git`, however Windows or macOS spell it, and a hub's trash out of what the hub keeps for itself beside it
// (`.paperboat/history`, `log` and `out`). What an app shows, and what a guest may change, are the app's own rules.
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace paperboat::trash {

/** Why a step can't run, and nothing changed: `taken` (something is in the way), `missing` (it isn't there now), `trash-gone`
 *  (not in the trash any more) or `refused` (outside the folder, inside the trash, a bad entry). */
struct Refused : std::runtime_error {
  std::string reason;
  Refused(const std::string& says, std::string r) : std::runtime_error(says), reason(std::move(r)) {}
  /** What a server answers with: 409, 404, 410, 403. */
  int status() const;
};

/** The disk didn't do a step, and what was to move is where it was: `path` as the user knows it, and `why` in plain words
 *  ("the disk is full"). */
struct Failed : std::runtime_error {
  std::string path, why;
  Failed(const std::string& says, std::string p, std::string w) : std::runtime_error(p + " " + says + ": " + w), path(std::move(p)), why(std::move(w)) {}
};

/** A name and its extension, a double one kept whole ("archive" and ".tar.gz"). */
std::pair<std::string, std::string> split_ext(const std::string& path);

/** How long a plain folder's trash keeps things. */
inline constexpr std::chrono::milliseconds kept_in_folder = std::chrono::hours(24 * 30);
/** How long a hub's trash keeps things: `keep` in its hub.toml, `90d` or `1y`. None (until it is emptied) for `always`, anything
 *  else, or a hub.toml that can't be read. */
std::optional<std::chrono::milliseconds> kept_in_hub(const std::filesystem::path& hub);

/** What is at `path` now, as undo and redo compare it: a file's `{ size, mtime }`, a folder's `{ entries }`, a link's `{ link }`
 *  (never what it points to); null when nothing is. */
nlohmann::json stamp_of(const std::filesystem::path& path);

class Folder {
 public:
  /** `root`: the folder the paths are in (a hub's root in a hub); `dir`: the trash; `actor`: who trashes; `keep_out`: folders,
   *  from the root, that Delete and Restore stay out of besides. */
  Folder(std::filesystem::path root, std::filesystem::path dir, std::string actor, const std::vector<std::filesystem::path>& keep_out = {});

  /** To the trash: `rel` is a path in the root. `expect`: the stamp a step left; when what is there differs it still goes
   *  (nothing is lost there) and `changed` says so. Returns `{ id, path, kind, changed }`. */
  nlohmann::json put(const std::string& rel, const nlohmann::json& expect = nullptr,
                     std::chrono::system_clock::time_point now = std::chrono::system_clock::now());
  /** What is in the trash, newest first: `[{ id, path, kind, time, actor, seq }]`. An entry from before trashed.json, or whose
   *  trashed.json can't be read, is read from its folders. */
  nlohmann::json list() const;
  /** Where an entry keeps what was trashed; `trash-gone` when there is no such entry. */
  std::filesystem::path held(const std::string& id) const;
  /** Back where it was, or to `to`; beside something new that took its name, also one made while this runs, as "name (restored)". Missing folders are made
   *  again. Only the item moves: `trashed.json` and the folders left empty go after it, anything else in the entry stays.
   *  Returns `{ path, kind, expect }`, `expect` being its stamp, or null when what is back can't be read. */
  nlohmann::json restore(const std::string& id, const std::optional<std::string>& to = std::nullopt);
  /** Gone for good: one entry, or (none) the whole trash. Returns what went, as `list` says it. An empty id is no entry, never
   *  the whole trash. */
  nlohmann::json purge(const std::optional<std::string>& id = std::nullopt);
  /** Clears what was trashed longer than `keep` ago. Returns how many went. */
  int clear(std::chrono::milliseconds keep, std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

  const std::filesystem::path& root() const { return root_; }
  const std::filesystem::path& dir() const { return dir_; }
  /** `rel` inside the root and outside the trash, or a refusal (never above it, never out through a link). */
  std::filesystem::path inside(const std::string& rel) const;

 private:
  std::filesystem::path root_, dir_;
  std::string actor_;
  std::vector<std::filesystem::path> keep_out_;
  void allow(const std::string& rel, const std::filesystem::path& abs) const;
  std::pair<nlohmann::json, std::filesystem::path> found(const std::string& id) const;
  std::filesystem::path base() const;
};

}  // namespace paperboat::trash
