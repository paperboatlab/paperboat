// paperboat-pbr: the pbr service, `paperboat-pbr/0` (docs/pbr/api.md), HTTP/1.1 on a Unix socket and never a TCP port.
// paperboatd starts it beside its control socket, watches it and stops it with itself (the plan's open question 1,
// settled: a helper process, so a damaged or hostile file can crash or stall only the helper, never the runtimes
// paperboatd holds).
//
//   paperboat-pbr --socket PATH [--parent FD] [--version]
//
// --parent: a socket to paperboatd. The service says on it how many clients it has ("clients N\n": its open
// connections and its unfinished writes), which paperboatd counts against its idle exit, and the events of the files
// it writes ("event {…}\n"), which paperboatd passes to its subscribers; when paperboatd goes, the socket closes and
// the service stops. paperboatd says on it which leases have a socket of their own (doors.hpp).
#include "../lib/posix.hpp"
#include "doors.hpp"
#include "reach.hpp"
#include "service.hpp"

#include <paperboat/sandbox.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <utility>

#include <httplib.h>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef PAPERBOAT_VERSION
#define PAPERBOAT_VERSION "0.0.0-dev"
#endif

namespace {

namespace fs = std::filesystem;
using paperboat::pbrd::Door;
using paperboat::pbrd::Headers;
using paperboat::pbrd::Request;
using paperboat::pbrd::Response;
using paperboat::pbrd::Service;

void log(const std::string& line) { std::cerr << "paperboat-pbr: " << line << std::endl; }

int g_parent = -1;
std::atomic<int> g_clients{0};
std::mutex g_report;
Service* g_service = nullptr;

// One whole line to paperboatd; g_report is held.
void send_up(const std::string& line) {
  for (std::size_t at = 0; at < line.size();) {
    const auto n = ::write(g_parent, line.data() + at, line.size() - at);
    if (n <= 0) return;
    at += static_cast<std::size_t>(n);
  }
}

void report() {
  if (g_parent < 0) return;
  std::lock_guard lock(g_report);
  const std::size_t writes = g_service ? g_service->unfinished() : 0;
  send_up("clients " + std::to_string(static_cast<std::size_t>(g_clients.load()) + writes) + "\n");
}

// A thread for each connection, as paperboatd's control socket has, so a client that holds its connection open (a
// stream, an events subscription) never waits behind another; each one counted for paperboatd's idle exit.
class Threads : public httplib::TaskQueue {
 public:
  bool enqueue(std::function<void()> fn) override {
    ++g_clients;
    report();
    std::thread([fn = std::move(fn)] {
      try {
        fn();
      } catch (...) {
      }
      --g_clients;
      report();
    }).detach();
    return true;
  }
  void shutdown() override {
    for (int i = 0; i < 50 && g_clients > 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
};

// A lease's: a few at once, so that no session keeps the others out, and none is left when its server goes.
class LeaseThreads : public httplib::TaskQueue {
 public:
  static constexpr int kMost = 32;
  bool enqueue(std::function<void()> fn) override {
    if (open_->load() >= kMost) return false;  // it is closed
    ++*open_;
    ++g_clients;
    report();
    std::thread([fn = std::move(fn), open = open_] {
      try {
        fn();
      } catch (...) {
      }
      --*open;
      --g_clients;
      report();
    }).detach();
    return true;
  }
  void shutdown() override {
    while (open_->load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

 private:
  std::shared_ptr<std::atomic<int>> open_ = std::make_shared<std::atomic<int>>(0);
};

// A backstop under the service's limits: a bug or a file that gets past them stops this process (and paperboatd starts
// it again) before it takes the machine's memory. The cap is on address space, which counts every thread's stack and
// malloc arena, so arenas are held to a few. A sanitizer maps terabytes of shadow: no cap then. PAPERBOAT_PBR_AS_BYTES
// sets it (0: none), for the tests.
constexpr std::uint64_t kAddressSpace = std::uint64_t{8} << 30;

void cap_memory() {
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
  return;
#else
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
  return;
#endif
#endif
#if defined(__GLIBC__)
  ::mallopt(M_ARENA_MAX, 4);
#endif
  std::uint64_t cap = kAddressSpace;
  if (const char* e = std::getenv("PAPERBOAT_PBR_AS_BYTES"); e && *e) cap = std::strtoull(e, nullptr, 10);
  if (cap == 0) return;
  rlimit lim{};
  if (::getrlimit(RLIMIT_AS, &lim) != 0) return;
  const rlim_t want = static_cast<rlim_t>(cap);
  if (lim.rlim_max != RLIM_INFINITY && want > lim.rlim_max) return;  // never raises what it was given
  if (lim.rlim_cur != RLIM_INFINITY && lim.rlim_cur < want) return;
  lim.rlim_cur = want;
  if (::setrlimit(RLIMIT_AS, &lim) != 0) log(std::string("no address space cap: ") + std::strerror(errno));
#endif
}

// Every connection and every file being written is an open file or more, and each lease has its own: more than
// the 1 024 it starts with, where the system lets it.
void room_for_files() {
  rlimit lim{};
  if (::getrlimit(RLIMIT_NOFILE, &lim) != 0) return;
  const rlim_t most = lim.rlim_max == RLIM_INFINITY ? 10240 : std::min<rlim_t>(lim.rlim_max, 10240);  // a Mac's most
  if (lim.rlim_cur >= most) return;
  lim.rlim_cur = most;
  if (::setrlimit(RLIMIT_NOFILE, &lim) != 0) log(std::string("no room for more open files: ") + std::strerror(errno));
}

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

void serve(Service& service, const httplib::Request& req, std::string body, httplib::Response& res, const Door* door = nullptr) {
  constexpr std::string_view prefix = "/pbr/0/";
  Request r;
  r.method = req.method;
  if (!req.path.starts_with(prefix)) {
    res.status = 404;
    res.set_content(R"({"error":{"code":"missing","message":"every route is under /pbr/0/"}})", "application/json");
    return;
  }
  r.route = req.path.substr(prefix.size());
  for (const auto& [k, v] : req.params) r.query.emplace(k, v);  // the first of each
  for (const auto& [k, v] : req.headers) r.headers.emplace(lower(k), v);
  r.body = std::move(body);
  Response out = service.handle(r, door);
  std::string type = out.header("Content-Type");
  if (type.empty()) type = "application/octet-stream";
  for (const auto& [k, v] : out.headers)
    if (lower(k) != "content-type" && !(lower(k) == "trailer" && out.range && req.ranges.size() == 1)) res.set_header(k, v);
  res.set_header("X-Content-Type-Options", "nosniff");
  if (out.range && out.length && req.ranges.size() == 1) {
    // a Range of a part: httplib answers 206 with its Content-Range, from what `range` writes. Several ranges get the
    // whole part instead, as Range allows: each would read a deflated part from its start again, up to 1 024 times
    auto range = out.range;
    res.set_content_provider(static_cast<std::size_t>(*out.length), type,
                             [range](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
                               bool ok = true;
                               try {
                                 range(offset, length, [&](std::string_view s) {
                                   ok = ok && sink.write(s.data(), s.size());
                                   return ok;
                                 });
                               } catch (const std::exception& e) {
                                 log(std::string("a part's bytes stopped: ") + e.what());
                                 return false;
                               }
                               return ok;
                             });
    return;
  }
  res.status = out.status;
  if (!out.stream) {
    res.set_content(out.body, type);
    return;
  }
  auto stream = out.stream;
  res.set_chunked_content_provider(type, [stream](std::size_t, httplib::DataSink& sink) {
    bool ok = true;
    Headers trailer;
    try {
      trailer = stream([&](std::string_view s) {
        ok = ok && sink.write(s.data(), s.size());
        return ok;
      });
    } catch (const std::exception& e) {
      log(std::string("a stream stopped half-way: ") + e.what());
      return false;  // the body ends cut, never closed as if whole
    }
    if (!ok) return false;
    if (trailer.empty()) {
      sink.done();
    } else {
      httplib::Headers t;
      for (const auto& [k, v] : trailer) t.emplace(k, v);
      sink.done_with_trailer(t);
    }
    return true;
  });
}

// `writes` answers the methods that have a body, `gets` the one that has none.
void route_all(httplib::Server& server, const httplib::Server::Handler& gets, const auto& writes) {
  server.Get(R"(/.*)", gets);
  server.Post(R"(/.*)", writes);
  server.Put(R"(/.*)", writes);
  server.Patch(R"(/.*)", writes);
  server.Delete(R"(/.*)", writes);
}

// ---- the leases' own sockets (doors.hpp) ----

// Serves one lease on the socket paperboatd listens on for it.
class LeaseServer : public httplib::Server {
 public:
  explicit LeaseServer(int listening) { svr_sock_ = listening; }
};

std::mutex g_doors_mutex;
std::map<std::string, std::shared_ptr<LeaseServer>> g_doors;  // by lease

// A lease's body is held in memory until it is answered: so large at most, and so large all of the lease's together. What
// is larger is a file, which an import reads from the lease's own folder.
constexpr std::size_t kLeaseBody = std::size_t{64} << 20, kLeaseBodies = std::size_t{128} << 20;

// One body's part of what its lease's may hold together, given back when it goes.
class Part {
 public:
  explicit Part(std::atomic<std::size_t>& all) : all_(all) {}
  ~Part() { all_ -= mine_; }
  Part(const Part&) = delete;
  Part& operator=(const Part&) = delete;
  // Room for a body of so many bytes; false where the lease's others leave none.
  bool holds(std::size_t bytes) {
    if (bytes <= mine_) return true;
    const std::size_t more = bytes - mine_;
    if (all_.fetch_add(more) + more > kLeaseBodies) {
      all_ -= more;
      return false;
    }
    mine_ = bytes;
    return true;
  }

 private:
  std::atomic<std::size_t>& all_;
  std::size_t mine_ = 0;
};

void refuse(httplib::Response& res, int status, const char* code, const char* message) {
  res.status = status;
  res.set_content(paperboat::pbrd::ojson{{"error", {{"code", code}, {"message", message}}}}.dump(), "application/json");
}

// Answers one lease until close_door(), and then until its last connection ends. Every thread that answers it is started
// by this one, and is held as it is.
void answer(Service& service, LeaseServer& server, const paperboat::pbrd::Opening& opening) {
  std::string why;
  const paperboat::pbrd::Reach reach = paperboat::pbrd::reach_of(opening);
  const bool held = !opening.held.empty() && paperboat::confine_self(reach.write, reach.read, &why);
  bool open = held || !opening.walled;
  for (const int fd : opening.held) ::close(fd);
  try {
    if (open) service.admit(opening.door);
  } catch (const std::exception& e) {
    open = false;
    why = e.what();
  }
  if (!open) log("the socket of lease " + opening.door.lease + " is shut: " + why);
  server.set_address_family(AF_UNIX);
  server.new_task_queue = [] { return new LeaseThreads; };
  server.set_payload_max_length(kLeaseBody);
  std::atomic<std::size_t> bodies{0};
  const auto pass = [&](const httplib::Request& req, std::string body, httplib::Response& res) {
    if (open) serve(service, req, std::move(body), res, &opening.door);
    else refuse(res, 503, "refused", "this lease's folders can't be kept apart here");
  };
  // before a body is read where none belongs
  server.set_pre_request_handler([](const httplib::Request& req, httplib::Response& res) {
    const bool bodiless = req.method == "GET" || req.method == "HEAD";
    if (!bodiless || (!req.has_header("Transfer-Encoding") && req.get_header_value_u64("Content-Length") == 0))
      return httplib::Server::HandlerResponse::Unhandled;
    refuse(res, 400, "invalid", "a request that only reads has no body");
    return httplib::Server::HandlerResponse::Handled;
  });
  route_all(
      server, [&](const httplib::Request& req, httplib::Response& res) { pass(req, {}, res); },
      [&](const httplib::Request& req, httplib::Response& res, const httplib::ContentReader& read) {
        Part part(bodies);
        std::string body;
        const std::size_t told = std::min(req.get_header_value_u64("Content-Length"), kLeaseBody);
        bool room = part.holds(told), whole = true;
        if (room && !req.is_multipart_form_data()) {  // no route takes a form
          body.reserve(told);
          whole = read([&](const char* bytes, std::size_t n) {
            room = part.holds(body.size() + n);
            if (room) body.append(bytes, n);
            return room;
          });
        }
        if (!room) return refuse(res, 413, "limit", "this session's requests hold 128 MiB together: wait for one to be answered");
        if (whole) return pass(req, std::move(body), res);
        if (res.status < 400) res.status = 400;  // over kLeaseBody (413), or cut off
      });
  server.listen_after_bind();
  service.leave(opening.door.lease);
}

void open_door(Service& service, paperboat::pbrd::Opening opening) {
  auto server = std::make_shared<LeaseServer>(opening.listening);
  {
    std::lock_guard lock(g_doors_mutex);
    if (!g_doors.emplace(opening.door.lease, server).second) {  // it has one
      ::close(opening.listening);
      for (const int fd : opening.held) ::close(fd);
      return;
    }
  }
  std::thread([&service, server, opening = std::move(opening)]() mutable {
    service.prepare(opening.door);
    std::thread([&] { answer(service, *server, opening); }).join();
    std::error_code ec;
    fs::remove_all(opening.door.downloads, ec);  // from out here: the wall holds what is in it, not its own name
    report();
  }).detach();
}

void close_door(const std::string& lease) {
  std::shared_ptr<LeaseServer> server;
  {
    std::lock_guard lock(g_doors_mutex);
    const auto it = g_doors.find(lease);
    if (it == g_doors.end()) return;
    server = std::move(it->second);
    g_doors.erase(it);
  }
  server->stop();
}

}  // namespace

int main(int argc, char** argv) {
  std::string socket;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--socket" && i + 1 < argc) socket = argv[++i];
    else if (a == "--parent" && i + 1 < argc) g_parent = std::atoi(argv[++i]);
    else if (a == "--version") {
      std::cout << "paperboat-pbr " << PAPERBOAT_VERSION << "\n";
      return 0;
    } else {
      std::cerr << "usage: paperboat-pbr --socket PATH [--parent FD]\n";
      return 2;
    }
  }
  if (socket.empty()) {
    std::cerr << "usage: paperboat-pbr --socket PATH [--parent FD]\n";
    return 2;
  }
  std::signal(SIGPIPE, SIG_IGN);
  cap_memory();
  room_for_files();

  ::tzset();  // the time zone, which a run is named by: read now, for the threads that can't
  Service service(PAPERBOAT_VERSION);
  g_service = &service;
  // set before any thread is started, so that all of them are inside it
  const paperboat::pbrd::Reach reach = paperboat::pbrd::reach_of(socket);
  std::string why;
  if (paperboat::confine_self(reach.write, reach.read, &why)) service.confined(reach);
  else if (!why.empty()) log("not confined: " + why);
  httplib::Server server;
  server.set_address_family(AF_UNIX);
  server.new_task_queue = [] { return new Threads; };
  server.set_payload_max_length(static_cast<std::size_t>(service.limits().upload_bytes));  // JSON is held to its own
  const auto handler = [&service](const httplib::Request& req, httplib::Response& res) { serve(service, req, req.body, res); };
  route_all(server, handler, handler);

  ::unlink(socket.c_str());  // stale: paperboatd holds its lock, so no other service listens on it
  const mode_t old = ::umask(0177);  // the socket is the user's alone
  const bool bound = server.bind_to_port(socket, 80);
  ::umask(old);
  if (!bound) {
    log("cannot listen on " + socket + ": " + std::strerror(errno));
    return 1;
  }
  ::chmod(socket.c_str(), 0600);
  const auto own_socket = paperboat::posix::file_id(socket.c_str());
  const auto stop = [&] {  // its socket first, while it is still open
    paperboat::posix::unlink_own(socket.c_str(), own_socket);
    server.stop();
  };
  service.tidy();  // it is the one service now: nothing else is making what it finds half made

  // stops when asked, and when paperboatd is gone (its end of --parent closes)
  sigset_t sigs;
  sigemptyset(&sigs);
  for (int s : {SIGINT, SIGTERM, SIGHUP}) sigaddset(&sigs, s);
  pthread_sigmask(SIG_BLOCK, &sigs, nullptr);
  std::thread([&] {
    int sig = 0;
    sigwait(&sigs, &sig);
    stop();
  }).detach();
  if (g_parent >= 0) {
    std::thread([&] {
      paperboat::pbrd::Doorbell bell(g_parent);
      while (bell.next([&](paperboat::pbrd::Opening opening) { open_door(service, std::move(opening)); }, close_door)) {
      }
      log("paperboatd is gone: stopping");
      stop();
    }).detach();
    report();
    // what becomes of the files it writes, for paperboatd's subscribers
    service.follow_changes();
    std::thread([&service] {
      std::uint64_t seen = 0;
      for (;;)
        for (const auto& event : service.news(seen)) {
          const std::string line = "event " + event.dump() + "\n";
          std::lock_guard lock(g_report);
          send_up(line);
        }
    }).detach();
  }
  // a write nobody feeds is let go, and paperboatd hears of it
  std::thread([&service] {
    std::size_t told = 0;
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(5));
      service.expire();
      service.drop_left_caches();
      if (const std::size_t n = service.unfinished(); n != told) {
        told = n;
        report();
      }
    }
  }).detach();
  log("serving " + std::string(paperboat::pbrd::kProtocol) + " on " + socket);
  server.listen_after_bind();
  std::_Exit(0);  // connection threads are detached and may still hold the service
}
