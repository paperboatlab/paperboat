// paperboat::trash, the trash every app writes: the format, Restore, and what it never does. The cases are Articula's own, from
// before the library was here, and those of the kit's trash-server.js. Each runs on a folder of its own, `work`, beside one
// that nothing may touch, `outside`.
#include <paperboat/files/files.hpp>
#include <paperboat/trash/trash.hpp>

#include <remove.hpp>

#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#endif

namespace fs = std::filesystem;
namespace trash = paperboat::trash;
using nlohmann::json;
using std::chrono::system_clock;

namespace {

struct Place {
  fs::path base = fs::canonical(fs::temp_directory_path()) / ("pb-trash-test-" + std::to_string(std::random_device{}()));
  fs::path work = base / "work", outside = base / "outside", dir = work / ".app" / "trash";
  Place() {
    fs::create_directories(work);
    fs::create_directories(outside);
  }
  ~Place() {
    std::error_code ec;
    fs::remove_all(base, ec);
  }
  trash::Folder bin() const { return {work, dir, "App"}; }
  trash::Folder hub() const { return {work, work / ".paperboat" / "trash", "App"}; }
};

void write(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary) << text;
}

std::string read(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/** Everything under `dir`: each path with its file's text, a link with where it points. */
std::map<std::string, std::string> all_of(const fs::path& dir) {
  std::map<std::string, std::string> out;
  for (const auto& e : fs::recursive_directory_iterator(dir)) {
    const std::string at = e.path().lexically_relative(dir).generic_string();
    out[at] = e.is_symlink() ? "-> " + fs::read_symlink(e.path()).string() : e.is_directory() ? "/"
                                                                                              : read(e.path());
  }
  return out;
}

/** An entry as a folder that came from elsewhere may hold one: `trashed.json` says `path`, and `stored` holds "kept". */
void entry(const fs::path& at, const std::string& path, const std::string& stored = "", const std::string& time = "2000-01-01T00:00:00.000Z") {
  write(at / (stored.empty() ? path : stored), "kept");
  json m{{"path", path}, {"kind", "file"}, {"time", time}, {"actor", "Julix"}};
  if (!stored.empty()) m["stored"] = stored;
  write(at / "trashed.json", m.dump());
}

std::string id_of(const json& put) { return put["id"]; }

std::vector<std::string> paths_in(const trash::Folder& bin) {
  std::vector<std::string> out;
  for (const auto& t : bin.list()) out.push_back(t["path"]);
  return out;
}

/** What a step said and why: "refused: a.csv is outside the folder"; "failed: …" when the disk didn't do it; "it went". */
template <class Step>
std::string said(Step&& step) {
  try {
    step();
  } catch (const trash::Refused& e) {
    return e.reason + ": " + e.what();
  } catch (const trash::Failed& e) {
    return std::string("failed: ") + e.what();
  }
  return "it went";
}

const std::string kGone = "trash-gone: it isn't in the trash any more";

system_clock::time_point day(int n) { return system_clock::time_point(std::chrono::hours(24) * n); }

}  // namespace

TEST_CASE("Move to trash writes the format every app reads; Restore puts it back where it was", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "data/data.csv", "x,y");
  write(p.work / "old.jl", "f");
  const json a = bin.put("data/data.csv", nullptr, day(20000)), b = bin.put("old.jl", nullptr, day(20001));
  CHECK(a["path"] == "data/data.csv");
  CHECK(a["kind"] == "file");
  CHECK(a["changed"] == false);
  CHECK(id_of(a) != id_of(b));
  CHECK_FALSE(fs::exists(p.work / "data/data.csv"));
  CHECK(read(p.dir / id_of(a) / "data/data.csv") == "x,y");
  CHECK(bin.held(id_of(a)) == p.dir / id_of(a) / "data/data.csv");
  json meta = json::parse(read(p.dir / id_of(a) / "trashed.json"));
  CHECK(meta["seq"].is_number_integer());
  meta.erase("seq");
  CHECK(meta == json{{"path", "data/data.csv"}, {"kind", "file"}, {"time", "2024-10-04T00:00:00.000Z"}, {"actor", "App"}});
  CHECK(paths_in(bin) == std::vector<std::string>{"old.jl", "data/data.csv"});

  fs::remove_all(p.work / "data");  // its folder is made again
  const json back = bin.restore(id_of(a));
  CHECK(back["path"] == "data/data.csv");
  CHECK(back["expect"] == trash::stamp_of(p.work / "data/data.csv"));
  CHECK(read(p.work / "data/data.csv") == "x,y");
  CHECK_FALSE(fs::exists(p.dir / id_of(a)));
  CHECK(said([&] { bin.restore(id_of(a)); }) == kGone);
  // the same file in the same moment: a new id, so an undo step that holds the first never reaches the second
  const json again = bin.put("data/data.csv", nullptr, day(20000));
  CHECK(id_of(again) != id_of(a));
  // to a place of the caller's own
  CHECK(bin.restore(id_of(again), "copy/d.csv")["path"] == "copy/d.csv");
  CHECK(read(p.work / "copy/d.csv") == "x,y");
}

