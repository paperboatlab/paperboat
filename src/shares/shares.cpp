#include "paperboat/shares/shares.hpp"

#ifndef _WIN32

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <mutex>
#include <string_view>
#include <system_error>
#include <utility>

#include <sys/stat.h>
#include <sys/socket.h>
#include <unistd.h>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "../lib/posix.hpp"
#include "paperboat/sha256.hpp"

namespace paperboat::shares {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

// Whether `file` is this user's, made by them and no link, and closed to everybody else.
bool own_alone(const fs::path& file, mode_t kind) {
  struct stat its{};
  return ::lstat(file.c_str(), &its) == 0 && (its.st_mode & S_IFMT) == kind && its.st_uid == ::geteuid() && (its.st_mode & 077) == 0;
}

// The sockets of shares of the folder `root` that are this user's, the last made first. They are numbered: a share takes
// the next number, and one that was killed leaves its own behind.
std::vector<fs::path> sockets(const fs::path& folder, const std::string& root) {
  if (!own_alone(folder, S_IFDIR)) return {};
  const std::string name = sha256_hex(root).substr(0, 16) + "-";
  constexpr std::string_view kEnd = ".sock";
  std::vector<std::pair<long, fs::path>> found;
  std::error_code failed;
  for (fs::directory_iterator it(folder, failed), end; !failed && it != end; it.increment(failed)) {
    const std::string file = it->path().filename().string();
    if (!file.starts_with(name) || !file.ends_with(kEnd)) continue;
    const std::string number = file.substr(name.size(), file.size() - name.size() - kEnd.size());
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (number.empty() || number.size() > 9 || number.front() == '0' || !std::ranges::all_of(number, digit)) continue;
    if (own_alone(it->path(), S_IFSOCK)) found.emplace_back(std::stol(number), it->path());
  }
  std::ranges::sort(found, std::greater{}, &std::pair<long, fs::path>::first);
  std::vector<fs::path> paths;
  for (auto& [number, path] : found) paths.push_back(std::move(path));
  return paths;
}

httplib::Client over(const fs::path& socket) {
  httplib::Client http(socket.string());
  http.set_address_family(AF_UNIX);
  http.set_socket_options([](socket_t s) { posix::cloexec_nosigpipe(s); });
  // closed from here once the answer is there: were the share to close it, an answer that comes before the request is
  // all written would be lost
  http.set_keep_alive(true);
  http.set_path_encode(false);  // it is as the page sent it
  return http;
}

// The share behind `socket`, if it says it is the running one of `root`.
std::optional<Share> ask(const fs::path& socket, const std::string& root) {
  httplib::Client http = over(socket);
  http.set_max_timeout(1000ms);  // the longest a share may take to say what it is for
  const auto res = http.Get("/");
  if (!res) return std::nullopt;
  const auto said = nlohmann::json::parse(res->body, nullptr, false);
  if (!said.is_object()) return std::nullopt;
  const auto version = said.find("version"), at = said.find("root"), live = said.find("live"), hub = said.find("hub");
  if (version == said.end() || *version != 1 || at == said.end() || *at != root || live == said.end() || !live->is_object())
    return std::nullopt;  // another folder's, or one that is still starting
  Share share;
  share.root = root;
  share.socket = socket;
  if (hub != said.end() && hub->is_string()) share.hub = hub->get<std::string>();
  for (const auto& [app, endings] : live->items())
    for (const auto& ending : endings)
      if (ending.is_string()) share.live[app].push_back(ending.get<std::string>());
  return share;
}

bool is(std::string_view name, std::string_view lower) {
  return std::ranges::equal(name, lower, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
}

// The events in an event stream, out of the pieces it comes in: each event's `data` lines, joined, at the blank line
// that ends it. What else a stream says (comments, ids, event names) is nothing of the share's.
class Lines {
 public:
  // False once `take` says so.
  bool add(std::string_view piece, const std::function<bool(const std::string&)>& take) {
    held_.append(piece);
    std::size_t from = 0;
    for (std::size_t end; (end = held_.find('\n', from)) != std::string::npos; from = end + 1) {
      std::string_view line(held_.data() + from, end - from);
      if (line.ends_with('\r')) line.remove_suffix(1);
      if (line.empty()) {
        if (data_ && !take(*std::exchange(data_, std::nullopt))) return false;
      } else if (line.starts_with("data:")) {
        line.remove_prefix(line.starts_with("data: ") ? 6 : 5);
        data_ = data_ ? *data_ + "\n" + std::string(line) : std::string(line);
      }
    }
    held_.erase(0, from);
    return true;
  }

 private:
  std::string held_;
  std::optional<std::string> data_;
};

}  // namespace

std::optional<Share> find(const fs::path& runtime_dir, const fs::path& root) {
  std::error_code failed;
  const fs::path real = fs::canonical(root, failed);
  if (failed) return std::nullopt;
  for (const fs::path& socket : sockets(runtime_dir / "shares", real.string()))
    if (auto share = ask(socket, real.string())) return share;
  return std::nullopt;
}

Answer pass_on(const Share& share, const Request& request) {
  httplib::Client http = over(share.socket);
  http.set_read_timeout(60s);
  http.set_write_timeout(60s);
  httplib::Request on;
  on.method = request.method;
  on.path = request.to;
  for (const auto& [name, value] : request.headers)
    for (const std::string_view asked : {"content-type", "accept", "last-event-id", "x-paperboat-page"})
      if (is(name, asked)) on.set_header(std::string(asked), value);
  on.body = request.body;
  const auto res = http.send(on);
  if (!res) return {503, {{"cache-control", "no-store"}}, {}};
  Answer answer{res->status, {}, res->body};
  for (const char* const name : {"content-type", "cache-control", "x-accel-buffering"})
    if (res->has_header(name)) answer.headers[name] = res->get_header_value(name);
  return answer;
}

struct Events::Impl {
  httplib::Client http;
  std::string to;
  std::atomic<bool> closed{false};
  Impl(const Share& share, std::string at) : http(over(share.socket)), to(std::move(at)) {
    // no event for a day is a quiet share; one that went closes the connection, whatever this says
    http.set_read_timeout(24h);
  }
};

Events::Events(const Share& share, std::string to) : impl_(std::make_unique<Impl>(share, std::move(to))) {}
Events::~Events() = default;

int Events::read(const std::function<bool(const std::string&)>& take, const std::function<void()>& opened) {
  int status = 503;
  Lines lines;
  if (impl_->closed) return status;
  impl_->http.Get(
      impl_->to, httplib::Headers{{"accept", "text/event-stream"}},
      [&](const httplib::Response& res) {
        status = res.status;
        // close() before the request was on its way stops nothing there: it is asked for here
        if (status != 200 || impl_->closed) return false;
        if (opened) opened();
        return true;
      },
      [&](const char* data, std::size_t size) { return !impl_->closed && lines.add({data, size}, take); });
  return status;
}

void Events::close() {
  impl_->closed = true;
  impl_->http.stop();
}

struct Socket::Impl {
  httplib::ws::WebSocketClient ws;
  std::atomic<bool> closed{false};
  std::atomic<bool> opened{false};
  std::mutex mutex;  // one message is written at a time, and none before open() has ended
  // The connection, held a second time: close() ends it through this without waiting for who writes to it. The client
  // closes its own when it likes, and that number would then be another's.
  std::atomic<int> held{-1};
  // the name the client is given stands for the socket's path: its URL can't hold one
  Impl(const Share& share, const std::string& to) : ws("ws://share" + to) {
    ws.set_address_family(AF_UNIX);
    ws.set_direct_hostname_addr_map({{"share", share.socket.string()}});
    ws.set_socket_options([this](socket_t s) {
      posix::cloexec_nosigpipe(s);
      held = ::fcntl(s, F_DUPFD_CLOEXEC, 0);
    });
    ws.set_connection_timeout(1s);
    ws.set_write_timeout(5s);  // a share that reads nothing for this long is taken for gone
    // only a timeout asked for leaves a quiet connection open: without one, a share that says nothing is taken for gone
    ws.set_read_timeout(1s);
  }
  ~Impl() {
    if (held >= 0) ::close(held);
  }
  // both ways at once: what waits to write or to read there ends now
  void end() const {
    if (held >= 0) ::shutdown(held, SHUT_RDWR);
  }
};

Socket::Socket(const Share& share, std::string to) : impl_(std::make_unique<Impl>(share, to)) {}
Socket::~Socket() { close(); }

bool Socket::open() {
  const std::lock_guard lock(impl_->mutex);
  if (impl_->closed) return false;
  impl_->opened = static_cast<bool>(impl_->ws.connect());
  // close() may have come before there was a connection to end
  if (impl_->closed) impl_->end();
  return impl_->opened && !impl_->closed;
}

bool Socket::send(const std::string& text) {
  const std::lock_guard lock(impl_->mutex);
  if (!impl_->opened || impl_->closed) return false;
  if (impl_->ws.send(text)) return true;
  close();  // part of the message may be out: what is written after it would be read as its rest
  return false;
}

std::optional<std::string> Socket::receive() {
  if (!impl_->opened) return std::nullopt;
  std::string message;
  while (!impl_->closed) {
    const auto read = impl_->ws.read(message);
    if (read == httplib::ws::Text) return message;
    if (read == httplib::ws::Fail) break;
  }
  return std::nullopt;
}

void Socket::close() {
  // no close frame: written behind a message the share doesn't read, it would wait as long
  if (!impl_->closed.exchange(true)) impl_->end();
}

}  // namespace paperboat::shares

#else

namespace paperboat::shares {

// `paperboat share` runs on no Windows computer.
std::optional<Share> find(const std::filesystem::path&, const std::filesystem::path&) { return std::nullopt; }
Answer pass_on(const Share&, const Request&) { return {503, {{"cache-control", "no-store"}}, {}}; }

struct Events::Impl {};
Events::Events(const Share&, std::string) {}
Events::~Events() = default;
int Events::read(const std::function<bool(const std::string&)>&, const std::function<void()>&) { return 503; }
void Events::close() {}

struct Socket::Impl {};
Socket::Socket(const Share&, std::string) {}
Socket::~Socket() = default;
bool Socket::open() { return false; }
bool Socket::send(const std::string&) { return false; }
std::optional<std::string> Socket::receive() { return std::nullopt; }
void Socket::close() {}

}  // namespace paperboat::shares

#endif
