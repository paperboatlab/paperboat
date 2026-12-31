// The pbr service (src/pbrd, docs/pbr/api.md) against its conformance cases (docs/pbr/conformance/api): each case run
// in this process, as `paperboat pbr …` does with no daemon, and over HTTP on the socket of a paperboat-pbr of its own;
// every read fixture through the service gives what the library gives alone; the limits and the path rules; paperboatd
// starting, watching and stopping it; the CLI. Hidden: "[large]", a 300 MB file streamed with flat memory; "[measure]",
// a one-hour run's times, of a Release build.
#include <paperboat/pbr/convert.hpp>
#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/relay.hpp>
#include <paperboat/pbr/results.hpp>
#include <paperboat/control.hpp>
#include <paperboat/paths.hpp>
#include <paperboat/process.hpp>
#include <paperboat/sandbox.hpp>

#include "columns.hpp"
#include "service.hpp"
#include "../src/lib/posix.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <csignal>
#include <ctime>
#include <fstream>
#include <limits>
#include <cstring>
#include <functional>
#include <random>
#include <set>
#include <sstream>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <toml++/toml.hpp>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/proc.h>
#endif

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
namespace pbrd = paperboat::pbrd;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace {

const fs::path kFixtures = PBR_FIXTURES;
const fs::path kBin = PAPERBOAT_BIN_DIR;

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

void spit(const fs::path& p, std::string_view s) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary).write(s.data(), static_cast<std::streamsize>(s.size()));
}

std::string bits(double x) {
  char b[17];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(x)));
  return b;
}

