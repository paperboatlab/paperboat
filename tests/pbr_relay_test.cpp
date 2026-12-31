// paperboat::pbr::Client and Relay (src/pbr/client.cpp, relay.cpp) against a stand-in for the pbr service, which says what
// it was asked: a page's request reaches the folder the server has open and no other, its app's kept runs only, from the
// server's own host; an answer that broke off is never a whole one. The same rules as the kit's pbrRelay is held to
// (paperboat-ui, test/pbr/relay.test.ts). Against the service itself: pbr_service_test.cpp.
#include <paperboat/pbr/relay.hpp>

#include "../src/lib/posix.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <random>
#include <set>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <sys/un.h>

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace {

struct Asked {
  std::string method, target, body;
  pbr::Headers headers;
};

std::string http(int status, const std::string& headers, const std::string& body) {
  return "HTTP/1.1 " + std::to_string(status) + " x\r\ncontent-length: " + std::to_string(body.size()) + "\r\n" + headers + "\r\n" + body;
}

std::string missing(const std::string& message) {
  return http(404, "content-type: application/json\r\n", json{{"error", {{"code", "missing"}, {"message", message}}}}.dump());
}

// A stand-in for the service: it registers, lists and drops roots r1, r2, ..., answers a root it does not hold as the
// service does, and echoes what else it is asked, unless `special` has bytes of its own for it.
struct StandIn {
  fs::path dir, socket;
  std::function<std::optional<std::string>(const Asked&)> special;
  std::atomic<bool> hold = false;  // the connection is held after an answer until the client leaves
  std::atomic<int> left = 0;       // how many clients left one so

  StandIn() : dir(fs::temp_directory_path() / ("pbr-relay-" + std::to_string(std::random_device{}()))), socket(dir / "pbr.sock") {
    fs::create_directories(dir);
    start();
  }
  ~StandIn() {
    stop();
    std::error_code ec;
    fs::remove_all(dir, ec);
  }

  void start() {
    sockaddr_un at{};
    at.sun_family = AF_UNIX;
    std::strncpy(at.sun_path, socket.c_str(), sizeof at.sun_path - 1);
    listener_ = paperboat::posix::unix_socket();
    REQUIRE(::bind(listener_, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0);
    REQUIRE(::listen(listener_, 16) == 0);
    done_ = false;
    thread_ = std::thread([this] { serve(); });
  }
  void stop() {
    if (!thread_.joinable()) return;
    done_ = true;
    try {
      pbr::Client(socket).wait();  // wakes its accept
    } catch (const pbr::Error&) {
    }
    thread_.join();
    ::close(listener_);
    fs::remove(socket);
    held_.clear();
  }

  std::vector<Asked> asked() {
    std::lock_guard lock(mutex_);
    return asked_;
  }
  Asked last() { return asked().back(); }
  int registrations() {
    int n = 0;
    for (const auto& a : asked()) n += a.method == "POST" && a.target == "/pbr/0/roots";
    return n;
  }
  std::set<std::string> held() {
    std::lock_guard lock(mutex_);
    return held_;
  }
  void forget() {
    std::lock_guard lock(mutex_);
    held_.clear();
  }

 private:
  void serve() {
    for (;;) {
      const int fd = paperboat::posix::accept_cloexec(listener_);
      if (done_) {
        ::close(fd);
        return;
      }
      if (const auto r = read(fd)) {
        const std::string out = answer(*r);
        (void)::send(fd, out.data(), out.size(), MSG_NOSIGNAL);
        char byte = 0;
        if (hold && ::recv(fd, &byte, 1, 0) == 0) ++left;
      }
      ::close(fd);
    }
  }
  static std::optional<Asked> read(int fd) {
    std::string all;
    std::size_t head = 0, body = 0;
    for (;;) {
      char piece[4096];
      const ssize_t n = ::recv(fd, piece, sizeof piece, 0);
      if (n <= 0) return std::nullopt;
      all.append(piece, static_cast<std::size_t>(n));
      if (!head && all.find("\r\n\r\n") != std::string::npos) {
        head = all.find("\r\n\r\n") + 4;
        if (const auto at = all.find("content-length: "); at < head) body = std::stoul(all.substr(at + 16));
      }
      if (head && all.size() >= head + body) break;
    }
    Asked out;
    out.method = all.substr(0, all.find(' '));
    out.target = all.substr(out.method.size() + 1, all.find(' ', out.method.size() + 1) - out.method.size() - 1);
    for (std::size_t at = all.find("\r\n") + 2; at + 2 < head;) {
      const auto colon = all.find(": ", at), end = all.find("\r\n", at);
      out.headers[all.substr(at, colon - at)] = all.substr(colon + 2, end - colon - 2);
      at = end + 2;
    }
    out.body = all.substr(head);
    return out;
  }
  std::string answer(const Asked& r) {
    std::lock_guard lock(mutex_);
    asked_.push_back(r);
    const std::string roots = "/pbr/0/roots";
    if (r.target == roots && r.method == "GET") {
      json listed = json::array();
      for (const auto& id : held_) listed.push_back({{"root", id}});
      return http(200, "", json{{"roots", listed}}.dump());
    }
    if (r.target == roots) {
      if (r.body.find("/gone\"") != std::string::npos) return missing("no folder");
      const std::string id = "r" + std::to_string(++numbered_);
      held_.insert(id);
      return http(200, "", json{{"root", id}}.dump());
    }
    if (r.target.starts_with(roots + "/")) return held_.erase(r.target.substr(roots.size() + 1)), http(200, "", "{}");
    if (const auto at = r.target.find("root=r"); at != std::string::npos && !held_.contains(r.target.substr(at + 5))) return missing("no root");
    if (special)
      if (const auto own = special(r)) return *own;
    return http(200, "content-type: application/json\r\netag: \"sha256:1\"\r\nx-hidden: no\r\n", json{{"url", r.target}}.dump());
  }

  int listener_ = -1, numbered_ = 0;
  std::atomic<bool> done_ = false;
  std::thread thread_;
  std::mutex mutex_;
  std::vector<Asked> asked_;
  std::set<std::string> held_;
};

// An app's server with the relay in front, on port 4321.
struct App {
  std::optional<pbr::Relay::Open> open = pbr::Relay::Open{"/home/me/hub", true};
  pbr::Relay relay;
  explicit App(const fs::path& socket, const std::string& spool = {}, std::function<void()> start = {}, bool runs_by_name = false)
      : relay(pbr::Client(socket, std::move(start)), {.open = [this] { return open; }, .spool = spool, .runs_by_name = runs_by_name}) {}

  static pbr::Relay::Request request(const std::string& target, const std::string& method = "GET", pbr::Headers headers = {}, const std::string& body = {}) {
    headers.try_emplace("host", "127.0.0.1:4321");
    return {.method = method, .target = "/__paperboat/pbr/" + target, .headers = std::move(headers), .body = body, .port = 4321};
  }
  pbr::ServiceAnswer ask(const std::string& target, const std::string& method = "GET", const pbr::Headers& headers = {}, const std::string& body = {}) {
    return relay.answer(request(target, method, headers, body));
  }
};

std::string url_of(pbr::ServiceAnswer answer) {
  CHECK(answer.status == 200);
  return json::parse(answer.rest())["url"];
}

// An answer the relay gave itself: its status and code.
std::pair<int, std::string> refusal(pbr::ServiceAnswer answer) {
  const int status = answer.status;
  return {status, json::parse(answer.rest())["error"]["code"]};
}

}  // namespace

TEST_CASE("pbr relay: the page's root is replaced by the server's folder, registered once", "[pbr-relay]") {
  StandIn service;
  App app(service.socket);
  CHECK(pbr::Relay::serves("/__paperboat/pbr/head?path=a"));
  CHECK_FALSE(pbr::Relay::serves("/api/file"));

  auto head = app.ask("head?path=runs%2Fa.pbr&root=r99&root=other&r%6fot=third", "GET", {{"cookie", "secret=1"}, {"if-match", "\"x\""}});
  CHECK(head.headers == pbr::Headers{{"content-length", head.headers["content-length"]}, {"content-type", "application/json"}, {"etag", "\"sha256:1\""}, {"x-content-type-options", "nosniff"}});
  CHECK(url_of(std::move(head)) == "/pbr/0/head?path=runs%2Fa.pbr&root=r1");
  const auto asked = service.asked();
  REQUIRE(asked.size() == 2);
  CHECK(json::parse(asked[0].body) == json{{"dir", "/home/me/hub"}, {"write", true}, {"readonly_paths", {".paperboat"}}});
  CHECK(asked[0].headers.at("paperboat-pbr") == "0");
  CHECK_FALSE(asked[1].headers.contains("cookie"));
  CHECK(asked[1].headers.at("if-match") == "\"x\"");

  // a query is read as a browser writes it and written anew: what could be read in two ways goes on in one
  CHECK(url_of(app.ask("find?dir=a+b%26c&&q&path=%u0072%zz%C3%A9")) == "/pbr/0/find?dir=a%20b%26c&q=&path=%25u0072%25zz%C3%A9&root=r1");
  CHECK(service.registrations() == 1);
}

TEST_CASE("pbr relay: roots, other routes and another host are refused", "[pbr-relay]") {
  StandIn service;
  App app(service.socket);
  for (const char* route : {"roots", "roots/r1"})
    for (const char* method : {"GET", "POST", "DELETE"}) CHECK(refusal(app.ask(route, method)) == std::pair{403, std::string("refused")});
  for (const char* route : {"", "a%2e%2e/b", "../b", "/roots", "a//b", "a/", "%72oots"}) CHECK(refusal(app.ask(route)) == std::pair{404, std::string("missing")});
  CHECK(refusal(app.ask("head", "CONNECT")).first == 404);
  for (const char* host : {"evil.example", "evil.example:4321", "127.0.0.1", "127.0.0.1:43210", "127.0.0.1:4322", "localhost.evil:4321", "[::1]", ""})
    CHECK(refusal(app.ask("head", "GET", {{"host", host}})) == std::pair{421, std::string("refused")});
  auto nameless = App::request("head");
  nameless.headers.clear();
  CHECK(app.relay.answer(nameless).status == 421);
  auto unknown = App::request("head");
  unknown.port = 0;
  CHECK(app.relay.answer(unknown).status == 421);
  CHECK(service.asked().empty());
  for (const char* host : {"localhost:4321", "LOCALHOST:4321", "[::1]:4321"}) CHECK(app.ask("head", "GET", {{"host", host}}).status == 200);
  auto plain = App::request("head", "GET", {{"host", "localhost"}});
  plain.port = 80;
  CHECK(app.relay.answer(plain).status == 200);
}

TEST_CASE("pbr relay: another folder is another root, and an example's is not written", "[pbr-relay]") {
  StandIn service;
  {
    App app(service.socket);
    CHECK(app.ask("head").status == 200);
    app.open = {"/home/me/example", false};
    CHECK(url_of(app.ask("head?path=a.pbr")) == "/pbr/0/head?path=a.pbr&root=r2");
    CHECK(service.held() == std::set<std::string>{"r2"});
    json registered;
    for (const auto& a : service.asked())
      if (a.method == "POST") registered = json::parse(a.body);
    CHECK(registered == json{{"dir", "/home/me/example"}, {"write", false}, {"readonly_paths", {".paperboat"}}});
    // the folder's own paths beside the server's: what a guest may not write, say, which can change while it is open
    app.open = {"/home/me/example", true, {"packages"}};
    CHECK(url_of(app.ask("head?path=a.pbr")) == "/pbr/0/head?path=a.pbr&root=r3");
    CHECK(service.held() == std::set<std::string>{"r3"});
    for (const auto& a : service.asked())
      if (a.method == "POST") registered = json::parse(a.body);
    CHECK(registered == json{{"dir", "/home/me/example"}, {"write", true}, {"readonly_paths", {".paperboat", "packages"}}});
    app.open = {"/home/me/gone", true};  // the service's own refusal of a folder reaches the page
    CHECK(refusal(app.ask("head")) == std::pair{404, std::string("missing")});
    app.open = std::nullopt;
    CHECK(refusal(app.ask("head")) == std::pair{404, std::string("missing")});
    app.open = {"/home/me/hub", true};
    CHECK(app.ask("head").status == 200);
  }
  CHECK(service.held().empty());  // the last one is let go of with the relay
}

TEST_CASE("pbr relay: of the kept runs only this app's are reached, by query or by body", "[pbr-relay]") {
  StandIn service;
  App app(service.socket, "simplicial");
  CHECK(url_of(app.ask("find?root=spool%3Asimplicial")) == "/pbr/0/find?root=spool%3Asimplicial");
  CHECK(url_of(app.ask("find?root=spool%3Aarticula")) == "/pbr/0/find?root=r1");
  CHECK(url_of(app.ask("find?root=r9&root=spool%3Asimplicial")) == "/pbr/0/find?root=r1");
  const auto post = [&](const std::string& route, const std::string& body) { return app.ask(route, "POST", {{"paperboat-pbr", "0"}}, body); };
  const std::string own = R"({"spool":"simplicial","keep":3})";
  CHECK(url_of(post("write", own)) == "/pbr/0/write");  // a kept run's write takes no root
  CHECK(service.last().body == own);
  CHECK(url_of(post("write", R"({"path":"a.pbr"})")) == "/pbr/0/write?root=r1");
  CHECK(url_of(post("subset", R"({"source":{"spool":"simplicial","run":"a"},"to":{"name":"a"}})")) == "/pbr/0/subset?root=r1");

  const auto n = service.asked().size();
  for (const char* spool : {"\"articula\"", "3", "null", "[\"simplicial\"]", "\"\"", "\"Simplicial\""}) {
    INFO(spool);
    const std::string names = "{\"spool\":" + std::string(spool) + ",\"run\":\"a\"}";
    CHECK(refusal(post("write", names)) == std::pair{403, std::string("refused")});
    CHECK(refusal(post("subset", "{\"source\":" + names + "}")) == std::pair{403, std::string("refused")});
    CHECK(refusal(post("export", "{\"source\":" + names + "}")) == std::pair{403, std::string("refused")});
  }
  for (const char* text : {"{", "\xEF\xBB\xBF{}", "x", "[]", "null", "{} {}", "{\"path\":\"\xFF\"}"}) {
    INFO(text);
    for (const char* route : {"write", "subset", "export"}) CHECK(refusal(post(route, text)) == std::pair{422, std::string("invalid")});
  }
  CHECK(refusal(post("write", std::string(std::size_t{9} << 20, 'x'))) == std::pair{413, std::string("limit")});
  CHECK(service.asked().size() == n);  // nothing of them reached the service

  App none(service.socket);
  CHECK(url_of(none.ask("find?root=spool%3Asimplicial")) == "/pbr/0/find?root=r2");
  CHECK(url_of(none.ask("find?root=spool%3A")) == "/pbr/0/find?root=r2");
  CHECK(refusal(none.ask("write", "POST", {}, R"({"spool":""})")).first == 403);
}

TEST_CASE("pbr relay: with runs by name alone, a kept run is read and saved by its name and nothing else", "[pbr-relay]") {
  StandIn service;
  App app(service.socket, "simplicial-lab", {}, true);
  const std::string run = "path=a.pbr&root=spool%3Asimplicial-lab";
  const auto post = [&](const std::string& route, const std::string& body) { return app.ask(route, "POST", {{"paperboat-pbr", "0"}}, body); };
  CHECK(url_of(app.ask("results/signals?" + run)) == "/pbr/0/results/signals?" + run);
  CHECK(url_of(app.ask("export?as=pbr&" + run)) == "/pbr/0/export?as=pbr&" + run);
  // a page asks what the service serves with the root of the runs it reads
  CHECK(url_of(app.ask("hello?root=spool%3Asimplicial-lab")) == "/pbr/0/hello?root=spool%3Asimplicial-lab");
  CHECK(url_of(post("subset", R"({"source":{"spool":"simplicial-lab","run":"a.pbr"},"to":{"path":"b.pbr"}})")) == "/pbr/0/subset?root=r1");

  const auto n = service.asked().size();
  const std::pair refused{403, std::string("refused")};
  for (const char* list : {"find?root=spool%3Asimplicial-lab", "events?root=spool%3Asimplicial-lab", "find?dir=a&path=a&root=spool%3Asimplicial-lab",
                           "events?path=a.pbr&root=spool%3Asimplicial-lab", "head?path=&root=spool%3Asimplicial-lab", "compare?a=a&b=b&root=spool%3Asimplicial-lab"}) {
    INFO(list);
    CHECK(refusal(app.ask(list)) == refused);
  }
  CHECK(refusal(app.ask("runs?" + run, "DELETE", {{"paperboat-pbr", "0"}})) == refused);
  CHECK(refusal(app.ask("file?" + run, "PATCH", {{"paperboat-pbr", "0"}}, R"({"app":"a","title":"T"})")) == refused);
  CHECK(refusal(post("heads?root=spool%3Asimplicial-lab", R"({"paths":["a.pbr"]})")) == refused);
  CHECK(refusal(post("write/w1/finish?" + run, "{}")) == refused);
  CHECK(refusal(post("write", R"({"spool":"simplicial-lab","keep":3})")) == refused);
  CHECK(service.asked().size() == n);
  // its folder is as before
  CHECK(url_of(app.ask("find")) == "/pbr/0/find?root=r1");
  CHECK(url_of(post("write", R"({"path":"a.pbr"})")) == "/pbr/0/write?root=r1");
}

TEST_CASE("pbr relay: only the server's own word names a person, and only the page's that it writes", "[pbr-relay]") {
  StandIn service;
  App app(service.socket);
  const pbr::Headers forged = {{"x-paperboat-person-name", "the%20host"}};
  CHECK(app.ask("head", "GET", forged).status == 200);
  CHECK_FALSE(service.last().headers.contains("x-paperboat-person-name"));
  auto named = App::request("head", "GET", forged);
  named.person = "Zoë 李\r\nroot: r9";
  CHECK(app.relay.answer(named).status == 200);
  CHECK(service.last().headers.at("x-paperboat-person-name") == "Zo%C3%AB%20%E6%9D%8E%0D%0Aroot%3A%20r9");

  // Paperboat-Pbr says that a write is the page's own and no form's from another site: the relay does not say it for it
  CHECK(app.ask("edit?path=a.pbr", "POST", {}, "{}").status == 200);
  CHECK_FALSE(service.last().headers.contains("paperboat-pbr"));
  CHECK_FALSE(service.last().headers.contains("content-type"));
  CHECK(app.ask("edit?path=a.pbr", "POST", {{"paperboat-pbr", "0"}, {"content-type", "text/csv"}}, "{}").status == 200);
  CHECK(service.last().headers.at("paperboat-pbr") == "0");
  CHECK(service.last().headers.at("content-type") == "text/csv");
}

TEST_CASE("pbr relay: a part's hash trailer and an event stream pass through, and a page that leaves ends the stream", "[pbr-relay]") {
  StandIn service;
  App app(service.socket);
  service.special = [&](const Asked& r) -> std::optional<std::string> {
    const std::string part = "HTTP/1.1 200 OK\r\nTrailer: Paperboat-Hash\r\nTransfer-Encoding: chunked\r\nContent-Type: text/csv\r\n\r\n";
    if (r.method == "HEAD") return part;
    if (r.target.starts_with("/pbr/0/part")) return part + "4\r\nt,x\n\r\nA;q=1\r\n0123456789\r\n0\r\nPaperboat-Hash: sha256:abc\r\n\r\n";
    if (r.target.starts_with("/pbr/0/events")) {
      service.hold = true;
      return "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: text/event-stream\r\n\r\n9\r\n: hello\n\n\r\n";
    }
    if (r.target.starts_with("/pbr/0/limits")) return "";
    return std::nullopt;
  };
  auto part = app.ask("part?path=a.pbr");
  CHECK(part.headers == pbr::Headers{{"content-type", "text/csv"}, {"trailer", "Paperboat-Hash"}, {"x-content-type-options", "nosniff"}});
  CHECK(part.rest() == "t,x\n0123456789");
  CHECK(part.trailers() == pbr::Headers{{"paperboat-hash", "sha256:abc"}});
  auto head = app.ask("part?path=a.pbr", "HEAD");
  CHECK(head.status == 200);
  CHECK_FALSE(head.headers.contains("trailer"));
  CHECK(head.rest().empty());
  CHECK(refusal(app.ask("limits")) == std::pair{502, std::string("io")});

  std::string piece;
  {
    auto events = app.ask("events");
    REQUIRE(events.next(piece));
    CHECK(piece == ": hello\n\n");
  }
  for (int i = 0; i < 100 && service.left < 1; ++i) std::this_thread::sleep_for(20ms);
  CHECK(service.left == 1);
  auto events = app.ask("events");
  REQUIRE(events.next(piece));
  std::thread leaves([&] {
    std::this_thread::sleep_for(50ms);
    events.stop();
  });
  CHECK_THROWS_AS(events.next(piece), pbr::Error);  // it waited for the next one
  leaves.join();
}

TEST_CASE("pbr relay: a missing file keeps the root; one the service forgot is registered again", "[pbr-relay]") {
  StandIn service;
  service.special = [](const Asked& r) { return r.target.find("path=no.pbr") == std::string::npos ? std::nullopt : std::optional(missing("no file")); };
  App app(service.socket);
  for (int i = 0; i < 3; ++i) CHECK(app.ask("head?path=no.pbr").status == 404);
  CHECK(app.ask("head?path=a.pbr").status == 200);
  CHECK(service.registrations() == 1);
  service.forget();
  CHECK(app.ask("head?path=a.pbr").status == 404);
  CHECK(app.ask("head?path=a.pbr").status == 200);
  CHECK(service.registrations() == 2);

  service.stop();  // another service on the same socket
  CHECK(refusal(app.ask("head?path=a.pbr")) == std::pair{502, std::string("io")});
  service.start();
  CHECK(url_of(app.ask("head?path=a.pbr")) == "/pbr/0/head?path=a.pbr&root=r3");
}

TEST_CASE("pbr client: paperboatd is started when nothing listens, and waited for", "[pbr-relay]") {
  StandIn service;
  service.stop();
  int started = 0;
  std::thread late;
  App app(service.socket, "articula", [&] {
    ++started;
    late = std::thread([&] {
      std::this_thread::sleep_for(150ms);
      service.start();
    });
  });
  CHECK(app.ask("find?root=spool%3Aarticula").status == 200);
  late.join();
  CHECK(app.ask("head").status == 200);
  CHECK(started == 1);

  CHECK_THROWS_AS(pbr::Client(service.dir / "none.sock").take({"GET", "hello"}), pbr::Error);
  CHECK_THROWS_AS(pbr::Client(service.dir / std::string(200, 'x')).take({"GET", "hello"}), pbr::Error);
  pbr::Client failing(service.dir / "none.sock", [] { throw pbr::Error("paperboatd not found"); });
  CHECK_THROWS_AS(failing.wait(), pbr::Error);
}

TEST_CASE("pbr client: an answer that broke off or is not HTTP is never taken for a whole one", "[pbr-relay]") {
  StandIn service;
  std::string bytes;
  service.special = [&](const Asked&) { return std::optional(bytes); };
  const pbr::Client client(service.socket);
  const std::string ok = "HTTP/1.1 200 OK\r\n", chunked = ok + "transfer-encoding: chunked\r\n\r\n";
  for (const std::string& b : {ok, std::string("HTTP/1.1 200"), ok + "content-length: 5\r\n\r\nabc", ok + "content-length: -5\r\n\r\nabc", ok + "content-length: \r\n\r\n",
                               ok + "content-length: 18446744073709551616\r\n\r\nabc", ok + "\r\nabc", ok + "transfer-encoding: gzip\r\n\r\nabc", ok + "no colon\r\n\r\n",
                               chunked + "3\r\nabc\r\n", chunked + "3\r\nabcd\r\n0\r\n\r\n", chunked + "3\r\nabc\r\n0\r\n", chunked + "x\r\nabc\r\n0\r\n\r\n",
                               chunked + "\r\nabc\r\n0\r\n\r\n", chunked + "fffffffffffffffff\r\nabc", std::string("HTTP/2 200 OK\r\n\r\n"), std::string("SSH-2.0-x\r\n"), ok + "a: " + std::string(70000, 'x') + "\r\n\r\n"}) {
    INFO(b.substr(0, 80));
    bytes = b;
    CHECK_THROWS_AS(client.take({"GET", "hello"}), pbr::Error);
  }
  bytes = "HTTP/1.1 100 Continue\r\n\r\n" + chunked + "3\r\nabc\r\n0\r\n\r\n";
  CHECK(client.take({"GET", "hello"}) == "abc");
  CHECK_THROWS_AS(client.take({"GET", "hello"}, 2), pbr::Error);
  bytes = "HTTP/1.1 204 No Content\r\n\r\n";
  CHECK(client.take({"DELETE", "write/1"}).empty());
  bytes = missing("no file");
  try {
    client.take({"GET", "head", {{"path", "a.pbr"}}});
    FAIL("a 404 is a refusal");
  } catch (const pbr::ServiceError& e) {
    CHECK(e.status == 404);
    CHECK(e.code == "missing");
    CHECK(std::string(e.what()) == "no file");
  }
  bytes = http(500, "", "oops");
  try {
    client.take({"GET", "hello"});
    FAIL("a 500 is a refusal");
  } catch (const pbr::ServiceError& e) {
    CHECK(e.code == "io");
  }

  // nothing a caller gives can end a line early
  CHECK_THROWS_AS(client.ask({"GET", "head HTTP/1.1"}), pbr::Error);
  CHECK_THROWS_AS(client.ask({"get", "head"}), pbr::Error);
  CHECK_THROWS_AS(client.ask({"GET", "head", {}, {{"range", "bytes=0-1\r\nx: y"}}}), pbr::Error);
  CHECK_THROWS_AS(client.ask({"GET", "head", {}, {{"x: y\r\nz", "1"}}}), pbr::Error);
}
