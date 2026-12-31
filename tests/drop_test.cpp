// Shared file-drop rules and writes beneath a folder (src/files/drop.cpp).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <unistd.h>

#include "paperboat/files/drop.hpp"

namespace fs = std::filesystem;
using paperboat::files::DropPart;
using paperboat::files::DropResult;
using paperboat::files::DropStatus;
using paperboat::files::drop_folder;
using paperboat::files::drop_name;
using paperboat::files::drop_part;
using paperboat::files::drop_stop;
using paperboat::files::drop_upload_id;
using paperboat::files::kDropHalfKept;
using paperboat::files::kDropMax;

namespace {

std::string slurp(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

void spill(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary) << text;
}

std::vector<std::string> names(const fs::path& folder) {
  std::vector<std::string> found;
  for (const auto& e : fs::directory_iterator(folder)) found.push_back(e.path().filename().string());
  std::sort(found.begin(), found.end());
  return found;
}

struct Places {
  fs::path top =
      fs::canonical(fs::temp_directory_path()) / ("pb-drop-" + std::to_string(::getpid()) + "-" + std::to_string(next()));
  fs::path in = top / "in", out = top / "out";
  Places() {
    fs::create_directories(in);
    spill(out / "secret.txt", "theirs");
  }
  ~Places() {
    std::error_code ec;
    fs::remove_all(top, ec);
  }
  void untouched() const {
    CHECK(names(out) == std::vector<std::string>{"secret.txt"});
    CHECK(slurp(out / "secret.txt") == "theirs");
  }
  static int next() {
    static std::atomic<int> n{0};
    return ++n;
  }
};

constexpr std::string_view kId = "0123abcd-ef45";

}  // namespace

TEST_CASE("drop: names and upload ids", "[files][drop]") {
  CHECK(drop_name("motor.toml", ".simplicial"));
  CHECK(drop_name("sub/data.csv", ".articula"));
  CHECK(drop_name(".env", ".simplicial"));  // app decides guest dot-file policy
  CHECK(drop_name("..foo/bar.txt", ".simplicial"));
  CHECK(drop_name(".simplicial", ".articula"));  // only own app folder is reserved
  CHECK(drop_name(".articula", ".simplicial"));
  CHECK(drop_name(".simplicial"));

  for (const char* bad : {"", "/", "a/", "/a", "a//b", ".", "..", "a/../b", "a/./b", "a\\b", "a\nb", "a\x7f",
                          ".git", ".GIT/hooks/pre-commit", "sub/.Git/config", ".paperboat", "sub/.Paperboat/trash",
                          ".simplicial", "sub/.SIMPLICIAL/cache"}) {
    CHECK_FALSE(drop_name(bad, ".simplicial"));
  }
  CHECK_FALSE(drop_name(".ArTiCuLa/trash", ".articula"));

  CHECK(drop_upload_id("01234567"));
  CHECK(drop_upload_id("abcdef01-2345-6789"));
  CHECK(drop_upload_id(std::string(64, 'a')));
  CHECK_FALSE(drop_upload_id("0123456"));
  CHECK_FALSE(drop_upload_id(std::string(65, 'a')));
  CHECK_FALSE(drop_upload_id("ABCDEF01"));
  CHECK_FALSE(drop_upload_id("0123456g"));
  CHECK_FALSE(drop_upload_id("0123_4567"));
}