struct TempDir {
  fs::path path;
  TempDir() {
    path = fs::temp_directory_path() / ("pbrd-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

// A paperboat-pbr of the test's own, on a socket in a folder of its own; stopped (by its pid) at the end.
struct Helper {
  TempDir dir;
  fs::path socket = dir.path / "pbr.sock";
  int pid = -1;
  explicit Helper(const std::vector<std::pair<std::string, std::string>>& env = {}) {
    pid = paperboat::ProcessRunner::run_detached({(kBin / "paperboat-pbr").string(), "--socket", socket.string()}, {}, env,
                                                 dir.path / "pbr.log");
    REQUIRE(pid > 0);
    for (int i = 0; i < 100 && !fs::exists(socket); ++i) std::this_thread::sleep_for(50ms);
    REQUIRE(fs::exists(socket));
  }
  ~Helper() { stop(SIGTERM); }
  void stop(int signal) {
    if (pid <= 0) return;  // never a kill of 0 or -1, which is every process of the group or the user
    ::kill(pid, signal);
    ::waitpid(pid, nullptr, 0);
    pid = 0;
  }
};

// One answer, from the service in this process or over HTTP.
struct Answer {
  int status = 0;
  std::map<std::string, std::string> headers;  // names in lower case
  std::string body;
  std::map<std::string, std::string> trailers;
};

std::string get_or(const std::map<std::string, std::string>& m, const std::string& k) {
  const auto it = m.find(k);
  return it == m.end() ? std::string() : it->second;
}

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

struct Call {
  std::string method = "GET", route;
  std::map<std::string, std::string> query = {};
  std::map<std::string, std::string> headers = {};
  std::string body = {}, type = "application/json";
};

Answer in_process(pbrd::Service& s, const Call& c) {
  pbrd::Request r{c.method, c.route, c.query, {}, c.body};
  for (const auto& [k, v] : c.headers) r.headers[lower(k)] = v;
  const auto out = s.handle(r);
  Answer a;
  a.status = out.status;
  for (const auto& [k, v] : out.headers) a.headers[lower(k)] = v;
  pbrd::Headers trailer;
  a.body = out.read_all(&trailer);
  for (const auto& [k, v] : trailer) a.trailers[lower(k)] = v;
  return a;
}

Answer over_http(const fs::path& socket, const Call& c, const std::string& range = {}) {
  httplib::Client http(socket.string());
  http.set_address_family(AF_UNIX);
  http.set_read_timeout(120s);
  httplib::Headers h;
  for (const auto& [k, v] : c.headers) h.emplace(k, v);
  if (!range.empty()) h.emplace("Range", range);
  httplib::Params params(c.query.begin(), c.query.end());
  const std::string path = "/pbr/0/" + c.route + (params.empty() ? "" : "?" + httplib::detail::params_to_query_str(params));
  httplib::Result res = c.method == "GET"     ? http.Get(path, h)
                        : c.method == "POST"  ? http.Post(path, h, c.body, c.type)
                        : c.method == "PUT"   ? http.Put(path, h, c.body, c.type)
                        : c.method == "PATCH" ? http.Patch(path, h, c.body, c.type)
                                              : http.Delete(path, h, c.body, c.type);
  REQUIRE(res);
  Answer a;
  a.status = res->status;
  for (const auto& [k, v] : res->headers) a.headers[lower(k)] = v;
  for (const auto& [k, v] : res->trailers) a.trailers[lower(k)] = v;
  a.body = res->body;
  return a;
}

// A page's call through an app server's relay, which is given any root and has its own.
Answer through_relay(pbr::Relay& relay, const Call& c) {
  const std::string query = httplib::detail::params_to_query_str({c.query.begin(), c.query.end()});
  pbr::Relay::Request r{.method = c.method,
                        .target = std::string(pbr::Relay::kRoute) + c.route + "?" + query,
                        .headers = {{"host", "localhost:4321"}, {"content-type", c.type}},
                        .body = c.body,
                        .port = 4321};
  for (const auto& [k, v] : c.headers) r.headers[lower(k)] = v;
  auto got = relay.answer(r);
  const std::string body = got.rest();
  return {got.status, got.headers, body, got.trailers()};
}

// ---- the expected answers (conformance/README.md, "The API cases") ----

// `want` matches `got`: "@any" anything, numbers by value, objects with the same keys in any order.
bool matches(const json& want, const json& got, std::string& where) {
  if (want.is_string() && want.get<std::string>() == "@any") return true;
  if (want.is_number() && got.is_number()) {
    if (want.get<double>() == got.get<double>()) return true;
    where += ": " + want.dump() + " != " + got.dump();
    return false;
  }
  if (want.is_object() && got.is_object()) {
    for (const auto& [k, v] : want.items()) {
      if (!got.contains(k)) {
        where += "." + k + ": missing";
        return false;
      }
      std::string w = where + "." + k;
      if (!matches(v, got[k], w)) {
        where = w;
        return false;
      }
    }
    for (const auto& [k, v] : got.items())
      if (!want.contains(k)) {
        where += "." + k + ": not expected";
        return false;
      }
    return true;
  }
  if (want.is_array() && got.is_array()) {
    if (want.size() != got.size()) {
      where += ": " + std::to_string(want.size()) + " items expected, got " + std::to_string(got.size());
      return false;
    }
    for (std::size_t i = 0; i < want.size(); ++i) {
      std::string w = where + "[" + std::to_string(i) + "]";
      if (!matches(want[i], got[i], w)) {
        where = w;
        return false;
      }
    }
    return true;
  }
  if (want == got) return true;
  where += ": " + want.dump() + " != " + got.dump();
  return false;
}

json toml_json(const toml::node& n) {
  if (const auto* t = n.as_table()) {
    json o = json::object();
    for (const auto& [k, v] : *t) o[std::string(k.str())] = toml_json(v);
    return o;
  }
  if (const auto* a = n.as_array()) {
    json arr = json::array();
    for (const auto& v : *a) arr.push_back(toml_json(v));
    return arr;
  }
  if (const auto* s = n.as_string()) return s->get();
  if (const auto* i = n.as_integer()) return i->get();
  if (const auto* f = n.as_floating_point()) return f->get();
  if (const auto* b = n.as_boolean()) return b->get();
  return nullptr;
}

json registry(const std::string& which) {
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(PBR_KINDS))
    if (e.path().extension() == ".toml") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  if (which != "kinds") return toml_json(toml::parse_file((fs::path(PBR_KINDS) / (which + ".toml")).string()));
  json all = json::array();
  for (const auto& f : files) all.push_back(toml_json(toml::parse_file(f.string())));
  return {{"kinds", all}};
}

std::string from_base64(const std::string& in) {
  static const std::string abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int val = 0, bits_ = -8;
  for (const char c : in) {
    if (c == '=') break;
    const auto i = abc.find(c);
    if (i == std::string::npos) continue;
    val = (val << 6) + static_cast<int>(i);
    bits_ += 6;
    if (bits_ >= 0) {
      out.push_back(static_cast<char>((val >> bits_) & 0xFF));
      bits_ -= 8;
    }
  }
  return out;
}

// What a case's step asks, as a call; the root fixed for it, as a relay fixes it.
Call call_of(const json& req, const std::string& root, const std::string& last_id) {
  Call c;
  c.method = req["method"];
  c.route = req["path"];
  if (const auto at = c.route.find("{id}"); at != std::string::npos) c.route.replace(at, 4, last_id);
  const json query = req.value("query", json::object()), headers = req.value("headers", json::object());
  for (const auto& [k, v] : query.items()) c.query[k] = v;
  c.query["root"] = root;
  for (const auto& [k, v] : headers.items())
    if (!v.is_null()) c.headers[k] = v;
  if (req.contains("body")) c.body = req["body"].dump();
  if (req.contains("text")) c.body = req["text"], c.type = "text/csv";
  if (req.contains("file")) c.body = slurp(kFixtures / req["file"].get<std::string>()), c.type = "application/octet-stream";
  return c;
}

void check_answer(const json& want, const Answer& got) {
  INFO("status " << got.status << ", body " << got.body.substr(0, 2000));
  CHECK(got.status == want["status"].get<int>());
  const json headers = want.value("headers", json::object());
  for (const auto& [k, v] : headers.items()) {
    INFO("header " << k);
    REQUIRE(got.headers.contains(lower(k)));
    CHECK(got.headers.at(lower(k)) == v.get<std::string>());
  }
  if (want.contains("json")) {
    json body;
    REQUIRE_NOTHROW(body = json::parse(got.body));
    std::string where = "$";
    INFO(where);
    const bool ok = matches(want["json"], body, where);
    INFO(where);
    CHECK(ok);
  }
  if (want.contains("text")) CHECK(got.body == want["text"].get<std::string>());
  if (want.contains("base64")) CHECK(got.body == from_base64(want["base64"]));
  if (want.contains("file")) CHECK(got.body == slurp(kFixtures / want["file"].get<std::string>()));
  if (want.contains("registry")) CHECK(json::parse(got.body) == registry(want["registry"]));
}

// A case's root: its files, from the fixtures or as given.
void fill_root(const fs::path& root, const json& files) {
  for (const auto& [path, from] : files.items()) {
    const fs::path to = root / path;
    fs::create_directories(to.parent_path());
    if (from.is_string()) fs::copy(kFixtures / from.get<std::string>(), to, fs::copy_options::recursive);
    else spit(to, from["text"].get<std::string>());
  }
}

std::vector<std::pair<std::string, fs::path>> api_cases() {
  std::vector<std::pair<std::string, fs::path>> out;
  for (const auto& e : fs::directory_iterator(kFixtures / "api"))
    if (fs::exists(e.path() / "case.json")) out.emplace_back(e.path().filename().string(), e.path());
  std::sort(out.begin(), out.end());
  return out;
}

// When a case's step makes its change, as its answer or the manifest read after it says: the service is given that time.
std::string case_at(const json& c, std::size_t step) {
  const json& answer = c["steps"][step]["response"];
  if (answer.contains("json") && answer["json"].is_object()) {
    if (answer["json"].contains("mark")) return answer["json"]["mark"]["at"];
    if (answer["json"].contains("created")) return answer["json"]["created"];
  }
  for (std::size_t i = step + 1; i < c["steps"].size(); ++i) {
    const std::string file = c["steps"][i]["response"].value("file", std::string());
    if (!file.ends_with("manifest.toml")) continue;
    const pbr::Value manifest = pbr::parse_manifest(slurp(kFixtures / file));
    if (const pbr::Value* edits = manifest.find("edit")) return edits->items().back().at("at").as_string();
  }
  return {};
}

// Runs a case's steps; `run` makes one call, `before` sets up each step.
void run_case(const json& c, const std::function<Answer(const Call&)>& run, const std::string& root,
              const std::function<void(std::size_t)>& before = {}) {
  std::string last_id;
  for (std::size_t i = 0; i < c["steps"].size(); ++i) {
    const auto& step = c["steps"][i];
    const Call call = call_of(step["request"], root, last_id);
    INFO("step " << i << ": " << call.method << " " << call.route);
    if (before) before(i);
    const Answer got = run(call);
    check_answer(step["response"], got);
    try {
      const auto j = json::parse(got.body);
      if (j.is_object() && j.contains("id")) last_id = j["id"].get<std::string>();
    } catch (...) {
    }
  }
}

// The cases that leave a mark, which says who made it and when: run in this process, where a test can say both.
const std::set<std::string> kMarks = {"edit-data", "edit-twice", "edit-whole", "patch", "subset", "undo"};

// ---- columns frames (api.md 1.3) ----

struct Frame {
  json head;
  std::map<std::string, std::vector<std::string>> cells;  // each column's cells: the bits of a f64, i64 digits, bool, null
};

std::vector<Frame> frames(const std::string& body) {
  std::vector<Frame> out;
  std::size_t at = 0;
  while (at < body.size()) {
    const auto nl = body.find('\n', at);
    REQUIRE(nl != std::string::npos);
    Frame f;
    f.head = json::parse(body.substr(at, nl - at));
    at = nl + 1;
    const std::size_t rows = f.head["rows"];
    for (const auto& col : f.head["columns"]) {
      const std::string type = col["type"];
      const std::size_t width = type == "bool" ? 1 : 8;
      REQUIRE(at + rows * width <= body.size());
      std::vector<std::string> values;
      for (std::size_t r = 0; r < rows; ++r) {
        std::uint64_t v = 0;
        for (std::size_t k = 0; k < width; ++k) v |= static_cast<std::uint64_t>(static_cast<unsigned char>(body[at + r * width + k])) << (8 * k);
        if (type == "f64") values.push_back(bits(std::bit_cast<double>(v)));
        else if (type == "i64") values.push_back(std::to_string(static_cast<std::int64_t>(v)));
        else values.push_back(v ? "true" : "false");
      }
      at += rows * width;
      if (col.value("missing", false)) {
        for (std::size_t r = 0; r < rows; ++r)
          if (static_cast<unsigned char>(body[at + r / 8]) & (1u << (r % 8))) values[r] = "null";
        at += (rows + 7) / 8;
      }
      f.cells[col["id"]] = values;
    }
    out.push_back(std::move(f));
  }
  return out;
}

std::string datum_text(const pbr::Datum& d) {
  if (const auto* x = std::get_if<double>(&d)) return bits(*x);
  if (const auto* i = std::get_if<std::int64_t>(&d)) return std::to_string(*i);
  if (const auto* b = std::get_if<bool>(&d)) return *b ? "true" : "false";
  if (const auto* s = std::get_if<std::string>(&d)) return "text " + *s;
  return "null";
}

// A fixture's value (README, "Values in JSON") against the API's JSON of it (api.md 1.3).
bool same_value(const json& fixture, const json& api) {
  if (fixture.is_object() && fixture.size() == 1 && fixture.contains("f64")) {
    const double want = std::bit_cast<double>(std::stoull(fixture["f64"].get<std::string>(), nullptr, 16));
    if (std::isnan(want)) return api == "NaN";
    if (std::isinf(want)) return api == (want > 0 ? "Inf" : "-Inf");
    return api.is_number() && bits(api.get<double>()) == bits(want);
  }
  if (fixture.is_object() && fixture.size() == 1 && fixture.contains("datetime")) return api == fixture["datetime"];
  if (fixture.is_object()) {
    if (!api.is_object() || api.size() != fixture.size()) return false;
    for (const auto& [k, v] : fixture.items())
      if (!api.contains(k) || !same_value(v, api[k])) return false;
    return true;
  }
  if (fixture.is_array()) {
    if (!api.is_array() || api.size() != fixture.size()) return false;
    for (std::size_t i = 0; i < fixture.size(); ++i)
      if (!same_value(fixture[i], api[i])) return false;
    return true;
  }
  if (fixture.is_number_integer() && api.is_string()) return std::to_string(fixture.get<std::int64_t>()) == api.get<std::string>();
  return fixture == api;
}

std::vector<std::pair<std::string, fs::path>> read_cases() {
  std::vector<std::pair<std::string, fs::path>> out;
  for (const auto& e : fs::recursive_directory_iterator(kFixtures / "read"))
    if (e.path().filename() == "expected.json") {
      const auto dir = e.path().parent_path();
      out.emplace_back(fs::relative(dir, kFixtures / "read").generic_string(), dir);
    }
  std::sort(out.begin(), out.end());
  return out;
}

int connect_to(const fs::path& socket) {
  const int fd = paperboat::posix::unix_socket();
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  std::strncpy(sa.sun_path, socket.c_str(), sizeof sa.sun_path - 1);
  if (::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) != 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

bool alive(int pid) { return ::kill(pid, 0) == 0 && ::waitpid(pid, nullptr, WNOHANG) == 0; }

// A process's children: the helper paperboatd started; and a process's name.
std::vector<int> children(int pid) {
  std::vector<int> out;
#ifdef __APPLE__
  std::vector<pid_t> pids(256);
  const int n = ::proc_listchildpids(pid, pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
  for (int i = 0; i < n; ++i) {
    proc_bsdinfo info{};
    if (::proc_pidinfo(pids[static_cast<size_t>(i)], PROC_PIDTBSDINFO, 0, &info, sizeof info) == sizeof info && info.pbi_status != SZOMB)
      out.push_back(pids[static_cast<size_t>(i)]);
  }
#else
  for (const auto& e : fs::directory_iterator("/proc")) {
    const std::string name = e.path().filename().string();
    if (!std::all_of(name.begin(), name.end(), ::isdigit)) continue;
    std::ifstream stat(e.path() / "stat");
    std::string line;
    std::getline(stat, line);
    const auto close = line.rfind(')');
    if (close == std::string::npos) continue;
    std::istringstream rest(line.substr(close + 2));
    std::string state;
    int ppid = 0;
    rest >> state >> ppid;
    if (ppid == pid && state != "Z") out.push_back(std::stoi(name));
  }
#endif
  return out;
}

std::string name_of(int pid) {
#ifdef __APPLE__
  char name[2 * MAXCOMLEN + 1] = {};
  ::proc_name(pid, name, sizeof name);
  return name;
#else
  return slurp("/proc/" + std::to_string(pid) + "/comm");
#endif
}

// A process's memory in KiB: "VmRSS" now, "VmHWM" its peak (macOS: its physical footprint, now and at its peak).
long kib(int pid, const std::string& field) {
#ifdef __APPLE__
  rusage_info_v4 ru{};
  if (::proc_pid_rusage(pid, RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&ru)) != 0) return -1;
  return static_cast<long>((field == "VmHWM" ? ru.ri_lifetime_max_phys_footprint : ru.ri_phys_footprint) / 1024);
#else
  std::ifstream status("/proc/" + std::to_string(pid) + "/status");
  for (std::string line; std::getline(status, line);)
    if (line.starts_with(field + ":")) return std::stol(line.substr(field.size() + 1));
  return -1;
#endif
}

}  // namespace

TEST_CASE("pbr service: the API cases, in this process and over pbr.sock", "[pbr-service]") {
  REQUIRE_FALSE(api_cases().empty());
  Helper helper;
  for (const auto& [name, dir] : api_cases()) {
    const json c = json::parse(slurp(dir / "case.json"));
    for (const bool http : {false, true}) {
      if (http && kMarks.contains(name)) continue;
      DYNAMIC_SECTION(name << (http ? " (over pbr.sock)" : " (in this process)")) {
        TempDir root;
        fill_root(root.path, c["root"]["files"]);
        const json service = c.contains("service") && c["service"].is_object() ? c["service"] : json::object();
        const std::string via = service.value("via", std::string("paperboatd test"));
        pbrd::Service alone(via.substr(via.find(' ') + 1));
        const Answer reg = http ? over_http(helper.socket, {.method = "POST",
                                                            .route = "roots",
                                                            .headers = {{"Paperboat-Pbr", "0"}},
                                                            .body = json{{"dir", root.path.string()}, {"write", c["root"].value("write", false)}}.dump()})
                                : in_process(alone, {.method = "POST",
                                                     .route = "roots",
                                                     .headers = {{"Paperboat-Pbr", "0"}},
                                                     .body = json{{"dir", root.path.string()}, {"write", c["root"].value("write", false)}}.dump()});
        REQUIRE(reg.status == 200);
        const std::string id = json::parse(reg.body)["root"];
        run_case(c, http ? std::function<Answer(const Call&)>([&](const Call& x) { return over_http(helper.socket, x); }) : std::function<Answer(const Call&)>([&](const Call& x) { return in_process(alone, x); }),
                 id, [&](std::size_t step) { alone.stamp({service.value("by", std::string()), case_at(c, step)}); });
      }
    }
  }
}

TEST_CASE("pbr service: the API cases through the relay of an app's server", "[pbr-service][pbr-relay]") {
  Helper helper;
  for (const auto& [name, dir] : api_cases()) {
    if (kMarks.contains(name)) continue;
    const json c = json::parse(slurp(dir / "case.json"));
    DYNAMIC_SECTION(name) {
      TempDir root;
      fill_root(root.path, c["root"]["files"]);
      pbr::Relay relay(pbr::Client(helper.socket), {.open = [&] { return pbr::Relay::Open{root.path, c["root"].value("write", false)}; }});
      run_case(c, [&](const Call& x) { return through_relay(relay, x); }, "of the page's own");
    }
  }
}

TEST_CASE("pbr service: a page reaches the folder its app's server has open, with its rights, and its app's kept runs", "[pbr-service][pbr-relay]") {
  TempDir home, hub, other;
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const json made = json::parse(slurp(kFixtures / "api/results/case.json"));
  fill_root(hub.path, made["root"]["files"]);
  const std::string file = made["root"]["files"].begin().key();
  fill_root(other.path, {{"theirs.pbr", made["root"]["files"][file]}});
  pbr::Relay::Open open{hub.path, true};
  const pbr::Client service(helper.socket);
  pbr::Relay relay(service, {.open = [&] { return open; }, .spool = "simplicial"});
  const auto ask = [&](const std::string& method, const std::string& route, std::map<std::string, std::string> query, const std::string& body = {},
                       const std::map<std::string, std::string>& headers = {{"Paperboat-Pbr", "0"}}) {
    return through_relay(relay, {.method = method, .route = route, .query = std::move(query), .headers = headers, .body = body});
  };
  const std::string theirs = json::parse(service.take({"POST", "roots", {}, {}, json{{"dir", other.path.string()}, {"write", true}}.dump()}))["root"];
  CHECK(ask("GET", "head", {{"path", file}, {"root", theirs}}).status == 200);
  CHECK(ask("GET", "head", {{"path", "theirs.pbr"}, {"root", theirs}}).status == 404);
  CHECK(ask("GET", "head", {{"path", "../" + other.path.filename().string() + "/theirs.pbr"}}).status == 400);

  // each app's own server keeps a run
  for (const std::string app : {"simplicial", "articula"}) {
    const std::vector<std::pair<std::string, std::string>> kept = {{"root", "spool:" + app}};
    const json run = {{"kind", "results"}, {"spool", app}, {"keep", 1}, {"path", app + ".pbr"}, {"manifest", {{"origin", {{"app", app}}}, {"results", json::object()}}}};
    const std::string id = json::parse(service.take({"POST", "write", {}, {}, run.dump()}))["id"];
    const json table = {{"table", {{"id", "main"}, {"kind", "variable"}}}, {"signals", {{{"id", "x"}, {"table", "main"}}}}};
    service.take({"POST", "write/" + id + "/results/table", kept, {}, table.dump()});
    service.take({"POST", "write/" + id + "/results/rows", {{"root", "spool:" + app}, {"table", "main"}}, {{"content-type", "text/csv"}}, "0,1\n1,2\n"});
    service.take({"POST", "write/" + id + "/finish", kept});
  }
  CHECK(ask("GET", "head", {{"path", "simplicial.pbr"}, {"root", "spool:simplicial"}}).status == 200);
  CHECK(ask("GET", "head", {{"path", "articula.pbr"}, {"root", "spool:articula"}}).status == 404);
  const auto saved = [&](const std::string& app, const std::string& before = {}) {
    const json body = {{"app", "simplicial"}, {"source", {{"spool", app}, {"run", app + ".pbr"}}}, {"to", {{"path", app + ".pbr"}}}};
    return ask("POST", "subset", {}, before + body.dump()).status;
  };
  CHECK(saved("simplicial") == 200);
  CHECK(fs::exists(hub.path / "simplicial.pbr"));
  CHECK(saved("articula") == 403);
  CHECK(saved("articula", "\xEF\xBB\xBF") == 422);
  CHECK_FALSE(fs::exists(hub.path / "articula.pbr"));

  // a write is the page's own, and only where the folder may be written
  const std::string title = R"({"app":"simplicial","title":"Another"})", before = slurp(hub.path / file);
  CHECK(ask("PATCH", "file", {{"path", file}}, title, {}).status == 403);
  open.write = false;
  CHECK(ask("PATCH", "file", {{"path", file}}, title).status == 403);
  CHECK(slurp(hub.path / file) == before);
  open.write = true;
  CHECK(ask("PATCH", "file", {{"path", file}}, title).status == 200);
}

TEST_CASE("pbr service: results' data routes as the results case says", "[pbr-service]") {
  const json c = json::parse(slurp(kFixtures / "api/results/case.json"));
  TempDir root;
  fill_root(root.path, c["root"]["files"]);
  pbrd::Service s("test");
  const std::string id = s.add_root(root.path);
  int served = 0;
  for (const auto& step : c["steps"]) {
    const Call call = call_of(step["request"], id, "");
    DYNAMIC_SECTION(call.route << " " << step["request"].value("query", json::object()).dump()) {
      check_answer(step["response"], in_process(s, call));
    }
    ++served;
  }
  CHECK(served == 7);
}

TEST_CASE("pbr service: every read fixture through the service gives what the library gives alone", "[pbr-service]") {
  Helper helper;
  CHECK(read_cases().size() > 20);
  for (const auto& [name, dir] : read_cases()) {
    const json expected = json::parse(slurp(dir / "expected.json"));
    for (const auto& form : expected["forms"]) {
      const bool zip = form == "zip";
      DYNAMIC_SECTION(name << " (" << form.get<std::string>() << ")") {
        TempDir root;
        const fs::path src = dir / (zip ? "file.pbr" : "folder");
        fs::copy(src, root.path / "run.pbr", fs::copy_options::recursive | fs::copy_options::copy_symlinks);
        const Answer reg = over_http(helper.socket, {.method = "POST", .route = "roots", .headers = {{"Paperboat-Pbr", "0"}}, .body = json{{"dir", root.path.string()}}.dump()});
        REQUIRE(reg.status == 200);
        const std::string id = json::parse(reg.body)["root"];
        auto get = [&](const std::string& route, std::map<std::string, std::string> q = {}) {
          q["root"] = id;
          q["path"] = "run.pbr";
          return over_http(helper.socket, {.route = route, .query = q});
        };
        const Answer head = get("head");
        if (expected["opens"] == false) {
          // a file a reader must refuse: 422, as the library refuses it
          std::string reason;
          try {
            (void)pbr::Container::open(src);
          } catch (const pbr::Refused& e) {
            reason = e.reason;
          }
          REQUIRE(reason == expected["refusal"].get<std::string>());
          CHECK(head.status == 422);
          CHECK(json::parse(head.body)["error"]["code"] == (reason == "version" ? "version" : "invalid"));
          const json check = json::parse(get("check").body);
          CHECK(check["ok"] == false);
          continue;
        }
        REQUIRE(head.status == 200);
        const auto c = pbr::Container::open(src);
        const json h = json::parse(head.body);
        CHECK(h["kind"] == c.kind);
        CHECK(h["form"] == c.form);
        if (fs::exists(src / ".writer"))  // another computer's mark: nobody here can tell, so it is left unsaid
          CHECK_FALSE(h.contains("state"));
        else
          CHECK(h["state"] == (c.stopped ? "stopped" : c.state));
        CHECK(h["etag"] == "sha256:" + pbr::sha256_hex(c.read("manifest.toml")));
        CHECK(h["edited"] == pbr::edited(pbr::marks(c.manifest)));
        // the manifest, every key as the fixture says
        const Answer m = get("manifest");
        CHECK(same_value(expected["manifest"], json::parse(m.body)));
        CHECK(get("manifest", {{"as", "toml"}}).body == c.read("manifest.toml"));
        // the parts: listed or not, their hashes, their bytes as in the folder form
        json parts = json::object();
        const json listed = json::parse(get("parts").body);
        for (const auto& p : listed["parts"]) parts[p["path"].get<std::string>()] = {{"listed", p["listed"]}, {"hash", p["hash"]}};
        json want = json::object();
        for (const auto& [p, part] : c.parts) want[p] = {{"listed", part.listed}, {"hash", c.check(p)}};
        CHECK(parts == want);
        CHECK(parts == expected["parts"]);
        for (const auto& [p, part] : c.parts) {
          INFO(p);
          const Answer bytes = get("part", {{"part", p}});
          CHECK(bytes.status == 200);
          CHECK(bytes.body == c.read(p));
          CHECK(get_or(bytes.trailers, "paperboat-hash") == "sha256:" + pbr::sha256_hex(bytes.body));
        }
        CHECK(json::parse(get("state").body)["newer"]["fields"] == c.unknown.size());
        if (expected["opens"] != "kind") {
          CHECK(get("results/signals").status == 422);
          continue;
        }
        // each table's columns, as frames and as CSV, bit for bit the library's
        const auto r = pbr::Results::open(src);
        const json sig = json::parse(get("results/signals").body);
        for (const auto* t : r.tables) {
          const std::string tid = t->string_or("id");
          INFO("table " << tid);
          const auto cols = r.columns(tid);
          const Answer rows = get("results/rows", {{"table", tid}});
          bool text = false;
          for (const auto& col : cols)
            for (const auto& v : col.values) text = text || std::holds_alternative<std::string>(v);
          if (text) {
            CHECK(rows.status == 422);  // a text column comes as CSV
          } else {
            REQUIRE(rows.status == 200);
            std::map<std::string, std::vector<std::string>> got;
            for (const auto& f : frames(rows.body))
              for (const auto& [cid, values] : f.cells) got[cid].insert(got[cid].end(), values.begin(), values.end());
            for (const auto& col : cols) {
              INFO("column " << col.id);
              REQUIRE(got.contains(col.id));
              std::vector<std::string> lib;
              for (const auto& v : col.values) lib.push_back(datum_text(v));
              CHECK(got[col.id] == lib);
            }
          }
          const Answer csv = get("results/rows", {{"table", tid}, {"as", "csv"}});
          REQUIRE(csv.status == 200);
          auto lib_rows = c.csv(t->string_or("part"));
          std::size_t lines = 0;
          bool quoted = false;  // a quoted cell may hold a line break
          for (const char ch : csv.body) {
            quoted = quoted != (ch == '"');
            lines += ch == '\n' && !quoted;
          }
          pbr::Row row;
          std::size_t want_rows = 0;
          while (lib_rows.next(row)) ++want_rows;
          CHECK(lines == want_rows + 1);
          for (const auto& tj : sig["tables"])
            if (tj["id"] == tid) CHECK(tj["rows"] == want_rows);
        }
        // events, parameters and the log as records: each row's cells as the library reads them
        if (c.has("events.csv")) {
          const json ev = json::parse(get("results/records", {{"part", "events.csv"}}).body);
          const auto lib = r.events();
          REQUIRE(ev["rows"].size() == lib.size());
          for (std::size_t i = 0; i < lib.size(); ++i) {
            if (lib[i].t) CHECK(ev["rows"][i]["t"].is_number() == std::isfinite(*lib[i].t));
            CHECK(ev["rows"][i]["name"] == (lib[i].name ? json(*lib[i].name) : json(nullptr)));
            if (ev["rows"][i].contains("signal"))
              CHECK(ev["rows"][i]["signal"] == (lib[i].signal ? json(*lib[i].signal) : json(nullptr)));
          }
        }
        if (c.has("parameters.csv")) {
          const json pj = json::parse(get("results/records", {{"part", "parameters.csv"}}).body);
          CHECK(pj["rows"].size() == r.parameters().size());
        }
      }
    }
  }
}

TEST_CASE("pbr service: paths beneath the root, never through a link nor a hidden name", "[pbr-service]") {
  TempDir root, outside;
  fs::create_directories(root.path / "runs");
  fs::copy(kFixtures / "read/results/minimal/file.pbr", root.path / "runs/minimal.pbr");
  fs::copy(kFixtures / "read/results/minimal/file.pbr", outside.path / "secret.pbr");
  fs::create_directories(root.path / ".hidden");
  fs::copy(kFixtures / "read/results/minimal/file.pbr", root.path / ".hidden/x.pbr");
  fs::create_symlink(outside.path, root.path / "out");
  fs::create_symlink(outside.path / "secret.pbr", root.path / "runs/link.pbr");
  pbrd::Service s("test");
  const std::string id = s.add_root(root.path);
  auto head = [&](const std::string& path) {
    return in_process(s, {.route = "head", .query = {{"root", id}, {"path", path}}});
  };
  CHECK(head("runs/minimal.pbr").status == 200);
  for (const char* bad : {"../secret.pbr", "/etc/passwd", "runs/../runs/minimal.pbr", ".hidden/x.pbr", "out/secret.pbr",
                          "runs/link.pbr", "runs\\minimal.pbr", "runs//minimal.pbr"}) {
    INFO(bad);
    const auto a = head(bad);
    CHECK(a.status == 400);
    CHECK(json::parse(a.body)["error"]["code"] == "path");
  }
  CHECK(head(std::string(300, 'a') + ".pbr").status == 400);
  // no root, an unknown root, a route with no path
  CHECK(in_process(s, {.route = "head", .query = {{"path", "runs/minimal.pbr"}}}).status == 404);
  CHECK(in_process(s, {.route = "head", .query = {{"root", "r9"}, {"path", "runs/minimal.pbr"}}}).status == 404);
  CHECK(in_process(s, {.route = "head", .query = {{"root", id}}}).status == 422);
  CHECK(in_process(s, {.route = "nowhere", .query = {{"root", id}}}).status == 404);
  // roots: registered only with the header, listed, dropped
  CHECK(in_process(s, {.method = "POST", .route = "roots", .body = json{{"dir", root.path.string()}}.dump()}).status == 403);
  const auto listed = json::parse(in_process(s, {.route = "roots"}).body)["roots"];
  REQUIRE(listed.size() == 1);
  CHECK(listed[0]["dir"] == fs::canonical(root.path).string());
  CHECK(in_process(s, {.method = "DELETE", .route = "roots/" + id, .headers = {{"Paperboat-Pbr", "0"}}}).status == 200);
  CHECK(head("runs/minimal.pbr").status == 404);
  // a file being written, or left by a crash: its .<name>.writing folder, read up to its last whole line, stopped
  const std::string id2 = s.add_root(root.path);
  fs::copy(kFixtures / "read/results/crashed/folder", root.path / "runs/.crashed.pbr.writing", fs::copy_options::recursive);
  const auto crashed = in_process(s, {.route = "head", .query = {{"root", id2}, {"path", "runs/crashed.pbr"}}});
  REQUIRE(crashed.status == 200);
  CHECK(json::parse(crashed.body)["state"] == "stopped");
  CHECK(json::parse(crashed.body)["form"] == "folder");
}

TEST_CASE("pbr service: a part inflates to no more than its manifest lists", "[pbr-service]") {
  // a table of 1 MiB whose manifest says 10 bytes: the zip bomb's shape, stopped at what the manifest lists
  TempDir tmp;
  const fs::path folder = tmp.path / "bomb";
  fs::create_directories(folder / "tables");
  std::string table = "t,x\n";
  while (table.size() < (std::size_t{1} << 20)) table += "0,0\n";
  spit(folder / "tables/main.csv", table);
  spit(folder / "manifest.toml",
       "format = \"paperboat\"\nkind = \"results\"\nversion = \"1.0\"\nkind_version = \"1.0\"\nstate = \"complete\"\n"
       "created = 2026-12-09T14:42:09Z\n\n[origin]\napp = \"simplicial\"\n\n[[part]]\npath = \"tables/main.csv\"\n"
       "type = \"text/csv\"\nbytes = 10\nsha256 = \"" +
           pbr::sha256_hex(table) +
           "\"\nrole = \"table\"\n\n"
           "[[results.table]]\nid = \"main\"\npart = \"tables/main.csv\"\nkind = \"variable\"\nrows = 262143\n\n"
           "[[results.signal]]\nid = \"x\"\ntable = \"main\"\n");
  fs::create_directories(tmp.path / "root");
  pbr::zip_folder(folder, tmp.path / "root/bomb.pbr");
  pbrd::Service s("test");
  const std::string id = s.add_root(tmp.path / "root");
  const auto part = s.handle({.route = "part", .query = {{"root", id}, {"path", "bomb.pbr"}, {"part", "tables/main.csv"}}});
  REQUIRE(part.status == 200);
  std::string got;
  CHECK_THROWS(part.stream([&](std::string_view b) {
    got += b;
    return true;
  }));
  CHECK(got.size() <= std::size_t{1} << 16);  // one read's worth at most, never the whole of it
  const json check = json::parse(in_process(s, {.route = "check", .query = {{"root", id}, {"path", "bomb.pbr"}}}).body);
  CHECK(check["ok"] == false);
  bool limit = false;
  for (const auto& p : check["problems"]) limit = limit || p["code"] == "limit";
  CHECK(limit);
  const Answer rows = in_process(s, {.route = "results/rows", .query = {{"root", id}, {"path", "bomb.pbr"}, {"table", "main"}}});
  INFO(rows.body);
  CHECK(rows.status == 413);
}

TEST_CASE("pbr service: a part's bytes by Range, its hash as a trailer", "[pbr-service]") {
  Helper helper;
  TempDir root;
  fs::copy(kFixtures / "read/results/two-rates/file.pbr", root.path / "two.pbr");
  const Answer reg = over_http(helper.socket, {.method = "POST", .route = "roots", .headers = {{"Paperboat-Pbr", "0"}}, .body = json{{"dir", root.path.string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  const Call call{.route = "part", .query = {{"root", id}, {"path", "two.pbr"}, {"part", "tables/main.csv"}}};
  const std::string whole = slurp(kFixtures / "read/results/two-rates/folder/tables/main.csv");
  const Answer all = over_http(helper.socket, call);
  CHECK(all.body == whole);
  CHECK(get_or(all.trailers, "paperboat-hash") == "sha256:" + pbr::sha256_hex(whole));
  CHECK(get_or(all.headers, "x-content-type-options") == "nosniff");
  const Answer some = over_http(helper.socket, call, "bytes=4-9");
  CHECK(some.status == 206);
  CHECK(some.body == whole.substr(4, 6));
  CHECK(get_or(some.headers, "content-range") == "bytes 4-9/" + std::to_string(whole.size()));
  CHECK(over_http(helper.socket, call, "bytes=-5").body == whole.substr(whole.size() - 5));
  CHECK(over_http(helper.socket, call, "bytes=900-").status == 416);
  // several ranges would inflate the part once each: the whole part answers them, its hash with it
  const Answer many = over_http(helper.socket, call, "bytes=0-3,10-12");
  CHECK(many.status == 200);
  CHECK(many.body == whole);
  CHECK(get_or(many.trailers, "paperboat-hash") == "sha256:" + pbr::sha256_hex(whole));
}

// The QA nits on 0.9.0 (S2, S3, S4): the helper restarting, and what a caller can get wrong.
TEST_CASE("pbr service: a root's id is not one an earlier helper gave, and a restart does not reuse it (S4)", "[pbr-service]") {
  TempDir root;
  pbrd::Service first("test"), second("test");
  const std::string a = first.add_root(root.path), b = second.add_root(root.path);
  CHECK(a != b);  // both are the first root of their helper: "r1" for each before
  CHECK(in_process(second, {.route = "head", .query = {{"root", a}, {"path", "x.pbr"}}}).status == 404);  // the kept id names nothing now
}

TEST_CASE("pbr service: bad input is said in words, with no raw exception, no empty answer and no path of this disk (S2, S3)", "[pbr-service]") {
  TempDir root;
  fs::copy(kFixtures / "read/results/two-rates/file.pbr", root.path / "two.pbr");
  pbrd::Service s("test");
  const std::string id = s.add_root(root.path);
  // a path that is not UTF-8: said, not a 500 with nothing in it
  const Answer bytes = in_process(s, {.route = "head", .query = {{"root", id}, {"path", std::string("\xff\xfe.pbr")}}});
  INFO(bytes.body);
  CHECK(bytes.status != 500);
  CHECK_NOTHROW(json::parse(bytes.body));
  // {"write": "yes"}
  const Answer write = in_process(s, {.method = "POST", .route = "roots", .headers = {{"Paperboat-Pbr", "0"}}, .body = json{{"dir", root.path.string()}, {"write", "yes"}}.dump()});
  INFO(write.body);
  CHECK(write.status == 422);
  CHECK(write.body.find("json.exception") == std::string::npos);
  // an error does not carry where the root is on this disk
  const Answer gone = in_process(s, {.route = "head", .query = {{"root", id}, {"path", "missing.pbr"}}});
  INFO(gone.body);
  CHECK(gone.body.find(root.path.string()) == std::string::npos);
  // from=nan is no time, rows=5-2 ends before it starts: neither answers the whole table
  for (const auto& q : std::vector<std::pair<std::string, std::string>>{{"from", "nan"}, {"to", "NaN"}, {"rows", "5-2"}}) {
    const Answer r = in_process(s, {.route = "results/rows", .query = {{"root", id}, {"path", "two.pbr"}, {"table", "main"}, {"columns", "motor.w"}, {q.first, q.second}, {"as", "csv"}}});
    INFO(q.first << "=" << q.second << ": " << r.body);
    CHECK(r.status == 422);
  }
}

#if defined(__linux__) || defined(__APPLE__)
TEST_CASE("pbr service: paperboatd starts it, lists it in hello, counts its connections, restarts it and stops it",
          "[pbr-service]") {
  TempDir dir;
  const fs::path sock = dir.path / "run/control.sock", pbr_sock = dir.path / "run/pbr.sock";
  fs::create_directories(sock.parent_path());
  // 7 s idle: room for the helper to be started again, below
  const int pid = paperboat::ProcessRunner::run_detached(
      {(kBin / "paperboatd").string(), "--socket", sock.string(), "--state", (dir.path / "state").string(), "--idle-exit", "7"},
      {}, {{"PAPERBOAT_HOME", (dir.path / "home").string()}, {"PAPERBOAT_BACKENDS", "native"}}, dir.path / "daemon.log");
  REQUIRE(pid > 0);
  auto log = [&] { return slurp(dir.path / "daemon.log"); };
  auto hello = [&]() -> json {
    try {
      paperboat::ControlClient c(sock, false);
      return c.call("hello");
    } catch (...) {
      return {};
    }
  };
  json h;
  for (int i = 0; i < 100 && !h.contains("pbr"); ++i, std::this_thread::sleep_for(100ms)) h = hello();
  INFO(log());
  REQUIRE(h.contains("pbr"));
  CHECK(std::find(h["features"].begin(), h["features"].end(), "pbr") != h["features"].end());
  CHECK(h["pbr"]["socket"] == pbr_sock.string());
  CHECK((fs::status(pbr_sock).permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
  const Answer ph = over_http(pbr_sock, {.route = "hello"});
  CHECK(json::parse(ph.body)["protocol"] == "paperboat-pbr/0");
  CHECK(json::parse(ph.body)["version"] == h["version"]);
  // a helper that dies is started again
  auto helpers = [&] {
    auto out = children(pid);
    std::erase_if(out, [](int p) { return name_of(p).find("paperboat-pbr") == std::string::npos; });
    return out;
  };
  const auto first = helpers();
  REQUIRE(first.size() == 1);
  const auto killed = std::chrono::steady_clock::now();
  ::kill(first[0], SIGKILL);
  for (int i = 0; i < 100; ++i, std::this_thread::sleep_for(100ms)) {
    const auto now = helpers();
    if (now.size() == 1 && now[0] != first[0] && hello().contains("pbr")) break;
  }
  // should any of the rest fail: what paperboatd did after the kill, which the log taken above does not have
  INFO("after " << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - killed).count()
                << " ms paperboatd " << (alive(pid) ? "runs" : "is gone") << ", its helpers " << json(helpers()).dump()
                << ", its log:\n"
                << log());
  CHECK(hello().contains("pbr"));
  CHECK(over_http(pbr_sock, {.route = "hello"}).status == 200);
  // an open pbr connection keeps paperboatd from its idle exit (7 s here); closed, it goes, and the helper with it
  const int held = connect_to(pbr_sock);
  REQUIRE(held >= 0);
  std::this_thread::sleep_for(8500ms);
  CHECK(alive(pid));
  ::close(held);
  for (int i = 0; i < 150 && alive(pid); ++i) std::this_thread::sleep_for(100ms);
  CHECK_FALSE(alive(pid));
  ::waitpid(pid, nullptr, 0);
  for (int i = 0; i < 50 && fs::exists(pbr_sock); ++i) std::this_thread::sleep_for(100ms);
  CHECK_FALSE(fs::exists(pbr_sock));
  if (alive(pid)) {
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
  }
}
#endif

#if defined(__linux__) || defined(__APPLE__)
namespace {

// A paperboatd of the test's own and its helper's pid.
struct Daemon {
  TempDir dir;
  fs::path sock = dir.path / "run/control.sock", pbr_sock = dir.path / "run/pbr.sock";
  int pid = -1;
  explicit Daemon(const std::string& idle_exit = "0", const fs::path& bin = kBin) {
    fs::create_directories(sock.parent_path());
    pid = paperboat::ProcessRunner::run_detached(
        {(bin / "paperboatd").string(), "--socket", sock.string(), "--state", (dir.path / "state").string(), "--idle-exit", idle_exit},
        {}, {{"PAPERBOAT_HOME", (dir.path / "home").string()}, {"PAPERBOAT_BACKENDS", "native"}}, dir.path / "daemon.log");
    REQUIRE(pid > 0);
  }
  ~Daemon() {
    if (pid > 0 && alive(pid)) {
      ::kill(pid, SIGKILL);
      ::waitpid(pid, nullptr, 0);
    }
  }
  int helper() const {
    for (const int p : children(pid))
      if (name_of(p).find("paperboat-pbr") != std::string::npos) return p;
    return -1;
  }
  std::string log() const { return slurp(dir.path / "daemon.log"); }
  // the helper that took `was`'s place, once paperboatd lists it (-1: none did). paperboatd is asked nothing before a
  // new one is there, as a request would itself keep an idle one from going
  int next_helper(int was) const {
    for (int i = 0; i < 100; ++i, std::this_thread::sleep_for(100ms)) {
      const int now = helper();
      if (now <= 0 || now == was) continue;
      try {
        paperboat::ControlClient c(sock, false);
        if (c.call("hello").contains("pbr")) return now;
      } catch (...) {
      }
    }
    return -1;
  }
  bool serving() const {
    try {
      return over_http(pbr_sock, {.route = "hello"}).status == 200;
    } catch (...) {
      return false;
    }
  }
  void wait_serving() const {
    for (int i = 0; i < 100 && !(fs::exists(pbr_sock) && serving()); ++i) std::this_thread::sleep_for(100ms);
    REQUIRE(serving());
  }
  // asks it to go if nothing holds it: false when it says it is busy
  bool stop_if_idle() const {
    try {
      paperboat::ControlClient c(sock, false);
      c.call("shutdown", {{"if_idle", true}});
      return true;
    } catch (...) {
      return false;
    }
  }
  bool exited(int timeout_s) {
    for (int i = 0; i < timeout_s * 10; ++i) {
      if (::waitpid(pid, nullptr, WNOHANG) == pid) return true;
      std::this_thread::sleep_for(100ms);
    }
    return false;
  }
};

// Whether a process of ours or one that was reparented is gone: not there, or a zombie nobody has reaped yet.
bool gone(int pid) {
#ifdef __APPLE__
  proc_bsdinfo info{};
  return ::proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof info) != sizeof info || info.pbi_status == SZOMB;
#else
  std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
  std::string line;
  if (!std::getline(stat, line)) return true;
  const auto close = line.rfind(')');
  return close != std::string::npos && line.size() > close + 2 && line[close + 2] == 'Z';
#endif
}

}  // namespace

TEST_CASE("pbr service: a helper that cannot be started is tried again, not given up on", "[pbr-service]") {
  TempDir bin;
  for (const char* name : {"paperboatd", "paperboat-pbr"}) fs::copy_file(kBin / name, bin.path / name);
  Daemon d("0", bin.path);
  d.wait_serving();
  const int first = d.helper();
  REQUIRE(first > 0);
  fs::rename(bin.path / "paperboat-pbr", bin.path / "away");
  ::kill(first, SIGKILL);
  for (int i = 0; i < 100 && d.log().find("cannot start") == std::string::npos; ++i) std::this_thread::sleep_for(100ms);
  INFO(d.log());
  REQUIRE(d.log().find("cannot start") != std::string::npos);
  fs::rename(bin.path / "away", bin.path / "paperboat-pbr");
  const int next = d.next_helper(first);
  INFO(d.log());
  CHECK(next > 0);
}

// A process paperboatd starts at the wrong moment takes a copy of the helper's end of the pair with it (a Mac cannot
// make the pair close-on-exec at once), and the pair then does not end with the helper.
TEST_CASE("pbr service: a helper that dies is started again while another process holds its end of the pair", "[pbr-service]") {
  TempDir bin;
  fs::copy_file(kBin / "paperboatd", bin.path / "paperboatd");
  const fs::path holders = bin.path / "holders";
  spit(bin.path / "paperboat-pbr", "#!/bin/sh\nsleep 60 &\necho $! >> '" + holders.string() + "'\nexec '" +
                                       (kBin / "paperboat-pbr").string() + "' \"$@\"\n");
  fs::permissions(bin.path / "paperboat-pbr", fs::perms::owner_all);
  struct Holders {  // stopped by their pids, however the test ends
    fs::path file;
    ~Holders() {
      std::istringstream pids(slurp(file));
      for (int pid = 0; pids >> pid;)
        if (pid > 1) ::kill(pid, SIGKILL);
    }
  } stop_holders{holders};
  Daemon d("0", bin.path);
  d.wait_serving();
  const int first = d.helper();
  REQUIRE(first > 0);
  ::kill(first, SIGKILL);
  const int next = d.next_helper(first);
  INFO(d.log());
  CHECK(next > 0);
}

// A results window that sits open says nothing for longer than the idle time; when the helper dies, its connections
// count as none at once. The idle time leaves room for the next helper's start (a pause, then the program), which a Mac now
// and then takes over 3 s for; the daemon's own idle time is 600 s.
TEST_CASE("pbr service: a helper that dies while only its connections held paperboatd is started again", "[pbr-service]") {
  Daemon d("7");
  d.wait_serving();
  const int first = d.helper();
  REQUIRE(first > 0);
  const int held = connect_to(d.pbr_sock);
  REQUIRE(held >= 0);
  std::this_thread::sleep_for(8500ms);
  ::kill(first, SIGKILL);
  const int next = d.next_helper(first);
  ::close(held);
  INFO(d.log());
  CHECK(next > 0);
  CHECK(alive(d.pid));
}

TEST_CASE("pbr service: paperboatd stopping takes its helper with it, however it stops", "[pbr-service]") {
  SECTION("on SIGTERM") {
    Daemon d;
    d.wait_serving();
    const int helper = d.helper();
    REQUIRE(helper > 0);
    ::kill(d.pid, SIGTERM);
    CHECK(d.exited(15));
    for (int i = 0; i < 50 && !gone(helper); ++i) std::this_thread::sleep_for(100ms);
    CHECK(gone(helper));
    CHECK_FALSE(fs::exists(d.pbr_sock));
  }
  SECTION("on SIGKILL: the helper sees its end of the socket pair close") {
    Daemon d;
    d.wait_serving();
    const int helper = d.helper();
    REQUIRE(helper > 0);
    ::kill(d.pid, SIGKILL);
    ::waitpid(d.pid, nullptr, 0);
    for (int i = 0; i < 100 && !gone(helper); ++i) std::this_thread::sleep_for(100ms);
    CHECK(gone(helper));
    if (!gone(helper)) ::kill(helper, SIGKILL);
  }
  SECTION("asked to stop as it starts, whenever the helper is on its way up") {
    // a stop between the watcher's check and the helper's pid being known used to leave paperboatd waiting for ever
    for (int delay_ms : {0, 1, 3, 8, 20, 50, 120}) {
      Daemon d;
      // until it is paperboatd: a signal before the exec reaches a copy of this test, whose handler reports a failure
      for (int i = 0; i < 200 && name_of(d.pid).find("paperboatd") == std::string::npos; ++i)
        std::this_thread::sleep_for(5ms);
      std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
      ::kill(d.pid, SIGTERM);
      INFO("after " << delay_ms << " ms");
      CHECK(d.exited(15));
    }
  }
}

TEST_CASE("pbr service: paperboatd does not retire while a pbr connection is open", "[pbr-service]") {
  Daemon d;
  d.wait_serving();
  const int held = connect_to(d.pbr_sock);
  REQUIRE(held >= 0);
  std::this_thread::sleep_for(500ms);  // the helper has told paperboatd
  CHECK_FALSE(d.stop_if_idle());  // a reading client is not cut off
  CHECK(alive(d.pid));
  CHECK(d.serving());
  ::close(held);
  // closed, the helper tells paperboatd, and it may go
  bool stopped = false;
  for (int i = 0; i < 50 && !stopped; ++i) {
    d.stop_if_idle();
    stopped = d.exited(1);
  }
  CHECK(stopped);
}

TEST_CASE("pbr service: paperboatd does not retire while a file is being written", "[pbr-service]") {
  Daemon d;
  d.wait_serving();
  TempDir root;
  auto post = [&](const std::string& route, const std::string& body, std::map<std::string, std::string> query = {}) {
    // each call its own connection, closed at once: between them only the unfinished write holds paperboatd
    const Answer a = over_http(d.pbr_sock, {.method = "POST",
                                            .route = route,
                                            .query = std::move(query),
                                            .headers = {{"Paperboat-Pbr", "0"}},
                                            .body = body});
    INFO(a.body);
    REQUIRE(a.status == 200);
    return json::parse(a.body);
  };
  const std::string rid = post("roots", json{{"dir", root.path.string()}, {"write", true}}.dump())["root"];
  const std::string id = post("write",
                              R"({"kind":"results","manifest":{"origin":{"app":"a"}},"path":"r.pbr"})",
                              {{"root", rid}})["id"];
  std::this_thread::sleep_for(500ms);  // the helper has told paperboatd
  CHECK_FALSE(d.stop_if_idle());
  CHECK(alive(d.pid));
  post("write/" + id + "/finish", "{}", {{"root", rid}});
  bool stopped = false;
  for (int i = 0; i < 50 && !stopped; ++i) {
    d.stop_if_idle();
    stopped = d.exited(1);
  }
  CHECK(stopped);
}
#endif

TEST_CASE("pbr service: paperboat pbr inspect finds a file's source from its hub, wherever it is asked from", "[pbr-service]") {
  TempDir dir;
  for (const auto* folder : {"hub/.paperboat", "hub/runs", "hub/flows"}) fs::create_directories(dir.path / folder);
  std::ofstream(dir.path / "hub/.paperboat/hub.toml") << "";
  std::ofstream(dir.path / "hub/flows/motor-control.psf") << "changed since\n";
  fs::copy(kFixtures / "read/results/made-of/file.pbr", dir.path / "hub/runs/speed.pbr");
  // a run an app keeps under .paperboat/, of the hub and of a folder that is no hub
  for (const auto* folder : {"hub/.paperboat/articula/runs", "plain/.paperboat/articula/runs", "plain/flows"}) fs::create_directories(dir.path / folder);
  std::ofstream(dir.path / "plain/flows/motor-control.psf") << "changed since\n";
  for (const auto* at : {"hub/.paperboat/articula/runs/speed.pbr", "plain/.paperboat/articula/runs/speed.pbr"})
    fs::copy(dir.path / "hub/runs/speed.pbr", dir.path / at);
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_HOME", (dir.path / "home").string()},
                                                                {"PAPERBOAT_RUNTIME_DIR", (dir.path / "run").string()},
                                                                {"PAPERBOAT_BACKENDS", "native"}};
  for (const auto* at : {"hub/runs/speed.pbr", "hub/.paperboat/articula/runs/speed.pbr", "plain/.paperboat/articula/runs/speed.pbr"})
    for (const fs::path& from : {dir.path, dir.path / "hub", (dir.path / at).parent_path()}) {
      const std::string file = (dir.path / at).lexically_relative(from).generic_string();
      const auto r = paperboat::ProcessRunner::run_sync({(kBin / "paperboat").string(), "pbr", "inspect", file}, from, env, 60s);
      INFO(at << " from " << from.string() << ": " << r.stdout_text << r.stderr_text);
      // named as it was asked, or by its name alone when its path has a hidden folder
      const bool kept = std::string_view(at).find(".paperboat") != std::string_view::npos;
      CHECK(r.stdout_text.starts_with((kept ? std::string("speed.pbr") : file) + ": "));
      CHECK(r.stdout_text.find("source: flows/motor-control.psf (stale)\n") != std::string::npos);  // there, not "missing"
    }
}

TEST_CASE("pbr service: paperboat pbr inspect, check and kinds give the routes' answers, alone and through paperboatd",
          "[pbr-service]") {
  TempDir dir;
  fs::create_directories(dir.path / "hub/runs");
  fs::copy(kFixtures / "read/container/edited/file.pbr", dir.path / "hub/runs/edited.pbr");
  fs::copy(kFixtures / "read/container/bad-hash/file.pbr", dir.path / "hub/runs/bad.pbr");
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_HOME", (dir.path / "home").string()},
                                                                {"PAPERBOAT_RUNTIME_DIR", (dir.path / "run").string()},
                                                                {"PAPERBOAT_BACKENDS", "native"}};
  auto cli = [&](std::vector<std::string> args) {
    args.insert(args.begin(), (kBin / "paperboat").string());
    return paperboat::ProcessRunner::run_sync(args, dir.path / "hub", env, 60s);
  };
  pbrd::Service s("test");
  const std::string id = s.add_root(dir.path / "hub");
  auto route = [&](const std::string& r, const std::string& path) {
    return json::parse(in_process(s, {.route = r, .query = {{"root", id}, {"path", path}}}).body);
  };
  auto both = [&](bool service) {
    auto r = cli({"pbr", "inspect", "runs/edited.pbr", "--json"});
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    json j = json::parse(r.stdout_text);
    CHECK(j["service"] == service);
    CHECK(j["head"] == route("head", "runs/edited.pbr"));
    CHECK(j["parts"] == route("parts", "runs/edited.pbr")["parts"]);
    CHECK(j["edits"] == route("edits", "runs/edited.pbr")["edits"]);
    r = cli({"pbr", "inspect", "runs/edited.pbr"});
    CHECK(r.exit_code == 0);
    CHECK(r.stdout_text.find("Edited\n") != std::string::npos);
    r = cli({"pbr", "check", "runs/bad.pbr", "--json"});
    CHECK(r.exit_code == 1);
    CHECK(json::parse(r.stdout_text) == route("check", "runs/bad.pbr"));
    r = cli({"pbr", "check", (dir.path / "hub/runs/edited.pbr").string()});  // an absolute path too
    CHECK(r.exit_code == 0);
    CHECK(r.stdout_text.find("note edited") != std::string::npos);
    r = cli({"pbr", "kinds", "--json"});
    CHECK(json::parse(r.stdout_text) == registry("kinds"));
    r = cli({"pbr", "inspect", "runs/none.pbr"});
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("no file runs/none.pbr") != std::string::npos);
    CHECK(cli({"pbr", "inspect"}).exit_code == 2);
  };
  SECTION("alone: no paperboatd") { both(false); }
  SECTION("through paperboatd's service") {
    fs::create_directories(dir.path / "run");
    std::vector<std::pair<std::string, std::string>> denv = env;
    const int pid = paperboat::ProcessRunner::run_detached(
        {(kBin / "paperboatd").string(), "--state", (dir.path / "state").string(), "--idle-exit", "0"}, {}, denv,
        dir.path / "daemon.log");
    REQUIRE(pid > 0);
    for (int i = 0; i < 100 && !fs::exists(dir.path / "run/pbr.sock"); ++i) std::this_thread::sleep_for(100ms);
    REQUIRE(fs::exists(dir.path / "run/pbr.sock"));
    both(true);
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
  }
}

namespace {

// A results file whose parts are `parts` (path to bytes), each listed by what it really holds: a table "main" of the
// signal x in tables/main.csv, and any other part a file may carry. A zip, or with `zipped` false the folder form.
fs::path file_of(const fs::path& root, const std::string& name, const std::map<std::string, std::string>& parts,
                 const std::map<std::string, std::string>& unlisted = {}, const std::string& lie = {}, bool zipped = true) {
  TempDir scratch;
  const fs::path folder = zipped ? scratch.path / "folder" : root / name;
  std::string manifest =
      "format = \"paperboat\"\nkind = \"results\"\nversion = \"1.0\"\nkind_version = \"1.0\"\nstate = \"complete\"\n"
      "created = 2026-12-09T14:42:09Z\n\n[origin]\napp = \"simplicial\"\n\n";
  for (const auto& [path, bytes] : parts) {
    spit(folder / path, bytes);
    manifest += "[[part]]\npath = \"" + path + "\"\ntype = \"text/csv\"\nbytes = " + std::to_string(bytes.size()) +
                "\nsha256 = \"" + (lie.empty() ? pbr::sha256_hex(bytes) : lie) + "\"\nrole = \"" +
                (path.starts_with("tables/") ? "table" : path.substr(0, path.find('.'))) + "\"\n\n";
  }
  for (const auto& [path, bytes] : unlisted) spit(folder / path, bytes);  // in the file, not in its manifest
  manifest +=
      "[[results.table]]\nid = \"main\"\npart = \"tables/main.csv\"\nkind = \"variable\"\n\n"
      "[[results.signal]]\nid = \"x\"\ntable = \"main\"\n";
  spit(folder / "manifest.toml", manifest);
  if (zipped) {
    fs::create_directories(root);
    pbr::zip_folder(folder, root / name);
  }
  return root / name;
}

std::uint64_t counted(const std::string& body, std::size_t& frames, std::size_t& widest, std::size_t width) {
  // the rows of every columns frame of a body, how many frames, and the biggest frame's bytes
  std::uint64_t rows = 0;
  std::size_t at = 0;
  while (at < body.size()) {
    const auto nl = body.find('\n', at);
    REQUIRE(nl != std::string::npos);
    const json head = json::parse(body.substr(at, nl - at));
    const std::size_t n = head["rows"].get<std::size_t>();
    const std::size_t size = nl + 1 - at + n * width;
    widest = std::max(widest, size);
    rows += n;
    at = nl + 1 + n * width;
    ++frames;
  }
  REQUIRE(at == body.size());
  return rows;
}

}  // namespace

TEST_CASE("pbr service: a wide table's frames are held to their bytes, not to 65 536 rows", "[pbr-service]") {
  // 3 000 signals of 800 rows: a frame of 65 536 rows would hold 1.5 GB of values; the bytes cap makes it about 8 MiB
  TempDir tmp;
  fs::create_directories(tmp.path / "root");
  constexpr int kSignals = 3000;
  constexpr int kRows = 800;
  const fs::path file = tmp.path / "root/wide.pbr";
  {
    pbr::Value m;
    m.set("created", pbr::Value::datetime("2026-12-14T00:00:00Z"));
    pbr::Value results;
    std::vector<pbr::Value> signals;
    std::vector<std::string> ids = {"t"};
    for (int i = 0; i < kSignals; ++i) {
      pbr::Value sg;
      sg.set("id", "s" + std::to_string(i));
      sg.set("table", "main");
      signals.push_back(sg);
      ids.push_back("s" + std::to_string(i));
    }
    results.set("signal", pbr::Value::array(signals));
    m.set("results", results);
    pbr::ResultsWriter w(file, m);
    auto& table = w.open_table("main", ids);
    std::vector<pbr::Datum> row(ids.size());
    for (int r = 0; r < kRows; ++r) {
      row[0] = r * 0.5;
      for (int i = 1; i <= kSignals; ++i) row[static_cast<std::size_t>(i)] = static_cast<double>((r + i) % 7);
      table.append(row);
    }
    w.close();
  }
  pbrd::Service s("test");
  const std::string id = s.add_root(tmp.path / "root");
  const Answer rows = in_process(s, {.route = "results/rows", .query = {{"root", id}, {"path", "wide.pbr"}, {"table", "main"}}});
  REQUIRE(rows.status == 200);
  std::size_t frames = 0, widest = 0;
  const std::size_t width = 8 * (kSignals + 1);
  CHECK(counted(rows.body, frames, widest, width) == kRows);
  CHECK(frames >= 3);
  CHECK(widest <= (std::size_t{8} << 20) + (std::size_t{256} << 10));  // the cap, and a header's room
  const auto limits = s.limits();
  CHECK(limits.frame_bytes == std::uint64_t{8} << 20);
}

TEST_CASE("pbr service: a hostile part of one long line is refused at its limit, never held", "[pbr-service]") {
  TempDir tmp;
  const fs::path root = tmp.path / "root";
  fs::create_directories(root);  // a root is registered before its files are made
  // 40 MiB in a single cell: it deflates to a few dozen KiB, inside the ratio, and its manifest tells the truth
  const std::string cell(std::size_t{40} << 20, 'x');
  struct Shape {
    const char* name;
    std::string main, events;
  };
  const std::vector<Shape> shapes = {
      {"a long cell in a row", "t,x\n0," + cell + "\n", "t,name\n"},
      {"a long header", "t," + cell + "\n", "t,name\n"},
      // each empty cell is a Cell and its place in the row: a row of commas holds as much as one of text
      {"a row of commas", "t,x\n" + std::string(std::size_t{20} << 20, ',') + "\n", "t,name\n"},
      {"a long quoted cell", "t,x\n0,\"" + cell + "\"\n", "t,name\n"},
  };
  Helper helper({{"PAPERBOAT_PBR_AS_BYTES", "0"}});  // no address cap: it is the row limit that holds it
  const Answer reg = over_http(helper.socket, {.method = "POST", .route = "roots", .headers = {{"Paperboat-Pbr", "0"}}, .body = json{{"dir", root.string()}}.dump()});
  const std::string hid = json::parse(reg.body)["root"];
  pbrd::Service s("test");
  const std::string id = s.add_root(tmp.path);
  std::size_t n = 0;
  for (const auto& shape : shapes) {
    DYNAMIC_SECTION(shape.name) {
      const std::string name = "hostile" + std::to_string(n++) + ".pbr";
      file_of(root, name, {{"tables/main.csv", shape.main}, {"events.csv", shape.events}});
      const long before = kib(helper.pid, "VmRSS");
      for (const char* route : {"results/signals", "results/at"}) {
        const Call call{.route = route, .query = {{"root", hid}, {"path", name}, {"t", "1"}}};
        const Answer a = over_http(helper.socket, call);
        INFO(route << ": " << a.body.substr(0, 300));
        CHECK(a.status == 413);
        CHECK(json::parse(a.body)["error"]["code"] == "limit");
        CHECK(a.body.find("tables/main.csv") != std::string::npos);  // it names the part
      }
      // check says it too, as a problem of the part, and the file is still answered after
      const json check = json::parse(over_http(helper.socket, {.route = "check", .query = {{"root", hid}, {"path", name}}}).body);
      bool limit = false;
      for (const auto& p : check["problems"]) limit = limit || (p["code"] == "limit" && p.value("part", "") == "tables/main.csv");
      CHECK(limit);
      CHECK(over_http(helper.socket, {.route = "head", .query = {{"root", hid}, {"path", name}}}).status == 200);
      // the rows route has answered 200 before it reads the row: its body ends short, never whole
      std::uint64_t got = 0;
      httplib::Client http(helper.socket.string());
      http.set_address_family(AF_UNIX);
      http.set_read_timeout(60s);
      auto res = http.Get("/pbr/0/results/rows?root=" + hid + "&path=" + name + "&table=main&as=csv", httplib::Headers{},
                          [&](const char*, std::size_t m) {
                            got += m;
                            return true;
                          });
      CHECK(got < (std::size_t{1} << 20));
      CHECK((!res || res->status != 200 || got < 64));
      // the helper held a row's worth at most, not the 40 MiB line (and the doubling of a string that grows)
      const long after = kib(helper.pid, "VmHWM");
      INFO("helper: " << before << " KiB before, a peak of " << after << " KiB");
      CHECK(after - before < 96 * 1024);
      // the same through the service in this process
      CHECK(in_process(s, {.route = "results/signals", .query = {{"root", id}, {"path", "root/" + name}}}).status == 413);
    }
  }
  SECTION("events.csv, through results/records") {
    file_of(root, "events.pbr", {{"tables/main.csv", "t,x\n"}, {"events.csv", "t,name\n0," + cell + "\n"}});
    const Answer a = over_http(helper.socket, {.route = "results/records", .query = {{"root", hid}, {"path", "events.pbr"}, {"part", "events.csv"}}});
    CHECK(a.status == 413);
    CHECK(a.body.find("events.csv") != std::string::npos);
  }
  SECTION("a row under the limit is read") {
    // 1 MiB of text that doesn't deflate to nothing: a part that does would stop at the ratio, not the row
    std::mt19937 rng(7);
    std::string text(std::size_t{1} << 20, 'a');
    for (auto& c : text) c = static_cast<char>('a' + rng() % 26);
    file_of(root, "fine.pbr", {{"tables/main.csv", "t,x\n0,1\n1," + text + "\n"}});
    CHECK(over_http(helper.socket, {.route = "results/signals", .query = {{"root", hid}, {"path", "fine.pbr"}}}).status == 200);
  }
  SECTION("GET limits lists the row limit") {
    const json l = json::parse(over_http(helper.socket, {.route = "limits"}).body);
    CHECK(l["row_bytes"] == std::uint64_t{16} << 20);
    CHECK(l["frame_bytes"] == std::uint64_t{8} << 20);
    CHECK(l["records"] == 10000);
  }
}

TEST_CASE("pbr::Rows holds a row to its limit", "[pbr-service]") {
  struct Mem : pbr::Stream {
    std::string text;
    std::size_t at = 0;
    explicit Mem(std::string t) : text(std::move(t)) {}
    std::size_t read(char* out, std::size_t n) override {
      n = std::min(n, text.size() - at);
      std::memcpy(out, text.data() + at, n);
      at += n;
      return n;
    }
  };
  auto rows = [](std::string text, std::uint64_t most) { return pbr::Rows("t.csv", std::make_unique<Mem>(std::move(text)), most); };
  pbr::Row row;
  auto first = rows("a,b\n1,2\n", 4 * pbr::kCellBytes);
  CHECK(first.next(row));
  CHECK_THROWS_AS(rows("a,b\n" + std::string(100, 'x') + ",2\n", 2 * pbr::kCellBytes + 10).next(row), pbr::LimitError);
  CHECK_THROWS_AS(rows(std::string(100, 'a') + ",b\n", 2 * pbr::kCellBytes + 10), pbr::LimitError);
  CHECK_THROWS_AS(rows("a,b\n,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,\n", 4 * pbr::kCellBytes).next(row), pbr::LimitError);
  // a LimitError is an Error, and names the part and the row
  try {
    rows("a,b\n" + std::string(100, 'x') + ",2\n", 2 * pbr::kCellBytes + 10).next(row);
    FAIL("no limit");
  } catch (const pbr::Error& e) {
    CHECK(std::string(e.what()).starts_with("t.csv, row 2: "));
  }
}

TEST_CASE("pbr service: a part past its ratio, or past the size its zip gives, stops", "[pbr-service]") {
  TempDir tmp;
  const fs::path root = tmp.path / "root";
  // 100 MiB of zeros packs about 1 000 to 1: a part the manifest doesn't list holds no more than 1 000 times its packed size
  const std::string zeros(std::size_t{100} << 20, '0');
  file_of(root, "unlisted.pbr", {{"tables/main.csv", "t,x\n0,1\n"}}, {{"extra.bin", zeros}});
  const fs::path lying = file_of(root, "lying.pbr", {{"tables/main.csv", std::string(std::size_t{1} << 20, '0')}});
  {
    // a central directory that says the table is 10 bytes, with 1 MiB deflated behind it
    std::string bytes = slurp(lying);
    std::size_t patched = 0;
    for (std::size_t i = 0; i + 46 < bytes.size(); ++i) {
      if (bytes.compare(i, 4, "PK\x01\x02", 4) != 0) continue;
      const auto nlen = static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[i + 28]) | (static_cast<unsigned char>(bytes[i + 29]) << 8));
      if (bytes.compare(i + 46, nlen, "tables/main.csv") != 0) continue;
      bytes[i + 24] = 10;
      bytes[i + 25] = bytes[i + 26] = bytes[i + 27] = 0;
      ++patched;
    }
    REQUIRE(patched == 1);
    spit(lying, bytes);
  }
  Helper helper;
  const Answer reg = over_http(helper.socket, {.method = "POST", .route = "roots", .headers = {{"Paperboat-Pbr", "0"}}, .body = json{{"dir", root.string()}}.dump()});
  const std::string hid = json::parse(reg.body)["root"];
  pbrd::Service s("test");
  const std::string id = s.add_root(root);
  auto bytes_of = [](const fs::path& socket, const Call& call, std::uint64_t& got) {
    httplib::Client http(socket.string());
    http.set_address_family(AF_UNIX);
    http.set_read_timeout(120s);
    std::string target = "/pbr/0/" + call.route + "?";
    for (const auto& [k, v] : call.query) target += k + "=" + v + "&";
    got = 0;
    auto res = http.Get(target, httplib::Headers{}, [&](const char*, std::size_t n) {
      got += n;
      return true;
    });
    return res;
  };
  SECTION("an unlisted part: inflate_ratio") {
    const auto part = s.handle({.route = "part", .query = {{"root", id}, {"path", "unlisted.pbr"}, {"part", "extra.bin"}}});
    REQUIRE(part.status == 200);
    std::uint64_t got = 0;
    CHECK_THROWS(part.stream([&](std::string_view b) {
      got += b.size();
      return true;
    }));
    CHECK(got < zeros.size());
    std::uint64_t over_got = 0;
    const auto res = bytes_of(helper.socket, {.route = "part", .query = {{"root", hid}, {"path", "unlisted.pbr"}, {"part", "extra.bin"}}}, over_got);
    CHECK(over_got < zeros.size());
    CHECK((!res || res->status != 200 || over_got < zeros.size()));
    // the helper is still serving
    CHECK(over_http(helper.socket, {.route = "hello"}).status == 200);
  }
  SECTION("a central directory that understates its entry: its own size") {
    CHECK_THROWS_AS(pbr::Container::open(lying).read("tables/main.csv"), pbr::Error);
    const auto part = s.handle({.route = "part", .query = {{"root", id}, {"path", "lying.pbr"}, {"part", "tables/main.csv"}}});
    REQUIRE(part.status == 200);
    std::uint64_t got = 0;
    CHECK_THROWS(part.stream([&](std::string_view b) {
      got += b.size();
      return true;
    }));
    CHECK(got < (std::size_t{1} << 20));
    Call over{.route = "part", .query = {{"root", hid}, {"path", "lying.pbr"}, {"part", "tables/main.csv"}}};
    std::uint64_t over_got = 0;
    const auto res = bytes_of(helper.socket, over, over_got);
    CHECK(over_got < (std::size_t{1} << 20));
    CHECK((!res || res->status != 200 || over_got < (std::size_t{1} << 20)));
    CHECK(over_http(helper.socket, {.route = "hello"}).status == 200);
  }
}

#ifdef __linux__
TEST_CASE("pbr service: the helper's address space is capped", "[pbr-service]") {
  auto cap_of = [](int pid) -> std::string {
    std::ifstream limits("/proc/" + std::to_string(pid) + "/limits");
    for (std::string line; std::getline(limits, line);)
      if (line.starts_with("Max address space")) {
        std::istringstream in(line.substr(17));
        std::string soft;
        in >> soft;
        return soft;
      }
    return {};
  };
  {
    Helper helper;
    CHECK(cap_of(helper.pid) == std::to_string(std::uint64_t{8} << 30));
  }
  {
    Helper helper({{"PAPERBOAT_PBR_AS_BYTES", std::to_string(std::uint64_t{2} << 30)}});
    CHECK(cap_of(helper.pid) == std::to_string(std::uint64_t{2} << 30));
    CHECK(over_http(helper.socket, {.route = "hello"}).status == 200);
  }
}

TEST_CASE("pbr service: a columns frame's rows are not made before its bytes are counted", "[pbr-service]") {
  // a cap that the rows these frames promise would not fit under: made first, they end the request with another error
  Helper helper({{"PAPERBOAT_PBR_AS_BYTES", std::to_string(std::uint64_t{1} << 30)}});
  TempDir root;
  auto call = [&](const std::string& route, const std::string& body, std::map<std::string, std::string> query = {},
                  const std::string& type = "application/json") {
    return over_http(helper.socket, {.method = "POST",
                                     .route = route,
                                     .query = std::move(query),
                                     .headers = {{"Paperboat-Pbr", "0"}},
                                     .body = body,
                                     .type = type});
  };
  const std::string rid = json::parse(call("roots", json{{"dir", root.path.string()}, {"write", true}}.dump()).body)["root"];
  const pbrd::ojson manifest = {{"created", "2026-12-09T14:42:09Z"}, {"origin", {{"app", "simplicial"}}}, {"results", pbrd::ojson::object()}};
  const Answer started =
      call("write", pbrd::ojson{{"kind", "results"}, {"manifest", manifest}, {"path", "r.pbr"}}.dump(), {{"root", rid}});
  INFO(started.body);
  REQUIRE(started.status == 200);
  const std::string id = json::parse(started.body)["id"];
  pbrd::ojson signals = pbrd::ojson::array(), columns = pbrd::ojson::array({{{"id", "t"}, {"type", "f64"}}});
  for (int i = 0; i < 31; ++i) {
    const std::string name = "x" + std::to_string(i);
    signals.push_back({{"id", name}});
    columns.push_back({{"id", name}, {"type", "f64"}});
  }
  REQUIRE(call("write/" + id + "/results/table", pbrd::ojson{{"table", {{"id", "main"}}}, {"signals", signals}}.dump(),
               {{"root", rid}})
              .status == 200);

  const std::size_t rows = 2'000'000;
  const std::string bytes(rows * 8, '\0');  // enough for one column, not for 32
  for (const auto& [listed, says] : {std::pair{pbrd::ojson::array(), "every column"}, std::pair{columns, "cut short"}}) {
    const Answer a = call("write/" + id + "/results/rows", pbrd::ojson{{"columns", listed}, {"rows", rows}}.dump() + "\n" + bytes,
                          {{"root", rid}, {"table", "main"}}, "application/vnd.paperboat.columns");
    INFO(a.body);
    CHECK(a.status == 422);
    CHECK(a.body.find(says) != std::string::npos);
  }
}
#endif

TEST_CASE("pbr service: a batch of rows takes a few times its bytes, and is written whole or not at all", "[pbr-service]") {
  Helper helper;
  TempDir root;
  auto call = [&](const std::string& route, const std::string& body, std::map<std::string, std::string> query = {},
                  const std::string& type = "application/json") {
    return over_http(helper.socket, {.method = "POST",
                                     .route = route,
                                     .query = std::move(query),
                                     .headers = {{"Paperboat-Pbr", "0"}},
                                     .body = body,
                                     .type = type});
  };
  const std::string rid = json::parse(call("roots", json{{"dir", root.path.string()}, {"write", true}}.dump()).body)["root"];
  const pbrd::ojson manifest = {{"created", "2026-12-09T14:42:09Z"}, {"origin", {{"app", "simplicial"}}}, {"results", pbrd::ojson::object()}};
  const std::string id = json::parse(call("write", pbrd::ojson{{"kind", "results"}, {"manifest", manifest}, {"path", "r.pbr"}}.dump(), {{"root", rid}}).body)["id"];
  REQUIRE(call("write/" + id + "/results/table", R"({"table":{"id":"main"},"signals":[{"id":"x"}]})", {{"root", rid}}).status == 200);
  const auto rows = [&](const std::string& body, const std::string& type) {
    return call("write/" + id + "/results/rows", body, {{"root", rid}, {"table", "main"}}, type);
  };

  const int count = 1 << 20;  // of few bytes each
  std::string text;
  for (int i = 0; i < count; ++i) text += std::to_string(i % 10) + ",1\n";
  const long before = kib(helper.pid, "VmRSS");
  const Answer all = rows(text, "text/csv");
  INFO(all.body);
  REQUIRE(all.status == 200);
  CHECK(json::parse(all.body)["rows"] == count);
  const long after = kib(helper.pid, "VmHWM");
  INFO("helper: " << before << " KiB before, a peak of " << after << " KiB");
  CHECK(after - before < 64 * 1024);

  // the last row of each is refused, so none of the others is there
  const Answer cell = rows("1,1\n2,1\n3,no\n", "text/csv"), time = rows("1,1\n,1\n", "text/csv");
  CHECK(cell.status == 422);
  CHECK(cell.body.find("row 3, column x") != std::string::npos);
  CHECK(time.status == 422);
  CHECK(time.body.find("row 2: t is missing") != std::string::npos);
  std::string frame = R"({"columns":[{"id":"t","type":"f64","missing":true},{"id":"x","type":"f64"}],"rows":2})";
  frame += "\n" + std::string(16, '\0') + '\2' + std::string(16, '\0');
  const Answer mask = rows(frame, "application/vnd.paperboat.columns");
  CHECK(mask.status == 422);
  CHECK(mask.body.find("row 2: t is missing") != std::string::npos);
  CHECK(json::parse(rows("9,1\n", "text/csv").body)["rows"] == count + 1);
}

#ifdef __linux__
TEST_CASE("pbr service: a 300 MB file streamed with flat memory", "[.][large][pbr-service]") {
  TempDir tmp;
  fs::create_directories(tmp.path / "root");
  const fs::path file = tmp.path / "root/big.pbr";
  constexpr int kSignals = 9;
  std::int64_t rows = 0;
  {
    pbr::Value m;
    m.set("created", pbr::Value::datetime("2026-12-14T00:00:00Z"));
    pbr::Value results;
    std::vector<pbr::Value> signals;
    std::vector<std::string> ids = {"t"};
    for (int i = 0; i < kSignals; ++i) {
      pbr::Value sg;
      sg.set("id", "s" + std::to_string(i));
      sg.set("table", "main");
      signals.push_back(sg);
      ids.push_back("s" + std::to_string(i));
    }
    results.set("signal", pbr::Value::array(signals));
    m.set("results", results);
    pbr::ResultsWriter w(file, m);
    auto& table = w.open_table("main", ids);
    std::mt19937_64 rng(1);
    std::uniform_real_distribution<double> u(-1, 1);
    std::vector<pbr::Datum> row(ids.size());
    // until the zip passes 300 MB: about 19 bytes a double as text, half of it after deflate
    for (; rows < 3'600'000; ++rows) {
      row[0] = static_cast<double>(rows) * 1e-3;
      for (int i = 1; i <= kSignals; ++i) row[static_cast<std::size_t>(i)] = u(rng);
      table.append(row);
    }
    w.close();
  }
  INFO("file " << fs::file_size(file) << " bytes");
  REQUIRE(fs::file_size(file) >= 300'000'000);
  Helper helper;
  const Answer reg = over_http(helper.socket, {.method = "POST", .route = "roots", .headers = {{"Paperboat-Pbr", "0"}}, .body = json{{"dir", (tmp.path / "root").string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  const long before = kib(helper.pid, "VmRSS");
  httplib::Client http(helper.socket.string());
  http.set_address_family(AF_UNIX);
  http.set_read_timeout(600s);
  // every row as columns frames, read as they come and dropped
  std::uint64_t got_rows = 0;
  std::string pending;
  auto res = http.Get("/pbr/0/results/rows?root=" + id + "&path=big.pbr&table=main", httplib::Headers{},
                      [&](const char* data, std::size_t n) {
                        pending.append(data, n);
                        // count each frame's rows from its header, then drop it
                        for (;;) {
                          const auto nl = pending.find('\n');
                          if (nl == std::string::npos) break;
                          const json head = json::parse(pending.substr(0, nl));
                          const std::size_t frame = nl + 1 + head["rows"].get<std::size_t>() * 8 * (kSignals + 1);
                          if (pending.size() < frame) break;
                          got_rows += head["rows"].get<std::uint64_t>();
                          pending.erase(0, frame);
                        }
                        return true;
                      });
  REQUIRE(res);
  CHECK(res->status == 200);
  CHECK(got_rows == static_cast<std::uint64_t>(rows));
  // the table's bytes, its hash checked as they stream
  std::uint64_t bytes = 0;
  auto part = http.Get("/pbr/0/part?root=" + id + "&path=big.pbr&part=tables/main.csv", httplib::Headers{},
                       [&](const char*, std::size_t n) {
                         bytes += n;
                         return true;
                       });
  REQUIRE(part);
  const auto c = pbr::Container::open(file);
  CHECK(bytes == c.size("tables/main.csv"));
  CHECK(part->get_trailer_value("Paperboat-Hash") == "sha256:" + c.parts.at("tables/main.csv").entry.string_or("sha256"));
  const long peak = kib(helper.pid, "VmHWM");
  INFO("helper: " << before << " KiB before, a peak of " << peak << " KiB");
  CHECK(peak - before < 64 * 1024);  // the file is 300 MB; the service holds a frame at a time
}
#endif

// ---- writing a file as it is made (api.md 2.3) ----

namespace {

using pbrd::ojson;

// One caller of a service in this process, with one root it may write.
struct Writing {
  TempDir root, spools;
  pbrd::Service service;
  std::string rid = service.add_root(root.path, true);
  explicit Writing(const std::string& version = "test") : service(version) { service.spool_at(spools.path); }

  Answer call(const std::string& method, const std::string& route, const std::string& body = {},
              std::map<std::string, std::string> query = {}, const std::string& type = "application/json") {
    if (!query.contains("root")) query["root"] = rid;
    return in_process(service, {.method = method,
                                .route = route,
                                .query = query,
                                .headers = {{"Paperboat-Pbr", "0"}, {"Content-Type", type}},
                                .body = body,
                                .type = type});
  }
  json ok(const std::string& method, const std::string& route, const std::string& body = {},
          std::map<std::string, std::string> query = {}, const std::string& type = "application/json") {
    const Answer a = call(method, route, body, std::move(query), type);
    INFO(method << " " << route << ": " << a.body);
    REQUIRE(a.status == 200);
    return json::parse(a.body);
  }
  // an error's status, its message checked for `says`
  int refused(const std::string& method, const std::string& route, const std::string& says, const std::string& body = {},
              std::map<std::string, std::string> query = {}, const std::string& type = "application/json") {
    const Answer a = call(method, route, body, std::move(query), type);
    INFO(method << " " << route << ": " << a.body);
    CHECK(a.body.find(says) != std::string::npos);
    return a.status;
  }
  static ojson manifest() {
    return {{"created", "2026-12-09T14:42:09Z"}, {"origin", {{"app", "simplicial"}}}, {"results", ojson::object()}};
  }
  std::string start(const std::string& path, const ojson& given = manifest()) {
    return ok("POST", "write", ojson{{"kind", "results"}, {"manifest", given}, {"path", path}}.dump())["id"];
  }
  // one table `main` of one signal `x`
  void table(const std::string& id) {
    ok("POST", "write/" + id + "/results/table",
       R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})");
  }
  void rows(const std::string& id, const std::string& csv) {
    ok("POST", "write/" + id + "/results/rows", csv, {{"table", "main"}}, "text/csv");
  }
};

double from_bits(const std::string& hex) { return std::bit_cast<double>(std::stoull(hex, nullptr, 16)); }

// A write fixture's values as a caller of the service sends them: a double as a number, a time as its text.
ojson plain(const ojson& j) {
  if (j.is_object()) {
    if (j.size() == 1 && j.contains("f64")) {
      const double x = from_bits(j["f64"].get<std::string>());
      if (std::isfinite(x)) return x;
      return pbr::format_double(x);
    }
    if (j.size() == 1 && j.contains("datetime")) return j["datetime"];
    ojson o = ojson::object();
    for (const auto& [k, v] : j.items()) o[k] = plain(v);
    return o;
  }
  if (j.is_array()) {
    ojson a = ojson::array();
    for (const auto& x : j) a.push_back(plain(x));
    return a;
  }
  return j;
}

// A fixture's table as the rows route takes it: columns frames, which carry every double bit for bit, or CSV for a
// table with text.
std::pair<std::string, std::string> rows_body(const std::vector<std::string>& ids, const std::vector<std::string>& types,
                                              const ojson& columns) {
  const std::size_t n = columns.at("t").size();
  if (std::find(types.begin(), types.end(), "text") != types.end()) {
    std::string csv;
    for (std::size_t r = 0; r < n; ++r) {
      pbr::Row row;
      for (std::size_t i = 0; i < ids.size(); ++i) {
        const ojson& v = columns.at(ids[i]).at(r);
        if (v.is_null()) row.emplace_back(std::nullopt);
        else if (types[i] == "f64") row.emplace_back(pbr::format_double(from_bits(v.get<std::string>())));
        else if (types[i] == "bool") row.emplace_back(v.get<bool>() ? "1" : "0");
        else row.emplace_back(v.get<std::string>());
      }
      csv += pbr::format_row(row);
    }
    return {"text/csv", csv};
  }
  ojson head = {{"columns", ojson::array()}, {"rows", n}};
  std::string data;
  for (std::size_t i = 0; i < ids.size(); ++i) {
    std::string values, mask((n + 7) / 8, '\0');
    bool missing = false;
    for (std::size_t r = 0; r < n; ++r) {
      const ojson& v = columns.at(ids[i]).at(r);
      std::uint64_t bits_ = 0;
      if (v.is_null()) {
        missing = true;
        mask[r / 8] = static_cast<char>(static_cast<unsigned char>(mask[r / 8]) | (1u << (r % 8)));
      } else if (types[i] == "f64") {
        bits_ = std::stoull(v.get<std::string>(), nullptr, 16);
      } else if (types[i] == "i64") {
        bits_ = static_cast<std::uint64_t>(std::stoll(v.get<std::string>()));
      } else {
        bits_ = v.get<bool>() ? 1 : 0;
      }
      for (int k = 0; k < (types[i] == "bool" ? 1 : 8); ++k) values.push_back(static_cast<char>((bits_ >> (8 * k)) & 0xFF));
    }
    ojson column = {{"id", ids[i]}, {"type", types[i]}};
    if (missing) column["missing"] = true, values += mask;
    head["columns"].push_back(column);
    data += values;
  }
  return {"application/vnd.paperboat.columns", head.dump() + "\n" + data};
}

// The file holds the fixture's manifest and parts, byte for byte.
void check_fixture(const fs::path& file, const std::string& fixture) {
  const fs::path folder = kFixtures / "write" / fixture / "folder";
  const auto c = pbr::Container::open(file);
  std::set<std::string> want, got;
  for (const auto& e : fs::recursive_directory_iterator(folder))
    if (e.is_regular_file()) want.insert(e.path().lexically_relative(folder).generic_string());
  for (const auto& [p, part] : c.parts) got.insert(p);
  got.insert("manifest.toml");
  CHECK(got == want);
  for (const auto& p : want) {
    INFO(p);
    REQUIRE(got.contains(p));
    CHECK(c.read(p) == slurp(folder / p));
  }
}

}  // namespace

// A script outside a session writes a run with the library while find is asked (container.md 1.6): the service isn't the
// writer, so what says it is at it is the mark the writer keeps a lock on.
TEST_CASE("pbr service: a run a script is writing is writing, not stopped, and another computer's is left unsaid",
          "[pbr-service]") {
  Writing w;
  const auto listed = [&](const std::string& path) {
    const json found = w.ok("GET", "find", {}, {{"deep", "true"}});
    for (const auto& f : found.at("files"))
      if (f.at("path") == path) return f.value("state", std::string("unsaid"));
    return std::string("not listed");
  };
  const auto said = [&](const std::string& path) {
    const std::string head = w.ok("GET", "head", {}, {{"path", path}}).value("state", std::string("unsaid"));
    CHECK(w.ok("GET", "state", {}, {{"path", path}}).value("state", std::string("unsaid")) == head);
    CHECK(listed(path) == head);
    return head;
  };
  pbr::Value manifest = pbr::Value::table();
  manifest.set("created", pbr::Value::datetime("2026-12-09T14:42:09Z"));
  {
    pbr::ResultsWriter script(w.root.path / "run.pbr", manifest);
    CHECK(said("run.pbr") == "writing");
    CHECK(w.ok("GET", "find", {}, {{"state", "stopped"}}).at("files").empty());
    // a copy of the folder as a synced drive brings it: the mark names another computer, which nobody here can ask
    const fs::path theirs = w.root.path / ".theirs.pbr.writing";
    fs::copy(w.root.path / ".run.pbr.writing", theirs, fs::copy_options::recursive);
    std::ofstream(theirs / ".writer") << "another-computer";
    CHECK(said("theirs.pbr") == "unsaid");
    CHECK(pbr::Container::open(theirs).parts.count(".writer") == 0);
  }  // not closed: its folder stays, and nobody holds the mark
  CHECK(said("run.pbr") == "stopped");
  {
    pbr::ResultsWriter script(w.root.path / "done.pbr", manifest);
    script.close();
  }
  CHECK(said("done.pbr") == "complete");
  CHECK(pbr::Container::open(w.root.path / "done.pbr").parts.count(".writer") == 0);
}

TEST_CASE("pbr service: every results file a write fixture makes is the same bytes made through the routes",
          "[pbr-service]") {
  // edit, undo and subset change a saved file (their own routes); rewrite leaves no mark, binary-part is not results
  for (const std::string name : {"blanks", "changes", "container-minimal", "events", "made-of", "minimal", "numbers",
                                 "series", "two-rates", "types"}) {
    DYNAMIC_SECTION(name) {
      const ojson given = ojson::parse(slurp(kFixtures / "write" / name / "input.json"));
      ojson manifest = plain(given.at("manifest"));
      manifest.erase("kind");
      manifest.erase("kind_version");
      const ojson tables = manifest["results"].value("table", ojson::array());
      const ojson signals = manifest["results"].value("signal", ojson::array());
      manifest["results"].erase("table");
      manifest["results"].erase("signal");
      Writing w;
      const std::string id = w.start("out.pbr", manifest);
      const ojson sources = given.value("sources", ojson::array()), parts = given.value("parts", ojson::array());
      for (const auto& s : sources) {
        const std::string path = s.at("path");
        fs::create_directories((w.root.path / path).parent_path());
        spit(w.root.path / path, s.at("text").get<std::string>());
        w.ok("POST", "write/" + id + "/source", {}, {{"from", path}});
      }
      for (const auto& t : tables) {
        ojson declared = t, own = ojson::array();
        declared.erase("part");
        declared.erase("rows");
        for (const auto& s : signals)
          if (s.at("table") == t.at("id")) own.push_back(s);
        const std::string table = t.at("id");
        const json made = w.ok("POST", "write/" + id + "/results/table",
                               ojson{{"table", declared}, {"signals", own}}.dump());
        const auto ids = made.at("columns").get<std::vector<std::string>>();
        std::pair<std::string, std::string> body;
        if (given.contains("tables")) {
          std::vector<std::string> types;
          for (const auto& column : ids) {
            std::string type = "f64";
            for (const auto& s : own)
              if (s.at("id") == column.substr(0, column.find('['))) type = s.value("type", "f64");
            types.push_back(type);
          }
          body = rows_body(ids, types, given.at("tables").at(table));
        } else {  // the container writer's case gives the part's text: its rows, less the header
          const std::string text = parts.at(0).at("text");
          body = {"text/csv", text.substr(text.find('\n') + 1)};
        }
        w.ok("POST", "write/" + id + "/results/rows", body.second, {{"table", table}}, body.first);
      }
      for (const std::string records : {"events", "parameters", "log"})
        if (given.contains(records)) {
          ojson rows = plain(given.at(records));
          for (auto& row : rows)  // a record's t is its bits, bare
            if (row.contains("t") && row["t"].is_string()) row["t"] = from_bits(row["t"].get<std::string>());
          w.ok("POST", "write/" + id + "/results/" + records, ojson{{"rows", rows}}.dump());
        }
      w.ok("POST", "write/" + id + "/finish");
      check_fixture(w.root.path / "out.pbr", name);
      CHECK_FALSE(fs::exists(w.root.path / ".out.pbr.writing"));
    }
  }
}

TEST_CASE("pbr service: a new file is named by its name and the time, a taken name numbered", "[pbr-service]") {
  std::tm utc{};
  utc.tm_year = 126, utc.tm_mon = 11, utc.tm_mday = 9, utc.tm_hour = 14, utc.tm_min = 42, utc.tm_sec = 9;
  const std::time_t at = ::timegm(&utc);
  std::tm local{};
  ::localtime_r(&at, &local);
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y-%m-%d %H-%M", &local);
  const std::string stamp = buf;

  Writing w;
  auto begin = [&](const std::string& name, const ojson& extra = ojson::object()) {
    ojson body = {{"kind", "results"}, {"manifest", Writing::manifest()}, {"name", name}};
    body.update(extra);
    return w.ok("POST", "write", body.dump());
  };
  const json first = begin("Motor step");
  CHECK(first["path"] == "runs/Motor step " + stamp + ".pbr");
  CHECK(begin("Motor step")["path"] == "runs/Motor step " + stamp + " (2).pbr");  // the first is still being written
  w.ok("POST", "write/" + first["id"].get<std::string>() + "/finish");
  CHECK(begin("Motor step")["path"] == "runs/Motor step " + stamp + " (3).pbr");
  CHECK(begin("a/b: c?", {{"dir", ""}})["path"] == "a-b- c- " + stamp + ".pbr");
  CHECK(begin(". .hidden. ", {{"dir", "kept"}})["path"] == "kept/hidden " + stamp + ".pbr");
  // a file for each run: the app saved it by itself
  const json run = begin("Run", {{"auto", true}});
  const json head = w.ok("POST", "write/" + run["id"].get<std::string>() + "/finish");
  CHECK(head["origin"]["saved"] == "auto");
}

TEST_CASE("pbr service: a table's columns have the order asked, and a finish can say its signals again",
          "[pbr-service][said-again]") {
  Writing w;
  const std::string id = w.start("a.pbr");
  json table = json::parse(R"({"table":{"id":"main"},"signals":[{"id":"p","table":"main","shape":[2]},{"id":"n","table":"main","type":"i64"}],
                               "columns":["t","n","p[2]","p[1]"]})");
  for (const auto& columns : {json({"t", "n", "p[2]"}), json({"n", "t", "p[2]", "p[1]"}), json({"t", "n", "p[2]", "p[2]"}),
                              json({"t", "n", "p[2]", "q"}), json({"t", "n", "p[2]", "p[1]", "p[1]"}), json("t"), json::array(), json({1, 2, 3, 4})}) {
    json other = table;
    other["columns"] = columns;
    CAPTURE(columns.dump());
    CHECK(w.refused("POST", "write/" + id + "/results/table", "columns are t", other.dump()) == 422);
  }
  CHECK(w.ok("POST", "write/" + id + "/results/table", table.dump())["columns"] == json({"t", "n", "p[2]", "p[1]"}));
  w.rows(id, "0,1,0.2,0.1\n");

  const json n = {{"id", "n"}, {"table", "main"}, {"type", "i64"}, {"unit", "1"}}, p = {{"id", "p"}, {"name", "Place"}, {"shape", {2}}},
             main = {{"id", "main"}, {"kind", "variable"}, {"x_mine", 0.5}};
  const auto finish = [&](const json& tables, const json& signals) {
    return json{{"manifest", {{"results", {{"table", tables}, {"signal", signals}}}}}}.dump();
  };
  const auto with = [](json entry, const char* key, const json& v) {
    entry[key] = v;
    return entry;
  };
  for (const auto& [tables, signals] : std::vector<std::pair<json, json>>{
           {json::array({main}), json::array({n})},                                // not every one
           {json::array({main}), json::array({n, p, {{"id", "p[1]"}, {"table", "main"}}})},  // a column of another's
           {json::array({main}), json::array({n, n})},
           {json::array({main}), json::array({with(n, "type", "f64"), p})},        // what its rows are
           {json::array({main}), json::array({n, with(p, "shape", {1, 2})})},
           {json::array({main}), json::array({n, with(p, "table", "other")})},
           {json::array({with(main, "kind", "fixed")}), json::array({n, p})},
           {json::array({with(main, "part", "tables/other.csv")}), json::array({n, p})},
           {json::array(), json::array({n, p})},
           {json(1), json::array({n, p})}}) {
    CAPTURE(tables.dump(), signals.dump());
    CHECK(w.call("POST", "write/" + id + "/finish", finish(tables, signals)).status == 422);
  }
  const json never = {{"id", "late"}, {"table", "second"}};  // the run stopped before it
  w.ok("POST", "write/" + id + "/finish", finish(json::array({main}), json::array({n, p, never})));

  const auto c = pbr::Container::open(w.root.path / "a.pbr");
  CHECK(c.read("tables/main.csv") == "t,n,p[2],p[1]\n0,1,0.2,0.1\n");
  const auto r = pbr::Results::open(w.root.path / "a.pbr");
  CHECK(r.signals.size() == 3);
  const std::string text = c.read("manifest.toml");
  INFO(text);
  CHECK(text.find("unit = \"1\"") < text.find("name = \"Place\""));  // in the order of the last word
  CHECK(text.find("name = \"Place\"") < text.find("id = \"late\""));
  CHECK(text.find("x_mine = 0.5") != std::string::npos);
  CHECK(text.find("part = \"tables/main.csv\"") != std::string::npos);
  CHECK(text.find("rows = 1") != std::string::npos);
}

TEST_CASE("pbr service: a table of 20 000 signals whose JSON is over 8 MiB is taken (#1157)", "[pbr-service]") {
  Writing w;
  const std::string id = w.start("a.pbr");
  json signals = json::array(), columns = json::array({"t"});
  const std::string about(400, 'a');
  for (int i = 19'998; i >= 0; --i)  // listed backwards: `columns` says the order
    signals.push_back({{"id", "x" + std::to_string(i)}, {"table", "main"}, {"description", about}});
  for (int i = 0; i < 19'999; ++i) columns.push_back("x" + std::to_string(i));
  const std::string table = json{{"table", {{"id", "main"}}}, {"signals", signals}, {"columns", columns}}.dump();
  CHECK(table.size() > pbrd::Limits{}.json_bytes);
  CHECK(w.ok("POST", "write/" + id + "/results/table", table)["columns"] == columns);
  std::string row = "0";
  for (int i = 0; i < 19'999; ++i) row += "," + std::to_string(i);
  w.rows(id, row + "\n");
  w.ok("POST", "write/" + id + "/finish");
  CHECK(pbr::Results::open(w.root.path / "a.pbr").signals.size() == 19'999);
  // every column's value at a time, asked without naming them
  const json all = w.ok("GET", "results/at", {}, {{"path", "a.pbr"}, {"t", "0"}})["values"];
  CHECK(all.size() == 19'999);
  CHECK(all["x19998"] == 19'998);
  CHECK(w.ok("GET", "results/at", {}, {{"path", "a.pbr"}, {"t", "0"}, {"columns", "x7,x3,x7"}})["values"] ==
        json{{"x3", 3}, {"x7", 7}});
}

TEST_CASE("pbr service: a file of many signals is read anew when it changes (#1157)", "[pbr-service]") {
  Writing w;
  // 3000 signals with a description each: a manifest of the size the service keeps parsed
  const auto write = [&](const std::string& name, const std::string& title, pbr::Form form) {
    std::vector<pbr::Value> signals;
    std::vector<std::string> ids = {"t"};
    for (int i = 0; i < 3000; ++i) {
      pbr::Value signal;
      ids.push_back("x" + std::to_string(i));
      signal.set("id", ids.back());
      signal.set("table", "main");
      signal.set("description", std::string(100, 'a'));
      signals.push_back(std::move(signal));
    }
    pbr::Value manifest, results;
    manifest.set("created", pbr::Value::datetime("2026-12-28T10:00:00Z"));
    manifest.set("title", title);
    results.set("signal", pbr::Value::array(std::move(signals)));
    manifest.set("results", results);
    fs::remove_all(w.root.path / name);
    pbr::ResultsWriter out(w.root.path / name, manifest);
    out.open_table("main", ids).append(std::vector<pbr::Datum>(ids.size(), 1.0));
    out.close(form);
  };
  const auto title = [&](const std::string& name) {
    return w.ok("GET", "head", {}, {{"path", name}})["title"].get<std::string>();
  };
  for (const auto& [name, form] : {std::pair<std::string, pbr::Form>{"a.pbr", pbr::Form::zip}, {"run.pbr", pbr::Form::folder}}) {
    CAPTURE(name);
    write(name, "first", form);
    CHECK(title(name) == "first");
    CHECK(title(name) == "first");
    write(name, "other", form);  // the same size: only its times and number say it is another
    CHECK(title(name) == "other");
    CHECK(w.ok("GET", "results/signals", {}, {{"path", name}})["signals"].size() == 3000);
  }
}

TEST_CASE("pbr service: a table's rows and times are said anew when its file changes (#1157)", "[pbr-service]") {
  Writing w;
  const auto write = [&](const std::string& name, int from, int rows, pbr::Form form) {
    pbr::Value manifest, results, signal;
    manifest.set("created", pbr::Value::datetime("2026-12-28T10:00:00Z"));
    signal.set("id", "x");
    signal.set("table", "main");
    results.set("signal", pbr::Value::array({signal}));
    manifest.set("results", results);
    fs::remove_all(w.root.path / name);
    pbr::ResultsWriter out(w.root.path / name, manifest);
    auto& table = out.open_table("main", {"t", "x"});
    for (int i = 0; i < rows; ++i) table.append({static_cast<double>(from + i), 1.0});
    out.close(form);
  };
  const auto said = [&](const std::string& name) {
    const json t = w.ok("GET", "results/signals", {}, {{"path", name}})["tables"][0];
    return json{t["rows"], t["first"], t["last"]};
  };
  for (const auto& [name, form] : {std::pair<std::string, pbr::Form>{"a.pbr", pbr::Form::zip}, {"run.pbr", pbr::Form::folder}}) {
    CAPTURE(name);
    write(name, 0, 3, form);
    CHECK(said(name) == json{3, 0, 2});
    CHECK(said(name) == json{3, 0, 2});  // as it was kept
    write(name, 5, 4, form);
    CHECK(said(name) == json{4, 5, 8});
  }
}

TEST_CASE("pbr service: a file being written reads as it grows; dropped it is gone, left alone it stays stopped",
          "[pbr-service]") {
  Writing w;
  const std::string id = w.start("runs/live.pbr");
  w.table(id);
  w.rows(id, "0,1\n1,2\n");
  CHECK(w.service.unfinished() == 1);
  CHECK(w.ok("GET", "head", {}, {{"path", "runs/live.pbr"}})["state"] == "writing");
  CHECK(w.ok("GET", "state", {}, {{"path", "runs/live.pbr"}})["state"] == "writing");
  CHECK(w.ok("GET", "results/signals", {}, {{"path", "runs/live.pbr"}})["tables"][0]["rows"] == 2);
  CHECK(w.refused("POST", "write", "is being written",
                  ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "runs/live.pbr"}}.dump()) == 409);

  w.service.expire(pbrd::AwakeClock::now() + 9min);
  w.rows(id, "2,3\n");  // fed: nine idle minutes are not ten
  w.service.expire(pbrd::AwakeClock::now() + 11min);
  CHECK(w.service.unfinished() == 0);
  CHECK(w.ok("GET", "head", {}, {{"path", "runs/live.pbr"}})["state"] == "stopped");
  CHECK(w.ok("GET", "results/signals", {}, {{"path", "runs/live.pbr"}})["tables"][0]["rows"] == 3);
  CHECK(w.refused("POST", "write/" + id + "/results/rows", "no write", "3,4\n", {{"table", "main"}}, "text/csv") == 404);
  CHECK(w.refused("POST", "write", "a write that stopped",
                  ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "runs/live.pbr"}}.dump()) == 409);

  const std::string dropped = w.start("runs/dropped.pbr");
  w.table(dropped);
  CHECK(w.ok("DELETE", "write/" + dropped) == json::object());
  CHECK_FALSE(fs::exists(w.root.path / "runs/.dropped.pbr.writing"));
  CHECK(w.refused("GET", "head", "no file", {}, {{"path", "runs/dropped.pbr"}}) == 404);

  // a file that was there stays as it was until the new one is whole
  spit(w.root.path / "old.pbr", "what was there");
  const std::string over = w.start("old.pbr");
  w.table(over);
  w.rows(over, "0,1\n");
  CHECK(slurp(w.root.path / "old.pbr") == "what was there");
  w.ok("POST", "write/" + over + "/finish");
  CHECK(pbr::Results::open(w.root.path / "old.pbr").series("x").t.size() == 1);
}

TEST_CASE("pbr service: a write whose service is killed leaves a readable stopped folder", "[pbr-service]") {
  TempDir root;
  spit(root.path / "run.pbr", "what was there");
  Helper helper;
  auto post = [&](const std::string& route, const std::string& body, std::map<std::string, std::string> query = {},
                  const std::string& type = "application/json") {
    const Answer a = over_http(helper.socket, {.method = "POST",
                                               .route = route,
                                               .query = std::move(query),
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = body,
                                               .type = type});
    INFO(a.body);
    REQUIRE(a.status == 200);
    return json::parse(a.body);
  };
  const std::string rid = post("roots", json{{"dir", root.path.string()}, {"write", true}}.dump())["root"];
  const std::string id = post("write", ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "run.pbr"}}.dump(),
                              {{"root", rid}})["id"];
  post("write/" + id + "/results/table", R"({"table":{"id":"main"},"signals":[{"id":"x"}]})", {{"root", rid}});
  post("write/" + id + "/results/rows", "0,1\n1,2\n2,3\n", {{"root", rid}, {"table", "main"}}, "text/csv");
  helper.stop(SIGKILL);
  const auto left = pbr::Results::open(root.path / ".run.pbr.writing");
  CHECK(left.stopped());
  CHECK(left.series("x").t == std::vector<double>{0, 1, 2});
  CHECK(slurp(root.path / "run.pbr") == "what was there");
}

TEST_CASE("pbr service: rows of CSV or columns frames, a batch taken whole or not at all", "[pbr-service]") {
  Writing w;
  const std::string id = w.start("r.pbr");
  const json made = w.ok("POST", "write/" + id + "/results/table",
                         R"({"table":{"id":"main","dt":1},"signals":[{"id":"n","type":"i64"},{"id":"on","type":"bool"}]})");
  CHECK(made["columns"] == json({"t", "n", "on"}));
  const std::map<std::string, std::string> main = {{"table", "main"}};
  const std::string route = "write/" + id + "/results/rows";
  CHECK(w.ok("POST", route, "0.50,7,1\n1,,0", main, "text/csv")["rows"] == 2);  // no last newline needed
  CHECK(w.refused("POST", route, "row 2, column n", "2,1,1\n3,x,0\n", main, "text/csv") == 422);
  CHECK(w.refused("POST", route, "t is missing", "2,1,1\n,1,0\n", main, "text/csv") == 422);
  CHECK(w.refused("POST", route, "cells", "2,1\n", main, "text/csv") == 422);
  CHECK(w.refused("POST", route, "text/csv or", "2,1,1\n", main) == 422);
  CHECK(w.refused("POST", route, "cut short",
                  R"({"columns":[{"id":"t","type":"f64"},{"id":"n","type":"i64"},{"id":"on","type":"bool"}],"rows":2})"
                  "\n",
                  main, "application/vnd.paperboat.columns") == 422);
  const std::string one = R"({"columns":[{"id":"t","type":"f64"}],"rows":0})", other =
                                                                                   R"({"columns":[{"id":"n","type":"f64"}],"rows":0})";
  CHECK(w.refused("POST", route, "every column", one + "\n", main, "application/vnd.paperboat.columns") == 422);
  CHECK(w.refused("POST", route, "is i64, not f64", other + "\n", main, "application/vnd.paperboat.columns") == 422);
  CHECK(w.refused("POST", route, "no table", "2,1,1\n", {{"table", "other"}}, "text/csv") == 404);
  CHECK(w.refused("POST", "write/" + id + "/results/table", "already declared",
                  R"({"table":{"id":"main"},"signals":[]})") == 422);
  CHECK(w.refused("POST", "write/" + id + "/results/table", "twice", R"({"table":{"id":"two"},"signals":[{"id":"n"}]})") ==
        422);
  CHECK(w.refused("POST", "write/" + id + "/results/table", "names its part", R"({"table":{"id":"../x"},"signals":[]})") ==
        422);
  CHECK(w.ok("POST", route, "2,3,1\n", main, "text/csv")["rows"] == 3);  // only the good batches are in
  w.ok("POST", "write/" + id + "/finish");
  const auto file = pbr::Results::open(w.root.path / "r.pbr");
  CHECK(file.container.read("tables/main.csv") == "t,n,on\n0.5,7,1\n1,,0\n2,3,1\n");
  CHECK(file.table("main")->at("dt").as_double() == 1.0);
}

TEST_CASE("pbr service: events, parameters and log come in as many batches as the run makes them", "[pbr-service]") {
  Writing w;
  const std::string id = w.start("r.pbr");
  w.table(id);
  const std::string results = "write/" + id + "/results/";
  w.ok("POST", results + "events", R"({"rows":[{"t":0,"kind":"start","name":"sim"}]})");
  CHECK(w.refused("POST", results + "events", "no column", R"({"rows":[{"when":0}]})") == 422);
  w.ok("POST", results + "events", R"({"rows":[{"t":1,"kind":"hit","name":"wall","signal":"x"}]})");
  w.ok("POST", results + "events", R"({"rows":[{"t":2,"kind":"stop"}]})");
  w.ok("POST", results + "parameters", R"({"rows":[{"kind":"parameter","name":"k","value":"2.50","type":"f64"}]})");
  w.ok("POST", results + "parameters",
       R"({"rows":[{"name":"n","value":3},{"name":"on","value":true},{"name":"api_token","value":"abcdefgh12345678"}]})");
  w.ok("POST", results + "log",
       R"({"rows":[{"wall":"2026-12-09T14:42:10Z","t":0.5,"level":"info","source":"sim","text":"password=hunter22"}]})");
  w.ok("POST", results + "log", R"({"rows":[{"level":"info","text":"done"}]})");
  w.ok("POST", "write/" + id + "/finish");
  const auto file = pbr::Results::open(w.root.path / "r.pbr");
  CHECK(file.container.read("events.csv") == "t,kind,name,value,note,signal\n0,start,sim,,,\n1,hit,wall,,,x\n2,stop,,,,\n");
  CHECK(file.container.kind_version == "1.1");
  CHECK(file.container.read("parameters.csv") ==
        "kind,name,value,type,unit,path,description\nparameter,k,2.5,f64,,,\n,n,3,i64,,,\n,on,1,bool,,,\n"
        ",api_token,[removed],text,,,\n");
  const std::string log = file.container.read("log.csv");
  CHECK(log.find("hunter22") == std::string::npos);
  CHECK(log.find("2 secrets removed") != std::string::npos);
}

TEST_CASE("pbr service: parts and sources, and what only the service writes refused", "[pbr-service]") {
  Writing w;
  fs::create_directories(w.root.path / "flows");
  spit(w.root.path / "flows/a.psf", "flow\n");
  spit(w.root.path / "flows/key.py", "k = 'ghp_abcdefghijklmnopqrstuvwxyz0123456789'\n");
  spit(w.root.path / "flows/big.csv", std::string(pbr::kCopyLimit + 1, 'a'));
  fs::create_symlink("a.psf", w.root.path / "flows/link.psf");
  const std::string id = w.start("r.pbr");
  w.table(id);
  const std::string write = "write/" + id;
  const json a = w.ok("POST", write + "/source", {}, {{"from", "flows/a.psf"}, {"role", "flow"}});
  CHECK(a["copied"] == "sources/flows/a.psf");
  CHECK(a["bytes"] == 5);
  CHECK(a["sha256"] == "sha256:" + pbr::sha256_hex("flow\n"));
  CHECK(w.ok("POST", write + "/source", {}, {{"from", "flows/key.py"}})["copied"].is_null());  // it holds a token
  // one sent with its bytes may be called by a hidden name, or lie in a part that is read-only: no file is written there
  const std::string held = w.service.add_root(w.root.path, true, {"flows"});
  const json other = w.ok("POST", "write",
                          ojson{{"kind", "results"}, {"path", "held.pbr"}, {"manifest", {{"created", "2026-12-09T14:00:01Z"}, {"origin", {{"app", "a"}}}}}}
                              .dump(),
                          {{"root", held}});
  for (const char* path : {".env", "flows/a.psf"})
    CHECK(w.ok("POST", "write/" + other["id"].get<std::string>() + "/source", "n = 1\n", {{"root", held}, {"path", path}})["path"] ==
          path);
  const json big = w.ok("POST", write + "/source", {}, {{"from", "flows/big.csv"}});
  CHECK(big["copied"].is_null());
  CHECK(big["bytes"] == pbr::kCopyLimit + 1);
  CHECK(w.refused("POST", write + "/source", "symbolic link", {}, {{"from", "flows/link.psf"}}) == 400);
  CHECK(w.refused("POST", write + "/source", "no file", {}, {{"from", "flows/none.psf"}}) == 404);
  CHECK(w.refused("POST", write + "/source", "not a file", {}, {{"from", "flows"}}) == 400);

  const std::map<std::string, std::string> note = {{"part", "extensions/julix/note.md"}};
  w.ok("PUT", write + "/part", "one\n", note, "text/markdown");
  w.ok("POST", write + "/append", "two\n", note, "text/markdown");
  w.ok("POST", write + "/append", "a\n", {{"part", "extensions/julix/trace.txt"}}, "text/plain");
  w.ok("POST", write + "/append", "b\n", {{"part", "extensions/julix/trace.txt"}}, "text/plain");
  for (const std::string part : {"manifest.toml", "edits/1.json", "tables/main.csv", "events.csv", "log.csv",
                                 "parameters.csv", "signatures/a"}) {
    INFO(part);
    CHECK(w.refused("PUT", write + "/part", "written", "x\n", {{"part", part}}) == 422);
  }
  CHECK(w.refused("PUT", write + "/part", "binary", std::string("\xff\x00", 2), {{"part", "extensions/a/b"}}) == 422);
  CHECK(w.refused("PUT", write + "/part", "written", "x\n", {{"part", "extensions/a/b"}, {"role", "table"}}) == 422);
  CHECK(w.refused("PUT", write + "/part", "..", "x\n", {{"part", "../b"}}) == 400);
  // under sources/ it is a source, and one that holds a token is not copied; nor is one written in pieces
  w.ok("PUT", write + "/part", slurp(w.root.path / "flows/key.py"), {{"part", "sources/other.py"}}, "text/plain");
  CHECK(w.refused("POST", write + "/append", "copied whole", "x\n", {{"part", "sources/other.py"}}) == 422);

  // finish's sources go by path into what the service recorded
  w.ok("POST", write + "/finish", R"({"manifest":{"title":"Run","source":[{"path":"flows/a.psf","role":"model"}]}})");
  const auto file = pbr::Results::open(w.root.path / "r.pbr");
  CHECK(file.manifest().string_or("title") == "Run");
  CHECK(file.container.read("extensions/julix/note.md") == "one\ntwo\n");
  CHECK(file.container.read("extensions/julix/trace.txt") == "a\nb\n");
  CHECK_FALSE(file.container.has("sources/flows/key.py"));
  CHECK_FALSE(file.container.has("sources/other.py"));
  CHECK(file.container.read("log.csv").find("flows/key.py not copied") != std::string::npos);
  const auto& sources = file.manifest().at("source").items();
  REQUIRE(sources.size() == 3);
  CHECK(sources[0].string_or("role") == "model");
  CHECK(sources[0].string_or("copied") == "sources/flows/a.psf");
  CHECK_FALSE(sources[1].contains("copied"));
  for (const auto& [p, how] : file.check()) CHECK(how == "ok");
}

TEST_CASE("pbr service: a write is refused where it may not be, and is its root's alone", "[pbr-service]") {
  Writing w;
  auto starts = [&](const ojson& over, const std::string& says) {
    ojson body = {{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "r.pbr"}};
    body.update(over);
    return w.refused("POST", "write", says, body.dump());
  };
  CHECK(starts({{"kind", "station"}}, "written by its app") == 422);
  CHECK(starts({{"manifest", {{"results", ojson::object()}}}}, "origin.app") == 422);
  for (const std::string key : {"format", "kind", "version", "kind_version", "state", "part", "edit"}) {
    ojson manifest = Writing::manifest();
    manifest[key] = "x";
    CHECK(starts({{"manifest", manifest}}, "manifest." + key) == 422);
  }
  ojson declared = Writing::manifest();
  declared["results"]["table"] = ojson::array();
  CHECK(starts({{"manifest", declared}}, "results/table") == 422);
  ojson when = Writing::manifest();
  when["created"] = "yesterday";
  CHECK(starts({{"manifest", when}}, "is a time") == 422);
  ojson none = Writing::manifest();
  none["title"] = nullptr;
  CHECK(starts({{"manifest", none}}, "null") == 422);
  CHECK(starts({{"name", "x"}}, "a path, or a name") == 422);
  CHECK(starts({{"path", ".paperboat/r.pbr"}}, "hidden") == 400);
  CHECK(starts({{"path", "../r.pbr"}}, "..") == 400);
  CHECK(starts({{"path", "r.txt"}}, "ends .pbr") == 400);
  fs::create_directory(w.root.path / "folder.pbr");
  CHECK(starts({{"path", "folder.pbr"}}, "is a folder") == 409);
  TempDir outside;
  fs::create_directory_symlink(outside.path, w.root.path / "out");
  CHECK(starts({{"path", "out/r.pbr"}}, "symbolic link") == 400);
  CHECK(fs::is_empty(outside.path));

  const ojson body = {{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "kept/r.pbr"}};
  const std::string read_only = w.service.add_root(w.root.path, false);
  CHECK(w.refused("POST", "write", "read-only", body.dump(), {{"root", read_only}}) == 403);
  const std::string some = w.service.add_root(w.root.path, true, {"kept"});
  CHECK(w.refused("POST", "write", "read-only path", body.dump(), {{"root", some}}) == 403);
  ojson named = body;
  named.erase("path");
  named["name"] = "r";
  named["dir"] = "kept";
  CHECK(w.refused("POST", "write", "read-only path", named.dump(), {{"root", some}}) == 403);
  CHECK_FALSE(fs::exists(w.root.path / "kept"));

  const std::string id = w.start("mine.pbr");
  TempDir other;
  const std::string theirs = w.service.add_root(other.path, true);
  CHECK(w.refused("DELETE", "write/" + id, "no write", {}, {{"root", theirs}}) == 404);
  CHECK(w.service.unfinished() == 1);
}

// ---- changing a saved file (api.md 2.4) ----

namespace {

// The file `from` of the fixtures at `to` in a root, as the case's writer would reach it.
void place(const Writing& w, const fs::path& from, const std::string& to) {
  fs::create_directories((w.root.path / to).parent_path());
  fs::copy_file(from, w.root.path / to);
}

std::string etag_of(Writing& w, const std::string& path) {
  const Answer a = w.call("GET", "manifest", {}, {{"path", path}});
  REQUIRE(a.status == 200);
  return a.headers.at("etag");
}

// A change with the If-Match header.
Answer matching(Writing& w, const std::string& method, const std::string& route, const std::string& body,
                std::map<std::string, std::string> query, const std::string& etag) {
  query["root"] = w.rid;
  return in_process(w.service, {.method = method,
                                .route = route,
                                .query = query,
                                .headers = {{"Paperboat-Pbr", "0"}, {"If-Match", etag}},
                                .body = body});
}

// A results file of one table: x over t = 0 to `rows` - 1, x = t.
void straight(Writing& w, const std::string& path, int rows) {
  const std::string id = w.start(path);
  w.table(id);
  std::string csv;
  for (int i = 0; i < rows; ++i) csv += std::to_string(i) + "," + std::to_string(i) + "\n";
  w.rows(id, csv);
  w.ok("POST", "write/" + id + "/finish");
}

}  // namespace

TEST_CASE("pbr service: every file an edit fixture makes is the same bytes made through the routes", "[pbr-service]") {
  for (const std::string name : {"edit-data", "edit-meta", "edit-twice", "edit-whole", "subset", "undo", "undo-whole"}) {
    DYNAMIC_SECTION(name) {
      const fs::path fixture = kFixtures / "write" / name;
      const ojson given = ojson::parse(slurp(fixture / "input.json"));
      const std::string via = given.at("writer").at("via");
      Writing w(via.substr(via.find(' ') + 1));
      w.service.stamp({given["writer"]["by"], given["writer"]["at"]["datetime"]});
      std::string path = "runs/x.pbr", made = path;
      if (given.contains("subset")) path = given["subset"]["from"]["path"], made = "runs/subset.pbr";
      place(w, fixture / "source.pbr", path);
      if (given.contains("patch")) {
        w.ok("PATCH", "file", plain(given["patch"]).dump(), {{"path", path}});
      } else if (given.contains("edit")) {
        w.ok("POST", "edit", plain(given["edit"]).dump(), {{"path", path}});
      } else if (given.contains("undo")) {
        ojson body = given["undo"];
        const std::string n = std::to_string(body.at("edit").get<int>());
        body.erase("edit");
        w.ok("POST", "undo", body.dump(), {{"path", path}, {"edit", n}});
      } else {
        ojson body = plain(given["subset"]);
        body.erase("from");
        body["source"] = {{"path", path}};
        body["to"] = {{"path", made}};
        w.ok("POST", "subset", body.dump());
      }
      check_fixture(w.root.path / made, name);
    }
  }
}

TEST_CASE("pbr service: each op of an edit, read from its JSON", "[pbr-service]") {
  Writing w;
  const std::string id = w.start("r.pbr");
  w.table(id);
  w.rows(id, "0,0\n1,1\n2,2\n3,3\n4,4\n");
  w.ok("POST", "write/" + id + "/results/parameters",
       R"({"rows":[{"kind":"parameter","name":"k","value":2,"type":"f64"}]})");
  w.ok("POST", "write/" + id + "/finish");
  auto edit = [&](const std::string& ops) {
    return w.ok("POST", "edit", R"({"app":"articula","ops":)" + ops + "}", {{"path", "r.pbr"}});
  };
  const json first = edit(R"([{"op":"set","table":"main","column":"x","from":1,"to":2,"value":"NaN"},
                             {"op":"set","table":"main","column":"x","rows":[3],"values":["-Inf"]},
                             {"op":"delete_rows","table":"main","from":4,"to":4},
                             {"op":"add_signal","table":"main","signal":{"id":"p","shape":[2]},
                              "values":[[0,1],[2,3],[4,5],[6,null]]},
                             {"op":"set_parameter","name":"k","value":"Inf"},
                             {"op":"put_part","path":"notes/why.md","type":"text/markdown","role":"note","text":"why\n"}])");
  CHECK(first["edit"] == 1);
  CHECK(first["mark"]["what"] == "data");
  auto file = [&] { return pbr::Results::open(w.root.path / "r.pbr"); };
  CHECK(file().container.read("tables/main.csv") == "t,x,p[1],p[2]\n0,0,0,1\n1,NaN,2,3\n2,NaN,4,5\n3,-Inf,6,\n");
  CHECK(file().container.read("parameters.csv").find("k,Inf,f64") != std::string::npos);
  CHECK(file().container.read("notes/why.md") == "why\n");
  edit(R"([{"op":"set_signal","signal":"x","name":"Position","unit":"m"},{"op":"clear","table":"main","column":"x","rows":[0]},
          {"op":"remove_signal","signal":"p"},{"op":"remove_part","path":"notes/why.md"}])");
  CHECK(file().container.read("tables/main.csv") == "t,x\n0,\n1,NaN\n2,NaN\n3,-Inf\n");
  CHECK(file().signal("x")->string_or("unit") == "m");
  CHECK_FALSE(file().container.has("notes/why.md"));
}

TEST_CASE("pbr service: a change is made to the file that was read, whole or not at all", "[pbr-service]") {
  Writing w;
  straight(w, "r.pbr", 3);
  const std::string route = R"({"app":"a","ops":[{"op":"set","table":"main","column":"x","rows":[0],"value":9}]})";
  const std::string read = etag_of(w, "r.pbr");
  const Answer done = matching(w, "POST", "edit", route, {{"path", "r.pbr"}}, read);
  CHECK(done.status == 200);
  CHECK(done.headers.at("etag") == etag_of(w, "r.pbr"));
  CHECK(matching(w, "POST", "edit", route, {{"path", "r.pbr"}}, read).status == 412);
  CHECK(matching(w, "PATCH", "file", R"({"app":"a","title":"T"})", {{"path", "r.pbr"}}, read).status == 412);
  CHECK(matching(w, "POST", "undo", R"({"app":"a"})", {{"path", "r.pbr"}}, read).status == 412);

  const std::string before = slurp(w.root.path / "r.pbr");
  const std::map<std::string, std::string> at = {{"path", "r.pbr"}};
  CHECK(w.refused("POST", "edit", "no row", R"({"app":"a","ops":[{"op":"clear","table":"main","column":"x","rows":[7]}]})",
                  at) == 422);
  CHECK(w.refused("POST", "edit", "takes no colum",
                  R"({"app":"a","ops":[{"op":"clear","table":"main","colum":"x","rows":[0]}]})", at) == 422);
  CHECK(w.refused("POST", "edit", "no op", R"({"app":"a","ops":[{"op":"scale"}]})", at) == 422);
  CHECK(w.refused("POST", "edit", "as app", R"({"ops":[]})", at) == 422);
  CHECK(w.refused("PATCH", "file", "takes no titel", R"({"app":"a","titel":"T"})", at) == 422);
  CHECK(w.ok("PATCH", "file", R"({"app":"a","title":""})", at)["edit"] == 0);  // nothing to remove
  CHECK(w.refused("POST", "undo", "no edit 7", R"({"app":"a"})", {{"path", "r.pbr"}, {"edit", "7"}}) == 404);
  CHECK(slurp(w.root.path / "r.pbr") == before);
  w.ok("POST", "undo", R"({"app":"a"})", at);
  CHECK(w.refused("POST", "undo", "undone already", R"({"app":"a"})", {{"path", "r.pbr"}, {"edit", "1"}}) == 409);
  CHECK(pbr::Results::open(w.root.path / "r.pbr").series("x").value[0][0] == pbr::Datum(0.0));

  // neither a file being written nor one a stopped write left is changed
  const std::string live = w.start("live.pbr");
  w.table(live);
  CHECK(w.refused("PATCH", "file", "is being written", R"({"app":"a","title":"T"})", {{"path", "live.pbr"}}) == 409);
  w.service.expire(pbrd::AwakeClock::now() + 11min);
  CHECK(w.refused("PATCH", "file", "stopped", R"({"app":"a","title":"T"})", {{"path", "live.pbr"}}) == 409);
}

TEST_CASE("pbr service: edits of one file made at once are each kept", "[pbr-service]") {
  Writing w;
  straight(w, "r.pbr", 8);
  std::vector<std::thread> writers;
  std::vector<int> status(8);
  for (int i = 0; i < 8; ++i)
    writers.emplace_back([&, i] {
      const std::string n = std::to_string(i);
      status[static_cast<std::size_t>(i)] =
          w.call("POST", "edit",
                 R"({"app":"a","ops":[{"op":"set","table":"main","column":"x","rows":[)" + n + R"(],"value":)" +
                     std::to_string(100 + i) + "}]}",
                 {{"path", "r.pbr"}})
              .status;
    });
  for (auto& t : writers) t.join();
  CHECK(status == std::vector<int>(8, 200));
  const auto file = pbr::Results::open(w.root.path / "r.pbr");
  CHECK(pbr::marks(file.manifest()).size() == 8);
  const auto x = file.series("x");
  for (std::size_t i = 0; i < 8; ++i) CHECK(x.value[i][0] == pbr::Datum(100.0 + static_cast<double>(i)));
}

TEST_CASE("pbr service: a subset is a new file, named or at a path, the source as it was", "[pbr-service]") {
  Writing w;
  straight(w, "runs/r.pbr", 5);
  const std::string source = slurp(w.root.path / "runs/r.pbr");
  auto subset = [&](const ojson& over) {
    ojson body = {{"app", "a"}, {"source", {{"path", "runs/r.pbr"}}}, {"range", {1, 3}}};
    body.update(over);
    return body.dump();
  };
  const json named = w.ok("POST", "subset", subset({{"to", {{"name", "Motor"}, {"dir", "saved"}}}, {"saved", "user"}}));
  CHECK(named["path"].get<std::string>().starts_with("saved/Motor "));
  CHECK(named["origin"]["saved"] == "user");
  CHECK(named["edits"]["marks"] == 1);
  CHECK(pbr::Results::open(w.root.path / named["path"].get<std::string>()).series("x").t == std::vector<double>{1, 2, 3});
  CHECK(w.ok("POST", "subset", subset({{"to", {{"name", "Motor"}, {"dir", "saved"}}}}))["path"] != named["path"]);

  CHECK(w.refused("POST", "subset", "not its source", subset({{"to", {{"path", "runs/r.pbr"}}}})) == 422);
  CHECK(w.refused("POST", "subset", "no signal y", subset({{"to", {{"path", "s.pbr"}}}, {"signals", {"y"}}})) == 404);
  CHECK(w.refused("POST", "subset", "range", subset({{"to", {{"path", "s.pbr"}}}, {"range", {3, 1}}})) == 422);
  CHECK(w.refused("POST", "subset", "no file", subset({{"to", {{"path", "s.pbr"}}}, {"source", {{"path", "none.pbr"}}}})) ==
        404);
  // If-Match is the target's: a file there is written over only as it was read
  w.ok("POST", "subset", subset({{"to", {{"path", "s.pbr"}}}}));
  const std::string over = subset({{"to", {{"path", "s.pbr"}}}, {"range", {0, 1}}});
  CHECK(matching(w, "POST", "subset", over, {}, "\"sha256:00\"").status == 412);
  CHECK(matching(w, "POST", "subset", over, {}, etag_of(w, "s.pbr")).status == 200);
  CHECK(pbr::Results::open(w.root.path / "s.pbr").series("x").t == std::vector<double>{0, 1});
  CHECK(slurp(w.root.path / "runs/r.pbr") == source);
}

TEST_CASE("pbr service: a subset that may not write over a file leaves it as it is", "[pbr-service]") {
  Writing w;
  straight(w, "runs/r.pbr", 5);
  auto subset = [&](const ojson& to, const ojson& range) {
    return ojson{{"app", "a"}, {"source", {{"path", "runs/r.pbr"}}}, {"to", to}, {"range", range}}.dump();
  };
  const ojson only_new = {{"path", "s.pbr"}, {"over", false}};
  w.ok("POST", "subset", subset(only_new, {1, 3}));
  const std::string first = slurp(w.root.path / "s.pbr");
  CHECK(w.refused("POST", "subset", "s.pbr is there already", subset(only_new, {0, 1})) == 409);
  CHECK(json::parse(w.call("POST", "subset", subset(only_new, {0, 1})).body)["error"]["code"] == "exists");
  CHECK(slurp(w.root.path / "s.pbr") == first);
  CHECK(w.refused("POST", "subset", "over is true or false", subset({{"path", "s.pbr"}, {"over", "no"}}, {0, 1})) == 422);
  w.ok("POST", "subset", subset({{"path", "s.pbr"}, {"over", true}}, {0, 1}));
  CHECK(pbr::Results::open(w.root.path / "s.pbr").series("x").t == std::vector<double>{0, 1});

  // the library's last step says it too, of a file that another program puts there meanwhile
  pbr::ResultsSubset all;
  all.over = false;
  const std::string second = slurp(w.root.path / "s.pbr");
  CHECK_THROWS_AS(pbr::subset_results(w.root.path / "runs/r.pbr", w.root.path / "s.pbr", all), pbr::Exists);
  CHECK(slurp(w.root.path / "s.pbr") == second);
  fs::create_directory(w.root.path / "f.pbr");
  CHECK_THROWS_AS(pbr::subset_results(w.root.path / "runs/r.pbr", w.root.path / "f.pbr", all, pbr::Form::folder), pbr::Exists);
  CHECK(fs::is_empty(w.root.path / "f.pbr"));
  for (const auto& entry : fs::directory_iterator(w.root.path)) CHECK_FALSE(entry.path().filename().string().starts_with("."));
}

TEST_CASE("pbr service: a file that its owner made read-only is changed by no route", "[pbr-service]") {
  if (::geteuid() == 0) SKIP("root writes a read-only file");
  Writing w;
  straight(w, "a.pbr", 5);
  straight(w, "kept.pbr", 3);
  spit(w.root.path / "kept.csv", "mine");
  const std::string results = slurp(w.root.path / "kept.pbr");
  for (const char* file : {"kept.pbr", "kept.csv"}) fs::permissions(w.root.path / file, fs::perms::owner_read);

  const std::map<std::string, std::string> kept = {{"path", "kept.pbr"}};
  CHECK(w.refused("PATCH", "file", "kept.pbr is read-only", R"({"app":"a","title":"T"})", kept) == 403);
  CHECK(w.refused("POST", "edit", "kept.pbr is read-only",
                  R"({"app":"a","ops":[{"op":"set","table":"main","column":"x","rows":[0],"value":9}]})", kept) == 403);
  CHECK(w.refused("POST", "subset", "kept.pbr is read-only", R"({"app":"a","source":{"path":"a.pbr"},"to":{"path":"kept.pbr"}})") == 403);
  CHECK(w.refused("POST", "export", "kept.csv is read-only", R"({"path":"a.pbr","as":"csv","target":{"path":"kept.csv"}})") == 403);
  CHECK(w.refused("POST", "import", "kept.pbr is read-only", "t,x\n0,1\n", {{"as", "csv"}, {"target", "kept.pbr"}}) == 403);
  CHECK(w.refused("POST", "write", "kept.pbr is read-only",
                  R"({"kind":"results","path":"kept.pbr","manifest":{"origin":{"app":"a"}}})") == 403);
  CHECK(slurp(w.root.path / "kept.pbr") == results);
  CHECK(slurp(w.root.path / "kept.csv") == "mine");
  CHECK(w.ok("GET", "head", {}, kept)["path"] == "kept.pbr");  // it is still read
}

TEST_CASE("pbr service: a folder that takes no file is said of the file that was asked for", "[pbr-service]") {
  if (::geteuid() == 0) SKIP("root writes in a read-only folder");
  Writing w;
  straight(w, "a.pbr", 5);
  const fs::path locked = w.root.path / "locked";
  fs::create_directories(locked);
  const auto lock = [](const fs::path& folder, bool on) {
    fs::permissions(folder, fs::perms::owner_write, on ? fs::perm_options::remove : fs::perm_options::add);
  };
  lock(locked, true);
  const auto subset = [](const std::string& to) { return R"({"app":"a","source":{"path":"a.pbr"},"to":{"path":")" + to + "\"}}"; };
  CHECK(w.refused("POST", "subset", "locked/x.pbr: this folder is read-only", subset("locked/x.pbr")) == 403);
  CHECK(w.refused("POST", "subset", "locked/new/x.pbr: this folder is read-only", subset("locked/new/x.pbr")) == 403);
  CHECK(w.refused("POST", "subset", "a.pbr/x.pbr: Not a directory", subset("a.pbr/x.pbr")) == 500);
  CHECK(w.refused("POST", "export", "locked/x.csv: this folder is read-only", R"({"path":"a.pbr","as":"csv","target":{"path":"locked/x.csv"}})") == 403);
  CHECK(w.refused("POST", "import", "locked/x.pbr: this folder is read-only", "t,x\n0,1\n", {{"as", "csv"}, {"target", "locked/x.pbr"}}) == 403);
  CHECK(w.refused("POST", "write", "locked/x.pbr: this folder is read-only",
                  R"({"kind":"results","path":"locked/x.pbr","manifest":{"origin":{"app":"a"}}})") == 403);
  CHECK(fs::is_empty(locked));
  lock(locked, false);

