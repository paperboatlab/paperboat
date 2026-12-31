// The relay of an app server's pages to the pbr service. The kit's pbrRelay (paperboat-ui, src/app-server.js) is the same
// in Node, and tests/pbr_relay_test.cpp holds this one to what that one's tests hold it to.
#include <paperboat/pbr/relay.hpp>

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include <nlohmann/json.hpp>

#include <sys/stat.h>

namespace paperboat::pbr {
namespace {

using json = nlohmann::json;
using Query = std::vector<std::pair<std::string, std::string>>;

constexpr std::array kForward = {"accept", "content-type", "range", "if-match", "paperboat-pbr", "last-event-id"};
constexpr std::array kAnswers = {"content-type", "content-length", "content-range", "content-disposition",
                                 "accept-ranges", "cache-control", "etag", "trailer"};
constexpr std::size_t kJsonLimit = std::size_t{8} << 20;  // the service's `json_bytes`

ServiceAnswer said(int status, std::string_view code, std::string_view message) {
  const json j = {{"error", {{"code", code}, {"message", message}}}};
  return {status, {{"content-type", "application/json"}, {"x-content-type-options", "nosniff"}}, j.dump(-1, ' ', false, json::error_handler_t::replace)};
}

int hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// A name or a value of a query as a browser writes it: + is a space, and a % that no two digits follow is itself.
std::string decoded(std::string_view s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
      out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2]));
      i += 2;
    } else {
      out += s[i] == '+' ? ' ' : s[i];
    }
  }
  return out;
}

Query query_of(std::string_view s) {
  Query out;
  while (!s.empty()) {
    const auto end = std::min(s.find('&'), s.size());
    const std::string_view one = s.substr(0, end);
    s.remove_prefix(std::min(end + 1, s.size()));
    if (one.empty()) continue;
    const auto eq = std::min(one.find('='), one.size());
    out.emplace_back(decoded(one.substr(0, eq)), decoded(one.substr(std::min(eq + 1, one.size()))));
  }
  return out;
}

// Whether the request names the server by its own host: localhost, 127.0.0.1 or [::1], with the port it listens on (none
// only on port 80). A site the user visits can point its own name at 127.0.0.1, and would read the answer as its own.
bool own_host(const Relay::Request& r) {
  const auto it = r.headers.find("host");
  if (it == r.headers.end() || r.port == 0) return false;
  std::string host = it->second;
  for (auto& c : host)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  for (const std::string_view name : {"localhost", "127.0.0.1", "[::1]"}) {
    if (!host.starts_with(name)) continue;
    const std::string_view port = std::string_view(host).substr(name.size());
    if (port.empty()) return r.port == 80;
    return port == ":" + std::to_string(r.port);
  }
  return false;
}

bool is_route(std::string_view s) {
  if (s.empty() || s.front() == '/' || s.back() == '/' || s.find("//") != std::string_view::npos) return false;
  return std::all_of(s.begin(), s.end(), [](char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '/';
  });
}

// Which socket is at `path`: another one's service knows no root of the one before.
std::string identity(const std::filesystem::path& path) {
  struct stat st{};
  if (::stat(path.c_str(), &st) != 0) return {};
#ifdef __APPLE__
  const auto& changed = st.st_ctimespec;
#else
  const auto& changed = st.st_ctim;
#endif
  return std::to_string(st.st_ino) + ":" + std::to_string(changed.tv_sec) + "." + std::to_string(changed.tv_nsec);
}

// Drops the root `id`, when the service that has it still runs: it is never started for this.
void let_go(const Client& client, const std::string& id) {
  try {
    Client(client.socket()).ask({"DELETE", "roots/" + id});
  } catch (const std::exception&) {  // it went, and its roots with it
  }
}

}  // namespace

Relay::Relay(Client client, Options options) : client_(std::move(client)), options_(std::move(options)) {}

Relay::~Relay() {
  if (registered_) let_go(client_, registered_->id);
}

bool Relay::serves(std::string_view target) { return target.starts_with(kRoute); }

// The id of the open folder's root, registered once for the folder, its right and the service there is.
std::string Relay::root_of(const Open& open) {
  std::lock_guard lock(mutex_);
  client_.wait();
  std::vector<std::string> readonly = options_.readonly_paths;
  readonly.insert(readonly.end(), open.readonly_paths.begin(), open.readonly_paths.end());
  const std::string key = json::array({open.folder.string(), open.write, readonly, identity(client_.socket())}).dump();
  if (registered_ && registered_->key == key) return registered_->id;
  if (const auto before = std::exchange(registered_, std::nullopt)) let_go(client_, before->id);
  const json root = {{"dir", open.folder.string()}, {"write", open.write}, {"readonly_paths", readonly}};
  registered_ = Registered{key, json::parse(client_.take({"POST", "roots", {}, {}, root.dump()})).at("root").get<std::string>()};
  return registered_->id;
}

