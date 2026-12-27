// The running `paperboat share` of a folder, for an app's own server to pass its page's live requests on to: in C++ what
// paperboat-collab's share.ts does for the Node apps, with the same rules. A share listens on a Unix socket in
// Paperboat's runtime folder, `shares/<name of the folder>-<number>.sock`, which only the user who shares can open, so
// nothing sent there says who sends it: it is the host. An app without a share finds none and works as ever. On Windows
// none is ever found.
#pragma once

#include <filesystem>
#include <map>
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

}  // namespace paperboat::shares
