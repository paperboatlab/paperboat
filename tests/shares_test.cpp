// The running share of a folder (src/shares): which sockets it takes for one, and what goes to it and comes back, with a
// stand-in share on a socket of its own. What a real share's socket takes is tested with the share (apps/share/test/).
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "paperboat/sha256.hpp"
#include "paperboat/shares/shares.hpp"

namespace fs = std::filesystem;
using nlohmann::json;
using namespace std::chrono_literals;
namespace shares = paperboat::shares;

namespace {

// A folder of its own in /tmp, where a socket's path is short enough.
struct Folder {
  fs::path path;
  Folder() {
    char made[] = "/tmp/pb-shares-XXXXXX";
    REQUIRE(::mkdtemp(made) != nullptr);
    path = fs::canonical(made);
    fs::create_directory(path / "hub");
    fs::create_directory(path / "runtime");
    fs::create_directory(path / "runtime" / "shares");
    REQUIRE(::chmod((path / "runtime" / "shares").c_str(), 0700) == 0);
  }
  ~Folder() { fs::remove_all(path); }
  fs::path runtime() const { return path / "runtime"; }
  fs::path hub() const { return path / "hub"; }
  // the socket of the share of `root` with the number `n`, as a share names it
  fs::path socket(int n, const fs::path& root) const {
    return path / "runtime" / "shares" / (paperboat::sha256_hex(root.string()).substr(0, 16) + "-" + std::to_string(n) + ".sock");
  }
  fs::path socket(int n = 1) const { return socket(n, hub()); }
};

json running(const fs::path& root, const std::string& hub = "h1") {
  return {{"version", 1}, {"hub", hub}, {"root", root.string()}, {"live", {{"malachite", {"md"}}, {"simplicial", {"psf"}}}}};
}

// What a share's socket answers: its hello at GET /, and at any other path what `answer` says.
struct StandIn {
  httplib::Server server;
  std::thread serving;
  std::mutex mutex;
  httplib::Request heard;
  std::function<void(httplib::Response&)> answer = [](httplib::Response& res) { res.set_content("{}", "application/json"); };
  std::function<void(httplib::ws::WebSocket&)> websocket;  // what a WebSocket is answered with
  json hello;
  std::chrono::milliseconds slow{0};

  StandIn(const fs::path& socket, json said) : hello(std::move(said)) {
    server.set_address_family(AF_UNIX);
    const auto take = [this](const httplib::Request& req, httplib::Response& res) {
      if (req.method == "GET" && req.target == "/") {
        std::this_thread::sleep_for(slow);
        return res.set_content(hello.dump(), "application/json");
      }
      const std::lock_guard lock(mutex);
      heard = req;
      answer(res);
    };
    server.Get(".*", take);
    server.Post(".*", take);
    server.WebSocket(".*", [this](const httplib::Request& req, httplib::ws::WebSocket& ws) {
      {
        const std::lock_guard lock(mutex);
        heard = req;
      }
      if (websocket) websocket(ws);
    });
    REQUIRE(server.bind_to_port(socket.string(), 80));
    REQUIRE(::chmod(socket.c_str(), 0600) == 0);
    serving = std::thread([this] { server.listen_after_bind(); });
    server.wait_until_ready();
  }
  ~StandIn() {
    server.stop();
    serving.join();
  }
  httplib::Request last() {
    const std::lock_guard lock(mutex);
    return heard;
  }
};

// The socket a killed share leaves behind: there, and nobody listens.
void left_behind(const fs::path& at) {
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  REQUIRE(fd >= 0);
  sockaddr_un name{};
  name.sun_family = AF_UNIX;
  at.string().copy(name.sun_path, sizeof name.sun_path - 1);
  REQUIRE(::bind(fd, reinterpret_cast<sockaddr*>(&name), sizeof name) == 0);
  REQUIRE(::chmod(at.c_str(), 0600) == 0);
  ::close(fd);
}

}  // namespace

TEST_CASE("the running share of a folder is found by its real path, with what is live there") {
  const Folder folder;
  const StandIn share(folder.socket(), running(folder.hub()));
  fs::create_directory_symlink(folder.hub(), folder.path / "link");
  const auto found = shares::find(folder.runtime(), folder.path / "link");
  REQUIRE(found);
  CHECK(found->hub == "h1");
  CHECK(found->root == folder.hub());
  CHECK(found->socket == folder.socket());
  CHECK(found->live == std::map<std::string, std::vector<std::string>>{{"malachite", {"md"}}, {"simplicial", {"psf"}}});
  CHECK_FALSE(shares::find(folder.runtime(), folder.path));
  CHECK_FALSE(shares::find(folder.runtime(), folder.path / "not there"));
  CHECK_FALSE(shares::find(folder.path / "no runtime folder", folder.hub()));
}

