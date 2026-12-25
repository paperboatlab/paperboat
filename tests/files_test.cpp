// Files opened beneath a folder and never through a link (src/files), and put in place whole.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "paperboat/files/files.hpp"

namespace fs = std::filesystem;
using paperboat::files::Beneath;
using paperboat::files::Error;
using paperboat::files::Hold;
using paperboat::files::Refused;

namespace {

std::string slurp(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

void spill(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary) << text;
}

mode_t mode(const fs::path& file) {
  struct stat st{};
  return ::stat(file.c_str(), &st) == 0 ? st.st_mode & 07777 : 0;
}

// What a folder holds, hidden names too.
std::vector<std::string> names(const fs::path& folder) {
  std::vector<std::string> found;
  for (const auto& e : fs::directory_iterator(folder)) found.push_back(e.path().filename());
  std::sort(found.begin(), found.end());
  return found;
}

// Two folders of a test: what works in `in` never reads or changes what is in `out`.
struct Places {
  fs::path top = fs::canonical(fs::temp_directory_path()) / ("pb-files-" + std::to_string(::getpid()) + "-" + std::to_string(next()));
  fs::path in = top / "in", out = top / "out";
  Places() {
    spill(in / "models/motor.toml", "ours");
    spill(out / "motor.toml", "theirs");
  }
  ~Places() {
    std::error_code ec;
    fs::remove_all(top, ec);
  }
  void untouched() const {
    CHECK(names(out) == std::vector<std::string>{"motor.toml"});
    CHECK(slurp(out / "motor.toml") == "theirs");
  }
  static int next() {
    static std::atomic<int> n{0};
    return ++n;
  }
};

std::string reason(const auto& what) {
  try {
    what();
  } catch (const Refused& e) {
    return e.reason + " " + e.path;
  }
  return "";
}

}  // namespace

TEST_CASE("files: a file is read beneath its folder", "[files]") {
  const Places p;
  const Beneath file = Beneath::under(p.in, "models/motor.toml");
  CHECK(file.whole() == "ours");
  CHECK(file.whole(2) == "ou");
  CHECK(file.whole(0).empty());
  CHECK(file.bytes() == 4);
  CHECK(file.what() == Beneath::What::file);
  CHECK(file.at() == p.in / "models/motor.toml");
  std::ifstream in = file.read();
  CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == "ours");

  const std::string large(3'000'001, 'x');  // more than one read of it
  spill(p.in / "large.txt", large);
  CHECK(Beneath::under(p.in, "large.txt").whole() == large);

  CHECK(Beneath::under(p.in, "models/none.toml").what() == Beneath::What::nothing);
  CHECK_THROWS_AS(Beneath::under(p.in, "models/none.toml").whole(), Error);
  CHECK_THROWS_AS(Beneath::under(p.in, "models").whole(), Error);
  CHECK_THROWS_AS(Beneath::under(p.in / "none", "motor.toml"), fs::filesystem_error);
}

TEST_CASE("files: a path stays in its folder", "[files]") {
  const Places p;
  for (const char* path : {"", "/", "..", "../out/motor.toml", "models/../../out/motor.toml", "/etc/hostname", "models//motor.toml", "./x"})
    CHECK(reason([&] { Beneath::under(p.in, path); }) == "path " + std::string(path));
}

TEST_CASE("files: no name on the way may be a link", "[files]") {
  const Places p;
  fs::create_symlink(p.out, p.in / "folder");
  fs::create_symlink(p.out / "motor.toml", p.in / "models/link.toml");
  fs::create_symlink(p.in / "models", p.in / "own");  // one that stays in the folder is one too: the caller resolves it first

  for (const char* path : {"folder/motor.toml", "own/motor.toml"}) {
    const Beneath file = Beneath::under(p.in, path);
    const std::string link = "link " + std::string(path).substr(0, std::string(path).find('/'));
    CHECK(reason([&] { file.whole(); }) == link);
    CHECK(reason([&] { file.read(); }) == link);
    CHECK(reason([&] { file.put("new"); }) == link);
    CHECK(reason([&] { file.make_parents(); }) == link);
    CHECK(reason([&] { file.remove(); }) == link);
    CHECK(reason([&] { Beneath::under(p.in, "models/motor.toml").rename(file); }) == link);
  }
  const Beneath itself = Beneath::under(p.in, "models/link.toml");
  CHECK(itself.what() == Beneath::What::link);
  CHECK(reason([&] { itself.whole(); }) == "link models/link.toml");
  CHECK(reason([&] { itself.put("new"); }) == "link models/link.toml");
  CHECK(slurp(p.in / "models/motor.toml") == "ours");
  p.untouched();

  // the folder itself may be reached through one: that is its owner's to choose
  CHECK(Beneath::under(p.in / "own", "motor.toml").whole() == "ours");
}