TEST_CASE("drop: folders and multi-part files", "[files][drop]") {
  const Places p;

  const DropResult dir = drop_folder(p.in, "a/b", ".simplicial");
  CHECK(dir.status == DropStatus::ok);
  CHECK(dir.file == p.in / "a/b");
  CHECK(fs::is_directory(p.in / "a/b"));
  CHECK(drop_folder(p.in, "a/b", ".simplicial").status == DropStatus::exists);

  // empty file in one request
  const DropResult empty = drop_part(p.in, "empty.txt", {.id = kId, .at = 0, .size = 0, .bytes = ""}, ".simplicial");
  CHECK(empty.status == DropStatus::ok);
  CHECK(empty.file == p.in / "empty.txt");
  CHECK(slurp(p.in / "empty.txt").empty());

  // multi-part file, creating missing parent folders on at == 0
  CHECK(drop_part(p.in, "nested/log.bin", {.id = kId, .at = 0, .size = 11, .bytes = "hello "}, ".simplicial").status ==
        DropStatus::partial);
  CHECK_FALSE(fs::exists(p.in / "nested/log.bin"));
  CHECK(fs::exists(p.in / "nested/.pb-drop-0123abcd-ef45.part"));
  const DropResult last =
      drop_part(p.in, "nested/log.bin", {.id = kId, .at = 6, .size = 11, .bytes = "world"}, ".simplicial");
  CHECK(last.status == DropStatus::ok);
  CHECK(last.file == p.in / "nested/log.bin");
  CHECK(slurp(p.in / "nested/log.bin") == "hello world");
  CHECK(names(p.in / "nested") == std::vector<std::string>{"log.bin"});

  // existing name returns exists, and removes the in-progress half when at > 0
  spill(p.in / "nested/.pb-drop-11112222.part", "hello ");
  CHECK(drop_part(p.in, "nested/log.bin", {.id = "11112222", .at = 6, .size = 11, .bytes = "world"}, ".simplicial")
            .status == DropStatus::exists);
  CHECK_FALSE(fs::exists(p.in / "nested/.pb-drop-11112222.part"));

  // broken half (missing or wrong size) is removed
  CHECK(drop_part(p.in, "nested/other.bin", {.id = "22223333", .at = 5, .size = 10, .bytes = "12345"}, ".simplicial")
            .status == DropStatus::broken);
  spill(p.in / "nested/.pb-drop-22223333.part", "hi");
  CHECK(drop_part(p.in, "nested/other.bin", {.id = "22223333", .at = 5, .size = 10, .bytes = "12345"}, ".simplicial")
            .status == DropStatus::broken);
  CHECK_FALSE(fs::exists(p.in / "nested/.pb-drop-22223333.part"));

  // range, size, id checks
  CHECK(drop_part(p.in, "x.bin", {.id = "bad", .at = 0, .size = 1, .bytes = "a"}).status == DropStatus::bad_id);
  CHECK(drop_part(p.in, "x.bin", {.id = kId, .at = 0, .size = kDropMax + 1, .bytes = ""}).status ==
        DropStatus::too_large);
  CHECK(drop_part(p.in, "x.bin", {.id = kId, .at = 5, .size = 4, .bytes = ""}).status == DropStatus::bad_range);
  CHECK(drop_part(p.in, "x.bin", {.id = kId, .at = 2, .size = 4, .bytes = "abc"}).status == DropStatus::bad_range);

  // stop removes the half
  CHECK(drop_part(p.in, "nested/cancel.bin", {.id = "33334444", .at = 0, .size = 10, .bytes = "abc"}).status ==
        DropStatus::partial);
  CHECK(fs::exists(p.in / "nested/.pb-drop-33334444.part"));
  CHECK(drop_stop(p.in, "nested/cancel.bin", "33334444").status == DropStatus::ok);
  CHECK_FALSE(fs::exists(p.in / "nested/.pb-drop-33334444.part"));
  CHECK(drop_stop(p.in, "nested/cancel.bin", "bad").status == DropStatus::bad_id);
  p.untouched();
}

TEST_CASE("drop: sweeps stale halves only", "[files][drop]") {
  const Places p;
  const fs::path stale = p.in / ".pb-drop-aaaaaaaa.part";
  const fs::path fresh = p.in / ".pb-drop-bbbbbbbb.part";
  const fs::path link = p.in / ".pb-drop-cccccccc.part";
  spill(stale, "old");
  spill(fresh, "new");
  fs::last_write_time(stale, fs::file_time_type::clock::now() - kDropHalfKept - std::chrono::minutes(1));
  fs::create_symlink(p.out / "secret.txt", link);

  CHECK(drop_part(p.in, "arrived.txt", {.id = kId, .at = 0, .size = 2, .bytes = "ok"}).status == DropStatus::ok);
  CHECK_FALSE(fs::exists(stale));
  CHECK(fs::exists(fresh));
  CHECK(fs::is_symlink(link));
  p.untouched();
}