TEST_CASE("a folder goes whole and comes back whole", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "rig/a.psf", "a");
  write(p.work / "rig/sub/b.psf", "b");
  write(p.work / "rig/.git/config", "theirs");  // a folder that holds a repository is the user's own
  const auto before = all_of(p.work);
  const json gone = bin.put("rig/");
  CHECK(gone["path"] == "rig");
  CHECK(gone["kind"] == "folder");
  CHECK(bin.list()[0]["kind"] == "folder");
  CHECK_FALSE(fs::exists(p.work / "rig"));
  bin.restore(id_of(gone));
  fs::remove_all(p.work / ".app");
  CHECK(all_of(p.work) == before);
}

TEST_CASE("beside something new of the same name it comes back as \"name (restored)\", and neither is written over", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "fit.jl", "old");
  std::string id = id_of(bin.put("fit.jl"));
  write(p.work / "fit.jl", "new");
  CHECK(bin.restore(id)["path"] == "fit (restored).jl");
  id = id_of(bin.put("fit.jl"));
  write(p.work / "fit.jl", "newer");
  CHECK(bin.restore(id)["path"] == "fit (restored 2).jl");
  CHECK(read(p.work / "fit.jl") == "newer");
  CHECK(read(p.work / "fit (restored).jl") == "old");
  CHECK(read(p.work / "fit (restored 2).jl") == "new");
  write(p.work / "a.tar.gz", "1");
  id = id_of(bin.put("a.tar.gz"));
  write(p.work / "a.tar.gz", "2");
  CHECK(bin.restore(id)["path"] == "a (restored).tar.gz");
  CHECK(trash::split_ext("a/archive.tar.gz") == std::pair<std::string, std::string>{"a/archive", ".tar.gz"});
  CHECK(trash::split_ext("Tank.mo") == std::pair<std::string, std::string>{"Tank", ".mo"});
  CHECK(trash::split_ext(".tar.gz") == std::pair<std::string, std::string>{".tar", ".gz"});
}

TEST_CASE("Delete forever takes one entry, Empty trash all of them; an empty id is no entry", "[trash]") {
  const Place p;
  auto bin = p.bin();
  std::vector<std::string> ids;
  for (const std::string name : {"a", "b", "c"}) {
    write(p.work / name, name);
    ids.push_back(id_of(bin.put(name)));
  }
  CHECK(bin.purge(ids[0])[0]["path"] == "a");
  CHECK(said([&] { bin.restore(ids[0]); }) == kGone);
  for (const std::string& bad : std::vector<std::string>{"", "..", "../../etc", ids[1] + "/b"}) {
    CHECK(said([&] { bin.purge(bad); }) == kGone);
    CHECK(said([&] { bin.restore(bad); }) == kGone);
  }
  CHECK(bin.list().size() == 2);
  CHECK(bin.purge().size() == 2);
  CHECK(bin.list().empty());
  CHECK(fs::is_empty(p.dir));
}

TEST_CASE("what was trashed longer ago than the trash keeps things is cleared", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "old", "1");
  write(p.work / "new", "2");
  bin.put("old", nullptr, day(20000));
  bin.put("new", nullptr, day(20050));
  entry(p.dir / "odd", "odd", "", "1 day ago");  // says nothing of its age: it stays
  CHECK(bin.clear(std::chrono::hours(24) * 30, day(20060)) == 1);
  const auto left = paths_in(bin);
  CHECK(std::set<std::string>(left.begin(), left.end()) == std::set<std::string>{"new", "odd"});
}

TEST_CASE("a hub's trash keeps things as long as its hub.toml says, and until it is emptied when that can't be read", "[trash]") {
  const Place p;
  const auto days = [&](const std::string& toml) {
    write(p.work / ".paperboat/hub.toml", toml);
    const auto kept = trash::kept_in_hub(p.work);
    return kept ? std::chrono::duration_cast<std::chrono::hours>(*kept).count() / 24 : -1;
  };
  CHECK(trash::kept_in_hub(p.outside) == std::nullopt);
  CHECK(days("name = \"Rig\"\nkeep = \"90d\"\n") == 90);
  CHECK(days("keep=\"1y\" # a year\r\n") == 365);
  for (const char* always : {"", "keep = \"always\"\n", "keep = \"2h\"\n", "keep = 90\n", "# keep = \"90d\"\n", "[packages]\nkeep = \"90d\"\n"}) {
    INFO(always);
    CHECK(days(always) == -1);
  }
  CHECK(trash::kept_in_folder == std::chrono::hours(24 * 30));
}

