#pragma once

// A runtime is data, not code: one runtime.toml says which image to run, how to start it in each mode,
// where the daemon mounts the project, dependencies, work and IPC folders, and what it may use. Adding a
// runtime is adding a file; nothing here knows a runtime by name.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace paperboat {

namespace fs = std::filesystem;

struct ManifestError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// A key a manifest has and this Paperboat doesn't know (a newer one's, or a typo) is passed over when it is opened or
// installed, and named by `app check` and `package check`. Not one that decides what may run or be reached, who signed
// it, where it comes from or what it needs: passing over that would drop a limit without a word, so the manifest is refused, as
// it is for a slip of such a key (`mouts`). A new key that limits something is given one of these words
// (src/lib/manifest.cpp), or its package says which Paperboat it needs (`paperboat = ">=…"`).
bool decides(std::string_view key);

// What a search finds something by, as its manifest says it: a sentence and other words for it. Plain text, shown and
// never run, and short: a word past these limits, or with a control character in it, doesn't count, and a sentence is
// cut. Nothing is refused for it; `odd` gets what a check says of it ("alias: …").
inline constexpr std::size_t kSentenceLength = 80, kAliases = 8, kAliasLength = 24;  // in characters
std::string sentence(const std::string& said, const std::string& key, std::vector<std::string>& odd);
std::vector<std::string> aliases(const std::vector<std::string>& said, const std::string& key, std::vector<std::string>& odd);

struct Limits {
  std::string memory;  // "4g"; "" = backend default
  double cpus = 0;     // 0 = no limit
  int pids = 0;        // 0 = backend default
};

// [packages]: how `paperboat package` adds, removes and lists a project's packages; a runtime without it has none.
// The command is `run` with {script} = start + the op's part + list, each with {name} and {version} filled in.
struct Packages {
  std::string kind;  // the add-on kind it installs for packages (pb#253): "julia-package"; "" = none. Data, never named in code
  std::string registry = "registry";  // what the Launcher calls where packages come from ("Julia's General registry")
  std::string source;                 // where that is, beside it
  std::string search;                 // the CLI's registry client for `package search|info` ("julia-general"); "": by name only
  std::string note;                   // said after each add
  std::vector<std::pair<std::string, std::string>> shelf;  // {name, note}: a few to start from
  bool writes_project = false;        // add and remove change the project's own files: it is writable for them
  // where one version of a package stands, under the runtime's HOME, for a runtime that keeps a folder per version:
  // "…/{name} {version}". HOME is the computer's own natively, and in the package volume in a container
  std::string folder;
  std::vector<std::string> run;
  // start, list, add, add_version (a version given), add_url (a URL given: allowed only with it), add_url_rev (a URL at a
  // commit, {version}: a package's git source, pb#260), remove, remove_version, restore_version (a version without the
  // pin add_version gives it, where the runtime pins: what `package doctor --fix` puts back that was asked for by name).
  // The user scope (pb#257): user_start, and user_<part> for any part it does differently. user_check: what switches a
  // user-scope script to a scratch copy, where the adds run first (the RFC's check, §7). user_change and user_change_end:
  // around each add and remove for the user, so that one killed half way changes nothing (Julia: on a copy, swapped in)
  std::map<std::string, std::string> scripts;
  // the file name endings `paperboat package make` turns into this kind's add-ons ([".jl"], paperboat#259); a runtime
  // that takes files installs them too: add_path, from a user-scope lease's read-only source folder ($PAPERBOAT_SOURCE)
  std::vector<std::string> make;
  // installs once for every folder too: through a user-scope lease, into the runtime's user volume
  bool user() const { return scripts.contains("user_start"); }
};

struct Manifest {
  std::string name, version, protocol;
  std::string label;    // its language as people write it ("OpenModelica" for omc), for a client to show; the name when it gives none
  std::string description;         // what it is for, in a sentence (sentence())
  std::vector<std::string> alias;  // other words for it, for a search ("jl")
  bool enabled = true;  // false: the catalog skips it (a runtime kept in the tree, not offered)
  std::vector<std::string> modes;  // station | session | exec (exec: the caller supplies the command)

  std::string image_ref;     // "ghcr.io/paperboatlab/paperboat-runtime-julia:1.11.6-r1"
  std::string image_digest;  // "sha256:<64 hex>": what runs; the tag is for humans
  std::vector<std::string> arch;
  // [image] cannot = { rootless_docker = "…" }: a program that refuses to run as root (pb#695). A rootless docker runs a
  // container as its root, so a session or a station isn't started there: this is said instead. Exec's command is the
  // caller's own, and runs.
  std::string cannot_rootless_docker;
  // Who must have signed the digest (cosign keyless): a certificate identity regexp, e.g. the
  // publishing workflow; "" = no signature expected (upstream images, pinned by digest only). Checked in CI
  // when the digest is pinned (scripts/check_runtime_signers.py) and kept for audit; never on a user's machine.
  std::string image_signer;
  std::string image_issuer = "https://token.actions.githubusercontent.com";