TEST_CASE("drop: symlink at destination is treated as taken wherever it leads", "[files][drop]") {
  const Places p;
  fs::create_directories(p.in / ".git/hooks");
  spill(p.in / ".git/hooks/pre-commit", "hook");
  spill(p.in / "real.txt", "ours");

  fs::create_symlink(p.out / "secret.txt", p.in / "to-out");
  fs::create_symlink(p.in / ".git/hooks/pre-commit", p.in / "to-git");
  fs::create_symlink(p.in / "real.txt", p.in / "to-in");
  fs::create_symlink(p.in / "missing-target", p.in / "dangling");

  for (const char* name : {"to-out", "to-git", "to-in", "dangling"}) {
    CHECK(drop_folder(p.in, name, ".simplicial").status == DropStatus::exists);
    CHECK(drop_part(p.in, name, {.id = kId, .at = 0, .size = 3, .bytes = "new"}, ".simplicial").status ==
          DropStatus::exists);
  }
  CHECK(slurp(p.in / ".git/hooks/pre-commit") == "hook");
  CHECK(slurp(p.in / "real.txt") == "ours");
  CHECK_FALSE(fs::exists(p.in / "missing-target"));
  p.untouched();
}

TEST_CASE("drop: parent symlinks are resolved against root and reserved folders", "[files][drop]") {
  const Places p;
  fs::create_directories(p.in / "real");
  fs::create_directories(p.in / ".git");
  fs::create_directories(p.in / ".paperboat");
  fs::create_directories(p.in / ".articula");
  fs::create_symlink(p.out, p.in / "escape");
  fs::create_symlink(p.in / ".git", p.in / "to-git");
  fs::create_symlink(p.in / ".paperboat", p.in / "to-pb");
  fs::create_symlink(p.in / ".articula", p.in / "to-app");
  fs::create_symlink(p.in / "real", p.in / "alias");
  fs::create_symlink(p.in, p.top / "root-link");

  CHECK(drop_folder(p.in, "escape/dir", ".articula").status == DropStatus::outside);
  CHECK(drop_part(p.in, "escape/file.txt", {.id = kId, .at = 0, .size = 1, .bytes = "x"}, ".articula").status ==
        DropStatus::outside);
  CHECK(drop_stop(p.in, "escape/file.txt", kId, ".articula").status == DropStatus::outside);

  for (const char* bad : {"to-git/x", "to-pb/x", "to-app/x"}) {
    CHECK(drop_folder(p.in, bad, ".articula").status == DropStatus::bad_name);
    CHECK(drop_part(p.in, bad, {.id = kId, .at = 0, .size = 1, .bytes = "x"}, ".articula").status ==
          DropStatus::bad_name);
    CHECK(drop_stop(p.in, bad, kId, ".articula").status == DropStatus::bad_name);
  }

  // parent symlink staying inside root writes to the resolved folder beneath root
  const DropResult via_alias =
      drop_part(p.in, "alias/sub/ok.txt", {.id = kId, .at = 0, .size = 2, .bytes = "hi"}, ".articula");
  CHECK(via_alias.status == DropStatus::ok);
  CHECK(via_alias.file == p.in / "real/sub/ok.txt");
  CHECK(slurp(p.in / "real/sub/ok.txt") == "hi");

  // root itself opened through a symlink works
  const DropResult via_root =
      drop_part(p.top / "root-link", "top.txt", {.id = kId, .at = 0, .size = 2, .bytes = "yo"}, ".articula");
  CHECK(via_root.status == DropStatus::ok);
  CHECK(via_root.file == p.in / "top.txt");
  CHECK(slurp(p.in / "top.txt") == "yo");

  p.untouched();
}
