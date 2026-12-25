#include "paperboat/network.hpp"

#include <atomic>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <optional>
#include <thread>

namespace paperboat::network {
namespace {

using std::chrono::seconds;

std::atomic<bool> g_silent = false;  // a host said nothing to this command

// The host of a URL, or of git's own form (git@host:path); a path or a name as it is.
std::string host_of(const std::string& url) {
  const auto scheme = url.find("://");
  std::string host = scheme == std::string::npos ? url : url.substr(scheme + 3);
  host = host.substr(0, host.find('/'));
  host = host.substr(host.find('@') == std::string::npos ? 0 : host.find('@') + 1);
  host = host.substr(0, host.find(':'));
  return host.empty() ? url : host;
}

// Says once, after 5 seconds, that the command waits: past with_copy's answer, so a copy used after it is all that is said.
class SayWaiting {
 public:
  SayWaiting(const std::string& from, seconds limit)
      : thread_([this, line = "paperboat: waiting for " + host_of(from) + ", " + time_words(limit) + " at most\n"] {
          std::unique_lock lock(mutex_);
          if (!ended_.wait_for(lock, seconds(5), [this] { return done_; })) std::cerr << line << std::flush;
        }) {}
  ~SayWaiting() {
    {
      const std::lock_guard lock(mutex_);
      done_ = true;
    }
    ended_.notify_one();
    thread_.join();
  }
  SayWaiting(const SayWaiting&) = delete;
  SayWaiting& operator=(const SayWaiting&) = delete;

 private:
  std::mutex mutex_;
  std::condition_variable ended_;
  bool done_ = false;
  std::thread thread_;  // last: it reads the others
};

}  // namespace

Wait with_copy() { return {seconds(g_silent ? 2 : 4), seconds(15)}; }
Wait without_copy() { return {seconds(g_silent ? 2 : 10), seconds(30)}; }

std::string time_words(seconds t) {
  const bool minutes = t.count() >= 60 && t.count() % 60 == 0;
  const auto n = minutes ? t.count() / 60 : t.count();
  return std::to_string(n) + (minutes ? " minute" : " second") + (n == 1 ? "" : "s");
}

ProcessResult run(const std::vector<std::string>& args, std::chrono::milliseconds limit, const std::string& from, bool say,
                  const std::vector<std::pair<std::string, std::string>>& env, const std::string& input) {
  ProcessResult r;
  {
    std::optional<SayWaiting> waiting;
    if (say && limit > seconds(5)) waiting.emplace(from, std::chrono::ceil<seconds>(limit));
    r = ProcessRunner::run_sync(args, {}, env, limit, SIGKILL, input, /*forward_signals=*/true);
  }
  if (r.signal != 0) throw Interrupted{r.signal};
  if (r.timed_out) g_silent = true;
  return r;
}

ProcessResult curl(std::vector<std::string> args, const Wait& wait, const std::string& input) {
  const std::string url = args.empty() ? "" : args.back();
  std::vector<std::string> limits = {"curl", "--max-time", std::to_string(wait.whole.count())};
  if (wait.answer.count() > 0) {  // the connection, then any silence
    const std::string answer = std::to_string(wait.answer.count());
    limits.insert(limits.end(), {"--connect-timeout", answer, "--speed-limit", "1", "--speed-time", answer});
  }
  args.insert(args.begin(), limits.begin(), limits.end());
  // curl ends by itself and says why: it is ended here only when it doesn't, or when its --retry goes on past the time
  const auto r = run(args, wait.whole + wait.whole / 10 + seconds(1), url, wait.say, {}, input);
  if (r.exit_code == 28) g_silent = true;  // curl's "timed out"
  return r;
}

}  // namespace paperboat::network