TEST_CASE("the last made is taken: one still starting, one of another folder and one that was killed are passed over") {
  const Folder folder;
  const StandIn first(folder.socket(1), running(folder.hub(), "first"));
  json starting = running(folder.hub(), "starting");
  starting.erase("live");
  const StandIn second(folder.socket(2), starting);
  const StandIn third(folder.socket(3), running(folder.path, "another folder"));
  left_behind(folder.socket(4));
  auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  CHECK(found->hub == "first");
  const StandIn fifth(folder.socket(10), running(folder.hub(), "tenth"));
  found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  CHECK(found->hub == "tenth");  // by number, not by name
}

TEST_CASE("a share that takes too long to say what it is for is none") {
  const Folder folder;
  StandIn share(folder.socket(), running(folder.hub()));
  share.slow = 1500ms;
  const auto before = std::chrono::steady_clock::now();
  CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));
  CHECK(std::chrono::steady_clock::now() - before < 1400ms);
}

TEST_CASE("what another could have made is no share: an open folder or socket, a link, a name no share gives") {
  const Folder folder;
  const fs::path doors = folder.runtime() / "shares";
  const StandIn share(folder.socket(), running(folder.hub()));
  REQUIRE(shares::find(folder.runtime(), folder.hub()));

  REQUIRE(::chmod(doors.c_str(), 0710) == 0);
  CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));
  REQUIRE(::chmod(doors.c_str(), 0700) == 0);
  REQUIRE(::chmod(folder.socket().c_str(), 0660) == 0);
  CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));

  // a link to a good socket elsewhere
  const Folder elsewhere;
  const StandIn linked(elsewhere.socket(1, folder.hub()), running(folder.hub(), "linked"));
  fs::create_symlink(elsewhere.socket(1, folder.hub()), folder.socket(2));
  CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));

  const std::string name = paperboat::sha256_hex(folder.hub().string()).substr(0, 16);
  for (const std::string& other : {name + ".sock", name + "-0.sock", name + "-01.sock", name + "-x.sock", name + "-1234567890.sock"}) {
    const StandIn odd(doors / other, running(folder.hub(), other));
    CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));
  }
}

TEST_CASE("another user's socket is no share") {
  const Folder folder;
  const StandIn share(folder.socket(), running(folder.hub()));
  REQUIRE(shares::find(folder.runtime(), folder.hub()));
  bool given = false;
  for (const char* const give : {"sudo -n chown nobody ", "podman unshare chown 33:33 "})
    if (!given) given = std::system((give + folder.socket().string() + " > /dev/null 2>&1").c_str()) == 0;
  if (!given) SKIP("neither sudo nor podman gives a file to another user");
  CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));
}

