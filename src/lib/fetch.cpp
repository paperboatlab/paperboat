#include "paperboat/fetch.hpp"

#include "paperboat/process.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <regex>
#include <sstream>
#include <vector>

namespace paperboat {

namespace fs = std::filesystem;

bool git_not_run(const ProcessResult& r) {
  // exec failed: the child's 127 (or no child at all), and nothing on stderr to say why (QA of 0.7.0, P2)
  return !r.ok() && !r.timed_out && (r.exit_code == 127 || r.exit_code < 0) && r.stderr_text.empty();
}

namespace {

ProcessResult git(std::vector<std::string> args, const std::string& url, std::chrono::seconds limit, bool say = true) {
  const bool asks = std::ranges::find(args, "ls-remote") != args.end();
  args.insert(args.begin(), {"git", "-c", "protocol.ext.allow=never", "-c", std::string("protocol.file.allow=") + (url.starts_with("file://") ? "always" : "never"),
                             "-c", "advice.detachedHead=false"});
  std::vector<std::pair<std::string, std::string>> env = {{"GIT_TERMINAL_PROMPT", "0"}};
  // ls-remote reads the settings of the repository of the folder it is run in (a hub's, say): none is given to it. A clone and
  // the commands on it (-C) don't
  if (asks) env.emplace_back("GIT_DIR", "/dev/null");
  auto r = network::run(args, limit, url, say, env);
  if (git_not_run(r)) r.stderr_text = kGitMissing;
  if (r.timed_out) r.stderr_text = (asks ? "no answer in " : "not finished in ") + network::time_words(limit) + " (is the network up?)";
  return r;
}

// git's error output inside a message: its lines trimmed and joined with "; ", so a message never ends in a line
// break (QA N14: index update's closing ")" fell on a line of its own)
std::string said(const std::string& out) {
  std::string joined;
  std::istringstream in(out);
  for (std::string line; std::getline(in, line);) {
    line.erase(0, line.find_first_not_of(" \t\r") == std::string::npos ? line.size() : line.find_first_not_of(" \t\r"));
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
    if (!line.empty()) joined += (joined.empty() ? "" : "; ") + line;
  }
  return joined;
}

const std::regex kTag(R"([A-Za-z0-9][A-Za-z0-9._/-]*)"), kCommit(R"([0-9a-f]{40})");

// The folder `only` of `url` in `dir`, at the tag or the pinned commit: that one commit, and of its files those in the folder.
// False when there is no such folder that way: an older Git, a server that gives no commit by its id, a link in its place.
bool fetch_folder(const std::string& url, const std::string& tag, const fs::path& dir, const std::string& pin, const std::string& only) {
  const std::string at = dir.string();
  std::string pattern = "/";
  for (const char c : only) pattern += std::string("*?[\\").find(c) == std::string::npos ? std::string(1, c) : std::string("\\") + c;
  if (!git({"init", "--quiet", "--", at}, url, std::chrono::seconds(30)).ok()) return false;
  std::error_code ec;
  fs::create_directories(dir / ".git" / "info", ec);
  std::ofstream(dir / ".git" / "info" / "sparse-checkout") << pattern << "\n";
  for (const auto& step : std::vector<std::vector<std::string>>{
           {"config", "core.sparseCheckout", "true"},
           {"remote", "add", "origin", url},
           {"fetch", "--quiet", "--no-tags", "--no-recurse-submodules", "--depth", "1", "--filter=blob:none", "origin", tag.empty() ? pin : "refs/tags/" + tag},
           {"checkout", "--quiet", "--detach", "FETCH_HEAD"}}) {
    std::vector<std::string> args = {"-C", at};
    args.insert(args.end(), step.begin(), step.end());
    const auto r = git(args, url, network::kInstall.whole);
    if (r.timed_out) throw FetchError("could not fetch " + url + ": " + r.stderr_text, 1);  // the whole of it would take no less
    if (!r.ok()) return false;
  }
  return fs::is_directory(fs::symlink_status(dir / only, ec));
}

}  // namespace

std::string fetch_git(const std::string& url, const std::string& tag, const fs::path& dir, const std::string& pin, const std::string& only,
                      const network::Wait& wait) {
  if (!tag.empty() && !std::regex_match(tag, kTag)) throw FetchError("which tag? '" + tag + "' isn't one", 2);
  if (!pin.empty() && !std::regex_match(pin, kCommit)) throw FetchError("'" + pin + "' isn't a full commit", 2);
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir.parent_path());
  std::chrono::seconds left = wait.whole;
  std::vector<std::string> silence;  // what git takes for one once the host answers (http only: `whole` ends the others)
  if (wait.answer.count() > 0) {
    const auto began = std::chrono::steady_clock::now();
    const auto taken = [&] { return std::chrono::steady_clock::now() - began; };
    try {
      if (const auto r = git({"ls-remote", "--", url, "HEAD"}, url, wait.answer, wait.say); !r.ok())
        throw FetchError("could not fetch " + url + ": " + said(r.stderr_text), 1);
    } catch (network::Interrupted& i) {
      i.unanswered = taken() >= std::chrono::seconds(1);
      throw;
    }
    left -= std::chrono::duration_cast<std::chrono::seconds>(taken());
    silence = {"-c", "http.lowSpeedLimit=1", "-c", "http.lowSpeedTime=" + std::to_string(wait.answer.count())};
  }
  if (only.empty() || (tag.empty() && pin.empty()) || !fetch_folder(url, tag, dir, pin, only)) {
    fs::remove_all(dir, ec);
    // a pin with no tag: the whole history, then that commit; else one commit deep
    std::vector<std::string> clone = {"clone", "--quiet", "--no-recurse-submodules"};
    if (pin.empty() || !tag.empty()) clone.insert(clone.end(), {"--depth", "1"});
    else clone.push_back("--no-checkout");
    if (!tag.empty()) clone.insert(clone.end(), {"--branch", tag});
    clone.insert(clone.end(), {"--", url, dir.string()});
    clone.insert(clone.begin(), silence.begin(), silence.end());
    if (const auto r = git(clone, url, left, wait.say); !r.ok())
      throw FetchError("could not fetch " + url + (tag.empty() ? "" : " at " + tag) + ": " + said(r.stderr_text), 1);
    if (!pin.empty() && tag.empty())
      if (const auto r = git({"-C", dir.string(), "checkout", "--quiet", pin, "--"}, url, std::chrono::minutes(2)); !r.ok())
        throw FetchError(url + " has no commit " + pin + ": " + said(r.stderr_text), 1);
  }
  const auto head = git({"-C", dir.string(), "rev-parse", "HEAD"}, url, std::chrono::seconds(30));
  if (!head.ok()) throw FetchError("could not read the commit of " + url + ": " + said(head.stderr_text), 1);
  std::string commit = head.stdout_text;
  while (!commit.empty() && (commit.back() == '\n' || commit.back() == '\r' || commit.back() == ' ')) commit.pop_back();
  if (!pin.empty() && commit != pin)
    throw FetchError(url + ": " + tag + " is " + commit.substr(0, 12) + " now, but the package pins " + pin.substr(0, 12) +
                         ": the tag has moved, so nothing was installed",
                     2);
  return commit;
}

