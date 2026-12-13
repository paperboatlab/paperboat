// What an update channel offers: channel.hpp says the rule.
#include "channel.hpp"

#include "paperboat/manifest.hpp"

#include <charconv>

namespace paperboat::channels {

bool is_nightly(const Release& r) { return r.tag == "nightly" || r.version.find("-nightly.") != std::string::npos; }

namespace {

// A version with a - part (0.5.1-beta.2), as channel.ts tells a pre-release: a + part (build metadata) doesn't count.
bool pre_version(std::string_view v) { return v.find('-') < v.find('+'); }

}  // namespace

std::string_view stream(const Release& r) { return is_nightly(r) ? "nightly" : pre_version(r.version) ? "beta"
                                                                                                      : "release"; }

bool on(std::string_view channel, const Release& r) {
  const auto s = stream(r);
  if (channel == "release") return s == "release";
  if (channel == "beta") return s != "nightly";
  return channel == "dev";
}

std::optional<Release> newest(std::string_view channel, const std::vector<Release>& releases) {
  std::optional<Release> best;
  for (const auto& r : releases)
    if (on(channel, r) && (!best || compare_versions(r.version, best->version) > 0)) best = r;
  return best;
}

std::optional<Release> offer(std::string_view channel, std::string_view installed, const std::vector<Release>& releases) {
  auto best = newest(channel, releases);
  if (best && !installed.empty() && compare_versions(best->version, installed) <= 0) return std::nullopt;
  return best;
}

std::string nightly_version(std::string_view last, std::string_view when, std::string_view commit) {
  if (last.starts_with('v')) last.remove_prefix(1);
  last = last.substr(0, last.find('+'));
  const bool pre = last.find('-') != std::string_view::npos;  // a beta or rc of X.Y.Z: the nightly is X.Y.Z's, not the next patch
  last = last.substr(0, last.find('-'));
  int part[3] = {0, 0, 0};
  for (int i = 0; i < 3 && !last.empty(); ++i) {
    const auto dot = last.find('.');
    const std::string_view s = last.substr(0, dot);
    std::from_chars(s.data(), s.data() + s.size(), part[i]);
    last = dot == std::string_view::npos ? std::string_view{} : last.substr(dot + 1);
  }
  return std::to_string(part[0]) + "." + std::to_string(part[1]) + "." + std::to_string(part[2] + (pre ? 0 : 1)) + "-nightly." + std::string(when) + ".g" +
         std::string(commit.substr(0, 7));
}

}  // namespace paperboat::channels