  const std::string before = slurp(w.root.path / "a.pbr");
  lock(w.root.path, true);
  CHECK(w.refused("PATCH", "file", "a.pbr: this folder is read-only", R"({"app":"a","title":"T"})", {{"path", "a.pbr"}}) == 403);
  CHECK(w.refused("POST", "edit", "a.pbr: this folder is read-only",
                  R"({"app":"a","ops":[{"op":"set","table":"main","column":"x","rows":[0],"value":9}]})", {{"path", "a.pbr"}}) == 403);
  lock(w.root.path, false);
  CHECK(slurp(w.root.path / "a.pbr") == before);
}

TEST_CASE("pbr service: a change over pbr.sock leaves its mark", "[pbr-service]") {
  Writing w;
  straight(w, "r.pbr", 2);
  Helper helper;
  auto call = [&](const std::string& method, const std::string& route, const std::string& body,
                  std::map<std::string, std::string> query = {}) {
    return over_http(helper.socket, {.method = method,
                                     .route = route,
                                     .query = std::move(query),
                                     .headers = {{"Paperboat-Pbr", "0"}},
                                     .body = body});
  };
  const Answer reg = call("POST", "roots", json{{"dir", w.root.path.string()}, {"write", true}}.dump());
  REQUIRE(reg.status == 200);
  const std::string rid = json::parse(reg.body)["root"];
  const Answer done = call("PATCH", "file", R"({"app":"a","title":"T"})", {{"root", rid}, {"path", "r.pbr"}});
  INFO(done.body);
  REQUIRE(done.status == 200);
  const json mark = json::parse(done.body)["mark"];
  CHECK(mark["what"] == "meta");
  CHECK(mark["via"].get<std::string>().starts_with("paperboatd "));
  CHECK(mark["by"].get<std::string>().find('@') != std::string::npos);
  CHECK(done.headers.at("etag").starts_with("\"sha256:"));
}

