// Files opened beneath a folder and never through a link (paperboat::files), for a program that works in a folder others
// write in too: a project, a hub. Each name is opened in the folder before it, and a link is refused where it stands.
//
//   using paperboat::files::Beneath;
//   const auto model = Beneath::under(hub, "drive/motor.toml");  // `hub` is held open, the rest is beneath it
//   const std::string text = model.whole();                      // what the open file holds
//   model.put(text + "\n");                                      // in one step, over what is there
//
// It is what the kit's write-server.js is for the servers in Node. It needs nothing else of paperboat.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace paperboat::files {

// What the caller can't be given. Where a file can't be made, moved or written whole it is a filesystem_error instead,
// with the system's reason.
class Error : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Refused, whatever the system says of it: `reason` is link (`path` is one) or path (it isn't one in the folder).
// paperboat::pbr refuses files with it too, for reasons of its own, one of which has `needs`.
class Refused : public Error {
 public:
  Refused(std::string reason_, const std::string& message, std::string path_ = {}, std::string needs_ = {})
      : Error(message), reason(std::move(reason_)), path(std::move(path_)), needs(std::move(needs_)) {}
  std::string reason, path, needs;
};

// From now on no file in `folder`, or in a folder of it, is reached through a link, whichever function that takes a path
// is given it, here and in paperboat::pbr: Refused("link") says which name is one. In another folder the way to a file may
// go through links, as a person set them up, and only what is written or read beneath the file's own folder may not.
void no_links_in(const std::filesystem::path& folder);

// A file or folder, there or not: a folder that is held open, and the names below it. Any of them that is a link is
// refused, Refused("link"), when the file is used.
class Beneath {
 public:
  // The file at `path`, with /, in `folder`. The way to `folder` itself may go through links; no name of `path` may be one.
  static Beneath under(const std::filesystem::path& folder, const std::string& path);
  // `path` as a person or an app gives it. The way to its folder may go through links, which is theirs to choose; to
  // read, its own name too. In a folder of no_links_in none may.
  static Beneath to_write(const std::filesystem::path& path);
  static Beneath to_read(const std::filesystem::path& path);

  Beneath in(const std::string& path) const;      // a file in this folder, by its path with /
  Beneath beside(const std::string& name) const;  // another name in the same folder
  const std::filesystem::path& at() const { return at_; }  // to say it, and never to open it

  enum class What { nothing,
                    file,
                    folder,
                    link,
                    other };
  What what() const;
  std::uint64_t bytes() const;  // a file's

  std::ifstream read() const;
  // Its bytes, at most `most` of them.
  std::string whole(std::uint64_t most = std::numeric_limits<std::uint64_t>::max()) const;
  // To write: a filesystem_error with what the disk said when it can't be, an Error when it is no plain file.
  std::ofstream write(bool on = false) const;  // made or emptied; `on`: written on at its end
  std::fstream remake() const;                 // made or emptied, to go back in while it is written
  struct Entry {
    std::string name;
    What what;
  };
  std::vector<Entry> list() const;         // what this folder holds, links among it; none when it cannot be read
  std::vector<std::string> files() const;  // every file in this folder and those in it, by its path from here

  struct Put {
    bool only_new = false;       // only where nothing is
    std::function<bool()> still = {};  // asked once the bytes are on the disk, just before the last step: false stops it
    bool hold = false;           // from `still` to the last step it is under a Hold: what `still` read is what is replaced
  };
  // The whole file in one step: into a hidden file beside it, then over what is there, whose mode and group it keeps. A
  // file this user can't write isn't replaced. False when `how` stopped it, and nothing has changed. The folder it is in
  // has to be there; when that takes no new file, the filesystem_error has the folder's path and not the file's.
  bool put(std::string_view bytes, const Put& how) const;
  void put(std::string_view bytes) const { put(bytes, Put()); }

  void make_parents() const;  // the folders it is in
  bool make_folder() const;   // this folder too; false when it was there
  void rename(const Beneath& to) const;  // over what is there, as rename does
  bool rename_new(const Beneath& to) const;  // only where nothing is; false when something is there
  bool exchange(const Beneath& with) const;  // the two swapped in one step, where the system and the file system can
  bool remove() const;                   // a file, or a folder with all that is in it; true when nothing is there now
  void mode_of(const Beneath& was) const;  // who may read and write it, as `was`

 private:
  friend class Hold;
  class Handle;
  Beneath(std::shared_ptr<const Handle> base, std::filesystem::path at, std::vector<std::string> names);
  static std::optional<Beneath> in_kept(const std::filesystem::path& path);  // in a folder of no_links_in
  static Beneath from(const std::filesystem::path& base, const std::filesystem::path& path);
  Handle parent(bool make = false) const;
  Handle open(int flags) const;
  Handle folder() const;  // this one, to list
  [[noreturn]] void refuse(std::size_t name) const;

  std::shared_ptr<const Handle> base_;
  std::filesystem::path at_;
  std::vector<std::string> names_;  // from the base; the last is this one's own
};

// Holds a file for one writer. Whoever reads a file and writes back what came of it holds it from the one to the other, and
// so takes nothing back that another program wrote in between. Others wait meanwhile, so it is short.
//
//   const Hold held(model);
//   model.put(changed(model.whole()), {.hold = true});  // false: it was too slow (below), and nothing has changed
//
// It is an agreement between programs, some of them not in C++ (Articula's share/held.ts), so none of this may change here
// alone:
// - A hold is a file beside the one it holds, `.<name>.writing`, made only where there is none. Of a name over 200 bytes it
//   has the last 200, without what is left there of a letter that was cut.
// - In it are its maker's words, new for each hold: digits, a to f and -, fewer than 100 of them.
// - Whoever finds one waits until it is gone. One whose words stay the same for 5 seconds is taken away: its maker
//   crashed. They are counted by the one who waits, from when it first saw these words, and never by the file's age, which
//   on a network drive is by another computer's clock.
// - Its maker reads the words again right before the file changes. Where they aren't its own it was too slow, and changes
//   nothing.
// - The dot in front keeps it out of every list of files, of search and of a hub's history.
// A results file (.pbr) has none: that name is the folder its Writer works in (docs/pbr/container.md).
class Hold {
 public:
  static constexpr std::chrono::milliseconds kLeft{5000};

  // Waits for whoever holds it. A thread may hold a file twice. Where its folder is not there nothing is held. Refused("link")
  // where the file is one; filesystem_error, at once, where the file beside it can't be made: with the folder's path when
  // that takes no new file, and with that file's own when something else has its name.
  explicit Hold(const Beneath& file);
  ~Hold();
  Hold(const Hold&) = delete;
  Hold& operator=(const Hold&) = delete;

  // Whether nobody took it away: asked right before the file changes.
  [[nodiscard]] bool stands() const;

  // Whether `file` is what a hold has beside another, by its name and its words, or was until now. For a list that has names
  // with a dot in front.
  static bool is(const Beneath& file);

 private:
  friend class Beneath;
  Hold(int folder, const std::string& name, const std::filesystem::path& at);
  void take(int folder, const std::string& name, const std::filesystem::path& at);

  std::unique_ptr<const Beneath::Handle> folder_;  // the one it was made in, wherever that is by now; none: nothing is held
  std::string mark_, said_;
};

}  // namespace paperboat::files
