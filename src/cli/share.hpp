// `paperboat share` with the service (apps/share/src/service.ts): `--serve` runs it, `--open` shares a hub with it and
// `--stop` ends that. The user's systemd runs it (paperboat-share.service, which the packages ship), with lingering, so
// that it starts with the computer with nobody signed in; where there is no systemd of the user, it runs in the terminal
// that asked, and what that one serves is not kept for another time. Nothing here asks for root.
#pragma once

#include <filesystem>
#include <string>

namespace paperboat::share {

/** What the share server and what it starts need to know of this Paperboat, and where to look for each other. */
void set_environment();

/** Becomes the service: Node on the share server's `script`. Returns only when it can't run. */
void serve(const std::filesystem::path& script);

struct Asked {
  std::filesystem::path folder;
  std::string open;  // anywhere | tailscale
  bool json = false;
};
int share(const std::filesystem::path& script, const Asked& asked);

/** Stops sharing the hub in `folder`, or every hub when it is "". */
int stop(const std::string& folder, bool json);

}  // namespace paperboat::share