// ---- what is kept (api.md 2.3) ----

namespace {

// A finished results file of one row, made from `source` when one is said.
void finished(Writing& w, const std::string& path, const std::string& created, const ojson& origin,
              const std::string& source = {}) {
  ojson manifest = {{"created", created}, {"origin", origin}, {"results", ojson::object()}};
  if (!source.empty())
    manifest["source"] = ojson::array({{{"path", source}, {"role", "flow"}, {"sha256", std::string(64, '0')}, {"bytes", 1}}});
  const std::string id = w.start(path, manifest);
  w.table(id);
  w.rows(id, "0,1\n");
  w.ok("POST", "write/" + id + "/finish");
}

std::string second(int n) {
  char at[32];
  std::snprintf(at, sizeof at, "2026-12-09T14:%02d:%02dZ", n / 60, n % 60);
  return at;
}

}  // namespace

TEST_CASE("pbr service: 21 automatic files leave 20, and nothing a person kept goes", "[pbr-service]") {
  Writing w;
  TempDir outside;
  const ojson automatic = {{"app", "simplicial"}, {"saved", "auto"}};
  // each older than every run below, and none of them a run of this app and flow
  finished(w, "runs/user.pbr", "2026-01-01T00:00:00Z", {{"app", "simplicial"}, {"saved", "user"}}, "a.psf");
  finished(w, "runs/unsaid.pbr", "2026-01-01T00:00:00Z", {{"app", "simplicial"}}, "a.psf");
  finished(w, "runs/other-app.pbr", "2026-01-01T00:00:00Z", {{"app", "articula"}, {"saved", "auto"}}, "a.psf");
  finished(w, "runs/other-flow.pbr", "2026-01-01T00:00:00Z", automatic, "b.psf");
  finished(w, "old/elsewhere.pbr", "2026-01-01T00:00:00Z", automatic, "a.psf");
  fs::copy_file(w.root.path / "old/elsewhere.pbr", outside.path / "out.pbr");
  fs::create_symlink(outside.path / "out.pbr", w.root.path / "runs/link.pbr");

  auto run = [](int n) { return "runs/run-" + std::to_string(100 + n) + ".pbr"; };
  for (int n = 0; n < 20; ++n) finished(w, run(n), second(n), automatic, "a.psf");
  CHECK(fs::exists(w.root.path / run(0)));
  finished(w, run(20), second(20), automatic, "a.psf");
  CHECK_FALSE(fs::exists(w.root.path / run(0)));
  for (int n = 1; n <= 20; ++n) CHECK(fs::exists(w.root.path / run(n)));
  for (const char* kept : {"runs/user.pbr", "runs/unsaid.pbr", "runs/other-app.pbr", "runs/other-flow.pbr",
                           "old/elsewhere.pbr", "runs/link.pbr"})
    CHECK(fs::exists(w.root.path / kept));
  CHECK(fs::exists(outside.path / "out.pbr"));

  // the one just finished stays, though it says it is the oldest of them
  finished(w, "runs/late.pbr", "2026-02-01T00:00:00Z", automatic, "a.psf");
  CHECK(fs::exists(w.root.path / "runs/late.pbr"));
  CHECK_FALSE(fs::exists(w.root.path / run(1)));
  CHECK(fs::exists(w.root.path / run(2)));
}

