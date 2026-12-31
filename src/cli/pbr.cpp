// `paperboat pbr inspect | check | kinds | edit | find | export | convert` (docs/pbr/api.md): through paperboatd's pbr service when it
// runs, else the same routes in this process, through the library alone (the plan's open question 7, settled: CI and
// scripts need no daemon). Either way the answers are the routes', and --json prints them.
#include "pbr.hpp"

#include "paperboat/control.hpp"
#include "service.hpp"
#include "shared.hpp"  // source_state_of

#include "../lib/posix.hpp"
#include "../pbr/internal.hpp"  // Sha256

#include <httplib.h>

#include <unistd.h>

#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <tuple>

namespace paperboat::pbr_cli {

namespace {

namespace fs = std::filesystem;
using pbrd::ojson;

// The service, or this process standing in for it: one root, the folder the file is in.
class Client {
 public:
  explicit Client(const fs::path& control_socket) {
    if (control_socket.empty()) return;
    try {
      ControlClient daemon(control_socket, false);  // never started for this: the library alone does as well
      daemon.timeout(2000);
      const auto hello = daemon.call("hello");
      if (hello.contains("pbr") && hello["pbr"].contains("socket")) socket_ = hello["pbr"]["socket"].get<std::string>();
    } catch (const std::exception&) {
    }
  }
  ~Client() {
    if (!root_.empty() && socket_) {
      try {
        (void)call({.method = "DELETE", .route = "roots/" + root_, .headers = {{"paperboat-pbr", "0"}}});
      } catch (...) {
      }
    }
  }
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  // The library alone from here on, as where the service doesn't answer.
  void stay_alone() { socket_.reset(); }

  void open_root(const fs::path& dir, bool write) {
    if (socket_) {
      try {
        const auto r = call({.method = "POST",
                             .route = "roots",
                             .headers = {{"paperboat-pbr", "0"}},
                             .body = ojson{{"dir", dir.string()}, {"write", write}}.dump()});
        if (r.status == 200) {
          root_ = ojson::parse(r.body).at("root").get<std::string>();
          return;
        }
      } catch (const std::exception&) {
      }
      socket_.reset();  // the service didn't answer: the library alone
    }
    root_ = alone_.add_root(dir, write);
  }

  // A route's answer as JSON; its error as a refusal in the service's own words.
  ojson get(const std::string& route, std::map<std::string, std::string> query = {}) {
    return ask({.method = "GET", .route = route, .query = std::move(query)});
  }
  // A change: its answer, or its refusal, the same way.
  ojson change(const std::string& method, const std::string& route, std::map<std::string, std::string> query,
               const ojson& body) {
    return ask({.method = method, .route = route, .query = std::move(query), .headers = {{"paperboat-pbr", "0"}}, .body = body.dump()});
  }

  // An export's bytes, handed to `sink` as they come and checked against the hash that follows them: a refusal, a
  // stream cut short or a missing or wrong hash throws. Returns how many they were.
  std::uint64_t fetch(const std::string& route, std::map<std::string, std::string> query, const pbrd::Write& sink) {
    pbrd::Request request{.method = "GET", .route = route, .query = std::move(query)};
    if (!root_.empty()) request.query["root"] = root_;
    pbr::Sha256 hash;
    std::uint64_t bytes = 0;
    const pbrd::Write counted = [&](std::string_view s) {
      hash.add(s);
      bytes += s.size();
      return sink(s);
    };
    std::string sent;
    if (socket_) {
      sent = receive(request, counted);
    } else {
      const pbrd::Response r = alone_.handle(request);
      if (r.status != 200) refuse(route, r.body);
      for (const auto& [k, v] : r.stream(counted))
        if (k == "Paperboat-Hash") sent = v;
    }
    if (sent != "sha256:" + hash.hex()) throw std::runtime_error("the export did not arrive whole: its hash is missing or wrong");
    return bytes;
  }
  // A file sent as the body, for POST import; none where the query names it (from=).
  ojson upload(const std::string& route, std::map<std::string, std::string> query, std::string body, const std::string& type) {
    return ask({.method = "POST",
                .route = route,
                .query = std::move(query),
                .headers = {{"paperboat-pbr", "0"}, {"content-type", type}},
                .body = std::move(body)});
  }

