#include "paperboat/version.hpp"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>

// The shared table: the TypeScript fits() (packages/client) passes the same cases.
TEST_CASE("fits: every case of the shared table", "[version]") {
  std::ifstream in(PAPERBOAT_SOURCE_DIR "/tests/data/fits.json");
  REQUIRE(in);
  const auto table = nlohmann::json::parse(in);
  REQUIRE(table["cases"].size() > 20);
  for (const auto& c : table["cases"]) {
    INFO(c["version"].get<std::string>() << " in '" << c["range"].get<std::string>() << "': " << c["why"].get<std::string>());
    CHECK(paperboat::fits(c["version"].get<std::string>(), c["range"].get<std::string>()) == c["fits"].get<bool>());
  }
}

TEST_CASE("valid_version: a whole version, strictly (a package's own, a pinned registry version)", "[version]") {
  for (const char* v : {"1.2.3", "v1.2.3", "0.1.0-beta.19", "1.0.0+build.7", "999999999.0.0"}) CHECK(paperboat::valid_version(v));
  for (const char* v : {"", "latest", "1.2", "1.2.3.4", "1.0.0/../../etc", "1.0.0 ", " 1.0.0", "-1.0.0", "1.0.0-", "1000000000.0.0",
                        "1.0.0\n", "^1.0.0", "1.0.0,"})
    CHECK_FALSE(paperboat::valid_version(v));
}

TEST_CASE("valid_range: what fits() can read", "[version]") {
  CHECK(paperboat::valid_range(""));
  CHECK(paperboat::valid_range("^0.3.1"));
  CHECK(paperboat::valid_range(">=0.2.0, <0.5.0"));
  CHECK_FALSE(paperboat::valid_range("latest"));
  CHECK_FALSE(paperboat::valid_range(">=0.2.0,"));
  CHECK(paperboat::valid_range(">=1.0.0 <2.0.0"));
  CHECK_FALSE(paperboat::valid_range(">=1.0.0 junk"));
}

// Past the range (paperboat#259): what is newer than wanted, never offered a version that goes back.
TEST_CASE("past: a version newer than every one the range takes", "[version]") {
  CHECK(paperboat::past("10.1.0", "10.0.0"));  // newer within the major
  CHECK(paperboat::past("0.3.0", "=0.2.0"));
  CHECK(paperboat::past("1.0.0", "^0.2.0"));  // a newer major
  CHECK(paperboat::past("2.0.0", ">=1.0.0 <2.0.0"));
  CHECK(paperboat::past("1.0.1", "<=1.0.0"));
  CHECK_FALSE(paperboat::past("0.2.5", "^0.2.0"));  // fits
  CHECK_FALSE(paperboat::past("2.1.0", "^3.0.0"));  // older
  CHECK_FALSE(paperboat::past("0.9.0", ">=1.0.0 <2.0.0"));
  CHECK_FALSE(paperboat::past("9.9.9", "*"));
  CHECK_FALSE(paperboat::past("dev", "1.0.0"));  // not a version
  CHECK_FALSE(paperboat::past("1.0.0", "~>1"));  // a range it can't read
}

// How a version past the range is worded: a break (a newer major, before 1.0 a newer minor) or only newer.
TEST_CASE("past_of: the version it was made with, and whether a newer one breaks", "[version]") {
  CHECK(paperboat::past_of("10.1.0", "10.0.0").base == "10.0.0");
  CHECK_FALSE(paperboat::past_of("10.1.0", "10.0.0").breaks);
  CHECK(paperboat::past_of("11.0.0", "^10.0.0").breaks);
  CHECK(paperboat::past_of("0.3.0", "0.2.0").breaks);  // before 1.0 a minor may break
  CHECK_FALSE(paperboat::past_of("0.2.1", "=0.2.0").breaks);
  CHECK(paperboat::past_of("2.0.0", ">=1.2.0 <2.0.0").base == "1.2.0");
  CHECK(paperboat::past_of("2.0.0", "<2.0.0").base.empty());  // no lower bound: nothing to say it was made with
}

TEST_CASE("needed: the version to reach, for one older than a range wants", "[version]") {
  CHECK(paperboat::needed("0.20.0", ">=0.21.0") == "0.21.0");
  CHECK(paperboat::needed("0.20.0-dev", "^1.0.0") == "1.0.0");
  CHECK(paperboat::needed("0.20.0", ">=0.19.0 >=0.21.0, <2.0.0") == "0.21.0");
  CHECK(paperboat::needed("0.20.0", "0.21.0") == "0.21.0");
  CHECK(paperboat::needed("0.20.0", ">=0.20.0").empty());  // it fits
  CHECK(paperboat::needed("0.20.0", "<0.20.0").empty());   // a newer one wouldn't
  CHECK(paperboat::needed("0.20.0", "=0.19.0").empty());
  CHECK(paperboat::needed("dev", ">=9.0.0").empty());      // not a version: it fits
  CHECK(paperboat::needed("0.20.0", "newest").empty());
}