TEST_CASE("several files of one moment are listed by the order they went, the last one first", "[trash]") {
  const Place p;
  auto bin = p.bin();
  std::vector<std::string> order;
  for (int i = 0; i < 12; ++i) {
    order.push_back("f" + std::to_string(i));
    write(p.work / order.back(), "x");
    bin.put(order.back(), nullptr, day(20000));
  }
  std::ranges::reverse(order);
  CHECK(paths_in(bin) == order);
}

TEST_CASE("undo's stamps: what changed since still goes, and it is said", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "a.csv", "1");
  const json was = trash::stamp_of(p.work / "a.csv");
  CHECK(was["size"] == 1);
  json gone = bin.put("a.csv", was);
  CHECK(gone["changed"] == false);
  const json back = bin.restore(id_of(gone));
  CHECK(back["expect"] == was);
  write(p.work / "a.csv", "typed in it since");
  gone = bin.put("a.csv", back["expect"]);
  CHECK(gone["changed"] == true);
  CHECK(trash::stamp_of(p.work / "a.csv").is_null());
  write(p.work / "rig/b", "b");
  write(p.work / "rig/a", "a");
  CHECK(trash::stamp_of(p.work / "rig") == json{{"entries", {"a", "b"}}});
  CHECK(said([&] { bin.put("nope"); }) == "missing: nope isn't there now");
}

TEST_CASE("a refusal has its reason and its HTTP status", "[trash]") {
  CHECK(trash::Refused("", "taken").status() == 409);
  CHECK(trash::Refused("", "missing").status() == 404);
  CHECK(trash::Refused("", "trash-gone").status() == 410);
  CHECK(trash::Refused("", "refused").status() == 403);
}

TEST_CASE("nothing above the folder, the folder itself or the trash goes to the trash, nor is anything restored there", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.outside / "secret", "s");
  write(p.work / "a", "a");
  write(p.work / "b", "b");
  const std::string id = id_of(bin.put("a"));
  for (const std::string& path : std::vector<std::string>{"../outside/secret", "x/../../outside/secret", (p.outside / "secret").string(), "", std::string("a\0b", 3)}) {
    INFO(path);
    CHECK(said([&] { bin.put(path); }) == "refused: " + std::string(path.c_str()) + " is outside the folder");
    CHECK(said([&] { bin.restore(id, path); }) == "refused: " + std::string(path.c_str()) + " is outside the folder");
  }
  CHECK(said([&] { bin.put("."); }) == "refused: the folder itself can't go to the trash");
  CHECK(said([&] { bin.put("x/.."); }) == "refused: the folder itself can't go to the trash");
  CHECK(said([&] { bin.put(".app"); }) == "refused: .app holds the trash");
  for (const std::string& path : std::vector<std::string>{".app/trash", ".app/trash/" + id + "/a", ".app/x/../trash/" + id}) {
    INFO(path);
    CHECK(said([&] { bin.put(path); }) == "refused: " + path + " is inside the trash");
    CHECK(said([&] { bin.restore(id, path); }) == "refused: " + path + " is inside the trash");
  }
  CHECK(read(p.outside / "secret") == "s");
  CHECK(read(p.work / "b") == "b");
  CHECK(paths_in(bin) == std::vector<std::string>{"a"});
}

TEST_CASE("a file named trashed.json, in any spelling, goes and comes back as it was", "[trash]") {
  std::vector<std::string> names = {"trashed.json", "Trashed.json", "TRASHED.JSON", "tra\xe2\x80\x8cshed.json", "tra\xc5\xbfhed.json"};
#ifndef _WIN32
  names.insert(names.end(), {"trashed.json.", "Trashed.json ", "trashed.json::$DATA"});
#endif
  for (const std::string& name : names) {
    INFO(name);
    const Place p;
    auto bin = p.bin();
    write(p.work / name, "mine");
    const std::string id = id_of(bin.put(name));
    CHECK(json::parse(read(p.dir / id / "trashed.json"))["stored"] == "_/" + name);
    CHECK(read(p.dir / id / "_" / name) == "mine");
    CHECK(paths_in(bin) == std::vector<std::string>{name});
    CHECK(bin.restore(id)["path"] == name);
    CHECK(read(p.work / name) == "mine");
  }
}

