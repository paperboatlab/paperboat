#include "console.hpp"

#include "../lib/posix.hpp"
#include "secrets.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <streambuf>
#include <utility>

namespace console {
namespace {

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kLine = 16384;  // of a line it prints, before it is struck out and cut
constexpr std::size_t kText = 1000;   // of a line said (paperboatd cuts there too)
// A command's lines: kBurst at once, then kPerSecond. Past that they are left out until kResume are free again; the
// newest kTail of what was left out are said then, or at the end, so a failed build's last words are there.
constexpr double kBurst = 500, kPerSecond = 100, kResume = 100;
constexpr std::size_t kTail = 20;
constexpr std::size_t kUnsent = std::size_t{1} << 20;  // bytes waiting for the socket: past that a line is left out
constexpr auto kProgressEvery = std::chrono::milliseconds(100);
constexpr int kLastWaitMs = 50;  // what is still waiting at the end gets this long, once

// ── the socket ──

class Link {
 public:
  bool open(const std::filesystem::path& socket) {
    sockaddr_un sa{};
    sa.sun_family = AF_UNIX;
    const std::string path = socket.string();
    if (path.size() >= sizeof sa.sun_path) return false;
    std::memcpy(sa.sun_path, path.c_str(), path.size() + 1);
    const int fd = paperboat::posix::unix_socket();
    if (fd < 0) return false;
    // non-blocking from the start: a daemon that hangs with its backlog full refuses at once instead of holding this
    if (::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK) != 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) != 0) {
      ::close(fd);
      return false;
    }
    const int room = static_cast<int>(kUnsent);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
    fd_ = fd;
    return true;
  }

  void say(const json& args) {
    hear();
    if (fd_ < 0) return;
    const std::string line = json{{"id", 0}, {"op", "console.say"}, {"args", args}}.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
    if (unsent_.size() + line.size() <= kUnsent) unsent_ += line;  // whole lines only
    write();
  }

  void close(int ms) {
    const auto until = Clock::now() + std::chrono::milliseconds(ms);
    while (fd_ >= 0 && !unsent_.empty()) {
      const auto left = std::chrono::ceil<std::chrono::milliseconds>(until - Clock::now()).count();
      pollfd out{fd_, POLLOUT, 0};
      if (left <= 0 || ::poll(&out, 1, static_cast<int>(left)) <= 0) break;
      write();
    }
    drop();
  }

 private:
  void drop() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    unsent_.clear();
  }
  void write() {
    while (fd_ >= 0 && !unsent_.empty()) {
      const ssize_t n = ::send(fd_, unsent_.data(), unsent_.size(), MSG_NOSIGNAL);
      if (n > 0)
        unsent_.erase(0, static_cast<std::size_t>(n));
      else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        return;
      else if (n >= 0 || errno != EINTR)
        drop();
    }
  }
  // paperboatd answers no line said. One that answers is from before this and keeps none: nothing more is said to it.
  void hear() {
    if (fd_ < 0) return;
    char answer[64];
    if (::recv(fd_, answer, sizeof answer, MSG_DONTWAIT) >= 0) drop();  // 0: it went
  }

  int fd_ = -1;
  std::string unsent_;
};