TEST_CASE("files: a pipe is not waited for", "[files]") {
  const Places p;
  REQUIRE(::mkfifo((p.in / "pipe.toml").c_str(), 0600) == 0);
  const Beneath pipe = Beneath::under(p.in, "pipe.toml");
  CHECK_THROWS_AS(pipe.whole(), Error);
  CHECK_THROWS_AS(pipe.read(), Error);
  CHECK_THROWS_AS(pipe.put("new"), fs::filesystem_error);
  CHECK(pipe.what() == Beneath::What::other);
}

TEST_CASE("files: a file is put in place whole", "[files]") {
  const Places p;
  const Beneath old = Beneath::under(p.in, "models/motor.toml"), made = Beneath::under(p.in, "models/pump.toml");
  old.put("new");
  CHECK(slurp(p.in / "models/motor.toml") == "new");
  const std::string large(3'000'001, 'x');
  made.put(large);
  CHECK(slurp(p.in / "models/pump.toml") == large);
  made.put("");
  CHECK(slurp(p.in / "models/pump.toml").empty());
  CHECK(names(p.in / "models") == std::vector<std::string>{"motor.toml", "pump.toml"});

  SECTION("it keeps who may read and write it") {
    fs::permissions(p.in / "models/motor.toml", fs::perms{0600});
    old.put("mine");
    CHECK(mode(p.in / "models/motor.toml") == 0600);
  }
  SECTION("only where nothing is") {
    CHECK_FALSE(old.put("other", {.only_new = true}));
    CHECK(slurp(p.in / "models/motor.toml") == "new");
    CHECK(Beneath::under(p.in, "models/valve.toml").put("valve", {.only_new = true}));
    CHECK(slurp(p.in / "models/valve.toml") == "valve");
    // one that comes while the bytes are written is not replaced
    const Beneath late = Beneath::under(p.in, "models/late.toml");
    CHECK_FALSE(late.put("ours", {.only_new = true, .still = [&] { return spill(p.in / "models/late.toml", "first"), true; }}));
    CHECK(slurp(p.in / "models/late.toml") == "first");
  }
  SECTION("asked just before") {
    CHECK_FALSE(old.put("other", {.still = [&] { return slurp(p.in / "models/motor.toml") != "new"; }}));
    CHECK(slurp(p.in / "models/motor.toml") == "new");
    CHECK(old.put("other", {.still = [&] { return slurp(p.in / "models/motor.toml") == "new"; }}));
    CHECK(slurp(p.in / "models/motor.toml") == "other");
    CHECK_THROWS_AS(old.put("more", {.still = []() -> bool { throw Error("no"); }}), Error);
    CHECK(slurp(p.in / "models/motor.toml") == "other");
  }
  SECTION("what stands in the way") {
    fs::create_directory(p.in / "models/folder.toml");
    CHECK_THROWS_AS(Beneath::under(p.in, "models/folder.toml").put("x"), fs::filesystem_error);
    CHECK_THROWS_AS(Beneath::under(p.in, "none/motor.toml").put("x"), fs::filesystem_error);
  }
  for (const std::string& name : names(p.in / "models")) CHECK_FALSE(name.starts_with("."));  // nothing is left of any
  p.untouched();
}

TEST_CASE("files: a file or a folder one may not write is said", "[files]") {
  if (::geteuid() == 0) SKIP("the administrator may write any");
  const Places p;
  const Beneath file = Beneath::under(p.in, "models/motor.toml");
  const auto refused_at = [&] {
    try {
      file.put("new");
    } catch (const fs::filesystem_error& e) {
      CHECK(e.code() == std::errc::permission_denied);
      return e.path1();
    }
    return fs::path();
  };
  fs::permissions(p.in / "models/motor.toml", fs::perms{0444});
  CHECK(refused_at() == p.in / "models/motor.toml");
  fs::permissions(p.in / "models/motor.toml", fs::perms{0644});
  fs::permissions(p.in / "models", fs::perms{0555});
  CHECK(refused_at() == p.in / "models");
  fs::permissions(p.in / "models", fs::perms{0755});
  CHECK(slurp(p.in / "models/motor.toml") == "ours");
}

TEST_CASE("files: a file or a folder moves only where nothing is", "[files]") {
  const Places p;
  spill(p.in / "models/pump.toml", "pump");
  const auto at = [&](const char* path) { return Beneath::under(p.in, path); };
  CHECK_FALSE(at("models/pump.toml").rename_new(at("models/motor.toml")));
  CHECK(slurp(p.in / "models/motor.toml") == "ours");
  CHECK(at("models/pump.toml").rename_new(at("models/valve.toml")));
  CHECK(slurp(p.in / "models/valve.toml") == "pump");
  CHECK_FALSE(fs::exists(p.in / "models/pump.toml"));
  CHECK(at("models").rename_new(at("library")));
  CHECK(slurp(p.in / "library/motor.toml") == "ours");
  CHECK_THROWS_AS(at("models").rename_new(at("other")), fs::filesystem_error);
}