TEST_CASE("a request is passed on with what says what it is, never who sends it, and so is its answer back") {
  const Folder folder;
  StandIn share(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  share.answer = [](httplib::Response& res) {
    res.status = 409;
    res.set_header("Cache-Control", "no-store");
    res.set_header("X-Accel-Buffering", "no");
    res.set_header("Set-Cookie", "session=1");
    res.set_header("X-Paperboat-Server", "the share's");
    res.set_content(std::string("an answer\0with a zero", 21), "application/json");
  };
  std::string body("{\"a\":\"\0\"}", 9);
  body += std::string(3'000'000, 'x');
  const std::string to = "/simplicial/__paperboat/hub/live?hub=h1&path=a%20b%2Fc+d.psf";
  const std::map<std::string, std::string> sent = {
      {"Content-Type", "application/json"},
      {"Accept", "*/*"},
      {"Last-Event-ID", "7"},
      {"X-Paperboat-Page", "1"},
      // none of these: they say who sends it, or are for the server they came to
      {"X-Paperboat-Gateway", "a token"},
      {"X-Paperboat-Person-Id", "host"},
      {"X-Paperboat-Server", "this one's"},
      {"Cookie", "c=1"},
      {"Authorization", "Bearer x"},
      {"Origin", "http://127.0.0.1:1"},
  };
  const auto answer = shares::pass_on(*found, {"POST", to, sent, body});
  const httplib::Request heard = share.last();
  CHECK(heard.method == "POST");
  CHECK(heard.target == to);
  CHECK(heard.body == body);
  CHECK(heard.get_header_value("content-type") == "application/json");
  CHECK(heard.get_header_value("accept") == "*/*");
  CHECK(heard.get_header_value("last-event-id") == "7");
  CHECK(heard.get_header_value("x-paperboat-page") == "1");
  for (const char* const kept : {"x-paperboat-gateway", "x-paperboat-person-id", "x-paperboat-server", "cookie",
                                 "authorization", "origin"})
    CHECK_FALSE(heard.has_header(kept));
  CHECK(answer.status == 409);
  CHECK(answer.body == std::string("an answer\0with a zero", 21));
  CHECK(answer.headers == std::map<std::string, std::string>{
                              {"cache-control", "no-store"}, {"content-type", "application/json"}, {"x-accel-buffering", "no"}});

  share.answer = [](httplib::Response& res) { res.set_content("seen", "text/plain"); };
  const auto read = shares::pass_on(*found, {"GET", "/simplicial/__paperboat/hub/presence?hub=h1", {}, ""});
  CHECK(read.status == 200);
  CHECK(read.body == "seen");
  CHECK(share.last().method == "GET");
}

TEST_CASE("a share that has gone, or cuts its answer off, is answered 503") {
  const Folder folder;
  auto share = std::make_unique<StandIn>(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  const auto gone = [](const shares::Answer& answer) {
    return answer.status == 503 && answer.body.empty() &&
           answer.headers == std::map<std::string, std::string>{{"cache-control", "no-store"}};
  };
  share->answer = [](httplib::Response& res) {
    res.set_content_provider(1000, "text/plain", [](std::size_t, std::size_t, httplib::DataSink& sink) {
      sink.write("abc", 3);
      return false;  // and the connection closes
    });
  };
  CHECK(gone(shares::pass_on(*found, {"POST", "/simplicial/__paperboat/hub/live", {}, "{}"})));
  share.reset();
  CHECK(gone(shares::pass_on(*found, {"POST", "/simplicial/__paperboat/hub/live", {}, "{}"})));
  CHECK_FALSE(shares::find(folder.runtime(), folder.hub()));
}

// A stream that writes `pieces` one by one; with `stays`, it is then kept open till the stand-in stops.
void streams(StandIn& share, std::vector<std::string> pieces, std::atomic<bool>* stays = nullptr) {
  share.answer = [pieces = std::move(pieces), stays](httplib::Response& res) {
    res.set_chunked_content_provider("text/event-stream", [pieces, stays](std::size_t, httplib::DataSink& sink) {
      for (const std::string& piece : pieces) {
        sink.write(piece.data(), piece.size());
        std::this_thread::sleep_for(5ms);  // each a chunk of its own
      }
      while (stays && *stays && sink.is_writable()) std::this_thread::sleep_for(5ms);
      sink.done();
      return true;
    });
  };
}

TEST_CASE("each event of a stream is handed over as it comes, however it is cut") {
  const Folder folder;
  StandIn share(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  streams(share, {": connected\n\n", "data: {\"a\"", ":1}\n", "\nevent: x\nid: 3\ndata:two\r\ndata:  lines\r\n\r\n",
                  "data: left unfinished\n"});
  shares::Events events(*found, "/articula/live/events?window=w&actor=host");
  std::vector<std::string> heard;
  CHECK(events.read(
            [&](const std::string& data) {
              heard.push_back(data);
              return true;
            },
            [&] { heard.push_back("opened"); }) == 200);
  CHECK(heard == std::vector<std::string>{"opened", R"({"a":1})", "two\n lines"});
  CHECK(share.last().target == "/articula/live/events?window=w&actor=host");
  CHECK(share.last().get_header_value("accept") == "text/event-stream");
}

TEST_CASE("a stream is left when the reader has enough, or closed from another thread, also before it was read") {
  const Folder folder;
  StandIn share(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  std::atomic<bool> stays{true};
  streams(share, {"data: one\n\ndata: two\n\n"}, &stays);
  int heard = 0;
  CHECK(shares::Events(*found, "/articula/live/events").read([&](const std::string&) { return ++heard < 1; }) == 200);
  CHECK(heard == 1);

  // nothing more comes: only close() ends the read
  streams(share, {": connected\n\n"}, &stays);
  shares::Events silent(*found, "/articula/live/events");
  std::atomic<bool> opened{false}, ended{false};
  std::thread reading([&] {
    silent.read([](const std::string&) { return true; }, [&] { opened = true; });
    ended = true;
  });
  std::this_thread::sleep_for(200ms);
  CHECK(opened);  // said before any event
  CHECK_FALSE(ended);
  silent.close();
  reading.join();

  shares::Events closed(*found, "/articula/live/events");
  closed.close();
  CHECK(closed.read([](const std::string&) { return true; }) == 503);
  stays = false;
}

TEST_CASE("a stream the share refuses says so; one of a share that went is 503") {
  const Folder folder;
  auto share = std::make_unique<StandIn>(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  share->answer = [](httplib::Response& res) { res.status = 403; };
  const auto none = [](const std::string&) { return false; };
  bool opened = false;
  CHECK(shares::Events(*found, "/articula/live/events").read(none, [&] { opened = true; }) == 403);
  CHECK_FALSE(opened);
  share.reset();
  CHECK(shares::Events(*found, "/articula/live/events").read(none) == 503);
}

TEST_CASE("a socket of the share takes messages both ways, until either end closes it") {
  const Folder folder;
  StandIn share(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  share.websocket = [](httplib::ws::WebSocket& ws) {
    std::string said;
    while (ws.read(said)) {
      if (said == "go") break;
      ws.send("heard " + said);
    }
    ws.close();
  };
  shares::Socket socket(*found, "/articula/live/socket?window=w");
  CHECK_FALSE(socket.send("too soon"));
  REQUIRE(socket.open());
  const std::string large(200'000, 'x');
  REQUIRE(socket.send(large));
  CHECK(socket.receive() == "heard " + large);
  // after the echo: the stand-in notes the request once it has answered the upgrade, so open() can be back before that
  CHECK(share.last().target == "/articula/live/socket?window=w");
  REQUIRE(socket.send("go"));
  CHECK_FALSE(socket.receive());
  CHECK_FALSE(socket.receive());

  shares::Socket quiet(*found, "/articula/live/socket?window=w");
  REQUIRE(quiet.open());
  std::atomic<bool> ended{false};
  std::thread reading([&] {
    CHECK_FALSE(quiet.receive());
    ended = true;
  });
  std::this_thread::sleep_for(200ms);
  CHECK_FALSE(ended);
  const auto before = std::chrono::steady_clock::now();
  quiet.close();
  reading.join();
  CHECK(std::chrono::steady_clock::now() - before < 3s);
  CHECK_FALSE(quiet.send("after"));
}

TEST_CASE("a socket stays open while the share says nothing for longer than one read waits") {
  const Folder folder;
  StandIn share(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  share.websocket = [](httplib::ws::WebSocket& ws) {
    std::this_thread::sleep_for(2500ms);
    ws.send("still here");
    std::string said;
    while (ws.read(said)) ws.send("heard " + said);
  };
  shares::Socket socket(*found, "/articula/live/socket?window=w");
  REQUIRE(socket.open());
  CHECK(socket.receive() == "still here");
  REQUIRE(socket.send("and now"));
  CHECK(socket.receive() == "heard and now");
}

TEST_CASE("a share that has stopped reading holds up neither close() nor, for long, send()") {
  const Folder folder;
  std::atomic<bool> done{false};
  StandIn share(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  share.websocket = [&done](httplib::ws::WebSocket&) {
    while (!done) std::this_thread::sleep_for(10ms);
  };
  // however the case ends, the stand-in's threads are let go before it waits for them
  const std::unique_ptr<std::atomic<bool>, void (*)(std::atomic<bool>*)> let(&done, [](std::atomic<bool>* at) { *at = true; });
  const std::string large(200'000, 'x');
  const auto since = [](std::chrono::steady_clock::time_point then) { return std::chrono::steady_clock::now() - then; };

  shares::Socket closed(*found, "/articula/live/socket?window=w");
  REQUIRE(closed.open());
  std::atomic<int> taken{0};
  std::thread sending([&] {
    while (closed.send(large)) ++taken;
  });
  // until it stands: what the socket holds is full, and a send() waits
  for (int before = -1; before != taken;) {
    before = taken;
    std::this_thread::sleep_for(200ms);
  }
  auto from = std::chrono::steady_clock::now();
  closed.close();
  CHECK(since(from) < 1s);
  sending.join();
  CHECK(since(from) < 1s);

  shares::Socket stuck(*found, "/articula/live/socket?window=w");
  REQUIRE(stuck.open());
  from = std::chrono::steady_clock::now();
  while (stuck.send(large)) REQUIRE(since(from) < 20s);
  CHECK(since(from) < 20s);
  CHECK_FALSE(stuck.receive());  // closed by the message it couldn't finish
}

TEST_CASE("no socket where the share takes none, or has gone") {
  const Folder folder;
  auto share = std::make_unique<StandIn>(folder.socket(), running(folder.hub()));
  const auto found = shares::find(folder.runtime(), folder.hub());
  REQUIRE(found);
  shares::Socket refused(*found, "/articula/elsewhere");
  share->server.set_pre_routing_handler([](const httplib::Request& req, httplib::Response& res) {
    if (req.path != "/articula/elsewhere") return httplib::Server::HandlerResponse::Unhandled;
    res.status = 403;
    return httplib::Server::HandlerResponse::Handled;
  });
  CHECK_FALSE(refused.open());
  CHECK_FALSE(refused.receive());
  share.reset();
  CHECK_FALSE(shares::Socket(*found, "/articula/live/socket").open());
}