// ── what may not be said ──

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// `line` as it reads on a screen: no ANSI sequences or control characters; one rewritten with \r in its last state.
std::string plain(std::string_view line) {
  std::string out;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const auto c = static_cast<unsigned char>(line[i]);
    if (c == 0x1b) {
      const char kind = i + 1 < line.size() ? line[i + 1] : '\0';
      ++i;
      if (kind == '[')  // CSI: up to its final byte
        while (i + 1 < line.size() && !(line[++i] >= 0x40 && line[i] <= 0x7e)) {}
      else if (kind == ']')  // OSC: up to BEL or ESC backslash
        while (i + 1 < line.size() && line[++i] != 0x07)
          if (line[i] == 0x1b) {
            ++i;
            break;
          }
    } else if (c == '\r') {
      if (i + 1 < line.size()) out.clear();
    } else if (c == '\t') {
      out += ' ';
    } else if (c >= 0x20 && c != 0x7f) {
      out += static_cast<char>(c);
    }
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

// plain() a line at a time: a text of several lines stays several.
std::string plain_lines(std::string_view text) {
  std::string out;
  for (std::size_t from = 0;;) {
    const std::size_t to = text.find('\n', from);
    out += plain(text.substr(from, to - from));
    if (to == std::string_view::npos) return out;
    out += '\n';
    from = to + 1;
  }
}

// The home folder reads ~.
void strike_home(std::string& s, const std::vector<std::string>& homes) {
  for (const auto& home : homes)
    for (auto at = s.find(home); at != std::string::npos; at = s.find(home, at + 1)) {
      const auto end = at + home.size();
      if (end < s.size() && (word_char(s[end]) || s[end] == '-')) continue;  // /home/al is not /home/alice
      s.replace(at, home.size(), "~");
    }
}

// `s` in at most `limit` bytes, cut between two characters.
std::string cut(std::string s, std::size_t limit) {
  if (s.size() <= limit) return s;
  std::size_t n = limit;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  s.resize(n);
  return s;
}

// ── what it prints ──

void printed(const std::string& line);

// Stands before cout or cerr: what is written goes on as before, and each whole line is said.
class Tee : public std::streambuf {
 public:
  explicit Tee(std::ostream& of) : of_(of), under_(of.rdbuf(this)) {}
  // Out of the way again; a line not ended by then is said.
  void leave() {
    if (of_.rdbuf() == this) of_.rdbuf(under_);
    take();
  }

 protected:
  int_type overflow(int_type c) override {
    if (traits_type::eq_int_type(c, traits_type::eof())) return traits_type::not_eof(c);
    const char ch = traits_type::to_char_type(c);
    const auto r = under_->sputc(ch);
    feed({&ch, 1});
    return r;
  }
  std::streamsize xsputn(const char* s, std::streamsize n) override {
    const auto written = under_->sputn(s, n);
    feed({s, static_cast<std::size_t>(n)});
    return written;
  }
  int sync() override { return under_->pubsync(); }

 private:
  void feed(std::string_view s);
  void take() {
    if (!line_.empty()) printed(line_);
    line_.clear();
  }

  std::ostream& of_;
  std::streambuf* under_;
  std::string line_;  // what there is of the line being written
};

struct Told {
  std::mutex mutex;  // held while a line is taken and said
  bool active = false;
  pid_t pid = 0;  // of the command: a child it forks says nothing
  Link link;
  std::string run, from, of;
  std::vector<std::string> untold, homes;  // words not to be said, and the home folder's paths, longest first
  std::optional<Secrets> secrets;          // of the command's words: what signs in
  double free = kBurst;
  Clock::time_point filled;
  bool flooding = false;
  std::deque<std::string> tail;  // the newest of the lines left out
  std::size_t left_out = 0;
  std::string scope;                  // Progress: the key of what is printed now
  std::string progress_key, progress;  // the progress line not yet said
  bool waiting = false;
  Clock::time_point progress_said;
  json change;
  std::unique_ptr<Tee> out, err;  // kept for good: another thread may still be writing through one
};

// Never destroyed: cout and cerr are flushed after it would be, through a Tee where a command left by exit().
Told& told() {
  static Told* const t = new Told;
  return *t;
}

// `s` without what may not be said.
std::string redact(std::string s) {
  for (const auto& word : told().untold)
    for (auto at = s.find(word); at != std::string::npos; at = s.find(word, at + std::string_view("…").size())) s.replace(at, word.size(), "…");
  if (told().secrets) told().secrets->strike(s);
  strike_home(s, told().homes);
  return cut(std::move(s), kText);
}

// Says one line as it is: what goes in was struck out already.
void send(const char* kind, const std::string& text, const std::string& key = {}, const json& change = {}) {
  Told& t = told();
  json line = {{"run", t.run}, {"from", t.from}, {"kind", kind}, {"text", text}};
  if (!t.of.empty()) line["of"] = t.of;
  if (!key.empty()) line["key"] = key;
  if (!change.is_null()) line["change"] = change;
  t.link.say(line);
}

void say_progress() {
  Told& t = told();
  if (!t.waiting) return;
  send("progress", redact(t.progress), redact(t.progress_key));
  t.waiting = false;
  t.progress_said = Clock::now();
}

void progress_line(const std::string& key, std::string line) {
  Told& t = told();
  if (key != t.progress_key) {
    say_progress();
    t.progress_said = {};  // a new one shows at once
  }
  t.progress_key = key;
  t.progress = std::move(line);
  t.waiting = true;
  if (Clock::now() - t.progress_said >= kProgressEvery) say_progress();
}

void say_left_out() {
  Told& t = told();
  if (const std::size_t n = t.left_out - t.tail.size(); n > 0) send("out", "… " + std::to_string(n) + (n == 1 ? " line left out" : " lines left out"));
  for (auto& line : t.tail) send("out", redact(std::move(line)));
  t.free -= static_cast<double>(t.tail.size());
  t.tail.clear();
  t.left_out = 0;
}

// A whole line the command printed. The rate is looked at first: what is left out costs next to nothing.
void printed(const std::string& raw) {
  Told& t = told();
  std::string line = plain(raw);
  if (line.empty() || line.starts_with("paperboat-msg: ")) return;  // the id of a refusal, for the client that asked
  // Paperboat's own words (that it waits, that it uses a copy) stand beside what is downloaded, not in its place
  if (!t.scope.empty() && !line.starts_with("paperboat: ")) return progress_line(t.scope, std::move(line));
  say_progress();
  const auto now = Clock::now();
  t.free = std::min(kBurst, t.free + std::chrono::duration<double>(now - t.filled).count() * kPerSecond);
  t.filled = now;
  if (t.flooding && t.free >= kResume) {
    say_left_out();
    t.flooding = false;
  }
  if (!t.flooding && t.free >= 1) {
    t.free -= 1;
    return send("out", redact(std::move(line)));
  }
  t.flooding = true;
  ++t.left_out;
  t.tail.push_back(std::move(line));
  if (t.tail.size() > kTail) t.tail.pop_front();
}

void Tee::feed(std::string_view s) {
  Told& t = told();
  const std::lock_guard lock(t.mutex);
  if (!t.active || ::getpid() != t.pid) return;
  while (!s.empty()) {
    const auto n = s.find('\n');
    line_.append(s.substr(0, std::min(n, 2 * kLine)));
    if (line_.size() > kLine) {  // one rewritten again and again (\r) keeps its last state; a longer one is cut
      if (const auto back = line_.rfind('\r', line_.size() - 2); back != std::string::npos) line_.erase(0, back + 1);
      if (line_.size() > kLine) line_.resize(kLine);
    }
    if (n == std::string_view::npos) break;
    take();
    s.remove_prefix(n + 1);
  }
}

}  // namespace

