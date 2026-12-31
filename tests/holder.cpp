// A stand-in for an app's server or a station host, for holds_test.cpp: it holds its entries in paperboatd's list
// (paperboat::session) and does what it reads on stdin, one line each, answering `ok` once paperboatd has it (`no` when
// none has answered in 5 s). Events paperboatd sends it are printed as `event <name>`. `holder <socket> [starts]`.
#include "paperboat/session/session.hpp"

#include <ctime>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>

#include <unistd.h>

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  std::mutex out;
  const auto say = [&](const std::string& line) {
    const std::lock_guard lock(out);
    std::cout << line << std::endl;
  };
  // With a third word it starts paperboatd itself, and says `event start` in place of doing so.
  std::function<void()> start;
  if (argc > 2) start = [&] { say("event start"); };
  paperboat::session::Holder holder({argv[1], start});
  holder.on_event([&](const nlohmann::json& event) { say("event " + event.value("event", "")); });
  say("tag " + holder.tag());
  for (std::string line; std::getline(std::cin, line);) {
    std::istringstream in(line);
    std::string word;
    in >> word;
    if (word == "session") {
      int port = 0;
      in >> port;
      holder.session({{"id", "app-" + std::to_string(port)}, {"app", "app"}, {"project", "/tmp"}, {"port", port}, {"url", ""}, {"log", ""}, {"started", std::time(nullptr)}});
    } else if (word == "windows") {
      int count = 0;
      in >> count;
      holder.windows(count);
    } else if (word == "station") {
      int port = 0;
      std::string state;
      in >> port >> state;
      holder.station({{"port", port}, {"name", "tiny"}, {"dir", "/tmp"}, {"state", state}});
    } else if (word == "drop") {
      int port = 0;
      in >> port;
      holder.drop_station(port);
    } else if (word == "restart") {  // in place, as a server does for a new toolkit: it says its tag again
      ::execv(argv[0], argv);
      return 1;
    } else if (word == "child") {  // in a session of its own, as a station and a scratchpad are
      const pid_t child = ::fork();
      if (child == 0) {
        ::setsid();
        ::close(0);
        ::close(1);
        ::execlp("sleep", "sleep", "600", static_cast<char*>(nullptr));
        ::_exit(127);
      }
      say("child " + std::to_string(child));
    }
    say(holder.said(std::chrono::seconds(5)) ? "ok" : "no");
  }
}
