// What an update channel offers (the owner, 2026-12-13; hub note "Launcher self-update"): the one rule that
// `update --check`, `app list` and `app update` follow, for Paperboat and for every app. No network here: main.cpp
// gives it a repository's releases as GitHub lists them, so the rule is tested on its own (tests/channel_test.cpp).
//
// - release: the newest release;
// - beta: the newest of beta and release;
// - dev: the newest of nightly, beta and release.
// A release has no - part in its version; a beta has one (0.5.1-beta.2) and is no nightly; a nightly is the build of
// main an app's CI publishes each night as the pre-release tagged `nightly` (its version
// `X.Y.Z-nightly.<yyyymmddhhmm>.g<commit>`, above the newest tag before it, even a beta or rc of X.Y.Z). The version alone decides, as in the
// Launcher's channel.ts: GitHub's pre-release flag doesn't (our release workflows set it from the - part anyway).
// Paperboat has no nightly: on dev it names main's newest commit instead (`update --check`).
// Each channel offers its newest only when it is newer than what is installed, so switching channels never moves anyone
// back, and a fresh install takes the same newest (owner, 2026-12-13, after QA).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace paperboat::channels {

// One release of a repository: its version (the tag without its `v`), its tag, and whether GitHub marks it a
// pre-release (kept for what the CLI prints; the rule reads the version).
struct Release {
  std::string version;
  std::string tag;
  bool prerelease = false;
};

// A nightly build of main: tagged `nightly`, or a version with a `-nightly.` part. Never a beta.
bool is_nightly(const Release& r);

// Which stream `r` is: "release", "beta" or "nightly".
std::string_view stream(const Release& r);

// Whether `channel` (release, beta or dev) takes `r`: release takes releases, beta betas and releases, dev all three.
// An unknown channel takes none.
bool on(std::string_view channel, const Release& r);

// The newest of `releases` on `channel`, if it has any: what installing takes.
std::optional<Release> newest(std::string_view channel, const std::vector<Release>& releases);

// What `channel` offers to replace `installed` (a version): its newest, when that is newer; nothing otherwise.
std::optional<Release> offer(std::string_view channel, std::string_view installed, const std::vector<Release>& releases);

// The version a nightly of main takes, numbered from `last`, the newest tag (a beta and rc included; `0.5.1` or
// `v0.5.1`; none: 0.0.0): the patch after it when it is a release; its own X.Y.Z when it is a pre-release X.Y.Z-...,
// so that it sorts above every beta and rc of X.Y.Z and dev follows main. Then `-nightly.<when>.g<commit>`, `when` as
// yyyymmddhhmm (UTC) and `commit` cut to 7: it sorts above `last`, below the next release, and each night above the
// last. The apps' nightly.yml does the same in shell.
std::string nightly_version(std::string_view last, std::string_view when, std::string_view commit);

}  // namespace paperboat::channels