// A folder and another that change places, again and again, while a file in it is read and written.
TEST_CASE("files: what is read and written stays in the folder while its folders change places", "[files]") {
  const Places p;
  std::atomic<bool> over{false};
  std::thread changes([&] {
    const fs::path here = p.in / "models", aside = p.in / "aside", link = p.in / "link";
    fs::create_symlink(p.out, link);
    for (unsigned n = 0; !over; ++n) {
      std::error_code ec;
      fs::rename(here, aside, ec), fs::rename(link, here, ec);
      std::this_thread::sleep_for(std::chrono::microseconds(n % 7 * 20));
      fs::rename(here, link, ec), fs::rename(aside, here, ec);
      std::this_thread::sleep_for(std::chrono::microseconds(n % 5 * 20));
    }
  });
  int read = 0, put = 0, refused = 0;
  std::string other;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  // until each has happened often enough, however busy the computer is
  while ((read < 300 || put < 300 || refused < 300) && std::chrono::steady_clock::now() < until) {
    try {
      const std::string text = Beneath::under(p.in, "models/motor.toml").whole();
      ++read;
      if (text != "ours") other = text;
      Beneath::under(p.in, "models/motor.toml").put("ours");
      ++put;
    } catch (const Refused&) {
      ++refused;
    } catch (const Error&) {  // between two places there is none
    } catch (const fs::filesystem_error&) {
    }
  }
  over = true;
  changes.join();
  CHECK(other.empty());
  CHECK(read > 0);
  CHECK(put > 0);
  CHECK(refused > 0);
  p.untouched();
}

TEST_CASE("files: programs that hold a file take nothing back from each other", "[files]") {
  const Places p;
  const fs::path count = p.in / "count.txt";
  spill(count, "0");
  constexpr int kPrograms = 3, kThreads = 2, kEach = 40;
  std::vector<pid_t> programs;
  for (int i = 0; i < kPrograms; ++i) {
    const pid_t pid = ::fork();
    if (pid == 0) {
      try {
        const auto adds = [&] {
          for (int n = 0; n < kEach; ++n) {
            const Beneath file = Beneath::under(p.in, "count.txt");
            const Hold held(file);
            file.put(std::to_string(std::stoi(file.whole()) + 1), {.hold = true});
          }
        };
        std::vector<std::thread> threads;
        for (int t = 1; t < kThreads; ++t) threads.emplace_back(adds);
        adds();
        for (std::thread& t : threads) t.join();
      } catch (...) {
        ::_exit(1);
      }
      ::_exit(0);
    }
    REQUIRE(pid > 0);
    programs.push_back(pid);
  }
  for (const pid_t pid : programs) {
    int status = -1;
    CHECK(::waitpid(pid, &status, 0) == pid);
    CHECK(status == 0);
  }
  CHECK(slurp(count) == std::to_string(kPrograms * kThreads * kEach));
  CHECK(names(p.in) == std::vector<std::string>{"count.txt", "models"});
}