TEST_CASE("pbr service: an automatic file a person edited is passed over, a title or a value", "[pbr-service]") {
  Writing w;
  const ojson automatic = {{"app", "simplicial"}, {"saved", "auto"}};
  // both older than every run below
  finished(w, "runs/titled.pbr", "2026-01-01T00:00:00Z", automatic, "a.psf");
  finished(w, "runs/corrected.pbr", "2026-01-01T00:00:00Z", automatic, "a.psf");
  w.ok("PATCH", "file", R"({"app":"simplicial","title":"The good one"})", {{"path", "runs/titled.pbr"}});
  w.ok("POST", "edit", R"({"app":"simplicial","ops":[{"op":"set","table":"main","column":"x","rows":[0],"value":9}]})",
       {{"path", "runs/corrected.pbr"}});

  auto run = [](int n) { return "runs/run-" + std::to_string(100 + n) + ".pbr"; };
  for (int n = 0; n <= 20; ++n) finished(w, run(n), second(n), automatic, "a.psf");
  CHECK(fs::exists(w.root.path / "runs/titled.pbr"));
  CHECK(fs::exists(w.root.path / "runs/corrected.pbr"));
  // neither takes a place among the 20
  CHECK_FALSE(fs::exists(w.root.path / run(0)));
  for (int n = 1; n <= 20; ++n) CHECK(fs::exists(w.root.path / run(n)));
}

TEST_CASE("pbr service: an app's spool keeps the runs it says, and one is saved from there", "[pbr-service]") {
  Writing w;
  const fs::path spool = w.spools.path / "articula";
  const std::map<std::string, std::string> kept = {{"root", "spool:articula"}}, none = {{"root", ""}};
  auto body = [](const std::string& path, int n, const ojson& over = ojson::object()) {
    ojson b = {{"kind", "results"},
               {"spool", "articula"},
               {"keep", 2},
               {"path", path},
               {"manifest", {{"created", second(n)}, {"origin", {{"app", "articula"}}}, {"results", ojson::object()}}}};
    b.update(over);
    return b.dump();
  };
  auto start = [&](const std::string& path, int n) {
    const json a = w.ok("POST", "write", body(path, n), none);
    CHECK(a["root"] == "spool:articula");
    const std::string id = a["id"];
    w.ok("POST", "write/" + id + "/results/table",
         R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", kept);
    w.ok("POST", "write/" + id + "/results/rows", "0,1\n1,2\n", {{"root", "spool:articula"}, {"table", "main"}},
         "text/csv");
    return id;
  };
  auto run = [&](const std::string& path, int n) { w.ok("POST", "write/" + start(path, n) + "/finish", {}, kept); };

  const std::string live = start("live.pbr", 0);
  run("a.pbr", 1);
  run("b.pbr", 2);
  run("c.pbr", 3);
  CHECK_FALSE(fs::exists(spool / "a.pbr"));
  CHECK(fs::exists(spool / "b.pbr"));
  CHECK(fs::exists(spool / "c.pbr"));
  CHECK(fs::exists(spool / ".live.pbr.writing"));  // being written: neither counted nor touched
  const json head = w.ok("GET", "head", {}, {{"root", "spool:articula"}, {"path", "c.pbr"}});
  CHECK(head["origin"]["app"] == "articula");
  CHECK(head["form"] == "folder");  // finished without the time a zip takes
  CHECK(head["state"] == "complete");

  // a run that stopped is one of them
  w.ok("DELETE", "write/" + live, {}, kept);
  start("stopped.pbr", 4);
  w.service.expire(pbrd::AwakeClock::now() + 11min);
  run("d.pbr", 5);
  CHECK(fs::exists(spool / ".stopped.pbr.writing"));
  CHECK_FALSE(fs::exists(spool / "b.pbr"));
  CHECK_FALSE(fs::exists(spool / "c.pbr"));
  CHECK(fs::exists(spool / "d.pbr"));

  // Save results…: a subset from the spool into the root
  const std::string before = slurp(spool / "d.pbr/manifest.toml");
  const json saved = w.ok("POST", "subset",
                          R"({"app":"articula","source":{"spool":"articula","run":"d.pbr"},"to":{"path":"runs/kept.pbr"},
                              "saved":"user"})");
  CHECK(saved["origin"]["saved"] == "user");
  CHECK(fs::is_regular_file(w.root.path / "runs/kept.pbr"));
  CHECK(pbr::Results::open(w.root.path / "runs/kept.pbr").series("x").t == std::vector<double>{0, 1});
  CHECK(slurp(spool / "d.pbr/manifest.toml") == before);
  auto from = [](const std::string& source) {
    return R"({"app":"articula","to":{"path":"runs/no.pbr"},"source":)" + source + "}";
  };
  CHECK(w.refused("POST", "subset", "no file", from(R"({"spool":"articula","run":"a.pbr"})")) == 404);
  CHECK(w.refused("POST", "subset", "no file", from(R"({"spool":"articula","run":"x/d.pbr"})")) == 404);
  CHECK(w.refused("POST", "subset", "path", from(R"({"spool":"articula","run":"../articula/d.pbr"})")) == 400);
  CHECK(w.refused("POST", "subset", "name", from(R"({"spool":"..","run":"d.pbr"})")) == 422);

  CHECK(w.refused("POST", "write", "keep", body("e.pbr", 6, {{"keep", 0}}), none) == 422);
  CHECK(w.refused("POST", "write", "keep", body("e.pbr", 6, {{"keep", "2"}}), none) == 422);
  CHECK(w.refused("POST", "write", "one folder", body("sub/e.pbr", 6), none) == 422);
  CHECK(w.refused("POST", "write", "one folder", body("e.pbr", 6, {{"dir", "x"}}), none) == 422);
  CHECK(w.refused("POST", "write", "app's name", body("e.pbr", 6, {{"spool", "../x"}}), none) == 422);
  CHECK(w.refused("POST", "write", "or spool", body("e.pbr", 6)) == 422);  // and root=
  ojson plainly = ojson::parse(body("e.pbr", 6));
  plainly.erase("spool");
  CHECK(w.refused("POST", "write", "kept runs", plainly.dump()) == 422);
  CHECK(w.refused("GET", "head", "no root", {}, {{"root", "spool:a/.."}, {"path", "d.pbr"}}) == 404);
}

TEST_CASE("pbr service: a group of kept runs is counted by itself, and an app removes its runs", "[pbr-service]") {
  Writing w;
  const fs::path spool = w.spools.path / "articula";
  const std::map<std::string, std::string> kept = {{"root", "spool:articula"}}, none = {{"root", ""}};
  auto body = [](const std::string& path, int n, const ojson& over) {
    ojson b = {{"kind", "results"},
               {"spool", "articula"},
               {"keep", 2},
               {"path", path},
               {"manifest", {{"created", second(n)}, {"origin", {{"app", "articula"}}}, {"results", ojson::object()}}}};
    b.update(over);
    return b.dump();
  };
  auto run = [&](const std::string& path, int n, const std::string& group) {
    const json a = w.ok("POST", "write", body(path, n, group.empty() ? ojson::object() : ojson{{"group", group}}), none);
    w.ok("POST", "write/" + a["id"].get<std::string>() + "/finish", {}, kept);
    return a["path"].get<std::string>();
  };
  auto listed = [&](const std::map<std::string, std::string>& query) {
    std::vector<std::string> out;
    std::map<std::string, std::string> q = query;
    q["root"] = "spool:articula";
    const json found = w.ok("GET", "find", {}, q);
    for (const auto& f : found["files"]) out.push_back(f["path"]);
    return out;
  };

  // any text is a group, and no run of one pushes out another's
  const std::string tank = "Modelica/Tank \xC3\xA9: two", arm = "Arm";
  const std::string a = run("a.pbr", 1, tank), b = run("b.pbr", 2, tank);
  const std::string other = run("a.pbr", 3, arm), alone = run("a.pbr", 4, "");
  CHECK(alone == "a.pbr");
  CHECK(a.ends_with("/a.pbr"));
  CHECK(a.substr(0, 17) == b.substr(0, 17));
  CHECK(a != other);
  const std::string c = run("c.pbr", 5, tank);
  CHECK(listed({{"group", tank}}) == std::vector{c, b});
  CHECK(listed({{"group", arm}}) == std::vector{other});
  CHECK(listed({}) == std::vector{alone});
  CHECK(listed({{"group", ""}}) == std::vector{alone});
  CHECK(listed({{"group", "Nobody"}}).empty());
  CHECK(listed({{"deep", "true"}}).size() == 4);
  // a run named by the rule, in its group too
  const json named = w.ok("POST", "write", body("", 6, {{"group", arm}, {"name", "Arm"}}), none);
  CHECK(named["path"].get<std::string>().starts_with(other.substr(0, 17) + "Arm "));
  w.ok("POST", "write/" + named["id"].get<std::string>() + "/finish", {}, kept);

  // Save results… names a run as its write did
  w.ok("POST", "subset", ojson{{"app", "articula"}, {"source", {{"spool", "articula"}, {"run", c}}}, {"to", {{"path", "c.pbr"}}}}.dump());
  CHECK(fs::is_regular_file(w.root.path / "c.pbr"));

  // one run, a group, all of them; never one being written
  auto remove = [&](std::map<std::string, std::string> query) {
    query["root"] = "spool:articula";
    return w.ok("DELETE", "runs", {}, query)["removed"].get<std::vector<std::string>>();
  };
  CHECK(remove({{"path", b}}) == std::vector{b});
  CHECK(listed({{"group", tank}}) == std::vector{c});
  const json live = w.ok("POST", "write", body("live.pbr", 7, {{"group", tank}}), none);
  CHECK(w.refused("DELETE", "runs", "being written", {}, {{"root", "spool:articula"}, {"path", live["path"].get<std::string>()}}) == 409);
  CHECK(remove({{"group", tank}}) == std::vector{c});
  CHECK(listed({{"group", tank}}) == std::vector<std::string>{live["path"]});
  CHECK(remove({{"group", ""}}) == std::vector{alone});
  CHECK(remove({}).size() == 2);  // Arm's
  CHECK(listed({{"deep", "true"}}) == std::vector<std::string>{live["path"]});
  w.ok("POST", "write/" + live["id"].get<std::string>() + "/finish", {}, kept);
  CHECK(remove({{"path", live["path"]}}).size() == 1);
  CHECK(fs::is_empty(spool));  // a group's folder goes with its last run

  CHECK(w.refused("DELETE", "runs", "no file", {}, {{"root", "spool:articula"}, {"path", "a.pbr"}}) == 404);
  CHECK(w.refused("DELETE", "runs", "a group", {}, {{"root", "spool:articula"}, {"path", "a.pbr"}, {"group", "x"}}) == 422);
  CHECK(w.refused("DELETE", "runs", "path", {}, {{"root", "spool:articula"}, {"path", ".a.pbr.writing"}}) == 400);
  // a folder's files are a person's: no route deletes one
  CHECK(w.refused("DELETE", "runs", "kept runs", {}, {{"path", "c.pbr"}}) == 422);
  CHECK(fs::exists(w.root.path / "c.pbr"));
  CHECK(w.refused("GET", "find", "kept runs", {}, {{"group", "x"}}) == 422);
}

