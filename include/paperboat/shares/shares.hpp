// The running `paperboat share` of a folder, for an app's own server to pass its page's live requests on to: in C++ what
// paperboat-collab's share.ts does for the Node apps, with the same rules. A share listens on a Unix socket in
// Paperboat's runtime folder, `shares/<name of the folder>-<number>.sock`, which only the user who shares can open, so
// nothing sent there says who sends it: it is the host. An app without a share finds none and works as ever. On Windows
// none is ever found.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace paperboat::shares {

struct Share {
  std::string hub;             // the hub's id
  std::filesystem::path root;  // the shared folder, links resolved
  // which app has the live copy of which files, by their ending without its dot; "*": every other text
  std::map<std::string, std::vector<std::string>> live;
  std::filesystem::path socket;
};

// The running share of the folder `root`, or none, also while it is still starting. Cheap enough to ask every two seconds
// while a file is open: it reads one small folder and asks what is in it. `runtime_dir`: Paperboat's runtime folder.
std::optional<Share> find(const std::filesystem::path& runtime_dir, const std::filesystem::path& root);

struct Request {
  std::string method;
  std::string to;  // the app and the route there, percent-encoded as in a request line: /simplicial/__paperboat/hub/live?…
  // Of these only content-type, accept, last-event-id and x-paperboat-page go on: never one that says who somebody is.
  std::map<std::string, std::string> headers;
  std::string body;
};

struct Answer {
  int status = 503;
  // content-type, cache-control and x-accel-buffering, by these names; the body's length is the caller's to say
  std::map<std::string, std::string> headers;
  std::string body;
};

// The request answered by the share. 503, `cache-control: no-store`, when the share has gone or its answer was cut off:
// the page tries again, and by then `find` finds none.
Answer pass_on(const Share& share, const Request& request);

// The event stream of the share at `to` (an app and the route there, as in Request), for a server that passes a page's
// events on: what an EventSource would read there.
class Events {
 public:
  Events(const Share& share, std::string to);
  ~Events();
  Events(const Events&) = delete;
  Events& operator=(const Events&) = delete;

  // Hands the data of each event to `take`, on this thread, until the share ends the stream or goes, `take` says false
  // or close() is called. `opened` is called first, once the share has the stream: what the page asks from then on, the
  // share answers as its window's. 200 when the stream was open, however it ended; else what the share refused it with,
  // and 503 when it has gone. Once.
  int read(const std::function<bool(const std::string&)>& take, const std::function<void()>& opened = {});
  // Ends read(), also one that has not started yet. From any thread.
  void close();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// A WebSocket of the share at `to`, for a server that passes a page's socket on. Text messages only.
class Socket {
 public:
  Socket(const Share& share, std::string to);
  ~Socket();
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  // False when the share has gone, or takes no WebSocket there. Once, before the others.
  bool open();
  // False once the socket is closed, also by a message the share didn't take in a few seconds: waits that long at most.
  // From any thread.
  bool send(const std::string& text);
  // The next message, on this thread; none once the share ends the socket or close() is called.
  std::optional<std::string> receive();
  // Ends receive(), and a send() that waits for the share to read. From any thread, and at once.
  void close();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace paperboat::shares
