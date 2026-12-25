#pragma once
// The finished files the service deletes (api.md 2.3): automatic files past the kind's number, and an app's kept runs
// past the number the app keeps. It follows no link, and a file it cannot delete stays for the next time.
#include "service.hpp"

#include <functional>

namespace paperboat::pbrd {

// Told of each file just before it goes, by its path beneath the folder's root.
using Going = std::function<void(const std::string& path)>;

// After the automatic file `made` (a path beneath the root) finished: of the automatic results files in its folder that
// have its app and its primary source, the oldest past the kind's `retention` go, `made` never. A file a person chose to
// keep, or that says nothing of it, is not looked at further; one that carries an edit mark is passed over and is not
// among those counted.
void retain_auto(const Root& root, const std::string& made, const Limits& limits, const Going& going);

// Of the runs in a folder of the spool `dir` (`group`, with its /, or none), finished or stopped, all but the `keep`
// newest go: `made` (its path) is one of those kept, a run `writing` answers true for, by its folder, is neither counted
// nor touched, and one that a program holds (api.md 2.3) stays until it is let go.
void retain_runs(const std::filesystem::path& dir, const std::string& group, std::size_t keep, const std::string& made,
                 const std::function<bool(const std::filesystem::path&)>& writing, const Going& going);

}  // namespace paperboat::pbrd