// After a 404 on the root `id`: forgotten only when the service does not list it. A file that is not there is a 404 too,
// and must not leave one more root in the service each time it is asked for.
void Relay::forget_if_gone(const std::string& id) {
  const json listed = json::parse(client_.take({"GET", "roots"}));
  for (const auto& r : listed.at("roots"))
    if (r.at("root") == id) return;
  std::lock_guard lock(mutex_);
  if (registered_ && registered_->id == id) registered_.reset();
}

ServiceAnswer Relay::answer(const Request& request) try {
  if (!own_host(request)) return said(421, "refused", "misdirected request");
  std::string_view target = request.target;
  target = target.substr(0, target.find('#'));
  const auto mark = std::min(target.find('?'), target.size());
  const std::string_view route = serves(target.substr(0, mark)) ? target.substr(kRoute.size(), mark - kRoute.size()) : "";
  if (!is_route(route)) return said(404, "missing", "no such route");
  if (route == "roots" || route.starts_with("roots/")) return said(403, "refused", "the folder is the server's");
  static constexpr std::array methods = {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE"};
  if (std::find(methods.begin(), methods.end(), request.method) == methods.end()) return said(404, "missing", "no such route");
  const std::optional<Open> open = options_.open ? options_.open() : std::nullopt;
  if (!open || open->folder.empty()) return said(404, "missing", "no folder is open");

  // the body of a route that can name kept runs: the app it names must be the server's own
  bool kept = false;
  if (request.method == "POST" && (route == "write" || route == "subset" || route == "export") && !request.body.empty()) {
    if (request.body.size() > kJsonLimit) return said(413, "limit", "the request is over the limit");
    const json body = request.body.starts_with("\xEF\xBB\xBF") ? json(json::value_t::discarded) : json::parse(request.body, nullptr, false);
    if (!body.is_object()) return said(422, "invalid", "the body is not a JSON object");  // only what was read here goes on
    const json* names = &body;
    if (route != "write") names = body.contains("source") && body["source"].is_object() ? &body["source"] : nullptr;
    if (names && names->contains("spool")) {
      if (options_.spool.empty() || (*names)["spool"] != options_.spool) return said(403, "refused", "those kept runs are not this app's");
      kept = route == "write";
      if (kept && options_.runs_by_name) return said(403, "refused", "a kept run is only read and saved here");
    }
  }

  ServiceCall call{request.method, std::string(route), {}, {}, request.body};
  const std::string own = options_.spool.empty() ? std::string() : "spool:" + options_.spool;
  bool in_spool = false, named = false, of_file = false;
  for (auto& [k, v] : query_of(target.substr(std::min(mark + 1, target.size())))) {
    if (k != "root") {
      of_file = of_file || (k == "path" && !v.empty());
      call.query.emplace_back(std::move(k), std::move(v));
    } else if (!std::exchange(named, true)) {  // the first of each is what a query says
      in_spool = !own.empty() && v == own;
    }
  }
  // `hello` is of the service and of no run: by it a page learns what it can ask of a run it has the name of
  if (in_spool && options_.runs_by_name && route != "hello" &&
      ((request.method != "GET" && request.method != "HEAD") || !of_file || route == "find" || route == "events"))
    return said(403, "refused", "a kept run is only read and saved here, by its name");
  std::string root;  // the folder's registered one, when this request is on it
  if (!kept) call.query.emplace_back("root", in_spool ? own : (root = root_of(*open)));

  call.headers = {{"paperboat-pbr", ""}, {"content-type", ""}};  // the page's own, or none: the service asks for the first
  for (const char* h : kForward)
    if (const auto it = request.headers.find(h); it != request.headers.end()) call.headers[h] = it->second;
  if (!request.person.empty()) call.headers["x-paperboat-person-name"] = percent(request.person);

  ServiceAnswer out = client_.ask(call);
  // a root the service forgot is made again, next time: looked up before the page hears, so its next request finds it so
  if (out.status == 404 && !root.empty()) {
    try {
      forget_if_gone(root);
    } catch (const std::exception&) {
    }
  }
  const bool chunks = out.headers.contains("transfer-encoding") && request.method != "HEAD";
  std::erase_if(out.headers, [&](const auto& h) {
    return std::find(kAnswers.begin(), kAnswers.end(), h.first) == kAnswers.end() || (h.first == "trailer" && !chunks);
  });
  out.headers["x-content-type-options"] = "nosniff";
  return out;
} catch (const ServiceError& e) {
  return said(e.status, e.code, e.what());
} catch (const std::exception& e) {
  return said(502, "io", e.what());
}

}  // namespace paperboat::pbr