  bool through_service() const { return socket_.has_value(); }

 private:
  ojson ask(pbrd::Request request) {
    if (!root_.empty()) request.query["root"] = root_;
    const std::string route = request.route;
    const pbrd::Response r = call(request);
    ojson j;
    try {
      j = ojson::parse(r.status == 200 ? r.read_all() : r.body);
    } catch (const ojson::exception&) {
      throw std::runtime_error("the pbr service's answer to " + route + " is not JSON");
    }
    if (r.status != 200) refuse(route, j.dump());
    return j;
  }

  // An error's answer, in the service's own words.
  [[noreturn]] static void refuse(const std::string& route, const std::string& body) {
    const ojson j = ojson::parse(body, nullptr, false);
    const ojson e = j.is_object() && j.contains("error") ? j["error"] : ojson::object();
    throw std::runtime_error(e.value("message", "the pbr service refused " + route));
  }

  // GET through the socket, a 200 answer's body handed to `sink` as it comes: the hash that followed it, "" when none.
  std::string receive(const pbrd::Request& r, const pbrd::Write& sink) {
    httplib::Client http = over_socket();
    int status = 0;
    std::string refused;
    const httplib::Result res = http.Get(
        "/pbr/0/" + r.route, httplib::Params(r.query.begin(), r.query.end()), httplib::Headers{},
        [&](const httplib::Response& head) {
          status = head.status;
          return true;
        },
        [&](const char* data, std::size_t n) {
          if (status == 200) return sink({data, n});
          refused.append(data, n);
          return true;
        });
    if (!res) unanswered(res);
    if (status != 200) refuse(r.route, refused);
    return res->get_trailer_value("Paperboat-Hash");
  }

  httplib::Client over_socket() const {
    httplib::Client http(*socket_);
    http.set_address_family(AF_UNIX);
    http.set_socket_options([](socket_t s) { posix::cloexec_nosigpipe(s); });  // a service that went: no SIGPIPE
    http.set_read_timeout(std::chrono::seconds(120));
    return http;
  }

  [[noreturn]] void unanswered(const httplib::Result& res) const {
    throw std::runtime_error("the pbr service on " + *socket_ + " didn't answer: " + httplib::to_string(res.error()));
  }

  pbrd::Response call(const pbrd::Request& r) {
    if (!socket_) return alone_.handle(r);
    httplib::Client http = over_socket();
    // an import is answered once the whole file is read, which takes as long as the file is big
    if (r.route == "import") http.set_read_timeout(std::chrono::hours(24));
    httplib::Headers headers;
    std::string type = "application/json";
    for (const auto& [k, v] : r.headers)
      if (k == "content-type") type = v;
      else headers.emplace(k, v);
    httplib::Params params(r.query.begin(), r.query.end());
    const std::string path = "/pbr/0/" + r.route, asked = path + "?" + httplib::detail::params_to_query_str(params);
    httplib::Result res = r.method == "GET"     ? http.Get(path, params, headers)
                          : r.method == "POST"  ? http.Post(asked, headers, r.body, type)
                          : r.method == "PATCH" ? http.Patch(asked, headers, r.body, type)
                                                : http.Delete(path, headers);
    if (!res) unanswered(res);
    pbrd::Response out;
    out.status = res->status;
    out.body = res->body;
    for (const auto& [k, v] : res->headers) out.headers.emplace_back(k, v);
    return out;
  }

