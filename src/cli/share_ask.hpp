#pragma once

// What `paperboat share` shows on a terminal: its two questions, and what turns while something runs.

#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>

namespace paperboat::share {

struct Answers {
  std::string name, open;  // the hub's name; anywhere, tailscale or network
};

/** What is asked, and what is known before. A part that is given is shown, not asked. */
struct Questions {
  std::optional<std::string> name, open;
  std::string proposed;  // in grey in an empty Hub field: Tab or Enter takes it
  std::function<std::string(const std::string&)> folder;  // the folder a name stands for, as it is shown
};

/** Asks on the terminal; nothing when the person gave up (Ctrl C). */
std::optional<Answers> ask(const Questions& questions);

/** The words for who may reach a hub. */
std::string open_words(const std::string& open);

/** Whether `open` is one of the ways a hub may be reached. */
bool is_way(const std::string& open);

/** `text` behind a turning mark until this goes; `shown` false draws nothing (no terminal, --json). */
class Turning {
 public:
  Turning(std::string text, bool shown);
  ~Turning();
  Turning(const Turning&) = delete;
  Turning& operator=(const Turning&) = delete;

 private:
  std::atomic<bool> done_ = false;
  std::thread drawing_;
};

}  // namespace paperboat::share
