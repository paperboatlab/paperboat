// Fetching an add-on's git source (pb#255): a checkout at a tag or a pinned commit, and links that leave it refused.
#include "paperboat/fetch.hpp"
#include "paperboat/process.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <random>

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

struct Repo {
  fs::path root = fs::temp_directory_path() / ("pb-fetch-test-" + std::to_string(std::random_device{}()));
  fs::path dir = root / "repo";
  Repo() {
    fs::create_directories(dir);
    git({"init", "-q", "-b", "main"});
  }
  ~Repo() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  std::string git(std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    const auto r = ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20));
    REQUIRE(r.ok());
    return r.stdout_text.substr(0, r.stdout_text.find_last_not_of('\n') + 1);
  }
  std::string commit(const std::string& text) {
    std::ofstream(dir / "kit.toml") << text;
    git({"add", "."});
    git({"commit", "-q", "-m", text});
    return git({"rev-parse", "HEAD"});
  }
  std::string url() const { return "file://" + dir.string(); }
};

std::string read(const fs::path& f) {
  std::ifstream in(f);
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

TEST_CASE("fetch_git: a tag, its commit, and a pin it must match", "[fetch]") {
  Repo r;
  const std::string one = r.commit("one\n");
  r.git({"tag", "v1"});
  const std::string two = r.commit("two\n");
  const fs::path out = r.root / "out";

  CHECK(fetch_git(r.url(), "v1", out) == one);
  CHECK(read(out / "kit.toml") == "one\n");
  CHECK(fetch_git(r.url(), "v1", out, one) == one);  // the pin matches the tag

  // the tag moved since the package pinned it: refused, never the other commit
  r.git({"tag", "-f", "v1", two});
  try {
    fetch_git(r.url(), "v1", out, one);
    FAIL("a moved tag was taken");
  } catch (const FetchError& e) {
    CHECK(e.code == 2);
    CHECK_THAT(std::string(e.what()), ContainsSubstring("pins " + one.substr(0, 12)));
  }
}

TEST_CASE("fetch_git: a pin with no tag checks out that commit, not the newest", "[fetch]") {
  Repo r;
  const std::string one = r.commit("one\n");
  r.commit("two\n");
  const fs::path out = r.root / "out";
  CHECK(fetch_git(r.url(), "", out, one) == one);
  CHECK(read(out / "kit.toml") == "one\n");
  CHECK_THROWS_AS(fetch_git(r.url(), "", out, std::string(40, 'a')), FetchError);  // a commit the repository doesn't have
  CHECK_THROWS_AS(fetch_git(r.url(), "-bad", out), FetchError);                    // never an option as a tag
}

TEST_CASE("refuse_links_out: a link leaving the folder is refused; one inside is kept", "[fetch]") {
  Repo r;
  fs::create_directories(r.dir / "sub");
  fs::create_symlink("../kit.toml", r.dir / "sub" / "inner");
  CHECK_NOTHROW(refuse_links_out(r.dir, "folder"));
  fs::create_symlink(r.root, r.dir / "sub" / "out");
  CHECK_THROWS_WITH(refuse_links_out(r.dir, "folder"), ContainsSubstring("the folder links outside itself"));
}

// `addon add <kind> <git url>@<tag>` for a runtime's kind: the runtime fetches the repository itself, so the tag is
// resolved to its commit first and the runtime is given that commit (never the tag, which can move)
TEST_CASE("tag_commit: a tag's commit, a light or an annotated one, and none for a tag that isn't there", "[fetch]") {
  Repo r;
  const std::string one = r.commit("one\n");
  r.git({"tag", "v1"});
  const std::string two = r.commit("two\n");
  r.git({"tag", "-a", "-m", "two", "v2"});  // annotated: the commit it points at, not the tag object
  r.commit("three\n");
  CHECK(tag_commit(r.url(), "v1") == one);
  CHECK(tag_commit(r.url(), "v2") == two);
  try {
    tag_commit(r.url(), "v9");
    FAIL("a missing tag was resolved");
  } catch (const FetchError& e) {
    CHECK(e.code == 1);
    CHECK_THAT(std::string(e.what()), ContainsSubstring("has no tag v9"));
  }
  try {  // a repository that isn't there: said in one line, git's reason at its end
    tag_commit(r.url() + "-gone", "v1");
    FAIL("a missing repository was resolved");
  } catch (const FetchError& e) {
    CHECK(e.code == 1);
    CHECK_THAT(std::string(e.what()), ContainsSubstring("could not reach " + r.url() + "-gone to find its tag v1: "));
    CHECK(std::string(e.what()).find('\n') == std::string::npos);
  }
  CHECK_THROWS_AS(tag_commit(r.url(), "-bad"), FetchError);  // never an option as a tag
  CHECK_THROWS_AS(tag_commit("ext::sh -c touch% /tmp/x", "v1"), FetchError);
}

TEST_CASE("tag_commit: the settings of the repository in the current folder are not read", "[fetch]") {
  Repo wanted, other, here;
  const std::string one = wanted.commit("one\n");
  wanted.git({"tag", "v1"});
  other.commit("other\n");
  other.git({"tag", "v1"});
  here.commit("here\n");
  here.git({"config", "url." + other.url() + ".insteadOf", wanted.url()});
  const fs::path was = fs::current_path();
  fs::current_path(here.dir);
  CHECK(here.git({"ls-remote", "--", wanted.url(), "refs/tags/v1"}).substr(0, 40) != one);  // the setting is live
  CHECK(tag_commit(wanted.url(), "v1") == one);
  fs::current_path(was);
}
