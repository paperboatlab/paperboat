#pragma once
// The relay of an app server's pages to the pbr service (paperboat's docs/pbr/api.md 1.1): what `pbrRelay` of the kit is
// in Node. A page asks its own server under /__paperboat/pbr/, and reaches the folder or hub that the server has open and
// no other: the page's `root` is replaced by it, `roots` is refused, and of the kept runs only the app's own are reached.
//
//   paperboat::pbr::Relay relay(client, {.open = [&] { return Relay::Open{hub, writable}; }, .spool = "simplicial"});
//   if (Relay::serves(request.target)) return send(relay.answer({...}));   // send reads the answer as it comes
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "paperboat/pbr/client.hpp"

namespace paperboat::pbr {

class Relay {
 public:
  static constexpr std::string_view kRoute = "/__paperboat/pbr/";

  struct Open {
    std::filesystem::path folder;
    bool write = true;  // false: an example, or a hub that is only read
    std::vector<std::string> readonly_paths = {};  // of this folder, never written, beside the relay's own
  };
  struct Options {
    std::function<std::optional<Open>()> open;                // what the server has open now; none: every route is 404
    std::vector<std::string> readonly_paths = {".paperboat"};  // never written, whatever `write` says
    std::string spool = {};                                   // the app whose kept runs its pages may reach; empty: none
    // A page only reads and saves a kept run that it names: a shared hub's guest, who has the name from the app. It is
    // told of no other, and none is written, changed or removed.
    bool runs_by_name = false;
  };
  struct Request {
    std::string method;
    std::string target;     // as the page sent it: the path and the query
    Headers headers;        // names in lower case
    std::string body = {};  // whole
    std::uint16_t port = 0;  // the server's, which the page's Host must name; 0 is never named
    // In a shared hub, the name of the person a request is from, when the server's own sign-in check says who it is: an
    // edit's mark then says that name. What a page says of itself in a header never passes.
    std::string person = {};
  };

  Relay(Client client, Options options);
  ~Relay();  // the folder is let go of
  Relay(const Relay&) = delete;
  Relay& operator=(const Relay&) = delete;

  // Whether a request is the relay's: ask first in the server's handler.
  static bool serves(std::string_view target);

  // The answer to the page, one that says why when the relay or the service refuses. Its headers are the page's to have;
  // its body is read as it comes, and its trailers may follow a body sent in chunks. Safe to call from several threads.
  ServiceAnswer answer(const Request& request);

 private:
  struct Registered {
    std::string key, id;
  };
  std::string root_of(const Open& open);
  void forget_if_gone(const std::string& id);

  Client client_;
  Options options_;
  std::mutex mutex_;
  std::optional<Registered> registered_;
};

}  // namespace paperboat::pbr
