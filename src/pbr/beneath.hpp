#pragma once
// The library's files, each opened beneath a folder and never through a link (container.md 1.2). A results file is
// often written where others write too, so a path that was checked and is opened by its name later could lead somewhere
// else by then. Here each name is opened in the folder before it, and a link is refused where it stands.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace paperboat::pbr {

// A file or folder, there or not: a folder that is held open, and the names below it. Any of them that is a link is
// refused, Refused("link"), when the file is used.
class Beneath {
 public:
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
  std::ofstream write(bool on = false) const;  // made or emptied; `on`: written on at its end
  std::fstream remake() const;                 // made or emptied, to go back in while it is written
  struct Entry {
    std::string name;
    What what;
  };
  std::vector<Entry> list() const;         // what this folder holds, links among it; none when it cannot be read
  std::vector<std::string> files() const;  // every file in this folder and those in it, by its path from here

  void make_parents() const;  // the folders it is in
  bool make_folder() const;   // this folder too; false when it was there
  void rename(const Beneath& to) const;  // over what is there, as rename does
  bool exchange(const Beneath& with) const;  // the two swapped in one step, where the system and the file system can
  bool remove() const;                   // a file, or a folder with all that is in it; true when nothing is there now
  void mode_of(const Beneath& was) const;  // who may read and write it, as `was`

 private:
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

}  // namespace paperboat::pbr