TEST_CASE("an entry that names a path outside it, or its own trashed.json, is refused and nothing moves", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "keep", "k");
  write(p.work / "a", "a");
  const std::string id = id_of(bin.put("a"));
  const auto bad = [&](json meta) {
    INFO(meta.dump());
    write(p.dir / id / "trashed.json", meta.dump());
    const auto before = all_of(p.work);
    CHECK(said([&] { bin.restore(id, "elsewhere"); }).starts_with("refused: "));
    CHECK(said([&] { bin.held(id); }).starts_with("refused: "));
    CHECK(all_of(p.work) == before);
  };
  for (const std::string path : {"../../../keep", "/etc/passwd", ".", "x/..", "trashed.json", "Trashed.json"}) bad({{"path", path}});
  for (const std::string stored : {"../../../keep", "/etc/passwd", ".", "trashed.json", "TRASHED.JSON"}) bad({{"path", "a"}, {"stored", stored}});
  // a real file of that name beside it, where the disk tells the two apart
  write(p.dir / id / "Trashed.json", "mine");
  if (json::parse(read(p.dir / id / "trashed.json"), nullptr, false).is_object()) {
    write(p.dir / id / "trashed.json", json{{"path", "Trashed.json"}}.dump());
    CHECK(bin.restore(id)["path"] == "Trashed.json");
    CHECK(read(p.work / "Trashed.json") == "mine");
  }
}

TEST_CASE("Restore moves what was trashed and leaves anything else in the entry", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "d/a", "a");
  const std::string id = id_of(bin.put("d/a"));
  write(p.dir / id / "other", "keep me");
  bin.restore(id);
  CHECK(read(p.work / "d/a") == "a");
  CHECK(all_of(p.dir / id) == std::map<std::string, std::string>{{"other", "keep me"}});
}

TEST_CASE("an entry whose trashed.json is missing, empty or bad is read from its folders", "[trash]") {
  for (const std::string damaged : {"", "{", "{\"kind\":\"file\"}", "[1]", "none"}) {
    INFO(damaged);
    const Place p;
    auto bin = p.bin();
    write(p.work / "data/a.csv", "x");
    write(p.work / "rig/1", "1");
    write(p.work / "rig/2", "2");
    write(p.work / "top", "t");
    std::vector<std::string> ids;
    for (const std::string path : {"data/a.csv", "rig", "top"}) {
      ids.push_back(id_of(bin.put(path)));
      if (damaged == "none") fs::remove(p.dir / ids.back() / "trashed.json");
      else write(p.dir / ids.back() / "trashed.json", damaged);
    }
    std::map<std::string, std::string> kinds;
    for (const auto& t : bin.list()) {
      kinds[t["path"]] = t["kind"];
      CHECK(t["time"].get<std::string>().size() == 24);  // its folder's
    }
    CHECK(kinds == std::map<std::string, std::string>{{"data/a.csv", "file"}, {"rig", "folder"}, {"top", "file"}});
    for (const auto& id : ids) bin.restore(id);
    CHECK(read(p.work / "data/a.csv") + read(p.work / "rig/2") + read(p.work / "top") == "x2t");
    CHECK(fs::is_empty(p.dir));
  }
  // a field that isn't what it should be reads as missing, and the list still reads
  const Place p;
  auto bin = p.bin();
  write(p.work / "odd", "x");
  const std::string id = id_of(bin.put("odd"));
  write(p.dir / id / "trashed.json", R"({"path":"odd","kind":3,"time":5,"actor":null,"seq":"x"})");
  const json listed = bin.list();
  REQUIRE(listed.size() == 1);
  CHECK(listed[0]["kind"] == "file");
  CHECK(listed[0]["actor"] == "");
  CHECK(listed[0]["seq"] == 0);
  CHECK(listed[0]["time"].get<std::string>().size() == 24);
  CHECK(bin.restore(id)["path"] == "odd");
}

TEST_CASE("Delete and Restore stay out of .git, in any spelling", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / ".git/config", "theirs");
  int n = 0;
  for (const std::string path : {".git", ".git/config", ".GIT/config", ".Git/hooks/pre-commit", ".git./config", ".git /config", "git~1/config", ".git::$INDEX_ALLOCATION/config", ".g\xe2\x80\x8cit/config", "\xef\xbb\xbf.git/config", "a/../.git/config", "a\\.git\\config", "sub/.git/config"}) {
    INFO(path);
    const std::string no = "refused: " + path + " is in Git's own folder (.git)", id = "e" + std::to_string(n++);
    CHECK(said([&] { bin.put(path); }) == no);
    entry(p.dir / id, path, "kept.txt");
    const auto before = all_of(p.work);
    CHECK(said([&] { bin.restore(id); }) == no);
    CHECK(all_of(p.work) == before);
  }
  // names that only start like it are the user's own
  for (const std::string path : {".gitignore", ".github/ci.yml", "git/config", "a.git/b"}) {
    INFO(path);
    const std::string id = "f" + std::to_string(n++);
    entry(p.dir / id, path, "kept.txt");
    CHECK(said([&] { bin.restore(id); }) == "it went");
    CHECK(read(p.work / path) == "kept");
  }
}