  // mode -> argv inside the image; {ipc} {project} {deps} {work} {lib} {lease} are filled in at start
  std::map<std::string, std::vector<std::string>> entry;
  // project | deps | shared_deps | user | work | ipc | lib -> path inside the container (user: the runtime's user
  // volume, read-only, pb#257). lib: the runtime library shipped
  // beside the manifest (<manifest folder>/lib), mounted read-only
  std::map<std::string, std::string> mounts;
  // [mounts] only = ["project", "work"]: the host folders a lease gets, and no other (no package volumes, ipc or lib:
  // the build image's, pb#300); empty = every one it has
  std::vector<std::string> mounts_only;
  bool mounts_allow(const std::string& mount) const { return mounts_only.empty() || std::ranges::find(mounts_only, mount) != mounts_only.end(); }
  std::vector<std::pair<std::string, std::string>> env;
  Limits limits;
  // [deps] shared = true: every project's leases share one package volume per runtime version (a Julia depot,
  // as ~/.julia is), each project keeping its own environment in its folder; otherwise one volume each.
  bool deps_shared = false;
  // [deps] per_system = ["venv"]: folders in a package volume that hold programs built for one system (a Python venv:
  // its interpreter's links, its compiled wheels). A container on a host of another system (a Mac, paperboat#1) gets
  // `<name>-linux` mounted in their place, so the host's own stays as it is for its native sessions.
  std::vector<std::string> deps_per_system;
  std::vector<std::string> transports, granularities;

  // [precompile] run: what builds the runtime library's compiled image in a package volume ({lib}, the library's folder),
  // in the image and natively alike. It ends with 0 only when the image it left there loads. paperboatd runs it as a
  // lease of its own once a session or a station asks for it (paperboat#661). Empty: the runtime has no such image.
  std::vector<std::string> precompile;

  // The native backend's recipe: a tool on PATH ("julia"), and argv per mode ({runtime} = this file's folder)
  std::string native_requires;
  std::map<std::string, std::vector<std::string>> native_entry;
  // [env] variables the native backend leaves to the host (beside HOME, USER, PATH): their values name the container's
  // folders, and natively the program's own default is right (omc's library path, pb#257)
  std::vector<std::string> native_host_env;
  // What to say on a system where the program can't be installed, instead of "install <name> <version>": by system
  // ("macos", "linux", "windows"), from [native] cannot ({ macos = "OpenModelica has no Mac release to install: install podman …" })
  std::map<std::string, std::string> native_cannot;

  std::optional<Packages> packages;

  // [toolkits] (the build image's, pb#392): the optional toolkits its WebAssembly SDK carries for a station's module,
  // as the image's build wrote them: name -> {version, sources (the hash of what builds it), needs}
  struct Toolkit {
    std::string version, sources;
    std::vector<std::string> needs;
  };
  std::map<std::string, Toolkit> toolkits;

  std::chrono::seconds hello_timeout{30};
  // [cancel] keep: the runtime's own processes, by name, that runtime.cancel never stops though they work in the work
  // folder (omc, behind serve.pl: the session and what it loaded)
  std::vector<std::string> cancel_keep;
  fs::path source;  // the file it was read from
  std::vector<std::string> unknown;  // the keys passed over (decides())
  std::vector<std::string> odd;      // what doesn't count of its sentence and words, and why

  std::string id() const { return name + "@" + version; }
  // What a container backend runs: ref@digest when pinned, else the ref (refused unless allowed).
  std::string image() const;
  bool pinned() const { return !image_digest.empty(); }
  bool has_mode(std::string_view mode) const;
  fs::path lib_dir() const { return source.parent_path() / "lib"; }  // may not exist
};

// What `paperboat package <op>` (add, remove, list) runs for `name` (a URL when `url`; a folder's files when `path`,
// add_path with {name} and {version}: the lease's source folder, paperboat#259) and the policy it needs:
// the network for an add only, the project writable for add and remove where writes_project. `user`: in the user scope
// (pb#257), user_start then each part's user_ form where there is one, a change between user_change and user_change_end;
// no project is written. "mend": those two alone, which takes out what a killed change of an older Paperboat left half in.
std::pair<std::vector<std::string>, nlohmann::json> package_command(const Packages& pk, const std::string& op, const std::string& name,
                                                                    const std::string& version, bool url, bool user = false,
                                                                    bool path = false);

// The check before adds for every folder (pb#257): user_start + user_check + each add's part (user_ form where given)
// + user_check_end (which may print `CONFLICT <why>` lines for the CLI to say), on a scratch copy, changing nothing; {name, version, url} each. None when the runtime has no user_check.
struct PackageAdd {
  std::string name, version;
  bool url = false;
};
std::optional<std::pair<std::vector<std::string>, nlohmann::json>> check_command(const Packages& pk, const std::vector<PackageAdd>& adds);

// Parse a runtime.toml. Every error names the file and the key.
Manifest parse_manifest(std::string_view toml, const fs::path& source = "<memory>");
Manifest load_manifest(const fs::path& file);

nlohmann::json to_json(const Manifest& m);

// "1.11.6" vs "1.11": numeric, component by component; a missing component sorts first. Then what follows
// the -, as semver: 0.1.0-beta.2 < 0.1.0-beta.10 < 0.1.0.
int compare_versions(std::string_view a, std::string_view b);
// "1.11" matches "1.11", "1.11.6", "1.11.6-r2"; "" matches everything.
bool version_matches(std::string_view want, std::string_view have);

// Replace {key} in each argument from vars; unknown keys stay as written.
std::vector<std::string> expand(const std::vector<std::string>& argv, const std::map<std::string, std::string>& vars);

}  // namespace paperboat