std::string tag_commit(const std::string& url, const std::string& tag) {
  if (!std::regex_match(tag, kTag)) throw FetchError("which tag? '" + tag + "' isn't one", 2);
  const std::string ref = "refs/tags/" + tag;
  const auto r = git({"ls-remote", "--tags", "--", url, ref, ref + "^{}"}, url, network::kInstallTags.whole);
  if (!r.ok()) {  // git's own last line says why (no such host, not found, refused): one line, not its whole output
    std::string why = r.stderr_text;
    while (!why.empty() && (why.back() == '\n' || why.back() == '\r' || why.back() == ' ')) why.pop_back();
    why = why.substr(why.find_last_of('\n') == std::string::npos ? 0 : why.find_last_of('\n') + 1);
    throw FetchError("could not reach " + url + " to find its tag " + tag + (why.empty() ? "" : ": " + why), 1);
  }
  std::string light, peeled;  // a light tag is its commit; an annotated one's commit is the ^{} line
  std::istringstream in(r.stdout_text);
  for (std::string line; std::getline(in, line);) {
    const auto tab = line.find('\t');
    if (tab == std::string::npos || !std::regex_match(line.substr(0, tab), kCommit)) continue;
    std::string name = line.substr(tab + 1);
    while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
    if (name == ref) light = line.substr(0, tab);
    else if (name == ref + "^{}") peeled = line.substr(0, tab);
  }
  if (!peeled.empty()) return peeled;
  if (!light.empty()) return light;
  // a short commit reads as a tag (`…@<commit>`): say what a commit needs
  static const std::regex kShort(R"([0-9a-f]{7,39})");
  throw FetchError(url + " has no tag " + tag + (std::regex_match(tag, kShort) ? " (a commit needs all 40 characters)" : ""), 1);
}

ProcessResult remote_tags(const std::string& url) { return git({"ls-remote", "--tags", "--refs", "--", url}, url, network::kInstallTags.whole); }

void refuse_links_out(const fs::path& dir, const std::string& what) {
  const fs::path root = fs::canonical(dir);
  for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {  // never into a link
    if (!it->is_symlink()) continue;
    std::error_code ec;
    const fs::path link = fs::read_symlink(it->path());
    const fs::path to = fs::weakly_canonical(it->path().parent_path() / link, ec);
    const fs::path rel = to.lexically_relative(root);
    if (ec || rel.empty() || *rel.begin() == "..")
      throw FetchError("the " + what + " links outside itself (" + it->path().lexically_relative(root).string() + " → " + link.string() +
                           "), so nothing was installed",
                       2);
  }
}

}  // namespace paperboat