TEST_CASE("a hub's trash stays out of the hub's history, log and out; its views go and come back", "[trash]") {
  const Place p;
  auto hub = p.hub();
  for (const std::string own : {"history/h", "log/l", "views/v"}) write(p.work / ".paperboat" / own, own);
  write(p.work / "a", "a");
  const std::string id = id_of(hub.put("a"));
  // `out` isn't there yet: a disk blind to case would still take .paperboat/OUT for it later
  for (const std::string path : {".paperboat/history", ".paperboat/history/h", ".paperboat/log/l", "x/../.paperboat/log/l", ".paperboat/out/o", ".paperboat/OUT/o", ".paperboat/Log./l"}) {
    INFO(path);
    const std::string no = "refused: " + path + " is in a folder the trash stays out of";
    CHECK(said([&] { hub.put(path); }) == no);
    CHECK(said([&] { hub.restore(id, path); }) == no);
  }
  hub.restore(id_of(hub.put(".paperboat/views/v")));
  CHECK(read(p.work / ".paperboat/views/v") == "views/v");
  CHECK(read(p.work / ".paperboat/history/h") == "history/h");
  // folders an app names itself, and a plain folder's trash has nothing of the sort
  trash::Folder with(p.work, p.dir, "App", {".app/keys"});
  write(p.work / ".app/keys/k", "k");
  CHECK(said([&] { with.put(".app/keys/k"); }) == "refused: .app/keys/k is in a folder the trash stays out of");
  CHECK(said([&] { with.put(".paperboat/log/l"); }) == "it went");
}

TEST_CASE("a disk blind to case: the trash in another case is still the trash", "[trash]") {
  const Place p;
  write(p.work / "a", "a");
  if (!fs::exists(p.work / "A")) SKIP("the disk here tells A from a (it runs on macOS's)");
  auto bin = p.bin();
  write(p.work / "c", "c");
  const std::string a = id_of(bin.put("a")), c = id_of(bin.put("c"));
  for (const std::string& path : std::vector<std::string>{".APP/trash/" + a + "/c", ".app/TRASH/" + a + "/c", ".App/Trash/c"}) {
    INFO(path);
    CHECK(said([&] { bin.restore(c, path); }) == "refused: " + path + " is inside the trash");
    CHECK(said([&] { bin.put(path); }) == "refused: " + path + " is inside the trash");
  }
  CHECK(bin.restore(c)["path"] == "c");
  bin.purge();
  CHECK(read(p.work / "c") == "c");
  // a newcomer in another case is still one: neither is written over
  const std::string again = id_of(bin.put("c"));
  write(p.work / "C", "new");
  CHECK(bin.restore(again)["path"] == "c (restored)");
  CHECK(read(p.work / "C") == "new");
}

#ifndef _WIN32
TEST_CASE("a Delete, Restore or removal that fails changes nothing and says why in plain words", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "d/a.csv", "1,2\n");
  // trashed.json can't be written (no room for a byte of it): the file is back, and there is no entry
  struct sigaction ignore{}, was{};
  ignore.sa_handler = SIG_IGN;
  REQUIRE(::sigaction(SIGXFSZ, &ignore, &was) == 0);
  rlimit before{};
  REQUIRE(::getrlimit(RLIMIT_FSIZE, &before) == 0);
  rlimit full = before;
  full.rlim_cur = 0;
  REQUIRE(::setrlimit(RLIMIT_FSIZE, &full) == 0);
  const std::string words = said([&] { bin.put("d/a.csv"); });
  ::setrlimit(RLIMIT_FSIZE, &before);
  ::sigaction(SIGXFSZ, &was, nullptr);
  CHECK(words == "failed: d/a.csv couldn't go to the trash: " + std::generic_category().message(EFBIG));
  CHECK(read(p.work / "d/a.csv") == "1,2\n");
  CHECK(fs::is_empty(p.dir));

  if (::geteuid() == 0) SKIP("an administrator may write anywhere");
  const auto locked = [](const fs::path& dir, auto&& step) {
    fs::permissions(dir, fs::perms::owner_write, fs::perm_options::remove);
    const std::string out = said(step);
    fs::permissions(dir, fs::perms::owner_write, fs::perm_options::add);
    return out;
  };
  CHECK(locked(p.work / "d", [&] { bin.put("d/a.csv"); }) == "failed: d/a.csv couldn't go to the trash: permission is denied");
  CHECK(fs::is_empty(p.dir));
  const std::string id = id_of(bin.put("d/a.csv"));
  CHECK(locked(p.work / "d", [&] { bin.restore(id); }) == "failed: d/a.csv couldn't be restored: permission is denied");
  CHECK(locked(p.dir / id / "d", [&] { bin.purge(id); }) == "failed: d/a.csv couldn't be deleted: permission is denied");
  CHECK(bin.restore(id)["path"] == "d/a.csv");
  CHECK(read(p.work / "d/a.csv") == "1,2\n");
}

