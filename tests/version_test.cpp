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
