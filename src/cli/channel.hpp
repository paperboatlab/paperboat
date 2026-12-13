// What an update channel offers (the owner, 2026-12-13; hub note "Launcher self-update"): the one rule that
// `update --check`, `app list` and `app update` follow, for Paperboat and for every app. No network here: main.cpp
// gives it a repository's releases as GitHub lists them, so the rule is tested on its own (tests/channel_test.cpp).
//
// - release: the newest release (not a GitHub pre-release, and no - part in its version);
// - beta: the newest beta, a pre-release with a - part (0.5.1-beta.2) that is not a nightly;
// - dev: the newest nightly, the build of main an app's CI publishes each night as the pre-release tagged `nightly`
//   (its version `X.Y.Z-nightly.<yyyymmddhhmm>.g<commit>`, above the release before it). Paperboat has no nightly: on
//   dev it names main's newest commit instead (`update --check`).
// Each offers its newest only when it is newer than what is installed: a release K is never "updated" to K's beta.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace paperboat::channels {

// One release of a repository: its version (the tag without its `v`), its tag, and whether GitHub marks it a
// pre-release.
struct Release {
  std::string version;
  std::string tag;
  bool prerelease = false;
};

// A nightly build of main: tagged `nightly`, or a version with a `-nightly.` part. Never a beta.
bool is_nightly(const Release& r);

// Whether `r` is on `channel` (release, beta or dev): see above. An unknown channel has none.
bool on(std::string_view channel, const Release& r);

// The newest of `releases` on `channel`, if it has any.
std::optional<Release> newest(std::string_view channel, const std::vector<Release>& releases);

// What `channel` offers to replace `installed` (a version): its newest, when that is newer; nothing otherwise.
std::optional<Release> offer(std::string_view channel, std::string_view installed, const std::vector<Release>& releases);

// The version a nightly of main takes: the patch after `last` (the newest release, `0.5.1` or `v0.5.1`; none: 0.0.0),
// then `-nightly.<when>.g<commit>`, `when` as yyyymmddhhmm (UTC) and `commit` cut to 7: it sorts above `last`, below
// the next release, and each night above the last.
std::string nightly_version(std::string_view last, std::string_view when, std::string_view commit);

}  // namespace paperboat::channels
