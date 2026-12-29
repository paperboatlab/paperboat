#include "update.hpp"
#include "../lib/text_util.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace paperboat::update {

namespace {

std::vector<std::string> words(std::string_view s) {
  std::vector<std::string> out;
  std::istringstream in{std::string(s)};
  for (std::string w; in >> w;) out.push_back(w);
  return out;
}

bool has_part(const System& sys, std::string_view p) {
  for (const auto& x : sys.parts)
    if (x == p) return true;
  return false;
}

std::string deb_arch(const std::string& arch) { return arch == "x86_64" ? "amd64" : arch == "aarch64" ? "arm64"
                                                                                                      : arch; }

// The release's package of `part` for this system, or nullptr.
const Asset* package_of(const std::vector<Asset>& files, const System& sys, const std::string& part) {
  const std::string stem = "paperboat-" + part;
  for (const auto& f : files) {
    const std::string& n = f.name;
    if (!n.starts_with(stem) || n.size() <= stem.size() || (n[stem.size()] != '-' && n[stem.size()] != '_')) continue;
    if (sys.kind == "rpm" && n.ends_with("." + sys.arch + ".rpm")) return &f;
    if (sys.kind == "deb" && n.ends_with(".deb") && (n.ends_with("_" + deb_arch(sys.arch) + ".deb") || n.ends_with("." + deb_arch(sys.arch) + ".deb")))
      return &f;
  }
  return nullptr;
}

bool is_hex64(std::string_view s) {
  if (s.size() != 64) return false;
  for (const char c : s)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

using text::lower;

}  // namespace

System parse_system(std::string_view text) {
  auto w = words(text);
  System s;
  if (!w.empty()) s.kind = w[0];
  if (w.size() > 1) s.arch = w[1];
  for (std::size_t i = 2; i < w.size(); ++i) s.parts.push_back(w[i]);
  return s;
}

std::vector<Asset> choose(const std::vector<Asset>& files, const System& sys) {
  if (sys.kind.empty() || sys.parts.empty()) throw std::runtime_error("Paperboat isn't installed from a package here");
  std::vector<Asset> out;
  if (sys.kind == "pkg") {
    // one .pkg holds cli and devel, and the Launcher is the dmg's app; both are built for Apple silicon (macos-packages.yml's macos-arm)
    for (const auto& f : files)
      if (f.name.starts_with("paperboat-") && f.name.ends_with(".pkg")) {
        const bool for_this = sys.arch == "arm64" || f.name.find(sys.arch) != std::string::npos || f.name.find("universal") != std::string::npos;
        if (!for_this) throw std::runtime_error("the release's macOS package is for Apple silicon, not " + sys.arch);
        out.push_back(f);
        break;
      }
    if (out.empty()) throw std::runtime_error("the release has no macOS package");
    if (has_part(sys, "launcher")) {
      const auto dmg = std::ranges::find_if(files, [](const Asset& f) { return f.name.starts_with("paperboat-launcher-") && f.name.ends_with("-arm64.dmg"); });
      if (dmg == files.end()) throw std::runtime_error("the release has no dmg of paperboat-launcher");
      out.push_back(*dmg);
    }
    return out;
  }
  if (sys.kind != "rpm" && sys.kind != "deb") throw std::runtime_error("no packages of kind " + sys.kind);
  for (const std::string part : {"cli", "devel", "launcher"}) {
    if (!has_part(sys, part)) continue;
    const Asset* a = package_of(files, sys, part);
    if (!a) throw std::runtime_error("the release has no " + sys.kind + " of paperboat-" + part + " for " + sys.arch);
    out.push_back(*a);
  }
  if (out.empty()) throw std::runtime_error("none of Paperboat's packages is installed here");
  return out;
}

std::map<std::string, std::string> parse_sums(std::string_view text) {
  std::map<std::string, std::string> out;
  std::istringstream in{std::string(text)};
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto sp = line.find(' ');
    if (sp == std::string::npos) continue;
    std::string hex = lower(line.substr(0, sp));
    std::string name = line.substr(sp + 1);
    if (name.starts_with(' ') || name.starts_with('*')) name.erase(0, 1);  // "  name" (text) or " *name" (binary)
    if (is_hex64(hex) && !name.empty()) out[name] = std::move(hex);
  }
  return out;
}

std::string expected_sha256(const Asset& a, const std::map<std::string, std::string>& sums) {
  if (a.digest.starts_with("sha256:") && is_hex64(lower(a.digest.substr(7)))) return lower(a.digest.substr(7));
  const auto it = sums.find(a.name);
  return it == sums.end() ? "" : it->second;
}

