#include "share_ask.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

#include <termios.h>
#include <unistd.h>

#include "said.hpp"

namespace paperboat::share {
namespace {

const std::array<std::pair<const char*, const char*>, 3> kOpen{{{"anywhere", "people you invite, from anywhere"},
                                                                {"tailscale", "people in your Tailscale network"},
                                                                {"network", "people you invite, on this network only"}}};
constexpr std::size_t kLongest = 60;  // a hub's name, in characters: its line stays one line

bool colours() {
  const char* no = std::getenv("NO_COLOR");
  const char* term = std::getenv("TERM");
  return !(no && *no) && !(term && std::string_view(term) == "dumb");
}

std::string dim(const std::string& text) { return colours() ? "\x1b[2m" + text + "\x1b[22m" : text; }

// the characters of UTF-8 text, as a terminal counts them (near enough: a wide one counts as one)
std::size_t width(const std::string& text) {
  std::size_t n = 0;
  for (const char c : text) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
  return n;
}

volatile std::sig_atomic_t g_ended = 0;

/** The terminal gives each key as it is typed, and echoes none, until this goes. */
class Keys {
 public:
  Keys() {
    ::tcgetattr(0, &was_);
    termios now = was_;
    now.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG | IEXTEN);
    now.c_cc[VMIN] = 1;
    now.c_cc[VTIME] = 0;
    ::tcsetattr(0, TCSAFLUSH, &now);
    struct sigaction end{};
    end.sa_handler = [](int signal) { g_ended = signal; };  // no SA_RESTART: the read returns
    sigemptyset(&end.sa_mask);
    ::sigaction(SIGTERM, &end, &term_);
    ::sigaction(SIGHUP, &end, &hup_);
  }
  ~Keys() {
    std::cout << "\x1b[?25h" << std::flush;
    ::tcsetattr(0, TCSAFLUSH, &was_);
    ::sigaction(SIGTERM, &term_, nullptr);
    ::sigaction(SIGHUP, &hup_, nullptr);
    if (g_ended) ::raise(static_cast<int>(g_ended));  // the terminal is as it was: now it may end
  }
  /** What was typed; empty once the terminal is gone or this is told to end. */
  std::string read() const {
    std::array<char, 64> buffer{};
    const auto n = ::read(0, buffer.data(), buffer.size());
    return n > 0 ? std::string(buffer.data(), static_cast<std::size_t>(n)) : std::string();
  }

 private:
  termios was_{};
  struct sigaction term_{}, hup_{};
};

struct Form {
  const Questions& asked;
  std::string name;
  std::size_t open = 0;
  bool at_open = false;
  std::size_t line = 0, lines = 0;  // where the cursor is in what was drawn, and how much that is

  std::string shown_name() const { return name.empty() ? asked.proposed : name; }

  void draw(bool keys) {
    std::vector<std::string> out;
    const std::string typed = asked.name ? *asked.name : name;
    const bool guessed = !asked.name && name.empty();
    out.push_back(dim("Hub") + "      " + (guessed ? dim(asked.proposed) : typed));
    const std::string shown = asked.name ? *asked.name : shown_name();
    out.push_back(dim("Folder") + "   " + (shown.empty() ? "" : guessed ? dim(asked.folder(shown))
                                                                        : asked.folder(shown)));
    if (asked.open) {
      out.push_back(dim("Open to") + "  " + open_words(*asked.open));
      if (*asked.open == "network") out.push_back("         " + dim(said::words("paperboat.msg.share-unencrypted")));
    } else {
      for (std::size_t i = 0; i < kOpen.size(); ++i) {
        out.push_back((i ? std::string("         ") : dim("Open to") + "  ") + (i == open ? "● " : "○ ") + kOpen[i].second);
        if (std::string_view(kOpen[i].first) == "network") out.push_back("           " + dim(said::words("paperboat.msg.share-unencrypted")));
      }
    }
    if (keys) out.push_back("         " + dim(at_open ? "↑ ↓  choose    Enter  share" : asked.open ? "Enter  share"
                                                                                                   : "Enter  next"));
    std::string text = line ? "\x1b[" + std::to_string(line) + "A" : "";
    text += "\r\x1b[J";
    for (const auto& l : out) text += l + "\n";
    lines = out.size();
    line = lines;
    if (keys && !at_open) {  // the cursor stands where the name is typed
      text += "\x1b[" + std::to_string(lines) + "A\r\x1b[" + std::to_string(9 + width(name)) + "C\x1b[?25h";
      line = 0;
    } else if (keys) {
      text += "\x1b[?25l";
    }
    std::cout << text << std::flush;
  }