TEST_CASE("a restore that has moved the item back answers, also when what is back can't be read", "[trash]") {
  if (::geteuid() == 0) SKIP("an administrator may read anything");
  const Place p;
  auto bin = p.bin();
  write(p.work / "rig/a.psf", "a");
  const std::string id = id_of(bin.put("rig"));
  fs::permissions(bin.held(id), fs::perms::owner_read, fs::perm_options::remove);  // it moves, and can't be listed
  json back;
  CHECK_NOTHROW(back = bin.restore(id));
  fs::permissions(p.work / "rig", fs::perms::owner_read, fs::perm_options::add);
  CHECK(back == json{{"path", "rig"}, {"kind", "folder"}, {"expect", nullptr}});  // no stamp: the next step compares nothing
  CHECK(read(p.work / "rig/a.psf") == "a");
  CHECK(bin.list().empty());
}

TEST_CASE("the trash never goes through a link to its folder, or to a folder on the way", "[trash]") {
  for (const std::string linked : {".app/trash", ".app"}) {
    INFO(linked);
    const Place p;
    entry((linked == ".app" ? p.outside / "trash" : p.outside) / "old-1", "x.csv");
    fs::create_directories((p.work / linked).parent_path());
    fs::create_directory_symlink(p.outside, p.work / linked);
    write(p.work / "a.csv", "1,2\n");
    const auto before = all_of(p.outside);
    auto bin = p.bin();
    CHECK(said([&] { bin.put("a.csv"); }) == "failed: a.csv couldn't go to the trash: " + linked + " is a link, not a folder");
    CHECK(bin.list().empty());
    CHECK(bin.clear(std::chrono::milliseconds(0)) == 0);  // an app runs it by itself, as a folder opens
    CHECK(said([&] { bin.restore("old-1"); }) == kGone);
    CHECK(said([&] { bin.purge("old-1"); }) == kGone);
    CHECK(bin.purge().empty());
    CHECK(read(p.work / "a.csv") == "1,2\n");
    CHECK_FALSE(fs::exists(p.work / "x.csv"));
    CHECK(all_of(p.outside) == before);
  }
  // a file in the way is said as one
  const Place p;
  write(p.work / ".app", "a file");
  write(p.work / "a", "a");
  CHECK(said([&] { p.bin().put("a"); }) == "failed: a couldn't go to the trash: .app isn't a folder");
}

TEST_CASE("an entry that is a link is no entry, and one that leads through a link is refused", "[trash]") {
  const Place p;
  entry(p.outside / "one", "x.csv");
  fs::create_directories(p.dir);
  fs::create_directory_symlink(p.outside / "one", p.dir / "linked");
  write(p.outside / "two/y.csv", "outside");
  entry(p.dir / "through", "y.csv", "kept.txt");
  write(p.dir / "through/trashed.json", R"({"path":"y.csv","stored":"z/y.csv","time":"2000-01-01T00:00:00.000Z"})");
  fs::create_directory_symlink(p.outside / "two", p.dir / "through" / "z");
  write(p.outside / "note.json", R"({"path":"elsewhere.txt"})");
  write(p.dir / "read/a.txt", "a");
  fs::create_symlink(p.outside / "note.json", p.dir / "read" / "trashed.json");  // a trashed.json that is a link isn't read
  const auto before = all_of(p.outside);
  auto bin = p.bin();
  const auto listed = paths_in(bin);
  CHECK(std::set<std::string>(listed.begin(), listed.end()) == std::set<std::string>{"y.csv", "a.txt"});
  CHECK(said([&] { bin.restore("linked"); }) == kGone);
  CHECK(said([&] { bin.purge("linked"); }) == kGone);
  CHECK(said([&] { bin.restore("through"); }).starts_with("refused: "));
  bin.purge();
  CHECK(fs::is_symlink(p.dir / "linked"));
  CHECK_FALSE(fs::exists(p.dir / "through"));
  CHECK_FALSE(fs::exists(p.work / "y.csv"));
  CHECK(all_of(p.outside) == before);
}

