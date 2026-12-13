// channel.hpp on its own: what each update channel offers (the owner, 2026-12-13; hub note "Launcher self-update").

#include "channel.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace paperboat::channels;

namespace {

std::string offered(std::string_view channel, std::string_view installed, const std::vector<Release>& releases) {
  const auto o = offer(channel, installed, releases);
  return o ? o->version : "";
}

// The owner's example in real numbers: Articula installed at release K; its newest release is J; its newest beta is K
// beta; main is at commit I, built as last night's nightly.
const std::string K = "0.5.1", J = "0.6.0", K_beta = "0.5.1-beta.2", I = "0.6.1-nightly.202612130215.g1a2b3c4";
const std::vector<Release> kArticula = {
    {I, "nightly", true},
    {J, "v" + J, false},
    {K, "v" + K, false},
    {K_beta, "v" + K_beta, true},
    {"0.5.1-beta.1", "v0.5.1-beta.1", true},
    {"0.4.0", "v0.4.0", false},
};

}  // namespace

TEST_CASE("the owner's example: dev offers commit I, beta nothing (K is newer than K beta), release J") {
  CHECK(offered("dev", K, kArticula) == I);
  CHECK(offered("beta", K, kArticula).empty());
  CHECK(offered("release", K, kArticula) == J);
}

TEST_CASE("beta offers its newest beta only when it is newer than what is installed, and never a release") {
  CHECK(offered("beta", "0.5.0", kArticula) == K_beta);
  CHECK(offered("beta", K_beta, kArticula).empty());
  CHECK(offered("beta", "0.5.1-beta.1", kArticula) == K_beta);
  // a beta user is not offered a newer stable release
  CHECK(newest("beta", {{J, "v" + J, false}}) == std::nullopt);
}

TEST_CASE("a nightly is never a beta, though both are GitHub pre-releases") {
  CHECK(is_nightly({I, "nightly", true}));
  CHECK(is_nightly({I, "v" + I, true}));                        // told by its version as well as its tag
  CHECK(is_nightly({"0.6.1-beta.1", "nightly", true}));         // and by its tag
  CHECK_FALSE(is_nightly({K_beta, "v" + K_beta, true}));
  // a nightly newer than every beta is not what beta offers
  const std::vector<Release> only = {{I, "nightly", true}, {K_beta, "v" + K_beta, true}};
  CHECK(newest("beta", only)->version == K_beta);
  CHECK(offered("beta", "0.5.0", {{I, "nightly", true}}).empty());
  // nor is a nightly a release, even one GitHub doesn't mark as a pre-release
  CHECK(offered("release", "0.5.0", {{I, "nightly", false}}).empty());
}

TEST_CASE("release and beta are told by the flag and the version alike, as the Launcher's channel.ts tells them") {
  CHECK(offered("release", "0.5.0", {{K_beta, "v" + K_beta, false}}).empty());  // a - part is never a release
  CHECK(offered("beta", "0.5.0", {{J, "v" + J, true}}).empty());              // a pre-release with none is no beta
  CHECK(offered("release", "0.5.0", {{"0.6.0+build.1", "v0.6.0+build.1", false}}) == "0.6.0+build.1");
}

TEST_CASE("dev offers the newest nightly when it is newer, never a release or a beta") {
  CHECK(offered("dev", I, kArticula).empty());
  CHECK(offered("dev", "0.6.1", kArticula).empty());  // a release past the nightly: nothing older is offered
  CHECK(offered("dev", K, {{J, "v" + J, false}, {K_beta, "v" + K_beta, true}}).empty());
}

TEST_CASE("release offers the newest release when it is newer; nothing installed takes the newest") {
  CHECK(offered("release", J, kArticula).empty());
  CHECK(offered("release", "", kArticula) == J);
  CHECK(offered("beta", "", kArticula) == K_beta);
  CHECK(offered("dev", "", kArticula) == I);
  CHECK(offered("nightly", K, kArticula).empty());  // no such channel
}

TEST_CASE("a nightly's version sorts above the release before it, below the next, and each night above the last") {
  CHECK(nightly_version("v0.5.1", "202612130215", "1a2b3c4d5e6f") == "0.5.2-nightly.202612130215.g1a2b3c4");
  CHECK(nightly_version("0.5.1-beta.2", "202612130215", "abc") == "0.5.2-nightly.202612130215.gabc");
  CHECK(nightly_version("", "202612130215", "abcdef0") == "0.0.1-nightly.202612130215.gabcdef0");
  const std::vector<Release> nights = {
      {nightly_version("0.5.1", "202612120200", "fffffff"), "nightly", true},
      {nightly_version("0.5.1", "202612130200", "0000000"), "nightly", true},
  };
  CHECK(newest("dev", nights)->version == "0.5.2-nightly.202612130200.g0000000");
  CHECK(offered("dev", "0.5.1", nights) == "0.5.2-nightly.202612130200.g0000000");
  CHECK(offered("dev", "0.5.2", nights).empty());
}
