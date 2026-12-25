#pragma once
// The pbr service from C++ (paperboat's docs/pbr/api.md): an app's own server reads, writes and edits `.pbr` files by it,
// over the service's Unix socket. Its pages reach it through the same server by a Relay (relay.hpp).
//
//   paperboat::pbr::Client pbr(paperboat::paths::runtime_dir() / "pbr.sock", start_paperboatd);
//   const std::string root = nlohmann::json::parse(
//       pbr.take({"POST", "roots", {}, {}, R"({"dir":"/home/me/hub","write":true})"}))["root"];
//   auto head = pbr.take({"GET", "head", {{"root", root}, {"path", "runs/a.pbr"}}});   // JSON, or ServiceError
//   auto rows = pbr.ask({"GET", "results/rows", {{"root", root}, {"path", "runs/a.pbr"}, {"table", "main"}}});
//   for (std::string piece; rows.next(piece);) {}                                       // read as it comes
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "paperboat/pbr/pbr.hpp"

namespace paperboat::pbr {

using Headers = std::map<std::string, std::string>;  // names in lower case

// The service refused: its answer's status, its `code` (api.md 1.4) and its message.
struct ServiceError : Error {
  ServiceError(int status_, std::string code_, const std::string& message)
      : Error(message), status(status_), code(std::move(code_)) {}
  int status;
  std::string code;
};

struct ServiceCall {
  std::string method = "GET";
  std::string route;  // after /pbr/0/: results/rows
  std::vector<std::pair<std::string, std::string>> query = {};  // as they are: the client encodes them
  // paperboat-pbr: 0, which a write must have, and for a body content-type: application/json are sent where these do not
  // say otherwise; a header given empty is not sent.
  Headers headers = {};
  std::string body = {};
};

// An answer whose body is read as it comes. Moved, never copied; the connection ends with it.
class ServiceAnswer {
 public:
  ServiceAnswer(int status, Headers headers, std::string body);  // one of the caller's own
  ServiceAnswer(ServiceAnswer&&) noexcept;
  ServiceAnswer& operator=(ServiceAnswer&&) noexcept;
  ~ServiceAnswer();

  int status = 0;
  Headers headers;

  // The next piece of the body in `piece`; false at its end. Error when the connection broke before the end, so half an
  // answer is never taken for a whole one.
  bool next(std::string& piece);
  // All that is left of the body; Error when it is over `limit` bytes.
  std::string rest(std::size_t limit = std::size_t{64} << 20);
  // What the service said after the body (`paperboat-hash`), once it has been read to its end.
  const Headers& trailers() const;
  // Ends the answer from another thread: a `next` that waits there throws. For `events`, which never ends by itself.
  void stop() noexcept;

 private:
  friend class Client;
  struct State;
  explicit ServiceAnswer(std::unique_ptr<State> state);
  std::unique_ptr<State> state_;
};

// Safe to call from several threads, and cheap to copy: each call is a connection of its own.
class Client {
 public:
  // `socket`: the service's. `start`: starts paperboatd, which starts the service, when nothing listens there; the client
  // then waits for the socket. Without it a call fails, with Error, when the service isn't running.
  explicit Client(std::filesystem::path socket, std::function<void()> start = {});

  // The answer, whatever its status; Error when the service can't be reached.
  ServiceAnswer ask(const ServiceCall& call) const;
  // The body of an answer that is 2xx, whole; else ServiceError.
  std::string take(const ServiceCall& call, std::size_t limit = std::size_t{64} << 20) const;

  // Returns when the service listens, started if need be; Error when it does not in 20 s.
  void wait() const;

  const std::filesystem::path& socket() const { return socket_; }

 private:
  std::filesystem::path socket_;
  std::function<void()> start_;
};

}  // namespace paperboat::pbr
