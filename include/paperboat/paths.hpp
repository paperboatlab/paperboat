#pragma once

#include <filesystem>
#include <string>

namespace paperboat::paths {

namespace fs = std::filesystem;

fs::path home();            // $PAPERBOAT_HOME, else $XDG_DATA_HOME/paperboat, else ~/.local/share/paperboat
fs::path runtime_dir();     // $PAPERBOAT_RUNTIME_DIR, else $XDG_RUNTIME_DIR/paperboat, else <tmp>/paperboat-<uid>
fs::path control_socket();  // runtime_dir()/control.sock
// Where the daemon on `socket` keeps its leases' sockets: <socket>.ipc, or where a lease's socket wouldn't fit sun_path
// there (on macOS $TMPDIR alone is 49 characters, pb#561) a short folder of this user's, /tmp/paperboat-<uid>/<hash>.ipc,
// one per socket. Clients read a lease's folder from the lease, never from this.
fs::path ipc_dir(const fs::path& socket);
fs::path exe_dir();         // the folder of the running binary
std::string boot_id();      // this boot's id ("" where the OS has none)
// The first link on the way from `folder` to `rel` in it that leads out of `folder`, or to nothing: its path from
// `folder`; empty when there is none. The folder itself may be reached through a link. For a station's folder, which may
// have come with a hub.
fs::path link_out(const fs::path& folder, const fs::path& rel);
// Adds to PATH the folders where programs it runs are put, after what PATH has: on macOS Homebrew's, /usr/local/bin
// (Node.js's pkg), Podman's and Docker Desktop's, since an app opened from the Finder or the Dock has launchd's PATH
// (/usr/bin:/bin:/usr/sbin:/sbin), pb#118 and QA of 0.6.0, NB5. paperboatd and the CLI call it first; elsewhere it
// adds none. `overridable` (the CLI's): $PAPERBOAT_TOOL_DIRS (a PATH-style list, empty for none) replaces them, for the
// tests; paperboatd always adds them, as before, whatever started it.
void add_tool_dirs(bool overridable = false);

}  // namespace paperboat::paths
