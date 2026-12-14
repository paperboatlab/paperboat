// `paperboat pbr inspect | check | kinds` (docs/pbr/api.md 2.10): through paperboatd's pbr service when it runs, else
// the same routes in this process, through the library alone (the plan's open question 7, settled: CI and scripts need
// no daemon). Either way the answers are the routes', and --json prints them.
#include "pbr.hpp"

#include "paperboat/control.hpp"
#include "service.hpp"

#include <httplib.h>

#include <iostream>
#include <optional>
#include <stdexcept>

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

  void open_root(const fs::path& dir) {
    if (socket_) {
      try {
        const auto r = call({.method = "POST",
                             .route = "roots",
                             .headers = {{"paperboat-pbr", "0"}},
                             .body = ojson{{"dir", dir.string()}, {"write", false}}.dump()});
        if (r.status == 200) {
          root_ = ojson::parse(r.body).at("root").get<std::string>();
          return;
        }
      } catch (const std::exception&) {
      }
      socket_.reset();  // the service didn't answer: the library alone
    }
    root_ = alone_.add_root(dir);
  }

  // A route's answer as JSON; its error as a refusal in the service's own words.
  ojson get(const std::string& route, std::map<std::string, std::string> query = {}) {
    if (!root_.empty()) query["root"] = root_;
    const pbrd::Response r = call({.method = "GET", .route = route, .query = std::move(query)});
    ojson j;
    try {
      j = ojson::parse(r.status == 200 ? r.read_all() : r.body);
    } catch (const ojson::exception&) {
      throw std::runtime_error("the pbr service's answer to " + route + " is not JSON");
    }
    if (r.status != 200) {
      const auto& e = j.contains("error") ? j["error"] : ojson::object();
      throw std::runtime_error(e.value("message", "the pbr service refused " + route));
    }
    return j;
  }

  bool through_service() const { return socket_.has_value(); }

 private:
  pbrd::Response call(const pbrd::Request& r) {
    if (!socket_) return alone_.handle(r);
    httplib::Client http(*socket_);
    http.set_address_family(AF_UNIX);
    http.set_read_timeout(std::chrono::seconds(120));
    httplib::Headers headers;
    for (const auto& [k, v] : r.headers) headers.emplace(k, v);
    httplib::Params params(r.query.begin(), r.query.end());
    const std::string path = "/pbr/0/" + r.route;
    httplib::Result res = r.method == "GET"    ? http.Get(path, params, headers)
                          : r.method == "POST" ? http.Post(path + "?" + httplib::detail::params_to_query_str(params), headers,
                                                           r.body, "application/json")
                                               : http.Delete(path, headers);
    if (!res) throw std::runtime_error("the pbr service on " + *socket_ + " didn't answer: " + httplib::to_string(res.error()));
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

int inspect(Client& c, const std::string& path, bool json_out) {
  const ojson head = c.get("head", {{"path", path}});
  const ojson parts = c.get("parts", {{"path", path}});
  const ojson state = c.get("state", {{"path", path}});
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
  std::cout << path << ": " << text(head["label"]) << " (" << text(head["kind"]) << " " << text(head["kind_version"])
            << ", container " << text(head["version"]) << "), " << text(head["state"]) << ", " << text(head["form"]) << ", "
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

}  // namespace

int run(const std::string& sub, const std::string& file, bool json_out, const fs::path& control_socket) {
  Client c(control_socket);
  if (sub == "kinds") return kinds(c, json_out);
  const auto [root, path] = place(file);
  c.open_root(root);
  if (sub == "inspect") return inspect(c, path, json_out);
  return check(c, path, json_out);
}

}  // namespace paperboat::pbr_cli