TEST_CASE("files: a hold is a file beside the one it holds, as other programs know it", "[files]") {
  const Places p;
  const fs::path mark = p.in / "models/.motor.toml.writing";
  const Beneath file = Beneath::under(p.in, "models/motor.toml");
  {
    const Hold held(file);
    CHECK(held.stands());
    const std::string words = slurp(mark);
    CHECK_FALSE(words.empty());
    CHECK(words.size() < 100);
    CHECK(words.find_first_not_of("0123456789abcdef-") == std::string::npos);
    CHECK(Hold::is(file.beside(".motor.toml.writing")));
    CHECK_FALSE(Hold::is(file));
    {
      const Hold again(file);  // the same thread
      CHECK(slurp(mark) == words);
      CHECK(file.put("new", {.hold = true}));
    }
    CHECK(slurp(mark) == words);
    CHECK(slurp(p.in / "models/motor.toml") == "new");
  }
  CHECK_FALSE(fs::exists(mark));

  // who comes meanwhile waits, and finds what was written
  std::atomic<bool> came{false};
  std::string found;
  std::thread other;
  {
    const Hold held(file);
    other = std::thread([&] {
      const Hold its(file);
      came = true;
      found = file.whole();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK_FALSE(came);
    file.put("newer");
  }
  other.join();
  CHECK(found == "newer");

  // for a file that is still to come, and one in a folder that isn't there, where nothing is held
  CHECK(Hold(file.beside("new.toml")).stands());
  CHECK(Hold(Beneath::under(p.in, "none/motor.toml")).stands());
  CHECK(names(p.in / "models") == std::vector<std::string>{"motor.toml"});

  // a name that leaves no room for more: its last 200 bytes, no letter cut in two
  const std::string end = "\u00e4" + std::string(194, 'x') + ".toml", longest = std::string(50, 'y') + "\u00e4" + end;  // 253
  const Hold held(file.beside(longest));
  CHECK(names(p.in / "models") == std::vector<std::string>{"." + end.substr(2) + ".writing", "motor.toml"});
}

TEST_CASE("files: a hold that stays behind is taken away after its time", "[files]") {
  const Places p;
  const fs::path mark = p.in / "models/.motor.toml.writing";
  const Beneath file = Beneath::under(p.in, "models/motor.toml");
  // its maker crashed; by the disk's clock that was an hour ago, which nobody can know
  spill(mark, "123-4");
  fs::last_write_time(mark, fs::file_time_type::clock::now() - std::chrono::hours(1));
  // and one that crashed before it said a word
  spill(p.in / "models/.pump.toml.writing", "");
  const auto start = std::chrono::steady_clock::now();
  std::thread other([&] { CHECK(file.beside("pump.toml").put("pump", {.hold = true})); });
  CHECK(file.put("new", {.hold = true}));
  CHECK(std::chrono::steady_clock::now() - start >= Hold::kLeft);
  other.join();
  CHECK(slurp(p.in / "models/motor.toml") == "new");
  CHECK(names(p.in / "models") == std::vector<std::string>{"motor.toml", "pump.toml"});
}

TEST_CASE("files: who lost the hold changes nothing", "[files]") {
  const Places p;
  const fs::path mark = p.in / "models/.motor.toml.writing";
  const Beneath file = Beneath::under(p.in, "models/motor.toml");
  {
    const Hold held(file);
    spill(mark, "456-7");  // it was too slow, and another took it away for its own
    CHECK_FALSE(held.stands());
    CHECK_FALSE(file.put("lost", {.hold = true}));
  }
  CHECK(slurp(mark) == "456-7");  // the other's stays
  fs::remove(mark);
  CHECK_FALSE(file.put("lost", {.still = [&] { return spill(mark, "456-7"), true; }, .hold = true}));
  CHECK(slurp(p.in / "models/motor.toml") == "ours");
  fs::remove(mark);
  CHECK(names(p.in / "models") == std::vector<std::string>{"motor.toml"});

  // its folder has another name by the end: nothing of it stays there
  {
    const Hold held(file);
    fs::rename(p.in / "models", p.in / "library");
    CHECK(held.stands());
  }
  CHECK(names(p.in / "library") == std::vector<std::string>{"motor.toml"});
}

TEST_CASE("files: what can't be held is said at once", "[files]") {
  const Places p;
  const Beneath file = Beneath::under(p.in, "models/motor.toml");
  const auto start = std::chrono::steady_clock::now();
  const auto refused_at = [&](const Beneath& what) {
    try {
      const Hold held(what);
    } catch (const fs::filesystem_error& e) {
      return e.path1();
    }
    return fs::path();
  };
  // a folder, or a person's own file, has the name: it stays
  spill(p.in / "models/.pump.toml.writing/part", "theirs");
  CHECK(refused_at(file.beside("pump.toml")) == p.in / "models/.pump.toml.writing");
  spill(p.in / "models/.valve.toml.writing", "a line of text");
  CHECK(refused_at(file.beside("valve.toml")) == p.in / "models/.valve.toml.writing");
  CHECK_FALSE(Hold::is(file.beside(".valve.toml.writing")));
  CHECK(slurp(p.in / "models/.pump.toml.writing/part") == "theirs");
  CHECK(slurp(p.in / "models/.valve.toml.writing") == "a line of text");
  // a link, as the file or as the hold
  fs::create_symlink(p.out / "motor.toml", p.in / "models/link.toml");
  CHECK_THROWS_AS(Hold(file.beside("link.toml")), Refused);
  fs::create_symlink(p.out / "motor.toml", p.in / "models/.gear.toml.writing");
  CHECK(refused_at(file.beside("gear.toml")) == p.in / "models/.gear.toml.writing");
  // a results file's folder has that name while it is written, and stays its Writer's
  spill(p.in / "models/.run.pbr.writing/manifest.toml", "a run");
  CHECK(Hold(file.beside("run.pbr")).stands());
  CHECK(slurp(p.in / "models/.run.pbr.writing/manifest.toml") == "a run");
  CHECK_FALSE(Hold::is(file.beside(".run.pbr.writing")));
  if (::geteuid() != 0) {
    fs::permissions(p.in / "models", fs::perms{0555});
    CHECK(refused_at(file) == p.in / "models");
    fs::permissions(p.in / "models", fs::perms{0755});
  }
  CHECK(refused_at(file).empty());
  CHECK(std::chrono::steady_clock::now() - start < Hold::kLeft);
  p.untouched();
}