TEST_CASE("a link in the folder is trashed as the link, and never leads out of it", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.outside / "secret", "s");
  fs::create_directory_symlink(p.outside, p.work / "link");
  fs::create_directory_symlink(p.work / ".git", p.work / "aside");
  write(p.work / ".git/config", "theirs");
  CHECK(said([&] { bin.put("link/secret"); }) == "refused: link/secret is outside the folder");
  CHECK(said([&] { bin.put("aside/config"); }) == "refused: aside/config is in Git's own folder (.git)");
  const json gone = bin.put("link");
  CHECK(gone["kind"] == "file");
  CHECK(said([&] { bin.restore(id_of(gone), "aside/new"); }) == "refused: aside/new is in Git's own folder (.git)");
  bin.restore(id_of(gone));
  CHECK(fs::read_symlink(p.work / "link") == p.outside);
  CHECK(said([&] { bin.restore(id_of(gone), "link/new"); }) == kGone);
  // a damaged entry that holds one: listed as the link, never read through it
  const std::string id = id_of(bin.put("link"));
  write(p.dir / id / "trashed.json", "");
  CHECK(paths_in(bin) == std::vector<std::string>{"link"});
  bin.purge(id);
  CHECK(all_of(p.outside) == std::map<std::string, std::string>{{"secret", "s"}});
  // a broken link in the way is in the way
  write(p.work / "b", "b");
  const std::string b = id_of(bin.put("b"));
  fs::create_symlink(p.work / "nowhere", p.work / "b");
  CHECK(bin.restore(b)["path"] == "b (restored)");
}

TEST_CASE("removing an entry follows no link in it, nor one on the way to it", "[trash]") {
  const Place p;
  write(p.outside / "one/keep", "outside");
  auto bin = p.bin();
  for (const std::string id : {"one", "two", "three"}) {
    entry(p.dir / id, "d/x.csv");
    fs::create_directory_symlink(p.outside, p.dir / id / "d/folder");
    fs::create_symlink(p.outside / "one/keep", p.dir / id / "d/file");
  }
  const auto before = all_of(p.outside);
  bin.purge("one");
  CHECK(bin.clear(std::chrono::milliseconds(0)) == 2);
  CHECK(fs::is_empty(p.dir));
  CHECK(all_of(p.outside) == before);
  // the trash folder gives way to a link after the look at it: what the link leads to stays
  fs::remove(p.dir);
  fs::create_directory_symlink(p.outside, p.dir);
  CHECK_THROWS_AS(trash::remove_under(p.work, p.dir / "one"), std::system_error);
  CHECK(all_of(p.outside) == before);
  trash::remove_under(p.work, p.dir);  // a link itself: only the link
  CHECK_FALSE(fs::is_symlink(p.dir));
  CHECK(all_of(p.outside) == before);
  CHECK_THROWS_AS(trash::remove_under(p.work, p.outside / "one"), std::system_error);
  CHECK_THROWS_AS(trash::remove_under(p.work, p.work), std::system_error);
  CHECK(all_of(p.outside) == before);
}

TEST_CASE("a trashed link named like the entry's own trashed.json is never written through", "[trash]") {
  const Place p;
  write(p.outside / "keep.json", "outside");
  fs::create_symlink(p.outside / "keep.json", p.work / "Trashed.json");
  auto bin = p.bin();
  const std::string id = id_of(bin.put("Trashed.json"));
  CHECK(json::parse(read(p.dir / id / "trashed.json"))["stored"] == "_/Trashed.json");
  CHECK(read(p.outside / "keep.json") == "outside");
}

TEST_CASE("a trash kept outside the folder works, also through a data folder that is a link; it may not be one itself", "[trash]") {
  const Place p;
  fs::create_directories(p.base / "disk");
  fs::create_directory_symlink(p.base / "disk", p.base / "data");
  trash::Folder bin(p.work, p.base / "data/app/trash", "App");
  write(p.work / "a", "a");
  fs::create_directories(p.base / "disk/app");
  bin.restore(id_of(bin.put("a")));
  bin.purge(id_of(bin.put("a")));
  CHECK(bin.list().empty());
  fs::create_directory_symlink(p.outside, p.base / "linked");
  trash::Folder linked(p.work, p.base / "linked", "App");
  write(p.work / "b", "b");
  CHECK(said([&] { linked.put("b"); }) == "failed: b couldn't go to the trash: linked is a link, not a folder");
  CHECK(fs::is_empty(p.outside));
}

TEST_CASE("a folder opened through a link has its trash too", "[trash]") {
  const Place p;
  fs::create_directory_symlink(p.work, p.base / "way-in");
  trash::Folder bin(p.base / "way-in/", p.base / "way-in" / ".app/trash/", "App");
  write(p.work / "d/a", "a");
  const std::string id = id_of(bin.put("d/a"));
  CHECK(fs::exists(p.dir / id / "d/a"));
  CHECK(bin.restore(id)["path"] == "d/a");
}