  std::optional<std::string> socket_;
  pbrd::Service alone_{"alone"};
  std::string root_;
};

// The root a file is read from: the current folder when the file is in it, as a hub's own files are; else its own
// folder. Either way its path from there.
std::pair<fs::path, std::string> place(const std::string& file) {
  const fs::path abs = fs::absolute(file).lexically_normal();
  std::error_code ec;
  const fs::path cwd = fs::current_path(ec);
  if (!ec) {
    const fs::path rel = abs.lexically_relative(cwd);
    bool inside = !rel.empty() && *rel.begin() != "..";
    for (const auto& name : rel.parent_path())
      if (name.string().starts_with(".")) inside = false;
    if (inside) return {cwd, rel.generic_string()};
  }
  return {abs.parent_path(), abs.filename().generic_string()};
}

// Whether `dir` is a hub: its .paperboat/ holds a hub.toml.
bool is_hub(const fs::path& dir) {
  std::error_code ec;
  return fs::is_regular_file(dir / ".paperboat" / "hub.toml", ec);
}

// A file that is in a hub, from the hub's folder, which is what its source's path is from (container.md 2.3) wherever it is
// asked from: the nearest folder above it with a hub.toml. Nothing for one in no hub.
std::optional<std::pair<fs::path, std::string>> in_hub(const std::string& file) {
  const fs::path abs = fs::absolute(file).lexically_normal();
  std::error_code ec;
  if (!fs::exists(abs, ec)) return std::nullopt;  // said by the path as asked
  for (fs::path dir = abs.parent_path(); dir != dir.parent_path(); dir = dir.parent_path())
    if (is_hub(dir)) {
      const fs::path rel = abs.lexically_relative(dir);
      for (const auto& name : rel.parent_path())
        if (name.string().starts_with(".")) return std::nullopt;
      return std::pair{dir, rel.generic_string()};
    }
  return std::nullopt;
}

// The folder that keeps `file` under its .paperboat/, as an app keeps its runs there, or none.
std::optional<fs::path> keeper(const std::string& file) {
  for (fs::path dir = fs::absolute(file).lexically_normal(); dir != dir.parent_path(); dir = dir.parent_path())
    if (dir.filename() == ".paperboat") return dir.parent_path();
  return std::nullopt;
}

std::string text(const ojson& j) {
  if (j.is_string()) return j.get<std::string>();
  if (j.is_null()) return "-";
  return j.dump();
}

void table(const std::vector<std::string>& head, const std::vector<std::vector<std::string>>& rows) {
  std::vector<std::size_t> w(head.size());
  for (std::size_t i = 0; i < head.size(); ++i) w[i] = head[i].size();
  for (const auto& r : rows)
    for (std::size_t i = 0; i < r.size() && i < w.size(); ++i) w[i] = std::max(w[i], r[i].size());
  auto line = [&](const std::vector<std::string>& r) {
    std::string out;
    for (std::size_t i = 0; i < r.size(); ++i) out += (i ? "  " : "") + (i + 1 < r.size() ? r[i] + std::string(w[i] - r[i].size(), ' ') : r[i]);
    std::cout << out << "\n";
  };
  line(head);
  for (const auto& r : rows) line(r);
}

int inspect(Client& c, const std::string& path, const std::string& file, const std::string& shown, bool json_out) {
  const ojson head = c.get("head", {{"path", path}});
  const ojson parts = c.get("parts", {{"path", path}});
  ojson state = c.get("state", {{"path", path}});
  // A kept file's source has its path from the folder that keeps it (container.md 2.3). That folder is no root to read the
  // file from, since a request names nothing hidden: the source is looked at here.
  if (const auto folder = keeper(file); folder && state.contains("source")) {
    const ojson sources = c.get("sources", {{"path", path}});  // named, so that it lasts as long as the loop
    for (const auto& s : sources["sources"])
      if (s["path"] == state["source"]["path"] && s["role"] == state["source"]["role"]) {
        state["stale"] = pbrd::source_state_of({.id = {}, .dir = *folder}, s["path"].get<std::string>(), s["sha256"].get<std::string>(), {});
        break;
      }
  }
  const ojson edits = c.get("edits", {{"path", path}});
  if (json_out) {
    std::cout << ojson{{"head", head},
                       {"state", state},
                       {"parts", parts["parts"]},
                       {"edits", edits["edits"]},
                       {"service", c.through_service()}}
                     .dump(2)
              << "\n";
    return 0;
  }
  std::cout << shown << ": " << text(head["label"]) << " (" << text(head["kind"]) << " " << text(head["kind_version"])
            << ", container " << text(head["version"]) << "), " << (head.contains("state") ? text(head["state"]) + ", " : "") << text(head["form"]) << ", "
            << head["bytes"].get<std::uint64_t>() << " bytes\n";
  if (head.contains("title")) std::cout << "title: " << text(head["title"]) << "\n";
  std::string made = text(head["created"]);
  if (head["origin"].contains("app"))
    made += " by " + text(head["origin"]["app"]) + (head["origin"].contains("app_version") ? " " + text(head["origin"]["app_version"]) : "");
  std::cout << "created: " << made << "\n";
  if (state.contains("source"))
    std::cout << "source: " << text(state["source"]["path"]) << " (" << text(state["stale"]) << ")\n";
  if (state["newer"]["fields"].get<int>() > 0)
    std::cout << "made by a newer writer: " << state["newer"]["fields"].get<int>() << " fields not shown\n";
  if (head["edited"].get<bool>()) std::cout << "Edited\n";
  std::vector<std::vector<std::string>> rows;
  for (const auto& p : parts["parts"])
    rows.push_back({text(p["path"]), text(p["type"]), text(p["role"]), std::to_string(p["bytes"].get<std::uint64_t>()),
                    p["listed"].get<bool>() ? text(p["hash"]) : "not listed"});
  std::cout << "\n";
  table({"PART", "TYPE", "ROLE", "BYTES", "HASH"}, rows);
  if (!edits["edits"].empty()) {
    std::cout << "\n";
    rows.clear();
    for (const auto& e : edits["edits"])
      rows.push_back({std::to_string(e["n"].get<int>()), text(e.value("what", ojson("data"))), text(e.value("at", ojson())),
                      text(e.value("app", ojson())), text(e.value("by", ojson())),
                      std::string(e["in_force"].get<bool>() ? "" : "(undone) ") + text(e.value("summary", ojson("")))});
    table({"EDIT", "WHAT", "AT", "APP", "BY", "SUMMARY"}, rows);
  }
  return 0;
}

int check(Client& c, const std::string& path, bool json_out) {
  const ojson r = c.get("check", {{"path", path}});
  const bool ok = r["ok"].get<bool>();
  if (json_out) {
    std::cout << r.dump(2) << "\n";
    return ok ? 0 : 1;
  }
  for (const auto& p : r["problems"])
    std::cout << text(p["level"]) << " " << text(p["code"]) << (p.contains("part") ? " " + text(p["part"]) : "") << ": "
              << text(p["message"]) << "\n";
  std::cout << path << (ok ? ": ok" : ": not ok") << "\n";
  return ok ? 0 : 1;
}

int kinds(Client& c, bool json_out) {
  const ojson r = c.get("kinds");
  if (json_out) {
    std::cout << r.dump(2) << "\n";
    return 0;
  }
  std::vector<std::vector<std::string>> rows;
  for (const auto& k : r["kinds"])
    rows.push_back({text(k.value("kind", ojson())), text(k.value("kind_version", ojson())), "." + text(k.value("extension", ojson())),
                    text(k.value("label", ojson())), text(k.value("opens", ojson()))});
  table({"KIND", "VERSION", "EXTENSION", "LABEL", "OPENS"}, rows);
  return 0;
}

// The file's ops, as POST edit takes them: a JSON array, from a file or, for -, from the input.
ojson ops_from(const std::string& file) {
  std::ifstream in;
  if (file != "-") {
    in.open(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file);
  }
  std::istream& from = file == "-" ? std::cin : in;
  const std::string text(std::istreambuf_iterator<char>(from), {});
  ojson ops = ojson::parse(text, nullptr, false);
  if (!ops.is_array()) throw std::runtime_error((file == "-" ? "the input" : file) + " is not a JSON array of ops");
  return ops;
}

// One change to a results file, which leaves one mark: its title and description, its data by ops, or a mark undone.
int edit(Client& c, const std::string& path, const Options& opt, const std::string& number, bool json_out) {
  ojson body = {{"app", "paperboat"}, {"app_version", PAPERBOAT_VERSION}};
  if (opt.contains("--note")) body["note"] = opt.at("--note");
  std::map<std::string, std::string> query = {{"path", path}};
  ojson answer;
  if (opt.contains("--undo")) {
    if (!number.empty()) query["edit"] = number;
    answer = c.change("POST", "undo", query, body);
  } else if (opt.contains("--ops")) {
    if (opt.contains("--summary")) body["summary"] = opt.at("--summary");
    body["ops"] = ops_from(opt.at("--ops"));
    answer = c.change("POST", "edit", query, body);
  } else {
    if (opt.contains("--title")) body["title"] = opt.at("--title");
    if (opt.contains("--description")) body["description"] = opt.at("--description");
    answer = c.change("PATCH", "file", query, body);
  }
  if (json_out) {
    std::cout << answer.dump(2) << "\n";
    return 0;
  }
  if (answer["edit"].get<int>() == 0) {
    std::cout << path << ": nothing to change\n";
    return 0;
  }
  const ojson& mark = answer["mark"];
  std::cout << path << ": edit " << answer["edit"].get<int>() << " (" << text(mark.value("what", ojson("data"))) << ")";
  if (mark.contains("summary")) std::cout << " " << text(mark["summary"]);
  std::cout << "\n";
  return 0;
}

// `shown`: what stands before each path for a reader here, when the folder listed is not beneath this one.
int find(Client& c, const std::string& dir, const Options& opt, const std::string& shown, bool json_out) {
  std::map<std::string, std::string> query;
  if (!dir.empty()) query["dir"] = dir;
  for (const char* name : {"kind", "app", "source", "since", "until", "state"})
    if (const auto at = opt.find(std::string("--") + name); at != opt.end()) query[name] = at->second;
  for (const char* name : {"edited", "deep"})
    if (opt.contains(std::string("--") + name)) query[name] = "true";
  const ojson r = c.get("find", std::move(query));
  if (json_out) {
    std::cout << r.dump(2) << "\n";
    return 0;
  }
  if (r["files"].empty()) {
    std::cout << "no .pbr files\n";
    return 0;
  }
  std::vector<std::vector<std::string>> rows;
  for (const auto& f : r["files"])
    rows.push_back({shown + text(f["path"]), text(f.value("state", ojson())) + (f["edited"].get<bool>() ? ", edited" : ""),
                    text(f["created"]), text(f["origin"].value("app", ojson())), text(f.value("title", ojson("")))});
  table({"FILE", "STATE", "CREATED", "APP", "TITLE"}, rows);
  return 0;
}

// Paperboat never writes into a hub's own folder, and a change asked for by its path is no way round that. A folder that
// only has the name, such as one its home is in, is no hub's.
void not_in_hub_folder(const std::string& file) {
  std::error_code ec;
  const fs::path real = fs::weakly_canonical(fs::absolute(file), ec);
  const fs::path at = ec ? fs::absolute(file).lexically_normal() : real;
  for (fs::path dir = at.parent_path(); dir != dir.parent_path(); dir = dir.parent_path())
    if (dir.filename() == ".paperboat" && is_hub(dir.parent_path()))
      throw std::runtime_error(file + " is in .paperboat/, where nothing is changed by hand");
}

// The deepest folder that holds both.
fs::path common(const fs::path& a, const fs::path& b) {
  fs::path out;
  for (auto i = a.begin(), j = b.begin(); i != a.end() && j != b.end() && *i == *j; ++i, ++j) out /= *i;
  return out;
}

// `file` as a request names it from `root`, where the service opens it by that name: no hidden folder or file on the way.
// The links on the way are followed before this.
std::optional<std::string> named(const fs::path& file, const fs::path& root) {
  const fs::path rel = file.lexically_relative(root);
  for (const auto& name : rel)
    if (name.string().starts_with(".")) return std::nullopt;
  std::string path = rel.generic_string();
  if (path.size() > pbrd::Limits{}.path_bytes || pbr::path_problem(path)) return std::nullopt;
  return path;
}

std::string extension_of(const fs::path& file) {
  std::string e = file.extension().string();
  for (auto& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return e;
}

// Writes `file` whole or not at all: `fill` writes a part file beside it, which takes its name once that returns.
void write_file(const fs::path& file, const std::function<void(std::ostream&)>& fill) {
  const pbr::Beneath whole = pbr::Beneath::to_write(file), part = whole.beside("." + std::to_string(::getpid()) + ".export");
  std::ofstream out;
  try {
    out = part.write();
  } catch (const pbr::Refused&) {
    throw;
  } catch (const std::exception&) {
    throw std::runtime_error("cannot write " + file.string());
  }
  try {
    fill(out);
    out.close();
    if (!out.good()) throw std::runtime_error("cannot write " + file.string());
    try {
      part.rename(whole);
    } catch (const std::exception&) {
      throw std::runtime_error("cannot write " + file.string());
    }
  } catch (...) {
    const bool full = !out.good();  // a write that failed stops the stream: that is what went wrong
    part.remove();
    if (full) throw std::runtime_error("cannot write " + file.string());
    throw;
  }
}

// --signals as the route takes a list (api.md 1.3): each id's % and commas encoded. A comma inside brackets or
// parentheses is the id's own, as in a matrix element's R[1,1] and in x(1,2).
std::string listed_signals(std::string_view typed) {
  std::string out;
  int depth = 0;
  for (const char c : typed) {
    if (c == '[' || c == '(') ++depth;
    else if ((c == ']' || c == ')') && depth > 0) --depth;
    if (c == '%') out += "%25";
    else if (c == ',' && depth > 0) out += "%2C";
    else out += c;
  }
  return out;
}

// GET export: written where --out says, or a CSV to the output.
int export_file(Client& c, const std::string& path, const std::string& file, const Options& opt, bool json_out) {
  const fs::path out = opt.contains("--out") ? fs::absolute(opt.at("--out")).lexically_normal() : fs::path();
  std::string as = opt.contains("--as") ? opt.at("--as") : std::string();
  if (as.empty() && !out.empty() && !extension_of(out).empty()) as = extension_of(out).substr(1);
  if (as.empty()) as = "csv";
  if (out.empty() && as != "csv") throw std::runtime_error("a ." + as + " is written to a file: name it with --out");
  std::error_code ec;
  if (!out.empty() && (out == fs::absolute(file).lexically_normal() || fs::equivalent(out, file, ec)))
    throw std::runtime_error("an export is a new file: --out is not the file exported");
  std::map<std::string, std::string> query = {{"path", path}, {"as", as}};
  for (const auto& [flag, key] : {std::pair{"--signals", "signals"}, std::pair{"--from", "from"}, std::pair{"--to", "to"}})
    if (opt.contains(flag)) query[key] = opt.at(flag);
  if (query.contains("signals")) query["signals"] = listed_signals(query["signals"]);
  if (as == "pbr") query["app"] = "paperboat";
  auto into = [&](std::ostream& to) {
    return c.fetch("export", query, [&to](std::string_view s) {
      to.write(s.data(), static_cast<std::streamsize>(s.size()));
      return to.good();
    });
  };
  if (out.empty()) {
    into(std::cout);
    return 0;
  }
  std::uint64_t bytes = 0;
  write_file(out, [&](std::ostream& to) { bytes = into(to); });
  if (json_out) std::cout << ojson{{"path", out.string()}, {"bytes", bytes}}.dump(2) << "\n";
  else std::cout << opt.at("--out") << ": " << bytes << " bytes\n";
  return 0;
}

// POST import: a CSV or a dsres results file made a .pbr beside it or where --out says. A CSV is given by its name, so that
// it is read where it is, in blocks; one the service can't name (in a hidden folder) is sent as it is, as a dsres file is.
int convert(Client& c, const std::string& input, const Options& opt, bool json_out) {
  const fs::path in = fs::absolute(input).lexically_normal();
  const std::string extension = extension_of(in);
  if (extension != ".csv" && extension != ".mat") throw std::runtime_error("convert takes a .csv or a .mat file");
  std::error_code ec;
  if (!fs::is_regular_file(in, ec)) throw std::runtime_error("cannot read " + input);
  fs::path out = opt.contains("--out") ? fs::absolute(opt.at("--out")).lexically_normal() : fs::path(in).replace_extension(".pbr");
  if (!opt.contains("--out") && fs::exists(fs::symlink_status(out, ec)))
    throw std::runtime_error(out.filename().string() + " is there: name another with --out");
  not_in_hub_folder(out.string());
  const fs::path init = opt.contains("--init") ? fs::absolute(opt.at("--init")).lexically_normal() : fs::path();
  if (!init.empty() && extension != ".mat") throw std::runtime_error("--init goes with a .mat file");
  std::map<std::string, std::string> query = {{"as", extension.substr(1)},
                                              {"title", opt.contains("--title") ? opt.at("--title") : in.stem().string()},
                                              {"app", "paperboat"}};
  // the service writes and reads in one folder: the one that holds what is written and what it reads by name
  fs::path root;
  std::string bytes;
  std::optional<std::string> from, target;
  if (extension == ".csv") {
    const fs::path real = fs::canonical(in), made = fs::weakly_canonical(out.parent_path()) / out.filename();
    root = common(real.parent_path(), made.parent_path());
    from = named(real, root);
    target = named(made, root);
  }
  if (from && target) {
    query["from"] = *from;
    query["target"] = *target;
  } else {
    root = init.empty() ? out.parent_path() : common(out.parent_path(), init.parent_path());
    std::ifstream file(in, std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(file), {});
    if (!file.good() && !file.eof()) throw std::runtime_error("cannot read " + input);
    query["target"] = out.lexically_relative(root).generic_string();
    if (!init.empty()) query["init"] = init.lexically_relative(root).generic_string();
  }
  // more than the service takes as a body is converted here, as a folder it can't open is
  if (bytes.size() > pbrd::Limits{}.upload_bytes) c.stay_alone();
  c.open_root(root, true);
  const ojson head = c.upload("import", std::move(query), std::move(bytes),
                              extension == ".csv" ? "text/csv" : "application/octet-stream");
  if (json_out) std::cout << head.dump(2) << "\n";
  else std::cout << (opt.contains("--out") ? opt.at("--out") : out.string()) << ": made of " << input << "\n";
  return 0;
}

}  // namespace

int run(const std::string& sub, const std::vector<std::string>& args, const Options& opt, bool json_out,
        const fs::path& control_socket) {
  const std::string first = args.empty() ? std::string() : args[0];
  if (sub == "edit") not_in_hub_folder(first);
  if (sub == "export" && opt.contains("--out")) not_in_hub_folder(opt.at("--out"));
  Client c(control_socket);
  if (sub == "convert") return convert(c, first, opt, json_out);
  if (sub == "kinds") return kinds(c, json_out);
  if (sub == "find") {
    // the folder listed, as this one's when it is beneath it
    auto [root, dir] = first.empty() ? std::pair<fs::path, std::string>{fs::current_path(), ""} : place(first);
    if (dir == ".") dir.clear();
    std::string shown;
    if (!first.empty() && root != fs::current_path()) {
      root /= dir;  // its own root, so that the folder's name is no part of the paths
      dir.clear();
      shown = (fs::path(first) / "").generic_string();
    }
    c.open_root(root, false);
    return find(c, dir, opt, shown, json_out);
  }
  auto [root, path] = place(first);
  const std::string shown = path;
  if (sub == "inspect")
    if (const auto hub = in_hub(first)) std::tie(root, path) = *hub;
  c.open_root(root, sub == "edit");
  if (sub == "edit") return edit(c, path, opt, args.size() > 1 ? args[1] : std::string(), json_out);
  if (sub == "inspect") return inspect(c, path, first, shown, json_out);
  if (sub == "export") return export_file(c, path, first, opt, json_out);
  return check(c, path, json_out);
}

}  // namespace paperboat::pbr_cli
