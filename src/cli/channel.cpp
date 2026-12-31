// What an update channel offers: channel.hpp says the rule.
#include "channel.hpp"

#include "paperboat/manifest.hpp"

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

}  // namespace paperboat::channels
