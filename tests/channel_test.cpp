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

TEST_CASE("the owner's example: dev offers commit I, beta and release J (the newest of beta and release)") {
  CHECK(offered("dev", K, kArticula) == I);
  CHECK(offered("beta", K, kArticula) == J);  // K beta is older than K; J, the newest release, is newer
  CHECK(offered("release", K, kArticula) == J);
  // a fresh install takes the same pick
  CHECK(newest("release", kArticula)->version == J);
  CHECK(newest("beta", kArticula)->version == J);
  CHECK(newest("dev", kArticula)->version == I);
}

TEST_CASE("a year-old beta: beta takes the newest release, to install and to update to") {
  // julix today: its last beta is 0.1.0-beta.18, its newest release 0.4.1
  const std::vector<Release> julix = {
      {"0.4.1", "v0.4.1", false}, {"0.4.0", "v0.4.0", false}, {"0.1.0-beta.18", "v0.1.0-beta.18", true}, {"0.1.0-beta.17", "v0.1.0-beta.17", true}};
  CHECK(newest("beta", julix)->version == "0.4.1");
  CHECK(newest("dev", julix)->version == "0.4.1");  // no nightly yet: the newest of beta and release
  CHECK(offered("beta", "0.1.0-beta.18", julix) == "0.4.1");
  CHECK(offered("dev", "0.1.0-beta.18", julix) == "0.4.1");
  CHECK(offered("beta", "0.4.1", julix).empty());
}

TEST_CASE("beta offers its newest beta when it is newer than the newest release and what is installed") {
  CHECK(offered("beta", "0.5.0", {{K_beta, "v" + K_beta, true}, {"0.5.0", "v0.5.0", false}}) == K_beta);
  CHECK(offered("beta", K_beta, {{K_beta, "v" + K_beta, true}}).empty());
  CHECK(offered("beta", "0.5.1-beta.1", {{K_beta, "v" + K_beta, true}}) == K_beta);
  // a beta of the next version beats the release before it
  CHECK(newest("beta", {{"0.7.0-beta.1", "v0.7.0-beta.1", true}, {J, "v" + J, false}})->version == "0.7.0-beta.1");
}

TEST_CASE("a nightly is never a beta, though both are GitHub pre-releases") {
  CHECK(is_nightly({I, "nightly", true}));
  CHECK(is_nightly({I, "v" + I, true}));                 // told by its version as well as its tag
  CHECK(is_nightly({"0.6.1-beta.1", "nightly", true}));  // and by its tag
  CHECK_FALSE(is_nightly({K_beta, "v" + K_beta, true}));
  // a nightly newer than every beta is not what beta offers
  const std::vector<Release> only = {{I, "nightly", true}, {K_beta, "v" + K_beta, true}};
  CHECK(newest("beta", only)->version == K_beta);
  CHECK(offered("beta", "0.5.0", {{I, "nightly", true}}).empty());
  // nor is a nightly a release, even one GitHub doesn't mark as a pre-release
  CHECK(offered("release", "0.5.0", {{I, "nightly", false}}).empty());
}

TEST_CASE("the version decides, not GitHub's pre-release flag, as the Launcher's channel.ts") {
  CHECK(stream({K_beta, "v" + K_beta, false}) == "beta");  // a - part is a beta, flagged or not
  CHECK(stream({J, "v" + J, true}) == "release");           // none is a release, flagged or not
  CHECK(offered("release", "0.5.0", {{K_beta, "v" + K_beta, false}}).empty());
  CHECK(offered("beta", "0.5.0", {{K_beta, "v" + K_beta, false}}) == K_beta);
  CHECK(offered("release", "0.5.0", {{J, "v" + J, true}}) == J);
  CHECK(offered("release", "0.5.0", {{"0.6.0+build.1", "v0.6.0+build.1", false}}) == "0.6.0+build.1");
}

TEST_CASE("dev offers the newest of nightly, beta and release when it is newer") {
  CHECK(offered("dev", I, kArticula).empty());
  CHECK(offered("dev", "0.6.1", kArticula).empty());  // a release past the nightly: nothing older is offered
  CHECK(offered("dev", K, {{J, "v" + J, false}, {K_beta, "v" + K_beta, true}}) == J);
  CHECK(offered("dev", K, {{"0.7.0-beta.1", "v0.7.0-beta.1", true}, {I, "nightly", true}}) == "0.7.0-beta.1");
}

