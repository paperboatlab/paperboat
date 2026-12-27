#include "paperboat/shares/shares.hpp"

#ifndef _WIN32

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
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

}  // namespace paperboat::shares

#else

namespace paperboat::shares {

// `paperboat share` runs on no Windows computer.
std::optional<Share> find(const std::filesystem::path&, const std::filesystem::path&) { return std::nullopt; }
Answer pass_on(const Share&, const Request&) { return {503, {{"cache-control", "no-store"}}, {}}; }

}  // namespace paperboat::shares

#endif
