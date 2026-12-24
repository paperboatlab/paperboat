#pragma once

// How long Paperboat waits for the network, in one place: every git, curl and gh it runs takes its limit from here and is
// run from here, so a server that takes the connection and says nothing ends in seconds, with the reason, and Ctrl C ends
// the program with the command (paperboat#981). For a command line, never a server's threads (run_sync's forward_signals).

#include "paperboat/process.hpp"

#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace paperboat::network {

// `answer`: how long for the first word of the host, and for any silence after it; 0: only `whole` counts.
// `whole`: how long for all of it. `say`: a wait of more than 5 seconds is said on stderr.
struct Wait {
  std::chrono::seconds answer{0}, whole{0};
  bool say = true;
};

// A copy is here and is used when nothing comes. An answer takes half a second; in 4 seconds a connection whose packets are
// lost has been tried three times. What does come has 15 seconds, so a slow line still brings what is new.
Wait with_copy();
// Nothing is here to show: 10 seconds for an answer, as long as a person waits before they take it for stuck; 30 for all.
Wait without_copy();
// Both ask a host for 2 seconds only once one has said nothing to this command: several silent ones are one wait, not many.

// The network itself is what was asked for (index add, index update): a silent host ends it as soon, a slow one does not.
inline constexpr Wait kAsked{std::chrono::seconds(10), std::chrono::minutes(10)};
// An install, which has nothing to fall back on: a repository or an archive, its tags, an app's download, its checksums.
inline constexpr Wait kInstall{std::chrono::seconds(0), std::chrono::minutes(10)};
inline constexpr Wait kInstallTags{std::chrono::seconds(0), std::chrono::minutes(2)};
inline constexpr Wait kInstallSums{std::chrono::seconds(0), std::chrono::minutes(1)};
inline constexpr Wait kDownload{std::chrono::seconds(0), std::chrono::minutes(30), false};  // it says how far it is itself
// gh's token is in this computer's own store, which can ask for its password: not waited for.
inline constexpr Wait kToken{std::chrono::seconds(0), std::chrono::seconds(5), false};

// Thrown by what is below when this process got a SIGINT or a SIGTERM: the program it ran is ended, and what unwinds takes
// its folders away. No std::exception, so nothing takes it for a network that failed; main ends as the signal would have.
struct Interrupted {
  int signal = 0;
  bool unanswered = false;  // the host had said nothing yet, for a second or more (fetch_git)
};

// `args` for at most `limit`, `from` the URL or the name it waits for.
ProcessResult run(const std::vector<std::string>& args, std::chrono::milliseconds limit, const std::string& from, bool say = true,
                  const std::vector<std::pair<std::string, std::string>>& env = {}, const std::string& input = {});

// curl with these arguments, the last its URL, and `wait`'s limits.
ProcessResult curl(std::vector<std::string> args, const Wait& wait, const std::string& input = {});

// "4 seconds", "10 minutes"
std::string time_words(std::chrono::seconds t);

}  // namespace paperboat::network