TEST_CASE("no channel moves anyone back") {
  for (const char* ch : {"release", "beta", "dev"})
    for (const auto& r : kArticula) {
      const auto o = offer(ch, r.version, kArticula);
      if (o) CHECK(o->version != r.version);
      CHECK(offered(ch, "9.0.0", kArticula).empty());
    }
  // a nightly installed, then release: nothing until a release newer than it
  CHECK(offered("release", I, kArticula).empty());
  CHECK(offered("beta", I, kArticula).empty());
}

TEST_CASE("release offers the newest release when it is newer; nothing installed takes the newest") {
  CHECK(offered("release", J, kArticula).empty());
  CHECK(offered("release", "", kArticula) == J);
  CHECK(offered("beta", "", kArticula) == J);
  CHECK(offered("dev", "", kArticula) == I);
  CHECK(offered("nightly", K, kArticula).empty());  // no such channel
}

TEST_CASE("a nightly's version sorts above the release before it, below the next, and each night above the last") {
  CHECK(nightly_version("v0.5.1", "202612130215", "1a2b3c4d5e6f") == "0.5.2-nightly.202612130215.g1a2b3c4");
  // numbered from the newest tag: a beta or rc of X.Y.Z gets X.Y.Z itself, so dev follows main
  CHECK(nightly_version("0.5.1-beta.2", "202612130215", "abc") == "0.5.1-nightly.202612130215.gabc");
  CHECK(nightly_version("v0.7.0-rc1+build.5", "202612130215", "abc") == "0.7.0-nightly.202612130215.gabc");
  CHECK(nightly_version("0.7.0+build.5", "202612130215", "abc") == "0.7.1-nightly.202612130215.gabc");
  CHECK(nightly_version("", "202612130215", "abcdef0") == "0.0.1-nightly.202612130215.gabcdef0");
  const std::vector<Release> nights = {
      {nightly_version("0.5.1", "202612120200", "fffffff"), "nightly", true},
      {nightly_version("0.5.1", "202612130200", "0000000"), "nightly", true},
  };
  CHECK(newest("dev", nights)->version == "0.5.2-nightly.202612130200.g0000000");
  CHECK(offered("dev", "0.5.1", nights) == "0.5.2-nightly.202612130200.g0000000");
  CHECK(offered("dev", "0.5.2", nights).empty());
}

TEST_CASE("dev follows main: a nightly built after a beta or rc of the next version is offered over it") {
  const std::string beta = "0.7.0-beta.1", rc = "0.7.0-rc1";
  // 0.6.0 is the newest release, 0.7.0-beta.1 the newest tag; the nightly built after it is numbered from the beta
  const auto night = nightly_version(beta, "202612140215", "abcdef0");
  CHECK(night == "0.7.0-nightly.202612140215.gabcdef0");
  const std::vector<Release> rels = {{"0.6.0", "v0.6.0", false}, {beta, "v" + beta, true}, {night, "nightly", true}};
  CHECK(newest("dev", rels)->version == night);
  CHECK(offered("dev", "0.6.0", rels) == night);
  CHECK(offered("dev", beta, rels) == night);  // a dev user on the beta moves to main
  CHECK(offered("dev", night, rels).empty());
  CHECK(offered("beta", "0.6.0", rels) == beta);  // beta never takes it
  // a newer nightly replaces it, even with a beta and an rc around
  const auto later = nightly_version(rc, "202612150215", "1234567");
  const std::vector<Release> more = {{"0.6.0", "v0.6.0", false}, {beta, "v" + beta, true}, {rc, "v" + rc, true}, {later, "nightly", true}};
  CHECK(offered("dev", night, more) == later);
  CHECK(offered("dev", rc, more) == later);  // an rc of 0.7.0 is below a nightly built after it
  // the release itself ends them: the nightly after it is the next patch
  const auto next = nightly_version("0.7.0", "202612160215", "7654321");
  CHECK(next == "0.7.1-nightly.202612160215.g7654321");
  CHECK(offered("dev", "0.7.0", {{"0.7.0", "v0.7.0", false}, {next, "nightly", true}}) == next);
  CHECK(offered("dev", later, {{"0.7.0", "v0.7.0", false}}) == "0.7.0");  // 0.7.0 is above its own nightlies
}