  /** One key or one escape sequence: false once the person gave up; `done` once answered. */
  bool key(std::string_view k, bool& done) {
    const bool up = k == "\x1b[A" || k == "\x1bOA", down = k == "\x1b[B" || k == "\x1bOB";
    const bool enter = k == "\r" || k == "\n";
    if (k == "\x03" || (k == "\x04" && name.empty())) return false;
    if (at_open) {
      if (up && open > 0) --open;
      else if (up && !asked.name) at_open = false;
      else if (down && open + 1 < kOpen.size()) ++open;
      else if (enter) done = true;
      return true;
    }
    if (k == "\t" && name.empty() && !asked.proposed.empty()) {
      name = asked.proposed;
    } else if (enter || down || k == "\t") {
      if (name.find_first_not_of(' ') == std::string::npos) name = asked.proposed;
      if (name.empty() || name == "." || name == "..") return true;
      if (asked.open) done = enter;
      else at_open = true;
    } else if (k == "\x7f" || k == "\b") {
      while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80) name.pop_back();
      if (!name.empty()) name.pop_back();
    } else if (static_cast<unsigned char>(k.front()) >= 0x20 && k.front() != '/' && k.front() != '\\' && k.front() != '"' && width(name) < kLongest) {
      name += k;
    }
    return true;
  }
};

// how long the key that starts `text` is: an escape sequence, or one character of UTF-8
std::size_t key_length(std::string_view text) {
  if (text.front() == '\x1b') {
    if (text.size() < 3 || (text[1] != '[' && text[1] != 'O')) return 1;
    std::size_t i = 2;
    while (i + 1 < text.size() && (static_cast<unsigned char>(text[i]) < 0x40 || static_cast<unsigned char>(text[i]) > 0x7e)) ++i;
    return i + 1;
  }
  std::size_t i = 1;
  while (i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) ++i;
  return i;
}

}  // namespace

std::string open_words(const std::string& open) {
  for (const auto& [value, words] : kOpen)
    if (open == value) return words;
  return open;
}

bool is_way(const std::string& open) {
  return std::ranges::any_of(kOpen, [&](const auto& way) { return open == way.first; });
}

std::optional<Answers> ask(const Questions& questions) {
  Form form{.asked = questions, .name = {}};
  form.at_open = questions.name.has_value();
  if (questions.name && questions.open) return Answers{*questions.name, *questions.open};
  bool done = false, given_up = false;
  {
    Keys keys;
    std::string pending;
    form.draw(true);
    while (!done && !given_up) {
      pending = keys.read();
      if (pending.empty()) given_up = true;
      for (std::string_view rest = pending; !rest.empty() && !done && !given_up;) {
        const std::size_t n = key_length(rest);
        given_up = !form.key(rest.substr(0, n), done);
        rest.remove_prefix(n);
      }
      if (!done && !given_up) form.draw(true);
    }
    if (given_up) {
      form.draw(true);  // the question stays as it was, with the cursor under it
      if (form.line < form.lines) std::cout << "\x1b[" << form.lines - form.line << "B\r";
      std::cout << "^C\n";
    }
  }
  if (given_up) return std::nullopt;
  const Answers answers{questions.name ? *questions.name : form.name, questions.open ? *questions.open : std::string(kOpen[form.open].first)};
  // what stays on the screen: the answers, without the choices and the keys
  Questions told{.name = answers.name, .open = answers.open, .proposed = {}, .folder = questions.folder};
  Form last{.asked = told, .name = {}};
  last.line = form.line;
  last.draw(false);
  return answers;
}

Turning::Turning(std::string text, bool shown) {
  if (!shown) return;
  drawing_ = std::thread([this, text = std::move(text)] {
    constexpr std::array<const char*, 10> kMarks{"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    for (std::size_t n = 0; !done_; ++n) {
      std::cout << "\r" << dim(std::string(kMarks[n % kMarks.size()]) + " " + text) << std::flush;
      std::this_thread::sleep_for(std::chrono::milliseconds(90));
    }
    std::cout << "\r\x1b[K" << std::flush;
  });
}

Turning::~Turning() {
  done_ = true;
  if (drawing_.joinable()) drawing_.join();
}

}  // namespace paperboat::share