void start(const Run& run) {
  Told& t = told();
  const std::lock_guard lock(t.mutex);
  if (t.active || !t.link.open(run.socket)) return;
  t.pid = ::getpid();
  t.run = std::to_string(t.pid) + "-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
  t.from = run.from;
  t.of = run.of;
  t.filled = Clock::now();
  if (const char* home = std::getenv("HOME"); home && std::strlen(home) > 1) {
    t.homes.emplace_back(home);
    std::error_code ec;
    if (const auto real = std::filesystem::canonical(home, ec); !ec && real.string() != home && real.string().size() > 1) t.homes.push_back(real.string());
  }
  std::vector<std::string> typed;
  for (const auto& w : run.words) {
    if (w.name) continue;
    typed.push_back(w.text);
    if (!w.told && w.text.size() >= 4) t.untold.push_back(w.text);
  }
  t.secrets.emplace(typed);
  const auto longest_first = [](const std::string& a, const std::string& b) { return a.size() > b.size(); };
  std::ranges::sort(t.untold, longest_first);
  std::ranges::sort(t.homes, longest_first);

  std::string command;
  for (const auto& w : run.words) {
    std::string word = w.name ? w.text : w.told ? redact(w.text)
                                                : std::string("…");
    if (!w.name && (word.empty() || word.find_first_of(" \t") != std::string::npos)) word = "\"" + word + "\"";
    command += (command.empty() ? "" : " ") + word;
  }
  t.secrets->strike(command);  // a value may follow its name as a word of its own
  t.active = true;
  send("cmd", cut(plain(command), kText));
  if (!run.output) return;
  t.err = std::make_unique<Tee>(std::cerr);
  if (!run.errors_only) t.out = std::make_unique<Tee>(std::cout);
}

void end(bool ok, std::string_view why) {
  Told& t = told();
  const std::lock_guard lock(t.mutex);
  if (!t.active || ::getpid() != t.pid) return;
  if (t.out) t.out->leave();
  if (t.err) t.err->leave();
  say_progress();
  say_left_out();
  std::string last(why);
  std::ranges::replace(last, '\n', ' ');
  // every word of what changed or was refused, struck out as any line is
  const auto strike = [](auto& self, json& j) -> void {
    if (j.is_string()) j = redact(plain_lines(j.get<std::string>()));
    else if (j.is_structured())
      for (auto& part : j) self(self, part);
  };
  strike(strike, t.change);
  send(ok ? "ok" : "failed", redact(plain(last)), {}, t.change);
  t.link.close(kLastWaitMs);
  t.active = false;
}

void changed(const nlohmann::json& change) {
  Told& t = told();
  const std::lock_guard lock(t.mutex);
  if (t.active) t.change = change;
}

void progress(const std::string& key, std::string_view line) {
  Told& t = told();
  const std::lock_guard lock(t.mutex);
  if (!t.active || !(t.err || t.out)) return;
  if (std::string text = plain(line); !text.empty()) progress_line(key, std::move(text));
}

Progress::Progress(std::string key) {
  const std::lock_guard lock(told().mutex);
  was_ = std::exchange(told().scope, std::move(key));
}

Progress::~Progress() {
  const std::lock_guard lock(told().mutex);
  told().scope = std::move(was_);
}

}  // namespace console