TEST_CASE("pbr service: a kept run that a program holds stays until it is let go", "[pbr-service]") {
  Writing w;
  const fs::path spool = w.spools.path / "simplicial";
  auto run = [&](int n) {
    const std::string path = std::to_string(n) + ".pbr";
    const json a = w.ok("POST", "write",
                        ojson{{"kind", "results"}, {"spool", "simplicial"}, {"keep", 1}, {"path", path}, {"manifest", {{"created", second(n)}, {"origin", {{"app", "simplicial"}}}}}}
                            .dump(),
                        {{"root", ""}});
    w.ok("POST", "write/" + a["id"].get<std::string>() + "/finish", {}, {{"root", "spool:simplicial"}});
    return spool / path;
  };
  const fs::path first = run(1);
  const int shown = ::open(first.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  REQUIRE(::flock(shown, LOCK_SH | LOCK_NB) == 0);
  const fs::path second_run = run(2), third = run(3);
  CHECK(fs::exists(first));
  CHECK_FALSE(fs::exists(second_run));  // it does not count among those kept either
  CHECK(fs::exists(third));
  ::close(shown);
  run(4);
  CHECK_FALSE(fs::exists(first));
  CHECK_FALSE(fs::exists(third));
}

TEST_CASE("pbr service: a kept run's sources come with their bytes, and a subset leaves kinds of parameters out",
          "[pbr-service]") {
  Writing w;
  const std::map<std::string, std::string> kept = {{"root", "spool:simplicial"}};
  const json a = w.ok("POST", "write",
                      ojson{{"kind", "results"}, {"spool", "simplicial"}, {"keep", 3}, {"path", "run.pbr"}, {"manifest", {{"created", second(1)}, {"origin", {{"app", "simplicial"}}}}}}
                          .dump(),
                      {{"root", ""}});
  const std::string write = "write/" + a["id"].get<std::string>();
  auto source = [&](std::map<std::string, std::string> query) {
    query["root"] = "spool:simplicial";
    return query;
  };
  const json sent = w.ok("POST", write + "/source", "arm = 1\n",
                         source({{"path", "flows/arm.psf"}, {"copied", "sources/flow.psf"}, {"role", "flow"}}));
  CHECK(sent["path"] == "flows/arm.psf");
  CHECK(sent["copied"] == "sources/flow.psf");
  CHECK(sent["sha256"] == "sha256:" + pbr::sha256_hex("arm = 1\n"));
  CHECK(sent["bytes"] == 8);
  CHECK(w.refused("POST", write + "/source", "path=", {}, source({{"from", "flows/arm.psf"}})) == 422);
  CHECK(w.refused("POST", write + "/source", "below sources/", "x", source({{"path", "a"}, {"copied", "tables/a"}})) == 422);
  w.ok("POST", write + "/results/parameters",
       R"({"rows":[{"kind":"variable","name":"k","value":2},{"kind":"prop","name":"m","value":1},{"kind":"parameter","name":"gain","value":3}]})",
       kept);
  w.ok("POST", write + "/finish", {}, kept);
  w.ok("POST", "subset",
       R"({"app":"simplicial","source":{"spool":"simplicial","run":"run.pbr"},"to":{"path":"few.pbr"},"drop_parameters":["variable","prop"]})");
  const json rows = w.ok("GET", "results/records", {}, {{"path", "few.pbr"}, {"part", "parameters.csv"}})["rows"];
  REQUIRE(rows.size() == 1);
  CHECK(rows[0]["name"] == "gain");
  CHECK(w.ok("GET", "sources", {}, {{"path", "few.pbr"}})["sources"][0]["path"] == "flows/arm.psf");
}

TEST_CASE("pbr service: the spool is in the Paperboat home", "[pbr-service]") {
  TempDir home;
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer a = over_http(helper.socket, {.method = "POST",
                                             .route = "write",
                                             .headers = {{"Paperboat-Pbr", "0"}},
                                             .body = ojson{{"kind", "results"},
                                                           {"spool", "simplicial"},
                                                           {"keep", 3},
                                                           {"path", "run.pbr"},
                                                           {"manifest", {{"origin", {{"app", "simplicial"}}}}}}
                                                         .dump()});
  INFO(a.body);
  REQUIRE(a.status == 200);
  CHECK(fs::exists(home.path / "cache/pbr/spool/simplicial/.run.pbr.writing"));
}

// ---- finding them (api.md 2.7) ----

TEST_CASE("pbr service: find lists a folder's files by what their heads say", "[pbr-service]") {
  Writing w;
  auto made = [&](const std::string& path, const std::string& created, const std::string& app, const std::string& source) {
    finished(w, path, created, {{"app", app}}, source);
  };
  made("runs/old.pbr", "2026-12-01T10:00:00Z", "simplicial", "flows/a.psf");
  made("runs/new.pbr", "2026-12-03T10:00:00Z", "articula", "flows/b.psf");
  made("runs/deep/mid.pbr", "2026-12-02T10:00:00Z", "simplicial", "flows/a.psf");
  made("top.pbr", "2026-12-04T10:00:00Z", "simplicial", {});
  const std::string live = w.start("runs/live.pbr", {{"created", "2026-12-05T10:00:00Z"},
                                                     {"origin", {{"app", "simplicial"}}},
                                                     {"results", ojson::object()}});
  w.table(live);
  // what is not listed: a link, a hidden folder, a file that is none
  fs::create_symlink(w.root.path / "top.pbr", w.root.path / "runs/link.pbr");
  fs::create_directory_symlink(w.root.path / "runs/deep", w.root.path / "runs/again");
  fs::create_directory(w.root.path / ".paperboat");
  fs::copy_file(w.root.path / "top.pbr", w.root.path / ".paperboat/hidden.pbr");
  std::ofstream(w.root.path / "runs/broken.pbr") << "not a zip";

  auto find = [&](const std::map<std::string, std::string>& query) {
    std::vector<std::string> paths;
    const json found = w.ok("GET", "find", {}, query);
    for (const auto& f : found["files"]) paths.push_back(f["path"]);
    return paths;
  };
  using Paths = std::vector<std::string>;
  CHECK(find({}) == Paths{"top.pbr"});
  CHECK(find({{"dir", "runs"}}) == Paths{"runs/live.pbr", "runs/new.pbr", "runs/old.pbr"});
  CHECK(find({{"dir", "runs/"}, {"deep", "true"}}) ==
        Paths{"runs/live.pbr", "runs/new.pbr", "runs/deep/mid.pbr", "runs/old.pbr"});
  CHECK(find({{"deep", "true"}, {"app", "articula"}}) == Paths{"runs/new.pbr"});
  CHECK(find({{"deep", "true"}, {"source", "flows/a.psf"}}) == Paths{"runs/deep/mid.pbr", "runs/old.pbr"});
  CHECK(find({{"deep", "true"}, {"since", "2026-12-02T10:00:00Z"}, {"until", "2026-12-04T10:00:00Z"}}) ==
        Paths{"top.pbr", "runs/new.pbr", "runs/deep/mid.pbr"});
  CHECK(find({{"deep", "true"}, {"state", "writing"}}) == Paths{"runs/live.pbr"});
  CHECK(find({{"deep", "true"}, {"kind", "plot"}}).empty());
  // another root over the same files names each from its own folder, though a head is read once for both
  CHECK(find({{"root", w.service.add_root(w.root.path / "runs")}}) == Paths{"live.pbr", "new.pbr", "old.pbr"});

  // what changed is read again, whoever changed it
  w.ok("PATCH", "file", R"({"app":"articula","title":"Renamed"})", {{"path", "runs/new.pbr"}});
  CHECK(find({{"dir", "runs"}, {"edited", "false"}}) == Paths{"runs/live.pbr", "runs/new.pbr", "runs/old.pbr"});
  CHECK(w.ok("GET", "find", {}, {{"dir", "runs"}})["files"][1]["title"] == "Renamed");
  fs::copy_file(w.root.path / "top.pbr", w.root.path / "runs/old.pbr", fs::copy_options::overwrite_existing);
  CHECK(find({{"dir", "runs"}, {"since", "2026-12-04T00:00:00Z"}, {"state", "complete"}}) == Paths{"runs/old.pbr"});
  w.service.expire(pbrd::AwakeClock::now() + 11min);
  CHECK(find({{"dir", "runs"}, {"state", "stopped"}}) == Paths{"runs/live.pbr"});

  CHECK(w.refused("GET", "find", "no file", {}, {{"dir", "nowhere"}}) == 404);
  CHECK(w.refused("GET", "find", "hidden", {}, {{"dir", ".paperboat"}}) == 400);
  CHECK(w.refused("GET", "find", "symbolic link", {}, {{"dir", "runs/again"}}) == 400);
  CHECK(w.refused("GET", "find", "true or false", {}, {{"deep", "yes"}}) == 422);
  CHECK(w.refused("GET", "find", "is a time", {}, {{"since", "yesterday"}}) == 422);
  // an app's kept runs, none yet
  CHECK(w.ok("GET", "find", {}, {{"root", "spool:articula"}})["files"].empty());
}

// ---- watching them (api.md 4) ----

namespace {

// A reader of events that does the next thing as each event it waits for arrives, all on one thread. The first step is
// the stream saying it watches. A stream gone quiet (ten seconds) or an event out of turn ends it.
struct Script {
  struct Step {
    std::string event, path;
    std::function<void(const json&)> then;
  };
  std::vector<Step> steps;
  std::size_t at = 0;
  std::string buffer = {}, stopped = {};

  bool feed(std::string_view chunk) {
    buffer += chunk;
    for (auto end = buffer.find("\n\n"); end != std::string::npos && at < steps.size(); end = buffer.find("\n\n")) {
      const std::string block = buffer.substr(0, end);
      buffer.erase(0, end + 2);
      std::string name = "watching";
      json data = {{"path", ""}};
      if (block != ": watching") {
        const auto line = block.find("\ndata: ");
        if (!block.starts_with("event: ") || line == std::string::npos) return stop("waiting, heard " + block);
        name = block.substr(7, line - 7);
        data = json::parse(block.substr(line + 7));
      }
      if (name != steps[at].event || data["path"] != steps[at].path) return stop("out of turn: " + block);
      steps[at++].then(data);
    }
    return at < steps.size();
  }
  bool stop(std::string why) {
    stopped = std::move(why);
    return false;
  }
  void check() const {
    INFO(stopped);
    CHECK(at == steps.size());
  }
};

void follow(Writing& w, Script& script, std::map<std::string, std::string> query) {
  query.try_emplace("root", w.rid);
  const pbrd::Response r = w.service.handle({.method = "GET", .route = "events", .query = query});
  REQUIRE(r.status == 200);
  REQUIRE(r.stream);
  r.stream([&](std::string_view s) { return script.feed(s); });
  script.check();
}

}  // namespace

TEST_CASE("pbr service: a folder's watcher hears what becomes of its files", "[pbr-service]") {
  Writing w;
  fs::create_directory(w.root.path / "runs");
  fs::create_directory(w.root.path / "flows");
  std::ofstream(w.root.path / "flows/a.psf") << "one";
  const ojson manifest = {
      {"origin", {{"app", "simplicial"}}},
      {"results", ojson::object()},
      {"source", ojson::array({{{"path", "flows/a.psf"}, {"role", "flow"}, {"sha256", pbr::sha256_hex("one")}, {"bytes", 3}}})}};
  std::string id;
  auto starting = [&](const std::string& path) {
    id = w.start(path, manifest);
    w.table(id);
  };
  auto quiet = [](const json&) {};
  Script script{{
      {"watching", "", [&](const json&) { starting("runs/live.pbr"); }},
      {"pbr.writing", "runs/live.pbr",
       [&](const json& e) {
         CHECK(e["root"] == w.rid);
         CHECK(e["kind"] == "results");
         w.rows(id, "0,0\n1,1\n");
       }},
      {"pbr.grew", "runs/live.pbr",
       [&](const json& e) {
         CHECK(e["tables"] == json::parse(R"([{"id":"main","rows":2,"t":1.0}])"));
         w.rows(id, "2,4\n");
       }},
      {"pbr.grew", "runs/live.pbr",
       [&](const json& e) {
         CHECK(e["tables"][0]["rows"] == 3);
         CHECK(e["tables"][0]["t"] == 2.0);
         w.ok("POST", "write/" + id + "/finish");
       }},
      {"pbr.finished", "runs/live.pbr",
       [&](const json&) { w.ok("PATCH", "file", R"({"app":"a","title":"T"})", {{"path", "runs/live.pbr"}}); }},
      {"pbr.edited", "runs/live.pbr",
       [&](const json& e) {
         CHECK(e["n"] == 1);
         CHECK(e["mark"]["what"] == "meta");
         std::ofstream(w.root.path / "flows/a.psf") << "two, changed";
       }},
      {"pbr.stale", "runs/live.pbr", [&](const json&) { std::ofstream(w.root.path / "flows/a.psf") << "one"; }},
      // what another program does is heard too
      {"pbr.current", "runs/live.pbr",
       [&](const json&) { fs::copy_file(w.root.path / "runs/live.pbr", w.root.path / "runs/copy.pbr"); }},
      {"pbr.finished", "runs/copy.pbr", [&](const json&) { fs::remove(w.root.path / "runs/copy.pbr"); }},
      {"pbr.removed", "runs/copy.pbr",
       [&](const json& e) {
         CHECK(e["reason"] == "user");
         CHECK(e["kind"] == "results");
         starting("runs/left.pbr");
       }},
      {"pbr.writing", "runs/left.pbr",
       [&](const json&) { w.service.expire(pbrd::AwakeClock::now() + 11min); }},
      {"pbr.stopped", "runs/left.pbr", quiet},
  }};
  follow(w, script, {{"dir", "runs"}});

  CHECK(w.refused("GET", "events", "or a file", {}, {{"dir", "runs"}, {"path", "runs/live.pbr"}}) == 422);
  CHECK(w.refused("GET", "events", "no file", {}, {{"dir", "none"}}) == 404);
  CHECK(w.refused("GET", "events", "hidden", {}, {{"dir", ".paperboat"}}) == 400);
}

TEST_CASE("pbr service: one file is watched by its path, and retention says why a run went", "[pbr-service]") {
  Writing w;
  std::string id;
  Script one{{
      {"watching", "", [&](const json&) { finished(w, "x.pbr", second(1), {{"app", "a"}}); }},
      // a run this small is written and finished between two looks
      {"pbr.finished", "x.pbr", [](const json&) {}},
  }};
  follow(w, one, {{"path", "x.pbr"}});

  auto start = [&](const std::string& path, int n) {
    const ojson body = {{"kind", "results"},
                        {"spool", "a"},
                        {"keep", 1},
                        {"path", path},
                        {"manifest", {{"created", second(n)}, {"origin", {{"app", "a"}}}, {"results", ojson::object()}}}};
    id = w.ok("POST", "write", body.dump(), {{"root", ""}})["id"];
    w.ok("POST", "write/" + id + "/results/table",
         R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", {{"root", "spool:a"}});
  };
  auto finish = [&](const json&) { w.ok("POST", "write/" + id + "/finish", {}, {{"root", "spool:a"}}); };
  Script spool{{
      {"watching", "", [&](const json&) { start("a.pbr", 1); }},
      {"pbr.writing", "a.pbr", finish},
      {"pbr.finished", "a.pbr", [&](const json&) { start("b.pbr", 2); }},
      {"pbr.writing", "b.pbr", finish},
      {"pbr.removed", "a.pbr", [](const json& e) { CHECK(e["reason"] == "retention"); }},
      {"pbr.finished", "b.pbr", [](const json&) {}},
  }};
  follow(w, spool, {{"root", "spool:a"}});
}

TEST_CASE("pbr service: a live run is followed over pbr.sock", "[pbr-service]") {
  TempDir root;
  fs::create_directory(root.path / "runs");
  Helper helper;
  auto call = [&](const std::string& route, const std::string& body, std::map<std::string, std::string> query,
                  const std::string& type = "application/json") {
    const Answer a = over_http(helper.socket, {.method = "POST",
                                               .route = route,
                                               .query = std::move(query),
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = body,
                                               .type = type});
    CHECK(a.status == 200);
    return json::parse(a.body);
  };
  const std::string rid = call("roots", json{{"dir", root.path.string()}, {"write", true}}.dump(), {})["root"];
  std::string id;
  auto rows = [&](const std::string& csv) {
    call("write/" + id + "/results/rows", csv, {{"root", rid}, {"table", "main"}}, "text/csv");
  };
  Script script{{
      {"watching", "",
       [&](const json&) {
         id = call("write", ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "runs/r.pbr"}}.dump(),
                   {{"root", rid}})["id"];
         call("write/" + id + "/results/table",
              R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", {{"root", rid}});
       }},
      {"pbr.writing", "runs/r.pbr", [&](const json&) { rows("0,0\n"); }},
      {"pbr.grew", "runs/r.pbr",
       [&](const json& e) {
         CHECK(e["tables"][0]["rows"] == 1);
         rows("0.5,1\n");
       }},
      {"pbr.grew", "runs/r.pbr",
       [&](const json& e) {
         CHECK(e["tables"][0]["t"] == 0.5);
         call("write/" + id + "/finish", {}, {{"root", rid}});
       }},
      {"pbr.finished", "runs/r.pbr", [](const json&) {}},
  }};
  httplib::Client http(helper.socket.string());
  http.set_address_family(AF_UNIX);
  http.set_read_timeout(60s);
  (void)http.Get("/pbr/0/events?root=" + rid + "&dir=runs",
                 [&](const char* data, std::size_t n) { return script.feed({data, n}); });
  script.check();
}

TEST_CASE("pbr service: paperboatd's subscribers hear of what the service writes", "[pbr-service]") {
  TempDir root;
  Daemon daemon;
  daemon.wait_serving();
  paperboat::ControlClient control(daemon.sock, false);
  control.timeout(10000);
  control.call("subscribe");
  auto call = [&](const std::string& method, const std::string& route, const std::string& body,
                  std::map<std::string, std::string> query, const std::string& type = "application/json") {
    const Answer a = over_http(daemon.pbr_sock, {.method = method,
                                                 .route = route,
                                                 .query = std::move(query),
                                                 .headers = {{"Paperboat-Pbr", "0"}},
                                                 .body = body,
                                                 .type = type});
    INFO(a.body);
    CHECK(a.status == 200);
    return json::parse(a.body);
  };
  const std::string rid = call("POST", "roots", json{{"dir", root.path.string()}, {"write", true}}.dump(), {})["root"];
  std::string id, in = rid;
  auto start = [&](const std::string& path, const std::string& created, const std::string& spool = {}) {
    ojson body = {{"kind", "results"},
                  {"path", path},
                  {"manifest", {{"created", created}, {"origin", {{"app", "a"}}}, {"results", ojson::object()}}}};
    if (!spool.empty()) body["spool"] = spool, body["keep"] = 1;
    const json a = call("POST", "write", body.dump(), {{"root", spool.empty() ? rid : ""}});
    id = a["id"], in = a["root"];
    call("POST", "write/" + id + "/results/table",
         R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", {{"root", in}});
  };
  auto finish = [&](const json&) { call("POST", "write/" + id + "/finish", {}, {{"root", in}}); };
  Script script{{
      {"watching", "", [&](const json&) { start("r.pbr", second(1)); }},
      {"pbr.writing", "r.pbr",
       [&](const json& e) {
         CHECK(e["root"] == rid);
         call("POST", "write/" + id + "/results/rows", "0,1\n", {{"root", rid}, {"table", "main"}}, "text/csv");
       }},
      {"pbr.grew", "r.pbr",
       [&](const json& e) {
         CHECK(e["tables"][0]["rows"] == 1);
         finish(e);
       }},
      {"pbr.finished", "r.pbr",
       [&](const json&) { call("PATCH", "file", R"({"app":"a","title":"T"})", {{"root", rid}, {"path", "r.pbr"}}); }},
      {"pbr.edited", "r.pbr",
       [&](const json& e) {
         CHECK(e["n"] == 1);
         call("POST", "subset", R"({"app":"a","source":{"path":"r.pbr"},"to":{"path":"s.pbr"}})", {{"root", rid}});
       }},
      {"pbr.finished", "s.pbr", [&](const json&) { start("k.pbr", second(2), "a"); }},
      {"pbr.writing", "k.pbr", finish},
      {"pbr.finished", "k.pbr", [&](const json&) { start("l.pbr", second(3), "a"); }},
      {"pbr.writing", "l.pbr", finish},
      {"pbr.finished", "l.pbr", [](const json&) {}},
  }};
  // the old run goes once the new one is in place: its event may be told on either side of the new one's
  int retired = 0;
  control.on_event = [&](const json& e) {
    const std::string name = e.value("event", std::string());
    if (!name.starts_with("pbr.")) return true;
    if (name == "pbr.removed") {
      CHECK(e["path"] == "k.pbr");
      CHECK(e["reason"] == "retention");
      ++retired;
    } else {
      (void)script.feed("event: " + name + "\ndata: " + e.dump() + "\n\n");
    }
    return script.stopped.empty() && (script.at < script.steps.size() || retired == 0);
  };
  (void)script.feed(": watching\n\n");
  control.listen();
  script.check();
  CHECK(retired == 1);
}

// ---- the wall round the process (api.md 6) ----

#ifdef __linux__
TEST_CASE("pbr service: the wall itself refuses what its folders leave out", "[pbr-service]") {
  if (paperboat::ReadOnlyProject::mechanism() != "Landlock") SKIP("no Landlock here");
  TempDir in, out;
  std::ofstream(out.path / "secret") << "x";
  std::ofstream(in.path / "a") << "x";
  fs::create_directory(in.path / "sub");
  const pid_t child = ::fork();
  REQUIRE(child >= 0);
  if (child == 0) {  // confined for good: a process of its own, which answers by how it ends
    if (!paperboat::confine_self({in.path}, {"/usr", "/etc", "/lib", "/lib64"})) ::_exit(10);
    if (::open((out.path / "secret").c_str(), O_RDONLY) >= 0 || errno != EACCES) ::_exit(11);
    if (::open((out.path / "new").c_str(), O_WRONLY | O_CREAT, 0600) >= 0) ::_exit(12);
    if (::rename((in.path / "a").c_str(), (in.path / "sub/a").c_str()) != 0) ::_exit(13);
    if (::open((in.path / "new").c_str(), O_WRONLY | O_CREAT, 0600) < 0) ::_exit(14);
    ::_exit(0);
  }
  int status = 0;
  REQUIRE(::waitpid(child, &status, 0) == child);
  REQUIRE(WIFEXITED(status));
  CHECK(WEXITSTATUS(status) == 0);
}

TEST_CASE("pbr service: it reaches a known hub anywhere, and names a folder it may not", "[pbr-service]") {
  if (paperboat::ReadOnlyProject::mechanism() != "Landlock") SKIP("no Landlock here");
  // two folders in none of the places it reaches by name
  struct Outside {
    std::string path = "/var/tmp/paperboat-pbr-XXXXXX";
    Outside() { REQUIRE(::mkdtemp(path.data())); }
    ~Outside() {
      std::error_code ec;
      fs::remove_all(path, ec);
    }
  } hub, other;
  TempDir home, user;
  const std::string list = "[[hub]]\nid = \"hexample\"\npath = \"" + hub.path + "\"\nplace = \"local\"\n";
  std::ofstream(home.path / "hubs.toml") << list;
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}, {"HOME", user.path.string()}});
  auto call = [&](const std::string& route, const std::string& body, std::map<std::string, std::string> query = {},
                  const std::string& type = "application/json") {
    return over_http(helper.socket, {.method = "POST",
                                     .route = route,
                                     .query = std::move(query),
                                     .headers = {{"Paperboat-Pbr", "0"}},
                                     .body = body,
                                     .type = type});
  };
  auto root = [&](const std::string& dir, bool write) {
    return call("roots", json{{"dir", dir}, {"write", write}}.dump());
  };

  const Answer known = root(hub.path, true);
  INFO(known.body);
  REQUIRE(known.status == 200);
  const std::string rid = json::parse(known.body)["root"];
  const Answer started = call(
      "write", ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "runs/r.pbr"}}.dump(), {{"root", rid}});
  INFO(started.body);
  REQUIRE(started.status == 200);
  const std::string id = json::parse(started.body)["id"];
  CHECK(call("write/" + id + "/results/table",
             R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", {{"root", rid}})
            .status == 200);
  CHECK(call("write/" + id + "/results/rows", "0,1\n", {{"root", rid}, {"table", "main"}}, "text/csv").status == 200);
  CHECK(call("write/" + id + "/finish", {}, {{"root", rid}}).status == 200);
  CHECK(fs::is_regular_file(fs::path(hub.path) / "runs/r.pbr"));

  for (const bool write : {true, false}) {
    const Answer refused = root(other.path, write);
    INFO(refused.body);
    CHECK(refused.status == 403);
    CHECK(refused.body.find(other.path + (write ? ": the results service may not write there"
                                                : ": the results service may not read there")) != std::string::npos);
  }
  CHECK(slurp(home.path / "hubs.toml") == list);
}
#endif

TEST_CASE("pbr service: paperboat pbr edit and find change and list as the routes do, alone and through paperboatd",
          "[pbr-service]") {
  TempDir dir;
  const fs::path hub = dir.path / "hub";
  const fs::path file = file_of(hub / "runs", "a.pbr", {{"tables/main.csv", "t,x\n0,1\n1,2\n"}});
  spit(hub / ".paperboat/hub.toml", "[hub]\nname = \"Lab\"\n");
  fs::copy(file, hub / ".paperboat/kept.pbr");
  spit(hub / "ops.json", R"([{"op":"set_signal","signal":"x","unit":"rad"}])");
  spit(hub / "bad.json", R"([{"op":"bend"}])");
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_HOME", (dir.path / "home").string()},
                                                                {"PAPERBOAT_RUNTIME_DIR", (dir.path / "run").string()},
                                                                {"PAPERBOAT_BACKENDS", "native"}};
  auto cli = [&](std::vector<std::string> args, const fs::path& from) {
    args.insert(args.begin(), (kBin / "paperboat").string());
    return paperboat::ProcessRunner::run_sync(args, from, env, 60s);
  };
  pbrd::Service s("test");
  const std::string id = s.add_root(hub);
  auto route = [&](const std::string& r, std::map<std::string, std::string> query) {
    query["root"] = id;
    return json::parse(in_process(s, {.route = r, .query = query}).body);
  };
  auto title = [&] { return route("head", {{"path", "runs/a.pbr"}}).value("title", std::string()); };

  auto both = [&] {
    auto r = cli({"pbr", "edit", "runs/a.pbr", "--title", "First run", "--note", "named", "--json"}, hub);
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    json j = json::parse(r.stdout_text);
    CHECK(j["edit"] == 1);
    CHECK(j["mark"]["app"] == "paperboat");
    CHECK(j["mark"]["note"] == "named");
    CHECK(title() == "First run");
    r = cli({"pbr", "edit", "runs/a.pbr", "--ops", "ops.json"}, hub);
    INFO(r.stderr_text);
    CHECK(r.exit_code == 0);
    CHECK(r.stdout_text.find("runs/a.pbr: edit 2 (data)") != std::string::npos);
    CHECK(route("results/signals", {{"path", "runs/a.pbr"}})["signals"][0]["unit"] == "rad");
    r = cli({"pbr", "find", "--deep", "--edited", "--app", "simplicial"}, hub);
    CHECK(r.stdout_text.find("runs/a.pbr") != std::string::npos);
    CHECK(r.stdout_text.find("complete, edited") != std::string::npos);
    CHECK(cli({"pbr", "edit", "runs/a.pbr", "--undo"}, hub).exit_code == 0);  // the newest
    CHECK(route("results/signals", {{"path", "runs/a.pbr"}})["signals"][0]["unit"] != "rad");
    CHECK(cli({"pbr", "edit", "runs/a.pbr", "--undo", "1"}, hub).exit_code == 0);
    CHECK(title().empty());

    r = cli({"pbr", "find", "runs", "--json"}, hub);
    REQUIRE(r.exit_code == 0);
    CHECK(json::parse(r.stdout_text) == route("find", {{"dir", "runs"}}));
    r = cli({"pbr", "find", "--app", "malachite", "--deep"}, hub);
    CHECK(r.stdout_text == "no .pbr files\n");
    fs::create_directories(dir.path / "elsewhere");
    r = cli({"pbr", "find", "../hub/runs"}, dir.path / "elsewhere");  // a folder that is not beneath this one
    CHECK(r.stdout_text.find("../hub/runs/a.pbr") != std::string::npos);

    r = cli({"pbr", "edit", "runs/a.pbr", "--ops", "bad.json"}, hub);
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("there is no op \"bend\"") != std::string::npos);
    r = cli({"pbr", "edit", "runs/a.pbr", "--undo", "40"}, hub);
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("no edit 40") != std::string::npos);
    const std::string kept = slurp(hub / ".paperboat/kept.pbr");
    r = cli({"pbr", "edit", ".paperboat/kept.pbr", "--title", "x"}, hub);
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find(".paperboat/") != std::string::npos);
    CHECK(slurp(hub / ".paperboat/kept.pbr") == kept);
    for (const std::vector<std::string>& wrong : std::vector<std::vector<std::string>>{
             {"pbr", "edit", "runs/a.pbr"},
             {"pbr", "edit", "runs/a.pbr", "--title"},
             {"pbr", "edit", "runs/a.pbr", "--title", "x", "--undo"},
             {"pbr", "edit"},
             {"pbr", "find", "runs", "more"}})
      CHECK(cli(wrong, hub).exit_code == 2);
  };
  SECTION("alone: no paperboatd") { both(); }
  SECTION("through paperboatd's service") {
    fs::create_directories(dir.path / "run");
    const int pid = paperboat::ProcessRunner::run_detached(
        {(kBin / "paperboatd").string(), "--state", (dir.path / "state").string(), "--idle-exit", "0"}, {}, env,
        dir.path / "daemon.log");
    REQUIRE(pid > 0);
    for (int i = 0; i < 100 && !fs::exists(dir.path / "run/pbr.sock"); ++i) std::this_thread::sleep_for(100ms);
    CHECK(fs::exists(dir.path / "run/pbr.sock"));
    both();
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
  }
}

TEST_CASE("pbr service: paperboat pbr writes in no hub's .paperboat/, but below another folder of that name",
          "[pbr-service]") {
  TempDir dir;
  const fs::path hub = dir.path / "hub", home = dir.path / ".paperboat" / "home";
  spit(hub / ".paperboat/hub.toml", "[hub]\nname = \"Lab\"\n");
  fs::create_directories(hub / ".paperboat/runs");
  fs::create_directories(home / "cache");
  fs::create_directory_symlink(hub / ".paperboat/runs", dir.path / "linked");
  const std::string csv = "t (s),x\n0,1\n1,2\n";
  spit(dir.path / "step.csv", csv);
  auto cli = [&](const std::vector<std::string>& args) {
    std::vector<std::string> all = {(kBin / "paperboat").string(), "pbr"};
    all.insert(all.end(), args.begin(), args.end());
    return paperboat::ProcessRunner::run_sync(all, dir.path,
                                              {{"PAPERBOAT_HOME", home.string()},
                                               {"PAPERBOAT_RUNTIME_DIR", (dir.path / "run").string()},
                                               {"PAPERBOAT_BACKENDS", "native"}},
                                              60s);
  };
  // as an app works in Paperboat's home, wherever that is
  const fs::path kept = home / "cache/step.pbr";
  auto r = cli({"convert", "step.csv", "--out", kept.string()});
  INFO(r.stderr_text);
  REQUIRE(r.exit_code == 0);
  r = cli({"export", kept.string(), "--out", (home / "cache/again.csv").string()});
  INFO(r.stderr_text);
  CHECK(r.exit_code == 0);
  CHECK(slurp(home / "cache/again.csv") == csv);
  CHECK(cli({"edit", kept.string(), "--title", "Step"}).exit_code == 0);

  for (const fs::path& into : {hub / ".paperboat/runs", dir.path / "linked"}) {
    INFO(into.string());
    r = cli({"convert", "step.csv", "--out", (into / "step.pbr").string()});
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("is in .paperboat/, where nothing is changed by hand") != std::string::npos);
    CHECK(cli({"export", kept.string(), "--out", (into / "step.csv").string()}).exit_code == 1);
  }
  CHECK(fs::is_empty(hub / ".paperboat/runs"));
}

TEST_CASE("pbr service: paperboat pbr convert and export, alone and through paperboatd", "[pbr-service]") {
  TempDir dir;
  const fs::path hub = dir.path / "hub";
  spit(hub / ".paperboat/hub.toml", "[hub]\nname = \"Lab\"\n");
  const std::string csv = "t (s),motor.w (rad/s),u\n0,0,1\n0.5,1.5,2\n1,2.5,3\n";
  spit(hub / "in/step.csv", csv);
  fs::create_directories(hub / "build");
  fs::copy_file(fs::path(PBR_IMPORT) / "om_res.mat", hub / "build/motor_res.mat");
  fs::copy_file(fs::path(PBR_IMPORT) / "motor_init.xml", hub / "build/motor_init.xml");
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_HOME", (dir.path / "home").string()},
                                                                {"PAPERBOAT_RUNTIME_DIR", (dir.path / "run").string()},
                                                                {"PAPERBOAT_BACKENDS", "native"}};
  auto cli = [&](std::vector<std::string> args) {
    args.insert(args.begin(), (kBin / "paperboat").string());
    return paperboat::ProcessRunner::run_sync(args, hub, env, 60s);
  };

  auto both = [&] {
    auto r = cli({"pbr", "convert", "in/step.csv"});
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    CHECK(pbr::Results::open(hub / "in/step.pbr").manifest().at("title").as_string() == "step");
    r = cli({"pbr", "convert", "in/step.csv"});  // never over a file unasked
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("--out") != std::string::npos);
    r = cli({"pbr", "convert", "build/motor_res.mat", "--init", "build/motor_init.xml", "--out", "runs/motor.pbr", "--title", "Motor"});
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    CHECK(pbr::Results::open(hub / "runs/motor.pbr").table("changes"));

    r = cli({"pbr", "export", "in/step.pbr"});
    INFO(r.stderr_text);
    CHECK(r.stdout_text == csv);
    r = cli({"pbr", "export", "in/step.pbr", "--signals", "u", "--from", "0.5", "--out", "u.csv"});
    CHECK(r.exit_code == 0);
    CHECK(slurp(hub / "u.csv") == "t (s),u\n0.5,2\n1,3\n");
    CHECK(cli({"pbr", "export", "in/step.pbr", "--out", "step.mat"}).exit_code == 0);
    CHECK(slurp(hub / "step.mat").starts_with("MATLAB 5.0 MAT-file"));
    CHECK(cli({"pbr", "export", "in/step.pbr", "--as", "pbr", "--from", "0", "--to", "0.5", "--out", "part.pbr"}).exit_code == 0);
    CHECK(pbr::Results::open(hub / "part.pbr").series("u").t == std::vector<double>{0, 0.5});

    r = cli({"pbr", "export", "in/step.pbr", "--as", "mat"});
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("--out") != std::string::npos);
    r = cli({"pbr", "export", "in/step.pbr", "--signals", "none"});
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("no signal none") != std::string::npos);
    CHECK(cli({"pbr", "export", "in/step.pbr", "--out", ".paperboat/x.csv"}).exit_code == 1);
    CHECK_FALSE(fs::exists(hub / ".paperboat/x.csv"));
    CHECK(cli({"pbr", "export", "in/step.pbr", "--signals", "none", "--out", "none.csv"}).exit_code == 1);
    CHECK_FALSE(fs::exists(hub / "none.csv"));
    for (const auto& entry : fs::directory_iterator(hub)) CHECK(entry.path().extension() != ".export");
    for (const std::vector<std::string>& wrong : std::vector<std::vector<std::string>>{
             {"pbr", "export"}, {"pbr", "export", "in/step.pbr", "--out"}, {"pbr", "convert"}})
      CHECK(cli(wrong).exit_code == 2);

    // --signals takes the ids as they are, and the CLI writes each as the route's list has it. A lone x[3,1] is x(3,1)
    spit(hub / "in/odd.csv", "t (s),\"x[3,1]\",50%,\"R[1,1]\",\"R[1,2]\"\n0,1,2,3,4\n1,5,6,7,8\n");
    r = cli({"pbr", "convert", "in/odd.csv"});
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    r = cli({"pbr", "export", "in/odd.pbr", "--signals", "x(3,1),50%,R[1,2]"});
    INFO(r.stderr_text);
    CHECK(r.stdout_text == "t (s),\"x[3,1]\",50%,\"R[1,2]\"\n0,1,2,4\n1,5,6,8\n");
    // a CSV the service can't open by a name, in a hidden folder, is sent as it is; a link to one is followed here
    spit(hub / "in/.cache/step.csv", csv);
    r = cli({"pbr", "convert", "in/.cache/step.csv", "--out", "runs/hidden.pbr"});
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    const auto u = pbr::Results::open(hub / "runs/hidden.pbr").series("u");
    CHECK(u.t == std::vector<double>{0, 0.5, 1});
    CHECK(u.value.back().at(0) == pbr::Datum(3.0));
    if (!fs::exists(hub / "in/link.csv")) fs::create_symlink("step.csv", hub / "in/link.csv");
    r = cli({"pbr", "convert", "in/link.csv"});
    INFO(r.stderr_text);
    REQUIRE(r.exit_code == 0);
    CHECK(pbr::Results::open(hub / "in/link.pbr").manifest().at("title").as_string() == "link");
    for (const fs::path& made : {hub / "in/step.pbr", hub / "u.csv", hub / "step.mat", hub / "part.pbr", hub / "runs/motor.pbr", hub / "in/odd.pbr", hub / "runs/hidden.pbr", hub / "in/link.pbr"})
      fs::remove(made);
  };
  const fs::path pbr_sock = dir.path / "run/pbr.sock";
  auto start = [&] {
    fs::create_directories(dir.path / "run");
    const int pid = paperboat::ProcessRunner::run_detached(
        {(kBin / "paperboatd").string(), "--state", (dir.path / "state").string(), "--idle-exit", "0"}, {}, env,
        dir.path / "daemon.log");
    REQUIRE(pid > 0);
    for (int i = 0; i < 100 && !fs::exists(pbr_sock); ++i) std::this_thread::sleep_for(100ms);
    CHECK(fs::exists(pbr_sock));
    return pid;
  };
  auto stop = [](int pid) {
    ::kill(pid, SIGTERM);
    ::waitpid(pid, nullptr, 0);
  };
  SECTION("alone: no paperboatd") { both(); }
  SECTION("through paperboatd's service") {
    const int pid = start();
    both();
    stop(pid);
  }
  // The service is given a CSV by its name and reads it in blocks, so one past what a request's body may be is taken
  // (#1102). This one takes no room on the disk: two rows, and then a hole.
  SECTION("a CSV over the upload limit is read where it is") {
    const fs::path big = hub / "in/big.csv";
    spit(big, "t (s),x\n0,1\n1,2\n");
    fs::resize_file(big, pbrd::Limits{}.upload_bytes + 1);
    const int pid = start();
    const auto r = cli({"pbr", "convert", "in/big.csv"});
    INFO(r.stderr_text);
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("a row of more than") != std::string::npos);  // the reader's, of the hole
    CHECK_FALSE(fs::exists(hub / "in/big.pbr"));
    stop(pid);
  }
  // what the service itself never sends, from a stand-in on its socket
  SECTION("an export that does not arrive whole leaves nothing") {
    const int pid = start();
    fs::remove(pbr_sock);
    httplib::Server stand_in;
    stand_in.set_address_family(AF_UNIX);
    stand_in.Post("/pbr/0/roots", [](const httplib::Request&, httplib::Response& res) {
      res.set_content(R"({"root":"r"})", "application/json");
    });
    stand_in.Delete("/pbr/0/roots/r", [](const httplib::Request&, httplib::Response&) {});
    stand_in.Get("/pbr/0/export", [](const httplib::Request& req, httplib::Response& res) {
      const std::string how = req.get_param_value("signals");
      res.set_header("Trailer", "Paperboat-Hash");
      res.set_chunked_content_provider("text/csv", [how](std::size_t, httplib::DataSink& sink) {
        sink.write("t (s),u\n", 8);
        if (how == "cut") return false;
        if (how == "unhashed") sink.done();
        else sink.done_with_trailer({{"Paperboat-Hash", "sha256:" + pbr::sha256_hex(how == "whole" ? "t (s),u\n" : "")}});
        return true;
      });
    });
    REQUIRE(stand_in.bind_to_port(pbr_sock.string(), 80));
    std::thread serving([&] { stand_in.listen_after_bind(); });
    spit(hub / "in/step.pbr", "");
    for (const std::string how : {"cut", "unhashed", "wrong"}) {
      const auto r = cli({"pbr", "export", "in/step.pbr", "--signals", how, "--out", "u.csv"});
      INFO(how << ": " << r.stderr_text);
      CHECK(r.exit_code == 1);
      CHECK_FALSE(fs::exists(hub / "u.csv"));
      for (const auto& entry : fs::directory_iterator(hub)) CHECK(entry.path().extension() != ".export");
      CHECK(cli({"pbr", "export", "in/step.pbr", "--signals", how}).exit_code == 1);  // to the output too
    }
    CHECK(cli({"pbr", "export", "in/step.pbr", "--signals", "whole", "--out", "u.csv"}).exit_code == 0);
    CHECK(slurp(hub / "u.csv") == "t (s),u\n");
    stand_in.stop();
    serving.join();
    stop(pid);
  }
}

TEST_CASE("pbr service: thin keeps each bucket's first, lowest, highest and last sample", "[pbr-service]") {
  Writing w;
  const std::string id = w.start("r.pbr");
  w.ok("POST", "write/" + id + "/results/table",
       R"({"table":{"id":"main","kind":"variable"},)"
       R"("signals":[{"id":"x"},{"id":"n","type":"i64"},{"id":"on","type":"bool"},{"id":"what","type":"text"}]})");
  // x has a NaN at t = 4 and nothing at t = 5
  w.rows(id, "0,1,0,0,a\n1,5,1,1,a\n2,-2,2,0,a\n3,3,3,0,a\n4,NaN,4,0,a\n5,,5,0,a\n6,9,6,1,a\n7,0,7,0,a\n");
  w.ok("POST", "write/" + id + "/finish");

  // a column's (t, value) pairs, as the cells of its frames
  using Points = std::vector<std::pair<double, std::string>>;
  auto thinned = [&](std::map<std::string, std::string> query) {
    query.insert({{"path", "r.pbr"}, {"table", "main"}});
    const Answer a = w.call("GET", "results/thin", {}, query);
    INFO(a.body);
    REQUIRE(a.status == 200);
    std::map<std::string, Points> out;
    for (const Frame& f : frames(a.body)) {
      const std::string column = f.head["for"];
      Points& points = out[column];
      for (std::size_t r = 0; r < f.head["rows"].get<std::size_t>(); ++r)
        points.emplace_back(std::bit_cast<double>(std::stoull(f.cells.at("t")[r], nullptr, 16)), f.cells.at(column)[r]);
    }
    return out;
  };
  auto x = [](std::initializer_list<std::pair<double, std::optional<double>>> points) {
    Points out;
    for (const auto& [t, v] : points) out.emplace_back(t, v ? bits(*v) : "null");
    return out;
  };
  const double nan = std::numeric_limits<double>::quiet_NaN();

  auto one = thinned({{"buckets", "1"}});
  CHECK(one.size() == 3);  // the text column is not thinned
  CHECK(one["x"] == x({{0, 1}, {2, -2}, {5, std::nullopt}, {6, 9}, {7, 0}}));  // no value at t = 5: the line breaks
  CHECK(one["n"] == Points{{0, "0"}, {7, "7"}});
  CHECK(one["on"] == Points{{0, "false"}, {1, "true"}, {7, "false"}});
  // [0, 3.5) and [3.5, 7]: the NaN is the second's first sample, never its lowest or highest
  CHECK(thinned({{"buckets", "2"}, {"columns", "x"}})["x"] ==
        x({{0, 1}, {1, 5}, {2, -2}, {3, 3}, {4, nan}, {5, std::nullopt}, {6, 9}, {7, 0}}));
  // a sample on an edge is the upper bucket's: [1, 3), [3, 5), [5, 7]
  CHECK(thinned({{"buckets", "3"}, {"columns", "n"}, {"from", "1"}, {"to", "7"}})["n"] ==
        Points{{1, "1"}, {2, "2"}, {3, "3"}, {4, "4"}, {5, "5"}, {7, "7"}});
  CHECK(thinned({{"buckets", "1"}, {"columns", "n"}, {"from", "2"}, {"to", "6"}})["n"] == Points{{2, "2"}, {6, "6"}});
  CHECK(thinned({{"buckets", "8192"}, {"columns", "n"}})["n"].size() == 8);
  CHECK(thinned({{"buckets", "4"}, {"columns", "n"}, {"from", "3"}, {"to", "3"}})["n"] == Points{{3, "3"}});
  // nothing in the range: each column still has its frame
  auto none = thinned({{"buckets", "4"}, {"from", "100"}});
  CHECK(none.size() == 3);
  CHECK(none["x"].empty());

  const std::map<std::string, std::string> main = {{"path", "r.pbr"}, {"table", "main"}};
  auto refused = [&](std::map<std::string, std::string> query, const std::string& says) {
    query.insert(main.begin(), main.end());
    return w.refused("GET", "results/thin", says, {}, query);
  };
  CHECK(refused({}, "buckets") == 422);
  CHECK(refused({{"buckets", "0"}}, "at least 1") == 422);
  CHECK(refused({{"buckets", "8193"}}, "at most 8192") == 413);
  CHECK(refused({{"buckets", "2"}, {"from", "3"}, {"to", "2"}}, "from is after to") == 422);
  CHECK(refused({{"buckets", "2"}, {"to", "Inf"}}, "not a time") == 422);
  CHECK(refused({{"buckets", "2"}, {"columns", "what"}}, "what is text") == 422);
  CHECK(refused({{"buckets", "2"}, {"columns", "none"}}, "no column none") == 404);
}

