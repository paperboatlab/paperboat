// `paperboat share` with the service (apps/share/src/service.ts): it asks what it isn't told (the hub, and who may reach
// it), shares the hub with the service and prints a host link; typed again, it says who is in and prints a new one.
// `--serve` runs the service and `--stop` ends sharing. The user's systemd runs it (paperboat-share.service, which the
// packages ship), with lingering, so that it starts with the computer with nobody signed in; where there is no systemd of
// the user, it runs in the terminal that asked, and what that one serves is not kept for another time. Nothing here asks
// for root.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace paperboat::share {

/** What the share server and what it starts need to know of this Paperboat, and where to look for each other. */
void set_environment();

/** Becomes the service: Node on the share server's `script`. Returns only when it can't run. */
void serve(const std::filesystem::path& script);

/** Becomes `share <hub folder> --run-code`: the share of this terminal, with its developer code. What the apps print goes
 *  into share.log beside the sockets. Returns only when it can't run. */
void share_folder(const std::filesystem::path& script, const std::filesystem::path& folder);

/** Said by a share that is started as root (effective user 0), before anything is shared: on standard output where it
 *  asks on a terminal, so that it is read before the answers, else on standard error. Nothing for anybody else. */
void warn_as_root(bool terminal);

// what the command line said; the rest is asked
struct Asked {
  std::optional<std::filesystem::path> folder;  // `share <hub folder>`
  std::optional<std::string> name, open;        // --name, --open anywhere|tailscale|network
  bool json = false;
};
int share(const std::filesystem::path& script, const Asked& asked);

/** Stops sharing the hub in `folder`, or every hub when it is "". */
int stop(const std::string& folder, bool json);

// A share that runs goes on with what it started with, however new the files are by now. The package's script has a
// user's service start again (cmake/cli-posttrans.sh); what is left is said.

/** On standard error, where a share of this user's runs another version than this: one sentence for the service's, one
 *  for a terminal's (`unit` false: the service's is left unsaid, for a command that starts it again itself). */
void say_old(const std::filesystem::path& script, bool unit = true);

/** After an app the share serves (`apps`, as said) became another version: its servers run, or are loaded, so the
 *  user's service starts again, and a terminal's share is said. */
void apps_updated(const std::filesystem::path& script, const std::string& apps);

/** The shared hubs with others in them now, by name, and how many: who a restart of the service interrupts. None where
 *  the share runs in a terminal, which isn't restarted. */
std::vector<std::pair<std::string, int>> people_here();

}  // namespace paperboat::share
