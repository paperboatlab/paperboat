// The client of the pbr service: HTTP/1.1 over its Unix socket, one request a connection.
#include <paperboat/pbr/client.hpp>

#include "../lib/posix.hpp"
#include "internal.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#include <nlohmann/json.hpp>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace paperboat::pbr {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kHeadLimit = std::size_t{64} << 10;  // an answer's status and headers, and its trailers
constexpr std::size_t kPiece = std::size_t{64} << 10;

bool token(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_'; }

std::string trimmed(std::string_view s) {
  const auto a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string_view::npos ? std::string() : std::string(s.substr(a, b - a + 1));
}

// A connection to `socket`, or -1 with errno.
int connected(const fs::path& socket) {
  sockaddr_un to{};
  to.sun_family = AF_UNIX;
  const std::string at = socket.string();
  if (at.size() >= sizeof to.sun_path) throw Error("the pbr service's socket has too long a path: " + at);
  std::memcpy(to.sun_path, at.c_str(), at.size() + 1);
  const int fd = posix::unix_socket();
  if (fd < 0) return -1;
  int r = 0;
  do r = ::connect(fd, reinterpret_cast<const sockaddr*>(&to), sizeof to);
  while (r != 0 && errno == EINTR);
  if (r == 0) return fd;
  const int why = errno;
  ::close(fd);
  errno = why;
  return -1;
}

std::string request_of(const ServiceCall& call) {
  const auto plain = [](std::string_view s) { return std::none_of(s.begin(), s.end(), [](unsigned char c) { return (c < 0x20 && c != '\t') || c == 0x7f; }); };
  if (call.method.empty() || !std::all_of(call.method.begin(), call.method.end(), [](char c) { return c >= 'A' && c <= 'Z'; }))
    throw Error("not a method: " + call.method);
  if (call.route.empty() || !std::all_of(call.route.begin(), call.route.end(), [](char c) { return token(c) || c == '/'; }))
    throw Error("not a route: " + call.route);
  std::string out = call.method + " /pbr/0/" + call.route;
  char before = '?';
  for (const auto& [k, v] : call.query) {
    out += before + percent(k) + "=" + percent(v);
    before = '&';
  }
  out += " HTTP/1.1\r\nhost: localhost\r\nconnection: close\r\n";
  Headers headers = call.headers;
  for (const char* own : {"host", "connection", "content-length", "transfer-encoding"}) headers.erase(own);
  headers.try_emplace("paperboat-pbr", "0");
  if (!call.body.empty()) headers.try_emplace("content-type", "application/json");
  for (const auto& [k, v] : headers) {
    if (v.empty()) continue;
    if (k.empty() || !std::all_of(k.begin(), k.end(), token) || !plain(v)) throw Error("not a header: " + k);
    out += k + ": " + v + "\r\n";
  }
  if (!call.body.empty() || (call.method != "GET" && call.method != "HEAD")) out += "content-length: " + std::to_string(call.body.size()) + "\r\n";
  return out + "\r\n";
}

// False when the service hung up: it may have answered first, so what it said is still read.
bool sent(int fd, std::string_view s) {
  while (!s.empty()) {
    const ssize_t n = ::send(fd, s.data(), s.size(), MSG_NOSIGNAL);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    s.remove_prefix(static_cast<std::size_t>(n));
  }
  return true;
}

}  // namespace

std::string percent(std::string_view s) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  for (const char c : s) {
    if (token(c) || c == '.' || c == '~') {
      out += c;
    } else {
      const auto b = static_cast<unsigned char>(c);
      out += {'%', hex[b >> 4], hex[b & 15]};
    }
  }
  return out;
}

struct ServiceAnswer::State {
  int fd = -1;  // -1: `held` is the whole body
  std::string held;
  std::size_t at = 0;
  bool chunks = false, ended = false;
  std::uint64_t left = 0;  // of the body, or of the chunk that is being read
  Headers trailers;

  State() = default;
  State(const State&) = delete;
  State& operator=(const State&) = delete;
  ~State() {
    if (fd >= 0) ::close(fd);
  }

  [[noreturn]] static void broken() { throw Error("the pbr service's answer broke off"); }

  // More of what the service sends; Error at its end, since every answer says where it ends.
  void more() {
    if (at == held.size()) held.clear(), at = 0;
    const std::size_t had = held.size();
    held.resize(had + kPiece);
    ssize_t n = 0;
    do n = ::recv(fd, held.data() + had, kPiece, 0);
    while (n < 0 && errno == EINTR);
    held.resize(had + static_cast<std::size_t>(std::max<ssize_t>(n, 0)));
    if (n <= 0) broken();
  }

  // The next line, of at most `budget` bytes, which it takes from it.
  std::string line(std::size_t& budget) {
    std::size_t end = 0;
    while ((end = held.find("\r\n", at)) == std::string::npos && held.size() - at <= budget + 1) more();
    if (end == std::string::npos || end - at > budget) throw Error("the pbr service's answer has too long a head");
    std::string out = held.substr(at, end - at);
    at = end + 2;
    budget -= out.size();
    return out;
  }

  Headers headers(std::size_t& budget) {
    Headers out;
    for (std::string l = line(budget); !l.empty(); l = line(budget)) {
      const auto colon = l.find(':');
      if (colon == std::string::npos) throw Error("the pbr service's answer is not HTTP");
      std::string name = l.substr(0, colon);
      for (auto& c : name)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
      out.try_emplace(std::move(name), trimmed(std::string_view(l).substr(colon + 1)));
    }
    return out;
  }