namespace {

// A table past the cache's threshold: t in steps with each tenth sample twice, x with a NaN and nothing now and then.
std::string large_table(std::size_t rows) {
  std::string csv = "t,x\n";
  for (std::size_t i = 0; i < rows; ++i) {
    const std::size_t step = i - i / 10;  // every tenth row is at its neighbour's t
    csv += std::to_string(step) + ".5,";
    if (i % 997 == 3) csv += "NaN";
    else if (i % 701 != 5) csv += std::to_string(static_cast<long long>((i * 2654435761u) % 100003) - 50000) + ".25";
    csv += "\n";
  }
  return csv;
}

// What thin answers, as each column's (t, value) cells.
std::map<std::string, std::vector<std::pair<std::string, std::string>>> points(const std::string& body) {
  std::map<std::string, std::vector<std::pair<std::string, std::string>>> out;
  for (const Frame& f : frames(body)) {
    const std::string column = f.head["for"];
    for (std::size_t r = 0; r < f.head["rows"].get<std::size_t>(); ++r)
      out[column].emplace_back(f.cells.at("t")[r], f.cells.at(column)[r]);
  }
  return out;
}

}  // namespace

TEST_CASE("pbr service: a large table is thinned from its column cache as its CSV says", "[pbr-service]") {
  TempDir home, root;
  const std::string csv = large_table(400'000);
  REQUIRE(csv.size() > (std::size_t{4} << 20));
  file_of(root.path, "big.pbr", {{"tables/main.csv", csv}});
  file_of(root.path, "lies.pbr", {{"tables/main.csv", csv}}, {}, std::string(64, 'a'));
  std::string falls = csv;
  falls.insert(falls.find('\n', 200) + 1, "0,1\n");  // a t that falls is nothing to search
  file_of(root.path, "falls.pbr", {{"tables/main.csv", falls}});
  const fs::path cache = home.path / "cache/pbr/columns";
  fs::create_directories(cache.parent_path());
  std::ofstream(cache) << "in the way";  // no cache can be made: every answer is read from the CSV
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer reg = over_http(helper.socket, {.method = "POST",
                                               .route = "roots",
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = json{{"dir", root.path.string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  auto thin = [&](const std::string& file, std::map<std::string, std::string> query) {
    query.insert({{"root", id}, {"path", file}, {"table", "main"}});
    const Answer a = over_http(helper.socket, {.route = "results/thin", .query = query});
    INFO(a.body.substr(0, 200));
    REQUIRE(a.status == 200);
    return points(a.body);
  };
  const std::vector<std::map<std::string, std::string>> asked = {
      {{"buckets", "1"}},
      {{"buckets", "7"}},
      {{"buckets", "1000"}},
      {{"buckets", "8192"}},
      {{"buckets", "333"}, {"from", "1234.5"}, {"to", "98765.5"}},
      {{"buckets", "4"}, {"from", "17"}, {"to", "81.5"}},
      {{"buckets", "5"}, {"from", "9.5"}, {"to", "9.5"}},
      {{"buckets", "3"}, {"from", "1e9"}}};
  // at: on a sample, on one of two, between two, on a NaN and on nothing, at the ends and past them
  auto at = [&](const std::string& when, const std::string& side) {
    const Answer a = over_http(helper.socket,
                               {.route = "results/at",
                                .query = {{"root", id}, {"path", "big.pbr"}, {"t", when}, {"side", side}}});
    INFO(a.body);
    REQUIRE(a.status == 200);
    return json::parse(a.body);
  };
  const std::vector<std::string> times = {"-1", "0.5", "3.5", "3.75", "5.5", "5.75", "9.5",
                                          "12", "1402", "360000.5", "360001", "inf"};
  std::vector<std::pair<json, json>> was;
  std::vector<decltype(points(""))> read;
  for (const auto& q : asked) read.push_back(thin("big.pbr", q));
  for (const auto& when : times) was.emplace_back(at(when, "left"), at(when, "right"));
  CHECK(over_http(helper.socket, {.route = "results/at", .query = {{"root", id}, {"path", "big.pbr"}, {"t", "nan"}}})
            .status == 422);
  CHECK(was[7].first["values"]["x"].is_number());
  CHECK(was[6].first["values"]["x"] != was[6].second["values"]["x"]);
  // one bucket: the first row is also the lowest; then the highest and the last, a break before each
  CHECK(read[0].at("x").size() == 5);
  CHECK(fs::is_regular_file(cache));

  fs::remove(cache);
  for (std::size_t i = 0; i < asked.size(); ++i) {
    INFO("query " << i);
    CHECK(thin("big.pbr", asked[i]) == read[i]);
  }
  for (std::size_t i = 0; i < times.size(); ++i) {
    INFO("at " << times[i]);
    CHECK(at(times[i], "left") == was[i].first);
    CHECK(at(times[i], "right") == was[i].second);
  }
  const fs::path kept = cache / pbr::sha256_hex(csv);
  REQUIRE(fs::is_regular_file(kept / "index.json"));
  CHECK(fs::file_size(kept / "t") == 400'000 * 8);
  // a part that is not what its hash says is read, never kept under that name
  CHECK(thin("lies.pbr", asked[1]) == read[1]);
  CHECK(!fs::exists(cache / std::string(64, 'a')));
  // the pass is given up near the start, its reading threads far from the end: the CSV answers, and nothing is kept
  (void)thin("falls.pbr", asked[1]);
  CHECK(!fs::exists(cache / pbr::sha256_hex(falls)));
  CHECK(std::distance(fs::directory_iterator(cache), fs::directory_iterator()) == 1);
}

namespace {

// The caches there are: a folder each, by the hash of its table.
std::set<std::string> caches_in(const fs::path& dir) {
  std::set<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) out.insert(it->path().filename().string());
  return out;
}

// The service looks every few seconds for files that are gone.
bool soon(const std::function<bool()>& is) {
  for (int i = 0; i < 300 && !is(); ++i) std::this_thread::sleep_for(50ms);
  return is();
}

}  // namespace

TEST_CASE("pbr service: a large table's rows come from its column cache as its CSV says", "[pbr-service]") {
  TempDir home, root;
  // every kind of value, event times, gaps over the edge of a group of the cache, and wide enough to have several
  constexpr std::size_t kRows = 3000, kWide = 300;
  std::string header = "t,s,x,n,on";
  for (std::size_t k = 0; k < kWide; ++k) header += ",w" + std::to_string(k);
  std::string csv = header + "\n";
  const std::array<std::string, 5> ints = {"9007199254740993", "-9223372036854775808", "9223372036854775807", "", "-7"};
  for (std::size_t i = 0; i < kRows; ++i) {
    csv += std::to_string(i - i / 10) + ".5," + (i % 7 == 0 ? "\"a, b\"" : i % 5 == 0 ? ""
                                                                                      : "run") +
           ",";
    if (i % 97 == 3) csv += "NaN";
    else if (i % 89 == 4) csv += "Inf";
    else if (i % 83 == 5) csv += "-Inf";
    else if (i % 79 == 6) csv += "-0";
    else if (i % 13 != 5 && (i < 1600 || i >= 1800)) csv += std::to_string(i % 101) + ".125";
    csv += "," + ints[i % ints.size()] + "," + (i % 11 == 0 ? "" : i % 2 ? "1"
                                                                         : "0");
    for (std::size_t k = 0; k < kWide; ++k) csv += "," + std::to_string((i * 7 + k) % 100003) + ".25";
    csv += "\n";
  }
  REQUIRE(csv.size() > (std::size_t{4} << 20));
  std::string manifest =
      "format = \"paperboat\"\nkind = \"results\"\nversion = \"1.0\"\nkind_version = \"1.0\"\nstate = \"complete\"\n"
      "created = 2026-12-09T14:42:09Z\n\n[origin]\napp = \"simplicial\"\n\n[[part]]\npath = \"tables/main.csv\"\n"
      "type = \"text/csv\"\nbytes = " +
      std::to_string(csv.size()) + "\nsha256 = \"" + pbr::sha256_hex(csv) +
      "\"\nrole = \"table\"\n\n[[results.table]]\nid = \"main\"\npart = \"tables/main.csv\"\nkind = \"variable\"\n";
  const auto signal = [&](const std::string& id, const std::string& type) {
    manifest += "\n[[results.signal]]\nid = \"" + id + "\"\ntable = \"main\"\ntype = \"" + type + "\"\n";
  };
  signal("s", "text");
  signal("x", "f64");
  signal("n", "i64");
  signal("on", "bool");
  for (std::size_t k = 0; k < kWide; ++k) signal("w" + std::to_string(k), "f64");
  {
    TempDir scratch;
    spit(scratch.path / "folder/tables/main.csv", csv);
    spit(scratch.path / "folder/manifest.toml", manifest);
    pbr::zip_folder(scratch.path / "folder", root.path / "big.pbr");
  }
  const fs::path cache = home.path / "cache/pbr/columns";
  fs::create_directories(cache.parent_path());
  std::ofstream(cache) << "in the way";  // no cache can be made: every answer is read from the CSV
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer reg = over_http(helper.socket, {.method = "POST",
                                               .route = "roots",
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = json{{"dir", root.path.string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  const std::vector<std::map<std::string, std::string>> asked = {
      {{"columns", "x,n,on"}},
      {{"columns", "on,w299,x"}},  // the order asked
      {{"columns", "w0"}},
      {{"columns", "x,n"}, {"rows", "0-0"}},
      {{"columns", "x,n,w150"}, {"rows", "1590-1810"}},  // the gap, over a group's edge
      {{"columns", "x"}, {"rows", "2990-10000"}},        // past the end
      {{"columns", "x"}, {"rows", "3000-3001"}},         // nothing
      {{"columns", "x,w17"}, {"from", "9.5"}, {"to", "18.5"}},  // both ends on a time of two rows
      {{"columns", "x"}, {"from", "2000"}},
      {{"columns", "x"}, {"to", "-1"}},
      {{"columns", "x"}, {"from", "100"}, {"to", "50"}},
      {{"columns", "x"}, {"from", "-inf"}, {"to", "inf"}},
      {{"columns", "s,x,n,on"}, {"as", "csv"}},  // text, and CSV, the part's own text
      {{"columns", "x,n,on"}, {"rows", "3-40"}, {"as", "csv"}}};
  auto ask = [&](const std::string& route, std::map<std::string, std::string> query) {
    query.insert({{"root", id}, {"path", "big.pbr"}, {"table", "main"}});
    Answer a = over_http(helper.socket, {.route = route, .query = query});
    INFO(a.body.substr(0, 200));
    REQUIRE(a.status == 200);
    return a.body;
  };
  std::vector<std::string> read, thinned;
  for (const auto& q : asked) read.push_back(ask("results/rows", q));
  for (const char* column : {"x", "w150"}) thinned.push_back(ask("results/thin", {{"columns", column}, {"buckets", "7"}}));
  CHECK(read[0].size() > kRows * 8 * 3);
  CHECK(fs::is_regular_file(cache));

  fs::remove(cache);
  for (std::size_t i = 0; i < asked.size(); ++i) {
    INFO("query " << i);
    CHECK((ask("results/rows", asked[i]) == read[i]));  // the same bytes: the same doubles, gaps and frames
  }
  // rows made the cache, and thin reads the same one
  const fs::path kept = cache / pbr::sha256_hex(csv);
  REQUIRE(fs::is_regular_file(kept / "index.json"));
  CHECK(std::distance(fs::directory_iterator(kept), fs::directory_iterator()) == 5);  // however wide the table is
  CHECK(points(ask("results/thin", {{"columns", "x"}, {"buckets", "7"}})) == points(thinned[0]));
  CHECK(points(ask("results/thin", {{"columns", "w150"}, {"buckets", "7"}})) == points(thinned[1]));
}

// A run that is still written has no cache: its rows are read from the CSV, and finished they are the same from one.
TEST_CASE("pbr service: a growing run's rows are the same before and after it has a column cache", "[pbr-service]") {
  TempDir home, root;
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer reg = over_http(helper.socket, {.method = "POST",
                                               .route = "roots",
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = json{{"dir", root.path.string()}, {"write", true}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  auto call = [&](const std::string& method, const std::string& route, const std::string& body,
                  std::map<std::string, std::string> query = {}, const std::string& type = "application/json") {
    query.insert({"root", id});
    const Answer a = over_http(helper.socket, {.method = method,
                                               .route = route,
                                               .query = query,
                                               .headers = {{"Paperboat-Pbr", "0"}, {"Content-Type", type}},
                                               .body = body});
    INFO(method << " " << route << ": " << a.body.substr(0, 200));
    REQUIRE(a.status == 200);
    return a.body;
  };
  const std::string write = json::parse(call(
      "POST", "write", ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", "run.pbr"}}.dump()))["id"];
  call("POST", "write/" + write + "/results/table",
       R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"},{"id":"n","table":"main","type":"i64"}]})");
  auto add = [&](std::size_t from, std::size_t to) {
    std::string csv;
    for (std::size_t i = from; i < to; ++i)
      csv += std::to_string(i) + ".5," + (i % 9 ? std::to_string(i) + ".0625" : "") + "," + std::to_string(i) + "\n";
    call("POST", "write/" + write + "/results/rows", csv, {{"table", "main"}}, "text/csv");
  };
  auto rows = [&](std::map<std::string, std::string> query) {
    query.insert({{"path", "run.pbr"}, {"table", "main"}});
    return call("GET", "results/rows", {}, query);
  };
  add(0, 150'000);
  const std::string first = rows({{"rows", "149990-200000"}});
  add(150'000, 300'000);
  const std::string grown = rows({{"rows", "149990-200000"}});
  CHECK(grown.size() > first.size());
  const std::string whole = rows({});
  const fs::path cache = home.path / "cache/pbr/columns";
  CHECK((!fs::exists(cache) || fs::is_empty(cache)));
  call("POST", "write/" + write + "/finish", "{}");
  CHECK((rows({}) == whole));
  CHECK((rows({{"rows", "149990-200000"}}) == grown));
  REQUIRE(fs::exists(cache));
  CHECK(!fs::is_empty(cache));
}

TEST_CASE("pbr service: a finished kept run is thinned from a column cache, which goes with the run", "[pbr-service]") {
  TempDir home;
  const fs::path cache = home.path / "cache/pbr/columns";
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const std::map<std::string, std::string> spool = {{"root", "spool:simplicial"}};
  auto call = [&](const std::string& method, const std::string& route, std::map<std::string, std::string> query,
                  const std::string& body = {}, const std::string& type = "application/json") {
    const Answer a = over_http(helper.socket, {.method = method,
                                               .route = route,
                                               .query = std::move(query),
                                               .headers = {{"Paperboat-Pbr", "0"}, {"Content-Type", type}},
                                               .body = body,
                                               .type = type});
    INFO(method << " " << route << ": " << a.body.substr(0, 300));
    REQUIRE(a.status == 200);
    return a.body;
  };
  const std::string table = large_table(400'000);
  const std::string csv = table.substr(table.find('\n') + 1);  // the rows alone: the service writes the header
  // a kept run of the table, written and not yet finished: its id
  auto written = [&](const std::string& name) {
    const std::string id = json::parse(call("POST", "write", {},
                                            ojson{{"kind", "results"},
                                                  {"spool", "simplicial"},
                                                  {"keep", 5},
                                                  {"path", name},
                                                  {"manifest", {{"origin", {{"app", "simplicial"}}}}}}
                                                .dump()))["id"];
    call("POST", "write/" + id + "/results/table", spool,
         R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})");
    call("POST", "write/" + id + "/results/rows", {{"root", "spool:simplicial"}, {"table", "main"}}, csv, "text/csv");
    return id;
  };
  auto thin = [&](const std::string& name) {
    return points(call("GET", "results/thin", {{"root", "spool:simplicial"}, {"path", name}, {"table", "main"}, {"buckets", "1000"}}));
  };

  const std::string one = written("one.pbr");
  const auto while_written = thin("one.pbr");  // still being written: read as it is, nothing kept of it
  CHECK(caches_in(cache).empty());
  call("POST", "write/" + one + "/finish", spool);
  CHECK(fs::is_directory(home.path / "cache/pbr/spool/simplicial/one.pbr"));  // a kept run stays a folder
  CHECK(thin("one.pbr") == while_written);
  REQUIRE(caches_in(cache).size() == 1);
  const fs::path made = cache / *caches_in(cache).begin();
  // the second look is answered from the cache, and says it was used
  fs::last_write_time(made / "index.json", fs::file_time_type::clock::now() - std::chrono::hours(1));
  CHECK(thin("one.pbr") == while_written);
  CHECK((fs::file_time_type::clock::now() - fs::last_write_time(made / "index.json") < std::chrono::minutes(1)));  // in two: a Mac cannot print a file time

  // a second run of the same numbers has the same table, so the same cache
  call("POST", "write/" + written("two.pbr") + "/finish", spool);
  CHECK(thin("two.pbr") == while_written);
  CHECK(caches_in(cache) == std::set<std::string>{made.filename().string()});
  // which stays for as long as one of them does
  call("DELETE", "runs", {{"root", "spool:simplicial"}, {"path", "one.pbr"}});
  CHECK(fs::exists(made / "index.json"));
  CHECK(thin("two.pbr") == while_written);
  call("DELETE", "runs", {{"root", "spool:simplicial"}, {"path", "two.pbr"}});
  CHECK(caches_in(cache).empty());
}

TEST_CASE("pbr service: a folder that is changed, replaced or deleted is not read from the cache of what it was", "[pbr-service]") {
  TempDir home, root;
  const fs::path cache = home.path / "cache/pbr/columns";
  const std::string csv = large_table(400'000);
  file_of(root.path, "big.pbr", {{"tables/main.csv", csv}}, {}, {}, false);
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer reg = over_http(helper.socket, {.method = "POST",
                                               .route = "roots",
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = json{{"dir", root.path.string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  auto thin = [&](const std::string& path = "big.pbr") {
    const Answer a = over_http(helper.socket,
                               {.route = "results/thin", .query = {{"root", id}, {"path", path}, {"table", "main"}, {"buckets", "1"}}});
    INFO(a.body.substr(0, 200));
    REQUIRE(a.status == 200);
    return points(a.body);
  };
  const auto first = thin();
  CHECK(caches_in(cache) == std::set<std::string>{pbr::sha256_hex(csv)});

  // touched, or copied back as it was: the service's look hashes it once and notes it, and the cache serves as before
  const fs::path table = root.path / "big.pbr/tables/main.csv", made = cache / pbr::sha256_hex(csv);
  const auto built = fs::last_write_time(made / "t");
  fs::last_write_time(table, fs::file_time_type::clock::now() + std::chrono::seconds(1));
  const std::string stamped = std::to_string(static_cast<std::int64_t>(fs::last_write_time(table).time_since_epoch().count()));
  CHECK(soon([&] {
    for (const auto& e : fs::directory_iterator(made))
      if (e.path().filename().string().starts_with("from.") && slurp(e.path()).find(stamped) != std::string::npos) return true;
    return false;
  }));
  CHECK(thin() == first);
  CHECK((fs::last_write_time(made / "t") == built));  // not made again

  // the table changed by hand, as long as before and the listing left: what the file says now, not the cache
  std::string by_hand = csv;
  by_hand.replace(by_hand.find("-50000.25"), 9, "-90000.25");
  spit(table, by_hand);
  fs::last_write_time(table, fs::file_time_type::clock::now() + std::chrono::seconds(2));
  const auto changed = thin();
  CHECK(changed != first);
  CHECK(thin() == changed);

  // another folder that lists the same table, changed before anything read it: not the cache of what it lists
  file_of(root.path, "other.pbr", {{"tables/main.csv", csv}}, {}, {}, false);
  spit(root.path / "other.pbr/tables/main.csv", by_hand);
  CHECK(thin("other.pbr") == changed);

  // another run in its place: its cache is made, and the one of what was there goes
  fs::remove_all(root.path / "big.pbr");
  file_of(root.path, "big.pbr", {{"tables/main.csv", by_hand}}, {}, {}, false);
  CHECK(thin() == changed);
  CHECK(soon([&] { return caches_in(cache) == std::set<std::string>{pbr::sha256_hex(by_hand)}; }));
  // deleted by hand
  fs::remove_all(root.path / "big.pbr");
  CHECK(soon([&] { return caches_in(cache).empty(); }));
}

TEST_CASE("pbr service: first looks at one table at once make its cache once", "[pbr-service]") {
  TempDir home, root;
  const std::string csv = large_table(400'000);
  file_of(root.path, "big.pbr", {{"tables/main.csv", csv}});
  file_of(root.path, "falls.pbr", {{"tables/main.csv", csv + "0,1\n"}});  // t falls at the very end
  const fs::path cache = home.path / "columns";
  // four looks at once: how many got a cache, and how many folders one was made in meanwhile
  auto looks = [&](const std::string& file) {
    std::set<std::string> folders;
    std::atomic<bool> done{false};
    std::thread watch([&] {
      while (!done) {
        std::error_code ec;
        for (fs::directory_iterator it(cache, ec), end; !ec && it != end; it.increment(ec))
          if (const std::string name = it->path().filename().string(); name.find('.') != std::string::npos)
            folders.insert(name);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    });
    std::atomic<int> got{0};
    std::vector<std::thread> four;
    for (int i = 0; i < 4; ++i)
      four.emplace_back([&] {
        const pbr::Container c = pbr::Container::open(root.path / file);
        if (pbrd::Columns::of(cache, c, "tables/main.csv", {{"x", "f64"}}, {"x"}, pbrd::Limits{})) ++got;
      });
    for (auto& look : four) look.join();
    done = true;
    watch.join();
    return std::pair{got.load(), folders.size()};
  };
  CHECK(looks("big.pbr") == std::pair{4, std::size_t{1}});
  CHECK(looks("falls.pbr") == std::pair{0, std::size_t{1}});  // one that is not to be kept is tried once, not four times
}

TEST_CASE("pbr service: a service that starts clears what a stopped one left of a cache", "[pbr-service]") {
  TempDir home;
  const fs::path cache = home.path / "cache/pbr/columns";
  const std::string whole(64, 'a'), half(64, 'b'), going(64, 'c');
  spit(cache / whole / "index.json", "{}");
  spit(cache / (half + ".123") / "c0", "half");        // stopped while it was made
  spit(cache / (half + ".456") / "index.json", "{}");  // stopped before it had its name
  spit(cache / going / "t", "x");                       // stopped while it was removed
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  REQUIRE(over_http(helper.socket, {.route = "hello"}).status == 200);
  CHECK(fs::exists(cache / whole / "index.json"));
  CHECK_FALSE(fs::exists(cache / (half + ".123")));
  CHECK_FALSE(fs::exists(cache / (half + ".456")));
  CHECK_FALSE(fs::exists(cache / going));
}

TEST_CASE("pbr service: the column caches least lately used go first past their cap", "[pbr-service]") {
  TempDir dir;
  const auto now = fs::file_time_type::clock::now();
  for (const auto& [name, age] : {std::pair{"old", 3}, std::pair{"newer", 2}, std::pair{"new", 1}, std::pair{"mine", 4}}) {
    spit(dir.path / name / "c0", std::string(1000, 'x'));
    spit(dir.path / name / "index.json", "{}");
    fs::last_write_time(dir.path / name / "index.json", now - std::chrono::hours(age));
  }
  spit(dir.path / "making" / "c0", std::string(1000, 'x'));  // no index yet: another request's, left alone
  pbrd::trim_columns(dir.path, dir.path / "mine", 2100);
  CHECK(!fs::exists(dir.path / "old"));
  CHECK(!fs::exists(dir.path / "newer"));
  CHECK(fs::exists(dir.path / "new"));
  CHECK(fs::exists(dir.path / "mine"));
  CHECK(fs::exists(dir.path / "making"));
}

namespace {

// A finished file of one table `main`, whose signals and rows are given, and a [results] of `results`.
void run_of(Writing& w, const std::string& path, const std::string& signals, const std::string& rows,
            const ojson& results = ojson::object(), const std::string& table = R"({"id":"main","kind":"variable"})") {
  ojson manifest = Writing::manifest();
  manifest["results"] = results;
  const std::string id = w.start(path, manifest);
  w.ok("POST", "write/" + id + "/results/table", R"({"table":)" + table + R"(,"signals":)" + signals + "}");
  w.rows(id, rows);
  w.ok("POST", "write/" + id + "/finish");
}

// compare's answer, its signals by their ids.
json compared(Writing& w, const std::string& a, const std::string& b) {
  json out = w.ok("GET", "compare", {}, {{"a", a}, {"b", b}});
  json by = json::object();
  for (const auto& s : out["signals"]) by[s["id"].get<std::string>()] = s;
  out["by"] = by;
  return out;
}

json differs(const std::string& id, const std::string& in, const json& same_unit, const json& max, const json& at,
             const json& first) {
  return {{"id", id}, {"in", in}, {"same_unit", same_unit}, {"max_diff", max}, {"at", at}, {"first_diff", first}};
}

// Two runs of one model: b has no row at t = 1, goes on to t = 4, and its x ends one higher.
void two_runs(Writing& w) {
  auto signals = [](const std::string& unit, const std::string& own) {
    return R"([{"id":"x","unit":")" + unit + R"("},{"id":"h","interpolation":"hold"},{"id":"n","type":"i64"},)" +
           R"({"id":"on","type":"bool"},{"id":"s","type":"text"},{"id":")" + own + R"("}])";
  };
  run_of(w, "a.pbr", signals("m", "only_a"), "0,0,1,1,0,a,5\n1,10,1,2,1,a,5\n2,20,1,3,1,b,5\n2,30,2,3,1,b,5\n3,40,2,3,0,b,5\n");
  run_of(w, "b.pbr", signals("cm", "only_b"), "0,0,1,1,0,a,7\n2,20,1,3,1,b,7\n2,30,2,3,1,b,7\n3,41,2,3,0,b,7\n4,50,2,3,0,b,7\n");
}

}  // namespace

TEST_CASE("pbr service: compare says where two runs differ, each between its own rows", "[pbr-service]") {
  Writing w;
  two_runs(w);
  const json ab = compared(w, "a.pbr", "b.pbr");
  CHECK(ab["tables"] == json::array({{{"id", "main"}, {"identical", false}}}));
  CHECK(ab["reference"].is_null());
  CHECK(ab["by"]["x"] == differs("x", "both", false, 1.0, 3.0, 3.0));
  CHECK(ab["by"]["h"] == differs("h", "both", true, 0.0, nullptr, 4.0));  // only b runs to 4
  // at t = 1, where b has no row, its n and on still hold what they were
  CHECK(ab["by"]["n"] == differs("n", "both", true, 1.0, 1.0, 1.0));
  CHECK(ab["by"]["on"] == differs("on", "both", true, 1.0, 1.0, 1.0));
  CHECK(ab["by"]["s"] == differs("s", "both", true, nullptr, nullptr, 4.0));
  CHECK(ab["by"]["only_a"] == differs("only_a", "a", nullptr, nullptr, nullptr, nullptr));
  CHECK(ab["by"]["only_b"] == differs("only_b", "b", nullptr, nullptr, nullptr, nullptr));
  // the same either way about
  const json ba = compared(w, "b.pbr", "a.pbr");
  for (const char* id : {"x", "h", "n", "on", "s"}) CHECK(ba["by"][id] == ab["by"][id]);

  const json aa = compared(w, "a.pbr", "a.pbr");
  CHECK(aa["tables"][0]["identical"] == true);
  for (const char* id : {"x", "h", "n", "on"}) CHECK(aa["by"][id] == differs(id, "both", true, 0.0, nullptr, nullptr));
  CHECK(aa["by"]["s"] == differs("s", "both", true, nullptr, nullptr, nullptr));

  CHECK(w.refused("GET", "compare", "b", {}, {{"a", "a.pbr"}}) == 422);
  CHECK(w.call("GET", "compare", {}, {{"a", "a.pbr"}, {"b", "none.pbr"}}).status == 404);
  run_of(w, "ms.pbr", R"([{"id":"x"}])", "0,0\n", ojson::object(), R"({"id":"main","kind":"variable","unit":"ms"})");
  CHECK(w.refused("GET", "compare", "is in s in one file", {}, {{"a", "a.pbr"}, {"b", "ms.pbr"}}) == 422);
}

TEST_CASE("pbr service: an edited table is never bit-identical, until an undo puts it back", "[pbr-service]") {
  Writing w;
  run_of(w, "a.pbr", R"([{"id":"x"},{"id":"nan"}])", "0,1,NaN\n1,2,Inf\n");
  fs::copy_file(w.root.path / "a.pbr", w.root.path / "b.pbr");
  const std::map<std::string, std::string> at = {{"path", "b.pbr"}};
  w.ok("POST", "edit", R"({"app":"a","ops":[{"op":"set","table":"main","column":"x","rows":[0],"value":9}]})", at);
  json ab = compared(w, "a.pbr", "b.pbr");
  CHECK(ab["tables"][0]["identical"] == false);
  CHECK(ab["by"]["x"] == differs("x", "both", true, 8.0, 0.0, 0.0));
  CHECK(ab["by"]["nan"] == differs("nan", "both", true, 0.0, nullptr, nullptr));  // NaN and Inf are what they were
  // an edited file against itself: the hashes are the same, but it is not the run's own any more
  CHECK(compared(w, "b.pbr", "b.pbr")["tables"][0]["identical"] == false);
  w.ok("POST", "undo", R"({"app":"a"})", at);
  ab = compared(w, "a.pbr", "b.pbr");
  CHECK(ab["tables"][0]["identical"] == true);
  CHECK(ab["by"]["x"] == differs("x", "both", true, 0.0, nullptr, nullptr));
}

TEST_CASE("pbr service: compare passes or fails a run against a reference's tolerance", "[pbr-service]") {
  Writing w;
  // x and v are held to the file's atol, y to its own, z to 10 % by its rtol, and w is not in the run
  run_of(w, "ref.pbr",
         R"([{"id":"x"},{"id":"y","tolerance":{"atol":5.0}},{"id":"z","tolerance":{"rtol":0.1,"atol":0.0}},{"id":"v"},{"id":"w"}])",
         "0,1,1,100,3,0\n2,1,1,100,3,0\n",
         {{"reference", true}, {"tolerance", {{"atol", 0.5}}}});
  auto run = [&](const std::string& path, const std::string& rows) {
    run_of(w, path, R"([{"id":"x"},{"id":"y"},{"id":"z"},{"id":"v"},{"id":"extra"}])", rows);
  };
  auto verdict = [&](const std::string& a, const std::string& b) {
    const json out = compared(w, a, b)["reference"];
    std::map<std::string, bool> passes;
    for (const auto& s : out["signals"]) passes[s["id"]] = s["pass"];
    bool all = true;
    for (const auto& [id, pass] : passes) all = all && pass;
    CHECK(out["pass"] == all);
    return passes;
  };
  run("near.pbr", "0,1.4,4,109,3,0\n2,0.6,-3,91,3,0\n");
  const std::map<std::string, bool> near = {{"x", true}, {"y", true}, {"z", true}, {"v", true}, {"w", false}};
  CHECK(verdict("near.pbr", "ref.pbr") == near);
  CHECK(verdict("ref.pbr", "near.pbr") == near);  // whichever of the two is named first
  run("far.pbr", "0,1.6,7,111,3.6,0\n2,1,1,100,3,0\n");
  CHECK(verdict("far.pbr", "ref.pbr") ==
        std::map<std::string, bool>{{"x", false}, {"y", false}, {"z", false}, {"v", false}, {"w", false}});
  // judged at the reference's rows: what a finer run does between them is in max_diff alone
  run("fine.pbr", "0,1,1,100,3,0\n1,100,1,100,3,0\n2,1,1,100,3,0\n");
  CHECK(verdict("fine.pbr", "ref.pbr").at("x"));
  CHECK(compared(w, "fine.pbr", "ref.pbr")["by"]["x"] == differs("x", "both", true, 99.0, 1.0, 1.0));
  // a run that stops before the reference does has not met it
  run("short.pbr", "0,1,1,100,3,0\n");
  CHECK_FALSE(verdict("short.pbr", "ref.pbr").at("x"));
}

TEST_CASE("pbr service: the difference trace is b less a at a's rows, thinned", "[pbr-service]") {
  Writing w;
  two_runs(w);
  using Points = std::vector<std::pair<double, double>>;
  auto traced = [&](const std::string& signal, std::map<std::string, std::string> query) {
    query.insert({{"a", "a.pbr"}, {"b", "b.pbr"}, {"signal", signal}});
    const Answer a = w.call("GET", "results/difference", {}, query);
    INFO(a.body);
    REQUIRE(a.status == 200);
    Points out;
    for (const Frame& f : frames(a.body)) {
      CHECK(f.head["for"] == signal);
      for (std::size_t r = 0; r < f.head["rows"].get<std::size_t>(); ++r)
        out.emplace_back(std::bit_cast<double>(std::stoull(f.cells.at("t")[r], nullptr, 16)),
                         std::bit_cast<double>(std::stoull(f.cells.at(signal)[r], nullptr, 16)));
    }
    return out;
  };
  // two rows where a has two; nothing at t = 4, where a has none
  CHECK(traced("x", {{"buckets", "100"}}) == Points{{0, 0}, {1, 0}, {2, 0}, {2, 0}, {3, 1}});
  CHECK(traced("n", {{"buckets", "1"}, {"from", "1"}, {"to", "3"}}) == Points{{1, -1}, {2, 0}, {3, 0}});
  CHECK(traced("x", {{"buckets", "4"}, {"from", "2.5"}}) == Points{{3, 1}});
  CHECK(traced("x", {{"buckets", "4"}, {"from", "9"}}).empty());

  auto refused = [&](const std::string& signal, const std::string& says, std::map<std::string, std::string> query = {}) {
    query.insert({{"a", "a.pbr"}, {"b", "b.pbr"}, {"signal", signal}});
    query.insert({"buckets", "4"});
    return w.refused("GET", "results/difference", says, {}, query);
  };
  CHECK(refused("s", "it has no difference") == 422);
  CHECK(refused("only_a", "b.pbr has no signal only_a") == 404);
  CHECK(refused("x", "from is after to", {{"from", "3"}, {"to", "2"}}) == 422);
  CHECK(w.refused("GET", "results/difference", "buckets", {}, {{"a", "a.pbr"}, {"b", "b.pbr"}, {"signal", "x"}}) == 422);
}

TEST_CASE("pbr service: the difference of large tables is the same from their column caches", "[pbr-service]") {
  TempDir home, root;
  const std::string csv = large_table(400'000);
  // b starts later, ends sooner and lacks every third row: a's rows fall between its own
  std::string other = "t,x\n";
  std::istringstream lines(large_table(390'000));
  std::string line;
  std::getline(lines, line);
  for (std::size_t i = 0; std::getline(lines, line); ++i)
    if (i >= 7 && i % 3 != 1) other += line + "\n";
  file_of(root.path, "a.pbr", {{"tables/main.csv", csv}});
  file_of(root.path, "b.pbr", {{"tables/main.csv", other}});
  REQUIRE(other.size() > (std::size_t{4} << 20));
  const fs::path cache = home.path / "cache/pbr/columns";
  fs::create_directories(cache.parent_path());
  std::ofstream(cache) << "in the way";  // no cache can be made: every answer is read from the CSV
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer reg = over_http(helper.socket, {.method = "POST",
                                               .route = "roots",
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = json{{"dir", root.path.string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  auto traced = [&](std::map<std::string, std::string> query) {
    query.insert({{"root", id}, {"a", "a.pbr"}, {"b", "b.pbr"}, {"signal", "x"}});
    const Answer a = over_http(helper.socket, {.route = "results/difference", .query = query});
    INFO(a.body.substr(0, 200));
    REQUIRE(a.status == 200);
    return points(a.body)["x"];  // none for a range with nothing in it
  };
  const std::vector<std::map<std::string, std::string>> asked = {{{"buckets", "1"}},
                                                                 {{"buckets", "1000"}},
                                                                 {{"buckets", "333"}, {"from", "1234.5"}, {"to", "98765.5"}},
                                                                 {{"buckets", "8192"}, {"from", "9.5"}, {"to", "81.5"}},
                                                                 {{"buckets", "3"}, {"from", "1e9"}}};
  std::vector<std::vector<std::pair<std::string, std::string>>> read;
  for (const auto& q : asked) read.push_back(traced(q));
  CHECK(read[1].size() > 1000);
  CHECK(fs::is_regular_file(cache));
  fs::remove(cache);
  for (std::size_t i = 0; i < asked.size(); ++i) {
    INFO("query " << i);
    CHECK(traced(asked[i]) == read[i]);
  }
  CHECK(fs::is_regular_file(cache / pbr::sha256_hex(csv) / "index.json"));
  CHECK(fs::is_regular_file(cache / pbr::sha256_hex(other) / "index.json"));
}

// A line is broken where nobody measured: a gap far shorter than a bucket is one sample with no value, at its first t.
TEST_CASE("pbr service: a long table's thinned trace breaks where cells are missing", "[pbr-service]") {
  Writing w;
  // x is t but for none at t = 200 000 to 200 002, in a table long enough for the column cache; whole has them all
  std::string gapped = "t,x\n", whole = "t,x\n";
  for (int i = 0; i < 400'000; ++i) {
    const std::string t = std::to_string(i);
    gapped += t + "," + (i >= 200'000 && i < 200'003 ? "" : t) + "\n";
    whole += t + "," + t + "\n";
  }
  REQUIRE(gapped.size() > (std::size_t{4} << 20));
  file_of(w.root.path, "gap.pbr", {{"tables/main.csv", gapped}});
  file_of(w.root.path, "whole.pbr", {{"tables/main.csv", whole}});
  // the samples with no value: each one's t, between samples that have one on both sides of the gap
  auto breaks = [&](const std::string& route, std::map<std::string, std::string> query) {
    query.insert({"buckets", "100"});
    const Answer a = w.call("GET", route, {}, query);
    INFO(route << ": " << a.body.substr(0, 200));
    REQUIRE(a.status == 200);
    const auto traced = points(a.body)["x"];
    auto t = [&](std::size_t i) { return std::bit_cast<double>(std::stoull(traced.at(i).first, nullptr, 16)); };
    std::vector<double> out;
    for (std::size_t i = 0; i < traced.size(); ++i)
      if (traced[i].second == "null") {
        out.push_back(t(i));
        CHECK(t(i - 1) < 200'000);
        CHECK(t(i + 1) > 200'002);
      }
    return out;
  };
  const std::vector<double> once = {200'000};
  CHECK(breaks("results/thin", {{"path", "gap.pbr"}, {"table", "main"}}) == once);
  CHECK(breaks("results/thin", {{"path", "whole.pbr"}, {"table", "main"}}).empty());
  CHECK(breaks("results/difference", {{"a", "gap.pbr"}, {"b", "whole.pbr"}, {"signal", "x"}}) == once);
  CHECK(breaks("results/difference", {{"a", "whole.pbr"}, {"b", "gap.pbr"}, {"signal", "x"}}) == once);
}

namespace {

// The kit's signals of Export › CSV (test/pbr/resultsImport.test.ts) that are on two time bases.
void traces(const fs::path& file) {
  fs::create_directories(file.parent_path());
  constexpr double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  auto signal = [](const std::string& id, const std::string& table) {
    pbr::Value s;
    s.set("id", id);
    s.set("table", table);
    return s;
  };
  pbr::Value w = signal("motor.w", "a"), u = signal("u", "b"), results, manifest;
  w.set("unit", "rad/s");
  u.set("name", "say, \"u\"");
  results.set("signal", pbr::Value::array({w, u}));
  manifest.set("title", "Motor Step — v2 (é)");
  manifest.set("results", results);
  pbr::ResultsWriter out(file, manifest);
  auto& a = out.open_table("a", {"t", "motor.w"});
  const double times[] = {0, 0.5, 1, 1, 1.5}, speeds[] = {-0.0, nan, 2, 3, inf};
  for (int i = 0; i < 5; ++i) a.append({times[i], speeds[i]});
  auto& b = out.open_table("b", {"t", "u"});
  b.append({0.0, -inf});
  b.append({1.0, 1e-300});
  b.append({2.0, 5.0});
  out.close();
}

// the kit's golden text of those two
const std::string kTraces = "t (s),motor.w (rad/s),\"say, \"\"u\"\"\"\n0,-0,-Inf\n0.5,NaN,\n1,2,1e-300\n1,3,\n1.5,Inf,\n2,,5\n";

}  // namespace

TEST_CASE("pbr service: Export downloads CSV, MAT and a smaller .pbr, named by the file's title", "[pbr-service]") {
  Writing w;
  w.service.stamp({"me@host", "2026-12-09T12:00:00Z"});
  traces(w.root.path / "runs/traces.pbr");
  auto get = [&](std::map<std::string, std::string> query) {
    query["path"] = "runs/traces.pbr";
    return w.call("GET", "export", {}, std::move(query));
  };

  const Answer csv = get({{"as", "csv"}, {"signals", "motor.w,u"}});
  REQUIRE(csv.status == 200);
  CHECK(csv.body == kTraces);
  CHECK(csv.headers.at("content-type") == "text/csv; charset=utf-8");
  CHECK(csv.headers.at("content-disposition") ==
        "attachment; filename=\"motor-step-v2-__.csv\"; filename*=UTF-8''motor-step-v2-%C3%A9.csv");
  CHECK(csv.trailers.at("paperboat-hash") == "sha256:" + pbr::sha256_hex(kTraces));
  CHECK(get({{"as", "csv"}, {"signals", "motor.w"}, {"from", "0.5"}, {"to", "1"}}).body ==
        "t (s),motor.w (rad/s)\n0.5,NaN\n1,2\n1,3\n");

  // MAT: the bytes the library writes, which SciPy reads in its own test
  const Answer mat = get({{"as", "mat"}});
  REQUIRE(mat.status == 200);
  std::string made;
  pbr::Export what;
  what.created = "2026-12-09T12:00:00Z";
  pbr::export_mat(pbr::Results::open(w.root.path / "runs/traces.pbr"), what, [&](std::string_view s) {
    made += s;
    return true;
  });
  CHECK(mat.body == made);
  CHECK(mat.headers.at("content-type") == "application/x-matlab-data");
  CHECK(mat.trailers.at("paperboat-hash") == "sha256:" + pbr::sha256_hex(made));

  const Answer part = get({{"as", "pbr"}, {"signals", "motor.w"}, {"from", "0.5"}, {"to", "1"}});
  INFO(part.body.substr(0, 200));
  REQUIRE(part.status == 200);
  CHECK(part.headers.at("content-disposition").find("motor-step-v2-%C3%A9-detail.pbr") != std::string::npos);
  CHECK(part.trailers.at("paperboat-hash") == "sha256:" + pbr::sha256_hex(part.body));
  TempDir tmp;
  spit(tmp.path / "part.pbr", part.body);
  const auto cut = pbr::Results::open(tmp.path / "part.pbr");
  CHECK(cut.series("motor.w").t == std::vector<double>{0.5, 1, 1});
  CHECK_FALSE(cut.signal("u"));
  CHECK(pbr::marks(cut.container.manifest).size() == 1);
  CHECK(get({{"as", "pbr"}}).status == 200);  // the whole file is a copy
  const fs::path scratch = paperboat::paths::home() / "cache" / "pbr" / "exports";
  CHECK((!fs::exists(scratch) || fs::is_empty(scratch)));

  CHECK(get({{"as", "xlsx"}}).status == 422);
  CHECK(get({{"as", "csv"}, {"signals", "none"}}).status == 404);
  CHECK(get({{"as", "csv"}, {"from", "2"}, {"to", "1"}}).status == 422);
  CHECK(get({{"as", "pbr"}, {"from", "0.5"}}).status == 422);
  CHECK(w.refused("GET", "export", "no file", {}, {{"path", "none.pbr"}, {"as", "csv"}}) == 404);
}

TEST_CASE("pbr service: Export writes into the folder, by a path or a name, never over its source", "[pbr-service]") {
  Writing w;
  traces(w.root.path / "runs/traces.pbr");
  const std::string source = slurp(w.root.path / "runs/traces.pbr");
  auto body = [](const std::string& as, const ojson& target, const ojson& more = ojson::object()) {
    ojson b = {{"path", "runs/traces.pbr"}, {"as", as}, {"target", target}};
    b.update(more);
    return b.dump();
  };

  const json written = w.ok("POST", "export", body("csv", {{"path", "exports/traces.csv"}}, {{"signals", {"motor.w", "u"}}}));
  CHECK(written["path"] == "exports/traces.csv");
  CHECK(written["bytes"] == kTraces.size());
  CHECK(written["sha256"] == "sha256:" + pbr::sha256_hex(kTraces));
  CHECK(slurp(w.root.path / "exports/traces.csv") == kTraces);

  const json named = w.ok("POST", "export", body("mat", {{"name", "Motor"}, {"dir", "exports"}}));
  const std::string first = named["path"];
  CHECK(first.starts_with("exports/Motor "));
  CHECK(first.ends_with(".mat"));
  CHECK(w.ok("POST", "export", body("mat", {{"name", "Motor"}, {"dir", "exports"}}))["path"] != first);
  CHECK(slurp(w.root.path / first).starts_with("MATLAB 5.0 MAT-file"));

  const json subset = w.ok("POST", "export",
                           body("pbr", {{"path", "exports/u.pbr"}}, {{"app", "a"}, {"signals", {"u"}}, {"from", 1}, {"to", 2}}));
  CHECK(subset["path"] == "exports/u.pbr");
  CHECK(subset["origin"]["saved"] == "user");
  CHECK(pbr::Results::open(w.root.path / "exports/u.pbr").series("u").t == std::vector<double>{1, 2});

  CHECK(w.refused("POST", "export", "ends .csv", body("csv", {{"path", "exports/traces.txt"}})) == 400);
  CHECK(w.refused("POST", "export", "no signal", body("csv", {{"path", "x.csv"}}, {{"signals", {"none"}}})) == 404);
  CHECK(w.refused("POST", "export", "takes no", body("csv", {{"path", "x.csv"}}, {{"parameters", false}})) == 422);
  CHECK(w.refused("POST", "export", "not its source", body("pbr", {{"path", "runs/traces.pbr"}}, {{"app", "a"}})) == 422);
  CHECK(w.call("POST", "export", body("csv", {{"path", "../out.csv"}})).status == 400);
  CHECK(w.call("POST", "export", body("csv", {{"path", ".paperboat/out.csv"}})).status == 400);
  const std::string mine = w.service.add_root(w.root.path, true, {"exports"});
  CHECK(w.call("POST", "export", body("csv", {{"path", "exports/other.csv"}}), {{"root", mine}}).status == 403);
  CHECK(w.call("POST", "export", body("csv", {{"name", "n"}, {"dir", "exports"}}), {{"root", mine}}).status == 403);
  const std::string read = w.service.add_root(w.root.path);
  CHECK(w.call("POST", "export", body("csv", {{"path", "x.csv"}}), {{"root", read}}).status == 403);
  CHECK_FALSE(fs::exists(w.root.path / "x.csv"));
  CHECK_FALSE(fs::exists(w.root.path / "exports/other.csv"));
  for (const auto& e : fs::directory_iterator(w.root.path / "exports"))  // nothing half-written is left
    CHECK_FALSE(e.path().filename().string().starts_with("."));
  CHECK(slurp(w.root.path / "runs/traces.pbr") == source);
}

TEST_CASE("pbr service: Import makes a .pbr of a CSV, uploaded or from the folder, or writes nothing", "[pbr-service]") {
  Writing w;
  const std::string csv = "t (s),motor.w (rad/s),i\n0,0,1\n0.5,1.5,2\n1,2.5,3\n";
  const json head = w.ok("POST", "import", csv,
                         {{"as", "csv"}, {"target", "runs/bench.pbr"}, {"title", "Bench"}, {"app", "julix"}, {"units", R"({"i":"A"})"}},
                         "text/csv");
  CHECK(head["path"] == "runs/bench.pbr");
  CHECK(head["title"] == "Bench");
  CHECK(head["origin"]["app"] == "julix");
  const auto made = pbr::Results::open(w.root.path / "runs/bench.pbr");
  CHECK(made.signal("i")->string_or("unit") == "A");
  CHECK(made.series("motor.w").t == std::vector<double>{0, 0.5, 1});

  spit(w.root.path / "in/step.csv", csv);
  const json from = w.ok("POST", "import", {}, {{"as", "csv"}, {"target", "runs/step.pbr"}, {"from", "in/step.csv"}});
  CHECK(from["title"] == "step");
  CHECK(pbr::Results::open(w.root.path / "runs/step.pbr").series("motor.w").t == std::vector<double>{0, 0.5, 1});

  // a CSV that is not one leaves the file that was there as it was
  const std::string was = slurp(w.root.path / "runs/bench.pbr");
  CHECK(w.refused("POST", "import", "comes before", "t,x\n1,0\n0,1\n", {{"as", "csv"}, {"target", "runs/bench.pbr"}},
                  "text/csv") == 422);
  CHECK(slurp(w.root.path / "runs/bench.pbr") == was);
  CHECK(w.refused("POST", "import", "comes before", "t,x\n1,0\n0,1\n", {{"as", "csv"}, {"target", "runs/new.pbr"}},
                  "text/csv") == 422);
  CHECK_FALSE(fs::exists(w.root.path / "runs/new.pbr"));
  CHECK_FALSE(fs::exists(w.root.path / "runs/.new.pbr.writing"));

  CHECK(w.refused("POST", "import", "body", {}, {{"as", "csv"}, {"target", "runs/a.pbr"}}) == 422);
  CHECK(w.refused("POST", "import", "body", csv, {{"as", "csv"}, {"target", "runs/a.pbr"}, {"from", "in/step.csv"}},
                  "text/csv") == 422);
  CHECK(w.refused("POST", "import", "ends .pbr", csv, {{"as", "csv"}, {"target", "runs/a.csv"}}, "text/csv") == 400);
  CHECK(w.refused("POST", "import", "as is", csv, {{"as", "xml"}, {"target", "runs/a.pbr"}}, "text/csv") == 422);
  CHECK(w.refused("POST", "import", "units", csv, {{"as", "csv"}, {"target", "runs/a.pbr"}, {"units", "[1]"}},
                  "text/csv") == 422);
  CHECK(w.call("POST", "import", {}, {{"as", "csv"}, {"target", "runs/a.pbr"}, {"from", "../x.csv"}}).status == 400);
  CHECK(w.call("POST", "import", csv, {{"as", "csv"}, {"target", "../a.pbr"}}, "text/csv").status == 400);
  const std::string read = w.service.add_root(w.root.path);
  CHECK(w.call("POST", "import", csv, {{"root", read}, {"as", "csv"}, {"target", "runs/a.pbr"}}, "text/csv").status == 403);
  CHECK_FALSE(fs::exists(w.root.path / "runs/a.pbr"));
}

TEST_CASE("pbr service: an import given a name makes a new file, and writes over none", "[pbr-service]") {
  Writing w;
  const std::string csv = "t,x\n0,1\n1,2\n";
  const std::map<std::string, std::string> named = {{"as", "csv"}, {"name", "bench"}, {"dir", "in"}};
  const json one = w.ok("POST", "import", csv, named, "text/csv");
  const std::string first = one["path"];
  CHECK(one["title"] == "bench");
  CHECK(first.starts_with("in/bench "));
  CHECK(first.ends_with(".pbr"));
  const std::string was = slurp(w.root.path / first);
  const std::string second = w.ok("POST", "import", csv, named, "text/csv")["path"];
  CHECK(second != first);
  CHECK(pbr::Results::open(w.root.path / second).series("x").t == std::vector<double>{0, 1});
  CHECK(slurp(w.root.path / first) == was);
  // under runs/ unless dir says, and at the folder's top where it is empty
  CHECK(w.ok("POST", "import", csv, {{"as", "csv"}, {"name", "a"}}, "text/csv")["path"].get<std::string>().starts_with(
      "runs/a "));
  CHECK(w.ok("POST", "import", csv, {{"as", "csv"}, {"name", "a"}, {"dir", ""}}, "text/csv")["path"].get<std::string>().starts_with("a "));

  CHECK(w.refused("POST", "import", "target=, or name=", csv, {{"as", "csv"}}, "text/csv") == 422);
  CHECK(w.refused("POST", "import", "target=, or name=", csv, {{"as", "csv"}, {"name", "a"}, {"target", "a.pbr"}},
                  "text/csv") == 422);
  CHECK(w.refused("POST", "import", "goes with name=", csv, {{"as", "csv"}, {"target", "a.pbr"}, {"dir", "in"}},
                  "text/csv") == 422);
  CHECK(w.call("POST", "import", csv, {{"as", "csv"}, {"name", "a"}, {"dir", "../up"}}, "text/csv").status == 400);
  const std::string mine = w.service.add_root(w.root.path, true, {"exports"});
  CHECK(w.call("POST", "import", csv, {{"root", mine}, {"as", "csv"}, {"name", "a"}, {"dir", "exports"}}, "text/csv")
            .status == 403);
  CHECK_FALSE(fs::exists(w.root.path / "exports"));
  CHECK_FALSE(fs::exists(w.root.path / "a.pbr"));
}

TEST_CASE("pbr service: Import makes a .pbr of OpenModelica's results, and CSV and MAT go over pbr.sock", "[pbr-service]") {
  Helper helper;
  TempDir root;
  fs::create_directories(root.path / "in");
  fs::copy_file(fs::path(PBR_IMPORT) / "om_res.mat", root.path / "in/om_res.mat");
  fs::copy_file(fs::path(PBR_IMPORT) / "motor_init.xml", root.path / "in/motor_init.xml");
  const std::map<std::string, std::string> pbr0 = {{"Paperboat-Pbr", "0"}};
  const Answer reg = over_http(helper.socket, {.method = "POST", .route = "roots", .headers = pbr0, .body = json{{"dir", root.path.string()}, {"write", true}}.dump()});
  REQUIRE(reg.status == 200);
  const std::string id = json::parse(reg.body)["root"];

  const Answer uploaded = over_http(helper.socket, {.method = "POST", .route = "import", .query = {{"root", id}, {"as", "mat"}, {"target", "runs/up.pbr"}}, .headers = pbr0, .body = slurp(root.path / "in/om_res.mat"), .type = "application/octet-stream"});
  INFO(uploaded.body);
  REQUIRE(uploaded.status == 200);
  const Answer from = over_http(helper.socket, {.method = "POST", .route = "import", .query = {{"root", id}, {"as", "mat"}, {"target", "runs/om.pbr"}, {"from", "in/om_res.mat"}, {"init", "in/motor_init.xml"}}, .headers = pbr0});
  INFO(from.body);
  REQUIRE(from.status == 200);
  const auto r = pbr::Results::open(root.path / "runs/om.pbr");
  CHECK(r.manifest().at("results").at("model").as_string() == "Motor");
  CHECK(r.table("changes"));

  const Answer csv = over_http(helper.socket, {.route = "export", .query = {{"root", id}, {"path", "runs/om.pbr"}, {"as", "csv"}, {"signals", "motor.i"}, {"to", "0.125"}}});
  CHECK(csv.status == 200);
  CHECK(csv.body == "t (s),motor.i (A)\n0,10\n0.125,6.5\n");
  CHECK(get_or(csv.trailers, "paperboat-hash") == "sha256:" + pbr::sha256_hex(csv.body));
}

// Stage 16's measure (paperboat#589): the results format's one-hour run, 1 kHz and ten signals, drawn whole the first
// time within seconds, and each zoom after that faster than the eye notices. The limits are a Release build's; run by
// name: [measure].
TEST_CASE("pbr service: a one-hour run is drawn whole within seconds and zoomed in milliseconds", "[.][measure][pbr-service]") {
  TempDir home, root;
  constexpr std::size_t kRows = 3'600'000;
  {
    TempDir scratch;
    const fs::path folder = scratch.path / "folder";
    std::string csv = "t";
    for (int s = 0; s < 10; ++s) csv += ",x" + std::to_string(s);
    csv += "\n";
    char cell[32];
    for (std::size_t i = 0; i < kRows; ++i) {
      const double t = static_cast<double>(i) / 1000;
      csv.append(cell, static_cast<std::size_t>(std::snprintf(cell, sizeof cell, "%.12g", t)));
      for (int s = 0; s < 10; ++s)
        csv.append(cell, static_cast<std::size_t>(std::snprintf(cell, sizeof cell, ",%.12g", std::sin(t * (s + 1)) * (s + 1))));
      csv += "\n";
    }
    std::string manifest =
        "format = \"paperboat\"\nkind = \"results\"\nversion = \"1.0\"\nkind_version = \"1.0\"\nstate = \"complete\"\n"
        "created = 2026-12-09T14:42:09Z\n\n[origin]\napp = \"simplicial\"\n\n[[part]]\npath = \"tables/main.csv\"\n"
        "type = \"text/csv\"\nbytes = " +
        std::to_string(csv.size()) + "\nsha256 = \"" + pbr::sha256_hex(csv) +
        "\"\nrole = \"table\"\n\n[[results.table]]\nid = \"main\"\npart = \"tables/main.csv\"\nkind = \"variable\"\n";
    for (int s = 0; s < 10; ++s) manifest += "\n[[results.signal]]\nid = \"x" + std::to_string(s) + "\"\ntable = \"main\"\n";
    spit(folder / "tables/main.csv", csv);
    spit(folder / "manifest.toml", manifest);
    WARN("CSV bytes: " << csv.size());
    pbr::zip_folder(folder, root.path / "hour.pbr");
  }
  WARN("zipped bytes: " << fs::file_size(root.path / "hour.pbr"));
  Helper helper({{"PAPERBOAT_HOME", home.path.string()}});
  const Answer reg = over_http(helper.socket, {.method = "POST",
                                               .route = "roots",
                                               .headers = {{"Paperboat-Pbr", "0"}},
                                               .body = json{{"dir", root.path.string()}}.dump()});
  const std::string id = json::parse(reg.body)["root"];
  auto thin = [&](std::map<std::string, std::string> query) {
    query.insert({{"root", id}, {"path", "hour.pbr"}, {"table", "main"}});
    const auto began = std::chrono::steady_clock::now();
    const Answer a = over_http(helper.socket, {.route = "results/thin", .query = query});
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
    REQUIRE(a.status == 200);
    REQUIRE(!a.body.empty());
    return took.count();
  };
  const auto first = thin({{"buckets", "2000"}});
  WARN("first view: " << first << " ms");
  CHECK(first < 30'000);
  for (const auto& [from, to] : {std::pair{"0", "3600"}, std::pair{"100", "1900"}, std::pair{"1000", "1060"},
                                 std::pair{"2500.5", "2501"}}) {
    const auto took = thin({{"buckets", "2000"}, {"from", from}, {"to", to}});
    WARN("zoom " << from << " to " << to << ": " << took << " ms");
    CHECK(took < 100);
  }
  const auto began = std::chrono::steady_clock::now();
  CHECK(over_http(helper.socket,
                  {.route = "results/at", .query = {{"root", id}, {"path", "hour.pbr"}, {"t", "3599.0005"}}})
            .status == 200);
  const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
  WARN("at, near the end: " << took.count() << " ms");
  CHECK(took.count() < 100);
}

TEST_CASE("pbr service: a mark names the guest a server relayed for, else this computer's user@host", "[pbr-service]") {
  Writing w;
  const std::string id = w.start("r.pbr");
  w.table(id);
  w.rows(id, "0,1\n1,2\n");
  w.ok("POST", "write/" + id + "/finish", "{}");

  int value = 10;  // never the value the row has: an edit that changes nothing leaves no mark
  // the `by` of the mark an edit leaves when a server sends `name` for the guest ("": none)
  const auto by = [&](const std::string& name) {
    std::map<std::string, std::string> headers = {{"Paperboat-Pbr", "0"}};
    if (!name.empty()) headers["X-Paperboat-Person-Name"] = name;
    const ojson op = {{"op", "set"}, {"table", "main"}, {"column", "x"}, {"rows", {0}}, {"values", {++value}}};
    const Answer a = in_process(w.service, {.method = "POST",
                                            .route = "edit",
                                            .query = {{"root", w.rid}, {"path", "r.pbr"}},
                                            .headers = headers,
                                            .body = ojson{{"app", "malachite"}, {"ops", ojson::array({op})}}.dump()});
    INFO(a.body);
    REQUIRE(a.status == 200);
    return json::parse(a.body)["mark"]["by"].get<std::string>();
  };

  const std::string mine = by("");
  REQUIRE(mine.find('@') != std::string::npos);
  const std::string at_host = mine.substr(mine.find('@'));
  CHECK(by("Ada%20Lovelace") == "Ada Lovelace" + at_host);
  CHECK(by("Zo%C3%AB%20%E6%9D%8E") == "Zo\xc3\xab \xe6\x9d\x8e" + at_host);
  // line breaks, a NUL and a mark that turns text around are left out
  CHECK(by("%20a%0Ab%00c%E2%80%AEd%20") == "abcd" + at_host);
  // 60 characters, not bytes
  std::string sent, kept;
  for (int i = 0; i < 100; ++i) sent += "%C3%A9";
  for (int i = 0; i < 60; ++i) kept += "\xc3\xa9";
  CHECK(by(sent) == kept + at_host);
  // nothing usable: this computer's person
  for (const char* none : {"%20%0A", "%FF", "Ada%2", "Ada%zz"}) CHECK(by(none) == mine);
}

// ---- beneath the root, whoever else writes there (api.md 1.2) ----

namespace {

struct Elsewhere {  // a folder that no root holds, with a file of its own
  TempDir dir;
  Elsewhere() {
    fs::create_directories(dir.path / "tables");
    std::ofstream(dir.path / "own.txt") << "own";
    std::ofstream(dir.path / "own.pbr") << "own";
  }
  std::string own() const {
    std::ifstream f(dir.path / "own.txt", std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
  }
  void untouched() const {
    CHECK(own() == "own");
    std::vector<std::string> names;
    for (const auto& e : fs::recursive_directory_iterator(dir.path)) names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    CHECK(names == std::vector<std::string>{"own.pbr", "own.txt", "tables"});
  }
};

}  // namespace

TEST_CASE("pbr service: a file being written stays beneath its root", "[pbr-service][beneath]") {
  const Elsewhere elsewhere;
  Writing w;
  const std::string id = w.start("runs/r.pbr");
  w.table(id);
  w.rows(id, "0,1\n1,2\n");
  const fs::path folder = w.root.path / "runs/.r.pbr.writing";
  const auto finish = [&] { return w.refused("POST", "write/" + id + "/finish", "is a symbolic link", "{}"); };

  SECTION("its manifest") {
    fs::remove(folder / "manifest.toml");
    fs::create_symlink(elsewhere.dir.path / "own.txt", folder / "manifest.toml");
    CHECK(finish() == 422);
  }
  SECTION("a folder of its parts") {
    fs::create_directory_symlink(elsewhere.dir.path, folder / "notes");
    CHECK(w.refused("PUT", "write/" + id + "/part", "is a symbolic link", "text", {{"part", "notes/new.txt"}}, "text/plain") == 422);
    CHECK(w.refused("POST", "write/" + id + "/append", "is a symbolic link", "text", {{"part", "notes/new.txt"}}, "text/plain") == 422);
    CHECK(finish() == 422);
  }
  SECTION("what is beside its parts") {
    fs::create_symlink(elsewhere.dir.path / "own.txt", folder / "note.txt");
    CHECK(finish() == 422);
  }
  SECTION("the folder it is written in") {
    fs::rename(folder, w.root.path / "aside");
    fs::create_directory_symlink(elsewhere.dir.path, folder);
    CHECK(finish() == 422);
  }
  SECTION("the folder it goes in") {
    fs::rename(w.root.path / "runs", w.root.path / "aside");
    fs::create_directory_symlink(elsewhere.dir.path, w.root.path / "runs");
    CHECK(finish() == 422);
  }
  CHECK_FALSE(fs::is_regular_file(w.root.path / "runs/r.pbr"));
  elsewhere.untouched();
}

TEST_CASE("pbr service: what a write that stopped left is removed, and nothing it points to", "[pbr-service][beneath]") {
  const Elsewhere elsewhere;
  Writing w;
  const auto run = [&](const std::string& name) {
    const std::string id = w.ok("POST", "write", ojson{{"kind", "results"}, {"manifest", Writing::manifest()}, {"path", name}, {"spool", "simplicial"}, {"keep", 1}}.dump(), {{"root", ""}})["id"];
    const std::map<std::string, std::string> spool = {{"root", "spool:simplicial"}};
    w.ok("POST", "write/" + id + "/results/table", R"({"table":{"id":"main","kind":"variable"},"signals":[{"id":"x","table":"main"}]})", spool);
    return id;
  };
  const fs::path spool = w.spools.path / "simplicial";
  run("a.pbr");
  w.service.expire(pbrd::AwakeClock::now() + std::chrono::hours(1));  // nobody fed it: its folder is left
  const fs::path left = spool / ".a.pbr.writing";
  REQUIRE(fs::is_directory(left));
  fs::create_directory_symlink(elsewhere.dir.path, left / "notes");
  fs::create_symlink(elsewhere.dir.path / "own.txt", left / "note.txt");
  fs::create_directory_symlink(elsewhere.dir.path, spool / ".b.pbr.writing");
  for (const char* name : {"c.pbr", "d.pbr"})
    w.ok("POST", "write/" + run(name) + "/finish", "{}", {{"root", "spool:simplicial"}});
  CHECK_FALSE(fs::exists(left));
  CHECK_FALSE(fs::exists(spool / "c.pbr"));
  CHECK(fs::exists(spool / "d.pbr"));
  elsewhere.untouched();
}

TEST_CASE("pbr service: a folder that changes places while files are written leads none of them out", "[pbr-service][beneath]") {
  const Elsewhere elsewhere;
  Writing w;
  const std::string id = w.start("source.pbr");
  w.table(id);
  w.rows(id, "0,1\n1,2\n");
  w.ok("POST", "write/" + id + "/finish", "{}");

  const fs::path runs = w.root.path / "runs", aside = w.root.path / "aside", link = w.root.path / "link";
  fs::create_directory(runs);
  fs::create_directory_symlink(elsewhere.dir.path, link);
  std::atomic<bool> done{false};
  std::thread other([&] {  // each stays in the place for a while: a write finds one, or the change
    std::error_code ec;
    unsigned next = 1;
    const auto stay = [&next] {
      next = next * 1103515245u + 12345u;
      std::this_thread::sleep_for(std::chrono::microseconds(next >> 16 & 4095));
    };
    while (!done) {
      fs::rename(runs, aside, ec);
      fs::rename(link, runs, ec);
      stay();
      fs::rename(runs, link, ec);
      fs::rename(aside, runs, ec);
      stay();
    }
  });
  int whole = 0, refused = 0, named = 0;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  for (int i = 0; std::chrono::steady_clock::now() < until; ++i) {
    const std::string name = "runs/" + std::to_string(i);
    const Answer subset = w.call("POST", "subset", ojson{{"app", "test"}, {"source", {{"path", "source.pbr"}}}, {"to", {{"path", name + ".pbr"}}}}.dump());
    const Answer csv = w.call("POST", "export", ojson{{"app", "test"}, {"path", "source.pbr"}, {"as", "csv"}, {"target", {{"path", name + ".csv"}}}}.dump());
    for (const int status : {subset.status, csv.status}) ++(status == 200 ? whole : refused);
    if (w.call("GET", "find", {}, {{"dir", "runs"}}).body.find("own.pbr") != std::string::npos) ++named;
  }
  done = true;
  other.join();
  INFO(whole << " written, " << refused << " refused");
  CHECK(whole > 0);
  CHECK(named == 0);
  elsewhere.untouched();
}
