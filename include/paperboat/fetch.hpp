#pragma once

// Fetching an add-on's source (pb#254, pb#255): a git checkout at a tag or a pinned commit, with only the protocols that
// fetch, and a check that a checkout or a folder never links outside itself (a handler copying it would carry what the
// link points at). Nothing here knows a kind or an app.

#include "paperboat/network.hpp"
#include "paperboat/process.hpp"

#include <filesystem>
#include <stdexcept>
#include <string>

namespace paperboat {

// What every git failure says when git itself can't be run: said in place of git's own words (it has none), so a message
// ends in a reason and never claims the network is gone (QA of 0.7.0, P2).
inline constexpr const char* kGitMissing = "git is not installed, or is not on PATH (Paperboat uses it to fetch indexes and packages from repositories)";

// True when `r`, the result of running git, says git was not found rather than failed.
bool git_not_run(const ProcessResult& r);

struct FetchError : std::runtime_error {
  FetchError(const std::string& what, int code_) : std::runtime_error(what), code(code_) {}
  int code;  // 1: the fetch failed (network, a missing tag or commit); 2: refused (a bad tag, a moved tag, a link out)
};

// A checkout of `url` in `dir` (replaced), and its commit. `tag`: that tag, else the default branch. `pin`: the commit it
// must be; with a tag, the tag must still point at it (a moved tag is refused), without one that commit is checked out.
// `only`: the one folder of it that is needed: nothing else is in `dir`, nor downloaded where the server can leave it out
// (GitHub does); a folder that isn't there as one is looked for in a whole checkout.
// No ext:: helper, file:// only when `url` is one, no submodules, no credential prompt.
// `wait`: how long. With an `answer`, the host is asked for its newest commit first: one that says nothing is found by that.
std::string fetch_git(const std::string& url, const std::string& tag, const std::filesystem::path& dir, const std::string& pin = "", const std::string& only = "",
                      const network::Wait& wait = network::kInstall);

// The commit `tag` points at in `url` (an annotated tag's commit, not the tag object), asked of the remote without a
// checkout, with the same protocols as fetch_git. FetchError 1 when it can't be reached or has no such tag; 2 for a tag
// that isn't one. For a runtime that fetches a repository itself (Julia's Pkg.add(url, rev)): it is given this commit.
std::string tag_commit(const std::string& url, const std::string& tag);

// git's list of the tags of `url`, a line each (<commit>\trefs/tags/<tag>), as git gave it; not ok: stderr_text says why.
ProcessResult remote_tags(const std::string& url);

// Throws FetchError (2) when a link under `dir` resolves outside it; `what` names it ("folder", "repository").
void refuse_links_out(const std::filesystem::path& dir, const std::string& what);

}  // namespace paperboat