TEST_CASE("Restore never writes over a file that was made while it ran", "[trash]") {
  const Place p;
  auto bin = p.bin();
  const fs::path fit = p.work / "fit.jl";
  std::mt19937 rng(1);
  write(fit, "mine");
  // another program makes the file some time while Restore runs: whichever is first, both texts stay
  for (int round = 0; round < 1000; ++round) {
    const std::string id = id_of(bin.put("fit.jl"));
    std::atomic<bool> go{false};
    bool made = false;
    std::thread other([&, wait = std::chrono::microseconds(rng() % 200)] {
      while (!go) {}
      for (const auto from = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - from < wait;) {}
      const int fd = ::open(fit.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
      made = fd >= 0 && ::write(fd, "theirs", 6) == 6;
      if (fd >= 0) ::close(fd);
    });
    go = true;
    const std::string back = bin.restore(id)["path"];
    other.join();
    INFO("round " << round << ", restored as " << back);
    if (made) REQUIRE(read(fit) == "theirs");
    REQUIRE(read(p.work / back) == "mine");
    fs::rename(p.work / back, fit);
  }
}

TEST_CASE("Delete and Restore move through no link that takes a folder's place while they run", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.outside / "a", "outside");
  write(p.work / "d/a", "mine");
  std::atomic<bool> done{false};
  std::thread other([&] {  // the folder gives way to a link that leads outside, and back, again and again
    std::error_code ec;
    while (!done) {
      fs::rename(p.work / "d", p.work / "aside", ec);
      fs::create_directory_symlink(p.outside, p.work / "d", ec);
      std::this_thread::yield();
      if (fs::is_symlink(p.work / "d", ec)) fs::remove(p.work / "d", ec);
      fs::rename(p.work / "aside", p.work / "d", ec);
      std::this_thread::yield();
    }
  });
  std::string id;
  for (int round = 0; round < 2000 && read(p.outside / "a") == "outside"; ++round) {
    try {
      if (id.empty()) id = id_of(bin.put("d/a"));
      bin.restore(id);
      id.clear();
    } catch (const trash::Refused&) {
    } catch (const trash::Failed&) {
    } catch (const std::system_error&) {  // a stamp read as the folder changed (lstat or file_size)
    }
  }
  done = true;
  other.join();
  CHECK(all_of(p.outside) == std::map<std::string, std::string>{{"a", "outside"}});
}

TEST_CASE("through a link that stays in the folder Delete and Restore go, unless the app follows no link there", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "data/a", "a");
  write(p.work / "data/b", "b");
  fs::create_directory_symlink(p.work / "data", p.work / "here");
  const std::string id = id_of(bin.put("here/a"));
  CHECK_FALSE(fs::exists(p.work / "data/a"));
  CHECK(bin.restore(id)["path"] == "here/a");
  CHECK(read(p.work / "data/a") == "a");
  const std::string gone = id_of(bin.put("data/b"));

  paperboat::files::no_links_in(p.work);  // as an app does for a folder that others write in too
  CHECK(said([&] { bin.put("here/a"); }) == "failed: here/a couldn't go to the trash: here is a symbolic link");
  CHECK(said([&] { bin.restore(gone, "here/b"); }) == "refused: here/b: here is a symbolic link");
  CHECK(read(p.work / "data/a") == "a");
  CHECK_FALSE(fs::exists(p.work / "data/b"));
  CHECK(bin.restore(gone)["path"] == "data/b");
  bin.put("here");  // the link itself still goes, as the link
  CHECK(read(p.work / "data/a") == "a");
}

TEST_CASE("files::no_links_in still refuses symlinks inside a folder opened through a symlink", "[trash]") {
  const Place p;
  fs::create_directory_symlink(p.work, p.base / "way-in");
  trash::Folder bin(p.base / "way-in", p.base / "way-in" / ".app/trash", "App");
  write(p.work / "data/a", "a");
  write(p.work / "data/b", "b");
  fs::create_directory_symlink(p.work / "data", p.work / "here");
  const std::string gone = id_of(bin.put("data/b"));

  paperboat::files::no_links_in(p.work);
  CHECK(said([&] { bin.put("here/a"); }) == "failed: here/a couldn't go to the trash: here is a symbolic link");
  CHECK(said([&] { bin.restore(gone, "here/b"); }) == "refused: here/b: here is a symbolic link");
  CHECK(read(p.work / "data/a") == "a");
  CHECK_FALSE(fs::exists(p.work / "data/b"));
  CHECK(bin.restore(gone)["path"] == "data/b");
}

TEST_CASE("a file comes back with the mode it had", "[trash]") {
  const Place p;
  auto bin = p.bin();
  write(p.work / "run.sh", "#!/bin/sh\n");
  fs::permissions(p.work / "run.sh", fs::perms(0755));
  bin.restore(id_of(bin.put("run.sh")));
  CHECK(fs::status(p.work / "run.sh").permissions() == fs::perms(0755));
}
#endif