  static std::uint64_t number(std::string_view s, int base) {
    std::uint64_t n = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n, base);
    if (ec != std::errc() || end != s.data() + s.size() || s.empty()) throw Error("the pbr service's answer is not HTTP");
    return n;
  }

  void next_chunk() {
    std::size_t budget = kHeadLimit;
    const std::string size = line(budget);
    left = number(trimmed(std::string_view(size).substr(0, size.find(';'))), 16);
    if (left != 0) return;
    trailers = headers(budget);
    ended = true;
  }

  bool next(std::string& piece) {
    piece.clear();
    if (fd < 0) {
      piece = held.substr(at);
      at = held.size();
      return !piece.empty();
    }
    if (chunks && left == 0 && !ended) next_chunk();
    if (ended || left == 0) return ended = true, false;
    if (at == held.size()) more();
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, held.size() - at));
    piece.assign(held, at, n);
    at += n;
    left -= n;
    if (chunks && left == 0) {
      std::size_t budget = 0;
      if (!line(budget).empty()) throw Error("the pbr service's answer is not HTTP");
    }
    return true;
  }
};

ServiceAnswer::ServiceAnswer(std::unique_ptr<State> state) : state_(std::move(state)) {}
ServiceAnswer::ServiceAnswer(int status_, Headers headers_, std::string body) : status(status_), headers(std::move(headers_)), state_(std::make_unique<State>()) {
  state_->held = std::move(body);
}
ServiceAnswer::ServiceAnswer(ServiceAnswer&&) noexcept = default;
ServiceAnswer& ServiceAnswer::operator=(ServiceAnswer&&) noexcept = default;
ServiceAnswer::~ServiceAnswer() = default;

bool ServiceAnswer::next(std::string& piece) { return state_->next(piece); }

std::string ServiceAnswer::rest(std::size_t limit) {
  std::string out, piece;
  while (next(piece)) {
    if (piece.size() > limit - out.size()) throw Error("the pbr service's answer is over " + std::to_string(limit) + " bytes");
    out += piece;
  }
  return out;
}

const Headers& ServiceAnswer::trailers() const { return state_->trailers; }

void ServiceAnswer::stop() noexcept {
  if (state_ && state_->fd >= 0) ::shutdown(state_->fd, SHUT_RDWR);
}

Client::Client(fs::path socket, std::function<void()> start) : socket_(std::move(socket)), start_(std::move(start)) {}

void Client::wait() const {
  const auto listening = [&] {
    const int fd = connected(socket_);
    if (fd >= 0) ::close(fd);
    return fd >= 0;
  };
  if (listening()) return;
  if (errno != ENOENT && errno != ECONNREFUSED) throw Error("the pbr service can't be reached (" + socket_.string() + "): " + std::strerror(errno));
  if (!start_) throw Error("the pbr service isn't running (" + socket_.string() + ")");
  start_();
  for (int i = 0; i < 200; ++i) {
    if (listening()) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  throw Error("the pbr service did not start (" + socket_.string() + ")");
}

ServiceAnswer Client::ask(const ServiceCall& call) const {
  const std::string head = request_of(call);
  auto state = std::make_unique<ServiceAnswer::State>();
  if ((state->fd = connected(socket_)) < 0) {
    wait();
    if ((state->fd = connected(socket_)) < 0) throw Error("the pbr service can't be reached (" + socket_.string() + "): " + std::strerror(errno));
  }
  if (sent(state->fd, head)) sent(state->fd, call.body);

  ServiceAnswer out(std::move(state));
  auto& s = *out.state_;
  do {  // past any 1xx
    std::size_t budget = kHeadLimit;
    const std::string first = s.line(budget);
    if (!first.starts_with("HTTP/1.") || first.size() < 12 || first[8] != ' ') throw Error("the pbr service's answer is not HTTP");
    out.status = static_cast<int>(ServiceAnswer::State::number(std::string_view(first).substr(9, 3), 10));
    out.headers = s.headers(budget);
  } while (out.status < 200);
  const auto coding = out.headers.find("transfer-encoding"), length = out.headers.find("content-length");
  if (call.method == "HEAD" || out.status == 204 || out.status == 304) {
    s.ended = true;
  } else if (coding != out.headers.end()) {
    if (coding->second != "chunked") throw Error("the pbr service's answer is not HTTP");
    s.chunks = true;
  } else if (length != out.headers.end()) {
    s.left = ServiceAnswer::State::number(length->second, 10);
  } else {
    throw Error("the pbr service's answer does not say where it ends");
  }
  return out;
}

std::string Client::take(const ServiceCall& call, std::size_t limit) const {
  ServiceAnswer answer = ask(call);
  std::string body = answer.rest(limit);
  if (answer.status >= 200 && answer.status < 300) return body;
  const auto j = nlohmann::json::parse(body, nullptr, false);
  const auto text = [&](const char* key, std::string otherwise) {
    if (!j.is_object() || !j.contains("error") || !j["error"].is_object()) return otherwise;
    const auto it = j["error"].find(key);
    return it != j["error"].end() && it->is_string() ? it->get<std::string>() : otherwise;
  };
  throw ServiceError(answer.status, text("code", "io"), text("message", "the pbr service answered " + std::to_string(answer.status)));
}

}  // namespace paperboat::pbr
