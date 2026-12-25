#pragma once
// Where the pbr service goes (api.md 6): behind the routes' own checks of each path, a second wall round the whole
// process, which Linux's Landlock keeps. It is set once, when the service starts, and only ever narrows.
#include "service.hpp"

namespace paperboat::pbrd {

// The folders of this process, started on `socket`: the person's home, Paperboat's own folders, the places other disks
// are put, the temporary folders and the hubs Paperboat knows, read and written; the system's, only read.
Reach reach_of(const std::filesystem::path& socket);

struct Opening;
// What the threads that answer one lease reach (doors.hpp): the lease's own folders, as they were handed over, and the one
// its downloads are made in. Nothing of the computer's own: what they need of it is asked before (Service::prepare).
Reach reach_of(const Opening& lease);

}  // namespace paperboat::pbrd