// Run as root after the password prompt: $1 the pkg and $2 its SHA-256, then $3 the Launcher's dmg and $4 its SHA-256
// if it updates too (pb#116). Each is copied into root's own folder and checked there, since the user's cache could be
// changed while the prompt is open (neither is signed); the dmg's app replaces /Applications', the old one kept until
// the new is in. Once the pkg is in, a failure says "the Launcher's app was not updated" (exit 10): the CLI is new.
const char* const kMacInstall = R"sh(set -e
d=$(/usr/bin/mktemp -d) app=/Applications/paperboat-launcher.app
trap '/usr/bin/hdiutil detach -quiet "$d/mnt" 2>/dev/null || :; /bin/rm -rf "$d" "$app.new"' EXIT
take() {
  /bin/cp "$1" "$d/$3"
  [ "$(/usr/bin/shasum -a 256 "$d/$3" | /usr/bin/cut -d' ' -f1)" = "$2" ] || { echo "$1 changed after it was checked: nothing installed" >&2; exit 3; }
}
take "$1" "$2" p.pkg
[ $# -lt 3 ] || take "$3" "$4" l.dmg
/usr/sbin/installer -pkg "$d/p.pkg" -target /
[ $# -gt 2 ] || exit 0
launcher() { echo "the Launcher's app was not updated: $1" >&2; exit 10; }
/bin/mkdir "$d/mnt" && /usr/bin/hdiutil attach -nobrowse -readonly -noautoopen -mountpoint "$d/mnt" "$d/l.dmg" >/dev/null || launcher "its dmg didn't open"
/bin/rm -rf "$app.new" "$app.old"
/usr/bin/ditto "$d/mnt/paperboat-launcher.app" "$app.new" || launcher "it couldn't be copied"
[ ! -e "$app" ] || /bin/mv "$app" "$app.old" || launcher "the old one couldn't be moved aside"
/bin/mv "$app.new" "$app" || { [ ! -e "$app.old" ] || /bin/mv "$app.old" "$app"; launcher "the new one couldn't be moved in"; }
/bin/rm -rf "$app.old"
)sh";

// Run as root by pkexec: $1 dnf or apt-get, then each package and its SHA-256. As kMacInstall, each is copied into
// root's own folder and checked there (the user's cache could change while the prompt is open), and only the copies
// are installed. Never exit 126 or 127, pkexec's cancel (a missing dnf or apt-get would: it says so instead).
const char* const kLinuxInstall = R"sh(set -e
m=$1
command -v "$m" >/dev/null || { echo "no package manager found: $m isn't installed" >&2; exit 4; }
d=$(mktemp -d)
shift
trap 'rm -rf "$d"' EXIT
while [ $# -ge 2 ]; do
  c=$d/$(basename "$1")
  cp "$1" "$c"
  [ "$( (sha256sum "$c" || shasum -a 256 "$c") 2>/dev/null | cut -d' ' -f1)" = "$2" ] || { echo "$1 changed after it was checked: nothing installed" >&2; exit 3; }
  shift 2
done
"$m" install -y "$d"/*
)sh";

std::vector<std::string> install_argv(const System& sys, const std::vector<std::filesystem::path>& files, const std::vector<std::string>& sha256) {
  if (sha256.size() != files.size()) throw std::runtime_error("each file's SHA-256 is checked again as root");
  std::vector<std::string> argv;
  if (sys.kind == "rpm" || sys.kind == "deb") {
    // the script and the paths as arguments: nothing of them reaches the shell unquoted
    argv = {"pkexec", "/bin/sh", "-c", kLinuxInstall, "sh", sys.kind == "rpm" ? "dnf" : "apt-get"};
    for (std::size_t i = 0; i < files.size(); ++i) argv.push_back(std::filesystem::absolute(files[i]).string()), argv.push_back(sha256[i]);
    return argv;
  } else if (sys.kind == "pkg") {
    if (files.empty() || files.size() > 2) throw std::runtime_error("macOS installs one .pkg, and the Launcher's .dmg");
    // The pkg, then the dmg's app in place of the Launcher's, behind one password prompt. The script and the paths
    // are arguments of the AppleScript, each `quoted form of`: nothing of them reaches the shell unquoted.
    argv = {"osascript", "-e", "on run argv", "-e", "set c to \"/bin/sh -c \" & quoted form of (item 1 of argv) & \" sh\"", "-e",
            "repeat with a in rest of argv", "-e", "set c to c & \" \" & quoted form of (a as text)", "-e", "end repeat", "-e",
            "do shell script c with administrator privileges", "-e", "end run", kMacInstall};
    for (std::size_t i = 0; i < files.size(); ++i) argv.push_back(std::filesystem::absolute(files[i]).string()), argv.push_back(sha256[i]);
    return argv;
  }
  throw std::runtime_error("no installer for packages of kind " + sys.kind);
}

Outcome outcome(const System& sys, int exit_code, std::string_view err) {
  if (exit_code == 0) return Outcome::installed;
  if (sys.kind == "pkg")
    return err.find("-128") != std::string_view::npos                                 ? Outcome::cancelled
           : err.find("the Launcher's app was not updated") != std::string_view::npos ? Outcome::launcher_failed
                                                                                      : Outcome::failed;
  return exit_code == 126 || exit_code == 127 ? Outcome::cancelled : Outcome::failed;
}

}  // namespace paperboat::update
