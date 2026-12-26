// The CLI against its registry: the real binary, a home of its own, no daemon needed.

#include "paperboat/backend.hpp"
#include "paperboat/control.hpp"
#include "paperboat/process.hpp"
#include "paperboat/trash/trash.hpp"
#include "said.hpp"
#include "text.hpp"
#include "update.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <nlohmann/json.hpp>
#include <toml++/toml.hpp>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <sstream>
#include <random>
#include <regex>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
#include <future>
#include <atomic>

#ifndef _WIN32
#include <unistd.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <stdlib.h>
#include <csignal>
#endif

using namespace paperboat;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::EndsWith;
using Catch::Matchers::StartsWith;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

// An app's stand-in server, and the tests' own HTTP servers: neither looks up its address's name before it listens, as
// python's http.server does (HTTPServer.server_bind: socket.getfqdn), which on a macOS runner outlasted the 30 s app open
// waits for an app's port (the v0.6.0 tag's run): tests/stand_in_server.py
#define STAND_IN_SERVER PAPERBOAT_SOURCE_DIR "/tests/stand_in_server.py"
#define NO_LOOKUP_SERVER "class NoLookupServer(socketserver.TCPServer):\n  allow_reuse_address = True\n"

const fs::path kHome = fs::temp_directory_path() / ("pb-cli-test-" + std::to_string(std::random_device{}()));

// A Mac's tar puts a `._` file beside each member that has extended attributes, so an archive a test makes would hold
// more than its one folder (pb#776). This leaves them out; GNU tar doesn't read it.
[[maybe_unused]] const int kPlainArchives = ::setenv("COPYFILE_DISABLE", "1", 1);

// The data folder a test's command line reads, `data` or an empty one, always with an index list of its own: the shipped
// indexes.toml is paperboatlab's on GitHub, never read by a test. The other data files not in it are the build's.
// Every start of the CLI names it, a script's too.
std::string data_dir(const fs::path& data = {}) {
  const fs::path dir = data.empty() ? kHome / "no-indexes" : data;
  fs::create_directories(dir);  // each time: tests remove kHome
  if (!fs::exists(dir / "indexes.toml")) std::ofstream(dir / "indexes.toml") << "";
  return dir.string();
}

ProcessResult cli(std::vector<std::string> args, const fs::path& data = {}, std::vector<std::pair<std::string, std::string>> env = {},
                  const fs::path& cwd = {}) {
  args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
  env.insert(env.end(), {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()}, {"XDG_DATA_HOME", (kHome / "xdg").string()}, {"PAPERBOAT_LAUNCHER_SOCKET", ""},
                         // never GitHub: a test that reached it cached the real paperboat-examples for the next one (an
                         // example's id is looked up there too); a test that wants a GitHub names its own
                         {"PAPERBOAT_GITHUB_API", "file:///nowhere"},  // never a running Launcher's (a test's own, given first, wins)
                         {"PAPERBOAT_TOOL_DIRS", ""}});  // PATH as the test gives it, on macOS too: no /opt/homebrew/bin after it
  env.emplace_back("PAPERBOAT_DATA_DIR", data_dir(data));
  // longer than the 30 s app open waits for an app's port: a server that never listens is said by the CLI, with its log
  auto r = ProcessRunner::run_sync(args, cwd, env, std::chrono::seconds(45));
  if (r.timed_out) {  // its test sees no output at all: which call it was goes to stderr
    static std::mutex m;
    const std::lock_guard lock(m);
    std::cerr << "paperboat";
    for (std::size_t i = 1; i < args.size(); ++i) std::cerr << " " << args[i];
    std::cerr << ": killed after 45 s; its stderr: " << r.stderr_text << "\n";
  }
  // why paperboatd didn't start is in its log, which goes with kHome
  constexpr std::string_view kNoDaemon = "paperboatd did not start; see ";
  if (const auto at = r.stderr_text.find(kNoDaemon); at != std::string::npos) {
    const auto from = at + kNoDaemon.size();
    std::ifstream in(r.stderr_text.substr(from, r.stderr_text.find('\n', from) - from));
    const std::string log((std::istreambuf_iterator<char>(in)), {});
    static std::mutex m;
    const std::lock_guard lock(m);
    std::cerr << "paperboatd did not start; the end of its log:\n"
              << log.substr(log.size() - std::min<std::size_t>(log.size(), 4000)) << "\n";
  }
  return r;
}

// An index with a toolkit package of each name, as paperboatlab's has its toolkits, and `data`'s indexes.toml naming it.
void toolkit_index(const fs::path& data, std::initializer_list<std::string> names) {
  const fs::path idx = data / "toolkit-index";
  for (const std::string& n : names) {
    fs::create_directories(idx / "packages" / n);
    const std::string repo = "https://github.com/paperboatlab/simplicial-toolkit-" + n + ".git";
    std::ofstream(idx / "packages" / n / "1.0.0.toml")
        << "paperboat-package = 1\n[package]\nname = \"" << n << "\"\nversion = \"1.0.0\"\ndescription = \"" << n << "\"\nrepo = \"" << repo
        << "\"\n[[addon]]\nkind = \"toolkit\"\nname = \"" << n << "\"\nsource = { git = \"" << repo << "\", tag = \"v1.0.0\", commit = \""
        << std::string(40, '1') << "\" }\nprovides = [\"" << n << "_block\"]\n";
  }
  std::ofstream(idx / "index.toml") << "paperboat-index = 1\nname = \"kits\"\n";
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"kits\"\nsource = \"" << idx.generic_string() << "\"\n";
}

}  // namespace

TEST_CASE("help lists every command of the registry", "[cli]") {
  const auto r = cli({"help"});
  REQUIRE(r.ok());
  const toml::table reg = toml::parse_file(std::string(PAPERBOAT_SOURCE_DIR) + "/src/cli/commands.toml");
  int n = 0;
  for (const auto& node : *reg["command"].as_array()) {
    const auto& c = *node.as_table();
    if (c["tui"].value_or(false)) continue;
    CHECK_THAT(r.stdout_text, ContainsSubstring(c["name"].value_or(std::string())));
    ++n;
  }
  CHECK(n > 20);
  const auto j = json::parse(cli({"help", "--json"}).stdout_text);
  CHECK(j.size() == reg["command"].as_array()->size());  // the TUI's own commands too
}

TEST_CASE("share says what --run-code gives", "[cli]") {
  const auto help = cli({"help", "share"});
  REQUIRE(help.ok());
  CHECK_THAT(help.stdout_text, ContainsSubstring("paperboat share [<hub folder>]\n"));
  CHECK_THAT(help.stdout_text, ContainsSubstring("guests may run any code on this computer, as your user.\n"));
  CHECK(cli({"share", "--run-code"}).exit_code == 2);
}

namespace {

// `paperboat share` from a folder of its own, with the apps as if installed, a hub "Furuta Lab", and stand-ins for the
// share server, Node, systemctl and loginctl (a test never reaches this computer's systemd). The server answers on the
// service's socket and writes down what it was asked; a file of that folder changes how the stand-ins answer. It ends
// itself after a minute, whatever happens.
struct ShareStandIn {
  const fs::path own = kHome / "s", hub = own / "Furuta Lab";

  // a folder that the command takes for a hub
  static void make_hub(const fs::path& folder) {
    fs::create_directories(folder / ".paperboat");
    std::ofstream(folder / ".paperboat" / "hub.toml") << "id = \"h_furuta\"\nname = \"Furuta Lab\"\n";
  }

  ShareStandIn() {
    for (const auto& dir : {own / "bin", own / "stubs", own / "share/paperboat/share", own / "home", own / "paperboat/apps"}) fs::create_directories(dir);
    make_hub(hub);
    for (const char* app : {"malachite", "julix", "simplicial", "articula"}) std::ofstream(own / "paperboat/apps" / (std::string(app) + ".toml")) << "version = \"1.0.0\"\n";
    fs::copy_file(std::string(PAPERBOAT_BIN_DIR) + "/paperboat", own / "bin" / "paperboat", fs::copy_options::overwrite_existing);
    std::ofstream(own / "share/paperboat/share/main.mjs") << "";
    std::ofstream(own / "server.py") << R"py(import http.server, json, os, signal, socket, socketserver, struct, sys, time
own = os.environ['FAKE_OWN']
def said(name):
    with open(os.path.join(own, name)) as f: return f.read()
run = os.environ.get('PAPERBOAT_RUNTIME_DIR') or os.path.join(os.environ['XDG_RUNTIME_DIR'], 'paperboat')
sock = os.path.join(run, 'share.sock')
runs = 'systemd' if os.environ.get('PAPERBOAT_SHARE_UNIT') else 'terminal'
signal.alarm(60)
hubs = []
def has(name): return os.path.exists(os.path.join(own, name))
def asked(line):
    with open(os.path.join(own, 'asked'), 'a') as f: f.write(line + '\n')
def stop(handler, flag):  # the signal in `flag` to the command that asks, while it waits for the answer
    if not has(flag): return
    peer = handler.request.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize('3i'))
    os.kill(struct.unpack('3i', peer)[0], int(said(flag)))
    time.sleep(1)
def own_id(folder):  # with `own-ids`, a hub goes by the id its folder has, as the service's do
    if not has('own-ids'): return None
    with open(os.path.join(folder, '.paperboat', 'hub.toml')) as f: return f.readline().split('"')[1]
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def answer(self, status, body=None):
        data = b'' if body is None else json.dumps(body).encode()
        self.send_response(status)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)
    def do_GET(self):
        shown = hubs
        if has('starting'):  # for as many answers as it says
            left = int(said('starting')) - 1
            if left: open(os.path.join(own, 'starting'), 'w').write(str(left))
            else: os.unlink(os.path.join(own, 'starting'))
            shown = [dict(h, running=False) for h in hubs]
        self.answer(200, {'version': 1, 'paperboat': '0.0.0' if has('old') else os.environ['PAPERBOAT_SHARE_VERSION'], 'service': runs, 'hubs': shown})
    def do_POST(self):
        sent = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        if self.path.endswith('/host-link'):
            asked('POST ' + self.path)
            stop(self, 'signal-link')
            if has('no-link'): return self.answer(409, {'error': "there is no link"})
            joined = int(open(os.path.join(own, 'joined')).read()) if has('joined') else 0
            self.answer(200, {'link': 'https://example.test/join#AAAA-BBBB-CCCC', 'until': '2030-01-01T00:00:00.000Z', 'people': joined})
            if has('once'): self.server.done = True
            return
        body = json.loads(sent)
        if self.path == '/address':  # `address`: the answers before the address is there, one for each time it is asked
            asked('POST /address %s %s' % (body['open'], body['name']))
            if has('no-address'): return self.answer(409, {'error': said('no-address')})
            steps = json.loads(said('address')) if has('address') else []
            if steps:
                open(os.path.join(own, 'address'), 'w').write(json.dumps(steps[1:]))
                return self.answer(200, steps[0])
            return self.answer(200, {'state': 'ready', 'address': 'https://example.test', 'account': 'mika@example.com'})
        asked('POST %s %s %s' % (self.path, body['open'], body['folder']))
        with open(os.path.join(own, 'path'), 'w') as f: f.write(body.get('path', ''))
        if has('hangup'):
            self.close_connection = True
            return
        stop(self, 'signal')
        if has('slow'): time.sleep(2)
        if has('refuse'): return self.answer(409, {'error': "an app didn't start"})
        if has('refuse-open') and body['open'] == said('refuse-open'): return self.answer(409, {'error': 'Tailscale waits for you'})
        id = own_id(body['folder'])
        known = [h for h in hubs if h['folder'] == body['folder'] or h['id'] == id]
        if not known:
            hubs.append({'id': id or 'h_%d' % len(hubs), 'address': 'https://example.test', 'running': True})
            known = hubs[-1:]
        known[0].update(name=os.path.basename(body['folder']), folder=body['folder'], open=body['open'])
        self.answer(200, {k: known[0][k] for k in ('id', 'name', 'address')})
    def do_DELETE(self):
        asked('DELETE ' + self.path)
        gone = self.path.split('/')[2:]
        hubs[:] = [h for h in hubs if gone and h['id'] != gone[0]]
        self.answer(204)
        if not hubs: self.server.done = True
os.makedirs(run, exist_ok=True)
if has('slow-start'): time.sleep(2)
if os.path.exists(sock): os.unlink(sock)
server = socketserver.UnixStreamServer(sock, H)
server.done = False
with open(os.path.join(own, 'pid'), 'w') as f: f.write(str(os.getpid()))
with open(os.path.join(own, 'socket'), 'w') as f: f.write(sock)
asked('serve ' + sys.argv[-1])
while not server.done: server.handle_request()
os.unlink(sock)
)py";
    stub("node", "exec python3 \"$FAKE_OWN/server.py\" \"$@\"\n");
    // `restart` runs what the unit's ExecStart does, apart from the caller, after ending the one that ran
    stub("systemctl",
         "echo \"$*\" >> \"$FAKE_OWN/systemctl\"\nshift\ncase \"$1\" in\n"
         "  show|cat) [ ! -e \"$FAKE_OWN/no-systemd\" ] ;;\n"
         "  is-active) [ -e \"$FAKE_OWN/active\" ] ;;\n"
         "  is-failed) exit 1 ;;\n"
         "  restart) [ -f \"$FAKE_OWN/old\" ] && kill \"$(cat \"$FAKE_OWN/pid\")\"; rm -f \"$FAKE_OWN/old\"\n"
         "    PAPERBOAT_SHARE_UNIT=1 setsid \"$FAKE_OWN/bin/paperboat\" share --serve </dev/null >/dev/null 2>&1 & ;;\n"
         "  disable) [ -f \"$FAKE_OWN/pid\" ] && kill \"$(cat \"$FAKE_OWN/pid\")\" 2>/dev/null; exit 0 ;;\n"
         "  *) exit 0 ;;\nesac\n");
    stub("loginctl",
         "echo \"$*\" >> \"$FAKE_OWN/loginctl\"\ncase \"$2\" in\n"
         "  show-user) if [ -e \"$FAKE_OWN/lingers\" ]; then echo Linger=yes; else echo Linger=no; fi ;;\n"
         "  *) [ ! -e \"$FAKE_OWN/no-linger\" ] ;;\nesac\n");
    // a person at a terminal: waits for what is shown, types, and says what was shown, without the cursor's moves
    std::ofstream(own / "person.py") << R"py(import json, os, pty, re, select, sys, time
steps, command = json.loads(sys.argv[1]), sys.argv[2:]
pid, terminal = pty.fork()
if pid == 0:
    os.execv(command[0], command)
shown, seen, end = b'', 0, time.time() + 40
def more():
    global shown
    if not select.select([terminal], [], [], max(0, end - time.time()))[0]:
        os.kill(pid, 9)
        sys.exit('nothing came: ' + shown.decode(errors='replace'))
    try:
        read = os.read(terminal, 4096)
    except OSError:
        read = b''
    shown += read
    return bool(read)
def asked(line):
    try:
        with open(os.path.join(os.environ['FAKE_OWN'], 'asked')) as f: return line in f.read()
    except OSError:
        return False
for wait, typed in steps:
    # words on the terminal, or ('asked:…') a request the stand-in server got
    while wait.startswith('asked:') and not asked(wait[6:]) and time.time() < end:
        time.sleep(0.05)
    while not wait.startswith('asked:') and wait.encode() not in shown[seen:]:
        if not more(): sys.exit('ended early: ' + shown.decode(errors='replace'))
    seen = len(shown)
    time.sleep(0.1)
    os.write(terminal, typed.encode())
while more(): pass
status = os.waitpid(pid, 0)[1]
sys.stdout.write(re.sub(r'\x1b\[[0-9;?]*[A-Za-z]|\r', '', shown.decode()))
sys.exit(os.waitstatus_to_exitcode(status))
)py";
  }

  ~ShareStandIn() { fs::remove_all(own); }

  void stub(const std::string& name, const std::string& body) const {
    std::ofstream(own / "stubs" / name) << "#!/bin/sh\n"
                                        << body;
    fs::permissions(own / "stubs" / name, fs::perms::owner_all);
  }

  void flag(const std::string& name) const { std::ofstream(own / name) << ""; }

  /** `typed`: run at a terminal, a person typing each once its words are shown. `more`: what its environment has beside. */
  ProcessResult run(std::vector<std::string> args, const json& typed = nullptr, const std::vector<std::pair<std::string, std::string>>& more = {}) const {
    args.insert(args.begin(), (own / "bin" / "paperboat").string());
    if (!typed.is_null()) args.insert(args.begin(), {"python3", (own / "person.py").string(), typed.dump()});
    std::vector<std::pair<std::string, std::string>> env = {{"PATH", (own / "stubs").string() + ":" + std::getenv("PATH")},
                                                            {"FAKE_OWN", own.string()},
                                                            {"HOME", (own / "home").string()},
                                                            {"XDG_CONFIG_HOME", (own / "config").string()},
                                                            {"XDG_DATA_HOME", (own / "xdg").string()},
                                                            {"PAPERBOAT_HOME", (own / "paperboat").string()},
                                                            {"PAPERBOAT_RUNTIME_DIR", (own / "run").string()},
                                                            {"PAPERBOAT_DATA_DIR", data_dir()},
                                                            {"PAPERBOAT_GITHUB_API", "file:///nowhere"},  // a missing app is never fetched
                                                            {"PAPERBOAT_TOOL_DIRS", ""},
                                                            {"PAPERBOAT_LAUNCHER_SOCKET", ""},
                                                            {"NO_COLOR", "1"}};
    for (const auto& [name, value] : more) {
      // the runner passes a name twice as two entries, and which one is read is the reader's choice
      std::erase_if(env, [&](const auto& set) { return set.first == name; });
      env.emplace_back(name, value);
    }
    return ProcessRunner::run_sync(args, {}, env, std::chrono::seconds(45));
  }

  fs::path list() const { return own / "paperboat" / "shared" / "hubs.json"; }

  // what a stand-in wrote down, "" when it was never asked
  std::string of(const std::string& name) const {
    std::ifstream in(own / name);
    return {std::istreambuf_iterator<char>(in), {}};
  }
};

}  // namespace

TEST_CASE("share runs in the terminal where the computer has no systemd for the user", "[cli]") {
  const ShareStandIn share;
  share.flag("no-systemd");
  share.flag("once");  // the server ends once it has answered: this command waits for it
  fs::remove(share.own / "paperboat/apps/julix.toml");  // and can't be installed here: the hub is shared without it
  const auto r = share.run({"share", share.hub.string(), "--open", "anywhere"});
  INFO(r.stderr_text);
  REQUIRE(r.exit_code == 0);
  CHECK(r.stdout_text ==
        "✓ https://example.test\n"
        "✓ Furuta Lab is running while this terminal stays open (Ctrl C ends it): this computer has no systemd for your user.\n"
        "Open this link on your own computer. It works once and makes you the host.\n\n  https://example.test/join#AAAA-BBBB-CCCC\n");
  CHECK_THAT(r.stderr_text, ContainsSubstring("Julix couldn't be installed, so the hub is shared without it"));
  // the terminal's own service, which keeps no list
  CHECK(share.of("asked") == "serve --terminal\nPOST /address anywhere Furuta Lab\nPOST /hubs anywhere " + fs::canonical(share.hub).string() + "\nPOST /hubs/h_0/host-link\n");
  CHECK(share.of("loginctl").empty());
  CHECK_THAT(share.of("systemctl"), !ContainsSubstring("enable"));
}

TEST_CASE("share refuses what it can't share", "[cli]") {
  const ShareStandIn share;
  const std::string hub = share.hub.string();
  const auto network = share.run({"share", hub, "--open", "network"});
  CHECK(network.exit_code == 1);
  CHECK_THAT(network.stderr_text, ContainsSubstring("--open takes anywhere or tailscale, not network"));
  CHECK_THAT(share.run({"share", hub, "--open", "public"}).stderr_text, ContainsSubstring("--open takes anywhere or tailscale, not public"));
  CHECK(share.run({"share", (share.own / "nowhere").string(), "--open", "anywhere"}).exit_code == 1);
  CHECK_THAT(share.run({"share", (share.own / "home").string(), "--open", "anywhere"}).stderr_text, ContainsSubstring("is not a hub"));
  // without a terminal nothing is asked
  CHECK_THAT(share.run({"share"}).stderr_text, ContainsSubstring("say which hub to share"));
  CHECK_THAT(share.run({"share", "--open", "anywhere"}).stderr_text, ContainsSubstring("say which hub to share"));
  CHECK_THAT(share.run({"share", "--name", "Pendulum"}).stderr_text, ContainsSubstring("say who may reach the hub"));
  CHECK_THAT(share.run({"share", "--name", "../x", "--open", "anywhere"}).stderr_text, ContainsSubstring("can't be a hub's name"));
  for (const auto& args : std::vector<std::vector<std::string>>{{"share", hub, "--open"},
                                                                {"share", "--name"},
                                                                {"share", hub, "--name", "Pendulum"},
                                                                {"share", hub, "--open", "anywhere", "--run-code"},
                                                                {"share", hub, "--json"},
                                                                {"share", "--stop", "--serve"},
                                                                {"share", "--stop", hub, hub},
                                                                {"share", hub, "--serve"}})
    CHECK(share.run(args).exit_code == 2);
  // an app that is needed and can't be installed: nothing is made or started
  fs::remove(share.own / "paperboat/apps/malachite.toml");
  const auto missing = share.run({"share", "--name", "Pendulum", "--open", "anywhere"});
  CHECK(missing.exit_code == 1);
  CHECK_THAT(missing.stderr_text, ContainsSubstring("Malachite couldn't be installed"));
  CHECK_FALSE(fs::exists(share.own / "home/Hubs"));
  CHECK(share.of("asked").empty());  // nothing was started
  CHECK_THAT(share.of("systemctl"), !ContainsSubstring("enable"));
}

#ifdef __linux__
TEST_CASE("share switches the user's service on, says who is in, and --stop switches it off", "[cli]") {
  const ShareStandIn share;
  const fs::path second = share.own / "home/Hubs/Pendulum";
  const auto first = share.run({"share", share.hub.string(), "--open", "tailscale"});
  INFO(first.stderr_text);
  REQUIRE(first.exit_code == 0);
  CHECK(first.stdout_text ==
        "✓ https://example.test\n✓ Furuta Lab is running, and starts again with this computer.\n"
        "Open this link on your own computer. It works once and makes you the host.\n\n"
        "  https://example.test/join#AAAA-BBBB-CCCC\n");
  CHECK_THAT(share.of("systemctl"), ContainsSubstring("--user daemon-reload\n--user enable paperboat-share.service\n--user restart paperboat-share.service\n"));
  CHECK_THAT(share.of("loginctl"), ContainsSubstring("--no-ask-password enable-linger "));
  CHECK(share.of("path").starts_with((share.own / "stubs").string() + ":"));  // for the apps the service starts
  const std::string drop_in = share.of("config/systemd/user/paperboat-share.service.d/environment.conf");
  CHECK_THAT(drop_in, ContainsSubstring("[Service]\nEnvironment=\"PATH=" + (share.own / "stubs").string() + ":"));
  CHECK_THAT(drop_in, ContainsSubstring("Environment=\"PAPERBOAT_HOME=" + (share.own / "paperboat").string() + "\"\n"));

  // --name makes the hub in ~/Hubs and joins the service that runs, which isn't started again
  share.flag("no-linger");
  const auto made = share.run({"share", "--name", "Pendulum", "--open", "anywhere", "--json"});
  INFO(made.stderr_text);
  REQUIRE(made.exit_code == 0);
  CHECK(json::parse(made.stdout_text) == json{{"id", "h_1"}, {"name", "Pendulum"}, {"url", "https://example.test/h/h_1/"}, {"link", "https://example.test/join#AAAA-BBBB-CCCC"}, {"until", "2030-01-01T00:00:00.000Z"}, {"people", 0}, {"service", "systemd"}});
  CHECK(fs::exists(second / ".paperboat/hub.toml"));
  const std::string calls = share.of("systemctl");
  CHECK(calls.find("--user restart") == calls.rfind("--user restart"));

  // typed again: who is in, and a new link for each hub; where lingering is refused, what that means
  std::ofstream(share.own / "joined") << "1";
  std::ofstream(share.own / "starting") << "3";  // a service that has just started: its hubs aren't served at once
  const auto again = share.run({"share"});
  INFO(again.stderr_text);
  REQUIRE(again.exit_code == 0);
  CHECK_THAT(again.stdout_text, ContainsSubstring("✓ Furuta Lab is running. 1 person has joined.\n"
                                                  "A link for another computer of yours. It works once and makes you the host there.\n\n"
                                                  "  https://example.test/join#AAAA-BBBB-CCCC\n\n✓ Pendulum is running. 1 person has joined.\n"));
  CHECK_THAT(again.stdout_text, ContainsSubstring("It runs while you are signed in here: an administrator keeps it running with loginctl enable-linger "));

  // one that an upgrade left running is started again
  share.flag("old");
  REQUIRE(share.run({"share", second.string(), "--open", "anywhere"}).exit_code == 0);
  CHECK(share.of("systemctl").find("--user restart") != share.of("systemctl").rfind("--user restart"));

  REQUIRE(share.run({"share", share.hub.string(), "--open", "anywhere"}).exit_code == 0);  // the new one holds Pendulum alone
  const auto unknown = share.run({"share", "--stop", share.own.string()});
  CHECK(unknown.exit_code == 1);
  CHECK_THAT(unknown.stderr_text, ContainsSubstring(share.own.filename().string() + " is not shared"));
  const auto one = share.run({"share", "--stop", second.string()});
  INFO(one.stderr_text);
  CHECK(one.stdout_text == "✓ Pendulum is no longer shared.\n");
  CHECK_THAT(share.of("systemctl"), !ContainsSubstring("disable"));
  const auto all = share.run({"share", "--stop", "--json"});
  INFO(all.stderr_text);
  CHECK(json::parse(all.stdout_text) == json{{"stopped", {"Furuta Lab"}}});
  CHECK_THAT(share.of("systemctl"), ContainsSubstring("--user disable --now paperboat-share.service\n"));
}

TEST_CASE("share asks for the hub and who may reach it, and Ctrl C leaves nothing half made", "[cli]") {
  const ShareStandIn share;
  const fs::path made = share.own / "home/Hubs/Pendulum";
  // Ctrl C at a question
  const auto at_name = share.run({"share"}, json::array({json::array({"Enter  next", "Pen\x03"})}));
  INFO(at_name.stdout_text);
  CHECK(at_name.exit_code == 130);
  CHECK_THAT(at_name.stdout_text, ContainsSubstring("^C"));
  CHECK_FALSE(fs::exists(share.own / "home/Hubs"));
  CHECK(share.of("asked").empty());
  // Ctrl C while the service starts, or while it shares the hub: the share is taken back, and the hub made for it
  const auto answers = [](std::initializer_list<std::pair<const char*, const char*>> steps) {
    json typed = json::array();
    for (const auto& [wait, keys] : steps) typed.push_back(json::array({wait, keys}));
    return typed;
  };
  const auto nothing_left = [&](const ProcessResult& r) {
    INFO(r.stdout_text);
    CHECK(r.exit_code == 130);
    CHECK_FALSE(fs::exists(made));
    CHECK_THAT(share.of("systemctl"), ContainsSubstring("--user disable --now paperboat-share.service\n"));
    const std::string lingering = share.of("loginctl");
    CHECK((lingering.find(" enable-linger ") == std::string::npos) == (lingering.find(" disable-linger ") == std::string::npos));
    CHECK_THAT(share.run({"hub", "list"}).stdout_text, !ContainsSubstring("Pendulum"));
    fs::remove(share.own / "systemctl");
    fs::remove(share.own / "loginctl");
  };
  share.flag("slow-start");
  nothing_left(share.run({"share"}, answers({{"Enter  next", "Pendulum\r"}, {"Enter  share", "\r"}, {"Starting Pendulum", "\x03"}})));
  CHECK_THAT(share.of("asked"), !ContainsSubstring("POST"));
  fs::remove(share.own / "slow-start");
  share.flag("slow");
  nothing_left(share.run({"share"}, answers({{"Enter  next", "Pendulum\r"}, {"Enter  share", "\r"}, {"asked:POST /hubs", "\x03"}})));
  fs::remove(share.own / "slow");
  // answered: the name as typed, the second choice
  const auto r = share.run({"share"}, answers({{"Enter  next", "Pendulum"}, {"Pendulum", "\r"}, {"Enter  share", "\x1b[B"}, {"● people in your", "\r"}}));
  INFO(r.stdout_text);
  REQUIRE(r.exit_code == 0);
  CHECK_THAT(r.stdout_text, ContainsSubstring("Hub      Pendulum\nFolder   ~/Hubs/Pendulum\nOpen to  people in your Tailscale network\n"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("✓ Pendulum is running, and starts again with this computer.\n"));
  CHECK_THAT(share.of("asked"), ContainsSubstring("POST /hubs tailscale " + fs::canonical(made).string() + "\n"));
  REQUIRE(share.run({"share", "--stop"}).exit_code == 0);
}
#endif

TEST_CASE("share says once what Tailscale wants of you, and waits for it", "[cli]") {
  const ShareStandIn share;
  const std::string sign_in = "https://login.tailscale.com/a/1f3c", funnel = "https://login.tailscale.com/f/funnel?node=1";
  const auto steps = [&] {
    std::ofstream(share.own / "address") << json::array({{{"state", "starting"}},
                                                         {{"state", "signin"}, {"url", sign_in}},
                                                         {{"state", "signin"}, {"url", sign_in}},
                                                         {{"state", "allow"}, {"url", funnel}, {"account", "mika@example.com"}},
                                                         {{"state", "allow"}, {"url", funnel}, {"account", "mika@example.com"}}})
                                                .dump();
  };
  const std::string asks = "Tailscale gives this computer its address. Sign in, once:\n  " + sign_in + "\n✓ Signed in as mika@example.com\n" +
                           "Let people outside your network reach it, once:\n  " + funnel + "\n";
  steps();
  const auto r = share.run({"share", share.hub.string(), "--open", "anywhere"});
  INFO(r.stderr_text);
  REQUIRE(r.exit_code == 0);
  CHECK(r.stdout_text.starts_with(asks + "✓ https://example.test\n"));
  // --json: what has to be opened goes beside the answer, never into it
  steps();
  const auto as_json = share.run({"share", share.hub.string(), "--open", "anywhere", "--json"});
  INFO(as_json.stderr_text);
  REQUIRE(as_json.exit_code == 0);
  CHECK(json::parse(as_json.stdout_text).at("link") == "https://example.test/join#AAAA-BBBB-CCCC");
  CHECK_THAT(as_json.stderr_text, ContainsSubstring(asks));
  // typed again, a sign-in that has run out is asked for again
  steps();
  const auto again = share.run({"share"});
  INFO(again.stderr_text);
  REQUIRE(again.exit_code == 0);
  CHECK(again.stdout_text.starts_with(asks + "✓ Furuta Lab is running."));
}

TEST_CASE("a share that gets no address leaves nothing on", "[cli]") {
  const ShareStandIn share;
  const std::string why = "Tailscale isn’t installed on this computer. Install the package tailscale.";
  std::ofstream(share.own / "no-address") << why;
  const auto r = share.run({"share", "--name", "Pendulum", "--open", "tailscale"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring(why));
  CHECK_FALSE(fs::exists(share.own / "home/Hubs"));
  CHECK_THAT(share.of("asked"), !ContainsSubstring("POST /hubs"));
  CHECK_THAT(share.of("systemctl"), ContainsSubstring("--user disable --now paperboat-share.service\n"));
  CHECK_THAT(share.of("loginctl"), ContainsSubstring("disable-linger"));
  // Ctrl C while it waits for the sign-in
  fs::remove(share.own / "no-address");
  json waiting = json::array();
  for (int i = 0; i < 40; ++i) waiting.push_back({{"state", "signin"}, {"url", "https://login.tailscale.com/a/1f3c"}});
  std::ofstream(share.own / "address") << waiting.dump();
  fs::remove(share.own / "systemctl");
  const auto stopped = share.run({"share", "--name", "Pendulum", "--open", "tailscale"}, json::array({json::array({"Waiting for the sign-in", "\x03"})}));
  INFO(stopped.stdout_text);
  CHECK(stopped.exit_code == 130);
  CHECK_FALSE(fs::exists(share.own / "home/Hubs"));
  CHECK_THAT(share.of("asked"), !ContainsSubstring("POST /hubs"));
  CHECK_THAT(share.of("systemctl"), ContainsSubstring("--user disable --now paperboat-share.service\n"));
}

TEST_CASE("share --stop with no service takes the hub out of the list itself", "[cli]") {
  const ShareStandIn share;
  share.flag("no-systemd");
  const auto none = share.run({"share", "--stop"});
  CHECK(none.exit_code == 0);
  CHECK(none.stdout_text == "Nothing was shared.\n");
  const fs::path list = share.list(), second = share.own / "Pendulum";
  fs::create_directories(list.parent_path());
  fs::create_directories(second);
  const auto row = [](const std::string& id, const fs::path& folder) { return json{{"id", id}, {"folder", fs::weakly_canonical(folder).string()}, {"open", "anywhere"}, {"address", ""}}; };
  // an entry that isn't one stays as it is
  std::ofstream(list) << json{{"version", 1}, {"hubs", {row("h_0", share.hub), row("h_1", second), 5}}}.dump();
  const auto one = share.run({"share", "--stop", second.string()});
  INFO(one.stderr_text);
  CHECK(one.stdout_text == "✓ Pendulum is no longer shared.\n");
  CHECK(json::parse(share.of("paperboat/shared/hubs.json")) == json{{"version", 1}, {"hubs", {row("h_0", share.hub), 5}}});
  CHECK(fs::status(list).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
  std::ofstream(list) << "not json";
  const auto broken = share.run({"share", "--stop"});
  CHECK(broken.exit_code == 1);
  CHECK_THAT(broken.stderr_text, ContainsSubstring("isn't a list of shared hubs, so nothing was changed"));
  CHECK(share.of("paperboat/shared/hubs.json") == "not json");
}

#ifdef __linux__
TEST_CASE("a share that fails leaves the service and lingering as they were", "[cli]") {
  const ShareStandIn share;
  const std::vector<std::string> args = {"share", share.hub.string(), "--open", "anywhere"};
  const auto times = [&](const char* file, const std::string& words) {
    const std::string all = share.of(file);
    int n = 0;
    for (auto at = all.find(words); at != std::string::npos; at = all.find(words, at + 1)) ++n;
    return n;
  };
  share.flag("refuse");
  const auto failed = share.run(args);
  CHECK(failed.exit_code == 1);
  CHECK_THAT(failed.stderr_text, ContainsSubstring("an app didn't start"));
  CHECK(times("systemctl", "--user disable --now paperboat-share.service") == 1);
  CHECK(times("loginctl", " disable-linger ") == 1);

  // lingering that was on before stays on
  share.flag("lingers");
  CHECK(share.run(args).exit_code == 1);
  CHECK(times("systemctl", "--user disable --now") == 2);
  CHECK(times("loginctl", " disable-linger ") == 1);

  // a service that has another hub stays as it is
  fs::remove(share.own / "lingers");
  fs::remove(share.own / "refuse");
  REQUIRE(share.run(args).exit_code == 0);
  share.flag("refuse");
  CHECK(share.run(args).exit_code == 1);
  CHECK(times("systemctl", "--user disable --now") == 2);
  CHECK(times("loginctl", " disable-linger ") == 1);
  // and a hub made for a share that fails goes again
  CHECK(share.run({"share", "--name", "Pendulum", "--open", "anywhere"}).exit_code == 1);
  CHECK_FALSE(fs::exists(share.own / "home/Hubs"));
  CHECK_THAT(share.run({"hub", "list"}).stdout_text, !ContainsSubstring("Pendulum"));
  // a request that gets no answer is said as that
  share.flag("hangup");
  CHECK_THAT(share.run(args).stderr_text, ContainsSubstring("the share service stopped answering on "));
  CHECK(share.run({"share", "--stop"}).exit_code == 0);
}

TEST_CASE("a first share that is interrupted leaves nothing on", "[cli]") {
  for (const int signal : {SIGINT, SIGHUP, SIGTERM}) {
    const ShareStandIn share;
    std::ofstream(share.own / "signal") << signal;
    const auto r = share.run({"share", share.hub.string(), "--open", "anywhere"});
    INFO(signal << ' ' << r.stderr_text);
    CHECK(r.exit_code == 128 + signal);
    CHECK(r.stdout_text.empty());
    CHECK_THAT(share.of("systemctl"), ContainsSubstring("--user disable --now paperboat-share.service\n"));
    CHECK_THAT(share.of("loginctl"), ContainsSubstring(" disable-linger "));
  }
}

TEST_CASE("an interrupted share of a second hub leaves the first served", "[cli]") {
  const ShareStandIn share;
  const fs::path second = share.own / "Pendulum";
  ShareStandIn::make_hub(second);
  REQUIRE(share.run({"share", share.hub.string(), "--open", "anywhere"}).exit_code == 0);
  std::ofstream(share.own / "signal") << SIGINT;
  const auto r = share.run({"share", second.string(), "--open", "anywhere"});
  INFO(r.stderr_text);
  CHECK(r.exit_code == 130);
  CHECK_THAT(share.of("asked"), ContainsSubstring("DELETE /hubs/h_1\n"));
  CHECK_THAT(share.of("systemctl"), !ContainsSubstring("disable"));
  CHECK_THAT(share.of("loginctl"), !ContainsSubstring("disable-linger"));
  CHECK(share.run({"share", "--stop"}).exit_code == 0);
}

TEST_CASE("a share that is stopped or fails leaves a shared hub open to whom it was", "[cli]") {
  const ShareStandIn share;
  share.flag("own-ids");
  fs::path hub = share.hub;
  const auto open_to = [&](const char* open) { return share.run({"share", hub.string(), "--open", open}); };
  const auto asked_for = [&](const std::string& open) { return "POST /hubs " + open + " " + hub.string() + "\n"; };
  REQUIRE(open_to("tailscale").exit_code == 0);
  // stopped while the service changes it, or once it has; or it fails after the change
  for (const std::string moment : {"signal", "signal-link", "no-link"}) {
    std::ofstream(share.own / moment) << SIGINT;
    fs::remove(share.own / "asked");
    const auto r = open_to("anywhere");
    INFO(moment << ' ' << r.stderr_text);
    CHECK(r.exit_code == (moment == "no-link" ? 1 : 130));
    CHECK_THAT(share.of("asked"), ContainsSubstring(asked_for("anywhere")) && EndsWith(asked_for("tailscale")));
    CHECK_THAT(r.stderr_text, !ContainsSubstring("put back"));
    fs::remove(share.own / moment);
  }
  // a hub is the same one where its folder was moved
  fs::rename(hub, share.own / "Moved");
  hub = share.own / "Moved";
  std::ofstream(share.own / "signal") << SIGTERM;
  fs::remove(share.own / "asked");
  CHECK(open_to("anywhere").exit_code == 128 + SIGTERM);
  CHECK_THAT(share.of("asked"), EndsWith(asked_for("tailscale")) && !ContainsSubstring("DELETE"));
  // where it can't be put back, the command says to whom it is open now
  std::ofstream(share.own / "refuse-open") << "tailscale";
  const auto stuck = open_to("anywhere");
  INFO(stuck.stderr_text);
  CHECK(stuck.exit_code == 128 + SIGTERM);
  CHECK_THAT(stuck.stderr_text, ContainsSubstring("Furuta Lab is now open to people you invite, from anywhere. It couldn't be put back to "
                                                  "people in your Tailscale network: Tailscale waits for you"));
  CHECK_THAT(share.of("systemctl"), !ContainsSubstring("disable"));
}

TEST_CASE("share --stop changes nothing behind a unit that says nothing", "[cli]") {
  const ShareStandIn share;
  share.flag("active");  // on, and no socket answers
  fs::create_directories(share.list().parent_path());
  const std::string before = json{{"version", 1}, {"hubs", {{{"id", "h_0"}, {"folder", share.hub.string()}, {"open", "anywhere"}, {"address", ""}}}}}.dump();
  std::ofstream(share.list()) << before;
  const auto r = share.run({"share", "--stop"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("the share service doesn't answer on "));
  CHECK(share.of("paperboat/shared/hubs.json") == before);
  CHECK_THAT(share.of("systemctl"), !ContainsSubstring("disable"));
}

// Linux's: a Mac has no /run/user
TEST_CASE("a shell without XDG_RUNTIME_DIR looks under /run/user", "[cli]") {
  const ShareStandIn share;
  share.flag("no-systemd");
  share.flag("once");
  const fs::path users = share.own / "run-user", mine = users / std::to_string(::getuid());
  fs::create_directories(mine);
  const auto r = share.run({"share", share.hub.string(), "--open", "anywhere"}, nullptr,
                           {{"PAPERBOAT_RUNTIME_DIR", ""}, {"XDG_RUNTIME_DIR", ""}, {"PAPERBOAT_USER_RUNTIME_DIRS", users.string()}});
  INFO(r.stderr_text);
  REQUIRE(r.exit_code == 0);
  CHECK(share.of("socket") == (mine / "paperboat" / "share.sock").string());
}

// the apps' windows look for the hub folder's socket there, whatever shell the share was started from
TEST_CASE("share <hub folder> without XDG_RUNTIME_DIR starts the server with the user's folder under /run/user", "[cli]") {
  const ShareStandIn share;
  share.stub("node", "printf '%s' \"$XDG_RUNTIME_DIR\" > \"$FAKE_OWN/runtime\"\n");
  const fs::path users = share.own / "run-user", mine = users / std::to_string(::getuid());
  fs::create_directories(mine);
  const auto r = share.run({"share", share.hub.string()}, nullptr, {{"XDG_RUNTIME_DIR", ""}, {"PAPERBOAT_USER_RUNTIME_DIRS", users.string()}});
  INFO(r.stderr_text);
  REQUIRE(r.exit_code == 0);
  CHECK(share.of("runtime") == mine.string());
}
#endif

// two at once: the one that gives up would switch the service off under the other
TEST_CASE("a share waits for the one before it to be served", "[cli]") {
  const ShareStandIn share;
  share.flag("no-systemd");
  share.flag("once");
  fs::create_directories(share.list().parent_path());
  const int lock = ::open((share.list().parent_path() / "command.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  REQUIRE(lock >= 0);
  REQUIRE(::flock(lock, LOCK_EX) == 0);
  auto waiting = std::async(std::launch::async, [&] { return share.run({"share", share.hub.string(), "--open", "anywhere"}); });
  std::this_thread::sleep_for(std::chrono::seconds(1));
  CHECK(share.of("systemctl").empty());
  CHECK(share.of("asked").empty());
  ::close(lock);
  const auto r = waiting.get();
  CHECK(r.exit_code == 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("waiting for another paperboat share to finish"));
}

TEST_CASE("a second share joins the service of another terminal, which says what it is", "[cli]") {
  const ShareStandIn share;
  share.flag("no-systemd");
  const fs::path second = share.own / "Pendulum", third = share.own / "Cart", listed = share.own / "Arm";
  ShareStandIn::make_hub(second);
  ShareStandIn::make_hub(third);
  fs::create_directories(listed);
  auto first = std::async(std::launch::async, [&] { return share.run({"share", share.hub.string(), "--open", "anywhere"}); });
  for (int i = 0; i < 200 && share.of("asked").find("host-link") == std::string::npos; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const auto joined = share.run({"share", second.string(), "--open", "anywhere", "--json"});
  INFO(joined.stderr_text);
  REQUIRE(joined.exit_code == 0);
  CHECK(json::parse(joined.stdout_text)["service"] == "terminal");
  CHECK_THAT(share.run({"share", third.string(), "--open", "anywhere"}).stdout_text,
             ContainsSubstring("✓ Cart is running while the terminal that started sharing stays open.\n"));
  // what an earlier `share --serve` listed is taken out too: the terminal's service doesn't keep the list
  fs::create_directories(share.list().parent_path());
  std::ofstream(share.list()) << json{{"version", 1}, {"hubs", {{{"id", "h_9"}, {"folder", fs::canonical(listed).string()}, {"open", "anywhere"}, {"address", ""}}}}}.dump();
  CHECK(share.run({"share", "--stop", listed.string()}).stdout_text == "✓ Arm is no longer shared.\n");
  CHECK(json::parse(share.of("paperboat/shared/hubs.json"))["hubs"].empty());
  CHECK(share.run({"share", "--stop"}).exit_code == 0);
  CHECK(first.get().exit_code == 0);
}

TEST_CASE("aliases are the same command", "[cli]") {
  CHECK(cli({"apps", "--json"}).stdout_text == cli({"app", "list", "--json"}).stdout_text);
  CHECK(cli({"toolkits", "--json"}).stdout_text == cli({"toolkit", "list", "--json"}).stdout_text);
}

// QA of P8, B9: about said "toolkits: none installed" with optimization installed
TEST_CASE("about lists the toolkits installed, with their versions", "[cli]") {
  CHECK_THAT(cli({"about"}).stdout_text, ContainsSubstring("toolkits: none installed\n"));
  const fs::path toolkits = kHome / "toolkits";
  fs::create_directories(toolkits / "optimization");
  fs::create_directories(toolkits / ".build" / "optimization");  // Simplicial's build folder: not a toolkit
  fs::create_directories(toolkits / "control");                   // an install from a checkout: no version said
  std::ofstream(toolkits / "optimization" / ".paperboat-toolkit.json") << R"({"commit": "local", "ref": "local", "version": "0.2.2"})";
  const auto r = cli({"about"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("toolkits: control optimization 0.2.2\n"));
  const json j = json::parse(cli({"about", "--json"}).stdout_text)["toolkits"];
  CHECK(j == json::parse(R"([{"name": "control", "version": ""}, {"name": "optimization", "version": "0.2.2"}])"));
  fs::remove_all(toolkits);
}

TEST_CASE("the platform names no app: an installed app brings its commands", "[cli]") {
  CHECK(cli({"run", "pendulum"}).exit_code == 2);  // nobody offers `run` yet
  const fs::path app = kHome / "apps" / "demo";
  fs::create_directories(app / "bin");
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n[[command]]\nid = \"demo.run\"\nname = \"run\"\n"
                                          "args = \"<station>\"\ndesc = \"Run a station\"\ngroup = \"Stations\"\n";
  std::ofstream(app / "bin" / "demo") << "#!/bin/sh\necho \"demo got: $*\"\n";
  fs::permissions(app / "bin" / "demo", fs::perms::owner_all);
  const auto r = cli({"run", "pendulum", "--port", "7400"});
  CHECK(r.ok());
  CHECK(r.stdout_text == "demo got: run pendulum --port 7400\n");
  // --version is the app's in its own command (Malachite's `hub site … --version 1.2`), Paperboat's everywhere else
  CHECK(cli({"run", "pendulum", "--version", "1.2"}).stdout_text == "demo got: run pendulum --version 1.2\n");
  for (const std::vector<std::string>& own : std::vector<std::vector<std::string>>{{"--version"}, {"app", "list", "--version"}})
    CHECK(cli(own).stdout_text.starts_with("paperboat "));
  CHECK_THAT(cli({"help"}).stdout_text, ContainsSubstring("run <station>"));
  CHECK(json::parse(cli({"help", "run", "--json"}).stdout_text)["app"] == "demo");
  fs::remove_all(app);
}

// The Launcher's run of a station can be stopped: a session while it runs, with what it started in a group of its own.
TEST_CASE("the Launcher's run is a session: session stop and daemon stop end it, closing the Launcher doesn't", "[cli]") {
  const fs::path app = kHome / "apps" / "demo", station = kHome / "station.pid";
  fs::create_directories(app / "bin");
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n[[command]]\nid = \"demo.run\"\nname = \"run\"\n"
                                          "args = \"<station>\"\ndesc = \"Run a station\"\ngroup = \"Stations\"\n";
  std::ofstream(app / "bin" / "demo")
      << "#!/bin/sh\npython3 -c 'import os, sys, time\nos.setpgid(0, 0)\nopen(sys.argv[1] + \".new\", \"w\").write(str(os.getpid()))\n"
         "os.rename(sys.argv[1] + \".new\", sys.argv[1])\ntime.sleep(300)' "
      << station.string() << " &\necho \"demo got: $*\"\nwhile true; do sleep 0.1; echo tick; done\n";
  fs::permissions(app / "bin" / "demo", fs::perms::owner_all);
  const auto until = [](const std::function<bool()>& so) {
    for (int i = 0; i < 100 && !so(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return so();
  };
  const auto listed = [] { return json::parse(cli({"session", "list", "--json"}).stdout_text); };
  const auto station_pid = [&] {
    REQUIRE(until([&] { return fs::exists(station); }));
    int pid = 0;
    std::ifstream(station) >> pid;
    fs::remove(station);
    return pid;
  };
  const std::vector<std::pair<std::string, std::string>> launcher = {{"PAPERBOAT_FROM", "launcher"}, {"PAPERBOAT_ACTIVE_HUB", "/a/hub"}};
  const auto start = [&] { return std::async(std::launch::async, [&] { return cli({"run", "pendulum", "--port", "7400"}, {}, launcher); }); };

  // session stop, as the Launcher's Stop and Ctrl C
  auto first = start();
  int pid = station_pid();
  json ss = listed();
  REQUIRE(ss.size() == 1);
  CHECK(ss[0]["app"] == "demo");
  CHECK(ss[0]["run"] == "pendulum --port 7400");
  CHECK(ss[0]["project"] == "/a/hub");
  CHECK(cli({"session", "restart", ss[0]["id"].get<std::string>()}).exit_code == 2);
  REQUIRE(cli({"session", "stop", ss[0]["id"].get<std::string>()}).ok());
  auto r = first.get();
  CHECK(r.exit_code == 0);
  CHECK_THAT(r.stdout_text, ContainsSubstring("demo got: run pendulum --port 7400\n"));
  CHECK(until([&] { return !ProcessRunner::is_alive(pid); }));
  CHECK(listed().empty());

  // daemon stop
  auto second = start();
  pid = station_pid();
  CHECK(cli({"daemon", "stop"}).ok());
  CHECK(second.get().exit_code == 0);
  CHECK(until([&] { return !ProcessRunner::is_alive(pid); }));
  CHECK(listed().empty());

  // the Launcher's end of the pipe closes (head takes one line): the run goes on
  ProcessRunner::run_detached({"sh", "-c", "'" PAPERBOAT_BIN_DIR "/paperboat' run pendulum | head -1 >/dev/null"}, {},
                              {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()}, {"PAPERBOAT_FROM", "launcher"}});
  pid = station_pid();
  std::this_thread::sleep_for(std::chrono::seconds(1));
  CHECK(ProcessRunner::is_alive(pid));
  ss = listed();
  REQUIRE(ss.size() == 1);
  REQUIRE(cli({"session", "stop", ss[0]["id"].get<std::string>()}).ok());
  CHECK(until([&] { return !ProcessRunner::is_alive(pid); }));

  // from a terminal it is no session, as before
  std::ofstream(app / "bin" / "demo") << "#!/bin/sh\necho \"demo got: $*\"\n";
  CHECK(cli({"run", "pendulum"}).stdout_text == "demo got: run pendulum\n");
  CHECK(listed().empty());
  fs::remove_all(app);
}

TEST_CASE("a failure's tail starts at a line (QA N2)", "[cli]") {
  using paperboat::text::tail_of;
  CHECK(tail_of("short\noutput\n") == "short\noutput\n");
  std::string log;
  for (int i = 0; i < 200; ++i) log += "line " + std::to_string(i) + ": the compiler ABI info and more\n";
  const std::string tail = tail_of(log);
  CHECK(tail.size() <= 1500);
  CHECK(tail.size() > 1400);
  CHECK(tail.starts_with("line "));
  CHECK(log.ends_with(tail));
  CHECK(tail_of(std::string(2000, 'x')) == std::string(1500, 'x'));  // no line break: its last 1500 characters
}

TEST_CASE("a failure's tail keeps the first ERROR: line the tail cut off (QA of 0.6.0, NB7)", "[cli]") {
  using paperboat::text::tail_with_error;
  CHECK(tail_with_error("short\nERROR: it\n") == "short\nERROR: it\n");  // nothing cut: as it is
  std::string trace = "ERROR: Pkg could not remove Plots: the reason\n";
  for (int i = 0; i < 100; ++i) trace += "  [" + std::to_string(i) + "] frame at /depot/packages/Pkg/path/to/file.jl:1\n";
  const std::string kept = tail_with_error(trace);
  CHECK(kept.starts_with("ERROR: Pkg could not remove Plots: the reason\n…\n"));
  CHECK(trace.ends_with(kept.substr(kept.find("…\n") + 4)));
  CHECK(kept.size() < 1700);
  // no ERROR: line, or one the tail still has: the tail alone
  CHECK(tail_with_error(std::string(2000, 'x')) == paperboat::text::tail_of(std::string(2000, 'x')));
}

// #687: git's "fatal: …" reached the Launcher's toast
TEST_CASE("why an index couldn't be fetched, in plain words", "[cli]") {
  using paperboat::text::fetch_words;
  CHECK(fetch_words("could not fetch https://x.invalid/i: fatal: unable to access 'https://x.invalid/i/': Could not resolve host: x.invalid") == "its host doesn't answer");
  CHECK(fetch_words("fatal: unable to access 'https://x/i/': Failed to connect to x port 443 after 2 ms: Couldn't connect to server") == "its host doesn't answer");
  CHECK(fetch_words("fatal: could not read Username for 'https://github.com': terminal prompts disabled") == "there is no repository there, or it is private");
  CHECK(fetch_words("fatal: repository 'file:///gone' does not exist") == "there is no repository there, or it is private");
  CHECK(fetch_words("fatal: early EOF") == "git could not read it");
  CHECK(fetch_words("could not fetch https://x/i: no answer in 4 seconds (is the network up?)") == "its host doesn't answer");
  CHECK(fetch_words("error: RPC failed; curl 28 Operation too slow. Less than 1 bytes/sec transferred the last 4 seconds") == "its host doesn't answer");
  CHECK(fetch_words("could not fetch https://x/i: not finished in 11 seconds (is the network up?)") == "it comes too slowly");
}

TEST_CASE("module build and module toolkits name --json in their help (QA N1)", "[cli]") {
  for (const char* cmd : {"build", "toolkits"}) {
    const auto r = cli({"module", cmd, "--help"});
    INFO(cmd << ": " << r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 0);
    CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("[--json]"));
  }
}

TEST_CASE("module build takes a C++ station's folder (pb#300)", "[cli]") {
  const fs::path dir = kHome / "not-cpp";
  fs::create_directories(dir);
  std::ofstream(dir / "station.py") << "";
  const auto r = cli({"module", "build", dir.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("has no main.cpp: only a C++ station has a module to build"));
  CHECK(cli({"module", "build", (kHome / "nowhere").string()}).exit_code == 2);
  CHECK_THAT(cli({"module", "build"}).stderr_text, ContainsSubstring("which station folder?"));
}

// pb#712: the first C++ station built on a Mac while podman's machine was stopped was refused, saying neither podman nor
// docker is here. The build's lease starts the machine. podman is tests/stand_in_podman.sh.
TEST_CASE("module build with podman's machine stopped starts it and builds (pb#712)", "[cli]") {
#ifndef __APPLE__
  SKIP("a podman machine is a Mac's");
#endif
  const fs::path own = kHome / "m712", bin = own / "bin", station = own / "station";
  fs::create_directories(bin);
  fs::create_directories(station);
  fs::copy_file(PAPERBOAT_SOURCE_DIR "/tests/stand_in_podman.sh", bin / "podman", fs::copy_options::overwrite_existing);
  fs::permissions(bin / "podman", fs::perms::owner_all);
  std::ofstream(station / "main.cpp") << "int main() {}\n";
  // a paperboatd of this test's own, which finds this podman and no docker
  const std::vector<std::pair<std::string, std::string>> env = {
      {"PAPERBOAT_HOME", own.string()}, {"PAPERBOAT_RUNTIME_DIR", (own / "run").string()}, {"PATH", bin.string() + ":/usr/bin:/bin"}};
  const auto r = cli({"module", "build", station.string()}, {}, env);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 0);
  CHECK(fs::is_regular_file(station / "build-wasm" / "station.wasm"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("starting podman's machine podman-machine-default"));
  CHECK(cli({"daemon", "stop"}, {}, env).ok());
  fs::remove_all(own);
}

TEST_CASE("module build takes files of the station's folder alone: a link that leads out is refused by name", "[cli]") {
  const fs::path lab = kHome / "links-out";
  fs::create_directories(lab / "far");
  std::ofstream(lab / "outside.hpp") << "#pragma once\n";
  std::ofstream(lab / "far" / "other.hpp") << "#pragma once\n";
  // each way out: main.cpp, a file of domain/, a folder in it, domain/ itself, and one met through a link that stays in
  struct Way {
    const char* name;
    const char* link;
    fs::path to;
    const char* said;
  };
  for (const auto& w : {Way{"main", "main.cpp", lab / "outside.hpp", "main.cpp"}, Way{"file", "domain/model.hpp", "../../outside.hpp", "domain/model.hpp"},
                        Way{"folder", "domain/more", "../../far", "domain/more"}, Way{"domain", "domain", lab / "far", "domain"},
                        Way{"through", "parts/model.hpp", "../../outside.hpp", "domain/parts/model.hpp"}}) {
    const fs::path station = lab / w.name;
    fs::create_directories(station);
    if (std::string(w.link) != "main.cpp") std::ofstream(station / "main.cpp") << "int main() {}\n";
    if (std::string(w.link) != "domain") fs::create_directories(station / "domain");
    if (std::string(w.name) == "through") {
      fs::create_directories(station / "parts");
      fs::create_directory_symlink("../parts", station / "domain" / "parts");
    }
    fs::create_symlink(w.to, station / w.link);
    const auto r = cli({"module", "build", station.string()});
    INFO(w.name << ": " << r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring(std::string(w.said) + " is a link that leads out of the station's folder"));
    CHECK_FALSE(fs::exists(station / "build-wasm"));
  }
  CHECK((!fs::exists(kHome / "tmp") || fs::is_empty(kHome / "tmp")));  // nothing of the copy is left
  fs::remove_all(lab);
}

TEST_CASE("module build and toolkits read and write a station's folder through no link out of it", "[cli]") {
  const fs::path lab = kHome / "links-through", far = lab / "far";
  fs::create_directories(far);
  std::ofstream(far / "kept") << "kept\n";
  std::ofstream(far / "station.toml") << "[station]\nname = \"far\"\n";
  std::ofstream(far / "reqs.toml") << "toolkits = [\"named-outside\"]\n";
  std::ofstream(far / "descriptor.toml") << "domain = \"far\"\n";
  const auto station = [&](const std::string& name, const std::string& manifest = "[station]\n") {
    const fs::path s = lab / name;
    fs::create_directories(s);
    std::ofstream(s / "main.cpp") << "int main() {}\n";
    if (!manifest.empty()) std::ofstream(s / "station.toml") << manifest;
    return s;
  };
  const auto refused = [&](const std::string& cmd, const fs::path& s, const std::string& file,
                           const std::string& why = " is a link that leads out of the station's folder") {
    const auto r = cli({"module", cmd, s.string()});
    INFO(s.filename() << " " << cmd << ": " << r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring(file + why));
    CHECK_THAT(r.stderr_text, !ContainsSubstring("named-outside"));
  };
  // what is read: each of the three files, and a descriptor in a folder that is the link
  const fs::path manifest = station("manifest", "");
  fs::create_symlink(far / "station.toml", manifest / "station.toml");
  const fs::path reqs = station("reqs");
  fs::create_symlink("../far/reqs.toml", reqs / "toolkit_requirements.toml");
  const fs::path descriptor = station("descriptor");
  fs::create_symlink(far / "descriptor.toml", descriptor / "descriptor.toml");
  const fs::path folder = station("folder", "[station]\ndescriptor = \"cfg/descriptor.toml\"\n");
  fs::create_directory_symlink(far, folder / "cfg");
  for (const char* cmd : {"toolkits", "build"}) {
    refused(cmd, manifest, "station.toml");
    refused(cmd, reqs, "toolkit_requirements.toml");
    refused(cmd, descriptor, "descriptor.toml");
    refused(cmd, folder, "cfg");
  }
  // a descriptor named outside with no link out: up out of the folder, an absolute path, and up through a link that stays
  const fs::path up = station("up", "[station]\ndescriptor = \"../far/descriptor.toml\"\n");
  const std::string elsewhere = (far / "descriptor.toml").generic_string();
  const fs::path absolute = station("absolute", "[station]\ndescriptor = \"" + elsewhere + "\"\n");
  const fs::path self = station("self", "[station]\ndescriptor = \"self/../far/descriptor.toml\"\n");
  fs::create_directory_symlink(".", self / "self");
  for (const char* cmd : {"toolkits", "build"}) {
    refused(cmd, up, "../far/descriptor.toml", " is outside the station's folder");
    refused(cmd, absolute, elsewhere, " is outside the station's folder");
    refused(cmd, self, "self/../far/descriptor.toml", " is outside the station's folder");
  }
  // as Simplicial asks at a Start: the refusal is the answer's error
  const auto asked = cli({"module", "toolkits", up.string(), "--json"});
  INFO(asked.stdout_text << asked.stderr_text);
  CHECK(asked.exit_code == 2);
  CHECK_THAT(json::parse(asked.stdout_text).value("error", ""), ContainsSubstring("is outside the station's folder"));
  // where the module goes: build-wasm/ itself, a file it holds, and one that isn't there yet
  const fs::path whole = station("whole");
  fs::create_directory_symlink(far, whole / "build-wasm");
  refused("build", whole, "build-wasm");
  const fs::path wasm = station("wasm");
  fs::create_directories(wasm / "build-wasm");
  fs::create_symlink(far / "kept", wasm / "build-wasm" / "station.wasm");
  refused("build", wasm, "build-wasm/station.wasm");
  const fs::path record = station("record");
  fs::create_directories(record / "build-wasm");
  fs::create_symlink(far / "new", record / "build-wasm" / "station.wasm.json");
  refused("build", record, "build-wasm/station.wasm.json");
  std::stringstream kept;
  kept << std::ifstream(far / "kept").rdbuf();
  CHECK(kept.str() == "kept\n");
  CHECK_FALSE(fs::exists(far / "new"));
  CHECK_FALSE(fs::exists(far / "station.wasm"));
  CHECK((!fs::exists(kHome / "tmp") || fs::is_empty(kHome / "tmp")));
  // a link that stays in the folder is followed, and so is the way to the folder itself
  const fs::path inside = station("inside", "");
  fs::create_directories(inside / "parts");
  std::ofstream(inside / "parts" / "station.toml") << "[station]\n";
  fs::create_symlink("parts/station.toml", inside / "station.toml");
  fs::create_directory_symlink(inside, lab / "alias");
  // and a descriptor named from inside, by way of a folder and back
  const fs::path round = station("round", "[station]\ndescriptor = \"parts/../descriptor.toml\"\n");
  fs::create_directories(round / "parts");
  std::ofstream(round / "descriptor.toml") << "domain = \"round\"\n";
  for (const fs::path& s : {inside, lab / "alias", round}) {
    const auto r = cli({"module", "toolkits", s.string()});
    INFO(r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 0);
  }
  fs::remove_all(lab);
}

// Simplicial's QA B2: a module built in the r2 build image counted as current after an upgrade to r3, as nothing said
// which image built it. `module toolkits` names the digest of the image a build uses now, and `module build` writes the
// one it built in to station.wasm.json, so Simplicial builds a module from another image again.
TEST_CASE("module toolkits names the build image's digest (Simplicial QA B2)", "[cli]") {
  const fs::path rt = kHome / "runtimes" / "wasm-build";
  fs::create_directories(rt);
  const std::string digest = "sha256:" + std::string(64, 'c');
  std::ofstream(rt / "runtime.toml") << "name = \"wasm-build\"\nversion = \"999.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                        "[image]\nref = \"example.org/wasm-build:999\"\ndigest = \""
                                     << digest << "\"\n";
  const fs::path d = kHome / "digest-station";
  fs::create_directories(d);
  std::ofstream(d / "main.cpp") << "int main() {}\n";
  std::ofstream(d / "station.toml") << "[station]\nname = \"digest-station\"\nlanguage = \"cpp\"\n";
  std::ofstream(d / "descriptor.toml") << "import = [\"base\"]\n";
  const auto r = cli({"module", "toolkits", d.string(), "--json"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["build_digest"] == digest);
  fs::remove_all(rt);
}

TEST_CASE("module toolkits: the optional toolkits a station's module links, as the build image carries them (pb#392)", "[cli]") {
  // a build image (newer than the build's own) carrying optimization and control, which needs it
  const fs::path rt = kHome / "runtimes" / "wasm-build";
  fs::create_directories(rt);
  const std::string a(64, 'a'), b(64, 'b');
  std::ofstream(rt / "runtime.toml") << "name = \"wasm-build\"\nversion = \"999.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                        "[image]\nref = \"example.org/wasm-build:999\"\n[toolkits]\n"
                                        "optimization = { version = \"0.1.1\", sources = \""
                                     << a << "\" }\n"
                                             "control = { version = \"0.3.0\", sources = \""
                                     << b << "\", needs = [\"optimization\"] }\n";
  const fs::path data = kHome / "data";  // an index that knows control and meshop
  fs::create_directories(data);
  toolkit_index(data, {"control", "meshop"});
  const auto station = [&](const std::string& name, const std::string& station_toml, const std::string& descriptor, const std::string& reqs = "") {
    const fs::path d = kHome / name;
    fs::create_directories(d);
    std::ofstream(d / "main.cpp") << "int main() {}\n";
    std::ofstream(d / "station.toml") << "[station]\nname = \"" << name << "\"\nlanguage = \"cpp\"\n"
                                      << station_toml;
    std::ofstream(d / "descriptor.toml") << descriptor;
    if (!reqs.empty()) std::ofstream(d / "toolkit_requirements.toml") << reqs;
    return d.string();
  };
  // the cart-pole's way: toolkit_requirements.toml and the descriptor's import; optimization comes with control
  auto r = cli({"module", "toolkits", station("cart-pole", "", "import = [\"base\", \"control\", \"math\"]\n", "[[toolkits]]\nname = \"control\"\n"), "--json"}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["toolkits"] ==
        json::parse(R"([{"name": "control", "version": "0.3.0", "sources": ")" + b + R"(", "from": "image"},
                        {"name": "optimization", "version": "0.1.1", "sources": ")" +
                    a + R"(", "from": "image"}])"));
  // station.toml's toolkits, and a block's use
  r = cli({"module", "toolkits", station("planner", "toolkits = [\"optimization\"]\n", "[[blocks]]\nuse = \"optimization/qp\"\n"), "--json"}, data);
  CHECK(json::parse(r.stdout_text)["toolkits"].size() == 1);
  // none: built-in packages only
  r = cli({"module", "toolkits", station("plain", "", "import = [\"base\", \"board\"]\n")}, data);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("links no optional toolkit"));
  // an index that can't be fetched: never fetched here (Simplicial asks at every Start), and its copy isn't here
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"far\"\nsource = \"file://" << (kHome / "no-such-index").string() << "\"\n";
  r = cli({"module", "toolkits", (kHome / "plain").string()}, data);
  CHECK(r.ok());
  CHECK_THAT(r.stderr_text, !ContainsSubstring("index"));
  CHECK_FALSE(fs::exists(kHome / "cache" / "indexes" / "far"));
  // and with no copy to read a name can't be checked: one the station names, or an installed one, is missing, never a typo
  fs::create_directories(kHome / "toolkits" / "handkit");
  r = cli({"module", "toolkits", station("unread", "toolkits = [\"nosuchkit\"]\n", "import = [\"handkit\", \"math\"]\n"), "--json"}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["missing"] == json::array({"handkit", "nosuchkit"}));
  fs::remove_all(kHome / "toolkits");
  toolkit_index(data, {"control", "meshop"});
  // a toolkit the index has and the image doesn't carry: missing (Simplicial starts it natively), and no module
  r = cli({"module", "toolkits", station("mesher", "", "import = [\"meshop\", \"control\"]\n"), "--json"}, data);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["missing"] == json::array({"meshop"}));
  CHECK(json::parse(r.stdout_text)["toolkits"].size() == 2);
  r = cli({"module", "toolkits", (kHome / "mesher").string()}, data);
  CHECK_THAT(r.stderr_text, ContainsSubstring("mesher needs the meshop toolkit, which Paperboat's build image doesn't carry "
                                              "(it carries control, optimization), so it has no module yet"));
  r = cli({"module", "build", (kHome / "mesher").string()}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("needs the meshop toolkit"));
  // a name no index or image knows, in station.toml or toolkit_requirements.toml: refused, with the names known,
  // never built without it (pb#392's QA, B7)
  for (const auto& [name, toml, reqs] : {std::tuple{std::string("unknown-kit"), std::string("toolkits = [\"nosuchkit\"]\n"), std::string()},
                                         std::tuple{std::string("unknown-req"), std::string(), std::string("toolkits = [\"nosuchkit\"]\n")}}) {
    const std::string dir = station(name, toml, "import = [\"base\"]\n", reqs);
    for (const auto& cmd : {std::vector<std::string>{"module", "toolkits", dir}, std::vector<std::string>{"module", "build", dir}}) {
      r = cli(cmd, data);
      INFO(name << " " << cmd[1] << ": " << r.stderr_text);
      CHECK(r.exit_code == 2);
      CHECK_THAT(r.stderr_text, ContainsSubstring(name + " names the toolkit nosuchkit, which Paperboat doesn't know"));
      CHECK_THAT(r.stderr_text, ContainsSubstring("base, control, meshop, optimization"));
    }
    r = cli({"module", "toolkits", dir, "--json"}, data);
    CHECK(r.exit_code == 2);
    CHECK_THAT(json::parse(r.stdout_text)["error"].get<std::string>(), ContainsSubstring("nosuchkit"));
  }
  // the base toolkit and Simplicial's __all__ in station.toml are no toolkit to link, nor unknown
  r = cli({"module", "toolkits", station("builtins", "toolkits = [\"base\", \"__all__\"]\n", "import = [\"base\"]\n"), "--json"}, data);
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK(json::parse(r.stdout_text)["toolkits"].empty());
  // station.toml's `toolkit`, one name, as Simplicial reads it
  r = cli({"module", "toolkits", station("one-kit", "toolkit = \"optimization\"\n", "import = [\"base\"]\n"), "--json"}, data);
  CHECK(r.ok());
  CHECK(json::parse(r.stdout_text)["toolkits"].size() == 1);
  fs::remove_all(kHome / "runtimes");
}

TEST_CASE("unknown commands and apps fail cleanly", "[cli]") {
  const auto r = cli({"frobnicate"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat help lists them"));
  CHECK_THAT(cli({"app", "install", "frobnicator"}).stderr_text, ContainsSubstring("no app named frobnicator"));
  CHECK_THAT(cli({"app", "open", "malachite"}).stderr_text, ContainsSubstring("paperboat app install malachite"));
  // every first word an app's commands.toml adds is in its apps.toml `commands`: Articula's Export station runs
  // `paperboat pack`, and without Simplicial that must say to install it
  for (const char* w : {"station", "run", "build", "deps", "check", "pack", "new", "open"})
    CHECK_THAT(cli({w, "x"}).stderr_text, ContainsSubstring("paperboat app install simplicial"));
}

TEST_CASE("settings: a patch merged under a lock (null drops a key); twenty writers at once all land, rev counts them", "[cli]") {
  const fs::path file = kHome / "settings.json";
  fs::create_directories(kHome);
  std::ofstream(file) << R"({"version": 1, "theme": "dark", "launcher": {"tray": true}})";
  const json one = json::parse(cli({"settings", "set", R"({"scale": 1.25, "editor.themes": {"mine": {"base": "fleet"}}, "theme": null, "rev": 99})"}).stdout_text);
  CHECK_FALSE(one.contains("theme"));     // null drops a key
  CHECK(one["launcher"]["tray"] == true); // what it doesn't name stays
  CHECK(one["scale"] == 1.25);
  CHECK(one["editor.themes"]["mine"]["base"] == "fleet");  // a table too
  CHECK(one["rev"] == 1);                 // the file's own count, never the patch's
  CHECK(cli({"settings", "set", "[1]"}).exit_code == 2);
  std::vector<std::thread> writers;
  for (int i = 0; i < 20; ++i)
    writers.emplace_back([i] { cli({"settings", "set", json{{"k" + std::to_string(i), i}}.dump()}); });
  for (auto& w : writers) w.join();
  const json all = json::parse(cli({"settings"}).stdout_text);
  for (int i = 0; i < 20; ++i) CHECK(all["k" + std::to_string(i)] == i);
  CHECK(all["rev"] == 21);
  fs::remove(file);
}

// `script` in sh with the CLI's environment ($1 the CLI, then `args`): for stdin and limits cli() can't give
ProcessResult cli_sh(const std::string& script, std::vector<std::string> args = {}) {
  args.insert(args.begin(), {"sh", "-c", script, "sh", std::string(PAPERBOAT_BIN_DIR) + "/paperboat"});
  return ProcessRunner::run_sync(args, {}, {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()}, {"XDG_DATA_HOME", (kHome / "xdg").string()}, {"PAPERBOAT_DATA_DIR", data_dir()}, {"PAPERBOAT_LAUNCHER_SOCKET", ""}}, std::chrono::seconds(30));
}

TEST_CASE("settings: nothing written over a file it can't read, nor a cut file on a failed write; a patch on stdin", "[cli]") {
  const fs::path file = kHome / "settings.json";
  fs::create_directories(kHome);
  // a file that isn't JSON: refused, kept aside as settings.json.bad-<time>, never overwritten; the next change starts afresh
  std::ofstream(file) << R"({"theme": "dark", "editor.keymap": "vim",)";
  const auto r = cli({"settings", "set", R"({"scale": 1.25})"});
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text + r.stdout_text, ContainsSubstring("isn't JSON: kept as"));
  CHECK_FALSE(fs::exists(file));
  int kept = 0;
  for (const auto& e : fs::directory_iterator(kHome))
    if (e.path().filename().string().starts_with("settings.json.bad-")) {
      ++kept;
      std::ifstream in(e.path());
      CHECK(std::string((std::istreambuf_iterator<char>(in)), {}) == R"({"theme": "dark", "editor.keymap": "vim",)");
      fs::remove(e.path());
    }
  CHECK(kept == 1);
  CHECK(json::parse(cli({"settings", "set", R"({"scale": 1.25})"}).stdout_text)["scale"] == 1.25);
  // a write cut short (a full disk: here a file size limit) leaves the file as it was, and says so
  const std::string before = [&] { std::ifstream in(file); return std::string((std::istreambuf_iterator<char>(in)), {}); }();
  const std::string big = json{{"editor.themes", {{"mine", {{"base", std::string(4000, 'x')}}}}}}.dump();
  const auto cut = cli_sh(R"(trap '' XFSZ; ulimit -f 1; exec "$1" settings set "$2")", {big});
  CHECK(cut.exit_code != 0);
  CHECK_THAT(cut.stderr_text + cut.stdout_text, ContainsSubstring("the file stays as it was"));
  {
    std::ifstream in(file);
    CHECK(std::string((std::istreambuf_iterator<char>(in)), {}) == before);
  }
  // stdin, past any argument's limit (128 KiB)
  const std::string huge = json{{"editor.themes", {{"mine", {{"base", std::string(200000, 'y')}}}}}}.dump();
  std::ofstream(kHome / "patch.json") << huge;
  const auto in = cli_sh(R"("$1" settings set < "$2")", {(kHome / "patch.json").string()});
  CHECK(in.exit_code == 0);
  CHECK(json::parse(cli({"settings"}).stdout_text)["editor.themes"]["mine"]["base"].get<std::string>().size() == 200000);
  // a killed writer's temp file goes with the next write; a patch nested 100 000 deep is refused, never a crash
  std::ofstream(kHome / "settings.json.4242.tmp") << "{\"cut";
  CHECK(cli({"settings", "set", R"({"scale": 1})"}).exit_code == 0);
  CHECK_FALSE(fs::exists(kHome / "settings.json.4242.tmp"));
  std::ofstream(kHome / "patch.json") << "{\"a\":" << std::string(100000, '[') << std::string(100000, ']') << "}";
  const auto deep = cli_sh(R"("$1" settings set < "$2")", {(kHome / "patch.json").string()});
  CHECK(deep.exit_code == 2);
  CHECK_THAT(deep.stderr_text + deep.stdout_text, ContainsSubstring("nested more than 64 deep"));
  // a hand-edited file nested 100 000 deep: read as none (never a crash), kept aside by the next write
  std::ofstream(file) << "{\"a\":" << std::string(100000, '[') << std::string(100000, ']') << "}";
  const auto deep_read = cli({"settings"});
  CHECK(deep_read.exit_code == 0);
  CHECK(json::parse(deep_read.stdout_text) == json::object());
  CHECK(cli({"settings", "set", R"({"scale": 1})"}).exit_code != 0);   // "isn't JSON: kept as …"
  CHECK_FALSE(fs::exists(file));
  for (const auto& e : fs::directory_iterator(kHome))
    if (e.path().filename().string().starts_with("settings.json.bad-")) fs::remove(e.path());
  fs::remove(file);
  fs::remove(kHome / "patch.json");
}

TEST_CASE("settings set with $fill: only what the file hasn't, a table merged by name, in one locked write", "[cli]") {
  const fs::path file = kHome / "settings.json";
  fs::create_directories(kHome);
  std::ofstream(file) << R"({"version": 1, "editor.keymap": "vim", "editor.themes": {"mine": {"base": "fleet"}}})";
  const json s = json::parse(cli({"settings", "set", R"({"$fill": true, "editor.keymap": "helix", "editor.lineHeight": 24,
    "editor.themes": {"mine": {"base": "paperboat"}, "paper2": {"base": "paperboat"}}, "moved.malachite.toml": true})"})
                                 .stdout_text);
  CHECK(s["editor.keymap"] == "vim");                              // there already: stays
  CHECK(s["editor.lineHeight"] == 24);                             // missing: filled
  CHECK(s["editor.themes"]["mine"]["base"] == "fleet");            // a name there stays
  CHECK(s["editor.themes"]["paper2"]["base"] == "paperboat");      // a new name joins
  CHECK(s["moved.malachite.toml"] == true);                        // marked in the same write
  CHECK_FALSE(s.contains("$fill"));
  // two apps moving at once: both land (the lock), each table name kept
  std::vector<std::thread> both;
  for (const std::string name : {"a", "b"})
    both.emplace_back([name] { cli({"settings", "set", json{{"$fill", true}, {"editor.themes", {{name, {{"base", "fleet"}}}}}, {"moved." + name, true}}.dump()}); });
  for (auto& t : both) t.join();
  const json after = json::parse(cli({"settings"}).stdout_text);
  CHECK(after["editor.themes"].contains("a"));
  CHECK(after["editor.themes"].contains("b"));
  CHECK(after["moved.a"] == true);
  CHECK(after["moved.b"] == true);
  fs::remove(file);
}

TEST_CASE("apps.toml opens: a bad extension or one in two apps fails, saying which", "[cli]") {
  const fs::path data = kHome / "opens-data";
  fs::create_directories(data);
  const auto with = [&](const std::string& opens) {
    std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"a\"\nlabel = \"A\"\nopens = [\"md\"]\n[[apps]]\nname = \"b\"\nlabel = \"B\"\nopens = " << opens << "\n";
    return cli({"app", "list", "--json"}, data);
  };
  CHECK(json::parse(with(R"(["psf", "pst"])").stdout_text)[1]["opens"] == json::array({"psf", "pst"}));
  const auto error = [&](const std::string& opens) { return json::parse(with(opens).stdout_text)["error"].get<std::string>(); };
  CHECK_THAT(error(R"(["md"])"), ContainsSubstring(".md is in both a's and b's opens"));
  CHECK_THAT(error(R"([".psf"])"), ContainsSubstring("b's opens has \".psf\""));
  CHECK_THAT(error(R"(["PSF"])"), ContainsSubstring("lower case"));
  CHECK_THAT(error("[3]"), ContainsSubstring("a value that isn't a string"));
  CHECK_THAT(error(R"("md")"), ContainsSubstring("b's opens is a list"));  // a string alone is no list
  CHECK(with("[3]").exit_code != 0);
  fs::remove_all(data);
}

// ── an app's own manifest, app.toml (P9, pb#261): what its apps.toml entry said, in the app's folder ──

namespace {
// A checkout of an app with an app.toml: a server on its port, an icon, a command word and its commands.toml.
fs::path app_folder(const std::string& name, int port, const std::string& extra = "", const std::string& word = "") {
  const fs::path dir = kHome / (name + "-src");
  fs::create_directories(dir / "bin");
  std::ofstream(dir / "app.toml") << "name = \"" << name << "\"\nlabel = \"" << name << " app\"\ndescription = \"One of yours\"\n"
                                  << "launch = \"bin/serve\"\nport = " << port << "\nicon = \"icon.png\"\n"
                                  << (word.empty() ? "" : "commands = [\"" + word + "\"]\n") << extra;
  std::ofstream(dir / "icon.png") << "png";
  std::ofstream(dir / "bin" / "serve") << "#!/bin/sh\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  std::ofstream(dir / "bin" / "cli") << "#!/bin/sh\necho \"" << name << " got: $*\"\n";
  for (const char* f : {"serve", "cli"}) fs::permissions(dir / "bin" / f, fs::perms::owner_all);
  if (!word.empty())
    std::ofstream(dir / "commands.toml") << "cli = \"bin/cli\"\n[[command]]\nid = \"" << name << ".go\"\nname = \"" << word
                                         << "\"\nargs = \"<x>\"\ndesc = \"Go\"\ngroup = \"Apps\"\n";
  return dir;
}

json app_named(const json& list, const std::string& name) {
  for (const auto& x : list)
    if (x["name"] == name) return x;
  return nullptr;
}
}  // namespace

TEST_CASE("apps.toml views: the types an app opens without owning them, carried by app list; a bad one fails, saying which", "[cli]") {
  const fs::path data = kHome / "views-data";
  fs::create_directories(data);
  const auto with = [&](const std::string& views) {
    std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"a\"\nlabel = \"A\"\nopens = [\"md\"]\nviews = [\"pbr\"]\n[[apps]]\nname = \"b\"\nlabel = \"B\"\nopens = [\"jl\"]\nviews = " << views << "\n";
    return cli({"app", "list", "--json"}, data);
  };
  const auto good = json::parse(with(R"(["pbr"])").stdout_text);
  CHECK(good[0]["views"] == json::array({"pbr"}));
  CHECK(good[1]["views"] == json::array({"pbr"}));  // every app views a type: none owns it, so no "in both"
  CHECK(good[1]["opens"] == json::array({"jl"}));
  const auto error = [&](const std::string& views) { return json::parse(with(views).stdout_text)["error"].get<std::string>(); };
  CHECK_THAT(error(R"([".pbr"])"), ContainsSubstring("b's views has \".pbr\""));
  CHECK_THAT(error(R"(["PBR"])"), ContainsSubstring("lower case"));
  CHECK_THAT(error("[3]"), ContainsSubstring("a value that isn't a string"));
  CHECK_THAT(error(R"("pbr")"), ContainsSubstring("b's views is a list"));
  CHECK_THAT(error(R"(["jl"])"), ContainsSubstring("b's views has .jl, which it also opens"));
  CHECK(with(R"(["jl"])").exit_code != 0);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"a\"\nlabel = \"A\"\n";  // none: an empty list
  CHECK(json::parse(cli({"app", "list", "--json"}, data).stdout_text)[0]["views"] == json::array());
  fs::remove_all(data);
}

TEST_CASE("app.toml: an app no apps.toml lists installs from its folder, opens, adds its commands and its opens", "[cli]") {
  const fs::path data = kHome / "data", p1 = kHome / "p1";
  fs::create_directories(data);
  fs::create_directories(p1);
  std::ofstream(data / "apps.toml") << "";
  const fs::path src = app_folder("patio", 27250, "opens = [\"rosbag\"]\nuses = [\"julia-package\"]\n", "patio-go");
  CHECK(cli({"patio-go", "x"}, data).exit_code == 2);  // not installed: no such word
  const auto i = cli({"app", "install", "patio", "--from", src.string(), "--json"}, data);
  INFO(i.stdout_text << i.stderr_text);
  REQUIRE(i.ok());
  const json app = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "patio");
  REQUIRE(app.is_object());
  CHECK(app["label"] == "patio app");
  CHECK(app["description"] == "One of yours");
  CHECK(app["opens"] == json::array({"rosbag"}));
  CHECK(app["types"] == json::object());
  CHECK(app["actions"] == json::array());
  CHECK(app["uses"] == json::array({"julia-package"}));
  CHECK(app["installed"]["from"] == fs::canonical(src).string());
  CHECK(app["available"].is_null());  // no repo: nothing to ask GitHub
  const auto go = cli({"patio-go", "x"}, data);
  CHECK(go.ok());
  CHECK(go.stdout_text == "patio got: patio-go x\n");
  // what it starts finds the app's folder (QA of 0.6.0, N2: paperboat-station reads its engine's schema there)
  std::ofstream(src / "bin" / "cli") << "#!/bin/sh\necho \"$PAPERBOAT_APP_DIR\"\n";
  CHECK(cli({"patio-go", "x"}, data).stdout_text == (kHome / "apps" / "patio").string() + "\n");
  const auto o = cli({"app", "open", "patio", p1.string(), "--no-open", "--json"}, data);
  INFO(o.stdout_text << o.stderr_text);
  REQUIRE(o.ok());
  const json s = json::parse(o.stdout_text);
  CHECK(s["port"] == 27250);
  CHECK_THAT(s["url"].get<std::string>(), ContainsSubstring(":27250/"));
#ifdef __linux__
  std::stringstream desktop;
  desktop << std::ifstream(kHome / "xdg" / "applications" / "paperboat-patio.desktop").rdbuf();
  CHECK_THAT(desktop.str(), ContainsSubstring("Icon=" + fs::canonical(src / "icon.png").string()));  // its app.toml's icon
#endif
  CHECK(json::parse(cli({"about", "--json"}, data).stdout_text)["apps"][0]["name"] == "patio");
  CHECK(cli({"app", "stop", "patio"}, data).ok());
  CHECK(cli({"app", "uninstall", "patio"}, data).ok());
  CHECK_FALSE(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "patio").is_object());
  fs::remove_all(kHome);
}

TEST_CASE("app.toml: an installed app's own app.toml wins over its apps.toml entry", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Old\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27251\nopens = [\"old\"]\n";
  json before = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demo");
  CHECK(before["label"] == "Old");
  CHECK(before["actions"] == json::array());
  const fs::path src = app_folder("demo", 27252, "opens = [\"new\"]\n[packages]\n");
  REQUIRE(cli({"app", "install", "demo", "--from", src.string()}, data).ok());
  const json after = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demo");
  CHECK(after["label"] == "demo app");
  CHECK(after["opens"] == json::array({"new"}));
  CHECK(after["repo"] == "x/demo");  // where its releases are, until the index has it
  // a folder's app.toml is the app it names
  const auto other = cli({"app", "install", "other", "--from", src.string()}, data);
  CHECK(other.exit_code == 2);
  CHECK_THAT(other.stderr_text, ContainsSubstring("is demo's, not other's"));
  CHECK(cli({"app", "uninstall", "demo"}, data).ok());
  fs::remove_all(kHome);
}

namespace {
std::string slurp(const fs::path& f);
}

// Before apps.toml goes: what it says of an installed app whose release had no app.toml is written into the app
TEST_CASE("app.toml: an installed release that came with none gets one, and stays known with no apps.toml", "[cli]") {
  const fs::path data = kHome / "data", checkout = kHome / "linked-src";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27261\nopens = [\"dmo\"]\n"
                                    << "[[apps]]\nname = \"lacks\"\nlabel = \"Lacks\"\nlaunch = \"bin/serve\"\nport = 27262\nhosts = [\"template\"]\n"
                                    << "[[apps]]\nname = \"linked\"\nlabel = \"Linked\"\nlaunch = \"bin/serve\"\nport = 27263\n";
  for (const fs::path& dir : {kHome / "apps" / "demo", kHome / "apps" / "lacks", checkout}) {
    fs::create_directories(dir / "bin");
    std::ofstream(dir / "bin" / "serve") << "";
  }
  for (const char* n : {"demo", "lacks"}) std::ofstream(kHome / "apps" / (std::string(n) + ".toml")) << "version = \"1.0.0\"\n";  // as a release install leaves them
  REQUIRE(cli({"app", "install", "linked", "--from", checkout.string()}, data).ok());
  REQUIRE(cli({"app", "list"}, data).ok());
  CHECK(slurp(kHome / "apps" / "demo" / "app.toml").starts_with("# Written by Paperboat"));
  CHECK_FALSE(fs::exists(kHome / "apps" / "lacks" / "app.toml"));  // its release has no `template` kind: apps.toml still stands for it
  CHECK_FALSE(fs::exists(checkout / "app.toml"));                  // a checkout is yours
  std::ofstream(data / "apps.toml") << "";
  const json demo = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demo");
  CHECK(demo["label"] == "Demo");
  CHECK(demo["opens"] == json::array({"dmo"}));
  CHECK(cli({"app", "check", (kHome / "apps" / "demo").string()}, data).ok());
  fs::remove_all(kHome);
}

// QA of 0.6.0, N1a: with the folder of a linked app gone, app list failed on it; it lists it and leaves the rest to doctor
TEST_CASE("app list: an app whose checkout is gone is listed, with its version, not refused", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path src = app_folder("qfile", 27258, "", "qfile-go");
  REQUIRE(cli({"app", "install", "qfile", "--from", src.string()}, data).ok());
  fs::remove_all(src);
  const auto r = cli({"app", "list"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("qfile"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("installed"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("no app named"));
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "qfile").is_object());
  CHECK(cli({"app", "uninstall", "qfile"}, data).ok());
  fs::remove_all(kHome);
}

// QA of 0.6.0, N1a: the arrow of an update (→, three bytes) is one column in a table
TEST_CASE("a table pads by the columns a text takes, not its bytes", "[cli]") {
  using paperboat::text::columns;
  CHECK(columns("1.0.0") == 5);
  CHECK(columns("1.0.0 → 1.1.0") == 13);
  CHECK(columns("✗ unreachable") == 13);
  CHECK(columns("") == 0);
}

TEST_CASE("app.toml: a local app that clashes with an installed app is refused, the clash named", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  REQUIRE(cli({"app", "install", "first", "--from", app_folder("first", 27253, "opens = [\"md\"]\n", "first-go").string()}, data).ok());
  const auto opens = cli({"app", "install", "second", "--from", app_folder("second", 27254, "opens = [\"txt\", \"md\"]\n").string()}, data);
  CHECK(opens.exit_code == 2);
  CHECK_THAT(opens.stderr_text, ContainsSubstring("second opens .md, which first opens"));
  const auto word = cli({"app", "install", "third", "--from", app_folder("third", 27255, "", "first-go").string()}, data);
  CHECK(word.exit_code == 2);
  CHECK_THAT(word.stderr_text, ContainsSubstring("the command 'first-go', which first adds"));
  CHECK_FALSE(fs::exists(kHome / "apps" / "second"));
  CHECK_FALSE(fs::exists(kHome / "apps" / "third.toml"));
  // the same port is no clash: a second app on it takes a free one when the first is open (30500-30599)
  CHECK(cli({"app", "install", "fourth", "--from", app_folder("fourth", 27253).string()}, data).ok());
  // and installing an app again is no clash with itself
  CHECK(cli({"app", "install", "first", "--from", (kHome / "first-src").string()}, data).ok());
  CHECK(cli({"app", "uninstall", "--all"}, data).ok());
  fs::remove_all(kHome);
}

TEST_CASE("app check: each bad field of an app.toml refused with its message", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path good = app_folder("good", 27256, "runtimes = [\"julia@1.11\"]\nopens = [\"md\"]\nuses = [\"julia-package\"]\n[packages]\njulixplot = \"0.4.1\"\n", "good-go");
  const auto ok = cli({"app", "check", good.string(), "--json"});
  INFO(ok.stdout_text << ok.stderr_text);
  CHECK(ok.ok());
  CHECK(json::parse(ok.stdout_text)["ok"] == true);
  CHECK(json::parse(ok.stdout_text)["name"] == "good");
  CHECK_THAT(cli({"app", "check", good.string()}).stdout_text, ContainsSubstring("good is a good app.toml"));
  CHECK_THAT(cli({"app", "check", kHome.string()}).stderr_text, ContainsSubstring("has no app.toml"));
  // QA N12: a path that isn't there, or isn't a folder, is said so
  const auto none = cli({"app", "check", (kHome / "nonexistent").string()});
  CHECK(none.exit_code == 2);
  CHECK_THAT(none.stderr_text, ContainsSubstring("no folder " + (kHome / "nonexistent").string()));
  CHECK_THAT(none.stderr_text, !ContainsSubstring("has no app.toml"));
  CHECK_THAT(cli({"app", "check", (good / "app.toml").string()}).stderr_text, ContainsSubstring("app.toml is not a folder"));
  fs::create_directories(kHome / "outside");
  std::ofstream(kHome / "outside" / "run") << "#!/bin/sh\n";
  // each line: what replaces a field of the good one (a key's whole line), and what the check says of it
  const std::vector<std::tuple<std::string, std::string, std::string>> cases = {
      {"name", "", "name is missing"},
      {"name", "name = \"Bad Name\"", "isn't an app's name"},
      {"label", "", "label is missing"},
      {"label", "label = 3", "label must be a string"},
      {"launch", "", "launch is missing"},
      {"launch", "launch = \"../outside/run\"", "isn't a path inside the app's folder"},
      {"launch", "launch = \"/bin/sh\"", "isn't a path inside the app's folder"},
      {"launch", "launch = \"bin/nothing\"", "launch 'bin/nothing' isn't in the folder"},
      {"launch", "launch = \"bin/out\"", "leads out of the app's folder"},
      {"port", "", "port is missing"},
      {"port", "port = 80", "must be a port number"},
      {"port", "port = \"30475\"", "must be a port number"},
      {"icon", "icon = \"../icon.png\"", "icon '../icon.png' isn't a path inside"},
      {"icon", "icon = \"none.png\"", "icon 'none.png' isn't in the folder"},
      {"icon", "icon = \"bin/serve\"", "must be a .png or an .svg"},
      {"runtimes", "runtimes = [\"julia\"]", "runtimes is a list of runtimes"},
      {"commands", "commands = [\"good-go\", \"app\"]", "has 'app', a word of paperboat's own"},
      {"commands", "commands = [\"Go Go\", \"good-go\"]", "has a word that isn't one"},
      {"commands", "commands = []", "lacks 'good-go', a word its commands.toml adds"},
      {"hosts", "hosts = [\"app\"]", "has 'app', a kind paperboat installs itself"},
      {"hosts", "hosts = \"toolkit\"", "hosts is a list of app package kinds"},
      {"hosts", "hosts = [\"template\"]", "the folder has no addons.toml declaring them"},
      {"opens", "opens = [\".md\"]", "opens has \".md\""},
      {"opens", "opens = \"md\"", "opens is a list"},
      {"views", "views = [\".pbr\"]", "views has \".pbr\""},
      {"views", "views = \"pbr\"", "views is a list"},
      {"views", "views = [\"md\"]", "views has .md, which it also opens"},
      {"uses", "uses = [3]", "uses has a kind that isn't one"},
      {"version", "version = \"1.0.0\"", "version isn't for app.toml: the app's version is its package's"},
      {"lauch", "lauch = \"bin/other\"", "lauch is unknown"},
      {"permissions", "permissions = [\"network\"]", "permissions is unknown"},
      {"repo", "repo = \"elsewhere/good\"", "repo is unknown"},
      {"paperboat", "paperboat = \">=9.0.0\"", "paperboat isn't for app.toml: the Paperboat the app needs is its package's"},
      {"[packages]", "[packages]\njulixplot = \"latest\"", "pins julixplot at a version that isn't one"},
  };
  fs::create_symlink(kHome / "outside" / "run", good / "bin" / "out");
  std::stringstream original;
  original << std::ifstream(good / "app.toml").rdbuf();
  for (const auto& [key, line, said] : cases) {
    std::string text, l;
    std::istringstream in(original.str());
    bool replaced = false, in_packages = false;
    while (std::getline(in, l)) {
      if (l.starts_with("[packages]")) in_packages = true;
      if (in_packages && key == "[packages]") continue;
      if (!in_packages && (l.starts_with(key + " ") || l.starts_with(key + "="))) {
        if (!line.empty()) text += line + "\n";
        replaced = true;
        continue;
      }
      text += l + "\n";
    }
    if (!replaced && key != "[packages]") text = line + "\n" + text;  // a key the good one hasn't
    if (key == "[packages]") text += line + "\n";
    std::ofstream(good / "app.toml") << text;
    const auto r = cli({"app", "check", good.string(), "--json"});
    INFO(key << " → " << line << "\n"
             << text << r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 1);
    const json j = json::parse(r.stdout_text);
    CHECK(j["ok"] == false);
    std::string problems;
    for (const auto& x : j["problems"]) problems += x.get<std::string>() + "\n";
    CHECK_THAT(problems, ContainsSubstring(said));
    // and app install from it refuses, saying it
    const auto i = cli({"app", "install", j["name"].is_string() && !j["name"].get<std::string>().empty() ? j["name"].get<std::string>() : "good",
                        "--from", good.string()},
                       data);
    CHECK(i.exit_code == 2);
    CHECK_FALSE(fs::exists(kHome / "apps" / "good.toml"));
  }
  std::ofstream(good / "app.toml") << "name = \"good\"\nlabel = ";
  CHECK(cli({"app", "check", good.string()}).exit_code == 1);  // not TOML: said, never a crash
  fs::remove_all(kHome);
}

TEST_CASE("app actions: app check validates declarations and app list reads them without running commands", "[cli][app]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"registryapp\"\nlabel = \"Registry app\"\nopens = [\"txt\"]\n"
                                    << "[apps.types.txt]\nlabel = \"Text file\"\nnew = \"Text file\"\n"
                                    << "[[apps.actions]]\nid = \"inspect\"\nlabel = \"Inspect\"\ntypes = [\"txt\", \"mo\", \"@hub\"]\nrun = \"page\"\n";
  const json registry = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "registryapp");
  CHECK(registry["types"] == json{{"txt", {{"label", "Text file"}, {"new", "Text file"}}}});
  CHECK(registry["actions"][0]["name"] == "registryapp.inspect");

  const std::string valid =
      "opens = [\"mo\"]\n"
      "[types.mo]\nlabel = \"Modelica model\"\nicon = \"file-code\"\nnew = \"Modelica model (.mo)\"\n"
      "[[actions]]\nid = \"open\"\nlabel = \"Open in Good\"\nicon = \"link-external\"\n"
      "types = [\"mo\", \"psf\", \"@hub\"]\nrun = \"page\"\nwhere = [\"menu\", \"search\"]\nprimary = true\n"
      "[[actions]]\nid = \"run\"\nlabel = \"Run file\"\ntypes = [\"mo\", \"@station\"]\n"
      "run = \"cli\"\ncli = \"good-go run {file} {hub} {port}\"\n";
  const fs::path good = app_folder("good", 27259, valid, "good-go");
  const auto checked = cli({"app", "check", good.string(), "--json"}, data);
  INFO(checked.stdout_text << checked.stderr_text);
  REQUIRE(checked.ok());

  const auto bad = [&](const std::string& extra, const std::string& expected) {
    std::ofstream(good / "app.toml") << "name = \"good\"\nlabel = \"good app\"\nlaunch = \"bin/serve\"\nport = 27259\ncommands = [\"good-go\"]\n"
                                     << extra;
    const auto result = cli({"app", "check", good.string(), "--json"}, data);
    INFO(extra << result.stdout_text << result.stderr_text);
    CHECK(result.exit_code == 1);
    const json body = json::parse(result.stdout_text);
    CHECK(body["ok"] == false);
    REQUIRE(body["problems"].size() == 1);
    CHECK(body["problems"][0] == (good / "app.toml").string() + ": " + expected);
  };
  bad("opens = [\"mo\"]\n[types.psf]\nlabel = \"Flow\"\n", "types.psf names a type the app doesn't open");
  bad("[[actions]]\nid = \"same\"\nlabel = \"One\"\ntypes = [\"mo\"]\nrun = \"page\"\n[[actions]]\nid = \"same\"\nlabel = \"Two\"\ntypes = [\"mo\"]\nrun = \"page\"\n", "actions[1].id duplicates action same");
  bad("[[actions]]\nid = \"open\"\nlabel = \"Open\"\ntypes = [\"@project\"]\nrun = \"page\"\n", "actions[0].types has unknown place '@project' (use @hub or @station)");
  bad("[[actions]]\nid = \"open\"\nlabel = \"Open\"\ntypes = [\"mo\"]\nrun = \"page\"\nwhere = [\"toolbar\"]\n", "actions[0].where has an unknown place 'toolbar' (use menu, search, card or notch)");
  bad("[[actions]]\nid = \"open\"\nlabel = \"Open\"\ntypes = [\"mo\"]\nrun = \"page\"\nextra = true\n", "actions[0].extra is unknown");
  bad("[[actions]]\nid = \"run\"\nlabel = \"Run\"\ntypes = [\"mo\"]\nrun = \"cli\"\ncli = \"good-go run {workspace}\"\n", "actions[0].cli has unsupported placeholder {workspace}");
  bad("[[actions]]\nid = \"run\"\nlabel = \"Run\"\ntypes = [\"mo\"]\nrun = \"cli\"\ncli = \"paperboat run {file}\"\n", "actions[0].cli starts with 'paperboat', which isn't one of the app's commands");
  bad("[[actions]]\nid = \"one\"\nlabel = \"One\"\ntypes = [\"mo\"]\nrun = \"page\"\nprimary = true\n[[actions]]\nid = \"two\"\nlabel = \"Two\"\ntypes = [\"mo\"]\nrun = \"page\"\nprimary = true\n", "actions[1].primary conflicts with actions[0] for .mo");

  std::ofstream(good / "app.toml") << "name = \"good\"\nlabel = \"good app\"\nlaunch = \"bin/serve\"\nport = 27259\ncommands = [\"good-go\"]\n"
                                   << valid;
  REQUIRE(cli({"app", "install", "good", "--from", good.string()}, data).ok());
  const json listed = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "good");
  CHECK(listed["types"] == json{{"mo", {{"label", "Modelica model"}, {"icon", "file-code"}, {"new", "Modelica model (.mo)"}}}});
  CHECK(listed["actions"] == json::array({json{{"id", "open"}, {"name", "good.open"}, {"label", "Open in Good"}, {"icon", "link-external"}, {"types", {"mo", "psf", "@hub"}}, {"run", "page"}, {"where", {"menu", "search"}}, {"primary", true}, {"description", ""}, {"alias", json::array()}},
                                          json{{"id", "run"}, {"name", "good.run"}, {"label", "Run file"}, {"types", {"mo", "@station"}}, {"run", "cli"}, {"cli", "good-go run {file} {hub} {port}"}, {"description", ""}, {"alias", json::array()}}}));
  CHECK(listed["actions"][1]["cli"] == "good-go run {file} {hub} {port}");
  CHECK_FALSE(fs::exists(kHome / "action-ran"));
  REQUIRE(cli({"app", "uninstall", "good"}, data).ok());

  // what a newer Paperboat may read: the action is left out, or its new key passed over, and the app installs all the same
  std::ofstream(good / "app.toml") << "name = \"good\"\nlabel = \"good app\"\nlaunch = \"bin/serve\"\nport = 27259\ncommands = [\"good-go\"]\nopens = [\"mo\"]\n"
                                   << "[types.psf]\nlabel = \"Not its own\"\n[types.mo]\nlabel = \"Model\"\ncolour = \"red\"\n"
                                   << "[[actions]]\nid = \"open\"\nlabel = \"Open\"\ntypes = [\"mo\"]\nrun = \"page\"\nhint = \"new\"\n"
                                   << "[[actions]]\nid = \"ask\"\nlabel = \"Ask\"\ntypes = [\"mo\"]\nrun = \"server\"\n"
                                   << "[[actions]]\nid = \"held\"\nlabel = \"Held\"\ntypes = [\"mo\"]\nrun = \"page\"\npermissions = [\"network\"]\n"
                                   << "[[actions]]\nid = \"other\"\nlabel = \"Other\"\ntypes = [\"mo\"]\nrun = \"cli\"\ncli = \"runtime prune\"\n";
  CHECK(json::parse(cli({"app", "check", good.string(), "--json"}, data).stdout_text)["problems"].size() == 6);
  REQUIRE(cli({"app", "install", "good", "--from", good.string()}, data).ok());
  const json newer = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "good");
  CHECK(newer["types"] == json{{"mo", {{"label", "Model"}}}});
  REQUIRE(newer["actions"].size() == 1);
  CHECK(newer["actions"][0]["name"] == "good.open");
  fs::remove_all(kHome);
}

// What the search finds an app's action by, and what has to be picked for it. All of it is text, and short
TEST_CASE("app actions: a sentence, other words, and what has to be picked", "[cli][app]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const std::string action = "[[actions]]\nid = \"extrude\"\nlabel = \"Extrude…\"\n";
  const fs::path solid = app_folder("solid", 27260,
                                    "alias = [\"cad\", \"solid modelling\"]\n" + action +
                                        "description = \"Push a flat profile into a solid along a direction.\"\nalias = [\"pad\", \"make 3d\"]\non = [\"face\", \"file.step\"]\n");
  const auto check = [&](const std::string& extra) {
    std::ofstream(solid / "app.toml") << "name = \"solid\"\nlabel = \"solid app\"\nlaunch = \"bin/serve\"\nport = 27260\n"
                                      << extra;
    const auto r = cli({"app", "check", solid.string(), "--json"}, data);
    INFO(r.stderr_text);
    json out = json::parse(r.stdout_text);
    for (const char* key : {"problems", "warnings"})
      for (json& line : out[key]) line = line.get<std::string>().substr((solid / "app.toml").string().size() + 2);
    return out;
  };

  REQUIRE(cli({"app", "install", "solid", "--from", solid.string()}, data).ok());
  const json listed = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "solid");
  CHECK(listed["alias"] == json{"cad", "solid modelling"});
  // without `types` it is for what is picked in the app itself, and without `run` the app's page does it
  CHECK(listed["actions"] == json::array({json{{"id", "extrude"}, {"name", "solid.extrude"}, {"label", "Extrude…"}, {"run", "page"}, {"on", {"face", "file.step"}}, {"description", "Push a flat profile into a solid along a direction."}, {"alias", {"pad", "make 3d"}}}}));

  // what doesn't count is a warning, and the rest is read: the app opens without it
  json out = check("alias = [\"cad\", \"" + std::string(25, 'x') + "\"]\n" + action + "on = [\"face\"]\ndescription = \"" + std::string(81, 'y') + "\"\nalias = [\"pad\", \"two\\nlines\"]\n");
  CHECK(out["ok"] == true);
  REQUIRE(out["warnings"].size() == 4);  // and that the app itself has no sentence
  CHECK_THAT(out["warnings"][0].get<std::string>(), ContainsSubstring("is longer than 24 characters"));
  CHECK_THAT(out["warnings"][1].get<std::string>(), ContainsSubstring("actions[0].description: 81 characters, and 80 are shown"));
  CHECK_THAT(out["warnings"][2].get<std::string>(), ContainsSubstring("actions[0].alias: a word is empty or isn't text"));

  const std::vector<std::pair<std::string, std::string>> bad = {
      {action, "actions[0].types must be a list of file types or places"},  // for neither a file nor something picked
      {action + "on = [\"The face\"]\n", "actions[0].on has 'The face', which isn't a kind of thing to pick: \"block\", \"face\", \"file.mo\""},
      {action + "on = \"face\"\n", "actions[0].on must be a list of strings"},
      {action + "on = []\n", "actions[0].on must name at least one kind of thing to pick, and at most 8"},
      {action + "on = [\"face\"]\nalias = [1]\n", "actions[0].alias must be a list of strings"},
      {action + "on = [\"face\"]\ndescription = 1\n", "actions[0].description must be a string: one short sentence"},
      {"[[actions]]\nid = \"a\"\non = [\"face\"]\nlabel = \"" + std::string(81, 'z') + "\"\n", "actions[0].label must be one line of at most 80 characters"},
      {"alias = \"cad\"\n", "alias is a list of other words for the app: alias = [\"notebook\"]"},
  };
  for (const auto& [extra, said] : bad) {
    INFO(extra);
    out = check(extra);
    CHECK(out["ok"] == false);
    CHECK(out["problems"] == json::array({said}));
  }
  fs::remove_all(kHome);
}

// What a search finds badly is named before it is published, and is never more than a warning
TEST_CASE("app check and package check name what has no sentence, no other words, or a word that is another's name", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"other\"\nlabel = \"Other app\"\ndescription = \"Something else\"\nopens = [\"mo\"]\n"
                                    << "[[apps.actions]]\nid = \"check\"\nlabel = \"Check model…\"\ntypes = [\"mo\"]\nrun = \"page\"\n";
  const auto warnings = [&](const std::string& what, const fs::path& at, const fs::path& file) {
    const auto r = cli({what, "check", at.string(), "--json"}, data);
    INFO(r.stdout_text << r.stderr_text);
    CHECK(r.ok());
    std::vector<std::string> out;
    const json said = json::parse(r.stdout_text);
    for (const json& w : said["warnings"]) {
      CHECK(w.get<std::string>().starts_with(file.string() + ": "));
      out.push_back(w.get<std::string>().substr(file.string().size() + 2));
    }
    return out;
  };
  const std::string sentence = "missing: one sentence that says what it is for",
                    words = "missing: four to eight other words people use for it, for the search (a Paperboat up to 0.15.0 refuses a manifest with them)";

  const fs::path app = app_folder("solid", 27260, "");
  const auto write = [&](const std::string& rest) {
    std::ofstream(app / "app.toml") << "name = \"solid\"\nlabel = \"Solid\"\nlaunch = \"bin/serve\"\nport = 27260\n"
                                    << rest;
    return warnings("app", app, app / "app.toml");
  };
  const std::string open = "[[actions]]\nid = \"open\"\nlabel = \"Open in Solid\"\non = [\"face\"]\n", mine = "description = \"Solids from faces.\"\nalias = [\"cad\", \"solid\"]\n";
  CHECK(write("") == std::vector<std::string>{"description: " + sentence, "alias: " + words});
  CHECK(write(mine + open) == std::vector<std::string>{"actions[0].description: " + sentence, "actions[0].alias: " + words});
  CHECK(write(mine + open + "where = [\"card\"]\n").empty());  // not in the search
  // its own name is no news; another's would stand beside it: of this app, another app, what that does, a runtime
  CHECK(write("description = \"Solids from faces.\"\nalias = [\"solid\", \"open in solid\", \"other\", \"check model\", \"Python\"]\n" + open +
              "description = \"Opens it.\"\nalias = [\"pad\"]\n") ==
        std::vector<std::string>{"alias: 'open in solid' is the name of another one here, Open in Solid: who types it looks for that",
                                 "alias: 'other' is the name of the app Other app: who types it looks for that",
                                 "alias: 'check model' is the name of what Other app does, Check model…: who types it looks for that",
                                 "alias: 'Python' is the name of the runtime Python: who types it looks for that"});

  // a package: itself, and each thing in it when there is more than one
  const fs::path pkg = kHome / "pkg", file = pkg / "paperboat-package.toml";
  const auto package = [&](const std::string& said, const std::string& addons) {
    fs::create_directories(pkg / "a");
    fs::create_directories(pkg / "b");
    std::ofstream(file) << "paperboat-package = 1\n[package]\nname = \"kit\"\nversion = \"1.0.0\"\n"
                        << said << addons;
    return warnings("package", pkg, file);
  };
  const std::string one = "[[addon]]\nkind = \"demo-kit\"\nname = \"one\"\nsource = { path = \"a\" }\n", two = "[[addon]]\nkind = \"demo-kit\"\nname = \"two\"\nsource = { path = \"b\" }\n";
  CHECK(package("", one) == std::vector<std::string>{"package.description: " + sentence, "package.alias: " + words});
  CHECK(package("description = \"A kit.\"\nalias = [\"tools\"]\n", one).empty());
  CHECK(package("description = \"A kit.\"\nalias = [\"tools\"]\n", one + "description = \"The first.\"\nalias = [\"two\"]\n" + two) ==
        std::vector<std::string>{"addon[0].alias: 'two' is the name of another one here, two: who types it looks for that", "addon[1].description: " + sentence, "addon[1].alias: " + words});

  // a toolkit's blocks, which the search finds each by itself: those without words on one line, then what is missing of the others
  const std::string kit = "[[addon]]\nkind = \"toolkit\"\nname = \"one\"\nprovides = [\"kalman\", \"pid\", \"lqr\"]\nsource = { path = \"a\" }\n", good = "description = \"A kit.\"\nalias = [\"tools\"]\n",
                    pid = "[[addon.blocks]]\ntype = \"pid\"\ndescription = \"Follows a value.\"\nalias = [\"controller\"]\n", kalman = "[[addon.blocks]]\ntype = \"kalman\"\n";
  CHECK(package(good, kit + pid) == std::vector<std::string>{"addon[0].blocks: " + sentence + ", of kalman, lqr (a Paperboat up to 0.15.0 refuses a manifest with [[addon.blocks]])"});
  CHECK(package(good, kit + pid + kalman + "label = \"Kalman filter\"\nalias = [\"pid\"]\n[[addon.blocks]]\ntype = \"lqr\"\ndescription = \"Weighs effort.\"\n") ==
        std::vector<std::string>{"addon[0].blocks.kalman.description: " + sentence, "addon[0].blocks.kalman.alias: 'pid' is the name of another one here, pid: who types it looks for that", "addon[0].blocks.lqr.alias: " + words});

  // a runtime's manifest
  const fs::path rt = kHome / "tiny.runtime.toml";
  std::ofstream(rt) << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\nalias = [\"julia\"]\n[native]\nrequires = \"sh\"\n";
  CHECK(warnings("package", rt, rt) == std::vector<std::string>{"description: " + sentence, "alias: 'julia' is the name of the runtime Julia: who types it looks for that"});
  fs::remove_all(kHome);
}

// A manifest written for a newer Paperboat opens in this one: only the checks, run before publishing, name what it doesn't know
TEST_CASE("app check and package check name a key Paperboat doesn't know, and an install passes over it", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const auto said_by = [](const ProcessResult& r) { return r.stdout_text + r.stderr_text; };
  const auto problems = [&](std::vector<std::string> args) {
    args.emplace_back("--json");
    const auto r = cli(args, data);
    INFO(r.stdout_text << r.stderr_text);
    const json j = json::parse(r.stdout_text);
    CHECK(r.exit_code == (j["problems"].empty() ? 0 : 1));
    CHECK(j["ok"] == j["problems"].empty());
    return j["problems"].get<std::vector<std::string>>();
  };

  const fs::path app = app_folder("later", 27258, "colour = \"red\"\n[[gestures]]\nid = \"check\"\n");
  CHECK(problems({"app", "check", app.string()}) == std::vector<std::string>{(app / "app.toml").string() + ": colour is unknown (a typo, or a newer format?)",
                                                                             (app / "app.toml").string() + ": gestures is unknown (a typo, or a newer format?)"});
  auto r = cli({"app", "install", "later", "--from", app.string()}, data);
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(said_by(r), !ContainsSubstring("unknown"));

  // a package with an app and a runtime in its folder: its own manifest and theirs
  const fs::path pkg = kHome / "pkg";
  fs::create_directories(pkg / "rt");
  const auto write = [&](const std::string& extra, const std::string& runtime, const std::string& path = "rt/tiny.runtime.toml") {
    std::ofstream(pkg / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"later-kit\"\nversion = \"1.0.0\"\n"
                                                  << extra
                                                  << "[[addon]]\nkind = \"runtime\"\nname = \"tinyrt\"\nsource = { path = \"" << path << "\" }\n";
    std::ofstream(pkg / "rt" / "tiny.runtime.toml") << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                                    << runtime << "[native]\nrequires = \"sh\"\n";
  };
  const std::string manifest = (pkg / "paperboat-package.toml").string(), runtime = (pkg / "rt" / "tiny.runtime.toml").string();
  write("", "");
  CHECK(problems({"package", "check", pkg.string()}).empty());
  CHECK_THAT(cli({"package", "check", pkg.string()}, data).stdout_text, ContainsSubstring("later-kit is a good paperboat-package.toml"));
  write("keywords = [\"tiny\"]\n", "summary = \"Small\"\n");
  CHECK(problems({"package", "check", pkg.string()}) == std::vector<std::string>{manifest + ": package.keywords: unknown (a typo, or a newer format?)",
                                                                                 runtime + ": summary: unknown (a typo, or a newer format?)"});
  CHECK(problems({"package", "check", runtime}) == std::vector<std::string>{runtime + ": summary: unknown (a typo, or a newer format?)"});
  r = cli({"package", "install", "--from", pkg.string()}, data);
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(said_by(r), !ContainsSubstring("unknown"));
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt" / "runtime.toml"));
  // its words, past the limits: a warning, and never a reason to refuse it
  write("", "alias = [\"" + std::string(25, 'x') + "\"]\n");
  CHECK(problems({"package", "check", pkg.string()}).empty());
  CHECK_THAT(cli({"package", "check", pkg.string()}, data).stdout_text, ContainsSubstring("warning: " + runtime + ": alias: 'xxxxx"));
  REQUIRE(cli({"package", "remove", "later-kit"}, data).ok());

  // what limits something is refused, by the check and by the install
  for (const auto& [extra, words, said] : std::vector<std::tuple<std::string, std::string, std::string>>{
           {"permissions = [\"network\"]\n", "", manifest + ": package.permissions: unknown"}, {"", "sandbox = \"strict\"\n", runtime + ": sandbox: unknown key"}}) {
    write(extra, words);
    const auto found = problems({"package", "check", pkg.string()});
    REQUIRE(found.size() == 1);
    CHECK_THAT(found[0], ContainsSubstring(said));
    r = cli({"package", "install", "--from", pkg.string()}, data);
    CHECK_FALSE(r.ok());
    CHECK_THAT(said_by(r), ContainsSubstring(said));
    CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));
  }
  // and so is one that says it needs a newer Paperboat, whatever keys it has
  write("paperboat = \">=99.0.0\"\nkeywords = [\"tiny\"]\n", "");
  r = cli({"package", "install", "--from", pkg.string()}, data);
  CHECK_FALSE(r.ok());
  CHECK_THAT(said_by(r), ContainsSubstring("later-kit needs Paperboat >=99.0.0"));
  write("", "", "rt/none.runtime.toml");
  CHECK(problems({"package", "check", pkg.string()}) == std::vector<std::string>{manifest + ": addon[0].source.path: 'rt/none.runtime.toml' isn't in the folder"});
  CHECK(cli({"app", "uninstall", "--all"}, data).ok());
  fs::remove_all(kHome);
}

// QA of 0.6.0, N12: a typo in `uses` passed, and the app never heard packages.changed for the kind it meant
TEST_CASE("app check: a kind in uses that nothing declares is a problem, one that something does is not", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  // another app, not installed here, hosts `template`: the registry (apps.toml, the indexes' copies) knows its kinds
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"other\"\nrepo = \"x/other\"\nlaunch = \"bin/serve\"\nport = 27230\nhosts = [\"template\"]\n";
  const auto check = [&](const std::string& uses) {
    const fs::path dir = app_folder("usesapp", 27257, "uses = " + uses + "\n", "usesapp-go");
    return cli({"app", "check", dir.string(), "--json"}, data);
  };
  for (const char* known : {"[\"julia-package\"]", "[\"example\"]", "[\"template\"]", "[\"julia-package\", \"template\"]"}) {
    const auto r = check(known);
    INFO(known << "\n"
               << r.stdout_text << r.stderr_text);
    CHECK(r.ok());
  }
  const auto bad = check("[\"julia-pakage\", \"julia-package\"]");
  INFO(bad.stdout_text << bad.stderr_text);
  json j = json::parse(bad.stdout_text);
  for (std::size_t i = j["warnings"].size(); i-- > 0;)  // but for those about the words of a search
    if (j["warnings"][i].get<std::string>().find("uses has") == std::string::npos) j["warnings"].erase(i);
  const std::string said = j["problems"].dump() + j["warnings"].dump();
  CHECK_THAT(said, ContainsSubstring("uses has 'julia-pakage', a kind no runtime, app or index declares"));
  CHECK_THAT(said, !ContainsSubstring("'julia-package'"));
  CHECK(j["problems"].empty() != j["warnings"].empty());  // a problem, or, with no index read, a warning: never both, never neither
  fs::remove_all(kHome);
}

// QA of 0.6.0, N3: Simplicial adds `toolkit install` to paperboat's own `toolkit` word, and its app.toml could never pass.
// An app names the add-on kinds it hosts (its addons.toml's); a word of paperboat's own that is one of them is its to add to.
TEST_CASE("app check: an app adds to a word of paperboat's own only for a kind it hosts, and hosts what its addons.toml declares", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path dir = app_folder("hoster", 27267, "", "station");
  std::ofstream(dir / "commands.toml", std::ios::app) << "[[command]]\nid = \"toolkit.install\"\nname = \"toolkit install\"\nargs = \"<t>\"\n"
                                                      << "desc = \"Install\"\ngroup = \"Toolkits\"\n";
  std::ofstream(dir / "addons.toml") << "[[handles]]\nkind = \"toolkit\"\nlabel = \"Toolkits\"\ninstall = [\"toolkit\", \"install\"]\n"
                                     << "[[handles]]\nkind = \"subsystem-library\"\nlabel = \"Subsystems\"\ninstall = [\"library\", \"add\"]\n";
  std::stringstream base;
  base << std::ifstream(dir / "app.toml").rdbuf();
  const auto check = [&](const std::string& extra) {
    std::string text = base.str();
    text.replace(text.find("commands = [\"station\"]"), std::string("commands = [\"station\"]").size(), "commands = [\"station\", \"toolkit\"]");
    std::ofstream(dir / "app.toml") << text << extra;
    const auto r = cli({"app", "check", dir.string(), "--json"});
    INFO(extra << r.stdout_text << r.stderr_text);
    const json out = json::parse(r.stdout_text);  // kept: a range-for over a temporary's member dangles
    std::string problems;
    for (const auto& x : out["problems"]) problems += x.get<std::string>() + "\n";
    return std::make_pair(r.exit_code, problems);
  };
  int code = 0;
  std::string problems;
  std::tie(code, problems) = check("hosts = [\"toolkit\", \"subsystem-library\"]\n");
  CHECK(code == 0);
  CHECK(problems.empty());
  std::tie(code, problems) = check("");  // no hosts: toolkit is paperboat's word; its kinds it hosts as before 0.6.0
  CHECK(code == 1);
  CHECK_THAT(problems, ContainsSubstring("has 'toolkit', a word of paperboat's own"));
  CHECK_THAT(problems, !ContainsSubstring("hosts lacks"));
  std::tie(code, problems) = check("hosts = [\"toolkit\"]\n");
  CHECK(code == 1);
  CHECK_THAT(problems, ContainsSubstring("hosts lacks 'subsystem-library'"));
  std::tie(code, problems) = check("hosts = [\"toolkit\", \"subsystem-library\", \"template\"]\n");
  CHECK(code == 1);
  CHECK_THAT(problems, ContainsSubstring("has 'template', which its addons.toml doesn't declare"));
  // it installs and lists as any app does
  check("hosts = [\"toolkit\", \"subsystem-library\"]\n");
  const auto i = cli({"app", "install", "hoster", "--from", dir.string()}, data);
  INFO(i.stdout_text << i.stderr_text);
  CHECK(i.ok());
  CHECK(cli({"app", "uninstall", "hoster"}, data).ok());
  fs::remove_all(kHome);
}

// Malachite's `hub site` beside paperboat's `hub list` (P9): the app claims no word by it
TEST_CASE("app check: a command under a word of paperboat's own needs no listing; one that is the word does", "[cli]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path dir = app_folder("sited", 27268, "", "sited-go");
  const auto with = [&](const std::string& name) {
    std::ofstream(dir / "commands.toml") << "cli = \"bin/serve\"\n[[command]]\nid = \"sited.go\"\nname = \"sited-go\"\n"
                                         << "[[command]]\nid = \"sited.extra\"\nname = \"" << name << "\"\n";
    const auto r = cli({"app", "check", dir.string(), "--json"});
    INFO(name << r.stdout_text << r.stderr_text);
    return json::parse(r.stdout_text)["problems"];
  };
  CHECK(with("hub site") == json::array());
  const json word = with("update");
  REQUIRE(word.size() == 1);
  CHECK_THAT(word[0].get<std::string>(), ContainsSubstring("lacks 'update'"));
  fs::remove_all(kHome);
}

TEST_CASE("the registries: the apps, and the base toolkit", "[cli]") {
  const auto apps = json::parse(cli({"apps", "--json"}).stdout_text);
  REQUIRE(apps.size() >= 3);
  CHECK(apps[0]["name"] == "malachite");
  CHECK(apps[1]["name"] == "julix");
  CHECK(apps[2]["name"] == "articula");
  for (const auto& a : apps) {
    CHECK(a["installed"].is_null());
    CHECK(a["label"].is_string());
    CHECK(a["opens"].is_array());
  }
  CHECK(apps[0]["opens"] == json::array({"md"}));  // who opens a file comes from the manifest (paperboat-ui#116)
  std::set<std::string> seen;  // the shipped registry: bare lower-case extensions, each in one app only
  for (const auto& a : apps)
    for (const auto& x : a["opens"]) {
      CHECK(std::regex_match(x.get<std::string>(), std::regex("[a-z0-9]+")));
      CHECK(seen.insert(x.get<std::string>()).second);
    }
  for (const auto& a : apps)  // no app owns a .pbr: every app views it, and it opens in the app that wrote it
    CHECK(a["views"] == json::array({"pbr"}));
  const auto t = json::parse(cli({"toolkits", "--json"}).stdout_text);
  REQUIRE(t.size() == 1);  // no index here: the base toolkit, built into Simplicial; the others are the indexes'
  CHECK(t[0]["name"] == "base");
  CHECK_THAT(t[0]["repo"].get<std::string>(), ContainsSubstring("/simplicial.git"));
  CHECK(t[0]["commits"] == json::object());  // Simplicial 0.8.0 takes a list only with these
}

// GitHub is a folder here: curl reads file:// URLs and drops their query.
TEST_CASE("toolkit info reads the repository, caches it, and says when it can't", "[cli]") {
  const fs::path gh = kHome / "github", r = gh / "repos" / "paperboatlab" / "simplicial-toolkit-control";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  const std::string src = "engine/toolkit/control/src/";
  put(r / "git" / "trees" / "HEAD", json{{"tree", {{{"path", src + "control/pid/pid.cpp"}, {"type", "blob"}}, {{"path", src + "control/pid"}, {"type", "tree"}}, {{"path", src + "control/common.hpp"}, {"type", "blob"}}, {{"path", src + "register.cpp"}, {"type", "blob"}}, {{"path", src + "control/blocks.toml"}, {"type", "blob"}}, {{"path", src + "control/lqr/lqr.cpp"}, {"type", "blob"}}}}}.dump());
  put(r / "contents" / src / "control" / "blocks.toml", "[[blocks]]\nuse = \"control/pid\"\ntype = \"pi\"\n");
  put(r / "contents" / "engine/toolkit/control/toolkit.toml", "name = \"control\"\nversion = \"0.3.0\"\n");
  put(r / "license", R"({"license": {"spdx_id": "GPL-3.0"}})");
  put(r / "readme", "<h1>control</h1>");
  put(r / "releases", R"([{"tag_name": "v0.2.0", "html_url": "u"}, {"tag_name": "v0.3.0-beta.1", "prerelease": true}])");
  const std::pair<std::string, std::string> api{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, gone{"PAPERBOAT_GITHUB_API", "file:///nowhere"};
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  toolkit_index(data, {"control"});

  const auto t = json::parse(cli({"toolkit", "info", "control", "--json"}, data, {api}).stdout_text);
  CHECK(t["version"] == "0.3.0");
  CHECK(t["licence"] == "GPL-3.0");
  CHECK(t["blocks"] == json{"control/lqr", "control/pi", "control/pid"});
  CHECK(t["release"]["version"] == "0.2.0");  // the release channel skips the beta
  CHECK(t["readme"] == "<h1>control</h1>");
  CHECK(t["url"] == "https://github.com/paperboatlab/simplicial-toolkit-control");
  CHECK(t["stale"].is_null());
  CHECK(json::parse(cli({"toolkit", "info", "control", "--json"}, data, {gone}).stdout_text) == t);  // fresh in the cache
  CHECK(json::parse(cli({"toolkit", "info", "control", "--refresh", "--json"}, data, {gone}).stdout_text)["stale"]["reason"] == "offline");
  put(r / "git" / "trees" / "HEAD", json{{"tree", json::array()}}.dump());  // no blocks: a bad read, the last copy stays
  CHECK(json::parse(cli({"toolkit", "info", "control", "--refresh", "--json"}, data, {api}).stdout_text)["blocks"].size() == 3);
  fs::remove_all(kHome / "cache");
  const auto off = cli({"toolkit", "info", "control"}, data, {gone});
  CHECK(off.exit_code == 1);
  CHECK_THAT(off.stderr_text, ContainsSubstring("toolkit list has its description"));
  CHECK(cli({"toolkit", "info", "frobnicate"}, data).exit_code == 2);
  // no index ever fetched: said, and only base is known
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"far\"\nsource = \"file://" << (kHome / "no-such-index").string() << "\"\n";
  const auto none = cli({"toolkit", "info", "control"}, data, {gone});
  CHECK(none.exit_code == 2);
  CHECK_THAT(none.stderr_text, ContainsSubstring("no index could be read (offline, or never fetched): only base is known"));
  fs::remove_all(gh);
}

// GitHub is a stub server here (#104): it writes down each ask's headers, answers 304 to its ETag, or says its
// limit is used up when the `mode` file holds the reset time.
TEST_CASE("app list keeps GitHub's releases: a 304 renews them, a failed ask leaves them and backs off", "[cli]") {
  const fs::path data = kHome / "data", stub = kHome / "github-stub.py", asks = kHome / "asks", mode = kHome / "mode";
  const fs::path kept = kHome / "cache" / "releases" / "x_demo.json";
  fs::remove_all(kHome / "cache");  // an earlier test's back-off would keep toolkit info from asking
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\n";
  std::ofstream(stub) << "import http.server, json, socketserver, sys\n" NO_LOOKUP_SERVER
                         "class H(http.server.BaseHTTPRequestHandler):\n"
                         "  def do_GET(self):\n"
                         "    open(sys.argv[2], 'a').write(json.dumps({k.lower(): v for k, v in self.headers.items()}) + '\\n')\n"
                         "    reset = open(sys.argv[3]).read().strip()\n"
                         "    if reset: self.send_response(403); self.send_header('X-RateLimit-Remaining', '0'); self.send_header('X-RateLimit-Reset', reset); self.end_headers(); return\n"
                         "    if self.headers.get('If-None-Match') == '\"v1\"': self.send_response(304); self.end_headers(); return\n"
                         "    body = json.dumps([{'tag_name': 'v1.2.0'}]).encode()\n"
                         "    self.send_response(200); self.send_header('ETag', '\"v1\"'); self.send_header('X-Empty', ''); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)\n"
                         "  def log_message(self, *a): pass\n"
                         "NoLookupServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n";
  std::ofstream(mode) << "";
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), "27411", asks.string(), mode.string()})};
  // the token goes only to GitHub's API or the one named for it: here the stub
  const std::vector<std::pair<std::string, std::string>> env{
      {"PAPERBOAT_GITHUB_API", "http://127.0.0.1:27411"}, {"PAPERBOAT_GITHUB_TOKEN_API", "http://127.0.0.1:27411"}, {"GH_TOKEN", "t0ken"}};
  const auto list = [&] { return json::parse(cli({"app", "list", "--json"}, data, env).stdout_text)[0]; };
  const auto seen = [&] {
    std::vector<json> out;
    std::ifstream in(asks);
    for (std::string l; std::getline(in, l);) out.push_back(json::parse(l));
    return out;
  };
  const auto age = [&] { fs::last_write_time(kept, fs::file_time_type::clock::now() - std::chrono::hours(2)); return fs::last_write_time(kept); };
  for (int i = 0; i < 50 && ProcessRunner::run_sync({"curl", "-s", "http://127.0.0.1:27411/"}).exit_code == 7; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  fs::remove(asks);

  auto a = list();
  CHECK(a["available"] == "1.2.0");
  CHECK(a["stale"].is_null());
  REQUIRE(seen().size() == 1);
  CHECK(seen()[0]["authorization"] == "Bearer t0ken");  // the token, when there is one; an empty header (X-Empty:) is fine
  CHECK(list() == a);  // fresh: GitHub isn't asked
  CHECK(seen().size() == 1);

  auto old = age();  // an hour on: asked with the ETag, a 304 renews the kept copy
  CHECK(list() == a);
  REQUIRE(seen().size() == 2);
  CHECK(seen()[1]["if-none-match"] == "\"v1\"");
  CHECK((fs::last_write_time(kept) > old));  // one bool: Catch can't print a file time on macOS

  old = age();  // the limit used up: the kept copy, untouched, and when GitHub is asked again
  const std::time_t reset = std::time(nullptr) + 1800;
  std::ofstream(mode) << reset;
  a = list();
  CHECK(a["available"] == "1.2.0");
  CHECK(a["stale"] == json{{"reason", "limit"}, {"retry", reset}});
  CHECK((fs::last_write_time(kept) == old));  // one bool: Catch can't print a file time on macOS
  CHECK(list()["stale"] == a["stale"]);  // backing off: not asked again till then
  CHECK(seen().size() == 3);
  CHECK((fs::last_write_time(kept) == old));  // one bool: Catch can't print a file time on macOS
  // backing off writes nothing: the .ask file stays as it was, so a poll beside it (the Launcher polls app list from
  // two places) never reads it half written, takes no back-off and says offline instead of the limit
  const fs::path ask = kHome / "cache" / "releases" / "x_demo.ask";
  fs::last_write_time(ask, fs::file_time_type::clock::now() - std::chrono::hours(2));
  const auto asked = fs::last_write_time(ask);
  CHECK(list()["stale"] == a["stale"]);
  CHECK((fs::last_write_time(ask) == asked));  // one bool: Catch can't print a file time on macOS

  // toolkit info: its releases through the same back-off, nothing else asked then: the limit is of the address, so the toolkit's
  // repository isn't asked while it stands; an API not named for the token gets none
  const std::vector<std::pair<std::string, std::string>> other{{"PAPERBOAT_GITHUB_API", "http://127.0.0.1:27411"}, {"GH_TOKEN", "t0ken"}};
  toolkit_index(data, {"control"});
  CHECK(cli({"toolkit", "info", "control", "--json"}, data, other).exit_code == 1);
  CHECK(seen().size() == 3);
  fs::remove(kHome / "cache" / "releases" / ".github.ask");  // the address's limit forgotten: the toolkit's own repository is asked, and with no token
  CHECK(cli({"toolkit", "info", "control", "--json"}, data, other).exit_code == 1);
  REQUIRE(seen().size() == 4);
  CHECK(seen()[3]["authorization"].is_null());
  CHECK(cli({"toolkit", "info", "control", "--json"}, data, other).exit_code == 1);
  CHECK(seen().size() == 4);
  fs::remove_all(kHome);
}

// pb#206: the token's header was a file in the runtime folder, left there by a command killed while it asked GitHub. A
// stand-in GitHub that writes down the header and never answers; the command is stopped (Ctrl-C) while it waits.
TEST_CASE("a command killed while it asks GitHub leaves no token in any file (pb#206)", "[cli]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data", stub = kHome / "github-silent.py", port = kHome / "port", asked = kHome / "asked";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\n";
  std::ofstream(data / "indexes.toml") << "";
  std::ofstream(stub) << "import http.server, os, socketserver, sys, time\n" NO_LOOKUP_SERVER
                         "def put(path, text): open(path + '.new', 'w').write(text); os.rename(path + '.new', path)\n"
                         "class H(http.server.BaseHTTPRequestHandler):\n"
                         "  def do_GET(self):\n"
                         "    put(sys.argv[2], self.headers.get('Authorization') or '')\n"
                         "    time.sleep(60)\n"
                         "s = NoLookupServer(('127.0.0.1', 0), H)\n"
                         "put(sys.argv[1], str(s.server_address[1]))\n"
                         "s.serve_forever()\n";
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), port.string(), asked.string()})};
  const auto wait_for_file = [](const fs::path& f) {
    for (int i = 0; i < 200 && !fs::exists(f); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    REQUIRE(fs::exists(f));
  };
  wait_for_file(port);
  const std::string api = "http://127.0.0.1:" + slurp(port);
  const int command = ProcessRunner::run_detached({std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "app", "list"}, {},
                                                  {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()}, {"XDG_DATA_HOME", (kHome / "xdg").string()}, {"PAPERBOAT_DATA_DIR", data_dir(data)}, {"PAPERBOAT_LAUNCHER_SOCKET", ""}, {"PAPERBOAT_GITHUB_API", api}, {"PAPERBOAT_GITHUB_TOKEN_API", api}, {"GITHUB_TOKEN", "t0ken"}});
  wait_for_file(asked);
  CHECK(slurp(asked) == "Bearer t0ken");  // the token still goes to GitHub
  ProcessRunner::kill_pid(command, SIGINT);
  for (const auto& f : fs::recursive_directory_iterator(kHome))
    if (f.is_regular_file() && f.path() != asked) {
      INFO(f.path().string());
      CHECK(slurp(f.path()).find("t0ken") == std::string::npos);
    }
  fs::remove_all(kHome);
}

// The Launcher asks again on open and on Check for update (`app list --refresh`, paperboat#599): a release published since
// the last ask shows at once, a 304 to the kept ETag keeps the list, and GitHub out of reach or at its limit leaves the
// kept list. A poll (no flag) keeps taking the list that is under an hour old. GitHub is a stub server whose releases are
// the `releases` file, its ETag their digest.
TEST_CASE("app list --refresh asks GitHub again: a new release shows, a 304 keeps the list, offline and the limit show the kept one", "[cli]") {
  const fs::path data = kHome / "data", stub = kHome / "github-stub.py", asks = kHome / "asks", mode = kHome / "mode", releases = kHome / "releases";
  const fs::path kept = kHome / "cache" / "releases" / "x_demo.json";
  fs::remove_all(kHome / "cache");
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\n";
  std::ofstream(stub) << "import hashlib, http.server, json, socketserver, sys\n" NO_LOOKUP_SERVER
                         "class H(http.server.BaseHTTPRequestHandler):\n"
                         "  def do_GET(self):\n"
                         "    open(sys.argv[2], 'a').write(json.dumps({k.lower(): v for k, v in self.headers.items()}) + '\\n')\n"
                         "    reset = open(sys.argv[3]).read().strip()\n"
                         "    if reset: self.send_response(403); self.send_header('X-RateLimit-Remaining', '0'); self.send_header('X-RateLimit-Reset', reset); self.end_headers(); return\n"
                         "    body = open(sys.argv[4], 'rb').read()\n"
                         "    etag = '\"' + hashlib.md5(body).hexdigest() + '\"'\n"
                         "    if self.headers.get('If-None-Match') == etag: self.send_response(304); self.end_headers(); return\n"
                         "    self.send_response(200); self.send_header('ETag', etag); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)\n"
                         "  def log_message(self, *a): pass\n"
                         "NoLookupServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n";
  std::ofstream(mode) << "";
  const auto publish = [&](const std::vector<std::string>& tags) {
    json all = json::array();
    for (const auto& t : tags) all.push_back({{"tag_name", t}});
    std::ofstream(releases) << all.dump();
  };
  publish({"v1.2.0"});
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), "27415", asks.string(), mode.string(), releases.string()})};
  const std::vector<std::pair<std::string, std::string>> env{{"PAPERBOAT_GITHUB_API", "http://127.0.0.1:27415"}},
      gone{{"PAPERBOAT_GITHUB_API", "file:///nowhere"}};
  const auto list = [&](bool refresh, const std::vector<std::pair<std::string, std::string>>& e) {
    std::vector<std::string> argv{"app", "list", "--json"};
    if (refresh) argv.push_back("--refresh");
    return json::parse(cli(argv, data, e).stdout_text)[0];
  };
  const auto seen = [&] {
    std::vector<json> out;
    std::ifstream in(asks);
    for (std::string l; std::getline(in, l);) out.push_back(json::parse(l));
    return out;
  };
  for (int i = 0; i < 50 && ProcessRunner::run_sync({"curl", "-s", "http://127.0.0.1:27415/"}).exit_code == 7; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  fs::remove(asks);

  CHECK(list(false, env)["available"] == "1.2.0");
  REQUIRE(seen().size() == 1);
  const std::string etag = json::parse(std::ifstream(kHome / "cache" / "releases" / "x_demo.ask"))["etag"];

  // a release published after the last ask: a poll, with the list under an hour old, doesn't see it; opening the Launcher
  // and Check for update (--refresh) ask again, with the ETag, and do
  publish({"v1.3.0", "v1.2.0"});
  CHECK(list(false, env)["available"] == "1.2.0");
  CHECK(seen().size() == 1);
  auto a = list(true, env);
  CHECK(a["available"] == "1.3.0");
  CHECK(a["stale"].is_null());
  REQUIRE(seen().size() == 2);
  CHECK(seen()[1]["if-none-match"] == etag);
  CHECK(list(false, env)["available"] == "1.3.0");  // the poll after it reads what was kept
  CHECK(seen().size() == 2);
  const std::string etag2 = json::parse(std::ifstream(kHome / "cache" / "releases" / "x_demo.ask"))["etag"];
  CHECK(etag2 != etag);  // the new list's

  // nothing new: a 304 to the kept ETag, which keeps the list (and renews it)
  fs::last_write_time(kept, fs::file_time_type::clock::now() - std::chrono::hours(2));
  const auto old = fs::last_write_time(kept);
  a = list(true, env);
  CHECK(a["available"] == "1.3.0");
  REQUIRE(seen().size() == 3);
  CHECK(seen()[2]["if-none-match"] == etag2);
  CHECK((fs::last_write_time(kept) > old));  // one bool: Catch can't print a file time on macOS
  CHECK(list(false, env)["available"] == "1.3.0");
  CHECK(seen().size() == 3);

  // GitHub out of reach: the kept list, and why
  a = list(true, gone);
  CHECK(a["available"] == "1.3.0");
  CHECK(a["stale"]["reason"] == "offline");
  CHECK(seen().size() == 3);

  // at its limit: the kept list again; while the limit is known to be hit --refresh doesn't ask, it says when it retries
  const std::time_t reset = std::time(nullptr) + 1800;
  std::ofstream(mode) << reset;
  a = list(true, env);
  CHECK(a["available"] == "1.3.0");
  CHECK(a["stale"] == json{{"reason", "limit"}, {"retry", reset}});
  CHECK(seen().size() == 4);
  a = list(true, env);
  CHECK(a["available"] == "1.3.0");
  CHECK(a["stale"] == json{{"reason", "limit"}, {"retry", reset}});
  CHECK(seen().size() == 4);  // the limit marker was kept: nothing asked
  // the limit ends: --refresh asks again
  std::ofstream(mode) << "";
  for (const char* f : {"x_demo.ask", ".github.ask"}) {  // the limit's end, for the repository and for the address
    json marker = json::parse(std::ifstream(kHome / "cache" / "releases" / f));
    marker["retry"] = std::time(nullptr) - 1;
    std::ofstream(kHome / "cache" / "releases" / f) << marker.dump();
  }
  publish({"v1.4.0", "v1.3.0", "v1.2.0"});
  a = list(true, env);
  CHECK(a["available"] == "1.4.0");
  CHECK(a["stale"].is_null());
  fs::remove_all(kHome);
}

// GitHub's limits and what it answers, all of the address and not of one repository (#625 R1-R4, #623): a secondary limit
// (403 with asks left and a Retry-After) is a limit, until then; the first repository to meet a limit keeps it for the others, so
// fifty cost one ask; an answer of the wrong shape is no list, never a raw JSON exception; and the check for updates says it
// couldn't ask, why and when, instead of "up to date" from a list kept before.
TEST_CASE("GitHub's limits are of the address: Retry-After, one ask for all repositories, a wrong shape, and Check for updates says it could not ask", "[cli]") {
  const fs::path data = kHome / "data", stub = kHome / "github-limits.py", asks = kHome / "asks-limits", mode = kHome / "mode-limits";
  fs::remove_all(kHome / "cache");
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\n[[apps]]\nname = \"other\"\nrepo = \"x/other\"\n[[apps]]\nname = \"third\"\nrepo = \"x/third\"\n";
  // the mode file: nothing (answers), `retry-after <s>` (403 with asks left), `shape` (200, a list of numbers), `types` (200, releases whose members are of the wrong type)
  std::ofstream(stub) << "import http.server, json, socketserver, sys\n" NO_LOOKUP_SERVER
                         "class H(http.server.BaseHTTPRequestHandler):\n"
                         "  def do_GET(self):\n"
                         "    open(sys.argv[2], 'a').write(self.path + '\\n')\n"
                         "    mode = open(sys.argv[3]).read().split()\n"
                         "    if mode[:1] == ['retry-after']:\n"
                         "      self.send_response(403); self.send_header('X-RateLimit-Remaining', '41'); self.send_header('Retry-After', mode[1]); self.end_headers(); return\n"
                         "    body = {'shape': [1, 2], 'types': [{'tag_name': 5, 'prerelease': 'no', 'assets': 'x'}, {'tag_name': 'v1.2.0', 'assets': [7, {'name': 3}]}]}.get(mode[0] if mode else '', [{'tag_name': 'v1.2.0'}])\n"
                         "    body = json.dumps(body).encode()\n"
                         "    self.send_response(200); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)\n"
                         "  def log_message(self, *a): pass\n"
                         "NoLookupServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n";
  std::ofstream(mode) << "";
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), "27417", asks.string(), mode.string()})};
  const std::vector<std::pair<std::string, std::string>> env{{"PAPERBOAT_GITHUB_API", "http://127.0.0.1:27417"}};
  for (int i = 0; i < 50 && ProcessRunner::run_sync({"curl", "-s", "http://127.0.0.1:27417/"}).exit_code == 7; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  const auto asked = [&] {
    std::size_t n = 0;
    std::ifstream in(asks);
    for (std::string l; std::getline(in, l);) ++n;
    return n;
  };
  const auto list = [&](bool refresh) {
    std::vector<std::string> argv{"app", "list", "--json"};
    if (refresh) argv.push_back("--refresh");
    const auto r = cli(argv, data, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.exit_code == 0);
    CHECK_THAT(r.stderr_text, !ContainsSubstring("json.exception"));
    return json::parse(r.stdout_text);
  };
  fs::remove(asks);
  const std::time_t now = std::time(nullptr);

  // answering: each repository asked once
  auto l = list(true);
  CHECK(l[0]["available"] == "1.2.0");
  CHECK(asked() == 3);

  // a secondary limit: the Retry-After is when it asks again (never under a minute), and the other repositories are not asked
  fs::remove(asks);
  std::ofstream(mode) << "retry-after 5";
  l = list(true);
  CHECK(asked() == 1);
  CHECK(l[0]["stale"]["reason"] == "limit");
  CHECK(l[2]["stale"]["reason"] == "limit");  // the third, never asked: the address is at its limit
  const std::time_t retry = l[0]["stale"]["retry"].get<std::time_t>();
  CHECK(retry >= now + 60);
  CHECK(retry <= std::time(nullptr) + 62);
  CHECK(l[0]["available"] == "1.2.0");  // the list kept
  l = list(true);
  CHECK(asked() == 1);  // --refresh waits for the limit too
  // a poll after it still says so: it doesn't take the kept list for an answer (#623)
  l = list(false);
  CHECK(asked() == 1);
  CHECK(l[1]["stale"]["reason"] == "limit");
  CHECK(l[1]["stale"]["retry"] == retry);

  // Check for updates says it couldn't ask, why and when, never "up to date" from a list kept before
  auto r = cli({"update", "--check", "--json"}, {}, env);
  CHECK(r.exit_code == 1);
  CHECK(json::parse(r.stdout_text)["msg"] == "paperboat.msg.update-check-limit");
  CHECK_THAT(json::parse(r.stdout_text)["error"].get<std::string>(), ContainsSubstring("limit for this address is used up"));
  CHECK_THAT(json::parse(r.stdout_text)["error"].get<std::string>(), ContainsSubstring("asks again at "));
  CHECK(asked() == 1);

  // #687: an app's install and update say the limit too, and when: with nothing kept, and with a kept list that has nothing
  // newer, which says nothing of today ("could not reach GitHub", "nothing newer" before)
  const fs::path kept_list = kHome / "cache" / "releases" / "x_demo.json";
  const std::string list_then = [&] { std::ostringstream o; o << std::ifstream(kept_list).rdbuf(); return o.str(); }();
  fs::create_directories(kHome / "apps" / "demo");
  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"1.2.0\"\n";
  for (const bool kept : {true, false}) {
    if (!kept) fs::remove(kept_list);
    r = cli({"app", "update", "demo"}, data, env);
    INFO(r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring("could not read the releases of x/demo: GitHub's limit for this address is used up · asks again at "));
    CHECK_THAT(r.stdout_text, !ContainsSubstring("nothing newer"));
  }
  fs::remove_all(kHome / "apps");
  r = cli({"app", "install", "demo", "--json"}, data, env);
  CHECK(json::parse(r.stdout_text)["msg"] == "paperboat.msg.github-limit-until");
  std::ofstream(kept_list) << list_then;
  CHECK(asked() == 1);

  // the limit ends: both ask again, and the back-off goes
  fs::remove_all(kHome / "cache" / "releases" / ".github.ask");
  for (const auto& f : fs::directory_iterator(kHome / "cache" / "releases"))
    if (f.path().extension() == ".ask") fs::remove(f.path());
  std::ofstream(mode) << "";
  fs::remove(asks);
  l = list(true);
  CHECK(l[0]["stale"].is_null());
  CHECK(asked() == 3);
  r = cli({"update", "--check", "--json"}, {}, env);
  CHECK(r.exit_code == 0);
  CHECK(json::parse(r.stdout_text).contains("update"));

  // out of reach: said, with when; the first repository's miss is everyone's, so a hanging GitHub costs one wait and not fifteen seconds each
  const std::vector<std::pair<std::string, std::string>> gone{{"PAPERBOAT_GITHUB_API", "file:///nowhere"}};
  for (const auto& f : fs::directory_iterator(kHome / "cache" / "releases")) fs::remove(f.path());
  r = cli({"update", "--check", "--json"}, {}, gone);
  CHECK(r.exit_code == 1);
  CHECK(json::parse(r.stdout_text)["msg"] == "paperboat.msg.update-check-offline");
  CHECK(fs::exists(kHome / "cache" / "releases" / ".github.ask"));
  l = json::parse(cli({"app", "list", "--json"}, data, gone).stdout_text);
  CHECK(l[1]["stale"]["reason"] == "offline");
  CHECK(!fs::exists(kHome / "cache" / "releases" / "x_other.ask"));  // never asked for itself: the address was out of reach

  // a wrong shape is no list, and no raw exception: a list of numbers is not kept; releases whose members have other types are read as far as they go
  for (const auto& f : fs::directory_iterator(kHome / "cache" / "releases")) fs::remove(f.path());
  std::ofstream(mode) << "shape";
  l = list(true);
  CHECK(l[0]["available"].is_null());
  CHECK(!fs::exists(kHome / "cache" / "releases" / "x_demo.json"));
  for (const auto& f : fs::directory_iterator(kHome / "cache" / "releases")) fs::remove(f.path());
  std::ofstream(mode) << "types";
  l = list(true);
  CHECK(l[0]["available"] == "1.2.0");

  // the back-off is of the API it was found at: another one's (a stand-in's, or GitHub's) is none of this one's
  for (const auto& f : fs::directory_iterator(kHome / "cache" / "releases")) fs::remove(f.path());
  std::ofstream(kHome / "cache" / "releases" / ".github.ask") << json{{"retry", now + 3600}, {"limit", true}, {"api", "file:///elsewhere"}}.dump();
  std::ofstream(mode) << "";
  fs::remove(asks);
  l = list(true);
  CHECK(l[0]["stale"].is_null());
  CHECK(asked() == 3);
  fs::remove_all(kHome);
}

// General is a folder too: Registry.toml, a package's folder, its repository on GitHub.
TEST_CASE("package search and info read Julia's General registry, cache it, and say when they can't", "[cli]") {
  const fs::path gh = kHome / "github", g = gh / "repos" / "JuliaRegistries" / "General" / "contents";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  put(g / "Registry.toml",
      "name = \"General\"\n[packages]\n"
      "a93c6f00-e57d-5684-b7b6-d8193f3e46c0 = { name = \"DataFrames\", path = \"D/DataFrames\" }\n"
      "864edb3b-99cc-5e75-8d2d-829cb0a9cfe8 = { name = \"DataStructures\", path = \"D/DataStructures\" }\n"
      "11111111-1111-1111-1111-111111111111 = { name = \"MyData\", path = \"M/MyData\" }\n"
      "91a5bcdd-55d7-5caf-9e0b-520d859cae80 = { name = \"Plots\", path = \"P/Plots\" }\n");
  put(g / "D" / "DataFrames" / "Package.toml", "name = \"DataFrames\"\nuuid = \"a93c6f00-e57d-5684-b7b6-d8193f3e46c0\"\nrepo = \"https://github.com/JuliaData/DataFrames.jl.git\"\n");
  put(g / "D" / "DataFrames" / "Versions.toml", "[\"1.9.0\"]\ngit-tree-sha1 = \"a\"\n[\"1.10.0\"]\ngit-tree-sha1 = \"b\"\n[\"2.0.0\"]\ngit-tree-sha1 = \"c\"\nyanked = true\n");
  put(gh / "repos" / "JuliaData" / "DataFrames.jl", R"({"description": "In-memory tabular data", "stargazers_count": 1845, "topics": ["data", "julia"], "html_url": "u"})");
  const std::pair<std::string, std::string> api{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, gone{"PAPERBOAT_GITHUB_API", "file:///nowhere"};

  const auto s = json::parse(cli({"package", "search", "julia", "data", "--json"}, {}, {api}).stdout_text);
  CHECK(s["total"] == 3);
  CHECK(s["results"][0]["name"] == "DataFrames");  // names that start with it first, the shorter first
  CHECK(s["results"][1]["name"] == "DataStructures");
  CHECK(s["results"][2]["name"] == "MyData");
  CHECK(s["stale"].is_null());
  const auto p = json::parse(cli({"package", "info", "julia", "dataframes", "--json"}, {}, {api}).stdout_text);
  CHECK(p["name"] == "DataFrames");
  CHECK(p["latest"] == "1.10.0");  // numeric order; a yanked version never counts
  CHECK(p["versions"] == json{"1.10.0", "1.9.0"});
  CHECK(p["url"] == "https://github.com/JuliaData/DataFrames.jl");
  CHECK(p["description"] == "In-memory tabular data");
  CHECK(p["stars"] == 1845);
  CHECK(p["topics"] == json{"data", "julia"});
  CHECK(p["stale"].is_null());
  CHECK(json::parse(cli({"package", "info", "julia", "DataFrames", "--json"}, {}, {gone}).stdout_text) == p);  // a day in the cache
  // out of reach: the last copy, why, and when GitHub is asked again (paperboat#701)
  const std::time_t now = std::time(nullptr);
  const auto late = json::parse(cli({"package", "search", "julia", "plot", "--refresh", "--json"}, {}, {gone}).stdout_text)["stale"];
  CHECK(late["reason"] == "offline");
  CHECK(late["retry"].get<std::time_t>() >= now + 300);
  CHECK_THAT(cli({"package", "search", "julia", "plot", "--refresh"}, {}, {gone}).stdout_text,
             ContainsSubstring("(the last copy of General: GitHub is out of reach · tries again at "));
  CHECK(cli({"package", "info", "julia", "Frobnicate"}, {}, {api}).exit_code == 2);
  CHECK(cli({"package", "search", "python", "numpy"}).exit_code == 2);  // the others add by name
  // a runtime the code doesn't name, whose runtime.toml says it searches General: the answer and its next step are its own (paperboat#164)
  put(kHome / "runtimes" / "jl-next.runtime.toml",
      "name = \"jl-next\"\nversion = \"2.0.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
      "[image]\nref = \"example.org/jl-next:2.0.0\"\n"
      "[packages]\nkind = \"jl-next-package\"\nsearch = \"julia-general\"\nrun = [\"sh\", \"-c\", \"{script}\"]\nadd = \"a\"\nremove = \"r\"\nlist = \"l\"\n");
  CHECK(json::parse(cli({"package", "search", "jl-next", "data", "--json"}, {}, {api}).stdout_text)["runtime"] == "jl-next");
  CHECK(json::parse(cli({"package", "info", "jl-next", "DataFrames", "--json"}, {}, {api}).stdout_text)["runtime"] == "jl-next");
  CHECK_THAT(cli({"package", "info", "jl-next", "DataFrames"}, {}, {api}).stdout_text, ContainsSubstring("add it: paperboat addon add jl-next-package DataFrames"));
  CHECK_THAT(cli({"package", "info", "julia", "DataFrames"}, {}, {api}).stdout_text, ContainsSubstring("add it: paperboat addon add julia-package DataFrames"));
  fs::remove(kHome / "runtimes" / "jl-next.runtime.toml");
  // which runtimes have packages: those whose runtime.toml has [packages]
  const auto none = cli({"package", "list", "nosuch"});
  CHECK(none.exit_code == 2);
  CHECK_THAT(none.stderr_text, ContainsSubstring("packages are for the julia, omc, python runtimes, not nosuch"));
  fs::remove_all(kHome / "cache");
  const auto off = cli({"package", "search", "julia", "data", "--json"}, {}, {gone});
  CHECK(off.exit_code == 1);
  const auto said = json::parse(off.stdout_text);
  CHECK(said["msg"] == "paperboat.msg.registry-offline");
  CHECK(said["stale"]["reason"] == "offline");
  CHECK_THAT(said["error"].get<std::string>(), ContainsSubstring("could not read the General registry: GitHub is out of reach · tries again at "));
  CHECK_THAT(said["error"].get<std::string>(), ContainsSubstring("still adds by name"));
  fs::remove_all(gh);
  fs::remove_all(kHome / "cache");
}

// GitHub at its limit is not "offline" (paperboat#701). A stand-in that has no answers left: the search says so, with
// when it asks again, with no copy of General and with an old one, and doesn't ask again until then.
TEST_CASE("package search and info say GitHub's limit apart from offline", "[cli]") {
  const fs::path stub = kHome / "github-registry-limit.py", asks = kHome / "asks-registry", cache = kHome / "cache" / "registries" / "julia";
  const std::time_t reset = std::time(nullptr) + 1800;
  fs::remove_all(kHome / "cache");
  fs::create_directories(kHome);
  fs::remove(asks);
  std::ofstream(stub) << "import http.server, socketserver, sys\n" NO_LOOKUP_SERVER
                         "class H(http.server.BaseHTTPRequestHandler):\n"
                         "  def do_GET(self):\n"
                         "    open(sys.argv[2], 'a').write(self.path + '\\n')\n"
                         "    self.send_response(403); self.send_header('X-RateLimit-Remaining', '0'); self.send_header('X-RateLimit-Reset', sys.argv[3]); self.end_headers()\n"
                         "  def log_message(self, *a): pass\n"
                         "NoLookupServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n";
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), "27419", asks.string(), std::to_string(reset)})};
  for (int i = 0; i < 50 && ProcessRunner::run_sync({"curl", "-s", "http://127.0.0.1:27419/"}).exit_code == 7; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  fs::remove(asks);
  const std::vector<std::pair<std::string, std::string>> env{{"PAPERBOAT_GITHUB_API", "http://127.0.0.1:27419"}};
  const auto asked = [&] {
    std::size_t n = 0;
    std::ifstream in(asks);
    for (std::string l; std::getline(in, l);) ++n;
    return n;
  };
  const json limit{{"reason", "limit"}, {"retry", reset}};

  auto r = cli({"package", "search", "julia", "data", "--json"}, {}, env);  // no copy at all
  CHECK(r.exit_code == 1);
  CHECK(json::parse(r.stdout_text)["msg"] == "paperboat.msg.registry-limit");
  CHECK(json::parse(r.stdout_text)["stale"] == limit);
  CHECK_THAT(json::parse(r.stdout_text)["error"].get<std::string>(),
             ContainsSubstring("could not read the General registry: GitHub's limit for this address is used up · asks again at "));
  CHECK(asked() == 1);

  fs::create_directories(cache);
  std::ofstream(cache / "Registry.toml") << "[packages]\na93c6f00-e57d-5684-b7b6-d8193f3e46c0 = { name = \"DataFrames\", path = \"D/DataFrames\" }\n";
  fs::last_write_time(cache / "Registry.toml", fs::file_time_type::clock::now() - std::chrono::hours(48));  // a day old: asked for again
  r = cli({"package", "search", "julia", "data", "--json"}, {}, env);
  REQUIRE(r.exit_code == 0);
  CHECK(json::parse(r.stdout_text)["total"] == 1);
  CHECK(json::parse(r.stdout_text)["stale"] == limit);
  r = cli({"package", "search", "julia", "data", "--refresh"}, {}, env);
  CHECK_THAT(r.stdout_text, ContainsSubstring("(the last copy of General: GitHub's limit for this address is used up · asks again at "));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("offline"));

  fs::create_directories(cache / "packages");
  std::ofstream(cache / "packages" / "DataFrames.json")
      << json{{"name", "DataFrames"}, {"latest", "1.10.0"}, {"url", "u"}, {"description", ""}, {"stars", nullptr}, {"topics", json::array()}}.dump();
  r = cli({"package", "info", "julia", "DataFrames", "--json"}, {}, env);  // its copy under a day old; General's is the old one
  REQUIRE(r.exit_code == 0);
  CHECK(json::parse(r.stdout_text)["stale"] == limit);
  CHECK(asked() == 1);  // the limit is kept for the address: nothing is asked until it ends, --refresh or not
  fs::remove_all(kHome / "cache");
}

// `daemon stop` asks paperboatd to stop, then waits for it to be gone. On macOS paperboatd stopped only when another
// client connected (pb#211): the stop waited its whole minute. No backend needed: paperboatd starts without one.
TEST_CASE("daemon stop: paperboatd is gone in moments", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  REQUIRE(cli({"runtime", "list", "--json"}, {}, env).ok());  // starts it
  REQUIRE(cli({"daemon", "status"}).ok());
  const auto t0 = std::chrono::steady_clock::now();
  CHECK(cli({"daemon", "stop"}).ok());
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(15));
  CHECK(cli({"daemon", "status"}).exit_code == 1);
  fs::remove_all(kHome);
}

#ifndef _WIN32
// #946: with its socket's file gone, daemon status said paperboatd wasn't running, and daemon stop ended with success and
// stopped nothing, while every other command said it didn't start.
TEST_CASE("a paperboatd whose socket is gone: the commands say it runs, and daemon stop ends it with its job", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  const fs::path sock = kHome / "run" / "control.sock", work = kHome / "job", file = kHome / "src" / "waits.runtime.toml";
  fs::create_directories(work);
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"waits\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[native]\nrequires = \"sh\"\n";
  REQUIRE(cli({"addon", "add", "runtime", file.string()}, {}, env).ok());
  REQUIRE(cli({"runtime", "list", "--json"}, {}, env).ok());  // starts it
  const int pid = json::parse(cli({"daemon", "status", "--json"}).stdout_text)["pid"];
  ControlClient app(sock, false);
  app.call("acquire", {{"runtime", "waits"}, {"mode", "exec"}, {"work", work.string()}, {"command", {"sh", "-c", "echo $$ > pid.tmp; mv pid.tmp pid; exec sleep 300"}}});
  for (int i = 0; i < 100 && !fs::exists(work / "pid"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  const int job = std::atoi(slurp(work / "pid").c_str());
  REQUIRE(job > 0);
  fs::remove(sock);

  const std::string runs = "paperboatd runs (pid " + std::to_string(pid) + "), but no command can reach it";
  const auto at_once = [&](std::vector<std::string> args) { return std::async(std::launch::async, [&env, args] { return cli(args, {}, env); }); };
  auto status = at_once({"daemon", "status"}), status_json = at_once({"daemon", "status", "--json"}), about = at_once({"about"}),
       if_idle = at_once({"daemon", "stop", "--if-idle"}), other = at_once({"runtime", "list", "--json"});
  const auto s = status.get(), sj = status_json.get(), idle = if_idle.get(), o = other.get();
  CHECK(s.exit_code == 1);
  CHECK(s.stdout_text == runs + " · `paperboat daemon stop` ends it\n");
  CHECK(sj.exit_code == 1);
  CHECK(json::parse(sj.stdout_text) == json{{"running", true}, {"reachable", false}, {"pid", pid}});
  CHECK_THAT(about.get().stdout_text, ContainsSubstring("\n" + s.stdout_text));
  CHECK(idle.exit_code == 1);
  CHECK(idle.stdout_text == "paperboatd (pid " + std::to_string(pid) + ") keeps running: no command can reach it, so paperboat can't tell whether a runtime runs in it\n");
  CHECK(o.exit_code == 1);
  CHECK(json::parse(o.stdout_text) == json{{"error", runs + ": run `paperboat daemon stop`, then try again"}, {"msg", "paperboat.msg.daemon-unreachable"}});
  CHECK(json::parse(o.stdout_text)["error"] == said::words("paperboat.msg.daemon-unreachable", {{"pid", std::to_string(pid)}}));
  CHECK(::kill(pid, 0) == 0);
  CHECK(::kill(job, 0) == 0);

  const auto stop = cli({"daemon", "stop"});
  CHECK(stop.ok());
  CHECK(stop.stdout_text == "stopped paperboatd (pid " + std::to_string(pid) + "), which no command could reach\n");
  CHECK(::kill(job, 0) != 0);  // ended by paperboatd, not left behind
  CHECK(cli({"daemon", "status"}).stdout_text == "paperboatd is not running (it starts when needed)\n");
  CHECK(cli({"runtime", "list", "--json"}, {}, env).ok());  // a new one
  CHECK(cli({"daemon", "stop"}).stdout_text.empty());
  fs::remove_all(kHome);
}

TEST_CASE("daemon stop: a lock that no paperboatd of yours holds is said, and nothing is stopped", "[cli]") {
  const fs::path lock = kHome / "run" / "control.sock.lock";
  fs::create_directories(lock.parent_path());
  const int fd = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);  // held by this test's program
  REQUIRE(::flock(fd, LOCK_EX | LOCK_NB) == 0);
  auto status = std::async(std::launch::async, [] { return cli({"daemon", "status"}); });
  const auto stop = cli({"daemon", "stop"});
  CHECK(stop.exit_code == 1);
  CHECK(stop.stderr_text == "paperboat: nothing was stopped: another user's paperboatd, or another program, holds " + lock.string() + "\n");
  CHECK(status.get().stdout_text == "paperboatd is not running (it starts when needed)\n");
  ::close(fd);
  fs::remove_all(kHome);
}

// #199: a client that sent no newline grew paperboatd's memory without bound
TEST_CASE("paperboatd drops a client whose request line passes 1 MiB, and serves the others", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  REQUIRE(cli({"runtime", "list", "--json"}, {}, env).ok());  // starts it
  const std::string sock = (kHome / "run" / "control.sock").string();
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  REQUIRE(sock.size() < sizeof sa.sun_path);
  std::memcpy(sa.sun_path, sock.c_str(), sock.size() + 1);
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  REQUIRE(::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
  const timeval wait{10, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
  const auto pipe_was = std::signal(SIGPIPE, SIG_IGN);  // it closes while the line is still being written
  const std::string chunk(64 * 1024, 'x');
  int error = 0;
  for (int i = 0; i < 64 && !error; ++i)  // 4 MiB at most, never a newline
    if (::write(fd, chunk.data(), chunk.size()) < 0) error = errno;
  if (!error) {
    char c = 0;
    const ssize_t r = ::read(fd, &c, 1);
    // a client that was kept gets nothing, and the read times out
    if (r == 0) error = EPIPE;
    else if (r < 0) error = errno;
  }
  CHECK((error == EPIPE || error == ECONNRESET));
  ::close(fd);
  std::signal(SIGPIPE, pipe_was);
  CHECK(cli({"runtime", "list", "--json"}, {}, env).ok());
  CHECK(cli({"daemon", "stop"}).ok());
}
#endif

// A runtime that runs natively (a Mac's sessions and packages, pb#1; or PAPERBOAT_BACKENDS=native) has no image to pull:
// `runtime pull` named the image as pulled, though nothing was fetched
TEST_CASE("runtime pull: natively it says there is no image to pull", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  const auto r = cli({"runtime", "pull", "python"}, {}, env);
  CHECK(r.ok());
  CHECK(r.stdout_text == "python@3.12 runs natively here: no image to pull\n");
  cli({"daemon", "stop"});
  fs::remove_all(kHome);
}

namespace {

// A paperboatd of another version on the CLI's socket, as an upgrade leaves the one before running (QA of 0.5.0, B1):
// hello says 0.0.1, ps lists one running lease when `busy`, and shutdown (written down in `said`) ends it. It lets go of
// its socket before it answers a shutdown, as a real one has stopped listening by then.
struct OldDaemon {
  fs::path socket = kHome / "run" / "control.sock", said = kHome / "old-daemon-said";
  int pid = -1;
  explicit OldDaemon(bool busy) {
    fs::create_directories(socket.parent_path());
    std::ofstream(kHome / "old-daemon.py")
        << "import json, os, socket, sys\npath, said, busy = sys.argv[1], sys.argv[2], sys.argv[3] == 'busy'\n"
           "s = socket.socket(socket.AF_UNIX)\ns.bind(path)\ns.listen()\n"
           "lease = {'id': 'l1', 'runtime': 'python@3.12', 'state': 'running', 'owner': 'simplicial', 'project': '/p', 'mode': 'session'}\n"
           "while True:\n"
           "  c, _ = s.accept()\n  f = c.makefile('rw')\n"
           "  for line in f:\n"
           "    r = json.loads(line)\n    op = r['op']\n    open(said, 'a').write(json.dumps(r) + '\\n')\n"
           "    if op == 'hello': res = {'protocol': 'paperboat-control/0', 'version': '0.0.1', 'pid': os.getpid()}\n"
           "    elif op == 'ps': res = [lease] if busy else []\n"
           "    elif op == 'prune': res = {'removed': [{'path': '/v', 'project': '/p'}], 'dry_run': True}\n"
           "    elif op == 'shutdown' and busy and r.get('args', {}).get('if_idle'):\n"
           "      f.write(json.dumps({'id': r['id'], 'ok': False, 'error': 'a runtime runs'}) + '\\n'); f.flush(); continue\n"
           "    elif op == 'shutdown': os.unlink(path); res = {}\n"
           "    else: f.write(json.dumps({'id': r['id'], 'ok': False, 'error': 'old: no ' + op}) + '\\n'); f.flush(); continue\n"
           "    f.write(json.dumps({'id': r['id'], 'ok': True, 'result': res}) + '\\n'); f.flush()\n"
           "    if op == 'shutdown': sys.exit(0)\n";
    pid = ProcessRunner::run_detached({"python3", (kHome / "old-daemon.py").string(), socket.string(), said.string(), busy ? "busy" : "idle"});
    for (int i = 0; i < 50 && !fs::exists(socket); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    REQUIRE(fs::exists(socket));
  }
  // whether it ended (by a shutdown) within a few seconds; reaped
  bool ended() {
    for (int i = 0; i < 50; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(100)))
      if (::waitpid(pid, nullptr, WNOHANG) == pid) return pid = -1, true;
    return false;
  }
  std::string ops() const {
    std::ifstream in(said);
    std::string out;
    for (std::string line; std::getline(in, line);) out += json::parse(line)["op"].get<std::string>() + " ";
    return out;
  }
  ~OldDaemon() {
    if (pid > 0) ::kill(pid, SIGKILL), ::waitpid(pid, nullptr, 0);
  }
};

}  // namespace

// An upgrade leaves the paperboatd before running: it served on with its own runtime registry, so modules were built
// with the old build image and Simplicial said "this Paperboat is too old" (QA of 0.5.0, B1). On connect the CLI asks
// its version: one of another version is restarted when nothing runs in it, else it serves and one line says so.
TEST_CASE("a paperboatd of another version is restarted when nothing runs in it, else the CLI says so", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  const std::string version = cli({"--version"}).stdout_text.substr(std::string("paperboat ").size());
  SECTION("nothing runs in it: stopped, and this version's starts") {
    OldDaemon old(false);
    const auto r = cli({"runtime", "ps", "--json"}, {}, env);
    REQUIRE(r.ok());
    CHECK(json::parse(r.stdout_text) == json::array());  // the new one's
    CHECK(old.ended());
    CHECK_THAT(old.ops(), ContainsSubstring("shutdown"));
    CHECK_THAT(slurp(old.said), ContainsSubstring("\"keep_machine\": true"));  // the next one takes it over (pb#703)
    CHECK(r.stderr_text.empty());
    const auto s = cli({"daemon", "status", "--json"});
    REQUIRE(s.ok());
    CHECK(json::parse(s.stdout_text)["version"].get<std::string>() + "\n" == version);
    CHECK(cli({"daemon", "stop"}).ok());
  }
  SECTION("a runtime runs in it: kept, serving, and one line says what to do") {
    OldDaemon old(true);
    const auto r = cli({"runtime", "ps", "--json"}, {}, env);
    REQUIRE(r.ok());
    CHECK(json::parse(r.stdout_text)[0]["id"] == "l1");  // the old one's
    CHECK_FALSE(old.ended());
    CHECK(r.stderr_text == "paperboatd 0.0.1 still runs, not " + version.substr(0, version.size() - 1) +
                               " as this paperboat: 1 runtime runs in it; paperboat daemon stop restarts it and ends that runtime\n");
    // daemon status says it too (about asks runtimes.list, which this one lacks)
    CHECK_THAT(cli({"daemon", "status"}).stdout_text,
               ContainsSubstring("· not this paperboat's " + version.substr(0, version.size() - 1) + ": paperboat daemon stop restarts it"));
  }
  fs::remove_all(kHome);
}

// The package's %posttrans (and the deb's postinst) stops a user's paperboatd only when nothing runs in it:
// `daemon stop --if-idle`, which leaves a busy one running and says so.
TEST_CASE("daemon stop --if-idle stops paperboatd only when nothing runs in it", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  {
    OldDaemon old(true);
    const auto r = cli({"daemon", "stop", "--if-idle"});
    CHECK(r.exit_code == 1);
    CHECK(r.stdout_text == "paperboatd 0.0.1 keeps running: 1 runtime runs in it\n");
    CHECK_FALSE(old.ended());
  }
  fs::remove(kHome / "run" / "control.sock");
  {
    OldDaemon old(false);
    CHECK(cli({"daemon", "stop", "--if-idle"}).ok());
    CHECK(old.ended());
  }
  // a paperboatd of this version refuses the stop itself when a runtime runs (no race with an acquire): here it runs none
  REQUIRE(cli({"runtime", "list", "--json"}, {}, env).ok());
  CHECK(cli({"daemon", "stop", "--if-idle"}).ok());
  CHECK(cli({"daemon", "status"}).exit_code == 1);
  fs::remove_all(kHome);
}

// pb#703: daemon stop, with --if-idle too, left running the podman machine paperboatd had started: only its idle exit
// stopped it. A restart leaves it to the next paperboatd. podman is tests/stand_in_podman.sh.
TEST_CASE("daemon stop stops the podman machine paperboatd started (pb#703)", "[cli]") {
#ifndef __APPLE__
  SKIP("a podman machine is a Mac's");
#endif
  const fs::path own = kHome / "m703", bin = own / "bin", up = bin / "up";  // up: the stand-in's machine runs
  fs::create_directories(bin);
  fs::copy_file(PAPERBOAT_SOURCE_DIR "/tests/stand_in_podman.sh", bin / "podman", fs::copy_options::overwrite_existing);
  fs::permissions(bin / "podman", fs::perms::owner_all);
  const std::vector<std::pair<std::string, std::string>> env = {
      {"PAPERBOAT_HOME", own.string()}, {"PAPERBOAT_RUNTIME_DIR", (own / "run").string()}, {"PATH", bin.string() + ":/usr/bin:/bin"}};
  const auto start = [&] {  // as any pull or lease does, when the machine is stopped
    const auto r = cli({"runtime", "pull", "wasm-build"}, {}, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    REQUIRE(fs::exists(up));
  };
  for (const auto& stop : {std::vector<std::string>{"daemon", "stop", "--if-idle"}, std::vector<std::string>{"daemon", "stop"}}) {
    start();
    CHECK(cli(stop, {}, env).ok());
    CHECK_FALSE(fs::exists(up));
  }
  std::ofstream(up) << "";  // one the user started, before paperboatd asked for anything: left running
  start();
  CHECK(cli({"daemon", "stop"}, {}, env).ok());
  CHECK(fs::exists(up));
  fs::remove(up);
  start();
  ControlClient(own / "run" / "control.sock", false).call("shutdown", {{"if_idle", true}, {"keep_machine", true}});
  const int lock = ::open((own / "run" / "control.sock.lock").c_str(), O_RDWR | O_CLOEXEC);  // held until it has gone
  REQUIRE(lock >= 0);
  for (int i = 0; i < 100 && ::flock(lock, LOCK_EX | LOCK_NB) != 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  ::close(lock);
  CHECK(fs::exists(up));
  start();  // the next paperboatd, which has the first one's record of it
  CHECK(cli({"daemon", "stop"}, {}, env).ok());
  CHECK_FALSE(fs::exists(up));
  fs::remove_all(own);
}

// A paperboatd whose binary was replaced (an upgrade: rpm, deb or the macOS pkg) exits once nothing runs in it and no
// request is under way, whoever is connected: the next client, an app's own connection too, starts the new one.
TEST_CASE("paperboatd exits when its binary is replaced and nothing runs in it", "[cli]") {
  const fs::path bin = kHome / "bin", sock = kHome / "run2" / "control.sock";
  fs::create_directories(bin);
  fs::create_directories(sock.parent_path());
  fs::copy_file(std::string(PAPERBOAT_BIN_DIR) + "/paperboatd", bin / "paperboatd");
  const int pid = ProcessRunner::run_detached({(bin / "paperboatd").string(), "--socket", sock.string(), "--state", (kHome / "state").string(),
                                               "--idle-exit", "0"},
                                              // no container engine on its PATH: it serves the native backend only, and has none
                                              // to ask what it is (a daemon that probed them before it listened outlasted the 10 s
                                              // wait below on a busy runner, main's 48489278056 linux job; it listens first now)
                                              {}, {{"PAPERBOAT_BACKENDS", "native"}, {"PAPERBOAT_HOME", kHome.string()}, {"PATH", bin.string()}},
                                              kHome / "daemon.log");
  REQUIRE(pid > 0);
  for (int i = 0; i < 100 && !fs::exists(sock) && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  if (!fs::exists(sock)) {  // what it said, when it didn't get to listen
    std::ifstream log(kHome / "daemon.log");
    INFO("paperboatd: " << std::string((std::istreambuf_iterator<char>(log)), {}));
  }
  REQUIRE(fs::exists(sock));
  ControlClient events(sock, false);  // a subscriber, as the Launcher's: it doesn't hold the old one up
  events.call("subscribe");
  const auto gone = [&](int tenths) {
    for (int i = 0; i < tenths; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(100)))
      if (::waitpid(pid, nullptr, WNOHANG) == pid) return true;
    return false;
  };
  CHECK_FALSE(gone(40));  // its own binary: it stays
  fs::copy_file(bin / "paperboatd", bin / "paperboatd.new");
  fs::rename(bin / "paperboatd.new", bin / "paperboatd");  // as rpm and dpkg replace a file
  const bool ended = gone(150);
  if (!ended) ::kill(pid, SIGKILL), ::waitpid(pid, nullptr, 0);
  CHECK(ended);
  std::ifstream in(kHome / "daemon.log");
  CHECK_THAT(std::string((std::istreambuf_iterator<char>(in)), {}), ContainsSubstring("was replaced"));
  fs::remove_all(kHome);
}

// A daemon's folder can go while it serves: the last logout takes /run/user/<id>, a Mac cleans its temporary folder. The
// next command starts another one at the same path. The first one, as it ended, removed the sockets of the second, which
// held its lock and was reached by nobody: every command said "paperboatd did not start" (the tests' run on a Mac, 0.15.0).
TEST_CASE("a paperboatd that ends leaves the sockets of the one that serves in its place", "[cli]") {
  const auto inode = [](const fs::path& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 ? st.st_ino : 0;
  };
  const auto wait = [](const std::function<bool()>& until) {
    for (int i = 0; i < 300 && !until(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return until();
  };
  const auto log_of = [](const fs::path& file) {
    std::ifstream in(file);
    return std::string((std::istreambuf_iterator<char>(in)), {});
  };
  for (const std::string how : {"idle", "shutdown", "signal", "replaced"}) {
    INFO(how);
    const fs::path own = kHome / "taken", bin = own / "bin", run = own / "run", sock = run / "control.sock", pbr = run / "pbr.sock";
    fs::create_directories(bin);
    for (const char* exe : {"paperboatd", "paperboat-pbr"}) fs::copy_file(std::string(PAPERBOAT_BIN_DIR) + "/" + exe, bin / exe);
    const auto start = [&](const fs::path& from, const std::string& log, const std::string& idle_exit) {
      const int pid = ProcessRunner::run_detached({(from / "paperboatd").string(), "--socket", sock.string(), "--state", (own / "state").string(), "--idle-exit", idle_exit}, {},
                                                  {{"PAPERBOAT_BACKENDS", "native"}, {"PAPERBOAT_HOME", own.string()}}, own / log);
      REQUIRE(pid > 0);
      const bool serves = wait([&] { return log_of(own / log).find("serving paperboat-pbr/0") != std::string::npos; });
      INFO(log_of(own / log));
      REQUIRE(serves);
      return pid;
    };
    const auto ended = [&](int pid) {
      const bool gone = wait([&, reaped = false]() mutable { return reaped = reaped || ::waitpid(pid, nullptr, WNOHANG) == pid; });
      if (!gone) ::kill(pid, SIGKILL), ::waitpid(pid, nullptr, 0);
      return gone;
    };
    const int first = start(bin, "first.log", how == "idle" ? "5" : "0");  // on a busy Mac its pbr service takes more than 1 s
    auto client = std::make_unique<ControlClient>(sock, false);  // it doesn't go idle before the second one serves
    REQUIRE(client->call("hello")["pid"] == first);
    fs::remove_all(run);
    const int second = start(PAPERBOAT_BIN_DIR, "second.log", "0");
    const auto control_ino = inode(sock), pbr_ino = inode(pbr);
    if (how == "signal") {  // its helper ends first: it starts no other one on the second's socket
      REQUIRE(ProcessRunner::run_sync({"pkill", "-9", "-P", std::to_string(first), "paperboat-pbr"}, {}, {}, std::chrono::seconds(10)).ok());
      CHECK(wait([&] { return log_of(own / "first.log").find("not started, as another paperboatd serves on") != std::string::npos; }));
      ::kill(first, SIGTERM);
    } else if (how == "shutdown") {
      client->call("shutdown");
    } else if (how == "idle") {
      client.reset();
    } else {
      fs::copy_file(bin / "paperboatd", bin / "paperboatd.new");
      fs::rename(bin / "paperboatd.new", bin / "paperboatd");
    }
    CHECK(ended(first));
    CHECK(inode(sock) == control_ino);
    CHECK(inode(pbr) == pbr_ino);
    if (fs::exists(sock)) CHECK(ControlClient(sock, false).call("hello")["pid"] == second);
    ::kill(second, SIGTERM);
    CHECK(ended(second));
    CHECK_FALSE(fs::exists(sock));  // its own go with it
    CHECK_FALSE(fs::exists(pbr));
    fs::remove_all(own);
  }
}

// The daemon listens before it asks podman and docker what they are (QA of 0.7.0, P5): each `info` can take 20 s, and a
// first command's daemon wasn't there for that long. Stand-ins that answer in 2 s each; it hellos at once, says it is still
// probing, and what needs the engines (runtimes.list) answers once they have.
TEST_CASE("paperboatd listens before it probes the container engines", "[cli]") {
  const fs::path bin = kHome / "slow-engines", sock = kHome / "run3" / "control.sock";
  fs::create_directories(bin);
  fs::create_directories(sock.parent_path());
  for (const char* engine : {"podman", "docker"}) {
    std::ofstream(bin / engine) << "#!/bin/sh\nsleep 2\nexit 1\n";
    fs::permissions(bin / engine, fs::perms::owner_all);
  }
  const auto t0 = std::chrono::steady_clock::now();
  const int pid = ProcessRunner::run_detached({std::string(PAPERBOAT_BIN_DIR) + "/paperboatd", "--socket", sock.string(), "--state", (kHome / "state").string(), "--idle-exit", "0"}, {},
                                              {{"PAPERBOAT_HOME", kHome.string()}, {"PATH", bin.string() + ":/usr/bin:/bin"}}, kHome / "daemon.log");
  REQUIRE(pid > 0);
  for (int i = 0; i < 100 && !fs::exists(sock) && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  REQUIRE(fs::exists(sock));
  ControlClient c(sock, false);
  const json hello = c.call("hello");
  const auto answered = std::chrono::steady_clock::now() - t0;
  CHECK(answered < std::chrono::milliseconds(1500));  // the probes take 4 s
  bool probing = false;
  for (const auto& b : hello["backends"]) probing = probing || b.value("probing", false);
  CHECK(probing);
  const json runtimes = c.call("runtimes.list");  // waits for the probes
  CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(3500));
  for (const auto& b : runtimes["backends"]) CHECK_FALSE(b.value("probing", false));
  CHECK_FALSE(c.call("backends")[0].value("available", true));  // podman: the stand-in failed
  ::kill(pid, SIGTERM);
  for (int i = 0; i < 100 && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  fs::remove_all(kHome);
}

// The package's %posttrans (rpm) and postinst (deb) after an upgrade: each user's paperboatd that runs the replaced
// /usr/bin/paperboatd is asked, as that user and on its own socket, to stop if nothing runs in it; nothing else is
// touched. A stand-in /proc (PAPERBOAT_PROC), getent and runuser, runuser saying its words.
TEST_CASE("an upgrade stops each user's idle paperboatd of the version before", "[cli]") {
  const fs::path bin = kHome / "stubs", proc = kHome / "proc", said = kHome / "said", home = kHome / "user";
  fs::create_directories(bin);
  std::ofstream(bin / "getent") << "#!/bin/sh\n[ \"$2\" = 1234 ] && echo 'someone:x:1234:1234::" << home.string() << ":/bin/sh'\n"
                                << "[ \"$2\" = 1235 ] && echo 'other:x:1235:1235::/home/other:/bin/sh'\nexit 0\n";
  std::ofstream(bin / "runuser") << "#!/bin/sh\necho \"$*\" >> '" << said.string() << "'\n";
  for (const char* f : {"getent", "runuser"}) fs::permissions(bin / f, fs::perms::owner_all);
  const auto process = [&](const std::string& pid, const std::string& exe, int uid, const std::vector<std::string>& argv) {
    fs::create_directories(proc / pid);
    fs::create_symlink(exe, proc / pid / "exe");
    std::ofstream(proc / pid / "status") << "Name:\tx\nUid:\t" << uid << "\t" << uid << "\t" << uid << "\t" << uid << "\n";
    std::ofstream cmdline(proc / pid / "cmdline");
    for (const auto& a : argv) cmdline << a << '\0';
  };
  process("100", "/usr/bin/paperboatd (deleted)", 1234, {"/usr/bin/paperboatd", "--socket", "/run/user/1234/paperboat/control.sock"});
  process("101", "/usr/bin/paperboatd (deleted)", 1235, {"/usr/bin/paperboatd", "--socket", "/tmp/a b/control.sock"});
  process("200", "/home/dev/paperboat/build/paperboatd (deleted)", 1234, {"paperboatd", "--socket", "/x/control.sock"});  // a checkout's
  process("300", "/usr/bin/paperboatd", 1234, {"/usr/bin/paperboatd", "--socket", "/y/control.sock"});  // the new one already
  process("400", "/usr/bin/python3", 1234, {"python3", "--socket", "/z/control.sock"});
  process("500", "/usr/bin/paperboatd (deleted)", 1234, {"/usr/bin/paperboatd"});  // no socket named: not one the CLI started
  fs::create_directories(proc / "600");  // a process that ended between the glob and its read: nothing said (QA of 0.5.0, P1)
  for (const char* arg : {"", "configure", "1"}) {
    fs::remove(said);
    std::vector<std::string> argv = {"sh", std::string(PAPERBOAT_SOURCE_DIR) + "/cmake/cli-posttrans.sh"};
    if (*arg) argv.emplace_back(arg);
    const auto r = ProcessRunner::run_sync(argv, {}, {{"PATH", bin.string() + ":/usr/bin:/bin"}, {"PAPERBOAT_PROC", proc.string()}});
    CHECK(r.ok());
    CHECK(r.stderr_text.empty());
    std::ifstream in(said);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0] == "-u someone -- env -i HOME=" + home.string() + " PATH=/usr/bin:/bin /usr/bin/paperboat daemon stop --if-idle --socket /run/user/1234/paperboat/control.sock");
    CHECK(lines[1] == "-u other -- env -i HOME=/home/other PATH=/usr/bin:/bin /usr/bin/paperboat daemon stop --if-idle --socket /tmp/a b/control.sock");
  }
  {  // CPack copies it into the rpm spec, whose macros change a percent sign (${x%%:*} ran as ${x%:*})
    std::ifstream in(std::string(PAPERBOAT_SOURCE_DIR) + "/cmake/cli-posttrans.sh");
    CHECK(std::string(std::istreambuf_iterator<char>(in), {}).find('%') == std::string::npos);
  }
  // dpkg's postinst on an aborted upgrade or remove: nothing
  fs::remove(said);
  CHECK(ProcessRunner::run_sync({"sh", std::string(PAPERBOAT_SOURCE_DIR) + "/cmake/cli-posttrans.sh", "abort-upgrade"}, {},
                                {{"PATH", bin.string() + ":/usr/bin:/bin"}, {"PAPERBOAT_PROC", proc.string()}})
            .ok());
  CHECK_FALSE(fs::exists(said));
  fs::remove_all(kHome);
}

// The precompile cache (pb#300): a module no run loaded for 30 days goes with the volumes of deleted projects
TEST_CASE("runtime prune: cached modules unused for 30 days too", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  const fs::path dir = kHome / "cache" / "modules" / "48.0.11" / "x86_64-0123456789abcdef";
  fs::create_directories(dir);
  const fs::path old = dir / (std::string(64, 'a') + ".cwasm"), used = dir / (std::string(64, 'b') + ".cwasm");
  std::ofstream(old) << "old", std::ofstream(used) << "used";
  fs::last_write_time(old, fs::file_time_type::clock::now() - std::chrono::hours(24 * 31));

  const auto dry = cli({"runtime", "prune", "--dry-run", "--json"}, {}, env);
  REQUIRE(dry.ok());
  const auto j = json::parse(dry.stdout_text);
  REQUIRE(j["modules"].size() == 1);
  CHECK(j["modules"][0]["path"] == old.string());
  CHECK(j["modules"][0]["bytes"] == 3);
  CHECK(fs::exists(old));

  const auto r = cli({"runtime", "prune"}, {}, env);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("removed " + old.string() + " (a module no run used for 30 days)"));
  CHECK_FALSE(fs::exists(old));
  CHECK(fs::exists(used));
  CHECK(cli({"daemon", "stop"}).ok());
  fs::remove_all(kHome);
}

// #373: a volume a shared one replaced read "(<project> is gone)" with the project there, a venv whose volume was gone
// "( is gone)", and a temp file "a module no run used for 30 days"
TEST_CASE("runtime prune says why each thing goes", "[cli]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  const fs::path state = kHome / "state", here = kHome / "here", gone_project = kHome / "gone-project";
  const fs::path gone = state / "deps" / "python-3" / "a1", replaced = state / "deps" / "julia-1" / "b2";
  const fs::path venv = state / "deps-linux" / "python-3" / "c3";
  for (const auto& d : {here, gone, replaced, venv, state / "deps" / "julia-1" / "shared"}) fs::create_directories(d);
  std::ofstream(gone / "project.txt") << gone_project.string() << "\n";
  std::ofstream(replaced / "project.txt") << here.string() << "\n";
  const fs::path cache = kHome / "cache" / "modules" / "48.0.11" / "x86_64-0123456789abcdef";
  fs::create_directories(cache);
  const fs::path old = cache / (std::string(64, 'a') + ".cwasm"), temp = cache / ".b.cwasm.tmp-1";
  std::ofstream(old) << "old", std::ofstream(temp) << "half";
  fs::last_write_time(old, fs::file_time_type::clock::now() - std::chrono::hours(24 * 31));
  fs::last_write_time(temp, fs::file_time_type::clock::now() - std::chrono::hours(25));

  const auto dry = cli({"runtime", "prune", "--dry-run", "--json"}, {}, env);
  INFO(dry.stdout_text << dry.stderr_text);
  REQUIRE(dry.ok());
  auto j = json::parse(dry.stdout_text);
  std::map<std::string, std::string> why;
  for (const char* list : {"removed", "modules"})
    for (const auto& x : j[list]) why[x.value("path", "")] = x.value("reason", "");
  CHECK(why == std::map<std::string, std::string>{{gone.string(), "gone"},
                                                  {replaced.string(), "replaced by the shared volume"},
                                                  {venv.string(), "its volume is gone"},
                                                  {old.string(), "unused for 30 days"},
                                                  {temp.string(), "a temp file left by a run that stopped"}});

  const auto r = cli({"runtime", "prune"}, {}, env);
  REQUIRE(r.ok());
  for (const auto& line : {gone.string() + " (" + gone_project.string() + " is gone)", replaced.string() + " (replaced by the shared volume)",
                           venv.string() + " (its volume is gone)", old.string() + " (a module no run used for 30 days)",
                           temp.string() + " (a temp file left by a run that stopped)"})
    CHECK_THAT(r.stdout_text, ContainsSubstring("removed " + line + "\n"));
  CHECK(cli({"daemon", "stop"}).ok());

  OldDaemon before(true);  // one that still runs after an upgrade, and says no reason
  CHECK(cli({"runtime", "prune", "--dry-run"}).stdout_text == "would remove /v (/p is gone)\n");
  fs::remove_all(kHome);
}

// commands.toml says which flags a command takes; any other is refused before anything is done.
TEST_CASE("a mistyped --dry-run is refused and changes nothing (pb#684)", "[cli]") {
  fs::remove_all(kHome);
  // it names the flag that was meant, and the module it would have removed is still there
  const fs::path module = kHome / "cache" / "modules" / "1" / "x" / (std::string(64, 'a') + ".cwasm");
  fs::create_directories(module.parent_path());
  std::ofstream(module) << "old";
  fs::last_write_time(module, fs::file_time_type::clock::now() - std::chrono::hours(24 * 31));
  const auto r = cli({"runtime", "prune", "--dryrun"}, {}, {{"PAPERBOAT_BACKENDS", "native"}});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("runtime prune doesn't take --dryrun, so nothing was done; the nearest it takes is --dry-run"));
  CHECK(fs::exists(module));
  const auto j = json::parse(cli({"package", "install", "optimization", "--dryrun", "--json"}).stdout_text);
  CHECK(j["msg"] == "paperboat.msg.unknown-flag");
  CHECK_THAT(j["error"].get<std::string>(), ContainsSubstring("--dry-run"));
  fs::remove_all(kHome);
}

TEST_CASE("every command refuses a flag it doesn't take, and takes those our callers pass (pb#684)", "[cli]") {
  fs::remove_all(kHome);
  const auto words = [](const std::string& line) {
    std::istringstream in(line);
    return std::vector<std::string>{std::istream_iterator<std::string>(in), {}};
  };
  // The flag refused is the one added here, which sorts after every other of the line. REQUIRE: a line that isn't refused
  // runs (`update --install --yes`), so the first ends the test, and none reaches GitHub.
  const auto refused = [&](const std::string& line) {
    auto args = words(line);
    args.push_back("--zz-unknown");
    const auto r = cli(args, {}, {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}, {"PAPERBOAT_LAUNCHER", "/bin/true"}, {"PAPERBOAT_BACKENDS", "native"}});
    INFO(line << ": " << r.stdout_text << r.stderr_text);
    REQUIRE_THAT(r.stderr_text, ContainsSubstring(" doesn't take --zz-unknown, so nothing was done"));
    REQUIRE(r.exit_code == 2);
  };
  const auto registry = toml::parse_file(std::string(PAPERBOAT_SOURCE_DIR) + "/src/cli/commands.toml");
  for (const auto& node : *registry["command"].as_array()) {
    const toml::table& c = *node.as_table();
    if (!c["tui"].value_or(false)) refused(c["name"].value_or(std::string()));
  }

  // what our own callers pass is taken: the Launcher and the terminal UI, the shared hub's server, the apps and their
  // journeys, the packages' scripts and desktop entries
  for (const char* line : {"app list --refresh", "app open demo --start", "app open demo folder --no-open", "app install demo --from folder",
                           "app uninstall --all", "session stop --all", "example list --app demo --index", "example open x --to folder --no-open",
                           "example copy x --to folder --open", "runtime ps --hub hub", "runtime prune --dry-run", "package status --hub hub",
                           "package install x --hub hub --dry-run", "package install --from folder --replace", "package add julia X --yes",
                           "package make x a.jl --to folder --license MIT --dry-run", "package make x a.jl --hub hub", "package pack --to folder",
                           "package check --needs {}", "package doctor --fix", "index add x folder --key k", "hub remove hub --dry-run --yes",
                           "update --check", "update --install --yes", "daemon stop --if-idle --socket s", "launcher --page runtimes --runtime julia",
                           "launcher --hubs"})
    refused(line);
  // and what a command reads though its usage doesn't show it
  for (const char* line : {"app open demo --port 1", "example open x --port 1", "example copy x --to folder --no-open --port 1", "session logs s --tail 5",
                           "runtime logs i --tail 5", "hub list --no-counts", "runtime pull julia --backend native", "module build folder --backend native",
                           "package list julia --backend native", "package add julia X --name x --backend native --pre --replace --accept-rewrite",
                           "package remove x --backend native", "package install x --backend native", "package update x --backend native",
                           "package check --needs {} --hub hub", "addon add julia-package X --backend native --pre --replace --accept-rewrite",
                           "addon remove julia-package X --backend native"})
    refused(line);
  fs::remove_all(kHome);
}

TEST_CASE("the channel is kept", "[cli]") {
  CHECK(cli({"channel"}).stdout_text == "release\n");
  CHECK(cli({"channel", "beta"}).ok());
  CHECK(cli({"channel"}).stdout_text == "beta\n");
  CHECK(cli({"channel", "nightly"}).exit_code == 2);
  fs::remove_all(kHome);
}

// An app from a registry of the test's own: a launcher that serves its folder over HTTP.
TEST_CASE("an app's lifecycle: install a checkout, open folders, sessions, stop, uninstall", "[cli]") {
  const fs::path data = kHome / "data", checkout = kHome / "demo-src", p1 = kHome / "p1", p2 = kHome / "p2";
  fs::create_directories(data);
  fs::create_directories(checkout / "bin");
  fs::create_directories(p1);
  fs::create_directories(p2);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\ndescription = \"A demo\"\n"
                                       "launch = \"bin/serve\"\nport = 27210\nruntimes = [\"nope@1\"]\n"
                                       "[[apps]]\nname = \"broken\"\nlaunch = \"bin/fail\"\nport = 27300\n";
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  std::ofstream(checkout / "bin" / "fail") << "#!/bin/sh\necho cannot start: no hub here\nexit 3\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  fs::permissions(checkout / "bin" / "fail", fs::perms::owner_all);
  auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data); };

  CHECK(run({"app", "open", "demo", p1.string(), "--no-open"}).exit_code == 2);  // not installed
  CHECK(run({"app", "install", "demo", "--from", p1.string()}).exit_code == 2);  // not a checkout of demo
  const auto installed = run({"app", "install", "demo", "--from", checkout.string()});
  REQUIRE(installed.ok());
  CHECK_THAT(installed.stderr_text, ContainsSubstring("nope@1 skipped: this Paperboat doesn't offer it"));  // not in the catalog: no pull
  CHECK(json::parse(run({"apps", "--json"}).stdout_text)[0]["installed"]["from"] == fs::canonical(checkout).string());
#ifdef __linux__
  const fs::path entry = kHome / "xdg" / "applications" / "paperboat-demo.desktop";  // an app of the desktop
  std::stringstream text;
  text << std::ifstream(entry).rdbuf();
  CHECK_THAT(text.str(), ContainsSubstring("app open demo --start"));
  CHECK_THAT(text.str(), ContainsSubstring("Name=demo (checkout)"));
  CHECK_THAT(text.str(), ContainsSubstring("StartupWMClass=paperboat-demo"));
#endif

  const auto s1 = json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text);
  CHECK(s1["id"] == "demo-27210");
  CHECK(json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text)["id"] == "demo-27210");  // reused
  CHECK(json::parse(run({"app", "open", "demo", "--start", "--no-open", "--json"}).stdout_text)["id"] == "demo-27210");  // the desktop's: the one it has
  // --start with a folder keeps the folder: its session, never the Start page (QA of 0.7.0, P9)
  CHECK(json::parse(run({"app", "open", "demo", p1.string(), "--start", "--no-open", "--json"}).stdout_text)["project"] == p1.string());
  // opened: in a Paperboat window through the Launcher ($PAPERBOAT_LAUNCHER, here one that writes down its args)
  const fs::path seen = kHome / "launcher-args";
  std::ofstream(checkout / "bin" / "launcher") << "#!/bin/sh\necho \"$*\" > " << seen.string() << "\n";
  fs::permissions(checkout / "bin" / "launcher", fs::perms::owner_all);
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", (checkout / "bin" / "launcher").string()}}).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::string args;
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--open " + s1["url"].get<std::string>() + " --title demo");
#ifdef __linux__
  // no Launcher (PAPERBOAT_LAUNCHER=browser): the browser, through xdg-open (here one that writes down its args), said so
  const fs::path stub = kHome / "stub-bin", browsed = kHome / "xdg-open-args";
  fs::create_directories(stub);
  std::ofstream(stub / "xdg-open") << "#!/bin/sh\necho \"$*\" > " << browsed.string() << "\n";
  fs::permissions(stub / "xdg-open", fs::perms::owner_all);
  const auto b = cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", "browser"}, {"PATH", stub.string() + ":" + std::getenv("PATH")}});
  REQUIRE(b.ok());
  CHECK_THAT(b.stderr_text, ContainsSubstring("no Launcher here, so " + s1["url"].get<std::string>() + " opens in the browser"));
  for (int i = 0; i < 50 && !(fs::exists(browsed) && fs::file_size(browsed) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::getline(std::ifstream(browsed), args);
  CHECK(args == s1["url"].get<std::string>());

  // a running Launcher is asked on its socket, the Launcher never run again (on a runner its second start has no
  // sandbox and dies before it hands --open over): the one that started this (PAPERBOAT_LAUNCHER_SOCKET), else at
  // its known path (a terminal's; <home>/launcher with PAPERBOAT_HOME). The fake Launcher writes down each request;
  // `mute`: it never answers (one behind a modal dialog)
  const fs::path asked = kHome / "socket-asked", stub_launcher = checkout / "bin" / "launcher";
  std::ofstream(kHome / "fake-launcher.py") << "import json, os, socket, sys\nos.makedirs(os.path.dirname(sys.argv[1]), exist_ok=True)\n"
                                               "s = socket.socket(socket.AF_UNIX)\ns.bind(sys.argv[1])\ns.listen()\nkept = []\nwhile True:\n"
                                               "  c, _ = s.accept()\n  line = c.makefile().readline()\n  open(sys.argv[2], 'a').write(line)\n"
                                               "  if sys.argv[3:] == ['mute']: kept.append(c); continue\n"
                                               "  c.sendall((json.dumps({'id': json.loads(line)['id'], 'ok': True, 'result': {}}) + '\\n').encode())\n";
  const auto fake_at = [&](const fs::path& sock, bool mute = false) {
    std::vector<std::string> argv = {"python3", (kHome / "fake-launcher.py").string(), sock.string(), asked.string()};
    if (mute) argv.push_back("mute");
    const int pid = ProcessRunner::run_detached(argv);
    for (int i = 0; i < 50 && !fs::exists(sock); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return pid;
  };
  const auto requests = [&] {
    std::vector<json> out;
    std::ifstream in(asked);
    for (std::string l; std::getline(in, l);) out.push_back(json::parse(l));
    return out;
  };
  const std::pair<std::string, std::string> with_stub{"PAPERBOAT_LAUNCHER", stub_launcher.string()};
  const fs::path known = kHome / "launcher" / "launcher.sock", told = kHome / "told.sock";
  int fake = fake_at(known);
  fs::remove(seen);
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());  // a terminal: no PAPERBOAT_LAUNCHER_SOCKET
  REQUIRE(requests().size() == 1);
  CHECK(requests()[0]["op"] == "open");
  CHECK(requests()[0]["args"] == json{{"url", s1["url"]}, {"title", "demo"}});
  const auto forced = cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", "browser"}, {"PATH", stub.string() + ":" + std::getenv("PATH")}});
  CHECK_THAT(forced.stderr_text, ContainsSubstring("opens in the browser"));  // PAPERBOAT_LAUNCHER=browser: never the socket
  CHECK(requests().size() == 1);
  ProcessRunner::kill_pgid(fake);
  const int told_fake = fake_at(told);
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub, {"PAPERBOAT_LAUNCHER_SOCKET", told.string()}}).ok());  // the Launcher's own
  CHECK(requests().size() == 2);
  ProcessRunner::kill_pgid(told_fake);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK_FALSE(fs::exists(seen));
  // nothing listens there now (a socket a crashed Launcher left): the Launcher runs, as before
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--open " + s1["url"].get<std::string>() + " --title demo");
  // a Launcher that never answers: given up on in seconds, then the Launcher runs
  fs::remove(known);
  fake = fake_at(known, true);
  fs::remove(seen);
  const auto t0 = std::chrono::steady_clock::now();
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(fs::exists(seen));
  ProcessRunner::kill_pgid(fake);
  fs::remove(known);
  // only a socket of this user's own is asked (pb#103): not a link left at the known path, though a Launcher of ours
  // answers behind it
  const fs::path behind = kHome / "behind.sock";
  const int linked = fake_at(behind);
  fs::create_symlink(behind, known);
  fs::remove(seen);
  const auto before = requests().size();
  REQUIRE(cli({"app", "open", "demo", p1.string()}, data, {with_stub}).ok());
  CHECK(requests().size() == before);
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(fs::exists(seen));  // the Launcher is run instead
  ProcessRunner::kill_pgid(linked);
  fs::remove(known);

  // a Launcher whose start dies at once (a runner's: no usable sandbox): the browser, said so
  fs::remove(browsed);
  const auto dead = cli({"app", "open", "demo", p1.string()}, data, {{"PAPERBOAT_LAUNCHER", "/bin/false"}, {"PATH", stub.string() + ":" + std::getenv("PATH")}});
  REQUIRE(dead.ok());
  CHECK_THAT(dead.stderr_text, ContainsSubstring("the Launcher (/bin/false) could not start, so " + s1["url"].get<std::string>() + " opens in the browser"));
  for (int i = 0; i < 50 && !(fs::exists(browsed) && fs::file_size(browsed) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::getline(std::ifstream(browsed), args);
  CHECK(args == s1["url"].get<std::string>());
#endif
  const auto s2 = json::parse(run({"app", "open", "demo", p2.string(), "--no-open", "--json"}).stdout_text);
  const int p2port = s2["port"].get<int>();  // the home port is taken: the overflow range
  CHECK((p2port >= 30500 && p2port <= 30599));
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).size() == 2);
  CHECK(ProcessRunner::run_sync({"curl", "-fsS", s1["url"].get<std::string>()}).ok());  // it serves

  const auto r = json::parse(run({"session", "restart", "demo-27210", "--json"}).stdout_text);
  CHECK(r["port"] == 27210);
  CHECK(r["pid"] != s1["pid"]);
  CHECK(run({"session", "logs", "demo-27210", "--json"}).ok());
  CHECK(run({"session", "stop", "demo-" + std::to_string(p2port)}).ok());
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).size() == 1);
  // two Restarts at once (a double click): one server, still on its port, none left without a record (pb#110)
  json restarted[2];
  std::thread again([&] { restarted[1] = json::parse(run({"session", "restart", "demo-27210", "--json"}).stdout_text); });
  restarted[0] = json::parse(run({"session", "restart", "demo-27210", "--json"}).stdout_text);
  again.join();
  const auto left = json::parse(run({"sessions", "--json"}).stdout_text);
  REQUIRE(left.size() == 1);
  CHECK(left[0]["port"] == 27210);
  CHECK_FALSE(ProcessRunner::is_alive(r["pid"].get<int>()));
  for (const auto& x : restarted)
    if (x.contains("pid") && x["pid"] != left[0]["pid"]) CHECK_FALSE(ProcessRunner::is_alive(x["pid"].get<int>()));
  CHECK(run({"app", "stop", "demo"}).ok());
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).empty());
  CHECK_FALSE(ProcessRunner::is_alive(left[0]["pid"].get<int>()));
  // two Opens at once (a double click): one server, the other reuses it; never a server with no record (pb#110)
  json twice[2];
  std::thread other([&] { twice[1] = json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text); });
  twice[0] = json::parse(run({"app", "open", "demo", p1.string(), "--no-open", "--json"}).stdout_text);
  other.join();
  CHECK(twice[0]["pid"] == twice[1]["pid"]);
  CHECK(json::parse(run({"sessions", "--json"}).stdout_text).size() == 1);
  CHECK(run({"app", "stop", "demo"}).ok());
  CHECK_FALSE(ProcessRunner::is_alive(twice[0]["pid"].get<int>()));
  CHECK_FALSE(ProcessRunner::is_alive(twice[1]["pid"].get<int>()));

  REQUIRE(run({"app", "install", "broken", "--from", checkout.string()}).ok());
  const auto f = run({"app", "open", "broken", p1.string(), "--no-open"});
  CHECK(f.exit_code == 1);
  CHECK_THAT(f.stderr_text, ContainsSubstring("cannot start: no hub here"));  // why, from its log

  CHECK(run({"app", "uninstall", "demo"}).ok());
  CHECK(json::parse(run({"apps", "--json"}).stdout_text)[0]["installed"].is_null());
#ifdef __linux__
  CHECK_FALSE(fs::exists(entry));
#endif
  CHECK(fs::exists(checkout / "bin" / "serve"));  // a checkout is only unlinked
  fs::remove_all(kHome);
}

// A session's stop ends all its server started, also what left its process group for a session of its own (setsid), as
// Simplicial's scratchpad does: it ran on after Stop all (QA of 0.5.0, S1). Never what the session didn't start, and
// never the paperboatd, Launcher or other app's session a session's server had started: those serve on.
TEST_CASE("session stop ends what its server started, also in a session of its own", "[cli]") {
  const fs::path data = kHome / "data", checkout = kHome / "spawn-src", p1 = kHome / "p1", escaped = kHome / "escaped.pid";
  fs::create_directories(data);
  fs::create_directories(checkout / "bin");
  fs::create_directories(p1);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"spawn\"\nrepo = \"x/spawn\"\nlaunch = \"bin/serve\"\nport = 27230\n";
  std::ofstream(checkout / "bin" / "serve")
      << "#!/bin/sh\npython3 -c 'import os, sys, time\nos.setsid()\nopen(sys.argv[1] + \".new\", \"w\").write(str(os.getpid()))\n"
         "os.rename(sys.argv[1] + \".new\", sys.argv[1])\ntime.sleep(300)' "
      << escaped.string() << " </dev/null >/dev/null 2>&1 &\n"
                             "exec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  REQUIRE(cli({"app", "install", "spawn", "--from", checkout.string()}, data).ok());
  const int other = ProcessRunner::run_detached({"sleep", "300"});  // not the session's

  // opened by another session's server (its tag in the CLI's environment): this session's own tag, never that one
  const auto o = cli({"app", "open", "spawn", p1.string(), "--no-open", "--json"}, data, {{"PAPERBOAT_SESSION", "outer-1"}});
  REQUIRE(o.ok());
  const auto s = json::parse(o.stdout_text);
  const std::string tag = s.value("tag", "");
  CHECK_FALSE(tag.empty());
  CHECK(tag != "outer-1");
  for (int i = 0; i < 50 && !fs::exists(escaped); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  REQUIRE(fs::exists(escaped));
  int pid = 0;
  std::ifstream(escaped) >> pid;
  REQUIRE(pid > 1);
  CHECK(ProcessRunner::started_with("PAPERBOAT_SESSION=" + tag).size() >= 2);  // the server and it
  CHECK(ProcessRunner::started_with("PAPERBOAT_SESSION=outer-1").empty());

  REQUIRE(cli({"session", "stop", s["id"].get<std::string>()}, data).ok());
  CHECK_FALSE(ProcessRunner::is_alive(s["pid"].get<int>()));
  // on a Mac the one outside the server's group can take a moment more to leave (a Python 3.13 did, pb#776): up to 5 s
  for (int i = 0; i < 100 && ProcessRunner::is_alive(pid); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK_FALSE(ProcessRunner::is_alive(pid));
  CHECK(ProcessRunner::is_alive(other));
  ProcessRunner::kill_pgid(other);
  ::waitpid(other, nullptr, 0);

  // a paperboatd a session's server started (here through the CLI; Simplicial starts it itself) drops the tag
  const std::vector<std::pair<std::string, std::string>> tagged = {{"PAPERBOAT_BACKENDS", "native"}, {"PAPERBOAT_SESSION", "outer-2"}};
  REQUIRE(cli({"runtime", "list", "--json"}, {}, tagged).ok());
  CHECK(ProcessRunner::started_with("PAPERBOAT_SESSION=outer-2").empty());
  CHECK(cli({"daemon", "stop"}).ok());
  // and the Launcher it has the CLI start
  const fs::path stand_in = kHome / "launcher", seen = kHome / "launcher-session";
  std::ofstream(stand_in) << "#!/bin/sh\necho \"session=$PAPERBOAT_SESSION\" > " << seen.string() << "\n";
  fs::permissions(stand_in, fs::perms::owner_all);
  REQUIRE(cli({"launcher", "--page", "apps"}, {}, {{"PAPERBOAT_LAUNCHER", stand_in.string()}, {"PAPERBOAT_SESSION", "outer-3"}}).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::string line;
  std::getline(std::ifstream(seen), line);
  CHECK(line == "session=");
  CHECK(cli({"app", "uninstall", "spawn"}, data).ok());
  fs::remove_all(kHome);
}

// A release's tarball is untarred only when its SHA-256 is the release's: GitHub's digest, else its SHA256SUMS (pb#181).
// An app whose server runs node (Julix, Malachite: apps.toml's `needs`) on a computer without it, or with one too old: app
// install says so and app open refuses, each naming how to install it here (QA of 0.6.0, N15: "exec: node: not found").
TEST_CASE("an app.toml with a mistake: said by app list, app check and where the app is started, not by every command", "[cli]") {
  const fs::path checkout = kHome / "mistake-checkout";
  fs::remove_all(checkout);
  fs::create_directories(checkout / "bin");
  std::ofstream(checkout / "app.toml") << "name = \"mistake\"\nlabel = \"Mistake\"\nlaunch = \"bin/serve\"\nport = 27361\n";
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  REQUIRE(cli({"app", "install", "mistake", "--from", checkout.string()}).ok());
  std::ofstream(checkout / "app.toml", std::ios::app) << "port = \"x\"\n";
  const auto times = [](const std::vector<std::string>& args) {
    const auto r = cli(args);
    const std::string said = r.stdout_text + r.stderr_text;
    int n = 0;
    for (auto at = said.find("cannot redefine"); at != std::string::npos; at = said.find("cannot redefine", at + 1)) ++n;
    return n;
  };
  CHECK(times({"app", "list"}) == 1);
  CHECK(times({"app", "check", checkout.string()}) == 1);
  CHECK(times({"app", "open", "mistake", "--no-open"}) == 1);
  CHECK(times({"toolkit", "list"}) == 0);
  CHECK(times({"package", "status"}) == 0);
  CHECK(times({"no-such-word"}) == 0);
  fs::remove_all(kHome / "apps" / "mistake");
  fs::remove(kHome / "apps" / "mistake.toml");
  fs::remove_all(checkout);
}

TEST_CASE("an app that needs node: install warns and open refuses without it, naming its install command", "[cli]") {
  const fs::path data = kHome / "data", checkout = kHome / "needy-src", bin = kHome / "path", p1 = kHome / "p1";
  fs::create_directories(data);
  fs::create_directories(checkout / "bin");
  fs::create_directories(bin);
  fs::create_directories(p1);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"needy\"\nlaunch = \"bin/serve\"\nport = 27230\nneeds = [\"node\"]\n";
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  // PATH is this folder only: python3 for the server, the package manager's name, and node when the test puts it there
  fs::create_symlink(paperboat::which("python3"), bin / "python3");
  const auto stub = [&](const std::string& name, const std::string& body) {
    std::ofstream(bin / name) << "#!/bin/sh\n"
                              << body << "\n";
    fs::permissions(bin / name, fs::perms::owner_all);
  };
#ifdef __APPLE__
  const std::string manager = "brew", install = "brew install node";
#else
  const std::string manager = "dnf", install = "sudo dnf install nodejs";
#endif
  stub(manager, "exit 0");
  const auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data, {{"PATH", bin.string()}}); };

  const auto in = run({"app", "install", "needy", "--from", checkout.string()});
  INFO(in.stdout_text << in.stderr_text);
  REQUIRE(in.ok());  // installed all the same
  CHECK_THAT(in.stderr_text, ContainsSubstring("needy is installed, but to open it needs Node.js 22.18 or newer, and node isn't on PATH: " + install));

  auto open = run({"app", "open", "needy", p1.string(), "--no-open"});
  CHECK(open.exit_code == 1);
  CHECK_THAT(open.stderr_text, ContainsSubstring("needy needs Node.js 22.18 or newer, and node isn't on PATH: " + install + ", then open it again"));
  CHECK_FALSE(open.stderr_text.find("ended while starting") != std::string::npos);  // never started

  stub("node", "echo v20.11.1");  // too old: said with its version
  open = run({"app", "open", "needy", p1.string(), "--no-open"});
  CHECK(open.exit_code == 1);
  CHECK_THAT(open.stderr_text, ContainsSubstring("needy needs Node.js 22.18 or newer, and node here is 20.11.1: " + install));
  fs::remove(bin / manager);
  open = run({"app", "open", "needy", p1.string(), "--no-open"});  // no package manager known: the download page
  CHECK_THAT(open.stderr_text, ContainsSubstring("node here is 20.11.1: install it from https://nodejs.org/en/download"));

  stub("node", "echo v22.18.0");
  open = run({"app", "open", "needy", p1.string(), "--no-open", "--json"});
  INFO(open.stdout_text << open.stderr_text);
  REQUIRE(open.ok());
  CHECK(json::parse(open.stdout_text)["id"] == "needy-27230");
  CHECK(run({"session", "stop", "needy-27230"}).ok());

  // QA of 0.6.0, NB5: from a Launcher opened in the Finder, PATH is launchd's, and node is in /opt/homebrew/bin or
  // /usr/local/bin: the CLI looks there as paperboatd does (PAPERBOAT_TOOL_DIRS stands in for them), for the check and
  // for the app's server, which gets that PATH, after the folder of the CLI that started it (P3: never another paperboat)
  const fs::path brew = kHome / "homebrew-bin";
  fs::create_directories(brew);
  fs::rename(bin / "node", brew / "node");
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\necho \"$PATH\" > \"$1/path.txt\"\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  open = cli({"app", "open", "needy", p1.string(), "--no-open"}, data, {{"PATH", bin.string()}, {"PAPERBOAT_TOOL_DIRS", brew.string()}});
  INFO(open.stdout_text << open.stderr_text);
  REQUIRE(open.ok());
  std::string served;
  for (int i = 0; i < 50 && served.empty(); ++i, std::this_thread::sleep_for(std::chrono::milliseconds(100))) std::getline(std::ifstream(p1 / "path.txt"), served);
  CHECK(served == fs::canonical(PAPERBOAT_BIN_DIR).string() + ":" + bin.string() + ":" + brew.string());  // the CLI's own folder first (P3)
  CHECK(run({"session", "stop", "needy-27230"}).ok());

  // app check knows the programs it can name
  const fs::path own = kHome / "own-app";
  fs::create_directories(own / "bin");
  std::ofstream(own / "bin" / "serve") << "#!/bin/sh\n";
  std::ofstream(own / "app.toml") << "name = \"own\"\nlabel = \"Own\"\nlaunch = \"bin/serve\"\nport = 27231\nneeds = [\"nodejs\"]\n";
  const auto check = cli({"app", "check", own.string()});
  CHECK(check.exit_code == 1);
  CHECK_THAT(check.stdout_text + check.stderr_text, ContainsSubstring("needs has 'nodejs', which paperboat doesn't know: it knows node"));
  std::ofstream(own / "app.toml") << "name = \"own\"\nlabel = \"Own\"\nlaunch = \"bin/serve\"\nport = 27231\nneeds = [\"node\"]\n";
  CHECK(cli({"app", "check", own.string()}).ok());
  fs::remove_all(kHome);
}

TEST_CASE("app install from a release checks the tarball's SHA-256 first", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", rel = kHome / "release", tgz = rel / "demo-1.0.0.tar.gz";
  fs::create_directories(data);
  fs::create_directories(rel / "demo-1.0.0" / "bin");
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\n";
  std::ofstream(rel / "demo-1.0.0" / "bin" / "serve") << "#!/bin/sh\n";
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", rel.string(), "demo-1.0.0"}).ok());
  const std::string good = "sha256:" + paperboat::update::sha256_file(tgz);
  const auto install = [&](const json& digest) {
    fs::create_directories(gh / "repos" / "x" / "demo");
    std::ofstream(gh / "repos" / "x" / "demo" / "releases") << json{{{"tag_name", "v1.0.0"}, {"html_url", "u"}, {"assets", {{{"name", "demo-1.0.0.tar.gz"}, {"browser_download_url", "file://" + tgz.string()}, {"digest", digest}, {"size", 1}}}}}}.dump();
    fs::remove_all(kHome / "cache");
    // the plain name of a release is Linux x86_64's archive (pb#415)
    return cli({"app", "install", "demo"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}});
  };
  const fs::path serve = kHome / "apps" / "demo" / "bin" / "serve";
  const auto none = install(nullptr);  // no digest, no SHA256SUMS
  CHECK(none.exit_code == 1);
  CHECK_THAT(none.stderr_text, ContainsSubstring("publishes no SHA-256 for demo-1.0.0.tar.gz"));
  const auto bad = install("sha256:" + std::string(64, '0'));
  CHECK(bad.exit_code == 1);
  CHECK_THAT(bad.stderr_text, ContainsSubstring("doesn't match the release's SHA-256"));
  CHECK_FALSE(fs::exists(serve));
  REQUIRE(install(good).ok());
  CHECK(fs::exists(serve));
  // labelled by where it came from, its repository (a `repo` with no scheme is GitHub's), whatever Paperboat installed
  // it (QA N16)
  const auto list = cli({"app", "list"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}});
  INFO(list.stdout_text << list.stderr_text);
  CHECK_THAT(list.stdout_text, ContainsSubstring("github.com/x/demo"));
  CHECK_THAT(list.stdout_text, !ContainsSubstring("before 0.6.0"));
  fs::remove_all(kHome);
}

// FROM in `app list` for an app of its releases, installed or not: its repository's address, from its `repo`, never
// made of its name; with no repo, a few words.
TEST_CASE("app list's FROM column is the address of an app's repository", "[cli]") {
  const fs::path data = kHome / "data", own = kHome / "apps" / "own";
  fs::remove_all(kHome);
  fs::create_directories(data);
  fs::create_directories(own / "bin");
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"https://github.com/lab/workbench\"\n[[apps]]\nname = \"bare\"\n";
  // installed from a release whose entry apps.toml no longer has: its own app.toml names no repository
  std::ofstream(own / "bin" / "serve") << "#!/bin/sh\n";
  std::ofstream(own / "app.toml") << "name = \"own\"\nlabel = \"Own\"\nlaunch = \"bin/serve\"\nport = 27231\n";
  std::ofstream(kHome / "apps" / "own.toml") << "version = \"1.0.0\"\n";
  const auto list = cli({"app", "list"}, data);
  INFO(list.stdout_text << list.stderr_text);
  REQUIRE(list.ok());
  const auto row = [&](const std::string& name) {
    const auto at = list.stdout_text.find("\n" + name + " ");
    return at == std::string::npos ? std::string() : list.stdout_text.substr(at + 1, list.stdout_text.find('\n', at + 1) - at - 1);
  };
  CHECK_THAT(row("demo"), Catch::Matchers::EndsWith(" github.com/lab/workbench"));
  CHECK_THAT(row("bare"), Catch::Matchers::EndsWith(" GitHub releases"));
  CHECK_THAT(row("own"), Catch::Matchers::EndsWith(" a GitHub release"));
  fs::remove_all(kHome);
}

// Release notes (#750): `app list` names the pages on GitHub of the releases a card may name, what is installed and each
// channel's newest; `about` this version's, from the releases kept, with no request.
TEST_CASE("app list and about name the pages of the releases on GitHub", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", releases = gh / "repos" / "x" / "demo" / "releases";
  const std::string nightly = "1.1.1-nightly.202612130215.g1a2b3c4", page = "https://github.com/x/demo/releases/tag/";
  fs::remove_all(kHome);
  fs::create_directories(data);
  fs::create_directories(releases.parent_path());
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\n";
  json all = json::array();
  for (const auto& [tag, version] : std::vector<std::pair<std::string, std::string>>{
           {"nightly", nightly}, {"v1.1.0", "1.1.0"}, {"v1.0.0", "1.0.0"}, {"v0.9.0", "0.9.0"}})
    all.push_back({{"tag_name", tag}, {"name", version}, {"html_url", page + tag}, {"assets", json::array()}});
  std::ofstream(releases) << all.dump();
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}};
  const auto pages = [&] {
    const auto r = cli({"app", "list", "--json", "--refresh"}, data, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text)[0]["release_pages"];
  };
  const json newest = {{"1.1.0", page + "v1.1.0"}, {nightly, page + "nightly"}};
  CHECK(pages() == newest);  // not installed: each channel's newest only
  fs::create_directories(kHome / "apps");
  const auto installed = [&](const std::string& version) { std::ofstream(kHome / "apps" / "demo.toml") << "version = \"" << version << "\"\n"; };
  installed("1.0.0");
  json both = newest;
  both["1.0.0"] = page + "v1.0.0";
  CHECK(pages() == both);
  installed("0.8.0");  // no release of that version is listed: no page
  CHECK(pages() == newest);
  installed("1.1.1-nightly.202612120215.g0000000");  // an older night's: the nightly's page is another build's
  CHECK(pages() == newest);

  const auto about = [&] {
    const auto r = cli({"about", "--json"});  // its GitHub is nowhere: what is kept is all it reads
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };
  CHECK(about()["release_page"] == nullptr);  // no list of Paperboat's kept
  const std::string mine = about()["paperboat"], own = "https://github.com/paperboatlab/paperboat/releases/tag/v" + mine;
  fs::create_directories(kHome / "cache" / "releases");
  std::ofstream(kHome / "cache" / "releases" / "paperboatlab_paperboat.json")
      << json{{{"tag_name", "v99.0.0"}, {"html_url", "newer"}}, {{"tag_name", "v" + mine}, {"html_url", own}}}.dump();
  CHECK(about()["release_page"] == own);
  fs::remove_all(kHome);
}

// pb#415: a release's archive is the one for this machine, `<app>-<version>-<os>-<cpu>.tar.gz`; the plain name of the
// releases before is Linux x86_64's only. A release with none for this machine is refused before any download.
TEST_CASE("app install from a release takes the archive for this machine, never another's", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", rel = kHome / "release";
  fs::remove_all(kHome);
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\n";
  // an archive whose bin/serve says which machine it was built for
  const auto archive = [&](const std::string& name, const std::string& built_for) -> json {
    const fs::path stage = kHome / "stage" / built_for, top = stage / "demo-1.0.0", tgz = rel / name;
    fs::create_directories(top / "bin");
    fs::create_directories(rel);
    std::ofstream(top / "bin" / "serve") << "#!/bin/sh\n# " << built_for << "\n";
    REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", stage.string(), "demo-1.0.0"}).ok());
    return {{"name", name}, {"browser_download_url", "file://" + tgz.string()}, {"digest", "sha256:" + paperboat::update::sha256_file(tgz)}, {"size", 1}};
  };
  const auto publish = [&](const json& assets) {
    fs::create_directories(gh / "repos" / "x" / "demo");
    std::ofstream(gh / "repos" / "x" / "demo" / "releases") << json{{{"tag_name", "v1.0.0"}, {"html_url", "u"}, {"assets", assets}}}.dump();
  };
  const fs::path serve = kHome / "apps" / "demo" / "bin" / "serve";
  const auto built_for = [&] {
    std::ifstream in(serve);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  };
  const auto install = [&](const std::string& platform) {
    fs::remove_all(kHome / "apps");
    fs::remove_all(kHome / "cache");
    const auto r = cli({"app", "install", "demo"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", platform}});
    UNSCOPED_INFO(platform << ": " << r.stdout_text << r.stderr_text);
    return r;
  };
  const json plain = archive("demo-1.0.0.tar.gz", "linux-x86_64"), linux_x86 = archive("demo-1.0.0-linux-x86_64.tar.gz", "linux-x86_64"),
             mac = archive("demo-1.0.0-darwin-arm64.tar.gz", "darwin-arm64");

  SECTION("a release of the plain name only: Linux x86_64 installs it; a Mac is refused, nothing unpacked") {
    publish(json::array({plain}));
    REQUIRE(install("linux-x86_64").ok());
    CHECK_THAT(built_for(), ContainsSubstring("linux-x86_64"));
    const auto r = install("darwin-arm64");
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring("demo 1.0.0 has no build for macOS on Apple silicon"));
    CHECK_FALSE(fs::exists(kHome / "apps" / "demo"));
    CHECK_FALSE(fs::exists(kHome / "apps" / "demo.toml"));
  }
  SECTION("a release per machine: each takes its own") {
    publish(json::array({linux_x86, mac}));
    REQUIRE(install("darwin-arm64").ok());
    CHECK_THAT(built_for(), ContainsSubstring("darwin-arm64"));
    REQUIRE(install("linux-x86_64").ok());
    CHECK_THAT(built_for(), ContainsSubstring("linux-x86_64"));
    const auto r = install("linux-arm64");
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring("demo 1.0.0 has no build for Linux on ARM"));
  }
  SECTION("this machine's archive before the plain name, when a release has both") {
    publish(json::array({plain, mac}));
    REQUIRE(install("darwin-arm64").ok());
    CHECK_THAT(built_for(), ContainsSubstring("darwin-arm64"));
  }
  fs::remove_all(kHome);
}

// #636, #637, #624: an app whose newest release has no archive for this machine isn't offered to install. The words
// come from the release list already kept (no request to GitHub); where none is kept, today's words stay.
TEST_CASE("an app whose newest release has no archive for this machine is not offered to install", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github";
  fs::remove_all(kHome);
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\ncommands = [\"demoword\"]\n";
  fs::create_directories(gh / "repos" / "x" / "demo");
  const auto publish = [&](const json& assets) {
    std::ofstream(gh / "repos" / "x" / "demo" / "releases") << json{{{"tag_name", "v1.0.0"}, {"html_url", "u"}, {"assets", assets}}}.dump();
  };
  const json linux_only = json::array({{{"name", "demo-1.0.0-linux-x86_64.tar.gz"}, {"browser_download_url", "file:///x"}, {"size", 1}}});
  const std::vector<std::pair<std::string, std::string>> mac{{"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}}, online{{"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}, {"PAPERBOAT_GITHUB_API", "file://" + gh.string()}};
  const std::string words_install = "no command 'demoword' · `paperboat app install demo` adds it", words_open = "demo is not installed · paperboat app install demo";

  SECTION("no list kept: today's words, and nothing is asked of GitHub") {
    publish(linux_only);
    CHECK_THAT(cli({"demoword"}, data, mac).stderr_text, ContainsSubstring(words_install));
    CHECK_THAT(cli({"app", "open", "demo"}, data, mac).stderr_text, ContainsSubstring(words_open));
    CHECK_FALSE(fs::exists(kHome / "cache" / "releases"));  // the open and the unknown word asked nothing, so kept nothing
  }
  SECTION("a kept list whose newest has no darwin-arm64 archive") {
    publish(linux_only);
    REQUIRE(cli({"app", "list"}, data, online).ok());  // keeps the list
    fs::remove_all(gh);                                 // GitHub is gone: what follows reads only what is kept
    const auto word = cli({"demoword"}, data, mac);
    CHECK(word.exit_code == 2);
    CHECK_THAT(word.stderr_text, ContainsSubstring("no command 'demoword' · demo adds it, and has no release for macOS on Apple silicon yet"));
    CHECK_THAT(word.stderr_text, !ContainsSubstring("app install"));
    const auto open = cli({"app", "open", "demo"}, data, mac);
    CHECK(open.exit_code == 2);
    CHECK_THAT(open.stderr_text, ContainsSubstring("demo is not installed · demo has no release for macOS on Apple silicon yet"));
    CHECK_THAT(open.stderr_text, !ContainsSubstring("app install"));
    // the same list on a machine it has an archive for: the install is offered as before
    CHECK_THAT(cli({"demoword"}, data, {{"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}}).stderr_text, ContainsSubstring(words_install));
    CHECK_THAT(cli({"app", "open", "demo"}, data, {{"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}}).stderr_text, ContainsSubstring(words_open));
  }
  SECTION("app list marks it, and names the versions with no build for the Launcher") {
    publish(linux_only);
    const auto table = cli({"app", "list"}, data, online);
    CHECK_THAT(table.stdout_text, ContainsSubstring("no build"));
    CHECK_THAT(table.stdout_text, ContainsSubstring("demo has no release for macOS on Apple silicon yet"));
    const auto j = json::parse(cli({"app", "list", "--json"}, data, online).stdout_text);
    REQUIRE(j.size() == 1);
    CHECK(j[0]["no_build"] == json::array({"1.0.0"}));
    CHECK(j[0]["platform"] == "darwin-arm64");
    CHECK(j[0]["platform_name"] == "macOS on Apple silicon");
    CHECK(j[0]["available"] == "1.0.0");  // what the Launcher's card holds against no_build: no Install, no Update
    const auto here = json::parse(cli({"app", "list", "--json"}, data, {{"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}, {"PAPERBOAT_GITHUB_API", "file://" + gh.string()}}).stdout_text);
    CHECK(here[0]["no_build"] == json::array());  // linux-x86_64 has its archive
    publish(json::array({{{"name", "demo-1.0.0-darwin-arm64.tar.gz"}, {"browser_download_url", "file:///x"}, {"size", 1}}}));
    const auto built = json::parse(cli({"app", "list", "--json", "--refresh"}, data, online).stdout_text);
    CHECK(built[0]["no_build"] == json::array());
    CHECK_THAT(cli({"app", "list"}, data, online).stdout_text, ContainsSubstring("available"));
  }
  fs::remove_all(kHome);
}

// QA of 0.6.0, NB6: a word an app adds says to install it only while that app isn't installed; installed, it is a
// group word like paperboat's own (#642).
TEST_CASE("a word of an installed app's commands is no install hint", "[cli]") {
  const fs::path data = kHome / "data", app = kHome / "apps" / "demo";
  fs::remove_all(kHome);
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\ncommands = [\"widget\"]\n";
  auto r = cli({"widget"}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat app install demo` adds it"));  // not installed: as before
  r = cli({"widget", "nonsense"}, data);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat app install demo` adds it"));

  fs::create_directories(app / "bin");
  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"1.0.0\"\nfrom = \"\"\n";
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n[[command]]\nid = \"demo.widget-list\"\nname = \"widget list\"\ndesc = \"List widgets\"\ngroup = \"Widgets\"\n"
                                          "[[command]]\nid = \"demo.widget-open\"\nname = \"widget open\"\nargs = \"<widget>\"\ndesc = \"Open a widget\"\ngroup = \"Widgets\"\n";
  std::ofstream(app / "bin" / "demo") << "#!/bin/sh\necho \"demo got: $*\"\n";
  fs::permissions(app / "bin" / "demo", fs::perms::owner_all);
  r = cli({"widget"}, data);  // the commands that follow it
  INFO(r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("widget list"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("widget open <widget>"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("install"));
  r = cli({"widget", "nonsense"}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no command 'widget nonsense' · widget has list, open"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("install"));
  fs::remove_all(kHome);
}

// #624: a newer release with no archive for this computer is not the one offered: app list, app install and app update take the
// newest release that has a build here, and a refusal says there is no build for this computer in its words. #625 A3: an
// installed app newer than the channel's newest (a nightly) isn't replaced by it unasked. A2: a failed download leaves no
// file of its own in <home>/apps.
TEST_CASE("the newest release with a build for this computer is the one offered, installed and updated to; a download that fails leaves nothing", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", rel = kHome / "release";
  fs::remove_all(kHome);
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\n";
  const auto archive = [&](const std::string& version, const std::string& platform) {
    const fs::path top = rel / ("demo-" + version), tgz = rel / ("demo-" + version + "-" + platform + ".tar.gz");
    fs::create_directories(top / "bin");
    std::ofstream(top / "bin" / "serve") << "#!/bin/sh\n";
    REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", rel.string(), "demo-" + version}).ok());
    return json{{"name", tgz.filename().string()}, {"browser_download_url", "file://" + tgz.string()}, {"digest", "sha256:" + paperboat::update::sha256_file(tgz)}, {"size", 1}};
  };
  const auto publish = [&](const json& releases) {
    fs::create_directories(gh / "repos" / "x" / "demo");
    std::ofstream(gh / "repos" / "x" / "demo" / "releases") << releases.dump();
  };
  const std::vector<std::pair<std::string, std::string>> mac{{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}};
  const auto release = [](const std::string& version, const json& assets) { return json{{"tag_name", "v" + version}, {"name", version}, {"html_url", "u/" + version}, {"assets", assets}}; };
  // 1.1.0 is built for Linux only; 1.0.0 for both
  publish(json::array({release("1.1.0", json::array({archive("1.1.0", "linux-x86_64")})), release("1.0.0", json::array({archive("1.0.0", "linux-x86_64"), archive("1.0.0", "darwin-arm64")}))}));

  const auto j = json::parse(cli({"app", "list", "--json"}, data, mac).stdout_text);
  CHECK(j[0]["available"] == "1.0.0");  // not 1.1.0, which has nothing for this Mac
  CHECK(j[0]["newest"]["release"] == "1.0.0");
  CHECK(j[0]["no_build"] == json::array({"1.1.0"}));
  auto r = cli({"app", "install", "demo"}, data, mac);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("installed demo 1.0.0"));
  r = cli({"app", "update", "demo"}, data, mac);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("demo 1.0.0"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("nothing newer"));  // 1.1.0 has no build here: no update
  CHECK(json::parse(cli({"app", "list", "--json"}, data, mac).stdout_text)[0]["available"] == "1.0.0");
  // a release that has a build for no system this computer is: said in words, not as a file's name
  fs::remove_all(kHome / "apps");
  fs::remove_all(kHome / "cache");
  publish(json::array({release("1.1.0", json::array({archive("1.1.0", "linux-x86_64")}))}));
  r = cli({"app", "install", "demo"}, data, mac);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demo 1.1.0 has no build for macOS on Apple silicon"));

  // an installed nightly, newer than every release: install says so and keeps it; naming the version replaces it
  fs::remove_all(kHome / "apps");
  fs::remove_all(kHome / "cache");
  publish(json::array({release("1.0.0", json::array({archive("1.0.0", "darwin-arm64")}))}));
  fs::create_directories(kHome / "apps" / "demo" / "bin");
  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"1.1.1-nightly.202612130215.g1a2b3c4\"\n";
  r = cli({"app", "install", "demo"}, data, mac);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demo 1.1.1-nightly.202612130215.g1a2b3c4 is installed, newer than 1.0.0"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat app install demo@1.0.0"));
  CHECK_THAT(json::parse(cli({"app", "list", "--json"}, data, mac).stdout_text)[0]["installed"]["version"].get<std::string>(), ContainsSubstring("nightly"));
  r = cli({"app", "install", "demo@1.0.0"}, data, mac);
  CHECK(r.ok());
  CHECK(json::parse(cli({"app", "list", "--json"}, data, mac).stdout_text)[0]["installed"]["version"] == "1.0.0");

  // a download that fails, here a file that is not there: nothing of its own is left in <home>/apps
  fs::remove_all(kHome / "apps");
  fs::remove_all(kHome / "cache");
  publish(json::array({release("1.0.0", json::array({json{{"name", "demo-1.0.0-darwin-arm64.tar.gz"}, {"browser_download_url", "file://" + (rel / "nowhere.tar.gz").string()}, {"digest", "sha256:" + std::string(64, '0')}, {"size", 1}}}))}));
  r = cli({"app", "install", "demo"}, data, mac);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("download"));
  std::vector<std::string> left;
  for (const auto& f : fs::directory_iterator(kHome / "apps")) left.push_back(f.path().filename().string());
  CHECK(left == std::vector<std::string>{});
  fs::remove_all(kHome);
}

// #642: a word that starts commands lists them, alone or with --help; a word nothing starts is still no command.
TEST_CASE("a group word alone, or with --help, lists the group's commands", "[cli]") {
  for (const auto& args : std::vector<std::vector<std::string>>{{"package"}, {"package", "--help"}}) {
    const auto r = cli(args);
    INFO(r.stdout_text << r.stderr_text);
    CHECK(r.ok());
    CHECK_THAT(r.stdout_text, ContainsSubstring("package list"));
    CHECK_THAT(r.stdout_text, ContainsSubstring("package add"));
    CHECK_THAT(r.stdout_text, !ContainsSubstring("app open"));
    CHECK(r.stderr_text.empty());
  }
  const auto j = json::parse(cli({"app", "--json"}).stdout_text);
  CHECK(j.size() > 3);
  for (const auto& c : j) CHECK(c["name"].get<std::string>().starts_with("app "));
  CHECK(cli({"nonsense", "--help"}).exit_code == 2);
}

// #635: Articula installs and opens on a Mac, but omc can't run there: it says so, and why, once at each. Only when
// nothing here can run it: a Mac's podman runs omc since paperboat#1, and so does OpenModelica's Mac pre-release with its
// omc on PATH; then nothing is said, and its install pulls it as any other.
TEST_CASE("an app whose runtime can't run on this system says it can't check or simulate", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", rel = kHome / "release", tgz = rel / "demo-1.0.0-darwin-arm64.tar.gz";
  fs::remove_all(kHome);
  fs::create_directories(data);
  fs::create_directories(rel / "demo-1.0.0" / "bin");
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\nruntimes = [\"omc@1.27\"]\n";
  std::ofstream(rel / "demo-1.0.0" / "bin" / "serve") << "#!/bin/sh\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  fs::permissions(rel / "demo-1.0.0" / "bin" / "serve", fs::perms::owner_all);
  fs::create_directories(kHome / "folder");
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", rel.string(), "demo-1.0.0"}).ok());
  fs::create_directories(gh / "repos" / "x" / "demo");
  std::ofstream(gh / "repos" / "x" / "demo" / "releases") << json{{{"tag_name", "v1.0.0"}, {"html_url", "u"}, {"assets", {{{"name", "demo-1.0.0-darwin-arm64.tar.gz"}, {"browser_download_url", "file://" + tgz.string()}, {"digest", "sha256:" + paperboat::update::sha256_file(tgz)}, {"size", 1}}}}}}.dump();
  const std::string said = "Demo opens here, but can't check or simulate yet, as OpenModelica has no Mac release to install: install podman (podman.io), or OpenModelica's Mac pre-release";
  // natively only (no engine of the runner's), and no omc on the runner's PATH
  const std::string path = std::getenv("PATH") ? std::getenv("PATH") : "/usr/bin:/bin";
  const auto install = cli({"app", "install", "demo"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}, {"PAPERBOAT_BACKENDS", "native"}, {"PATH", path}});
  INFO(install.stdout_text << install.stderr_text);
  REQUIRE(install.ok());
  CHECK_THAT(install.stderr_text, ContainsSubstring(said));
  CHECK_THAT(install.stderr_text, !ContainsSubstring("it is pulled when first used"));
  const auto open = cli({"app", "open", "demo", (kHome / "folder").string(), "--no-open", "--json"}, data, {{"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}, {"PATH", path}});
  INFO(open.stdout_text << open.stderr_text);
  REQUIRE(open.ok());
  CHECK_THAT(open.stderr_text, ContainsSubstring(said));
  CHECK(cli({"session", "stop", json::parse(open.stdout_text)["id"].get<std::string>()}, data).ok());
  CHECK(cli({"daemon", "stop"}, data).ok());
  // no paperboatd to ask (its folder can't be made): the manifest's word is said, and the install ends well
  std::ofstream(kHome / "not-a-folder") << "";
  const auto no_daemon = cli({"app", "install", "demo"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}, {"PATH", path}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "not-a-folder" / "run").string()}});
  INFO(no_daemon.stdout_text << no_daemon.stderr_text);
  CHECK(no_daemon.ok());
  CHECK_THAT(no_daemon.stderr_text, ContainsSubstring(said));
  // an omc on PATH (the pre-release's, linked): a paperboatd started with it runs omc natively, and nothing is said
  fs::create_directories(kHome / "omc-bin");
  std::ofstream(kHome / "omc-bin" / "omc") << "#!/bin/sh\nexit 0\n";
  fs::permissions(kHome / "omc-bin" / "omc", fs::perms::owner_all);
  const std::string with_omc = (kHome / "omc-bin").string() + ":" + path;
  const auto again = cli({"app", "open", "demo", (kHome / "folder").string(), "--no-open", "--json"}, data, {{"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}, {"PAPERBOAT_BACKENDS", "native"}, {"PATH", with_omc}});
  INFO(again.stdout_text << again.stderr_text);
  REQUIRE(again.ok());
  CHECK_THAT(again.stderr_text, !ContainsSubstring("can't check or simulate"));
  CHECK(cli({"session", "stop", json::parse(again.stdout_text)["id"].get<std::string>()}, data).ok());
  CHECK(cli({"daemon", "stop"}, data).ok());
#ifdef __APPLE__
  // podman here with no machine yet (a Mac's: its info fails, its machine list is empty): what to run, not the
  // manifest's "install podman"
  fs::create_directories(kHome / "podman-bin");
  std::ofstream(kHome / "podman-bin" / "podman") << "#!/bin/sh\ncase \"$*\" in\n  'machine list --format json') echo '[]' ;;\n"
                                                    "  *) echo 'Error: unable to connect to Podman socket' >&2; exit 125 ;;\nesac\n";
  fs::permissions(kHome / "podman-bin" / "podman", fs::perms::owner_all);
  const auto no_machine = cli({"app", "open", "demo", (kHome / "folder").string(), "--no-open", "--json"}, data, {{"PAPERBOAT_TEST_PLATFORM", "darwin-arm64"}, {"PAPERBOAT_BACKENDS", "podman,native"}, {"PATH", (kHome / "podman-bin").string() + ":" + path}});
  INFO(no_machine.stdout_text << no_machine.stderr_text);
  REQUIRE(no_machine.ok());
  CHECK_THAT(no_machine.stderr_text, ContainsSubstring("Demo opens here, but can't check or simulate yet, as podman has no machine yet: run `paperboat runtime machine init`"));
  CHECK_THAT(no_machine.stderr_text, !ContainsSubstring("install podman"));
  CHECK(cli({"session", "stop", json::parse(no_machine.stdout_text)["id"].get<std::string>()}, data).ok());
  CHECK(cli({"daemon", "stop"}, data).ok());
#endif
  fs::remove_all(kHome);
}

// The update channels (the owner, 2026-12-13; hub note "Launcher self-update"), on an app's GitHub releases: the owner's
// example, demo installed at release K (1.0.0), its newest release J (1.1.0), its newest beta K beta (1.0.0-beta.2)
// and last night's nightly of main I. app list says each channel's newest (beta: of beta and release; dev: of all
// three, the owner after QA) and what the channel offers; app update installs it, and beta never takes the nightly,
// though both are pre-releases.
TEST_CASE("app list and app update follow the selected channel; a nightly is never a beta", "[cli]") {
  const fs::path data = kHome / "data", gh = kHome / "github", rel = kHome / "release";
  const std::string I = "1.1.1-nightly.202612130215.g1a2b3c4";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nrepo = \"x/demo\"\nlaunch = \"bin/serve\"\nport = 27220\n";
  json releases = json::array();
  for (const auto& [tag, version, pre] : std::vector<std::tuple<std::string, std::string, bool>>{
           {"nightly", I, true}, {"v1.1.0", "1.1.0", false}, {"v1.0.0", "1.0.0", false}, {"v1.0.0-beta.2", "1.0.0-beta.2", true}}) {
    const fs::path top = rel / ("demo-" + version), tgz = rel / ("demo-" + version + ".tar.gz");
    fs::create_directories(top / "bin");
    std::ofstream(top / "bin" / "serve") << "#!/bin/sh\n";
    std::ofstream(top / "VERSION") << version << "\n";
    REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", rel.string(), "demo-" + version}).ok());
    releases.push_back({{"tag_name", tag}, {"name", version}, {"prerelease", pre}, {"html_url", "u/" + tag}, {"assets", {{{"name", tgz.filename().string()}, {"browser_download_url", "file://" + tgz.string()}, {"digest", "sha256:" + paperboat::update::sha256_file(tgz)}, {"size", 1}}}}});
  }
  fs::create_directories(gh / "repos" / "x" / "demo");
  std::ofstream(gh / "repos" / "x" / "demo" / "releases") << releases.dump();
  // the plain name of a release is Linux x86_64's archive (pb#415)
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}};
  // installed at K
  const auto at_k = [&] {
    fs::remove_all(kHome / "apps");
    fs::create_directories(kHome / "apps" / "demo" / "bin");
    std::ofstream(kHome / "apps" / "demo.toml") << "version = \"1.0.0\"\n";
  };
  const auto listed = [&] {
    const auto r = cli({"app", "list", "--json"}, data, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text)[0];
  };
  const auto update = [&] {
    const auto r = cli({"app", "update", "demo", "--json"}, data, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };
  at_k();
  CHECK(listed()["newest"] == json{{"release", "1.1.0"}, {"beta", "1.1.0"}, {"dev", I}});

  // release: J
  REQUIRE(cli({"channel", "release"}).ok());
  CHECK(listed()["available"] == "1.1.0");
  CHECK(update()["installed"]["version"] == "1.1.0");

  // beta: J too, the newest of beta and release (K beta is older than K); never the nightly
  at_k();
  REQUIRE(cli({"channel", "beta"}).ok());
  CHECK(listed()["available"] == "1.1.0");
  const json beta = update();
  CHECK(beta["updated"] == true);
  CHECK(beta["installed"]["version"] == "1.1.0");
  {
    const auto r = cli({"app", "update", "demo"}, data, env);
    CHECK_THAT(r.stdout_text, ContainsSubstring("demo 1.1.0: nothing newer on beta"));
  }

  // dev: the nightly, I
  REQUIRE(cli({"channel", "dev"}).ok());
  CHECK(listed()["available"] == I);
  const json dev = update();
  CHECK(dev["updated"] == true);
  CHECK(dev["installed"]["version"] == I);
  std::string v;
  std::getline(std::ifstream(kHome / "apps" / "demo" / "VERSION"), v);
  CHECK(v == I);
  CHECK(update()["updated"] == false);  // the newest already
  // back on release and beta, nothing older is offered in place of the nightly
  for (const char* ch : {"release", "beta"}) {
    REQUIRE(cli({"channel", ch}).ok());
    const auto r = cli({"app", "update", "demo"}, data, env);
    CHECK_THAT(r.stdout_text, ContainsSubstring("demo " + I + ": nothing newer on " + ch));
  }

  // a year-old beta: an app whose last beta is far older than its newest release installs that release on beta, and
  // one installed at that old beta updates to it (P1 of the QA: julix at 0.1.0-beta.18, its newest release 0.4.1)
  fs::remove_all(kHome / "apps");
  json old = releases[3];
  old["tag_name"] = "v0.1.0-beta.18";
  old["name"] = "0.1.0-beta.18";
  std::ofstream(gh / "repos" / "x" / "demo" / "releases") << json{releases[1], releases[2], old}.dump();
  fs::remove_all(kHome / "cache");
  REQUIRE(cli({"channel", "beta"}).ok());
  CHECK(listed()["available"] == "1.1.0");
  CHECK(listed()["newest"] == json{{"release", "1.1.0"}, {"beta", "1.1.0"}, {"dev", "1.1.0"}});
  const auto inst = cli({"app", "install", "demo", "--json"}, data, env);
  INFO(inst.stdout_text << inst.stderr_text);
  REQUIRE(inst.ok());
  CHECK(json::parse(inst.stdout_text)["installed"]["version"] == "1.1.0");
  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"0.1.0-beta.18\"\n";
  CHECK(update()["installed"]["version"] == "1.1.0");
  fs::remove_all(kHome);
}

// Paperboat itself on each channel: release and beta as the apps (a nightly isn't a beta); dev has no nightly, and
// names main's newest commit, which the Launcher opens on GitHub: never installable, and refused by --install.
TEST_CASE("update --check follows the selected channel; on dev it names main's newest commit", "[cli]") {
  const fs::path gh = kHome / "github", repo = gh / "repos" / "paperboatlab" / "paperboat";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  put(repo / "releases", json{{{"tag_name", "nightly"}, {"name", "99.0.1-nightly.202612130215.gabcdef0"}, {"prerelease", true}, {"html_url", "n"}},
                              {{"tag_name", "v99.0.0-beta.1"}, {"prerelease", true}, {"html_url", "b"}},
                              {{"tag_name", "v98.0.0"}, {"html_url", "r"}}}
                             .dump());
  const std::string sha = "0123456789abcdef0123456789abcdef01234567";
  put(repo / "commits" / "main", json{{"sha", sha}, {"html_url", "https://github.com/paperboatlab/paperboat/commit/" + sha}, {"commit", {{"committer", {{"date", "2026-12-13T02:15:00Z"}}}}}}.dump());
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}};
  const auto check = [&](const std::string& ch) {
    REQUIRE(cli({"channel", ch}).ok());
    const auto r = cli({"update", "--check", "--json"}, {}, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };
  const json release = check("release");
  CHECK(release["newest"]["version"] == "98.0.0");
  CHECK(release["update"] == true);
  CHECK(release["channels"] == json{{"release", "98.0.0"}, {"beta", "99.0.0-beta.1"}, {"dev", "99.0.1-nightly.202612130215.gabcdef0"}});
  CHECK(release["channels"]["beta"] == "99.0.0-beta.1");  // beta's pick: the newest of beta and release
  const json beta = check("beta");
  CHECK(beta["newest"]["version"] == "99.0.0-beta.1");
  CHECK(beta["update"] == true);
  const json dev = check("dev");
  // this test's paperboat is built from a checkout, so it knows its commit: main's isn't it
  REQUIRE_FALSE(dev["commit"].get<std::string>().empty());
  CHECK(dev["update"] == true);
  CHECK(dev["newest"]["commit"] == sha);
  CHECK(dev["newest"]["url"] == "https://github.com/paperboatlab/paperboat/commit/" + sha);
  CHECK(dev["newest"]["version"] == "main 0123456");
  CHECK_FALSE(dev.contains("installable"));
  const auto refused = cli({"update", "--install", "--yes"}, {}, env);
  CHECK(refused.exit_code == 2);
  CHECK_THAT(refused.stderr_text, !ContainsSubstring("update your checkout"));
  // GitHub out of reach: kept or not, no answer is no "up to date": it says it couldn't check, and when it tries again; words, not
  // curl's (P7 of the QA, #623)
  fs::remove(repo / "commits" / "main");
  const auto kept = cli({"update", "--check", "--json"}, {}, env);
  CHECK(kept.exit_code == 1);
  CHECK(json::parse(kept.stdout_text)["msg"] == "paperboat.msg.update-check-offline");
  fs::remove_all(kHome / "cache");
  const auto offline = cli({"update", "--check"}, {}, env);
  CHECK(offline.exit_code != 0);
  CHECK_THAT(offline.stderr_text, ContainsSubstring("could not check for updates: GitHub is out of reach · tries again at "));
  CHECK_THAT(offline.stderr_text, !ContainsSubstring("curl"));
  fs::remove_all(kHome);
}

// A name is never a path (pb#177): `app uninstall ../config` removed <home>/config.toml, as if it were an app's marker.
TEST_CASE("app uninstall and session logs take names, never paths", "[cli]") {
  fs::create_directories(kHome / "apps");
  std::ofstream(kHome / "config.toml") << "channel = \"beta\"\n";
  const auto r = cli({"app", "uninstall", "../config"});
  CHECK(r.exit_code == 2);
  CHECK(fs::exists(kHome / "config.toml"));
  fs::create_directories(kHome / "run" / "sessions");
  std::ofstream(kHome / "secret.log") << "not a session's\n";
  const auto l = cli({"session", "logs", "../../secret", "--json"});
  CHECK(l.exit_code == 2);
  CHECK_THAT(l.stdout_text, !ContainsSubstring("not a session's"));
  fs::remove_all(kHome);
}

TEST_CASE("launcher: the Launcher on a page and a runtime (an app's Manage runtimes…)", "[cli]") {
  const fs::path stand_in = kHome / "launcher", seen = kHome / "launcher-page-args";
  fs::create_directories(kHome);
  std::ofstream(stand_in) << "#!/bin/sh\necho \"$*\" > " << seen.string() << "\n";
  fs::permissions(stand_in, fs::perms::owner_all);
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_LAUNCHER", stand_in.string()}};
  REQUIRE(cli({"launcher", "--page", "runtimes", "--runtime", "julia"}, {}, env).ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::string args;
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--page runtimes --runtime julia");
  CHECK(cli({"launcher", "--page", "nowhere"}, {}, env).exit_code == 2);
  CHECK(cli({"launcher"}, {}, {{"PAPERBOAT_LAUNCHER", "browser"}}).exit_code == 2);  // no Launcher, no page to open
  fs::remove_all(kHome);
}

#ifdef __APPLE__
// The dmg puts the Launcher in /Applications, or the user drags it into ~/Applications: neither is on PATH, and a
// terminal's `launcher` or `app open` found no Launcher and opened the browser (Mac QA, 2026-12-15).
TEST_CASE("launcher: on a Mac, the Launcher installed as an app is found", "[cli]") {
  if (fs::exists("/Applications/paperboat-launcher.app")) SKIP("a Launcher is installed in /Applications: it would be the one found");
  const fs::path app = kHome / "Applications" / "paperboat-launcher.app" / "Contents" / "MacOS";
  const fs::path stand_in = app / "paperboat-launcher", seen = kHome / "launcher-app-args";
  fs::create_directories(app);
  std::ofstream(stand_in) << "#!/bin/sh\necho \"$*\" > " << seen.string() << "\n";
  fs::permissions(stand_in, fs::perms::owner_all);
  // no PAPERBOAT_LAUNCHER and no paperboat-launcher on PATH: only the app
  const auto r = cli({"launcher", "--page", "runtimes"}, {}, {{"PAPERBOAT_LAUNCHER", ""}, {"HOME", kHome.string()}, {"PATH", "/usr/bin:/bin"}});
  CHECK(r.ok());
  for (int i = 0; i < 50 && !(fs::exists(seen) && fs::file_size(seen) > 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::string args;
  std::getline(std::ifstream(seen), args);
  CHECK(args == "--page runtimes");
  fs::remove_all(kHome);
}
#endif

#ifndef _WIN32
// With no XDG_RUNTIME_DIR the runtime dir is <tmp>/paperboat-<uid>, in a folder every user writes: it is made and kept
// closed to others, and one that is not ours (another user's, or a link to elsewhere) is refused, never used (pb#176).
TEST_CASE("the runtime dir in the temporary folder is this user's alone, or refused", "[cli]") {
  const fs::path tmp = kHome / "tmp", dir = tmp / ("paperboat-" + std::to_string(::getuid()));
  fs::create_directories(tmp);
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_RUNTIME_DIR", ""}, {"XDG_RUNTIME_DIR", ""}, {"TMPDIR", tmp.string()}};
  CHECK(cli({"session", "list", "--json"}, {}, env).ok());
  CHECK((fs::status(dir).permissions() & fs::perms::all) == fs::perms::owner_all);
  fs::permissions(dir, fs::perms::all);  // an older paperboat's was 0755
  CHECK(cli({"session", "list", "--json"}, {}, env).ok());
  CHECK((fs::status(dir).permissions() & fs::perms::all) == fs::perms::owner_all);
  fs::remove_all(dir);
  fs::create_directories(tmp / "elsewhere");
  fs::permissions(tmp / "elsewhere", fs::perms::owner_all, fs::perm_options::replace);
  fs::create_directory_symlink(tmp / "elsewhere", dir);
  const auto link = cli({"session", "list"}, {}, env);
  CHECK(link.exit_code == 1);
  CHECK_THAT(link.stderr_text, ContainsSubstring("is not a folder of this user's"));
  CHECK(cli({"help"}, {}, env).ok());  // a command that needs no runtime dir still runs
  const auto about = cli({"about"}, {}, env);  // asks paperboatd only if it can: says why it can't
  CHECK(about.ok());
  CHECK_THAT(about.stdout_text, ContainsSubstring("paperboatd can't run here:") && ContainsSubstring("is not a folder of this user's"));
  fs::remove_all(kHome);
}
#endif

// paperboat-examples of the test's own: a ready example, a pending one, a hub; its apps from a registry of the test's own.
TEST_CASE("examples: listed by app, opened where they are, copied when asked", "[cli]") {
  const fs::path data = kHome / "data", repo = kHome / "examples-src", checkout = kHome / "app-src";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  put(repo / "golden.py", "");
  put(repo / "simplicial" / "09-synth-cpp" / "example.toml", "kind = \"simplicial\"\napp = \"simplicial\"\nname = \"09 Synth\"\ndescription = \"Six voices\"\n");
  put(repo / "simplicial" / "09-synth-cpp" / "src" / "synth.cpp", "int main() {}\n");
  put(repo / "simplicial" / "09-synth-cpp" / "build" / "CMakeCache.txt", "left by a build\n");
  put(repo / "simplicial" / "01-thermostat" / "example.toml", "kind = \"simplicial\"\napp = \"simplicial\"\nname = \"01 Thermostat\"\ndescription = \"d\"\npending = \"ex#44\"\n");
  put(repo / "hubs" / "lab" / "example.toml", "kind = \"hub\"\napp = \"malachite\"\nname = \"Lab\"\ndescription = \"A study across the apps\"\n");
  put(repo / "hubs" / "lab" / "notes" / "index.md", "# Lab\n");
  put(repo / "legacy" / "README.md", "old\n");
  put(data / "apps.toml", "[[apps]]\nname = \"malachite\"\nlaunch = \"bin/serve\"\nport = 27220\nuses = [\"julia-package\", \"example\"]\n[[apps]]\nname = \"simplicial\"\nlaunch = \"bin/serve\"\nport = 27221\n");
  // the server notes what it was told: PAPERBOAT_EXAMPLE, by its port; and who it is and the kinds it uses (pb#258)
  put(checkout / "bin" / "serve", "#!/bin/sh\nprintf %s \"$PAPERBOAT_EXAMPLE\" > " + (kHome / "told-").string() + "$3\n" +
                                      "printf %s \"$PAPERBOAT_FROM $PAPERBOAT_USES\" > " + (kHome / "env-").string() + "$3\n" +
                                      "printf %s \"$PAPERBOAT_ACTIVE_HUB\" > " + (kHome / "hub-").string() + "$3\n" +
                                      "printf %s \"$PAPERBOAT_BIN|${PATH%%:*}\" > " + (kHome / "bin-").string() + "$3\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n");
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  const auto told = [](const json& session) {
    std::ifstream in(kHome / ("told-" + std::to_string(session["port"].get<int>())));
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const std::pair<std::string, std::string> dir{"PAPERBOAT_EXAMPLES_DIR", repo.string()};
  auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data, {dir}); };

  const auto all = json::parse(run({"example", "list", "--json"}).stdout_text);
  REQUIRE(all.size() == 2);  // the pending one is left out
  CHECK(all[0] == json{{"id", "hubs/lab"}, {"app", "malachite"}, {"kind", "hub"}, {"name", "Lab"}, {"description", "A study across the apps"}, {"path", (repo / "hubs" / "lab").string()}, {"root", repo.string()}, {"source", "examples"}, {"package", nullptr}, {"version", nullptr}});  // root: where examples are; source: paperboat-examples (pb#296)
  CHECK(all[1]["id"] == "simplicial/09-synth-cpp");
  const auto sx = json::parse(run({"examples", "--app", "simplicial", "--json"}).stdout_text);
  REQUIRE(sx.size() == 1);
  CHECK(sx[0]["name"] == "09 Synth");
  CHECK(json::parse(run({"example", "list", "--app", "julix", "--json"}).stdout_text).empty());
  CHECK(run({"example", "open", "nope/nothing"}).exit_code == 2);

  // its app not installed: said which to install
  CHECK_THAT(run({"example", "open", "simplicial/09-synth-cpp"}).stderr_text, ContainsSubstring("paperboat app install simplicial"));
  REQUIRE(run({"app", "install", "malachite", "--from", checkout.string()}).ok());
  const fs::path lab = repo / "hubs" / "lab", mine = kHome / "my hubs";
  // the folder opened by `app open` (another app's morph into Malachite on the example): still the example, told so,
  // never a plain folder Malachite offers to make a hub of (QA of Morph mode, X3)
  const auto plain = json::parse(cli({"app", "open", "malachite", lab.string(), "--no-open", "--json"}, data, {dir, {"PAPERBOAT_ACTIVE_HUB", (kHome / "gone").string()}}).stdout_text);
  CHECK(plain["example"] == "hubs/lab");
  // the hub the Launcher ran this command for isn't the server's: moved or changed later, it would fail the server's own commands
  const fs::path its_hub = kHome / ("hub-" + std::to_string(plain["port"].get<int>()));
  REQUIRE(fs::exists(its_hub));
  CHECK(fs::file_size(its_hub) == 0);
  CHECK(told(plain) == "hubs/lab");
  // a folder in the examples that is none (no example.toml) is a plain folder
  CHECK(json::parse(run({"app", "open", "malachite", (repo / "legacy").string(), "--no-open", "--json"}).stdout_text)["example"] == "");
  {
    std::ifstream in(kHome / ("env-" + std::to_string(plain["port"].get<int>())));
    CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == "malachite example,julia-package");  // its package changes are from it
  }
  {  // the CLI that started it, never another one on PATH: a checkout's build beside an installed paperboat (QA of 0.7.0, P3)
    std::ifstream in(kHome / ("bin-" + std::to_string(plain["port"].get<int>())));
    const std::string here = fs::canonical(PAPERBOAT_BIN_DIR).string();
    CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == here + "/paperboat|" + here);
  }
  const auto o = run({"example", "open", "hubs/lab", "--no-open"});
  REQUIRE(o.ok());
  CHECK(o.stdout_text == lab.string() + "\n");  // a hub opens in Malachite, where it is: nothing copied
  CHECK_FALSE(fs::exists(kHome / "examples"));
  fs::create_directories(mine);
  CHECK(run({"example", "open", "hubs/lab", "--no-open", "--to", (kHome / "nowhere").string()}).exit_code == 2);
  const auto j = json::parse(run({"example", "open", "hubs/lab", "--no-open", "--to", mine.string(), "--json"}).stdout_text);
  CHECK(j["session"]["project"] == lab.string());  // the session it has
  CHECK(j["session"]["app"] == "malachite");
  CHECK(j["session"]["example"] == "hubs/lab");  // opened as the example, and its server was told so
  CHECK(j["session"]["port"] == plain["port"]);  // the same session: `app open` opened it as the example
  CHECK(told(j["session"]) == "hubs/lab");
  CHECK(j["root"] == repo.string());
  // and `app open` on it finds that session again
  CHECK(json::parse(run({"app", "open", "malachite", lab.string(), "--no-open", "--json"}).stdout_text)["port"] == plain["port"]);
  // a restart keeps it an example
  const std::string ex_id = j["session"]["id"];
  const auto re = json::parse(run({"session", "restart", ex_id, "--json"}).stdout_text);
  CHECK(re["example"] == "hubs/lab");
  CHECK(told(re) == "hubs/lab");
  // the page is told it is an example, its name, and where its Copy goes
  CHECK(j["url"] == j["session"]["url"].get<std::string>() + "?example=hubs/lab&name=Lab&to=" + (kHome / "my%20hubs").string());

  // copied into a folder of the user's, without what a build left; never over a folder there
  const auto c = run({"example", "copy", "simplicial/09-synth-cpp", "--to", mine.string()});
  REQUIRE(c.ok());
  CHECK(c.stdout_text == (mine / "09-synth-cpp").string() + "\n");
  CHECK(fs::exists(mine / "09-synth-cpp" / "src" / "synth.cpp"));
  CHECK_FALSE(fs::exists(mine / "09-synth-cpp" / "build"));
  CHECK(fs::exists(repo / "simplicial" / "09-synth-cpp" / "build"));  // the original as it was
  CHECK_THAT(run({"example", "copy", "simplicial/09-synth-cpp", "--to", mine.string()}).stderr_text, ContainsSubstring("is there already"));
  CHECK(run({"example", "copy", "simplicial/09-synth-cpp"}).exit_code == 2);  // no --to
  const auto co = json::parse(run({"example", "copy", "hubs/lab", "--to", mine.string(), "--open", "--no-open", "--json"}).stdout_text);
  CHECK(co["path"] == (mine / "lab").string());
  CHECK(co["session"]["project"] == (mine / "lab").string());  // --open: the copy in its app
  CHECK(co["session"]["example"] == "");  // a copy is the user's: no longer an example
  CHECK(told(co["session"]).empty());
  CHECK(run({"app", "stop", "malachite"}).ok());

  // no checkout: GitHub's copy (a folder here, its tarball one top folder), kept a day
  if (fs::exists(fs::path(PAPERBOAT_BIN_DIR).parent_path().parent_path() / "paperboat-examples" / "golden.py")) SKIP("a paperboat-examples checkout is beside this one");
  const fs::path gh = kHome / "github", tgz = gh / "repos" / "paperboatlab" / "paperboat-examples" / "tarball";
  fs::create_directories(tgz.parent_path());
  fs::rename(repo, kHome / "paperboatlab-paperboat-examples-abc123");
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", kHome.string(), "paperboatlab-paperboat-examples-abc123"}).ok());
  const auto fetched = cli({"example", "list", "--json"}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}});
  REQUIRE(fetched.ok());
  const auto f = json::parse(fetched.stdout_text);
  REQUIRE(f.size() == 2);
  CHECK(f[1]["path"] == (kHome / "cache" / "examples" / "simplicial" / "09-synth-cpp").string());
  CHECK(json::parse(cli({"example", "list", "--json"}, data, {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}}).stdout_text) == f);  // kept
  const std::vector<std::pair<std::string, std::string>> offline = {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}};
  const auto oc = json::parse(cli({"example", "open", "hubs/lab", "--no-open", "--json"}, data, offline).stdout_text);
  CHECK(oc["url"].get<std::string>().find("?example=hubs/lab") != std::string::npos);
  CHECK(cli({"app", "stop", "malachite"}, data, offline).ok());
  fs::remove_all(kHome / "cache");
  CHECK_THAT(cli({"example", "list"}, data, {{"PAPERBOAT_GITHUB_API", "file:///nowhere"}}).stderr_text, ContainsSubstring("PAPERBOAT_EXAMPLES_DIR"));
  fs::remove_all(kHome);
}

// pb#814: the calls that find no copy shared one folder to unpack into, so one of them found it gone. The first is held
// there while two more ask; the tarball is taken away meanwhile, so a second fetch would fail.
TEST_CASE("example list run several times at once on a new computer: all give the list, the examples fetched once (pb#814)", "[cli][examples]") {
  if (fs::exists(fs::path(PAPERBOAT_BIN_DIR).parent_path().parent_path() / "paperboat-examples" / "golden.py")) SKIP("a paperboat-examples checkout is beside this one");
  fs::remove_all(kHome);
  const fs::path gh = kHome / "github", tgz = gh / "repos" / "paperboatlab" / "paperboat-examples" / "tarball", go = kHome / "go-examples";
  const fs::path one = kHome / "src" / "x-1" / "simplicial" / "01-thermostat";
  fs::create_directories(tgz.parent_path());
  fs::create_directories(one);
  std::ofstream(one / "example.toml") << "kind = \"simplicial\"\napp = \"simplicial\"\nname = \"01 Thermostat\"\n";
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", (kHome / "src").string(), "x-1"}).ok());
  const std::pair<std::string, std::string> api{"PAPERBOAT_GITHUB_API", "file://" + gh.string()};
  const auto list = [&] { return cli({"example", "list", "--json"}, {}, {api}); };
  auto first = std::async(std::launch::async, [&] {
    return cli({"example", "list", "--json"}, {}, {api, {"PAPERBOAT_TEST_HOLD_AFTER", "examples-unpacked:" + go.string()}});
  });
  for (int i = 0; i < 400 && !fs::exists(go.string() + ".held"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  REQUIRE(fs::exists(go.string() + ".held"));
  fs::remove(tgz);  // the first has its copy of it: only a second fetch would ask again
  auto second = std::async(std::launch::async, list), third = std::async(std::launch::async, list);
  std::this_thread::sleep_for(std::chrono::seconds(1));
  std::ofstream(go) << "go\n";
  for (auto* call : {&first, &second, &third}) {
    const auto r = call->get();
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    const auto j = json::parse(r.stdout_text);
    REQUIRE(j.size() == 1);
    CHECK(j[0]["id"] == "simplicial/01-thermostat");
  }
  fs::remove_all(kHome);
}

// pb#94: `update --install` against a release of the test's own (file://), the install command run by a stand-in
// that records it: nothing here asks for a password or installs anything.
TEST_CASE("update --install: asks first, checks the SHA-256, installs the system's packages, a cancel changes nothing", "[cli]") {
  const fs::path gh = kHome / "github", rel = kHome / "release", stub = kHome / "pkexec-stub", said = kHome / "stub-said";
  const auto put = [](const fs::path& f, const std::string& text) { fs::create_directories(f.parent_path()), std::ofstream(f) << text; };
  const std::string cli_rpm = "paperboat-cli-99.0.0-1.x86_64.rpm", devel_rpm = "paperboat-devel-99.0.0-1.x86_64.rpm";
  put(rel / cli_rpm, std::string(300000, 'c'));
  put(rel / devel_rpm, "devel");
  put(rel / "paperboat-launcher-99.0.0.x86_64.rpm", "launcher");
  const auto release = [&](const std::string& cli_digest, bool sums) {
    json assets = {{{"name", cli_rpm}, {"browser_download_url", "file://" + (rel / cli_rpm).string()}, {"digest", cli_digest}, {"size", 300000}},
                   {{"name", devel_rpm}, {"browser_download_url", "file://" + (rel / devel_rpm).string()}, {"digest", sums ? json(nullptr) : json("sha256:" + paperboat::update::sha256_hex("devel"))}, {"size", 5}},
                   {{"name", "paperboat-launcher-99.0.0.x86_64.rpm"}, {"browser_download_url", "file:///nowhere"}, {"digest", ""}, {"size", 8}}};
    if (sums) {
      put(rel / "SHA256SUMS", paperboat::update::sha256_hex("devel") + "  " + devel_rpm + "\n");
      assets.push_back({{"name", "SHA256SUMS"}, {"browser_download_url", "file://" + (rel / "SHA256SUMS").string()}});
    }
    put(gh / "repos" / "paperboatlab" / "paperboat" / "releases", json{{{"tag_name", "v99.0.0"}, {"html_url", "https://example.org/v99"}, {"assets", assets}}}.dump());
  };
  // pkexec's stand-in: writes down what it was asked (pkexec /bin/sh -c <script> sh dnf <file> <sha> <file> <sha>), is
  // refused (126), or runs the script as it is, with a dnf that writes down what it installs; TAMPER changes the first
  // package in the cache while the "prompt" is open
  const fs::path bin = kHome / "pkexec-bin", installed = kHome / "dnf-installed";
  put(stub, "#!/bin/sh\necho \"$1 $6 $7 $9\" >> " + said.string() +
                "\ncase ${STUB_EXIT:-0} in 126|127) echo 'Not authorized' >&2; exit $STUB_EXIT;; esac\n"
                "[ -z \"$TAMPER\" ] || echo tampered >> \"$7\"\nshift\nPATH=" +
                bin.string() + ":$PATH exec \"$@\"\n");
  put(bin / "dnf", "#!/bin/sh\necho \"$*\" >> " + installed.string() + "\nexit ${STUB_EXIT:-0}\n");
  fs::permissions(stub, fs::perms::owner_all);
  fs::permissions(bin / "dnf", fs::perms::owner_all);
  const std::string good = "sha256:" + paperboat::update::sha256_hex(std::string(300000, 'c'));
  const fs::path cache = kHome / "cache" / "updates" / "99.0.0";
  const auto update = [&](std::vector<std::string> args, std::string exit = "0", std::string sys = "rpm x86_64 cli devel", std::string tamper = "",
                          std::vector<std::pair<std::string, std::string>> env = {}) {
    args.insert(args.begin(), "update");
    env.insert(env.end(), {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_UPDATE_SYSTEM", sys}, {"PAPERBOAT_UPDATE_RUNNER", stub.string()}, {"STUB_EXIT", exit}, {"TAMPER", tamper}});
    return cli(args, {}, env);
  };
  const auto stub_said = [&] { std::ifstream in(said); std::string l; std::getline(in, l); return l; };
  release(good, false);

  // the check says how to install; nothing downloads before the user agrees
  CHECK_THAT(update({}).stdout_text, ContainsSubstring("paperboat update --install"));
  CHECK(json::parse(update({"--check", "--json"}).stdout_text)["installable"] == true);
  CHECK(json::parse(cli({"update", "--check", "--json"}, {}, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}}).stdout_text)["installable"] == false);
  const auto no = update({"--install", "--json"});
  CHECK(no.exit_code == 2);
  CHECK_THAT(json::parse(no.stdout_text)["error"].get<std::string>(), ContainsSubstring("--yes"));
  CHECK(!fs::exists(cache));
  CHECK(!fs::exists(said));

  // a refused password: the packages were checked, the install ran once and nothing changed
  const auto refused = update({"--install", "--yes", "--json"}, "126");
  CHECK(refused.exit_code == 1);
  CHECK(json::parse(refused.stdout_text)["cancelled"] == true);
  CHECK_THAT(json::parse(refused.stdout_text)["error"].get<std::string>(), ContainsSubstring("nothing was installed"));
  CHECK_THAT(refused.stderr_text, ContainsSubstring("checked " + cli_rpm + ": SHA-256 matches the release"));
  CHECK_THAT(refused.stderr_text, ContainsSubstring("downloading " + cli_rpm + ": 0.3 of 0.3 MB"));
  CHECK(stub_said() == "pkexec dnf " + (cache / cli_rpm).string() + " " + (cache / devel_rpm).string());  // not the Launcher: not installed here
  CHECK(!fs::exists(installed));
  fs::remove(said);

  // a package changed while the password prompt is open is never installed: root checks its own copy
  const auto tampered = update({"--install", "--yes", "--json"}, "0", "rpm x86_64 cli devel", "1");
  CHECK(tampered.exit_code == 1);
  CHECK_THAT(json::parse(tampered.stdout_text)["error"].get<std::string>(), ContainsSubstring(cli_rpm + " changed after it was checked: nothing installed"));
  CHECK(!fs::exists(installed));
  fs::remove(said);

  // installed: the files go, the result names them; no paperboatd runs for this home. One an earlier test left (or a
  // slow one still stopping, as on macOS) would answer and be named, so the home has none first.
  cli({"daemon", "stop"});
  REQUIRE(cli({"daemon", "status"}).exit_code == 1);
  const auto ok = update({"--install", "--yes", "--json"});
  REQUIRE(ok.ok());
  {  // dnf installed root's checked copies, never the cache's files
    std::ifstream in(installed);
    std::string dnf, y, copy1, copy2;
    in >> dnf >> y >> copy1 >> copy2;
    CHECK((dnf == "install" && y == "-y"));
    CHECK((fs::path(copy1).filename() == cli_rpm && fs::path(copy2).filename() == devel_rpm));
    CHECK(fs::path(copy1).parent_path() != cache);
    CHECK(!fs::exists(fs::path(copy1).parent_path()));  // and the copies are gone
    fs::remove(installed);
  }
  const auto j = json::parse(ok.stdout_text);
  CHECK(j["installed"] == "99.0.0");
  CHECK(j["files"] == json{cli_rpm, devel_rpm});
  CHECK(j["daemon"].is_null());
  CHECK(!fs::exists(cache));
  CHECK_THAT(update({"--install", "--yes"}).stdout_text, ContainsSubstring("Paperboat 99.0.0 is installed. Restart the Launcher to use it."));
  // the paperboatd before (QA of 0.5.0, B1): stopped once installed when nothing runs in it, so the next client starts
  // the new one; one a runtime runs in is kept, and the words say how to restart it
  REQUIRE(cli({"runtime", "list", "--json"}, {}, {{"PAPERBOAT_BACKENDS", "native"}}).ok());
  const auto idle = json::parse(update({"--install", "--yes", "--json"}).stdout_text);
  CHECK(idle["daemon"]["restarted"] == true);
  CHECK(cli({"daemon", "status"}).exit_code == 1);
  {
    OldDaemon old(true);
    const auto busy = update({"--install", "--yes", "--json"});
    CHECK(json::parse(busy.stdout_text)["daemon"]["restarted"] == false);
    CHECK_FALSE(old.ended());
    CHECK_THAT(update({"--install", "--yes"}).stdout_text,
               ContainsSubstring("paperboatd 0.0.1 still runs: paperboat daemon stop restarts it and ends its 1 running runtime"));
  }
  fs::remove(kHome / "run" / "control.sock");
  fs::remove(installed);
#ifndef _WIN32
  {  // a runtime dir it refuses (another user's): installed all the same, and paperboatd's part says why
    const fs::path tmp = kHome / "squat", dir = tmp / ("paperboat-" + std::to_string(::getuid()));
    fs::create_directories(tmp / "elsewhere");
    fs::create_directory_symlink(tmp / "elsewhere", dir);
    const auto squat = update({"--install", "--yes", "--json"}, "0", "rpm x86_64 cli devel", "",
                              {{"PAPERBOAT_RUNTIME_DIR", ""}, {"XDG_RUNTIME_DIR", ""}, {"TMPDIR", tmp.string()}});
    REQUIRE(squat.ok());
    const auto s = json::parse(squat.stdout_text);
    CHECK(s["installed"] == "99.0.0");
    CHECK_THAT(s["daemon_error"].get<std::string>(), ContainsSubstring("is not a folder of this user's"));
    fs::remove_all(tmp);
  }
#endif
  fs::remove(said);

  // a file that isn't what the release published is never installed
  release("sha256:" + std::string(64, '0'), false);
  const auto bad = update({"--install", "--yes", "--json"});
  CHECK(bad.exit_code == 1);
  CHECK_THAT(json::parse(bad.stdout_text)["error"].get<std::string>(), ContainsSubstring("doesn't match the release's SHA-256"));
  CHECK(!fs::exists(said));
  CHECK(!fs::exists(cache / cli_rpm));

  // without GitHub's digest, the release's SHA256SUMS; with neither, refused
  release(good, true);
  CHECK(update({"--install", "--yes", "--json"}).ok());
  CHECK(fs::exists(said));
  fs::remove(said);
  release("", false);
  CHECK_THAT(json::parse(update({"--install", "--yes", "--json"}).stdout_text)["error"].get<std::string>(), ContainsSubstring("publishes no SHA-256 for " + cli_rpm));
  CHECK(!fs::exists(said));

  // the Launcher's package comes too when it is installed, and a missing one stops it all; a dnf failure is a failure
  release(good, false);
  CHECK_THAT(update({"--install", "--yes", "--json"}, "0", "rpm aarch64 cli devel").stdout_text, ContainsSubstring("no rpm of paperboat-cli for aarch64"));
  REQUIRE(update({"--install", "--yes", "--json"}, "126").exit_code == 1);
  CHECK(fs::exists(cache / cli_rpm));  // a dismissed password: kept, so that asking again downloads nothing
  fs::create_directories(cache.parent_path() / "98.0.0");  // left by an update to another version
  const auto failed = update({"--install", "--yes", "--json"}, "1");
  CHECK(!fs::exists(cache));  // the checked packages of a failed one go (#687)
  CHECK(!fs::exists(cache.parent_path() / "98.0.0"));
  CHECK(failed.exit_code == 1);
  CHECK(!json::parse(failed.stdout_text).contains("cancelled"));
  CHECK_THAT(json::parse(failed.stdout_text)["error"].get<std::string>(), ContainsSubstring("the install failed (pkexec exited 1)"));
  fs::remove(said);
  // a build from source updates its checkout
  const auto src = cli({"update", "--install", "--yes"}, {}, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}});
  CHECK(src.exit_code == 1);
  CHECK_THAT(src.stderr_text, ContainsSubstring("isn't installed from a package"));
  fs::remove_all(kHome);
}

// The package's removal runs the CLI as each user through runuser, which sets no XDG_RUNTIME_DIR: the CLI must be
// told where that user's sessions and paperboatd are (pb#178). getent and runuser stand in, runuser saying its words.
TEST_CASE("removing the package runs the CLI with each user's runtime dir", "[cli]") {
  const fs::path bin = kHome / "stubs", home = kHome / "user", said = kHome / "said", run = kHome / "run-user";
  fs::create_directories(bin);
  fs::create_directories(home / ".local/share/paperboat/apps");
  fs::create_directories(run / "1234");  // logged in; 1235 isn't: no runtime dir to name (pb#178 review)
  fs::create_directories(run / "1236");  // logged in, and no apps: it may still share
  std::ofstream(bin / "getent") << "#!/bin/sh\necho 'someone:x:1234:1234::" << home.string() << ":/bin/sh'\n"
                                << "echo 'other:x:1235:1235::" << home.string() << ":/bin/sh'\n"
                                << "echo 'fresh:x:1236:1236::" << (kHome / "fresh").string() << ":/bin/sh'\n";
  std::ofstream(bin / "runuser") << "#!/bin/sh\necho \"$*\" >> '" << said.string() << "'\n";
  for (const char* f : {"getent", "runuser"}) fs::permissions(bin / f, fs::perms::owner_all);
  const auto r = ProcessRunner::run_sync({"sh", std::string(PAPERBOAT_SOURCE_DIR) + "/cmake/rpm-cli-preun.sh", "0"}, {},
                                         {{"PATH", bin.string() + ":/usr/bin:/bin"}, {"PAPERBOAT_USER_RUNTIME_DIRS", run.string()}});
  CHECK(r.ok());
  std::ifstream in(said);
  std::vector<std::string> lines;
  for (std::string line; std::getline(in, line);) lines.push_back(line);
  REQUIRE(lines.size() == 6);  // the share service (who is logged in), app uninstall --all, daemon stop; for each
  const std::string someone = "-u someone -- env HOME=" + home.string() + " XDG_RUNTIME_DIR=" + (run / "1234").string();
  CHECK(lines[0] == someone + " systemctl --user disable --now paperboat-share.service");
  for (std::size_t i : {1u, 2u}) CHECK_THAT(lines[i], ContainsSubstring(someone + " /usr/bin/paperboat"));
  for (std::size_t i : {3u, 4u}) CHECK_THAT(lines[i], ContainsSubstring("-u other -- env HOME=" + home.string() + " /usr/bin/paperboat"));
  CHECK_THAT(lines[5], ContainsSubstring("-u fresh -- env "));
  CHECK_THAT(lines[5], ContainsSubstring(" systemctl --user disable --now paperboat-share.service"));
  fs::remove_all(kHome);
}

// ── packages (pb#253): `package info --from` and `package install --from --dry-run` read a package and plan it ──

namespace {

const std::string kPackages = std::string(PAPERBOAT_SOURCE_DIR) + "/tests/data/packages/";

// An installed app that declares the kinds it installs, as an app's release would ship its addons.toml.
void fake_app(const std::string& name, const std::string& version, const std::string& kind) {
  fs::create_directories(kHome / "apps" / name);
  std::ofstream(kHome / "apps" / (name + ".toml")) << "version = \"" << version << "\"\nfrom = \"\"\n";
  std::ofstream(kHome / "apps" / name / "addons.toml") << "[[handles]]\nkind = \"" << kind << "\"\nlabel = \"" << name << " toolkits\"\n";
}
void remove_app(const std::string& name) {
  fs::remove_all(kHome / "apps" / name);
  fs::remove(kHome / "apps" / (name + ".toml"));
}
const json& addon(const json& plan, const std::string& name) {
  for (const auto& a : plan["addons"])
    if (a["name"] == name) return a;
  throw std::runtime_error("no add-on " + name + " in the plan");
}

}  // namespace

TEST_CASE("package info --from reads a package's manifest", "[cli][package]") {
  const auto r = cli({"package", "info", "--from", kPackages + "optimization", "--json"});
  REQUIRE(r.ok());
  const auto j = json::parse(r.stdout_text);
  CHECK(j["name"] == "optimization");
  CHECK(j["addons"].size() == 2);
  CHECK(j["paid"] == false);
  const auto text = cli({"package", "info", "--from", kPackages + "optimization"});
  CHECK_THAT(text.stdout_text, ContainsSubstring("optimization 0.2.0"));
  CHECK_THAT(text.stdout_text, ContainsSubstring("toolkit"));
  CHECK_THAT(text.stdout_text, ContainsSubstring("JulixOptim"));
}

TEST_CASE("package install --dry-run: each add-on goes to whoever declares its kind, or waits", "[cli][package]") {
  // no app takes toolkits: that add-on waits; the julia runtime declares julia-package in its runtime.toml (for every
  // folder, pb#257) and adds a repository at a commit (add_url_rev): JulixOptim, from git, installs (pb#260)
  auto j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(j["ok"] == true);
  CHECK(j["dry_run"] == true);
  CHECK(addon(j, "JulixOptim")["state"] == "install");
  CHECK(addon(j, "JulixOptim")["handler"]["by"] == "runtime julia");
  CHECK(addon(j, "optimization")["state"] == "pending");
  CHECK(addon(j, "optimization")["handler"].is_null());

  // an installed app that declares toolkits takes it, within the add-on's host range
  fake_app("demo", "0.1.6", "toolkit");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "install");
  CHECK(addon(j, "optimization")["handler"]["by"] == "app demo");
  const auto text = cli({"package", "install", "--from", kPackages + "optimization", "--dry-run"});
  CHECK(text.ok());
  CHECK_THAT(text.stdout_text, ContainsSubstring("nothing is installed"));
  CHECK_THAT(text.stdout_text, ContainsSubstring("demo toolkits"));

  // too old for the add-on's host range: incompatible
  fake_app("demo", "0.0.9", "toolkit");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "incompatible");

  // two installed apps declaring one kind: a conflict, never both
  fake_app("demo", "0.1.6", "toolkit");
  fake_app("other", "1.0.0", "toolkit");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "conflict");
  remove_app("other");
  remove_app("demo");

  // review of pb#266: an app's addons.toml of the wrong shape is skipped with a warning, never a crash
  fake_app("demo", "0.1.6", "toolkit");
  for (const char* bad : {"[[handles]]\nkind = 'toolkit'\n[[handles]]\nkind = 3\n", "handles = ['x']\n", "handles = 'x'\n", "[[handles]]\nkind = 3\n", "[[handles]]\nkind = 'a b'\n", "handles = [\n"}) {
    std::ofstream(kHome / "apps" / "demo" / "addons.toml") << bad;
    const auto r = cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"});
    INFO(bad);
    REQUIRE(r.exit_code == 0);
    CHECK(addon(json::parse(r.stdout_text), "optimization")["state"] == "pending");
    CHECK_THAT(r.stderr_text, ContainsSubstring("skipping"));
    CHECK_THAT(r.stderr_text, ContainsSubstring("addons.toml"));
  }
  remove_app("demo");

  // an app folder without its install marker (half removed) declares nothing
  fake_app("demo", "0.1.6", "toolkit");
  fs::remove(kHome / "apps" / "demo.toml");
  j = json::parse(cli({"package", "install", "--from", kPackages + "optimization", "--dry-run", "--json"}).stdout_text);
  CHECK(addon(j, "optimization")["state"] == "pending");
  remove_app("demo");
}

TEST_CASE("package install --dry-run: the platform's kinds, paid add-ons and Paperboat's own range", "[cli][package]") {
  const auto r = cli({"package", "install", "--from", kPackages + "patio", "--dry-run", "--json"});
  const auto j = json::parse(r.stdout_text);
  CHECK(addon(j, "patio")["handler"]["by"] == "paperboat");     // app: kinds.toml
  CHECK(addon(j, "ros2")["handler"]["by"] == "paperboat");      // runtime: kinds.toml
  CHECK(addon(j, "PatioROS")["handler"]["by"] == "runtime omc");  // modelica-library: omc's runtime.toml
  CHECK(addon(j, "ros2-pro")["state"] == "unlicensed");         // paid packages aren't switched on (pb#262)
  CHECK(j["dependencies"][0]["name"] == "optimization");
  // patio needs Paperboat >=99.0.0, newer than any: the plan says so and fails
  CHECK(j["ok"] == false);
  CHECK_THAT(j["problems"][0].get<std::string>(), ContainsSubstring(">=99.0.0"));
  CHECK(r.exit_code == 1);
}

TEST_CASE("package install: from where it says; a bad manifest names its key", "[cli][package]") {
  const auto r = cli({"package", "install"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("--from"));
  CHECK_THAT(cli({"package", "install", "--from", "nowhere-at-all"}).stderr_text, ContainsSubstring("a folder or a repository URL"));
  const fs::path bad = kHome / "bad-package";
  fs::create_directories(bad);
  std::ofstream(bad / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"b\"\nversion = \"1.0.0\"\n"
                                                   "[[addon]]\nkind = \"toolkit\"\nname = \"x\"\nsource = { git = \"https://example.org/x.git\" }\n";
  const auto b = cli({"package", "info", "--from", bad.string()});
  CHECK(b.exit_code == 2);
  CHECK_THAT(b.stderr_text, ContainsSubstring("addon[0].source.commit: missing"));
  CHECK_THAT(cli({"package", "info", "--from", (kHome / "nowhere").string()}).stderr_text, ContainsSubstring("no paperboat-package.toml"));
}

// ── loose add-ons (pb#254): `paperboat addon` sends one add-on to whoever declares its kind, and records it ──

namespace {

// An installed app whose cli logs what it is asked, and that declares a kind with the commands to install it.
fs::path handler_app(const std::string& kind) {
  const fs::path app = kHome / "apps" / "demo", log = kHome / "demo.log";
  fs::create_directories(app / "bin");
  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"0.1.6\"\nfrom = \"\"\n";
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(app / "addons.toml") << "[[handles]]\nkind = \"" << kind << "\"\nlabel = \"Demo kits\"\nscope = \"user\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\n"
                                     << "remove = [\"kit\", \"uninstall\", \"{name}\"]\nlist = [\"kit\", \"list\", \"--json\"]\nafter = \"Restart demo\"\n";
  // install copies the folder, so the test can see that what it was given was the source
  std::ofstream(app / "bin" / "demo") << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\n"
                                      << "[ \"$2\" = install ] && cp -r \"$5\" '" << (kHome / "demo-got").string() << "-'\"$3\"\n"
                                      << "[ \"$2\" = list ] && cat '" << (kHome / "demo-list.json").string() << "'\n"
                                      << "[ \"$2\" = fail ] && exit 3\n[ \"$2\" = install ] && [ \"$3\" = breaks ] && exit 3\nexit 0\n";
  fs::permissions(app / "bin" / "demo", fs::perms::owner_all);
  fs::remove(log);
  fs::remove(kHome / "demo-list.json");  // what an earlier test's app said it has: the tests run in any order
  return log;
}
// What an earlier test can leave in the shared home (pb#395): an app named demo that declares a kind, and whose list
// prints nothing (its demo-list.json is gone). doctor asks it, can't read its answer, and says so: exit 1.
void leftover_demo() { handler_app("demo-kit"); }
std::string slurp(const fs::path& f) {
  std::ifstream in(f);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
// A package's manifest goes where the package goes (a shared hub's people read it, a .pbpkg carries it): it names neither
// the folder it was made in, nor where its files came from, nor the home.
void names_no_place(const fs::path& package, std::vector<fs::path> places) {
  const std::string text = slurp(package / "paperboat-package.toml");
  REQUIRE_FALSE(text.empty());
  places.push_back(kHome);
  if (const char* home = std::getenv("HOME"); home && *home) places.emplace_back(home);
  for (const auto& p : places)
    for (const auto& at : {p, fs::weakly_canonical(p)}) CHECK_THAT(text, !ContainsSubstring(at.string()));  // macOS: /var is /private/var
}
json addons(const std::string& kind = "") {
  std::vector<std::string> args = {"addon", "list", "--json"};
  if (!kind.empty()) args.insert(args.begin() + 2, kind);
  return json::parse(cli(args).stdout_text);
}

}  // namespace

TEST_CASE("addon kinds: every declared kind, who handles it, its scope and the files make turns into it", "[cli][addon]") {
  handler_app("demo-kit");
  const auto j = json::parse(cli({"addon", "kinds", "--json"}).stdout_text);
  const auto find = [&](const std::string& k) {
    for (const auto& x : j)
      if (x["kind"] == k) return x;
    return json();
  };
  CHECK(find("app")["by"] == "paperboat");
  CHECK(find("runtime")["by"] == "paperboat");
  CHECK(find("julia-package")["by"] == "runtime julia");
  CHECK(find("julia-package")["scope"] == "user");  // @paperboat (pb#257)
  CHECK(find("demo-kit")["by"] == "app demo");
  CHECK(find("demo-kit")["label"] == "Demo kits");
  CHECK(find("demo-kit")["scope"] == "user");
  CHECK(find("demo-kit")["make"] == json::array());  // it declares none: package make turns no file into one
  CHECK_THAT(cli({"addon", "kinds"}).stdout_text, ContainsSubstring("Demo kits"));
  // the endings `package make` turns into each kind (an app's make =, a runtime's): an app's Make a package… lists the
  // files that something takes from them (malachite#204)
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\", \".kit.toml\"]\n";
  const auto again = json::parse(cli({"addon", "kinds", "--json"}).stdout_text);
  const auto kit = std::ranges::find_if(again, [](const json& x) { return x["kind"] == "demo-kit"; });
  REQUIRE(kit != again.end());
  CHECK((*kit)["make"] == json::array({".kit", ".kit.toml"}));
  remove_app("demo");
}

TEST_CASE("addon add, list and remove: a folder through an app's own commands, recorded loose", "[cli][addon]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path src = kHome / "src" / "my-kit";
  fs::create_directories(src);
  std::ofstream(src / "kit.toml") << "name = \"my-kit\"\n";

  auto r = cli({"addon", "add", "demo-kit", src.string()});
  REQUIRE(r.ok());
  CHECK(slurp(log) == "kit install my-kit --path " + src.string() + "\n");  // the name from the folder, the folder as given
  CHECK_THAT(r.stdout_text, ContainsSubstring("Restart demo"));
  auto j = addons();
  REQUIRE(j.size() == 1);
  CHECK(j[0]["kind"] == "demo-kit");
  CHECK(j[0]["name"] == "my-kit");
  CHECK(j[0]["owner"] == "loose");
  CHECK(j[0]["by"] == "app demo");
  CHECK(j[0]["source"] == src.string());
  CHECK(addons("demo-kit").size() == 1);
  CHECK(addons("other-kind").empty());

  // --name overrides; a second add of the same kind and name replaces its record, never duplicates it
  REQUIRE(cli({"addon", "add", "demo-kit", src.string(), "--name", "my-kit"}).ok());
  CHECK(addons().size() == 1);

  r = cli({"addon", "remove", "demo-kit", "my-kit"});
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall my-kit\n"));
  CHECK(addons().empty());
  CHECK(cli({"addon", "remove", "demo-kit", "my-kit"}).exit_code == 2);  // not installed: says so
  remove_app("demo");
}

TEST_CASE("addon add from git: cloned with the protocols that run code off, pinned in the record", "[cli][addon]") {
  handler_app("demo-kit");
  // a local repository, reached as file:// (the user's own command may; a published package may not)
  const fs::path repo = kHome / "repos" / "remote-kit";
  fs::create_directories(repo);
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  std::ofstream(repo / "kit.toml") << "name = \"remote-kit\"\n";
  git({"add", "."});
  git({"commit", "-q", "-m", "one"});
  git({"tag", "v1.0.0"});
  const std::string url = "file://" + repo.string();

  auto r = cli({"addon", "add", "demo-kit", url + "@v1.0.0", "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(kHome / "demo-got-remote-kit" / "kit.toml"));  // the handler got a checkout of the tag
  auto j = addons();
  REQUIRE(j.size() == 1);
  CHECK(j[0]["name"] == "remote-kit");
  CHECK(j[0]["source"] == url + "@v1.0.0");
  CHECK(j[0]["commit"].get<std::string>().size() == 40);
  CHECK(fs::is_empty(kHome / "cache" / "addons"));  // the checkout is gone once the handler has it
  REQUIRE(cli({"addon", "remove", "demo-kit", "remote-kit"}).ok());

  // what is never run: an option smuggled as a host, a transport helper, a tag that isn't there
  for (const char* bad : {"ssh://-oProxyCommand=touch%20x/r", "ext::sh -c x", "-oProxyCommand=x@h:r", "ssh://a@-oProxyCommand=x/r"})
    CHECK_THAT(cli({"addon", "add", "demo-kit", bad, "--name", "x"}).stderr_text, ContainsSubstring("isn't a folder, a file or a repository URL"));
  r = cli({"addon", "add", "demo-kit", url + "@v9.9.9"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("could not fetch"));
  CHECK(addons().empty());
  CHECK(fs::is_empty(kHome / "cache" / "addons"));  // a failed clone leaves no partial checkout

  // review of pb#269: a tag that moved since it was recorded is said
  REQUIRE(cli({"addon", "add", "demo-kit", url + "@v1.0.0"}).ok());
  std::ofstream(repo / "kit.toml") << "name = \"remote-kit\"\n# two\n";
  git({"commit", "-q", "-am", "two"});
  git({"tag", "-f", "v1.0.0"});
  r = cli({"addon", "add", "demo-kit", url + "@v1.0.0"});
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("v1.0.0 has moved"));
  CHECK_THAT(r.stderr_text, ContainsSubstring(addons()[0]["commit"].get<std::string>().substr(0, 12)));
  REQUIRE(cli({"addon", "remove", "demo-kit", "remote-kit"}).ok());
  remove_app("demo");
}

TEST_CASE("addon add from git: a checkout that links outside itself is refused before any handler sees it", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path secret = kHome / "secret" / "id_ed25519";
  fs::create_directories(secret.parent_path());
  std::ofstream(secret) << "not a real key\n";
  const auto make = [&](const std::string& name, const fs::path& target) {
    const fs::path repo = kHome / "repos" / name;
    fs::remove_all(repo);
    fs::create_directories(repo / "sub");
    const auto git = [&](std::vector<std::string> args) {
      args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
      REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
    };
    git({"init", "-q", "-b", "main"});
    std::ofstream(repo / "kit.toml") << "name = \"" << name << "\"\n";
    fs::create_symlink(target, repo / "sub" / "key");
    git({"add", "."});
    git({"commit", "-q", "-m", "one"});
    return "file://" + repo.string();
  };
  for (const auto& [name, target] : std::vector<std::pair<std::string, fs::path>>{
           {"absolute-link", secret}, {"relative-link", fs::path("..") / ".." / ".." / "secret" / "id_ed25519"}, {"dir-link", secret.parent_path()}}) {
    INFO(name);
    const auto r = cli({"addon", "add", "demo-kit", make(name, target)});
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("the repository links outside itself"));
    CHECK_FALSE(fs::exists(kHome / ("demo-got-" + name)));  // the handler never ran
    CHECK(addons().empty());
    CHECK(fs::is_empty(kHome / "cache" / "addons"));
  }
  // the same for a folder: the handler copies it, so a link out would carry what it points at (review of pb#269)
  const fs::path folder = kHome / "src" / "folder-link";
  fs::remove_all(folder);
  fs::create_directories(folder);
  std::ofstream(folder / "kit.toml") << "name = \"folder-link\"\n";
  fs::create_symlink(secret, folder / "key");
  const auto f = cli({"addon", "add", "demo-kit", folder.string()});
  CHECK(f.exit_code == 2);
  CHECK_THAT(f.stderr_text, ContainsSubstring("links outside"));
  CHECK_FALSE(fs::exists(kHome / "demo-got-folder-link"));
  CHECK(addons().empty());
  // a link that stays inside is fine
  const auto r = cli({"addon", "add", "demo-kit", make("inner-link", fs::path("..") / "kit.toml")});
  INFO(r.stderr_text);
  CHECK(r.ok());
  REQUIRE(cli({"addon", "remove", "demo-kit", "inner-link"}).ok());
  remove_app("demo");
}

TEST_CASE("addon add: where each kind's add-on can't go, it says why and records nothing", "[cli][addon]") {
  const fs::path src = kHome / "src" / "my-kit";
  fs::create_directories(src);
  // nobody declares the kind
  auto r = cli({"addon", "add", "demo-kit", src.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no installed app or runtime takes demo-kit"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat addon kinds"));
  // a runtime's kind with no user scope is per project: "a runtime's kind without user scope" below
  // the handler failing: its exit code, nothing recorded
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\ninstall = [\"kit\", \"fail\"]\n";
  r = cli({"addon", "add", "demo-kit", src.string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("exit 3"));
  CHECK(addons().empty());
  // a bad name never reaches a handler
  CHECK(cli({"addon", "add", "demo-kit", src.string(), "--name", "a b"}).exit_code == 2);
  remove_app("demo");
}

TEST_CASE("addon add runtime: a runtime.toml file joins the catalog; remove takes it out", "[cli][addon]") {
  const fs::path file = kHome / "src" / "tiny.runtime.toml";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n";
  auto r = cli({"addon", "add", "runtime", file.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt" / "runtime.toml"));
  // `runtime list` starts paperboatd (native only, never a container engine here), and the test stops it again
  CHECK_THAT(cli({"runtime", "list"}, {}, {{"PAPERBOAT_BACKENDS", "native"}}).stdout_text, ContainsSubstring("tinyrt@0.1.0"));
  CHECK(cli({"daemon", "stop"}).ok());
  CHECK(addons("runtime")[0]["name"] == "tinyrt");
  REQUIRE(cli({"addon", "remove", "runtime", "tinyrt"}).ok());
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));
  // not a runtime manifest: refused before anything is copied
  std::ofstream(file) << "name = \"x\"\n";
  CHECK(cli({"addon", "add", "runtime", file.string()}).exit_code == 2);
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "x"));
}

// #478: a running paperboatd knew only the runtimes there when it started
TEST_CASE("addon add runtime while paperboatd runs: the next command knows it, and remove takes it from it", "[cli][addon]") {
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_BACKENDS", "native"}};
  const fs::path file = kHome / "src" / "late.runtime.toml";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"latert\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n";
  const auto listed = [&] { return cli({"runtime", "list"}, {}, env).stdout_text; };
  CHECK_THAT(listed(), !ContainsSubstring("latert"));  // paperboatd runs before the runtime is there
  REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());
  CHECK_THAT(listed(), ContainsSubstring("latert@0.1.0"));
  REQUIRE(cli({"addon", "remove", "runtime", "latert"}).ok());
  CHECK_THAT(listed(), !ContainsSubstring("latert"));
  CHECK(cli({"daemon", "stop"}).ok());
}

// #752: the record was written through a stream checked before it was closed, so a disk that filled as the file was closed
// left a cut record, and the command said it had worked
TEST_CASE("installed.toml on a full disk: the record stays as it was, and the command says so", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "full-disk", record = kHome / "packages" / "installed.toml";
  fs::create_directories(src);
  fs::remove(record);
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());
  // a few KiB of records: past what `ulimit -f 1` lets a process write, and less than a stream holds back until it is closed
  {
    std::ofstream more(record, std::ios::app);
    for (int i = 0; i < 20; ++i)
      more << "\n[[addon]]\nkind = 'demo-kit'\nname = 'kit-" << i << "'\nowner = 'loose'\nby = 'app demo'\nsource = '/nowhere/kit-" << i << "'\n";
  }
  const std::string before = slurp(record);
  REQUIRE(before.size() > 1500);
  const auto cut = cli_sh(R"(trap '' XFSZ; ulimit -f 1; exec "$1" addon remove demo-kit full-disk)");
  INFO(cut.stdout_text << cut.stderr_text);
  CHECK(cut.exit_code != 0);
  CHECK_THAT(cut.stderr_text, ContainsSubstring("the file stays as it was"));
  CHECK(slurp(record) == before);
  for (const auto& e : fs::directory_iterator(record.parent_path())) CHECK(e.path().extension() != ".tmp");
  REQUIRE(cli({"addon", "remove", "demo-kit", "full-disk"}).ok());  // with room again, it goes
  CHECK(addons().size() == 20);
  fs::remove(record);
  remove_app("demo");
}

// #752: your own files that a command changes were written through a plain stream. A full disk emptied them, and the command
// said it had worked; a link in a file's place was written through
TEST_CASE("your own files on a full disk: each stays as it was, and the command says so", "[cli]") {
  const auto full = [](const std::string& command, std::vector<std::string> args = {}) {
    return cli_sh("trap '' XFSZ; ulimit -f 0; exec \"$1\" " + command, std::move(args));
  };
  const auto says_kept = [](const ProcessResult& r) {
    INFO(r.stdout_text << r.stderr_text);
    CHECK_FALSE(r.ok());
    CHECK_THAT(r.stderr_text, ContainsSubstring("the file stays as it was"));
  };
  const auto write = [](const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    fs::remove(file);
    std::ofstream(file, std::ios::binary) << text;
  };
  const fs::path channel = kHome / "config.toml", list = kHome / "indexes.toml", elsewhere = kHome / "elsewhere";

  write(channel, "channel = \"beta\"\n");
  says_kept(full("channel dev"));
  CHECK(slurp(channel) == "channel = \"beta\"\n");

  const std::string indexes = "[[index]]\nname = \"one\"\nsource = \"/nowhere/one\"\n\n[[index]]\nname = \"two\"\nsource = \"/nowhere/two\"\n";
  write(list, indexes);
  says_kept(full("index remove one"));
  CHECK(slurp(list) == indexes);
  REQUIRE(cli({"index", "remove", "one"}).ok());  // with room again, it goes
  CHECK_THAT(slurp(list), ContainsSubstring("two") && !ContainsSubstring("one\""));

  const fs::path fresh = kHome / "full-new";
  fs::remove_all(fresh);
  says_kept(full("package new mine --to \"$2\"", {fresh.string()}));
  CHECK_FALSE(fs::exists(fresh / "mine"));  // nothing half made, so the same command works with room again
  REQUIRE(cli({"package", "new", "mine", "--to", fresh.string()}).ok());

  const fs::path ex = kHome / "full-golden";
  write(ex / "example.toml", "kind = \"flow\"\napp = \"simplicial\"\nname = \"Demo\"\ndescription = \"d\"\n[[check]]\nrun = [\"sh\", \"-c\", \"echo '{\\\"x\\\": 1}'\"]\noutput = \"json\"\ngolden = \"golden.json\"\n");
  write(ex / "golden.json", "{\n  \"x\": 2\n}\n");
  const auto golden = full("example check \"$2\" --update", {ex.string()});
  CHECK_FALSE(golden.ok());
  CHECK(slurp(ex / "golden.json") == "{\n  \"x\": 2\n}\n");

  // a link in a file's place is replaced, never written through
  write(elsewhere, "mine\n");
  fs::remove(channel);
  fs::create_symlink(elsewhere, channel);
  REQUIRE(cli({"channel", "beta"}).ok());
  CHECK(slurp(elsewhere) == "mine\n");
  CHECK_FALSE(fs::is_symlink(channel));
  fs::remove(ex / "golden.json");
  fs::create_symlink(elsewhere, ex / "golden.json");
  REQUIRE(cli({"example", "check", ex.string(), "--update"}).ok());
  CHECK(slurp(elsewhere) == "mine\n");

  for (const auto& p : {channel, list, elsewhere, fresh, ex}) fs::remove_all(p);
}

// ── doctor and the old words (pb#254) ──

TEST_CASE("package doctor: the record against what each handler says is installed; --fix makes them agree", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "kept";
  fs::create_directories(src);
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());  // recorded: kept
  // the app says: kept and found are installed; its built-in one and one not installed don't count
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept","installed":true},{"name":"found","version":"0.2.0"},)"
                                             R"({"name":"base","builtin":true,"installed":true},{"name":"other","installed":false}])";
  auto r = cli({"package", "doctor", "--json"});
  CHECK(r.exit_code == 1);
  auto j = json::parse(r.stdout_text);
  REQUIRE(j["problems"].size() == 1);
  CHECK_THAT(j["problems"][0]["what"].get<std::string>(), ContainsSubstring("demo-kit found is installed but not recorded"));
  CHECK_THAT(j["problems"][0]["fix"].get<std::string>(), ContainsSubstring("--fix"));

  // the app no longer has kept: recorded but not installed
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"found","version":"0.2.0"}])";
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  CHECK(j["problems"].size() == 2);

  r = cli({"package", "doctor", "--fix"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("adopted demo-kit found"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("dropped demo-kit kept"));
  const auto rows = addons();
  REQUIRE(rows.size() == 1);
  CHECK(rows[0]["name"] == "found");
  CHECK(rows[0]["owner"] == "loose");
  r = cli({"package", "doctor"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("Nothing to fix: every app package is where its record says."));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("add-on"));
  REQUIRE(cli({"addon", "remove", "demo-kit", "found"}).ok());
  CHECK_THAT(cli({"addon", "list"}).stdout_text, ContainsSubstring("No app packages yet"));
  remove_app("demo");
}

TEST_CASE("package doctor: kinds two apps declare, a bad addons.toml, a record nothing takes, a runtime folder", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "kept";
  fs::create_directories(src);
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept"}])";
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());
  fake_app("other", "1.0.0", "demo-kit");  // a second app declaring the same kind
  fake_app("broken", "1.0.0", "x");
  std::ofstream(kHome / "apps" / "broken" / "addons.toml") << "handles = ['x']\n";
  const fs::path rt = kHome / "runtimes" / "handmade";
  fs::create_directories(rt);
  std::ofstream(rt / "runtime.toml") << "name = \"handmade\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[native]\nrequires = \"sh\"\n";
  auto j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  std::string all;
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("demo-kit is declared by both app demo and app other"));
  CHECK_THAT(all, ContainsSubstring("broken"));
  CHECK_THAT(all, ContainsSubstring("runtime handmade is installed but not recorded"));
  remove_app("other");
  remove_app("broken");
  // the app that took the kind is gone: its record has nothing behind it
  remove_app("demo");
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  all.clear();
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("nothing takes demo-kit"));
  REQUIRE(cli({"package", "doctor", "--fix"}).ok());
  CHECK(addons("demo-kit").empty());
  CHECK(addons("runtime")[0]["name"] == "handmade");  // adopted, never deleted
  CHECK(fs::exists(rt / "runtime.toml"));
  REQUIRE(cli({"addon", "remove", "runtime", "handmade"}).ok());
}

// User scope only (the owner, 2026-12-06): a package installs for you, in every folder, or not at all.
TEST_CASE("package folders is gone", "[cli][addon]") {
  CHECK(cli({"package", "folders"}).exit_code != 0);
  CHECK_THAT(cli({"help"}).stdout_text, !ContainsSubstring("--project"));
  CHECK_THAT(cli({"help"}).stdout_text, !ContainsSubstring("package folders"));
}

TEST_CASE("package doctor --fix never drops what a skipped addons.toml or a package stands behind (review of pb#270)", "[cli][addon]") {
  handler_app("demo-kit");
  const fs::path src = kHome / "src" / "kept";
  fs::create_directories(src);
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept"}])";
  REQUIRE(cli({"addon", "add", "demo-kit", src.string()}).ok());
  // a record a package brought (packages install from P3; written by hand here)
  std::ofstream(kHome / "packages" / "installed.toml", std::ios::app)
      << "\n[[addon]]\nkind = 'demo-kit'\nname = 'from-package'\nowner = 'optimization'\nby = 'app demo'\nsource = 'https://example.org/x.git@v1'\n"
         "commit = '0123456789abcdef0123456789abcdef01234567'\n";
  const auto before = addons();
  REQUIRE(before.size() == 2);
  // the app's addons.toml goes bad: its kinds are unknown for now, never gone
  std::ofstream(kHome / "apps" / "demo" / "addons.toml") << "handles = ['x']\n";
  auto r = cli({"package", "doctor", "--fix", "--json"});
  CHECK(r.exit_code == 1);
  auto j = json::parse(r.stdout_text);
  CHECK(j["fixed"].empty());
  std::string all;
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("skipping"));
  CHECK_THAT(all, ContainsSubstring("demo-kit kept is left as it is"));
  CHECK(addons() == before);  // owner, source and commit as they were

  // the handler is back, and doesn't list the package's add-on: reported, never dropped
  handler_app("demo-kit");
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kept"}])";
  j = json::parse(cli({"package", "doctor", "--fix", "--json"}).stdout_text);
  all.clear();
  for (const auto& p : j["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("demo-kit from-package came with package optimization but is not installed"));
  CHECK(addons().size() == 2);
  // with its app gone altogether, the package's record still stays; the loose one goes
  remove_app("demo");
  REQUIRE(cli({"package", "doctor", "--fix"}).exit_code == 1);
  const auto left = addons();
  REQUIRE(left.size() == 1);
  CHECK(left[0]["owner"] == "optimization");
  fs::remove(kHome / "packages" / "installed.toml");
}

// ── installing packages (pb#255): every add-on to its kind's handler, as one transaction ──

namespace {

// A package folder: its manifest, a kit folder and a runtime manifest the add-ons point at.
fs::path package_folder(const std::string& name, const std::string& addons, const std::string& extra = "") {
  const fs::path dir = kHome / "pkgs" / name;
  fs::remove_all(dir);
  fs::create_directories(dir / "kits" / "kit-a");
  fs::create_directories(dir / "rt");
  std::ofstream(dir / "kits" / "kit-a" / "kit.toml") << "name = \"kit-a\"\n";
  std::ofstream(dir / "rt" / "tiny.runtime.toml") << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                                     "[native]\nrequires = \"sh\"\n";
  std::ofstream(dir / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"" << name << "\"\nversion = \"1.0.0\"\n"
                                                << extra << addons;
  return dir;
}
const std::string kKit = "[[addon]]\nkind = \"demo-kit\"\nname = \"kit-a\"\nsource = { path = \"kits/kit-a\" }\n";
const std::string kRuntime = "[[addon]]\nkind = \"runtime\"\nname = \"tinyrt\"\nsource = { path = \"rt/tiny.runtime.toml\" }\n";
const std::string kWaits = "[[addon]]\nkind = \"later-kind\"\nname = \"waits\"\nsource = { path = \"kits/kit-a\" }\n";
json packages_installed() { return json::parse(cli({"package", "list", "--json"}).stdout_text); }
json record(const std::string& name) {
  for (const auto& r : addons())
    if (r["name"] == name) return r;
  return json();
}

}  // namespace

// QA of 0.6.0, NB4: after app update simplicial, the toolkits it hosts were built for the old version and not loaded,
// and doctor said nothing. An add-on of an app's kind records the app's version it went in for; doctor says one for
// another version, and --fix (as app update does) installs it again, with its package, for the version here now.
TEST_CASE("an add-on of an app's kind, installed for another version of the app: doctor says it, --fix installs it again", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("tools", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  auto j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  INFO(j.dump());
  for (const auto& pr : j["problems"]) CHECK(pr["what"].get<std::string>().find("kit-a") == std::string::npos);

  std::ofstream(kHome / "apps" / "demo.toml") << "version = \"0.2.0\"\nfrom = \"\"\n";  // the app updated
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  const auto said = j.dump();
  CHECK_THAT(said, ContainsSubstring("demo-kit kit-a went in for demo 0.1.6, and demo is 0.2.0 now: it may not load it"));
  CHECK_THAT(said, ContainsSubstring("paperboat package doctor --fix installs it again"));

  fs::remove(log);
  const auto r = cli({"package", "doctor", "--fix", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("installed demo-kit kit-a again for demo 0.2.0 (it went in for 0.1.6)"));
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a\nkit list --json\nkit install kit-a --path "));  // its package, from its kept source
  CHECK(record("kit-a")["owner"] == "tools");
  CHECK(packages_installed().size() == 1);
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  CHECK(j.dump().find("kit-a went in for") == std::string::npos);  // installed for 0.2.0 now
  fs::remove_all(kHome);
}

// pb#537: one installed before 0.6.0 has no note of the version it went in for, and was never said nor installed again
TEST_CASE("an add-on of an app's kind with no noted version: doctor says it, --fix installs it again and notes it", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path log = handler_app("demo-kit");
  REQUIRE(cli({"package", "install", "--from", package_folder("tools", kKit).string()}).ok());
  const fs::path state = kHome / "packages" / "installed.toml";
  {  // as 0.5.0 recorded it
    auto t = toml::parse_file(state.string());
    auto* rows = t["addon"].as_array();
    REQUIRE(rows);
    REQUIRE(rows->at(0).as_table()->erase("host_version") == 1);
    std::ofstream(state) << t << "\n";
  }
  auto j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  CHECK_THAT(j.dump(), ContainsSubstring("demo-kit kit-a was installed before Paperboat noted which demo it was for: demo 0.1.6 may not load it"));

  fs::remove(log);
  const auto r = cli({"package", "doctor", "--fix", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("installed demo-kit kit-a again for demo 0.1.6\""));
  CHECK_THAT(slurp(log), ContainsSubstring("kit install kit-a --path "));
  CHECK(record("kit-a")["owner"] == "tools");
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  CHECK(j.dump().find("kit-a was installed before") == std::string::npos);
  CHECK(slurp(state).find("host_version") != std::string::npos);

  // one doctor found has nothing to be installed again from: never said
  REQUIRE(cli({"package", "remove", "tools"}).ok());
  std::ofstream(kHome / "apps" / "demo" / "kits.txt", std::ios::app) << "found\n";
  REQUIRE(cli({"package", "doctor", "--fix"}).exit_code >= 0);
  j = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  CHECK(j.dump().find("noted which demo") == std::string::npos);
  fs::remove_all(kHome);
}

// QA of P8, B10: the plan lost its columns on a long example id ("optimization/opt-01-beam-sizinginstall"); a name has
// no "/" in a manifest, so a dotted one as long
TEST_CASE("package install --dry-run and package info keep their columns apart, whatever a name's length", "[cli][package]") {
  const fs::path dir = package_folder("longnames", "[[addon]]\nkind = \"a-rather-long-kind-name\"\nname = \"optimization.opt-01-beam-sizing\"\nsource = { path = \"kits/kit-a\" }\n" + kKit);
  const auto plan = cli({"package", "install", "--from", dir.string(), "--dry-run"});
  INFO(plan.stdout_text << plan.stderr_text);
  CHECK_THAT(plan.stdout_text, ContainsSubstring("  a-rather-long-kind-name  optimization.opt-01-beam-sizing  pending "));
  // a short row keeps its place in the same columns (its state is whatever handles demo-kit now)
  CHECK_THAT(plan.stdout_text, ContainsSubstring("  demo-kit                 kit-a                            "));
  const auto info = cli({"package", "info", "--from", dir.string()});
  INFO(info.stdout_text << info.stderr_text);
  CHECK_THAT(info.stdout_text, ContainsSubstring("  a-rather-long-kind-name  optimization.opt-01-beam-sizing  kits/kit-a\n"));
  CHECK_THAT(info.stdout_text, ContainsSubstring("  demo-kit                 kit-a                            kits/kit-a\n"));
}

TEST_CASE("package install --from a folder: each add-on to its handler, recorded as the package's; one waits", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("tools", kKit + kRuntime + kWaits);
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(log) == "kit list --json\nkit install kit-a --path " + (dir / "kits" / "kit-a").string() + "\n");  // what the app has, asked first
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt" / "runtime.toml"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("installed tools 1.0.0"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("later-kind waits"));
  // what a package brings the apps is "app packages" wherever the CLI says it (the table's head, the status line)
  const auto listed = cli({"package", "list"});
  CHECK_THAT(listed.stdout_text, ContainsSubstring("APP PACKAGES"));
  CHECK_THAT(listed.stdout_text, !ContainsSubstring("ADD-ONS"));
  CHECK_THAT(cli({"package", "status"}).stdout_text, ContainsSubstring("loose app packages"));

  auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["name"] == "tools");
  CHECK(pk[0]["version"] == "1.0.0");
  CHECK(pk[0]["source"] == fs::absolute(dir).string());
  CHECK(pk[0]["addons"] == 2);
  CHECK(pk[0]["pending"] == 1);
  CHECK(record("kit-a")["owner"] == "tools");
  CHECK(record("kit-a")["source"] == (dir / "kits" / "kit-a").string());
  CHECK(record("tinyrt")["owner"] == "tools");
  CHECK(record("waits")["state"] == "pending");
  CHECK_THAT(cli({"addon", "remove", "demo-kit", "kit-a"}).stderr_text, ContainsSubstring("came with package tools"));
  r = cli({"package", "install", "--from", dir.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("tools 1.0.0 is installed"));

  r = cli({"package", "remove", "tools"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a\n"));
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));
  CHECK(addons().empty());
  CHECK(packages_installed().empty());
  CHECK(cli({"package", "remove", "tools"}).exit_code == 2);
  remove_app("demo");
}

// Release QA (pb#322): an add-on waiting for its kind is not a problem: nothing takes the kind yet, as designed.
TEST_CASE("package doctor: an add-on waiting for its kind is not a problem (pb#322)", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("waiter", kKit + kWaits);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  REQUIRE(record("waits")["state"] == "pending");
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kit-a","installed":true}])";  // what the app says it has
  auto r = cli({"package", "doctor", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 0);
  CHECK(json::parse(r.stdout_text)["problems"].empty());
  r = cli({"package", "doctor", "--fix"});
  CHECK(r.exit_code == 0);
  CHECK(record("waits")["state"] == "pending");  // kept: it installs when its kind comes
  REQUIRE(cli({"package", "remove", "waiter"}).ok());
  CHECK(addons().empty());
  fs::remove(kHome / "demo-list.json");
  remove_app("demo");
}

TEST_CASE("package install: an add-on that fails rolls back the ones before it", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("breaking", kRuntime + "[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  const auto r = cli({"package", "install", "--from", dir.string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("rolled back"));
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tinyrt"));  // the runtime it had added is gone again
  CHECK(addons().empty());
  CHECK(packages_installed().empty());
  remove_app("demo");
}

// A toolkit you added by hand that a package then took over was never built again: `package update` said it had updated,
// and what you had added stayed
TEST_CASE("package update builds its own over an app's add-on it took over from you", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path log = handler_app("demo-kit"), broken = kHome / "break-once";
  {  // an install that fails once, when asked to
    const fs::path bin = kHome / "apps" / "demo" / "bin" / "demo";
    const std::string script = slurp(bin);
    const auto at = script.find('\n', script.find("echo ")) + 1;
    std::ofstream(bin) << script.substr(0, at) << "[ \"$2\" = install ] && [ -e '" << broken.string() << "' ] && rm '" << broken.string() << "' && exit 3\n"
                       << script.substr(at);
  }
  const fs::path mine = kHome / "mine" / "kit-a";
  fs::create_directories(mine);
  std::ofstream(mine / "kit.toml") << "name = \"kit-a\"\n";
  REQUIRE(cli({"addon", "add", "demo-kit", mine.string()}).ok());
  const fs::path dir = package_folder("taker", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  CHECK(record("kit-a")["owner"] == "taker");
  const auto release = [&](const std::string& version) {
    std::ofstream(dir / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"taker\"\nversion = \"" << version << "\"\n"
                                                  << kKit;
  };
  const std::string its = "kit install kit-a --path " + (dir / "kits" / "kit-a").string(), yours = "kit install kit-a --path " + mine.string();
  release("1.1.0");
  const auto dry = json::parse(cli({"package", "update", "taker", "--dry-run", "--json"}).stdout_text);
  CHECK(dry[0]["plan"]["addons"][0]["state"] == "install");

  // the package's can't be built: yours is built again, and the version you had is back
  std::ofstream(broken) << "";
  fs::remove(log);
  auto r = cli({"package", "update", "taker"});
  CHECK_FALSE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("your demo-kit kit-a put back"));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("updated taker"));
  CHECK_THAT(slurp(log), ContainsSubstring(its));
  CHECK_THAT(slurp(log), ContainsSubstring(yours));
  CHECK(packages_installed()[0]["version"] == "1.0.0");
  CHECK(record("kit-a")["owner"] == "taker");

  fs::remove(log);
  r = cli({"package", "update", "taker"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("updated taker 1.0.0 → 1.1.0\n  demo-kit kit-a (the package's, in place of the one you added)"));
  CHECK_THAT(slurp(log), ContainsSubstring(its));
  CHECK_THAT(slurp(log), !ContainsSubstring(yours));
  REQUIRE(cli({"package", "remove", "taker"}).ok());
  CHECK(record("kit-a")["owner"] == "loose");  // one you had: it stays when the package goes
  remove_app("demo");
}

TEST_CASE("package install: a loose add-on it lists is adopted, not installed again", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("adopter", kKit);
  REQUIRE(cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string()}).ok());
  CHECK(record("kit-a")["owner"] == "loose");
  const auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["addons"][0]["state"] == "adopt");
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (dir / "kits" / "kit-a").string() + "\n");  // once, by addon add
  CHECK(record("kit-a")["owner"] == "adopter");
  REQUIRE(cli({"package", "remove", "adopter"}).ok());
  CHECK(record("kit-a")["owner"] == "loose");  // yours before the package: it stays (review of pb#273)
  REQUIRE(cli({"addon", "remove", "demo-kit", "kit-a"}).ok());
  CHECK(addons().empty());
  remove_app("demo");
}

TEST_CASE("package install: dependencies must be installed and fit; remove refuses what another needs", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path base = package_folder("base", kRuntime), top = package_folder("top", "", "[dependencies]\nbase = \"^1.0.0\"\n");
  auto r = cli({"package", "install", "--from", top.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("needs package base ^1.0.0"));
  REQUIRE(cli({"package", "install", "--from", base.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", top.string()}).ok());
  r = cli({"package", "remove", "base"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("top needs it"));
  REQUIRE(cli({"package", "remove", "top"}).ok());
  REQUIRE(cli({"package", "remove", "base"}).ok());
  CHECK(packages_installed().empty());
  remove_app("demo");
}

TEST_CASE("package install --from git: the package's repository at a tag, its commit recorded", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("from-git", kKit);
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "."});
  git({"commit", "-q", "-m", "one"});
  git({"tag", "v1.0.0"});
  const std::string url = "file://" + dir.string();
  const auto r = cli({"package", "install", "--from", url + "@v1.0.0", "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const auto j = json::parse(r.stdout_text);
  CHECK(j["name"] == "from-git");
  CHECK(j["installed"].size() == 1);
  const auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["source"] == url + "@v1.0.0");
  CHECK(pk[0]["commit"].get<std::string>().size() == 40);
  CHECK(fs::is_empty(kHome / "cache" / "packages"));  // the checkout is gone once its add-ons are in
  REQUIRE(cli({"package", "remove", "from-git"}).ok());
  remove_app("demo");
}

// A runtime of the test's own, run natively by sh, whose [packages] keep a file per package in its volume: in the user
// volume for the user scope (user_start), in the project's otherwise. `user` false: it has no user scope.
void libs_runtime(bool user = true, const std::vector<std::pair<std::string, std::string>>& env = {}, bool versioned = false, bool git = true) {
  const fs::path file = kHome / "src" / "libs.runtime.toml";
  const std::string dir = versioned ? "vlibs" : "libs";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"libsrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n[env]\nUL = \"/work/user/libs\"\n"
                         "[packages]\nkind = \"demo-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                      // the versioned one keeps its own folder: its remove leaves a marker there, which no other test should list
                      << "start = 'L=\"$PAPERBOAT_DEPS/" << dir << "\"; mkdir -p \"$L\"; '\n"
                      << (user ? "user_start = 'L=\"$PAPERBOAT_DEPS/" + dir +
                                     "\"; mkdir -p \"$L\"; '\n"
                                     // the check: the adds on a scratch copy; a name starting Bad conflicts, as a resolver would say
                                     "user_check = 'S=$(mktemp -d); cp -R \"$L/.\" \"$S\"; L=$S; '\n"
                                     "user_check_end = 'true'\n"
                               : "")
                      // Kill*: the check (or add) killed, as SIGKILL would (pb#410)
                      // Offline*: the resolver can't reach the server, as Pkg says it offline (QA of P8, B7)
                      << "add = 'case {name} in Bad*) echo \"CONFLICT Unsatisfiable requirements detected for {name}\"; exit 3;; Kill*) kill -9 $$;; "
                         "Offline*) echo \"failed to clone from https://github.com/me/{name}.jl.git, error: GitError(Code:ERROR, Class:Net, failed to resolve address for github.com: Name or service not known)\"; exit 3;; "
                         "esac; touch \"$L/{name}\"; '\n"
                         "add_version = 'case {name} in Bad*) echo \"Unsatisfiable requirements detected for {name}\"; exit 3;; esac; echo {version} > \"$L/{name}\"; '\n"
                         // from a URL, as Pkg adds one: the file keeps the URL, so a test sees how it went in
                         "add_url = 'n={name}; n=${n##*/}; echo {name} > \"$L/${n%.git}\"; '\n"
                      // a URL at a commit (a package's git source, pb#260): the file keeps both
                      // with a .offline beside them, the repository can't be reached
                      << (git ? "add_url_rev = 'if [ -e \"$L/.offline\" ]; then echo \"failed to resolve address for github.com\"; exit 3; fi; "
                                "n={name}; n=${n##*/}; echo {name} {version} > \"$L/${n%.git}\"; '\n"
                              : "")
                      <<
      // from a folder (a made package's, paperboat#259): its own name, so a test sees which way it went in, and
      // what the folder held
      "make = ['.lib']\nadd_path = 'ls \"$PAPERBOAT_SOURCE\" > \"$L/folder-{name}\"; '\n"
      // a .trace-<name> beside it: Julia's way to fail, the error line first and sixty frames after it (QA of 0.6.0, NB7)
      "remove = 'if [ -e \"$L/.trace-{name}\" ]; then echo \"ERROR: Pkg could not remove {name}: the reason\"; i=0; while [ $i -lt 60 ]; do echo \"  [$i] frame_$i at /depot/packages/Pkg/path/to/a/file.jl:$i\"; i=$((i+1)); done; exit 1; fi; rm -f \"$L/{name}\"; '\n"
      "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] && echo \"PKG ${f##*/} 1\"; done; true'\n"
                      // a remove that names the version it was given, so a test sees which one went
                      << (versioned ? "remove_version = 'rm \"$L/{name}\"; echo {version} > \"$L/removed-{name}-{version}\"; '\n" : "");
  const auto r = cli({"addon", "add", "runtime", file.string()}, {}, env);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
}
const std::vector<std::pair<std::string, std::string>> kNative = {{"PAPERBOAT_BACKENDS", "native"}};
std::vector<std::string> names_in(const std::string& out) {
  const json j = json::parse(out);  // kept: a range over a temporary's member dangles
  std::vector<std::string> n;
  for (const auto& p : j["packages"]) n.push_back(p["name"]);
  return n;
}
json kind_row(const std::string& kind) {
  for (const auto& k : json::parse(cli({"addon", "kinds", "--json"}).stdout_text))
    if (k["kind"] == kind) return k;
  return json();
}

// the Make a package dialog's "It becomes": a runtime's kind is what it is, the runtime kept apart (#371)
TEST_CASE("addon kinds: a runtime's kind says what it is, its runtime is in by", "[cli][package]") {
  const json julia = kind_row("julia-package");
  REQUIRE(julia.is_object());
  CHECK(julia["label"] == "Julia package");
  CHECK_THAT(julia["by"].get<std::string>(), ContainsSubstring("julia"));
  CHECK_THAT(julia["by"].get<std::string>(), !ContainsSubstring("Julia package"));
  CHECK(kind_row("python-package")["label"] == "Python package");
  CHECK(kind_row("modelica-library")["label"] == "Modelica library");
  // where it goes is still said where an add-on is placed: the runtime, with its version
  const auto plan = cli({"package", "install", "--from", package_folder("jl", "[[addon]]\nkind = \"julia-package\"\nname = \"Crayons\"\nsource = { registry = \"General\", version = \"4.2.0\" }\n").string(), "--dry-run"});
  INFO(plan.stdout_text << plan.stderr_text);
  CHECK_THAT(plan.stdout_text, ContainsSubstring("runtime"));
}

// A made package (paperboat#259): a runtime's add-on from a path installs through its [packages] add_path, by the add-on's
// name. QA on 0.3.1: a Julia or Modelica package made from files installed with 0 add-ons, the plan having skipped it
// "until pb#260". From git, see the add_url_rev test below.
TEST_CASE("a runtime's add-on from a path (a made package's) installs through add_path, and is the package's", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const fs::path dir = package_folder("made-lib", "[[addon]]\nkind = \"demo-lib\"\nname = \"MadeLib\"\nsource = { path = \"kits/kit-a\" }\n");
  const auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}, {}, kNative).stdout_text);
  CHECK(plan["ok"] == true);
  CHECK(addon(plan, "MadeLib")["state"] == "install");
  const auto r = cli({"package", "install", "--from", dir.string(), "--json"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const json j = json::parse(r.stdout_text, nullptr, false);
  CHECK(j["installed"].size() == 1);
  CHECK(j["skipped"].empty());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"folder-MadeLib"});
  CHECK(record("MadeLib")["owner"] == "made-lib");
  REQUIRE(cli({"package", "remove", "made-lib"}, {}, kNative).ok());
  // the runtime's file is folder-MadeLib, the record's MadeLib: removed by name, else a test after this one lists it
  cli({"package", "remove", "libsrt", "folder-MadeLib"}, {}, kNative);
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  CHECK(addons().empty());
}

// Review of pb#295: the version an add put in is recorded, and remove takes that version only (natively omc's user scope
// is the host's own ~/.openmodelica/libraries, where other versions of the library may be the user's own).

TEST_CASE("a runtime's add-on from git installs as the repository at its pinned commit (add_url_rev, pb#260)", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const std::string url = "https://example.invalid/me/GitLib.jl.git", commit = "0123456789abcdef0123456789abcdef01234567";
  const auto addon_at = [&](const std::string& extra) {
    return "[[addon]]\nkind = \"demo-lib\"\nname = \"GitLib\"\nsource = { git = \"" + url + "\", tag = \"v0.2.0\", commit = \"" + commit + "\"" + extra +
           " }\n";
  };
  const fs::path dir = package_folder("git-lib", addon_at(""));
  auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}, {}, kNative).stdout_text);
  CHECK(addon(plan, "GitLib")["state"] == "install");
  auto r = cli({"package", "install", "--from", dir.string(), "--json"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  // the runtime was given the URL and the commit: never a checkout, nor the tag (which can move)
  const auto listed = cli({"package", "list", "libsrt", "--json"}, {}, kNative);
  CHECK(names_in(listed.stdout_text) == std::vector<std::string>{"GitLib.jl"});
  const json rec = record("GitLib");
  CHECK(rec["owner"] == "git-lib");
  CHECK(rec["source"] == url + "@v0.2.0");
  CHECK_FALSE(fs::exists(kHome / "cache" / "addons" / "pkg-demo-lib-GitLib"));
  std::string given;
  std::getline(std::ifstream(kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs" / "GitLib.jl"), given);
  CHECK(given == url + " " + commit);
  REQUIRE(cli({"package", "remove", "git-lib"}, {}, kNative).ok());
  CHECK(record("GitLib").is_null());
  fs::remove(kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs" / "GitLib.jl");  // this runtime's remove takes a name, not the URL's file

  // a subfolder of a repository is that folder, through add_path (P9 PR 3): planned to install; the install itself is
  // the test of git and archive sources below
  package_folder("git-lib", addon_at(", subdir = \"sub\""));
  plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}, {}, kNative).stdout_text);
  CHECK(addon(plan, "GitLib")["state"] == "install");

  // a runtime without add_url_rev: left out, and the why names what it lacks
  libs_runtime(true, kNative, false, false);
  package_folder("git-lib", addon_at(""));
  plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}, {}, kNative).stdout_text);
  CHECK(addon(plan, "GitLib")["state"] == "skipped");
  CHECK_THAT(addon(plan, "GitLib")["why"].get<std::string>(), ContainsSubstring("no [packages] add_url_rev"));
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}
// One you added from an address, taken over by a package that has another commit (JulixBase, added before it came
// with Julix): doctor says which one runs, and `addon remove` puts the package's own in its place, or changes nothing.
TEST_CASE("a runtime's add-on you added from git, taken over by a package, gives way to the package's on addon remove", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const std::string url = "https://example.invalid/me/TakenLib.git", yours(40, 'a'), theirs(40, 'b');
  const fs::path libs = kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs";
  const auto given = [&] {
    std::string line;
    std::getline(std::ifstream(libs / "TakenLib"), line);
    return line;
  };
  REQUIRE(cli({"addon", "add", "demo-lib", url + "@" + yours}, {}, kNative).ok());
  const fs::path dir = package_folder("takes-over", "[[addon]]\nkind = \"demo-lib\"\nname = \"TakenLib\"\nsource = { git = \"" + url +
                                                        "\", tag = \"v0.4.0\", commit = \"" + theirs + "\" }\n");
  REQUIRE(cli({"package", "install", "--from", dir.string()}, {}, kNative).ok());
  CHECK(record("TakenLib")["owner"] == "takes-over");
  CHECK(given() == url + " " + yours);  // yours still runs

  const auto said = cli({"package", "doctor"}, {}, kNative).stdout_text;
  CHECK_THAT(said, ContainsSubstring("TakenLib here is the one you added"));
  CHECK_THAT(said, ContainsSubstring("paperboat addon remove demo-lib TakenLib"));
  cli({"package", "doctor", "--fix"}, {}, kNative);
  CHECK(given() == url + " " + yours);  // --fix leaves it

  std::ofstream(libs / ".offline") << "";
  auto r = cli({"addon", "remove", "demo-lib", "TakenLib"}, {}, kNative);
  CHECK_FALSE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("TakenLib stays the one you added"));
  CHECK(given() == url + " " + yours);
  CHECK(record("TakenLib")["commit"] == yours);
  fs::remove(libs / ".offline");

  r = cli({"addon", "remove", "demo-lib", "TakenLib"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(given() == url + " " + theirs);
  CHECK(record("TakenLib")["commit"] == theirs);
  CHECK(record("TakenLib")["owner"] == "takes-over");
  CHECK_THAT(cli({"package", "doctor"}, {}, kNative).stdout_text, !ContainsSubstring("you added"));
  // the package's now: it goes with its package
  CHECK_THAT(cli({"addon", "remove", "demo-lib", "TakenLib"}, {}, kNative).stderr_text, ContainsSubstring("came with package takes-over"));
  // added again from your address, after the package's: yours runs, and it is still the package's
  REQUIRE(cli({"addon", "add", "demo-lib", url + "@" + yours}, {}, kNative).ok());
  CHECK(record("TakenLib")["owner"] == "takes-over");
  CHECK_THAT(cli({"package", "doctor"}, {}, kNative).stdout_text, ContainsSubstring("TakenLib here is the one you added"));
  REQUIRE(cli({"addon", "remove", "demo-lib", "TakenLib"}, {}, kNative).ok());
  CHECK(given() == url + " " + theirs);
  REQUIRE(cli({"package", "remove", "takes-over"}, {}, kNative).ok());
  CHECK(record("TakenLib").is_null());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// The git form of a runtime's add-on (the doc bot's JulixPlot): `addon add <kind> <git url>@<tag>`, and the old
// `package add <runtime> <git url>@<tag>`. The runtime fetches the repository itself (add_url_rev), so the tag is
// resolved to its commit first: the runtime is given the URL and that commit, never the tag. `@<commit>` pins a commit.
TEST_CASE("a runtime's add-on from <git url>@<tag> is the repository at the tag's commit (add_url_rev)", "[cli][addon]") {
  // a runtime whose packages are named as Julia names a repository's (TagLib.jl → TagLib)
  const fs::path file = kHome / "src" / "tag.runtime.toml";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"tagrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n"
                         "[packages]\nkind = \"tag-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                         "start = 'L=\"$PAPERBOAT_DEPS/taglibs\"; mkdir -p \"$L\"; '\n"
                         "user_start = 'L=\"$PAPERBOAT_DEPS/taglibs\"; mkdir -p \"$L\"; '\n"
                         // by name, only what its registry has (Pkg: "could not be resolved")
                         "add = 'case {name} in Known) touch \"$L/{name}\";; *) echo \"{name} not found in registry\"; exit 1;; esac; '\n"
                         "add_url = 'n={name}; n=${n##*/}; echo {name} > \"$L/${n%%.*}\"; '\n"
                         "add_url_rev = 'n={name}; n=${n##*/}; echo {name} {version} > \"$L/${n%%.*}\"; '\n"
                         "remove = 'rm -f \"$L/{name}\"; '\n"
                         // FROM <name> folder <where>: the runtime says a package is a folder's (as Julia's Pkg does for a developed one)
                         "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] || continue; n=${f##*/}; echo \"PKG $n 1\"; "
                         "[ \"$n\" = Dev ] && echo \"FROM $n folder /home/me/my dev/$n\"; done; true'\n";
  REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());
  const fs::path repo = kHome / "repos" / "TagLib.jl";
  fs::remove_all(repo);
  fs::create_directories(repo);
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    const auto r = ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20));
    REQUIRE(r.ok());
    return r.stdout_text.substr(0, r.stdout_text.find_last_not_of('\n') + 1);
  };
  const auto commit = [&](const std::string& text) {
    std::ofstream(repo / "Project.toml") << text;
    git({"add", "."});
    git({"commit", "-q", "-m", text});
    return git({"rev-parse", "HEAD"});
  };
  git({"init", "-q", "-b", "main"});
  const std::string one = commit("one\n");
  git({"tag", "-a", "-m", "v0.2.0", "v0.2.0"});
  const std::string two = commit("two\n");  // main is past the tag
  const std::string url = "file://" + repo.string();
  const fs::path given = kHome / "state" / "deps" / "tagrt-0-1" / "user" / "taglibs" / "TagLib";
  const auto read_given = [&] {
    std::string line;
    std::getline(std::ifstream(given), line);
    return line;
  };

  auto r = cli({"addon", "add", "tag-lib", url + "@v0.2.0"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(read_given() == url + " " + one);  // the URL and the tag's commit, not main's
  json rec = record("TagLib");  // named as the runtime lists it, so remove finds it
  CHECK(rec["source"] == url + "@v0.2.0");
  CHECK(rec["commit"] == one);
  CHECK(rec["version"] == "1");
  // `package list` says where each package is from when it is not the registry's: Paperboat's record (a git address), or
  // the runtime's own FROM line (a folder); a registry's has no `from`
  std::ofstream(given.parent_path() / "Dev") << "dev\n";
  std::ofstream(given.parent_path() / "Plain") << "registry\n";
  json listed = json::parse(cli({"package", "list", "tagrt", "--json"}, {}, kNative).stdout_text)["packages"];
  const auto from = [&](const std::string& name) {
    for (const auto& p : listed)
      if (p["name"] == name) return p.contains("from") ? p["from"] : json("none");
    return json("missing");
  };
  CHECK(from("TagLib") == json{{"kind", "git"}, {"where", url + "@v0.2.0"}});
  CHECK(from("Dev") == json{{"kind", "folder"}, {"where", "/home/me/my dev/Dev"}});
  CHECK(from("Plain") == "none");
  // one added by its registry name is recorded with that name as its source: no `from`
  REQUIRE(cli({"addon", "add", "tag-lib", "Known"}, {}, kNative).ok());
  listed = json::parse(cli({"package", "list", "tagrt", "--json"}, {}, kNative).stdout_text)["packages"];
  CHECK(from("Known") == "none");
  REQUIRE(cli({"addon", "remove", "tag-lib", "Known"}, {}, kNative).ok());
  fs::remove(given.parent_path() / "Dev");
  fs::remove(given.parent_path() / "Plain");

  // the tag moved: the same add says so, and pins where it is now
  git({"tag", "-f", "-a", "-m", "moved", "v0.2.0", two});
  r = cli({"addon", "add", "tag-lib", url + "@v0.2.0"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("v0.2.0 has moved"));
  CHECK(read_given() == url + " " + two);
  CHECK(record("TagLib")["commit"] == two);
  REQUIRE(cli({"addon", "remove", "tag-lib", "TagLib"}, {}, kNative).ok());
  CHECK_FALSE(fs::exists(given));
  CHECK(record("TagLib").is_null());

  // the old form, at a full commit: given as it is
  r = cli({"package", "add", "tagrt", url + "@" + one}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(read_given() == url + " " + one);
  rec = record("TagLib");
  CHECK(rec["commit"] == one);
  CHECK(rec["source"] == url + "@" + one);
  REQUIRE(cli({"addon", "remove", "tag-lib", "TagLib"}, {}, kNative).ok());

  // a tag that isn't there: nothing is added, nothing recorded
  r = cli({"addon", "add", "tag-lib", url + "@v9.9.9"}, {}, kNative);
  CHECK_FALSE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("has no tag v9.9.9"));
  CHECK_FALSE(fs::exists(given));
  CHECK(record("TagLib").is_null());

  // by name, where the runtime's registry hasn't it but an index's package brings it (JulixPlot is julixplot's): the
  // failure says which package to install
  const fs::path index = kHome / "indexes-src" / "taglab";
  fs::remove_all(index);
  fs::create_directories(index / "packages" / "taglib");
  std::ofstream(index / "index.toml") << "paperboat-index = 1\nname = \"taglab\"\n";
  std::ofstream(index / "packages" / "taglib" / "0.2.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"taglib\"\nversion = \"0.2.0\"\n[[addon]]\nkind = \"tag-lib\"\nname = \"TagLib\"\n"
      << "provides = [\"TagLib\"]\nsource = { git = \"https://example.org/me/TagLib.jl.git\", tag = \"v0.2.0\", commit = \"" << one << "\" }\n";
  REQUIRE(cli({"index", "add", "taglab", index.string()}).ok());
  for (const auto& form : {std::vector<std::string>{"addon", "add", "tag-lib", "TagLib"}, std::vector<std::string>{"package", "add", "tagrt", "TagLib"}}) {
    r = cli(form, {}, kNative);
    CHECK_FALSE(r.ok());
    CHECK_THAT(r.stderr_text, ContainsSubstring("TagLib not found in registry"));
    CHECK_THAT(r.stderr_text, ContainsSubstring("TagLib comes in the package taglib: paperboat package install taglib"));
  }
  REQUIRE(cli({"index", "remove", "taglab"}).ok());
  r = cli({"addon", "add", "tag-lib", "Other"}, {}, kNative);  // nothing brings it: no hint
  CHECK_FALSE(r.ok());
  CHECK_THAT(r.stderr_text, !ContainsSubstring("comes in the package"));
  CHECK(record("TagLib").is_null());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "tagrt"}).ok());
}
TEST_CASE("addon remove of a runtime's add-on takes the version it recorded, not every version", "[cli][package-install]") {
  libs_runtime(true, kNative, true);
  REQUIRE(cli({"addon", "add", "demo-lib", "Foo@2"}, {}, kNative).ok());
  CHECK(record("Foo")["version"] == "1");  // what the runtime's list says it has
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"removed-Foo-1"});
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// QA on 0.4.0 (pb#411): addon add --dry-run is the check alone. It added the package and wrote installed.toml without
// the write lock, so a later real add recorded it as there before. And a check that was killed isn't a conflict (pb#410).
TEST_CASE("addon add --dry-run checks and adds nothing; a killed check says it stopped", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const auto state = [] {
    std::ifstream in(kHome / "installed.toml");
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const std::string before = state();
  auto r = cli({"addon", "add", "demo-lib", "Foo", "--dry-run"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("Foo: the check against your packages passed; nothing was added (--dry-run)"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("write lock"));
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text).empty());
  CHECK(record("Foo").is_null());
  CHECK(state() == before);
  const auto j = json::parse(cli({"addon", "add", "demo-lib", "Foo@2", "--dry-run", "--json"}, {}, kNative).stdout_text);
  CHECK(j["dry_run"] == true);
  CHECK(j["checked"] == true);
  CHECK(j["version"] == "2");
  // a conflict is refused as it is without --dry-run
  r = cli({"addon", "add", "demo-lib", "BadFoo", "--dry-run"}, {}, kNative);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was changed:\nUnsatisfiable requirements detected for BadFoo"));  // the reason alone: CONFLICT is the runtime's mark for it
  CHECK_THAT(r.stderr_text, !ContainsSubstring("CONFLICT"));
  // a killed check: no conflict to tell, it stopped
  r = cli({"addon", "add", "demo-lib", "KillFoo"}, {}, kNative);
  INFO(r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("the check of KillFoo against your packages stopped before it finished"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("conflicts with your packages"));
  CHECK(record("KillFoo").is_null());
  // offline: the cause first, not a conflict (QA of P8, B7)
  r = cli({"addon", "add", "demo-lib", "OfflineFoo"}, {}, kNative);
  INFO(r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("OfflineFoo can't be installed: github.com can't be reached (offline?); nothing was changed:\n"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("failed to resolve address for github.com"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("conflicts with your packages"));
  CHECK(record("OfflineFoo").is_null());
  // a kind with no check: --dry-run is refused, nothing done
  r = cli({"addon", "add", "runtime", (kHome / "src" / "libs.runtime.toml").string(), "--dry-run"}, {}, kNative);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("an app package of kind runtime has nothing to check"));
  // then the real add records it as its own, not as there before
  REQUIRE(cli({"addon", "add", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(record("Foo").value("there_before", std::string()).empty());
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text).empty());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// Natively omc's user scope is the host's ~/.openmodelica/libraries, a folder per name and version, shared with
// OMEdit. An add records the version that is new in the list, so remove never takes a copy that was there before.
// pb#477: omc installs a library's dependencies and keeps a folder per version, so nothing else takes them out
TEST_CASE("removing a runtime's package takes out what its add brought, unless it is yours or was there before", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path host = kHome / "hostlibs", file = kHome / "src" / "dep.runtime.toml";
  fs::create_directories(host);
  fs::create_directories(file.parent_path());
  std::ofstream(host / "Lib 4.1.0").put('\n');  // another tool's copy
  std::ofstream(host / "Dep 4.1.0").put('\n');
  const std::string start = "L='" + host.string() + "'; ";
  std::ofstream(file) << "name = \"deprt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n"
                         "[packages]\nkind = \"dep-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                      << "start = \"" << start << "\"\nuser_start = \"" << start << "\"\n"
                      // Lib brings Dep at its own version, as Modelica brings Complex
                      << "add = 'touch \"$L/{name} 4.0.0\"; '\n"
                         "add_version = 'touch \"$L/{name} {version}\"; if [ {name} = Lib ]; then touch \"$L/Dep {version}\"; fi; '\n"
                         "remove = 'rm -f \"$L/{name} \"*; '\nremove_version = 'rm \"$L/{name} {version}\"; '\n"
                         "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] && echo \"PKG ${f##*/}\"; done; true'\n";
  REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());
  const auto add = [](const std::string& what) {
    const auto r = cli({"addon", "add", "dep-lib", what}, {}, kNative);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
  };
  const auto remove = [](const std::string& name) {
    const auto r = cli({"addon", "remove", "dep-lib", name}, {}, kNative);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return r.stderr_text;
  };

  add("Lib@4.0.0");
  CHECK_THAT(remove("Lib"), ContainsSubstring("removed Dep 4.0.0: it came with Lib"));
  CHECK_FALSE(fs::exists(host / "Dep 4.0.0"));
  CHECK(fs::exists(host / "Dep 4.1.0"));
  CHECK(fs::exists(host / "Lib 4.1.0"));

  // switched to another version: what both brought goes when it is removed
  add("Lib@4.0.0");
  add("Lib@4.2.0");
  CHECK(fs::exists(host / "Dep 4.0.0"));  // kept while Lib is: the new version may use it
  remove("Lib");
  CHECK_FALSE(fs::exists(host / "Dep 4.0.0"));
  CHECK_FALSE(fs::exists(host / "Dep 4.2.0"));

  // added by you since: it stays, and is then yours to remove
  add("Lib@4.0.0");
  add("Dep@4.0.0");
  remove("Lib");
  CHECK(fs::exists(host / "Dep 4.0.0"));
  remove("Dep");
  CHECK_FALSE(fs::exists(host / "Dep 4.0.0"));

  // one added since may use it: it stays for that one, whatever goes or is added again first, and goes with the last
  add("Lib@4.0.0");
  add("Other@1.0.0");
  remove("Lib");
  CHECK(fs::exists(host / "Dep 4.0.0"));
  add("Lib@4.2.0");  // brings its own
  remove("Other");
  CHECK(fs::exists(host / "Dep 4.0.0"));
  add("Other@1.0.0");
  add("Lib@4.3.0");  // Other may use what the 4.2.0 brought
  remove("Lib");
  CHECK_FALSE(fs::exists(host / "Dep 4.3.0"));
  CHECK(fs::exists(host / "Dep 4.2.0"));
  CHECK_THAT(remove("Other"), ContainsSubstring("removed Dep 4.2.0: it came with Other"));
  CHECK_FALSE(fs::exists(host / "Dep 4.0.0"));
  CHECK(fs::exists(host / "Dep 4.1.0"));
  fs::remove_all(kHome);
}

TEST_CASE("an add records the version it put in, not one the folder already had (pb#257)", "[cli][package-install]") {
  const fs::path host = kHome / "hostlibs", file = kHome / "src" / "multi.runtime.toml";
  fs::create_directories(host);
  fs::create_directories(file.parent_path());
  std::ofstream(host / "Foo 4.1.0").put('\n');  // OMEdit's copy
  const std::string start = "L='" + host.string() + "'; ";
  std::ofstream(file) << "name = \"multirt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n"
                         "[packages]\nkind = \"multi-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                      << "start = \"" << start << "\"\nuser_start = \"" << start << "\"\n"
                      << "add = 'touch \"$L/{name} 4.1.0\"; '\nadd_version = 'touch \"$L/{name} {version}\"; '\n"
                         "remove = 'rm -f \"$L/{name} \"*; '\nremove_version = 'rm \"$L/{name} {version}\"; '\n"
                         "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] && echo \"PKG ${f##*/}\"; done; true'\n";
  REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());

  auto r = cli({"addon", "add", "multi-lib", "Foo@4.0.0"}, {}, kNative);  // sorts before OMEdit's 4.1.0
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(record("Foo")["version"] == "4.0.0");
  REQUIRE(cli({"addon", "remove", "multi-lib", "Foo"}, {}, kNative).ok());
  CHECK(fs::exists(host / "Foo 4.1.0"));
  CHECK(!fs::exists(host / "Foo 4.0.0"));

  // an add that puts in nothing new (OMEdit has it already) records no version, and its remove leaves the copy
  r = cli({"addon", "add", "multi-lib", "Foo"}, {}, kNative);
  REQUIRE(r.ok());
  CHECK(record("Foo")["version"] == "");
  CHECK(record("Foo")["there_before"] == "4.1.0");
  REQUIRE(cli({"addon", "remove", "multi-lib", "Foo"}, {}, kNative).ok());
  CHECK(fs::exists(host / "Foo 4.1.0"));
  CHECK(addons("multi-lib").empty());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "multirt"}).ok());
}

// An add that replaces your record of a library (Upgrade all in Articula, a newer version asked for) takes the version
// the old record had put in off the disk, as package remove would: nothing is left behind unrecorded. One that was
// there before stays; a runtime that keeps one version (Julia, pip) has replaced it already, and nothing more goes.
// pb#343: switching to a version already on disk (one a dependency brought in) takes the old record's version off the
// disk as a fresh one does; the one switched to was there before, and stays when the add-on is removed.
TEST_CASE("an add of a version already on disk removes the version the old record had put in (pb#343)", "[cli][package-install]") {
  const fs::path host = kHome / "switchlibs", file = kHome / "src" / "multi3.runtime.toml";
  fs::create_directories(host);
  fs::create_directories(file.parent_path());
  const std::string start = "L='" + host.string() + "'; ";
  std::ofstream(file) << "name = \"multi3rt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n"
                         "[packages]\nkind = \"multi3-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                      << "start = \"" << start << "\"\nuser_start = \"" << start << "\"\n"
                      << "add = 'touch \"$L/{name} 9.9.9\"; '\nadd_version = 'touch \"$L/{name} {version}\"; '\n"
                         "remove = 'rm -f \"$L/{name} \"*; '\nremove_version = 'rm \"$L/{name} {version}\"; '\n"
                         "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] && echo \"PKG ${f##*/}\"; done; true'\n";
  REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());
  REQUIRE(cli({"addon", "add", "multi3-lib", "Complex@4.1.0"}, {}, kNative).ok());  // Paperboat put it in
  std::ofstream(host / "Complex 3.2.1").put('\n');                                 // another library brought this one
  auto r = cli({"addon", "add", "multi3-lib", "Complex@3.2.1"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(record("Complex")["there_before"] == "3.2.1");
  CHECK_FALSE(fs::exists(host / "Complex 4.1.0"));  // the old record's: nothing is left that no record names
  CHECK_THAT(r.stderr_text, ContainsSubstring("removed Complex 4.1.0: 3.2.1 replaces it"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("3.2.1"));  // the list it prints is after the removal (QA's nit)
  CHECK_THAT(r.stdout_text, !ContainsSubstring("4.1.0"));
  REQUIRE(cli({"addon", "remove", "multi3-lib", "Complex"}, {}, kNative).ok());
  CHECK(fs::exists(host / "Complex 3.2.1"));  // there before: it stays
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "multi3rt"}).ok());
  fs::remove_all(host);
}

TEST_CASE("an add that replaces your record of a library removes the version it had put in (review of articula#206)", "[cli][package-install]") {
  const fs::path host = kHome / "replacelibs", file = kHome / "src" / "multi2.runtime.toml";
  fs::create_directories(host);
  fs::create_directories(file.parent_path());
  const std::string start = "L='" + host.string() + "'; ";
  const auto runtime = [&](const std::string& name, const std::string& add_version) {
    std::ofstream(file) << "name = \"" << name << "\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                                  "[native]\nrequires = \"sh\"\n"
                                                  "[packages]\nkind = \"multi2-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                        << "start = \"" << start << "\"\nuser_start = \"" << start << "\"\n"
                        << "add = 'touch \"$L/{name} 9.9.9\"; '\nadd_version = '" << add_version << "'\n"
                                                                                                    "remove = 'rm -f \"$L/{name} \"*; '\nremove_version = 'rm \"$L/{name} {version}\"; touch \"$L/.removed-{name}-{version}\"; '\n"
                                                                                                    "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] && echo \"PKG ${f##*/}\"; done; true'\n";
    REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());
  };
  runtime("multi2rt", "touch \"$L/{name} {version}\"; ");  // omc's: a folder per version, side by side

  REQUIRE(cli({"addon", "add", "multi2-lib", "Foo@1.0.0"}, {}, kNative).ok());
  auto r = cli({"addon", "add", "multi2-lib", "Foo@2.0.0"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(record("Foo")["version"] == "2.0.0");
  CHECK(fs::exists(host / "Foo 2.0.0"));
  CHECK_FALSE(fs::exists(host / "Foo 1.0.0"));  // the one the old record had put in
  // the same version again: still the one you added, never "there before" (so its remove takes it)
  REQUIRE(cli({"addon", "add", "multi2-lib", "Foo@2.0.0"}, {}, kNative).ok());
  CHECK(record("Foo")["version"] == "2.0.0");
  CHECK(record("Foo")["there_before"] == "");
  REQUIRE(cli({"addon", "remove", "multi2-lib", "Foo"}, {}, kNative).ok());
  CHECK_FALSE(fs::exists(host / "Foo 2.0.0"));
  CHECK_FALSE(fs::exists(host / "Foo 1.0.0"));

  // there before (OMEdit's copy): your record said so, and it stays when a newer one goes in
  std::ofstream(host / "Bar 1.0.0").put('\n');
  std::ofstream(kHome / "packages" / "installed.toml", std::ios::app)
      << "\n[[addon]]\nkind = 'multi2-lib'\nname = 'Bar'\nowner = 'loose'\nby = 'runtime multi2rt'\nsource = 'Bar'\nthere_before = '1.0.0'\n";
  REQUIRE(cli({"addon", "add", "multi2-lib", "Bar@2.0.0"}, {}, kNative).ok());
  CHECK(record("Bar")["version"] == "2.0.0");
  CHECK(fs::exists(host / "Bar 1.0.0"));
  REQUIRE(cli({"addon", "remove", "multi2-lib", "Bar"}, {}, kNative).ok());
  CHECK(fs::exists(host / "Bar 1.0.0"));
  fs::remove(host / "Bar 1.0.0");
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "multi2rt"}).ok());

  // one version at a time (an add replaces it, as Pkg and pip do): the old one isn't listed after, so nothing more goes
  runtime("single2rt", "rm -f \"$L/{name} \"*; touch \"$L/{name} {version}\"; ");
  REQUIRE(cli({"addon", "add", "multi2-lib", "Baz@1.0.0"}, {}, kNative).ok());
  REQUIRE(cli({"addon", "add", "multi2-lib", "Baz@2.0.0"}, {}, kNative).ok());
  CHECK(record("Baz")["version"] == "2.0.0");
  CHECK(fs::exists(host / "Baz 2.0.0"));
  CHECK_FALSE(fs::exists(host / ".removed-Baz-1.0.0"));
  REQUIRE(cli({"addon", "remove", "multi2-lib", "Baz"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "single2rt"}).ok());
}

// A runtime of someone else's without user_start can't install its kind at all now: said, never a --project to try.
TEST_CASE("a runtime's kind without user scope: its add-on is skipped, never failed; addon add says why", "[cli][package-install]") {
  libs_runtime(false);
  CHECK(kind_row("demo-lib")["scope"] == "none");
  const fs::path dir = package_folder("lib-bits", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"1\" }\n");
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("libsrt has no user scope"));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("--project"));
  CHECK(addons("demo-lib").empty());
  REQUIRE(cli({"package", "remove", "lib-bits"}).ok());
  r = cli({"addon", "add", "demo-lib", "Foo"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("libsrt has no user scope"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("--project"));
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// QA of 0.6.0, NB7: a package never added said a cut-off trace; a remove that fails keeps its error line.
TEST_CASE("package remove <runtime> <name>: one never added is said so; a failing remove keeps its error line (NB7)", "[cli][package-install]") {
  libs_runtime(true, kNative);
  REQUIRE(cli({"addon", "add", "demo-lib", "Foo"}, {}, kNative).ok());
  auto r = cli({"package", "remove", "libsrt", "Plots"}, {}, kNative);
  INFO(r.stderr_text);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no demo-lib Plots was added"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("frame_"));
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});  // nothing else went
  // a name the runtime has, though no record names it (added before records): still removed
  std::ofstream(kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs" / "Loose");
  INFO(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text);
  r = cli({"package", "remove", "libsrt", "Loose"}, {}, kNative);
  INFO(r.stderr_text);
  CHECK(r.ok());
  // a remove that fails: the error line leads the log, the frames follow
  REQUIRE(cli({"addon", "add", "demo-lib", "TraceMe"}, {}, kNative).ok());
  std::ofstream(kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs" / ".trace-TraceMe");
  r = cli({"package", "remove", "libsrt", "TraceMe"}, {}, kNative);
  INFO(r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("ERROR: Pkg could not remove TraceMe: the reason"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("frame_59"));
  fs::remove(kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs" / ".trace-TraceMe");
  REQUIRE(cli({"addon", "remove", "demo-lib", "TraceMe"}, {}, kNative).ok());
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// User scope (pb#257): a runtime whose [packages] has user_start installs once for every folder, through a user-scope
// lease; the only scope there is (the owner, 2026-12-06).
TEST_CASE("a runtime's kind goes to the user scope, once for every folder (pb#257)", "[cli][package-install]") {
  libs_runtime();
  CHECK(kind_row("demo-lib")["scope"] == "user");
  CHECK(kind_row("julia-package")["scope"] == "user");  // the shipped julia runtime has @paperboat

  auto r = cli({"addon", "add", "demo-lib", "Foo"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("every folder"));
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text).empty());
  CHECK(addons("demo-lib").empty());

  // the old words with no --project: the user scope too
  r = cli({"package", "add", "libsrt", "Baz"}, {}, kNative);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat addon add demo-lib Baz"));
  REQUIRE(cli({"package", "remove", "libsrt", "Baz"}, {}, kNative).ok());
  CHECK(addons("demo-lib").empty());

  // a package's add-on of that kind: installed for every folder, the package's, removed with it
  const fs::path dir = package_folder("lib-bits", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"1\" }\n");
  const auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["addons"][0]["state"] == "install");
  r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(record("Foo")["owner"] == "lib-bits");
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});
  REQUIRE(cli({"package", "remove", "lib-bits"}, {}, kNative).ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text).empty());
  CHECK(addons("demo-lib").empty());

  // installed before the runtime that takes its kind: it waits, then goes in for every folder when the runtime comes
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  r = cli({"package", "install", "--from", dir.string()});
  REQUIRE(r.ok());
  CHECK(record("Foo")["state"] == "pending");
  libs_runtime(true, kNative);
  CHECK(record("Foo")["state"] != "pending");
  CHECK(record("Foo")["owner"] == "lib-bits");
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});
  REQUIRE(cli({"package", "remove", "lib-bits"}, {}, kNative).ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text).empty());

  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// Release QA (pb#321): a registry source is an exact pin, so an add-on you have at another version doesn't satisfy it:
// the install is refused, nothing changes, and the reason says which version is pinned and which you have. The same
// version is adopted, as before.
TEST_CASE("package install: a registry pin another version you have doesn't satisfy is refused (pb#321)", "[cli][package-install]") {
  libs_runtime(true, kNative);
  REQUIRE(cli({"addon", "add", "demo-lib", "Foo"}, {}, kNative).ok());  // the runtime lists it at 1
  REQUIRE(record("Foo")["version"] == "1");
  const fs::path dir = package_folder("pins-two", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"2\" }\n");
  const auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["ok"] == false);
  CHECK(plan["addons"][0]["state"] == "conflict");
  auto r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("pins-two needs Foo 2, and you have 1 (added by you)"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was changed"));
  CHECK(packages_installed().empty());
  CHECK(record("Foo")["owner"] == "loose");
  CHECK(record("Foo")["version"] == "1");

  // pinned at the version you have: adopted
  const fs::path same = package_folder("pins-one", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"1\" }\n");
  r = cli({"package", "install", "--from", same.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(record("Foo")["owner"] == "pins-one");
  // another package's at another version: refused too, naming that package
  r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("you have 1 (from pins-one)"));
  REQUIRE(cli({"package", "remove", "pins-one"}, {}, kNative).ok());
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// QA of P8 (B4): Articula 0.3.0 put Modelica 4.1.0 in as a loose add-on, and the index's modelica-standard-library
// 4.0.0 was then refused, the way out two commands that left its dependencies behind. --replace puts the package's
// version in place of yours in one install; a failed install puts yours back. A runtime that keeps a folder per version,
// as omc does ("<name> <version>").
TEST_CASE("package install --replace: the package's pinned version takes the place of yours; a failed install puts yours back", "[cli][package-install]") {
  const fs::path file = kHome / "src" / "mlibs.runtime.toml";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"mlrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n"
                         "[packages]\nkind = \"demo-mlib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                         "start = 'L=\"$PAPERBOAT_DEPS/mlibs\"; mkdir -p \"$L\"; '\n"
                         "user_start = 'L=\"$PAPERBOAT_DEPS/mlibs\"; mkdir -p \"$L\"; '\n"
                         "user_check = 'S=$(mktemp -d); cp -R \"$L/.\" \"$S\"; L=$S; '\nuser_check_end = 'true'\n"
                         "add = 'touch \"$L/{name} 1\"; '\n"
                         "add_version = 'touch \"$L/{name} {version}\"; '\n"
                         "remove = 'rm -f \"$L/{name} \"*; '\n"
                         "remove_version = 'rm -f \"$L/{name} {version}\"; '\n"
                         "list = 'for d in \"$L\"/*; do [ -e \"$d\" ] || continue; d=${d##*/}; echo \"PKG ${d%% *} ${d#* }\"; done; true'\n";
  REQUIRE(cli({"addon", "add", "runtime", file.string()}).ok());
  const auto listed = [&] {
    std::vector<std::string> out;
    const json j = json::parse(cli({"package", "list", "mlrt", "--json"}, {}, kNative).stdout_text);  // kept: a range over a temporary's member dangles
    for (const auto& p : j["packages"])
      out.push_back(p["name"].get<std::string>() + " " + p["version"].get<std::string>());
    return out;
  };
  REQUIRE(cli({"addon", "add", "demo-mlib", "Mod@4.1"}, {}, kNative).ok());  // yours, as Articula added it
  REQUIRE(record("Mod")["version"] == "4.1");
  const fs::path dir = package_folder("msl", "[[addon]]\nkind = \"demo-mlib\"\nname = \"Mod\"\nsource = { registry = \"Demo\", version = \"4.0\" }\n");

  // refused as before, and the way out says --replace
  auto r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("msl needs Mod 4.0, and you have 4.1 (added by you)"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat package install --from " + dir.string() + " --replace, which puts 4.0 in its place"));
  json plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--replace", "--json"}, {}, kNative).stdout_text);
  CHECK(plan["ok"] == true);
  CHECK(plan["addons"][0]["state"] == "replace");
  CHECK_THAT(plan["addons"][0]["why"].get<std::string>(), ContainsSubstring("replaces your Mod 4.1 with 4.0"));
  CHECK(listed() == std::vector<std::string>{"Mod 4.1"});  // a dry run changes nothing

  // --replace: the package's version in place of yours, and it is the package's
  r = cli({"package", "install", "--from", dir.string(), "--replace"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(listed() == std::vector<std::string>{"Mod 4.0"});
  CHECK(record("Mod")["owner"] == "msl");
  CHECK(record("Mod")["version"] == "4.0");
  CHECK(cli({"package", "doctor"}, {}, kNative).exit_code == 0);
  REQUIRE(cli({"package", "remove", "msl"}, {}, kNative).ok());
  CHECK(listed().empty());
  CHECK(record("Mod").is_null());

  // a failed install puts yours back, at the version you had, loose
  REQUIRE(cli({"addon", "add", "demo-mlib", "Mod@4.1"}, {}, kNative).ok());
  handler_app("demo-kit");  // its install of `breaks` fails
  const fs::path breaking = package_folder("msl-breaks",
                                           "[[addon]]\nkind = \"demo-mlib\"\nname = \"Mod\"\nsource = { registry = \"Demo\", version = \"4.0\" }\n"
                                           "[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  r = cli({"package", "install", "--from", breaking.string(), "--replace"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("your demo-mlib Mod 4.1 put back"));
  CHECK(listed() == std::vector<std::string>{"Mod 4.1"});
  CHECK(record("Mod")["owner"] == "loose");
  CHECK(record("Mod")["version"] == "4.1");
  CHECK(packages_installed().empty());
  remove_app("demo");

  REQUIRE(cli({"addon", "remove", "demo-mlib", "Mod"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "mlrt"}).ok());
}

// Review of #336: a bare name is the registry's, even where a folder of that name happens to be; a folder is taken
// only when given as a path (./Foo, or an absolute one).
TEST_CASE("package add <runtime> <name> is the registry's beside a folder of that name; ./name is the folder", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const fs::path here = kHome / "here";
  fs::create_directories(here / "Foo");
  auto r = cli({"package", "add", "libsrt", "Foo"}, {}, kNative, here);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});
  r = cli({"package", "add", "libsrt", "./Foo"}, {}, kNative, here);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  auto both = names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text);
  std::ranges::sort(both);  // the runtime lists in its glob's order, which is the locale's
  CHECK(both == std::vector<std::string>{"Foo", "folder-Foo"});
  // the folder's add is the runtime's file folder-Foo, not the record's Foo: removed by name, else a test after
  // this one lists it (the order is random)
  REQUIRE(cli({"package", "remove", "libsrt", "folder-Foo"}, {}, kNative).ok());
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text).empty());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  CHECK(addons().empty());  // no record left for a test after it (the order is random)
  fs::remove_all(here);
}

// The RFC's check (§7; the owner, 2026-12-05): what goes in for every folder is added to a scratch copy first, so a
// conflict refuses the whole add, or a package's every add-on, and changes nothing.
TEST_CASE("for every folder, the adds are checked on a scratch copy first; a conflict changes nothing (pb#257)", "[cli][package-install]") {
  libs_runtime(true, kNative);
  REQUIRE(cli({"addon", "add", "demo-lib", "Foo@2"}, {}, kNative).ok());
  auto r = cli({"addon", "add", "demo-lib", "BadOne"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("Unsatisfiable requirements detected for BadOne"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was changed"));
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});
  CHECK(record("BadOne").is_null());

  // a package: its add-ons checked together before any goes in
  const fs::path dir = package_folder("lib-clash",
                                      "[[addon]]\nkind = \"demo-lib\"\nname = \"Good\"\nsource = { registry = \"Demo\", version = \"1\" }\n"
                                      "[[addon]]\nkind = \"demo-lib\"\nname = \"BadTwo\"\nsource = { registry = \"Demo\", version = \"1\" }\n");
  r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("BadTwo"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was changed"));
  CHECK(names_in(cli({"package", "list", "libsrt", "--json"}, {}, kNative).stdout_text) == std::vector<std::string>{"Foo"});
  CHECK(packages_installed().empty());

  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

TEST_CASE("an add-on waiting for its kind installs when an app that takes it is installed", "[cli][package-install]") {
  remove_app("demo");  // no app takes demo-kit yet, whatever ran before
  // the app, as a checkout `app install --from` links: its cli logs what it is asked, its addons.toml declares demo-kit
  const fs::path src = kHome / "demo-checkout", log = kHome / "demo.log", data = kHome / "data";
  fs::create_directories(src / "bin");
  fs::create_directories(data);
  std::ofstream(src / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(src / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\nlabel = \"Demo kits\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\nremove = [\"kit\", \"uninstall\", \"{name}\"]\n";
  std::ofstream(src / "bin" / "demo") << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\n"
                                      << "echo \"$PAPERBOAT_ADDON_VERSION\" >> '" << (kHome / "demo-versions").string() << "'\nexit 0\n";
  fs::permissions(src / "bin" / "demo", fs::perms::owner_all);
  fs::remove(kHome / "demo-versions");
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"https://example.org/demo\"\nlaunch = \"bin/demo\"\n"
                                       "port = 30499\nruntimes = []\ncommands = []\nopens = []\n";
  fs::copy_file(fs::path(PAPERBOAT_BIN_DIR) / "kinds.toml", data / "kinds.toml", fs::copy_options::overwrite_existing);
  fs::remove(log);

  const fs::path dir = package_folder("waiter", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}, data).ok());
  CHECK(record("kit-a")["state"] == "pending");
  CHECK_FALSE(fs::exists(log));

  const auto r = cli({"app", "install", "demo", "--from", src.string()}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (dir / "kits" / "kit-a").string() + "\n");
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("waiting app package"));
  const auto rec = record("kit-a");
  CHECK(rec["state"] == "installed");
  CHECK(rec["owner"] == "waiter");
  CHECK(rec["by"] == "app demo");
  CHECK(rec["version"] == "1.0.0");  // the version it has in its package, kept while it waited (QA's N2)
  CHECK(slurp(kHome / "demo-versions") == "1.0.0\n");  // and the app is told it
  CHECK(packages_installed()[0]["pending"] == 0);

  REQUIRE(cli({"package", "remove", "waiter"}, data).ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  REQUIRE(cli({"app", "uninstall", "demo"}, data).ok());
}

// pb#444 (QA of P8): a waiting toolkit whose plugin couldn't build (no CMake) when Simplicial came was left half
// written and waited for good: doctor said to install the package again, install said it was installed, and --fix did
// nothing. Now the failed install takes out what it wrote, its record keeps why, doctor says it, and --fix tries again.
TEST_CASE("a waiting add-on whose install fails when its kind comes: taken out, said by doctor, installed by --fix", "[cli][package-install]") {
  remove_app("demo");  // no app takes demo-kit yet, whatever ran before
  const fs::path src = kHome / "demo-checkout", log = kHome / "demo.log", data = kHome / "data", kits = kHome / "demo-kits";
  const fs::path broken = kHome / "demo-broken";  // while it is there, an install writes half the kit, then fails
  fs::create_directories(src / "bin");
  fs::create_directories(data);
  fs::remove_all(kits);
  std::ofstream(src / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(src / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\nlabel = \"Demo kits\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\nremove = [\"kit\", \"uninstall\", \"{name}\"]\n"
                                     << "list = [\"kit\", \"list\", \"--json\"]\n";
  std::ofstream(src / "bin" / "demo")
      << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\nK='" << kits.string() << "'\n"
      << "case \"$2\" in\n"
      << "install) mkdir -p \"$K/$3\"; if [ -e '" << broken.string() << "' ]; then echo 'kit \"'$3'\" installed but its plugin did not build: cmake configure failed:' >&2;"
      << " echo 'sh: line 1: cmake: command not found' >&2; exit 1; fi; touch \"$K/$3/plugin\";;\n"
      << "uninstall) rm -rf \"$K/$3\";;\n"
      << "list) printf '['; s=; for d in \"$K\"/*/; do [ -d \"$d\" ] || continue; n=${d%/}; printf '%s{\"name\":\"%s\",\"installed\":true}' \"$s\" \"${n##*/}\"; s=,; done; echo ']';;\n"
      << "esac\nexit 0\n";
  fs::permissions(src / "bin" / "demo", fs::perms::owner_all);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"https://example.org/demo\"\nlaunch = \"bin/demo\"\n"
                                       "port = 30499\nruntimes = []\ncommands = []\nopens = []\n";
  fs::copy_file(fs::path(PAPERBOAT_BIN_DIR) / "kinds.toml", data / "kinds.toml", fs::copy_options::overwrite_existing);
  fs::remove(log);

  const fs::path dir = package_folder("waiter", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}, data).ok());
  REQUIRE(record("kit-a")["state"] == "pending");

  // its kind comes, and the install fails: the app is still installed, the kit taken out again, and why is kept
  std::ofstream(broken) << "";
  auto r = cli({"app", "install", "demo", "--from", src.string()}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("still waits"));
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  CHECK_FALSE(fs::exists(kits / "kit-a"));  // the app doesn't list it as installed
  CHECK(record("kit-a")["state"] == "pending");
  CHECK_THAT(record("kit-a")["failed"].get<std::string>(), ContainsSubstring("cmake: command not found"));

  // doctor says it waits, and why; never "install the package again", which says it is installed
  r = cli({"package", "doctor", "--json"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  json said = json::parse(r.stdout_text);
  REQUIRE(said["problems"].size() == 1);
  CHECK_THAT(said["problems"][0]["what"].get<std::string>(), ContainsSubstring("demo-kit kit-a of package waiter still waits"));
  CHECK_THAT(said["problems"][0]["what"].get<std::string>(), ContainsSubstring("cmake: command not found"));
  CHECK_THAT(said["problems"][0]["fix"].get<std::string>(), ContainsSubstring("paperboat package doctor --fix installs it"));
  r = cli({"package", "install", "--from", dir.string()}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("still waits"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat package doctor --fix"));

  // --fix while it still can't build: it tries, it still waits, nothing is left half written
  r = cli({"package", "doctor", "--fix"}, data);
  CHECK(r.exit_code == 1);
  CHECK_FALSE(fs::exists(kits / "kit-a"));
  CHECK(record("kit-a")["state"] == "pending");

  // what it lacked is there now: --fix installs it, and the package is whole
  fs::remove(broken);
  r = cli({"package", "doctor", "--fix", "--json"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 0);
  said = json::parse(r.stdout_text);
  CHECK_THAT(said["fixed"].dump(), ContainsSubstring("installed the waiting app package demo-kit kit-a of package waiter"));
  CHECK(fs::exists(kits / "kit-a" / "plugin"));
  CHECK(record("kit-a")["state"] == "installed");
  CHECK(record("kit-a")["owner"] == "waiter");
  CHECK_FALSE(record("kit-a").contains("failed"));
  CHECK(packages_installed()[0]["pending"] == 0);
  CHECK(cli({"package", "doctor"}, data).exit_code == 0);

  // taken out in the app itself: doctor sent you to install the package again, and install said that it is installed
  const auto as_installed = [&] {
    json r = record("kit-a");
    r.erase("added");
    return r;
  };
  const json was = as_installed();
  const std::string gone = "demo-kit kit-a came with package waiter but is not installed";
  fs::remove_all(kits / "kit-a");
  r = cli({"package", "install", "--from", dir.string()}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("waiter is installed, but its demo-kit kit-a is gone · paperboat package doctor --fix puts it back"));
  r = cli({"package", "doctor", "--json"}, data);
  CHECK(r.exit_code == 1);
  said = json::parse(r.stdout_text);
  REQUIRE(said["problems"].size() == 1);
  CHECK(said["problems"][0]["what"] == gone);
  CHECK(said["problems"][0]["fix"] == "paperboat package doctor --fix puts it back");
  // it can't go in now: said with why, and its record is as it was
  std::ofstream(broken) << "";
  r = cli({"package", "doctor", "--fix", "--json"}, data);
  CHECK(r.exit_code == 1);
  said = json::parse(r.stdout_text);
  REQUIRE(said["problems"].size() == 1);
  CHECK_THAT(said["problems"][0]["what"].get<std::string>(), ContainsSubstring(gone + ", and couldn't be put back: "));
  CHECK_THAT(said["problems"][0]["what"].get<std::string>(), ContainsSubstring("cmake: command not found"));
  CHECK(as_installed() == was);
  // it goes in from the package's own copy, though the folder it was installed from is gone
  fs::remove(broken);
  fs::rename(dir, kHome / "waiter-moved");
  r = cli({"package", "doctor", "--fix", "--json"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 0);
  CHECK(json::parse(r.stdout_text)["fixed"] == json::array({"put back demo-kit kit-a of package waiter → Demo kits"}));
  CHECK(fs::exists(kits / "kit-a" / "plugin"));
  CHECK(as_installed() == was);
  CHECK(cli({"package", "doctor"}, data).exit_code == 0);

  REQUIRE(cli({"package", "remove", "waiter"}, data).ok());
  CHECK_FALSE(fs::exists(kits / "kit-a"));
  REQUIRE(cli({"app", "uninstall", "demo"}, data).ok());
}

TEST_CASE("package doctor --fix puts back an example and a runtime of a package that are gone", "[cli][package-install]") {
  const fs::path dir = package_folder("parts", kRuntime + "[[addon]]\nkind = \"example\"\nname = \"hello\"\napp = \"demo\"\nsource = { path = \"ex/hello\" }\n");
  fs::create_directories(dir / "ex" / "hello");
  std::ofstream(dir / "ex" / "hello" / "example.toml") << "kind = \"project\"\napp = \"demo\"\nname = \"Hello\"\ndescription = \"Says hello.\"\n";
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const json runtime = record("tinyrt")["source"], example = record("parts/hello")["source"];
  const fs::path hello = kHome / "examples" / "parts" / "hello";
  REQUIRE(fs::exists(hello / "example.toml"));
  fs::permissions(hello, fs::perms::owner_all);
  fs::remove_all(hello);
  fs::remove_all(kHome / "runtimes" / "tinyrt");
  r = cli({"package", "doctor", "--fix"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("put back example parts/hello of package parts"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("put back runtime tinyrt of package parts"));
  CHECK(fs::exists(hello / "example.toml"));
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt" / "runtime.toml"));
  CHECK(record("tinyrt")["source"] == runtime);
  CHECK(record("parts/hello")["source"] == example);
  CHECK(record("parts/hello")["owner"] == "parts");
  REQUIRE(cli({"package", "remove", "parts"}).ok());
  fs::remove_all(kHome / "examples");  // the other example tests start without it
}

// A loose add-on whose install fails is taken out again by the app's own remove; one that was there before stays.
TEST_CASE("addon add: an app's install that fails takes out what it wrote, never what was there (pb#444)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("unused", kKit);
  auto r = cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string(), "--name", "breaks"});
  INFO(r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("could not install demo-kit breaks"));
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall breaks"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("taken out"));  // it is out: nothing more to say
  CHECK(record("breaks").is_null());

  // refused before anything was written: the app's remove knows no such kit, and that isn't said
  const fs::path app = kHome / "apps" / "demo" / "bin" / "demo", list = kHome / "demo-list.json";
  std::ofstream(app) << "#!/bin/sh\ncase \"$2\" in list) cat '" << list.string() << "';; install) echo 'kit.toml: no name' >&2; exit 2;; *) echo 'unknown kit' >&2; exit 2;; esac\n";
  std::ofstream(list) << "[]";
  r = cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string(), "--name", "bad"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("kit.toml: no name"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("unknown kit"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("wrote"));
  // written, and the app can't take it out: that is said
  std::ofstream(list) << R"([{"name":"bad","installed":true}])";
  r = cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string(), "--name", "bad"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("what app demo wrote of demo-kit bad couldn't be taken out again: unknown kit"));
  fs::remove(list);
  handler_app("demo-kit");

  // recorded already (added before): a failed install again leaves it as it was
  fs::create_directories(kHome / "packages");
  std::ofstream(kHome / "packages" / "installed.toml", std::ios::app)
      << "\n[[addon]]\nkind = 'demo-kit'\nname = 'breaks'\nowner = 'loose'\nby = 'app demo'\nsource = 'added before'\n";
  fs::remove(log);
  r = cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string(), "--name", "breaks"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));
  CHECK(record("breaks")["source"] == "added before");
  REQUIRE(cli({"addon", "remove", "demo-kit", "breaks"}).ok());
  remove_app("demo");
}

// ── making packages (pb#255): `package new` and `package pack` ──

TEST_CASE("package new: a manifest to start from, that reads", "[cli][package-install]") {
  const fs::path to = kHome / "made";
  fs::remove_all(to);
  auto r = cli({"package", "new", "mytools", "--to", to.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  REQUIRE(fs::exists(to / "mytools" / "paperboat-package.toml"));
  const auto j = json::parse(cli({"package", "info", "--from", (to / "mytools").string(), "--json"}).stdout_text);
  CHECK(j["name"] == "mytools");
  CHECK(j["version"] == "0.1.0");
  names_no_place(to / "mytools", {to});
  CHECK(cli({"package", "new", "mytools", "--to", to.string()}).exit_code == 2);  // never over one that is there
  CHECK(cli({"package", "new", "My Tools", "--to", to.string()}).exit_code == 2);
}

TEST_CASE("package pack: one file to share; it installs like the folder; never a version twice", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("packed", kKit), out = kHome / "out";
  fs::remove_all(out);
  std::ofstream(dir / "kits" / "kit-a" / "._kit.toml") << "as a Mac leaves one on a drive without extended attributes";
  // what a write in progress, or one that stopped, has beside its file; and files that are only named like it
  fs::create_directories(dir / "runs" / ".live.pbr.writing" / "parts");
  std::ofstream(dir / "runs" / ".live.pbr.writing" / "parts" / "1") << "half";
  std::ofstream(dir / ".odd [1]*.csv.writing") << "half";
  std::ofstream(dir / "runs" / ".live.pbr.zipping") << "half";
  fs::create_directories(dir / "runs" / ".live.pbr.rewriting-0123abcd");
  std::ofstream(dir / "runs" / ".live.pbr.rewriting-0123abcd" / "part") << "half";
  std::ofstream(dir / "runs" / ".live.pbr.rewriting-0123abcd.zipping") << "half";
  fs::create_directories(dir / ".notes");
  for (const char* mine : {"runs/mine.writing", ".notes/mine.writing", ".writing", "runs/live.pbr", "runs/mine.zipping", ".zipping", ".notes/.how.rewriting-notes"})
    std::ofstream(dir / mine) << "whole";
  auto r = cli({"package", "pack", dir.string(), "--to", out.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const fs::path file = out / "packed-1.0.0.pbpkg";
  REQUIRE(fs::exists(file));
  const auto list = ProcessRunner::run_sync({"tar", "-tzf", file.string()}, {}, {}, std::chrono::seconds(20));
  CHECK_THAT(list.stdout_text, ContainsSubstring("paperboat-package.toml"));
  CHECK_THAT(list.stdout_text, ContainsSubstring("kits/kit-a/kit.toml"));
  CHECK_THAT(list.stdout_text, !ContainsSubstring("._"));
  CHECK_THAT(list.stdout_text, !ContainsSubstring(".live.pbr"));
  CHECK_THAT(list.stdout_text, !ContainsSubstring("odd"));
  for (const char* mine : {"./runs/mine.writing\n", "./.notes/mine.writing\n", "./.writing\n", "./runs/live.pbr\n", "./runs/mine.zipping\n", "./.zipping\n", "./.notes/.how.rewriting-notes\n"})
    CHECK_THAT(list.stdout_text, ContainsSubstring(mine));
  // every header: owner and group 0 and no names, so a package says nothing of who packed it
  const std::string who =
      "import sys, tarfile\n"
      "for m in tarfile.open(sys.argv[1]).getmembers():\n"
      "    print(m.uid, m.gid, repr(m.uname), repr(m.gname))\n";
  const auto headers = ProcessRunner::run_sync({"python3", "-c", who, file.string()}, {}, {}, std::chrono::seconds(20));
  REQUIRE(headers.ok());
  std::istringstream lines(headers.stdout_text);
  std::size_t members = 0;
  for (std::string line; std::getline(lines, line); ++members) CHECK(line == "0 0 '' ''");
  CHECK(members >= 3);
  r = cli({"package", "pack", dir.string(), "--to", out.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("is packed already"));

  r = cli({"package", "install", "--from", file.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install kit-a --path "));
  CHECK(packages_installed()[0]["source"] == file.string());
  CHECK(fs::is_empty(kHome / "cache" / "packages"));
  REQUIRE(cli({"package", "remove", "packed"}).ok());
  remove_app("demo");
}

#ifdef __APPLE__
TEST_CASE("package pack on a Mac: no extended attribute of a file goes into the .pbpkg", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("attributed", kKit), out = kHome / "out-attributed";
  fs::remove_all(out);
  REQUIRE(ProcessRunner::run_sync({"xattr", "-w", "com.apple.metadata:kMDItemWhereFroms", "https://example.org/got-from",
                                   (dir / "kits" / "kit-a" / "kit.toml").string()},
                                  {}, {}, std::chrono::seconds(20))
              .ok());
  const auto r = cli({"package", "pack", dir.string(), "--to", out.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  // each member with the attributes its header carries: Python's reader shows a ._ file as the member it is
  const std::string what =
      "import sys, tarfile\n"
      "for m in tarfile.open(sys.argv[1]).getmembers():\n"
      "    print(m.name, *sorted(k for k in m.pax_headers if 'xattr' in k))\n";
  const auto got = ProcessRunner::run_sync({"python3", "-c", what, (out / "attributed-1.0.0.pbpkg").string()}, {}, {}, std::chrono::seconds(20));
  REQUIRE(got.ok());
  INFO(got.stdout_text);
  CHECK_THAT(got.stdout_text, ContainsSubstring("kits/kit-a/kit.toml"));
  CHECK_THAT(got.stdout_text, !ContainsSubstring("xattr"));
  CHECK_THAT(got.stdout_text, !ContainsSubstring("._"));
  remove_app("demo");
}
#endif

TEST_CASE("package pack refuses what can't install; a .pbpkg that reaches out is refused", "[cli][package-install]") {
  const fs::path out = kHome / "out";
  // a path source that isn't there
  const fs::path missing = package_folder("missing", "[[addon]]\nkind = \"demo-kit\"\nname = \"x\"\nsource = { path = \"kits/nope\" }\n");
  auto r = cli({"package", "pack", missing.string(), "--to", out.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("kits/nope"));
  // a folder that links out
  const fs::path linked = package_folder("linked", kKit);
  fs::create_symlink(kHome / "secret", linked / "kits" / "kit-a" / "key");
  r = cli({"package", "pack", linked.string(), "--to", out.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("links outside"));
  // an archive with a member that climbs out, made by hand (tar itself strips a leading ../ when it packs)
  const fs::path evil = kHome / "evil.pbpkg";
  const std::string make =
      "import io, sys, tarfile\n"
      "t = tarfile.open(sys.argv[1], 'w:gz')\n"
      "for name, body in (('paperboat-package.toml', b'paperboat-package = 1\\n[package]\\nname = \"evil\"\\nversion = \"1.0.0\"\\n'),"
      " ('../escape.txt', b'out\\n')):\n"
      "    i = tarfile.TarInfo(name); i.size = len(body); t.addfile(i, io.BytesIO(body))\n"
      "t.close()\n";
  REQUIRE(ProcessRunner::run_sync({"python3", "-c", make, evil.string()}, {}, {}, std::chrono::seconds(20)).ok());
  r = cli({"package", "install", "--from", evil.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("outside"));
  CHECK(packages_installed().empty());
}

// ── shared add-ons (review of pb#273, pb#274): one add-on, several packages; removed with its last owner, never yours ──

TEST_CASE("an add-on you added before a package adopted it stays when the package goes", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("adopts-yours", kKit);
  REQUIRE(cli({"addon", "add", "demo-kit", (dir / "kits" / "kit-a").string()}).ok());
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  CHECK(record("kit-a")["owner"] == "adopts-yours");
  REQUIRE(cli({"package", "remove", "adopts-yours"}).ok());
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));  // still installed
  CHECK(record("kit-a")["owner"] == "loose");
  CHECK(record("kit-a")["owners"].empty());
  REQUIRE(cli({"addon", "remove", "demo-kit", "kit-a"}).ok());
  remove_app("demo");
}

TEST_CASE("two packages share an add-on: installed once, removed with the last of them", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path one = package_folder("share-one", kKit), two = package_folder("share-two", kKit);
  REQUIRE(cli({"package", "install", "--from", one.string()}).ok());
  const auto plan = json::parse(cli({"package", "install", "--from", two.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["addons"][0]["state"] == "share");
  REQUIRE(cli({"package", "install", "--from", two.string()}).ok());
  CHECK(slurp(log) == "kit list --json\nkit install kit-a --path " + (one / "kits" / "kit-a").string() + "\n");  // once
  CHECK(record("kit-a")["owners"] == json{"share-one", "share-two"});
  REQUIRE(cli({"package", "remove", "share-one"}).ok());
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));  // share-two still needs it
  CHECK(record("kit-a")["owner"] == "share-two");
  REQUIRE(cli({"package", "remove", "share-two"}).ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  CHECK(addons().empty());
  remove_app("demo");
}

TEST_CASE("two packages waiting for one add-on: it installs once when its kind arrives, and both own it", "[cli][package-install]") {
  const fs::path src = kHome / "demo-checkout", log = kHome / "demo.log", data = kHome / "data";
  fs::create_directories(src / "bin");
  fs::create_directories(data);
  std::ofstream(src / "commands.toml") << "cli = \"bin/demo\"\n";
  std::ofstream(src / "addons.toml") << "[[handles]]\nkind = \"demo-kit\"\nlabel = \"Demo kits\"\n"
                                     << "install = [\"kit\", \"install\", \"{name}\", \"--path\", \"{dir}\"]\nremove = [\"kit\", \"uninstall\", \"{name}\"]\n";
  std::ofstream(src / "bin" / "demo") << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\nexit 0\n";
  fs::permissions(src / "bin" / "demo", fs::perms::owner_all);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"demo\"\nlabel = \"Demo\"\nrepo = \"https://example.org/demo\"\nlaunch = \"bin/demo\"\n"
                                       "port = 30499\nruntimes = []\ncommands = []\nopens = []\n";
  fs::copy_file(fs::path(PAPERBOAT_BIN_DIR) / "kinds.toml", data / "kinds.toml", fs::copy_options::overwrite_existing);
  fs::remove(log);
  const fs::path one = package_folder("wait-one", kKit), two = package_folder("wait-two", kKit);
  REQUIRE(cli({"package", "install", "--from", one.string()}, data).ok());
  REQUIRE(cli({"package", "install", "--from", two.string()}, data).ok());
  REQUIRE(addons().size() == 1);  // one waiting record, both packages on it
  CHECK(record("kit-a")["owners"] == json{"wait-one", "wait-two"});

  REQUIRE(cli({"app", "install", "demo", "--from", src.string()}, data).ok());
  CHECK(slurp(log) == "kit install kit-a --path " + (one / "kits" / "kit-a").string() + "\n");  // once
  CHECK(record("kit-a")["state"] == "installed");
  CHECK(record("kit-a")["owners"] == json{"wait-one", "wait-two"});
  REQUIRE(cli({"package", "remove", "wait-two"}, data).ok());
  CHECK_THAT(slurp(log), !ContainsSubstring("uninstall"));  // wait-one still needs it
  REQUIRE(cli({"package", "remove", "wait-one"}, data).ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a"));
  REQUIRE(cli({"app", "uninstall", "demo"}, data).ok());
}

// ── review of pb#275: pack from inside its folder; what an archive may hold ──

TEST_CASE("package pack with its defaults, run inside the package's folder", "[cli][package-install]") {
  const fs::path dir = package_folder("here", kKit);
  auto r = cli({"package", "pack"}, {}, {}, dir);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const fs::path file = dir / "here-1.0.0.pbpkg";
  REQUIRE(fs::exists(file));
  // the next version, packed in the same folder, never carries the last one's archive
  std::ofstream(dir / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"here\"\nversion = \"1.0.1\"\n"
                                                << kKit;
  REQUIRE(cli({"package", "pack"}, {}, {}, dir).ok());
  const auto list = ProcessRunner::run_sync({"tar", "-tzf", (dir / "here-1.0.1.pbpkg").string()}, {}, {}, std::chrono::seconds(20));
  CHECK_THAT(list.stdout_text, ContainsSubstring("kits/kit-a/kit.toml"));
  CHECK_THAT(list.stdout_text, !ContainsSubstring(".pbpkg"));
}

TEST_CASE("a .pbpkg is refused when it is too big, has a member twice, a fifo or a device, or isn't one", "[cli][package-install]") {
  const auto make = [&](const std::string& name, const std::string& members) {
    fs::create_directories(kHome);  // tests run in a random order, and some remove the home
    const fs::path f = kHome / (name + ".pbpkg");
    const std::string py =
        "import io, sys, tarfile\n"
        "t = tarfile.open(sys.argv[1], 'w:gz')\n"
        "def add(name, body=b'', type=tarfile.REGTYPE, owner=''):\n"
        "    i = tarfile.TarInfo(name); i.type = type; i.size = len(body) if type == tarfile.REGTYPE else 0\n"
        "    if owner: i.uname = owner; i.gname = owner\n"
        "    t.addfile(i, io.BytesIO(body) if type == tarfile.REGTYPE else None)\n"
        "add('paperboat-package.toml', b'paperboat-package = 1\\n[package]\\nname = \"x\"\\nversion = \"1.0.0\"\\n')\n" +
        members + "t.close()\n";
    REQUIRE(ProcessRunner::run_sync({"python3", "-c", py, f.string()}, {}, {}, std::chrono::seconds(20)).ok());
    return f.string();
  };
  const auto refused = [&](const std::string& file, const std::string& says, std::vector<std::pair<std::string, std::string>> env = {}) {
    const auto r = cli({"package", "install", "--from", file}, {}, env);
    INFO(file << ": " << r.stderr_text);
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring(says));
    CHECK(packages_installed().empty());
  };
  refused(make("twice", "add('a.txt', b'1')\nadd('a.txt', b'2')\n"), "a.txt twice");
  // review of pb#275: one path spelled two ways is still twice; and a cap on how many members there are
  refused(make("twice-slashes", "add('tk/x.txt', b'1')\nadd('tk//x.txt', b'2')\n"), "tk/x.txt twice");
  refused(make("twice-dot", "add('tk/x.txt', b'1')\nadd('tk/./x.txt', b'2')\n"), "tk/x.txt twice");
  refused(make("many", "for i in range(10): add('f%d.txt' % i, b'x')\n"), "more than 5 members", {{"PAPERBOAT_UNPACK_MAX_MEMBERS", "5"}});
  refused(make("fifo", "add('pipe', type=tarfile.FIFOTYPE)\n"), "a fifo");
  refused(make("device", "add('dev', type=tarfile.CHRTYPE)\n"), "a device");
  refused(make("big", "add('big.bin', b'0' * 5000)\n"), "bigger than", {{"PAPERBOAT_UNPACK_LIMIT", "4096"}});
  // review of pb#275: owner and group names come from the archive, so a size read from tar's listing can be lied about
  refused(make("liar", "add('big.bin', b'0' * 5000, owner='0 1 2')\n"), "bigger than", {{"PAPERBOAT_UNPACK_LIMIT", "4096"}});
  const fs::path junk = kHome / "junk.pbpkg";
  std::ofstream(junk) << "not a tarball\n";
  refused(junk.string(), "isn't a package archive");
}

// ── package update (pb#255): the newer version from where the package came, or the old one back ──

namespace {

// A package folder as a git repository: commit what is there and tag it.
void tag_folder(const fs::path& dir, const std::string& tag) {
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  if (!fs::exists(dir / ".git")) git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "--allow-empty", "-m", tag});
  git({"tag", tag});
}
void set_version(const fs::path& dir, const std::string& name, const std::string& version, const std::string& addons, const std::string& extra = "") {
  std::ofstream(dir / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"" << name << "\"\nversion = \"" << version << "\"\n"
                                                << extra << addons;
}

}  // namespace

// Review of pb#334 (1): an update that moves its own registry pin replaces its own record, so that record is no conflict
// (QA's point 10: qa-humanize 1.0.0 → 1.1.0, humanize 4.11.0 → 4.12.3). Yours, or another package's, still is.
TEST_CASE("package update: a new pin of the package's own add-on updates it (review of pb#334)", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const fs::path dir = package_folder("selfpin", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"1\" }\n");
  REQUIRE(cli({"package", "install", "--from", dir.string()}, {}, kNative).ok());
  set_version(dir, "selfpin", "1.1.0", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"2\" }\n");
  // shared with another package at the old version: that one is in the way, and only it is named
  const fs::path other = package_folder("own-a", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"1\" }\n");
  REQUIRE(cli({"package", "install", "--from", other.string()}, {}, kNative).ok());
  auto r = cli({"package", "update", "selfpin"}, {}, kNative);
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("selfpin needs Foo 2, and you have 1 (from own-a): paperboat package remove own-a, then paperboat package update selfpin"));
  CHECK(packages_installed().size() == 2);
  REQUIRE(cli({"package", "remove", "own-a"}, {}, kNative).ok());
  r = cli({"package", "update", "selfpin"}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK(packages_installed()[0]["version"] == "1.1.0");
  CHECK(record("Foo")["owner"] == "selfpin");
  REQUIRE(cli({"package", "remove", "selfpin"}, {}, kNative).ok());
  CHECK(addons("demo-lib").empty());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

// Review of pb#334 (2): a record with no version (the runtime's list gave none) never meets an exact pin silently.
TEST_CASE("package install: an add-on you have at a version nobody recorded doesn't meet a pin (review of pb#334)", "[cli][package-install]") {
  const fs::path file = kHome / "src" / "nover.runtime.toml";
  fs::create_directories(file.parent_path());
  std::ofstream(file) << "name = \"noverrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                         "[native]\nrequires = \"sh\"\n"
                         "[packages]\nkind = \"nover-lib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                         "start = 'L=\"$PAPERBOAT_DEPS/nover\"; mkdir -p \"$L\"; '\n"
                         "user_start = 'L=\"$PAPERBOAT_DEPS/nover\"; mkdir -p \"$L\"; '\n"
                         "add = 'touch \"$L/{name}\"; '\nadd_version = 'touch \"$L/{name}\"; '\nremove = 'rm -f \"$L/{name}\"; '\n"
                         "list = 'for f in \"$L\"/*; do [ -e \"$f\" ] && echo \"PKG ${f##*/}\"; done; true'\n";  // no version
  REQUIRE(cli({"addon", "add", "runtime", file.string()}, {}, kNative).ok());
  REQUIRE(cli({"addon", "add", "nover-lib", "Bar"}, {}, kNative).ok());
  REQUIRE(record("Bar")["version"] == "");
  const fs::path dir = package_folder("pins-bar", "[[addon]]\nkind = \"nover-lib\"\nname = \"Bar\"\nsource = { registry = \"Demo\", version = \"2\" }\n");
  const auto plan = json::parse(cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(plan["ok"] == false);
  CHECK(plan["addons"][0]["state"] == "conflict");
  auto r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("pins-bar needs Bar 2, and you have Bar at a version Paperboat didn't record (added by you)"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat addon remove nover-lib Bar, then paperboat package install --from"));
  CHECK(packages_installed().empty());
  REQUIRE(cli({"addon", "remove", "nover-lib", "Bar"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "noverrt"}).ok());
}

// Review of pb#334 (3): every package that holds the other version is named, each to remove.
TEST_CASE("package install: a pin another version two packages hold names both (review of pb#334)", "[cli][package-install]") {
  libs_runtime(true, kNative);
  const std::string one = "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"1\" }\n";
  REQUIRE(cli({"package", "install", "--from", package_folder("own-a", one).string()}, {}, kNative).ok());
  REQUIRE(cli({"package", "install", "--from", package_folder("own-b", one).string()}, {}, kNative).ok());
  const fs::path dir = package_folder("pins-two", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"2\" }\n");
  auto r = cli({"package", "install", "--from", dir.string()}, {}, kNative);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("you have 1 (from own-a, own-b): paperboat package remove own-a, then paperboat package remove own-b"));
  REQUIRE(cli({"package", "remove", "own-a"}, {}, kNative).ok());
  r = cli({"package", "remove", "own-b"}, {}, kNative);  // failed once on a Mac, in a run of all these tests
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
}

TEST_CASE("package update from a folder: the newer version replaces the installed one; the newest says so", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("upfolder", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  auto r = cli({"package", "update", "upfolder"});
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("upfolder 1.0.0 is the newest"));
  set_version(dir, "upfolder", "1.1.0", kKit + kRuntime);
  r = cli({"package", "update", "upfolder"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("updated upfolder 1.0.0 → 1.1.0"));
  CHECK(packages_installed()[0]["version"] == "1.1.0");
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt"));  // the new version's new add-on
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall kit-a\nkit install kit-a"));
  REQUIRE(cli({"package", "remove", "upfolder"}).ok());
  CHECK_FALSE(fs::exists(kHome / "packages" / "src" / "upfolder"));  // its kept source goes with it
  remove_app("demo");
}

// ── archive sources (P9, pb#261): {url, sha256, subdir}, fetched once into <home>/cache/sources/<sha256> ──

namespace {
// The tests' web: https://example.org/<file> is <kHome>/web/example.org/<file> (PAPERBOAT_TEST_HTTPS).
const fs::path kWeb = kHome / "web";
// On a Linux x86_64 machine, whatever runs the tests: an archive that names no platforms is that machine's (pb#415).
std::vector<std::pair<std::string, std::string>> web(const std::string& platform = "linux-x86_64") {
  return {{"PAPERBOAT_TEST_HTTPS", "file://" + kWeb.string()}, {"PAPERBOAT_TEST_PLATFORM", platform}};
}

// <web>/example.org/<file>, a .tar.gz of `folder`'s `members` (each a name in it), and its SHA-256
std::string publish(const std::string& file, const fs::path& folder, const std::vector<std::string>& members) {
  const fs::path to = kWeb / "example.org" / file;
  fs::create_directories(to.parent_path());
  std::vector<std::string> argv = {"tar", "-czf", to.string(), "-C", folder.string()};
  argv.insert(argv.end(), members.begin(), members.end());
  REQUIRE(ProcessRunner::run_sync(argv).ok());
  return paperboat::update::sha256_file(to);
}
// One made by Python's tarfile, for what tar won't make: a member `top/<name>` of type `kind` (file, link), its `target`
std::string publish_odd(const std::string& file, const std::string& name, const std::string& kind, const std::string& target = "") {
  const fs::path to = kWeb / "example.org" / file;
  fs::create_directories(to.parent_path());
  const std::string py =
      "import gzip, io, sys, tarfile\n"  // gzip's mtime 0: the same bytes each time, so its SHA-256 holds when it is made again
      "with gzip.GzipFile(sys.argv[1], 'wb', mtime=0) as z, tarfile.open(fileobj=z, mode='w') as t:\n"
      "  d = tarfile.TarInfo('top'); d.type = tarfile.DIRTYPE; d.mode = 0o755; t.addfile(d)\n"
      "  i = tarfile.TarInfo(sys.argv[2])\n"
      "  if sys.argv[3] == 'link':\n    i.type = tarfile.SYMTYPE; i.linkname = sys.argv[4]; t.addfile(i)\n"
      "  else:\n    i.size = 2; t.addfile(i, io.BytesIO(b'x\\n'))\n";
  REQUIRE(ProcessRunner::run_sync({"python3", "-c", py, to.string(), name, kind, target}).ok());
  return paperboat::update::sha256_file(to);
}
std::string url_addon(const std::string& kind, const std::string& name, const std::string& file, const std::string& sha, const std::string& subdir = "") {
  return "[[addon]]\nkind = \"" + kind + "\"\nname = \"" + name + "\"\nsource = { url = \"https://example.org/" + file + "\", sha256 = \"" + sha + "\"" +
         (subdir.empty() ? "" : ", subdir = \"" + subdir + "\"") + " }\n";
}
// An app's release folder: <kHome>/rel/<name>-<version>, with its app.toml, a server and an example
fs::path app_release(const std::string& name, const std::string& version, int port) {
  const fs::path dir = kHome / "rel" / (name + "-" + version);
  fs::create_directories(dir / "bin");
  fs::create_directories(dir / "examples" / "hello");
  std::ofstream(dir / "app.toml") << "name = \"" << name << "\"\nlabel = \"Demo " << version << "\"\nlaunch = \"bin/serve\"\nport = " << port << "\n";
  std::ofstream(dir / "bin" / "serve") << "#!/bin/sh\nexec python3 '" STAND_IN_SERVER "' \"$3\" \"$1\"\n";
  fs::permissions(dir / "bin" / "serve", fs::perms::owner_all);
  std::ofstream(dir / "examples" / "hello" / "example.toml") << "kind = \"flow\"\napp = \"" << name << "\"\nname = \"Hello\"\n";
  return dir;
}
}  // namespace

TEST_CASE("archive sources: a wrong SHA-256, two top folders, a path out and a link out are refused, nothing installed", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path two = kHome / "two";
  fs::create_directories(two / "a");
  fs::create_directories(two / "b");
  std::ofstream(two / "a" / "example.toml") << "kind = \"flow\"\n";
  const std::string good = publish("two.tar.gz", two, {"a"}), both = publish("both.tar.gz", two, {"a", "b"});
  const std::vector<std::tuple<std::string, std::string, std::string>> cases = {
      {"two.tar.gz", std::string(64, '0'), "doesn't match the SHA-256 its package gives"},
      {"both.tar.gz", both, "has a, b at its top: an archive holds one folder"},
      {"out.tar.gz", publish_odd("out.tar.gz", "top/../../evil", "file"), "has a member outside the archive"},
      {"link.tar.gz", publish_odd("link.tar.gz", "top/out", "link", "/etc"), "links outside itself"},
      {"gone.tar.gz", good, "could not download https://example.org/gone.tar.gz"},
  };
  // QA N13: tar's words on one line, and the link out said once
  {
    std::string bytes = slurp(kWeb / "example.org" / "two.tar.gz");
    std::ofstream(kWeb / "example.org" / "cut.tar.gz", std::ios::binary) << bytes.substr(0, bytes.size() / 2);
    const fs::path dir = package_folder("arch", url_addon("example", "x", "cut.tar.gz", paperboat::update::sha256_file(kWeb / "example.org" / "cut.tar.gz")));
    const auto r = cli({"package", "install", "--from", dir.string()}, {}, web());
    INFO(r.stderr_text);
    CHECK(r.exit_code != 0);
    const auto at = r.stderr_text.find("isn't an archive (");
    REQUIRE(at != std::string::npos);
    CHECK(r.stderr_text.find('\n', at) + 1 == r.stderr_text.size());  // the message ends the output: no line of tar's below it
    const fs::path link = package_folder("arch", url_addon("example", "x", "link.tar.gz", publish_odd("link.tar.gz", "top/out", "link", "/etc")));
    CHECK_THAT(cli({"package", "install", "--from", link.string()}, {}, web()).stderr_text, !ContainsSubstring("it links outside the"));
    fs::remove_all(kHome / "cache");
  }
  for (const auto& [file, sha, said] : cases) {
    const fs::path dir = package_folder("arch", url_addon("example", "x", file, sha));
    const auto r = cli({"package", "install", "--from", dir.string()}, {}, web());
    INFO(file << ": " << r.stderr_text);
    CHECK(r.exit_code != 0);
    CHECK_THAT(r.stderr_text, ContainsSubstring(said));
    CHECK(packages_installed().empty());
    CHECK_FALSE(fs::exists(kHome / "examples" / "arch"));
    CHECK_FALSE(fs::exists(kHome / "cache" / "sources" / sha));
    CHECK((!fs::exists(kHome / "cache" / "sources") || fs::is_empty(kHome / "cache" / "sources")));  // nothing half-done left
  }
  // the good one plans to install, where it was unsupported before
  const fs::path ok = package_folder("arch", url_addon("example", "x", "two.tar.gz", good));
  const auto plan = json::parse(cli({"package", "install", "--from", ok.string(), "--dry-run", "--json"}, {}, web()).stdout_text);
  CHECK(plan["addons"][0]["state"] == "install");
  CHECK(cli({"package", "install", "--from", ok.string()}, {}, web()).ok());
  CHECK(cli({"package", "remove", "arch"}).ok());  // its example is read-only: removed as a package's
  fs::remove_all(kHome);
}

TEST_CASE("archive sources: an app and an example from one archive, downloaded once; the app a copy", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  app_release("demoapp", "1.0.0", 27260);
  const std::string sha = publish("demoapp-1.0.0.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  const fs::path dir = package_folder("demoapp", url_addon("app", "demoapp", "demoapp-1.0.0.tar.gz", sha) +
                                                     url_addon("example", "hello", "demoapp-1.0.0.tar.gz", sha, "examples/hello"));
  auto r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::is_directory(kHome / "apps" / "demoapp" / "bin"));
  CHECK_FALSE(fs::is_symlink(kHome / "apps" / "demoapp"));  // a copy, never a link into the cache
  CHECK(fs::is_regular_file(kHome / "apps" / "demoapp" / "app.toml"));
  CHECK(fs::is_regular_file(kHome / "examples" / "demoapp" / "hello" / "example.toml"));
  CHECK(fs::is_directory(kHome / "cache" / "sources" / sha / "demoapp-1.0.0"));
  CHECK_FALSE(fs::exists(kHome / "apps" / ".demoapp.was"));
  const json app = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp");
  CHECK(app["label"] == "Demo 1.0.0");
  CHECK(app["installed"]["version"] == "1.0.0");
  CHECK(app["installed"]["from"] == "");
  CHECK(record("demoapp")["source"] == "https://example.org/demoapp-1.0.0.tar.gz");
  CHECK(record("demoapp")["version"] == "1.0.0");  // the package's Version column has it (QA of 0.6.0, N9)
  CHECK(record("demoapp/hello")["source"] == "https://example.org/demoapp-1.0.0.tar.gz#examples/hello");
  // the cache serves it again: the web's copy is gone
  fs::remove(kWeb / "example.org" / "demoapp-1.0.0.tar.gz");
  REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp"));
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp.toml"));
  CHECK_FALSE(fs::exists(kHome / "examples" / "demoapp"));
  r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK(fs::is_directory(kHome / "apps" / "demoapp" / "bin"));
  REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  fs::remove_all(kHome);
}

// pb#415: an add-on's source may be a list of builds, each naming the machines it is for; this machine's is the one
// installed. A url source that names none is Linux x86_64's. No build for this machine: refused before any download,
// the builds there are named.
TEST_CASE("archive sources: the build for this machine, or a refusal before any download", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path rel = app_release("demoapp", "1.0.0", 27260);
  const auto build = [&](const std::string& platform) {
    std::ofstream(rel / "BUILT_FOR") << platform << "\n";
    return publish("demoapp-1.0.0-" + platform + ".tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  };
  const std::string linux_sha = build("linux-x86_64"), mac_sha = build("darwin-arm64");
  const auto entry = [](const std::string& platform, const std::string& sha, const std::string& written) {
    return "{ url = \"https://example.org/demoapp-1.0.0-" + platform + ".tar.gz\", sha256 = \"" + sha + "\", platforms = [\"" + written + "\"] }";
  };
  // darwin's written as aarch64, which is read as arm64
  const fs::path both = package_folder("demoapp", "[[addon]]\nkind = \"app\"\nname = \"demoapp\"\nsource = [" + entry("linux-x86_64", linux_sha, "linux-x86_64") + ", " +
                                                      entry("darwin-arm64", mac_sha, "darwin-aarch64") + "]\n");
  const auto built_for = [&] {
    std::string v;
    std::getline(std::ifstream(kHome / "apps" / "demoapp" / "BUILT_FOR"), v);
    return v;
  };
  const auto sources = [&] {
    std::error_code ec;
    return fs::exists(kHome / "cache" / "sources", ec) ? std::distance(fs::directory_iterator(kHome / "cache" / "sources"), fs::directory_iterator()) : 0;
  };
  for (const std::string platform : {"darwin-arm64", "linux-x86_64"}) {
    const auto r = cli({"package", "install", "--from", both.string()}, data, web(platform));
    INFO(platform << ": " << r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    CHECK(built_for() == platform);
    REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  }
  fs::remove_all(kHome / "cache");
  {
    const auto r = cli({"package", "install", "--from", both.string()}, data, web("linux-arm64"));
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring("app demoapp: no build for linux-arm64; it is built for linux-x86_64, darwin-arm64"));
    CHECK(sources() == 0);  // nothing downloaded
    CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp"));
  }
  {  // the dry run says so too
    const auto r = cli({"package", "install", "--from", both.string(), "--dry-run", "--json"}, data, web("linux-arm64"));
    const json plan = json::parse(r.stdout_text);
    CHECK(plan["addons"][0]["state"] == "no-build");
    CHECK(plan["package"]["addons"][0]["built_here"] == false);
    CHECK(plan["package"]["addons"][0]["sources"][1]["platforms"] == json{"darwin-arm64"});
  }
  // an archive that names no platforms, as every one before pb#415: Linux x86_64's only
  const fs::path plain = package_folder("demoapp", url_addon("app", "demoapp", "demoapp-1.0.0-linux-x86_64.tar.gz", linux_sha));
  {
    const auto r = cli({"package", "install", "--from", plain.string()}, data, web("darwin-arm64"));
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring("app demoapp: no build for darwin-arm64; it is built for linux-x86_64"));
    CHECK(sources() == 0);
    CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp"));
  }
  {
    const auto r = cli({"package", "install", "--from", plain.string()}, data, web("linux-x86_64"));
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    CHECK(built_for() == "linux-x86_64");
    REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  }
  fs::remove_all(kHome);
}

// QA of 0.6.0, N1: an app from a .pbpkg was linked to the folder the file was unpacked into, which then went: a copy,
// "from a file · unverified" (M1). A package's folder stays linked, "your checkout"; doctor says when its folder is gone.
TEST_CASE("an app from a .pbpkg is a copy of its own; from a package's folder, a link; doctor says when it is gone", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data", out = kHome / "out";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path dir = package_folder("qfile", "[[addon]]\nkind = \"app\"\nname = \"qfile\"\nsource = { path = \"app\" }\n");
  fs::copy(app_folder("qfile", 27266), dir / "app", fs::copy_options::recursive);
  REQUIRE(cli({"package", "pack", dir.string(), "--to", out.string()}).ok());
  auto r = cli({"package", "install", "--from", (out / "qfile-1.0.0.pbpkg").string()}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_FALSE(fs::is_symlink(kHome / "apps" / "qfile"));  // never a link into the unpacked folder, which goes
  CHECK(fs::is_regular_file(kHome / "apps" / "qfile" / "bin" / "serve"));
  json app = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "qfile");
  REQUIRE(app.is_object());
  CHECK(app["source"] == "file");
  CHECK(app["package"] == "qfile");
  CHECK(app["installed"]["from"] == "");
  CHECK_THAT(cli({"app", "list"}, data).stdout_text, ContainsSubstring("from a file · unverified"));
  CHECK(cli({"package", "doctor"}, data).ok());
  REQUIRE(cli({"package", "remove", "qfile"}, data).ok());
  CHECK_FALSE(fs::exists(kHome / "apps" / "qfile"));

  // from the package's folder: linked, as app install --from does
  r = cli({"package", "install", "--from", dir.string()}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::is_symlink(kHome / "apps" / "qfile"));
  app = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "qfile");
  CHECK(app["source"] == "checkout");
  CHECK_THAT(cli({"app", "list"}, data).stdout_text, ContainsSubstring("your checkout"));
  const std::string linked = fs::canonical(dir / "app").string();
  // its folder gone: doctor says so, and how to mend it
  fs::rename(dir / "app", kHome / "moved-away");
  r = cli({"package", "doctor"}, data);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("app qfile's folder isn't there"));
  CHECK_THAT(r.stdout_text, ContainsSubstring(linked));
  fs::rename(kHome / "moved-away", dir / "app");
  CHECK(cli({"package", "doctor"}, data).ok());
  REQUIRE(cli({"package", "remove", "qfile"}, data).ok());
  fs::remove_all(kHome);
}

// review of #489: the copy takes only the app's folder and keeps its links as links, so a link that leaves that folder
// (still inside the package) or names a place by its full path would lead into <home>/apps or to the unpacked folder,
// which goes (that one the unpack refuses already). Refused, with nothing installed.
TEST_CASE("an app from a .pbpkg whose folder links outside itself is refused, nothing installed", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data", out = kHome / "out";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  const fs::path dir = package_folder("qfile", "[[addon]]\nkind = \"app\"\nname = \"qfile\"\nsource = { path = \"app\" }\n");
  fs::copy(app_folder("qfile", 27267), dir / "app", fs::copy_options::recursive);
  fs::create_directories(dir / "shared");
  std::ofstream(dir / "shared" / "lib.txt") << "shared";
  for (const auto& [link, to] : std::vector<std::pair<std::string, fs::path>>{{"lib.txt", "../shared/lib.txt"}, {"abs.txt", dir / "app" / "icon.png"}}) {
    fs::remove_all(dir / "app" / "lib.txt"), fs::remove_all(dir / "app" / "abs.txt");
    fs::create_symlink(to, dir / "app" / link);
    fs::remove_all(out);
    REQUIRE(cli({"package", "pack", dir.string(), "--to", out.string()}).ok());
    const auto r = cli({"package", "install", "--from", (out / "qfile-1.0.0.pbpkg").string()}, data);
    INFO(link << " → " << to << "\n"
              << r.stdout_text << r.stderr_text);
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("nothing was installed"));
    CHECK_FALSE(fs::exists(fs::symlink_status(kHome / "apps" / "qfile")));
    CHECK_FALSE(fs::exists(fs::symlink_status(kHome / "apps" / ".qfile.new")));
    CHECK(cli({"package", "doctor"}, data).ok());
  }
  fs::remove_all(kHome);
}

// review of #468: the cache holds only what passed its SHA-256 check here; a folder under that name that no checked
// download kept (a killed command's, anyone's) is never taken for the archive
TEST_CASE("archive sources: a folder in the cache that no checked download kept is fetched again", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  app_release("demoapp", "1.0.0", 27264);
  const std::string sha = publish("demoapp-1.0.0.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  const fs::path stray = kHome / "cache" / "sources" / sha / "demoapp-1.0.0";
  fs::create_directories(stray / "bin");
  std::ofstream(stray / "app.toml") << "name = \"demoapp\"\nlabel = \"Stray\"\nlaunch = \"bin/serve\"\nport = 27264\n";
  std::ofstream(stray / "bin" / "serve") << "#!/bin/sh\necho stray\n";
  const fs::path dir = package_folder("demoapp", url_addon("app", "demoapp", "demoapp-1.0.0.tar.gz", sha));
  auto r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp")["label"] == "Demo 1.0.0");
  CHECK_THAT(slurp(kHome / "apps" / "demoapp" / "bin" / "serve"), ContainsSubstring("stand_in_server.py"));
  // what the checked download kept serves the next install, the web gone
  fs::remove(kWeb / "example.org" / "demoapp-1.0.0.tar.gz");
  REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp")["label"] == "Demo 1.0.0");
  REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  fs::remove_all(kHome);
}

// QA N13: words that read as something else said as what they are
TEST_CASE("an update with a version, and package remove with several packages, say what they take", "[cli][package-install]") {
  fs::remove_all(kHome);
  auto r = cli({"app", "update", "qapp@1.1.0"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat app update takes a name, not a version (qapp@1.1.0): paperboat app update qapp updates it to the newest"));
  r = cli({"package", "update", "qapp@1.1.0"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat package update takes a name, not a version (qapp@1.1.0): paperboat package update qapp"));
  r = cli({"package", "remove", "a", "b", "bad-sha"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("package remove takes one package (or a runtime and its package), not a, b and bad-sha"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("packages are for the"));
  fs::remove_all(kHome);
}

TEST_CASE("archive sources: a later add-on's failure rolls the app back, and what was there comes back", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  app_release("demoapp", "2.0.0", 27261);
  const std::string sha = publish("demoapp-2.0.0.tar.gz", kHome / "rel", {"demoapp-2.0.0"});
  const fs::path dir = package_folder("demoapp", url_addon("app", "demoapp", "demoapp-2.0.0.tar.gz", sha) +
                                                     url_addon("example", "nothing", "demoapp-2.0.0.tar.gz", sha, "examples/nothing"));
  // none before: none after
  auto r = cli({"package", "install", "--from", dir.string()}, data, web());
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("rolled back"));
  // QA N13: an archive's missing subdir is the archive's, and what was rolled back is said on the same line, once each
  CHECK_THAT(r.stderr_text, ContainsSubstring("its subdir examples/nothing isn't a folder in the archive"));
  CHECK_THAT(r.stderr_text, ContainsSubstring(" · rolled back: app demoapp"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("\nrolled back"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring(";)"));
  CHECK_FALSE(fs::exists(fs::symlink_status(kHome / "apps" / "demoapp")));
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp.toml"));
  CHECK(packages_installed().empty());
  // a checkout installed before: linked again, as it was
  const fs::path checkout = app_release("demoapp", "0.9.0", 27261);
  REQUIRE(cli({"app", "install", "demoapp", "--from", checkout.string()}, data).ok());
  r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stderr_text);
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("app demoapp as it was"));
  CHECK(fs::is_symlink(kHome / "apps" / "demoapp"));
  CHECK(fs::canonical(kHome / "apps" / "demoapp") == fs::canonical(checkout));
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp")["installed"]["from"] == fs::canonical(checkout).string());
  CHECK_FALSE(fs::exists(kHome / "apps" / ".demoapp.was"));
  CHECK_FALSE(fs::exists(kHome / "apps" / ".demoapp.new"));
  CHECK(cli({"app", "uninstall", "demoapp"}, data).ok());
  fs::remove_all(kHome);
}

TEST_CASE("archive sources: an add-on that waits installs from its archive when its kind comes", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data", kit = kHome / "kits" / "kit-z";
  fs::create_directories(data);
  fs::create_directories(kit);
  std::ofstream(data / "apps.toml") << "";
  std::ofstream(kit / "kit.toml") << "name = \"kit-z\"\n";
  const std::string sha = publish("kit-z.tar.gz", kHome / "kits", {"kit-z"});
  const fs::path dir = package_folder("kits", url_addon("zed-kind", "kit-z", "kit-z.tar.gz", sha));
  REQUIRE(cli({"package", "install", "--from", dir.string()}, data, web()).ok());
  CHECK(record("kit-z")["state"] == "pending");
  // the app that takes it: its kind's install copies the folder it is given
  const fs::path src = app_folder("taker", 27262);
  std::ofstream(src / "commands.toml") << "cli = \"bin/kit\"\n";
  std::ofstream(src / "addons.toml") << "[[handles]]\nkind = \"zed-kind\"\nlabel = \"Zeds\"\nscope = \"user\"\n"
                                     << "install = [\"install\", \"{name}\", \"{dir}\"]\nremove = [\"remove\", \"{name}\"]\nlist = [\"list\"]\n";
  std::ofstream(src / "bin" / "kit") << "#!/bin/sh\n[ \"$1\" = install ] && cp -r \"$3\" '" << (kHome / "got").string() << "'\nexit 0\n";
  fs::permissions(src / "bin" / "kit", fs::perms::owner_all);
  const auto r = cli({"app", "install", "taker", "--from", src.string()}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("installed the waiting app package zed-kind kit-z"));
  CHECK(fs::is_regular_file(kHome / "got" / "kit.toml"));
  CHECK(record("kit-z")["source"] == "https://example.org/kit-z.tar.gz");
  CHECK(cli({"app", "uninstall", "taker"}, data).ok());
  fs::remove_all(kHome);
}

std::shared_ptr<void> serve_git(const fs::path& root, int port);

// P9 PR 3 (pb#261): a runtime's add-on from git with a subdir, or from an archive, is a folder: paperboat fetches the pinned
// source and hands the folder to the runtime's add_path, as a made package's. A whole repository still goes by add_url_rev.
TEST_CASE("a runtime's add-on from git with a subdir, or from an archive, installs its folder through add_path", "[cli][package-install][archive]") {
  libs_runtime(true, kNative);
  const fs::path lib = kHome / "src" / "libsrc";
  const fs::path repo = kHome / "repos" / "patio";
  fs::remove_all(repo);
  fs::create_directories(repo / "julia" / "PatioLib" / "src");
  std::ofstream(repo / "julia" / "PatioLib" / "Project.toml") << "name = \"PatioLib\"\n";
  std::ofstream(repo / "julia" / "PatioLib" / "src" / "PatioLib.jl") << "module PatioLib end\n";
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    const auto r = ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20));
    REQUIRE(r.ok());
    return r.stdout_text.substr(0, r.stdout_text.find_last_not_of('\n') + 1);
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  git({"tag", "-a", "v0.1.0", "-m", "v0.1.0"});
  const std::string commit = git({"rev-parse", "HEAD"}), url = "https://example.invalid/patio.git";
  const auto server = serve_git(repo.parent_path(), 27413);
  auto env = kNative;
  env.insert(env.end(), {{"GIT_CONFIG_COUNT", "1"}, {"GIT_CONFIG_KEY_0", "url.http://127.0.0.1:27413/patio/.git.insteadOf"}, {"GIT_CONFIG_VALUE_0", url}});
  for (const auto& w : web()) env.push_back(w);
  const fs::path libs = kHome / "state" / "deps" / "libsrt-0-1" / "user" / "libs";
  const auto given = [&](const std::string& name) {
    std::ifstream in(libs / ("folder-" + name));
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  };

  // from git, its subdir: the folder, never the repository's URL
  const fs::path dir = package_folder("patio-libs", "[[addon]]\nkind = \"demo-lib\"\nname = \"PatioLib\"\nsource = { git = \"" + url +
                                                        "\", tag = \"v0.1.0\", commit = \"" + commit + "\", subdir = \"julia/PatioLib\" }\n");
  auto r = cli({"package", "install", "--from", dir.string(), "--json"}, {}, env);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(given("PatioLib") == "Project.toml\nsrc\n");
  CHECK(record("PatioLib")["source"] == url + "@v0.1.0#julia/PatioLib");
  CHECK(record("PatioLib")["commit"] == commit);
  CHECK(record("PatioLib")["owner"] == "patio-libs");
  REQUIRE(cli({"package", "remove", "patio-libs"}, {}, env).ok());
  cli({"package", "remove", "libsrt", "folder-PatioLib"}, {}, kNative);

  // from an archive, its subdir
  fs::create_directories(lib / "patio-0.1.0" / "modelica" / "PatioROS");
  std::ofstream(lib / "patio-0.1.0" / "modelica" / "PatioROS" / "package.mo") << "package PatioROS end PatioROS;\n";
  const std::string sha = publish("patio-0.1.0.tar.gz", lib, {"patio-0.1.0"});
  const fs::path arch = package_folder("patio-arch", url_addon("demo-lib", "PatioROS", "patio-0.1.0.tar.gz", sha, "modelica/PatioROS"));
  CHECK(addon(json::parse(cli({"package", "install", "--from", arch.string(), "--dry-run", "--json"}, {}, env).stdout_text), "PatioROS")["state"] == "install");
  r = cli({"package", "install", "--from", arch.string()}, {}, env);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(given("PatioROS") == "package.mo\n");
  CHECK(record("PatioROS")["source"] == "https://example.org/patio-0.1.0.tar.gz#modelica/PatioROS");
  REQUIRE(cli({"package", "remove", "patio-arch"}, {}, env).ok());
  cli({"package", "remove", "libsrt", "folder-PatioROS"}, {}, kNative);

  // waiting for its runtime: installed from the archive when the runtime comes
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  r = cli({"package", "install", "--from", arch.string()}, {}, env);
  REQUIRE(r.ok());
  CHECK(record("PatioROS")["state"] == "pending");
  libs_runtime(true, env);
  CHECK(given("PatioROS") == "package.mo\n");
  CHECK(record("PatioROS")["state"] != "pending");
  REQUIRE(cli({"package", "remove", "patio-arch"}, {}, env).ok());
  cli({"package", "remove", "libsrt", "folder-PatioROS"}, {}, kNative);

  // a runtime that takes no folder (no add_path): left out, and said
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  const fs::path file = kHome / "src" / "libs.runtime.toml";
  libs_runtime(true, kNative);  // its file, then without make and add_path
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  std::string text;
  {
    std::ifstream in(file);
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  text.erase(text.find("make = "), text.find("remove = ") - text.find("make = "));
  std::ofstream(file) << text;
  REQUIRE(cli({"addon", "add", "runtime", file.string()}, {}, kNative).ok());
  const json plan = json::parse(cli({"package", "install", "--from", arch.string(), "--dry-run", "--json"}, {}, env).stdout_text);
  CHECK(addon(plan, "PatioROS")["state"] == "skipped");
  CHECK_THAT(addon(plan, "PatioROS")["why"].get<std::string>(), ContainsSubstring("takes no folder"));
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  fs::remove_all(kWeb);
}

// ── examples in packages (pb#296): the platform's `example` kind ──

namespace {
// <package folder>/examples/<name>: an example folder, with what a run leaves (build/, __pycache__/) beside it
void example_in(const fs::path& dir, const std::string& name, const std::string& text) {
  const fs::path x = dir / "examples" / name;
  fs::create_directories(x / "build");
  fs::create_directories(x / "__pycache__");
  std::ofstream(x / "example.toml") << "kind = \"flow\"\napp = \"simplicial\"\nname = \"" << text << "\"\n";
  std::ofstream(x / "build" / "out.bin") << "built\n";
  std::ofstream(x / "__pycache__" / "x.pyc") << "cached\n";
}
std::string example_addon(const std::string& name) {
  return "[[addon]]\nkind = \"example\"\nname = \"" + name + "\"\nsource = { path = \"examples/" + name + "\" }\n";
}
bool writable(const fs::path& p) { return (fs::status(p).permissions() & fs::perms::owner_write) != fs::perms::none; }
}  // namespace

TEST_CASE("example add-ons: by id, read-only in examples/<package>/<example>; update and remove follow the package", "[cli][package-install][examples]") {
  const fs::path dir = package_folder("optim", example_addon("lqr-cart"));
  example_in(dir, "lqr-cart", "LQR cart");
  std::ofstream(dir / "examples" / "lqr-cart" / "old.txt") << "only in 1.0.0\n";
  const fs::path at = kHome / "examples" / "optim" / "lqr-cart";
  fs::remove_all(kHome / "examples");
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  REQUIRE(fs::is_regular_file(at / "example.toml"));
  CHECK_FALSE(fs::exists(at / "build"));  // what a run leaves stays behind
  CHECK_FALSE(fs::exists(at / "__pycache__"));
  CHECK_FALSE(writable(at / "example.toml"));  // read-only on disk, as every example opens
  CHECK_FALSE(writable(at));
  const json rec = record("optim/lqr-cart");  // recorded by its id
  REQUIRE(rec.is_object());
  CHECK(rec["kind"] == "example");
  CHECK(rec["owner"] == "optim");
  CHECK(cli({"package", "doctor"}).ok());  // the record and the folder agree

  // another package's example of the same name is its own, never shared
  const fs::path other = package_folder("optim2", example_addon("lqr-cart"));
  example_in(other, "lqr-cart", "Another cart");
  REQUIRE(cli({"package", "install", "--from", other.string()}).ok());
  CHECK(record("optim2/lqr-cart")["owner"] == "optim2");
  CHECK(record("optim/lqr-cart")["owner"] == "optim");
  REQUIRE(cli({"package", "remove", "optim2"}).ok());
  CHECK_FALSE(fs::exists(kHome / "examples" / "optim2"));
  CHECK(fs::exists(at / "example.toml"));

  // an update replaces the folder whole: a file the new version dropped is gone
  example_in(dir, "lqr-cart", "LQR cart, new");
  fs::remove(dir / "examples" / "lqr-cart" / "old.txt");
  set_version(dir, "optim", "1.1.0", example_addon("lqr-cart"));
  r = cli({"package", "update", "optim"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(slurp(at / "example.toml"), ContainsSubstring("LQR cart, new"));
  CHECK_FALSE(fs::exists(at / "old.txt"));
  CHECK_FALSE(writable(at / "example.toml"));

  // a folder gone from under its record: doctor says so
  fs::permissions(at, fs::perms::owner_write, fs::perm_options::add);
  fs::permissions(at / "example.toml", fs::perms::owner_write, fs::perm_options::add);
  fs::remove(at / "example.toml");
  r = cli({"package", "doctor", "--json"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("optim/lqr-cart"));
  REQUIRE(cli({"package", "remove", "optim"}).ok());
  CHECK_FALSE(fs::exists(kHome / "examples" / "optim"));
  fs::remove_all(kHome / "examples");  // the other example tests start without it
}

// QA of P8, B5: the Launcher's Packages page named each example's app "an app": package status gave no `app`
TEST_CASE("package status gives each example add-on the app it opens in", "[cli][package-install][examples]") {
  fs::remove_all(kHome / "examples");
  const fs::path dir = package_folder("optim-apps", example_addon("lqr-cart"));
  example_in(dir, "lqr-cart", "LQR cart");
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const json st = json::parse(cli({"package", "status", "--json"}).stdout_text);
  json ex;
  for (const auto& p : st["packages"])
    if (p["name"] == "optim-apps")
      for (const auto& x : p["addons"])
        if (x["kind"] == "example") ex = x;
  INFO(st.dump(2));
  REQUIRE(ex.is_object());
  CHECK(ex["name"] == "optim-apps/lqr-cart");
  CHECK(ex["app"] == "simplicial");  // its example.toml's
  REQUIRE(cli({"package", "remove", "optim-apps"}).ok());
  fs::remove_all(kHome / "examples");
}

TEST_CASE("example add-ons: a failing install leaves no folder and no record (review of #398)", "[cli][package-install][examples]") {
  fs::remove_all(kHome / "examples");
  // a later add-on fails: the package's example, already in, goes again with the rest of the transaction
  handler_app("demo-kit");
  const fs::path dir = package_folder("optim-breaks", example_addon("lqr-cart") +
                                                          "[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  example_in(dir, "lqr-cart", "LQR cart");
  auto r = cli({"package", "install", "--from", dir.string()});
  CHECK_FALSE(r.ok());
  CHECK_FALSE(fs::exists(kHome / "examples" / "optim-breaks"));
  CHECK(record("optim-breaks/lqr-cart").is_null());
  CHECK(packages_installed().empty());
  remove_app("demo");

  // the copy itself fails (a file it can't read): no half-copied folder, and no package folder it made
  const fs::path one = package_folder("optim-unreadable", example_addon("lqr-cart"));
  example_in(one, "lqr-cart", "LQR cart");
  const fs::path locked = one / "examples" / "lqr-cart" / "data.csv";
  std::ofstream(locked) << "1,2\n";
  fs::permissions(locked, fs::perms::none);
  r = cli({"package", "install", "--from", one.string()});
  fs::permissions(locked, fs::perms::owner_all);
  if (!r.ok()) {  // root reads it anyway: then there is nothing to check
    CHECK_FALSE(fs::exists(kHome / "examples" / "optim-unreadable"));
    CHECK(record("optim-unreadable/lqr-cart").is_null());
  } else {
    REQUIRE(cli({"package", "remove", "optim-unreadable"}).ok());
  }
  fs::remove_all(kHome / "examples");
}

TEST_CASE("addon add example: a loose example is local/<name>; addon remove takes it out", "[cli][addon][examples]") {
  const fs::path src = kHome / "my-examples";
  fs::remove_all(src);
  example_in(src, "water-tank", "Water tank");
  auto r = cli({"addon", "add", "example", (src / "examples" / "water-tank").string(), "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["name"] == "local/water-tank");
  const fs::path at = kHome / "examples" / "local" / "water-tank";
  CHECK(fs::is_regular_file(at / "example.toml"));
  CHECK_FALSE(writable(at / "example.toml"));
  // again: replaced whole, never refused
  REQUIRE(cli({"addon", "add", "example", (src / "examples" / "water-tank").string()}).ok());
  // a folder without an example.toml isn't one
  fs::create_directories(src / "nothing");
  CHECK(cli({"addon", "add", "example", (src / "nothing").string()}).exit_code == 2);
  CHECK(cli({"addon", "add", "example", (src / "examples" / "water-tank").string(), "--name", "a/b"}).exit_code == 2);  // a loose one is local's
  REQUIRE(cli({"addon", "remove", "example", "local/water-tank"}).ok());
  CHECK_FALSE(fs::exists(kHome / "examples" / "local"));
  fs::remove_all(kHome / "examples");  // the other example tests start without it
}

TEST_CASE("example list|search|open over installed packages: ids, --package, the --json fields; one not installed is offered", "[cli][examples]") {
  const fs::path repo = kHome / "ex-repo";
  fs::remove_all(repo);
  fs::remove_all(kHome / "examples");
  fs::create_directories(repo / "simplicial" / "01-thermostat");
  std::ofstream(repo / "simplicial" / "01-thermostat" / "example.toml") << "kind = \"flow\"\napp = \"simplicial\"\nname = \"Thermostat\"\ndescription = \"A room\"\n";
  fs::create_directories(repo / "optim" / "lqr-cart");  // a group with a package's id: the package's wins
  std::ofstream(repo / "optim" / "lqr-cart" / "example.toml") << "kind = \"flow\"\napp = \"simplicial\"\nname = \"Old cart\"\n";
  const std::pair<std::string, std::string> dir{"PAPERBOAT_EXAMPLES_DIR", repo.string()};
  const fs::path pkg = package_folder("optim", example_addon("lqr-cart") + example_addon("fit-curve"));
  example_in(pkg, "lqr-cart", "LQR cart");
  example_in(pkg, "fit-curve", "Fit a curve");
  std::ofstream(pkg / "examples" / "fit-curve" / "example.toml") << "kind = \"notebook\"\napp = \"julix\"\nname = \"Fit a curve\"\ndescription = \"Least squares\"\n";
  REQUIRE(cli({"package", "install", "--from", pkg.string()}).ok());

  auto all = json::parse(cli({"example", "list", "--json"}, {}, {dir}).stdout_text);
  REQUIRE(all.size() == 3);
  CHECK(all[0]["id"] == "optim/fit-curve");
  CHECK(all[1]["id"] == "optim/lqr-cart");
  CHECK(all[1]["name"] == "LQR cart");  // the package's, not paperboat-examples' group of that name
  CHECK(all[1]["source"] == "package");
  CHECK(all[1]["package"] == "optim");
  CHECK(all[1]["version"] == "1.0.0");
  CHECK(all[1]["root"] == (kHome / "examples").string());  // <root>/<package>/<example> is its folder, as for every example
  CHECK(all[1]["path"] == (kHome / "examples" / "optim" / "lqr-cart").string());
  CHECK(all[2]["source"] == "examples");
  CHECK(json::parse(cli({"example", "list", "--package", "optim", "--json"}, {}, {dir}).stdout_text).size() == 2);
  const auto julix = json::parse(cli({"example", "list", "--app", "julix", "--json"}, {}, {dir}).stdout_text);  // Ctrl+K's list: no app change
  REQUIRE(julix.size() == 1);
  CHECK(julix[0]["id"] == "optim/fit-curve");

  // search: every word, over id, name, description, app and package
  auto found = json::parse(cli({"example", "search", "least julix", "--json"}, {}, {dir}).stdout_text);
  REQUIRE(found.size() == 1);
  CHECK(found[0]["id"] == "optim/fit-curve");
  CHECK(json::parse(cli({"example", "search", "OPTIM", "--json"}, {}, {dir}).stdout_text).size() == 2);
  CHECK(json::parse(cli({"example", "search", "room", "--app", "julix", "--json"}, {}, {dir}).stdout_text).empty());
  CHECK_THAT(cli({"example", "search", "nothing-like-it"}, {}, {dir}).stdout_text, ContainsSubstring("No example matches"));

  // paperboat-examples out of reach: the packages' are still listed, and that is said
  const auto offline = cli({"example", "list", "--json"}, {}, {{"PAPERBOAT_EXAMPLES_DIR", ""}, {"PAPERBOAT_GITHUB_API", "file:///nowhere"}});
  REQUIRE(offline.ok());
  CHECK(json::parse(offline.stdout_text).size() >= 2);

  // copy: the user's own, writable
  const fs::path mine = kHome / "my-copies";
  fs::remove_all(mine);
  fs::create_directories(mine);
  REQUIRE(cli({"example", "copy", "optim/lqr-cart", "--to", mine.string()}, {}, {dir}).ok());
  CHECK(writable(mine / "lqr-cart" / "example.toml"));

  // a package that isn't installed, in an index: not found here, so the install is said (with --json, for an app)
  const fs::path index = kHome / "ex-index";
  fs::remove_all(index);
  fs::create_directories(index / "packages" / "carts");
  std::ofstream(index / "index.toml") << "paperboat-index = 1\nname = \"ex-index\"\n";
  std::ofstream(index / "packages" / "carts" / "2.0.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"carts\"\nversion = \"2.0.0\"\n[[addon]]\nkind = \"example\"\nname = \"pole\"\n"
         "source = { git = \"https://example.com/carts.git\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
  REQUIRE(cli({"index", "add", "ex-index", index.string()}).ok());
  const auto offer = cli({"example", "open", "carts/pole", "--json"}, {}, {dir});
  CHECK(offer.exit_code == 2);
  const json o = json::parse(offer.stdout_text);
  CHECK(o["install"]["package"] == "carts");
  CHECK(o["install"]["version"] == "2.0.0");
  CHECK(o["install"]["command"] == "paperboat package install carts");
  CHECK_THAT(cli({"example", "open", "carts/pole"}, {}, {dir}).stderr_text, ContainsSubstring("paperboat package install carts"));  // no terminal: said
  CHECK(cli({"example", "open", "carts/nope", "--json"}, {}, {dir}).exit_code == 2);
  CHECK_THAT(cli({"example", "open", "carts/nope"}, {}, {dir}).stderr_text, ContainsSubstring("no example carts/nope"));

  REQUIRE(cli({"index", "remove", "ex-index"}).ok());
  REQUIRE(cli({"package", "remove", "optim"}).ok());
  CHECK(json::parse(cli({"example", "list", "--json"}, {}, {dir}).stdout_text)[0]["source"] == "examples");  // gone with it; the group is back
  fs::remove_all(kHome / "examples");
}

TEST_CASE("a package's other words: package search finds it by them, and package list says them with no index", "[cli][package-install]") {
  fs::remove_all(kHome);
  const fs::path index = kHome / "words-index", pkg = kHome / "words-pkg";
  fs::create_directories(index / "packages" / "kalman-kit");
  fs::create_directories(pkg);
  std::ofstream(index / "index.toml") << "paperboat-index = 1\nname = \"words-index\"\n";
  std::ofstream(index / "packages" / "kalman-kit" / "1.0.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"kalman-kit\"\nversion = \"1.0.0\"\ndescription = \"Filters\"\nalias = [\"state estimator\"]\n[[addon]]\nkind = \"toolkit\"\n"
         "name = \"kalman\"\nalias = [\"sensor fusion\"]\nsource = { git = \"https://example.org/k.git\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
  REQUIRE(cli({"index", "add", "words-index", index.string()}).ok());
  for (const char* typed : {"estimator", "Sensor Fusion"}) {
    INFO(typed);
    const json j = json::parse(cli({"package", "search", typed, "--json"}).stdout_text);
    REQUIRE(j.size() == 1);
    CHECK(j[0]["name"] == "kalman-kit");
    CHECK(j[0]["alias"] == json{"state estimator"});
    CHECK(j[0]["addons"][0]["alias"] == json{"sensor fusion"});
  }

  std::ofstream(pkg / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"lab-kit\"\nversion = \"0.1.0\"\nlabel = \"Lab kit\"\ndescription = \"What the lab uses.\"\nalias = [\"bench\"]\n";
  const auto r = cli({"package", "install", "--from", pkg.string()});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const json j = json::parse(cli({"package", "list", "--json"}).stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["label"] == "Lab kit");
  CHECK(j[0]["description"] == "What the lab uses.");
  CHECK(j[0]["alias"] == json{"bench"});
  fs::remove_all(kHome);
}

TEST_CASE("examples from the index: package search finds a package by its examples; example search --index lists them", "[cli][examples]") {
  const fs::path index = kHome / "ex-index3";
  fs::remove_all(index);
  fs::create_directories(index / "packages" / "carts");
  std::ofstream(index / "index.toml") << "paperboat-index = 1\nname = \"ex-index3\"\n";
  std::ofstream(index / "packages" / "carts" / "2.0.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"carts\"\nversion = \"2.0.0\"\ndescription = \"Carts\"\n[[addon]]\nkind = \"example\"\nname = \"pole\"\n"
         "description = \"Balance an inverted pendulum\"\napp = \"simplicial\"\n"
         "source = { git = \"https://example.com/carts.git\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
  REQUIRE(cli({"index", "add", "ex-index3", index.string()}).ok());
  const std::pair<std::string, std::string> none{"PAPERBOAT_EXAMPLES_DIR", (kHome / "no-such-examples").string()};

  // package search: an example's name and line find its package; each add-on says its description and app
  auto r = cli({"package", "search", "pendulum", "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  auto j = json::parse(r.stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["name"] == "carts");
  CHECK(j[0]["addons"][0]["description"] == "Balance an inverted pendulum");
  CHECK(j[0]["addons"][0]["app"] == "simplicial");

  // example search: not without --index; with it, marked with the package to install
  CHECK_THAT(cli({"example", "search", "pendulum"}, {}, {none}).stdout_text, ContainsSubstring("No example matches"));
  r = cli({"example", "search", "pendulum", "--index", "--json"}, {}, {none});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  j = json::parse(r.stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["id"] == "carts/pole");
  CHECK(j[0]["source"] == "index");
  CHECK(j[0]["app"] == "simplicial");
  CHECK(j[0]["version"] == "2.0.0");
  CHECK(j[0]["install"] == "paperboat package install carts");
  CHECK(json::parse(cli({"example", "search", "--index", "pole", "--json"}, {}, {none}).stdout_text).size() == 1);  // --index first, then the text
  CHECK(json::parse(cli({"example", "search", "pole", "--app", "julix", "--index", "--json"}, {}, {none}).stdout_text).empty());
  CHECK_THAT(cli({"example", "search", "pole", "--index"}, {}, {none}).stdout_text, ContainsSubstring("(install carts 2.0.0)"));

  // example list: not without --index; with it, every one at once, after yours
  CHECK(json::parse(cli({"example", "list", "--json"}, {}, {none}).stdout_text).empty());
  r = cli({"example", "list", "--app", "simplicial", "--index", "--json"}, {}, {none});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  j = json::parse(r.stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["id"] == "carts/pole");
  CHECK(j[0]["source"] == "index");
  CHECK(json::parse(cli({"example", "list", "--app", "julix", "--index", "--json"}, {}, {none}).stdout_text).empty());
  CHECK(json::parse(cli({"example", "list", "--package", "carts", "--index", "--json"}, {}, {none}).stdout_text).size() == 1);
  CHECK_THAT(cli({"example", "list", "--index"}, {}, {none}).stdout_text, ContainsSubstring("(install carts 2.0.0)"));

  // the manifest: an add-on's app is a name, its description one line
  const fs::path bad = package_folder("badex", "[[addon]]\nkind = \"example\"\nname = \"x\"\napp = \"no such app\"\nsource = { path = \"kits/kit-a\" }\n");
  CHECK(cli({"package", "info", "--from", bad.string()}).exit_code == 2);
  set_version(bad, "badex", "1.0.0", "[[addon]]\nkind = \"example\"\nname = \"x\"\ndescription = \"two\\nlines\"\nsource = { path = \"kits/kit-a\" }\n");
  CHECK(cli({"package", "info", "--from", bad.string()}).exit_code == 2);
  REQUIRE(cli({"index", "remove", "ex-index3"}).ok());
}

TEST_CASE("example check: each [[check]] run headless against its golden file; --update, --strict, skip, pending", "[cli][examples]") {
  const fs::path ex = kHome / "golden" / "demo";
  fs::remove_all(kHome / "golden");
  const auto put = [](const fs::path& f, const std::string& text) {
    fs::create_directories(f.parent_path());
    std::ofstream(f) << text;
  };
  const auto manifest = [&](const fs::path& dir, const std::string& checks) {
    put(dir / "example.toml", "kind = \"flow\"\napp = \"simplicial\"\nname = \"Demo\"\ndescription = \"d\"\n" + checks);
  };
  // json: what the run prints; csv: a file it writes (quoted header, as OpenModelica's); simplicial: protocol lines; exit
  manifest(ex / "json",
           "[[check]]\nrun = [\"sh\", \"-c\", \"echo '{\\\"x\\\": 1.0000001, \\\"y\\\": [1, 2], \\\"z\\\": 9}'\"]\noutput = \"json\"\nvars = [\"x\", \"y\"]\n"
           "golden = \"golden.json\"\natol = 1e-3\n");
  put(ex / "json" / "golden.json", "{\n  \"x\": 1.0,\n  \"y\": [1, 2]\n}\n");
  manifest(ex / "csv",
           "[[check]]\nrun = [\"sh\", \"-c\", \"printf '\\\"time\\\",\\\"x\\\"\\\\n0,1\\\\n1,2.5\\\\n' > res.csv\"]\noutput = \"csv\"\nfile = \"res.csv\"\n"
           "vars = [\"time\", \"x\"]\ngolden = \"golden.json\"\n");
  put(ex / "csv" / "golden.json", "{\n  \"time\": [0, 1],\n  \"x\": [1, 2.5]\n}\n");
  manifest(ex / "station",
           "[[check]]\nrun = [\"sh\", \"-c\", \"echo '{\\\"type\\\":\\\"signal\\\",\\\"node\\\":\\\"n1\\\",\\\"v\\\":0.5}'; "
           "echo '{\\\"type\\\":\\\"log\\\",\\\"text\\\":\\\"settled at 0.5\\\"}'; echo '{\\\"type\\\":\\\"run.finished\\\",\\\"status\\\":\\\"done\\\"}'\"]\n"
           "output = \"simplicial\"\ngolden = \"expected.json\"\n");
  put(ex / "station" / "expected.json", "{\"status\": \"done\", \"signals\": {\"n1\": [0.4, 0.2]}, \"logs\": [\"settled\"]}\n");
  manifest(ex / "builds", "[[check]]\nbuild = [[\"sh\", \"-c\", \"mkdir -p build && touch build/made\"]]\nrun = [\"test\", \"-f\", \"{dir}/build/made\"]\noutput = \"exit\"\n");
  manifest(ex / "waits", "pending = \"ex#1: not yet\"\n");
  manifest(ex / "tools", "[[check]]\nrequires = [\"no-such-tool-here\"]\nrun = [\"true\"]\noutput = \"exit\"\n");
  manifest(ex / "app", "[[check]]\nrun = [\"test\", \"-d\", \"{nosuchapp}\"]\noutput = \"exit\"\n");

  auto r = cli({"example", "check", ex.string()});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 0);  // a skip and a pending are said, not failed
  CHECK_THAT(r.stdout_text, ContainsSubstring("ok      json"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("ok      csv"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("ok      station"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("ok      builds"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("pending waits"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("needs no-such-tool-here"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("no nosuchapp here (install it, or set $NOSUCHAPP_DIR"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("4 ok, 2 skip, 1 pending"));
  CHECK(cli({"example", "check", ex.string(), "--strict"}).exit_code == 1);  // CI, with its tools: a skip fails
  CHECK(cli({"example", "check", (ex / "app").string()}, {}, {{"NOSUCHAPP_DIR", kHome.string()}}).ok());  // {app}: $<APP>_DIR
  // QA of 0.6.0, N7: a path in an app's folder that its release hasn't (a checkout's engine/): a skip that says so, never a
  // build against a folder that isn't there
  manifest(ex / "engine", "[[check]]\nbuild = [[\"sh\", \"-c\", \"exit 1\", \"-DENGINE_DIR={nosuchapp}/engine\"]]\nrun = [\"true\"]\noutput = \"exit\"\n");
  r = cli({"example", "check", (ex / "engine").string()}, {}, {{"NOSUCHAPP_DIR", kHome.string()}});
  INFO(r.stdout_text);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("skip    " + (ex / "engine").string()));
  CHECK_THAT(r.stdout_text, ContainsSubstring(" has no engine (a checkout of nosuchapp has: set $NOSUCHAPP_DIR to one)"));
  fs::create_directories(kHome / "engine");  // there: the build runs (and fails here, as it says)
  CHECK(cli({"example", "check", (ex / "engine").string()}, {}, {{"NOSUCHAPP_DIR", kHome.string()}}).exit_code == 1);
  fs::remove_all(kHome / "engine");
  // the recheck: a release's engine/ is there but holds only toolkit/, and cmake was given it ("does not contain a
  // CMakeLists.txt"): a folder of the app's that a cmake command takes is a CMake project or package, else a skip
  manifest(ex / "engine",
           "[[check]]\nbuild = [[\"cmake\", \"-S\", \".\", \"-B\", \"build\", \"-DPAPERBOAT_ENGINE_DIR={nosuchapp}/engine\"]]\n"
           "run = [\"true\"]\noutput = \"exit\"\n");
  fs::create_directories(kHome / "engine" / "toolkit");
  r = cli({"example", "check", (ex / "engine").string()}, {}, {{"NOSUCHAPP_DIR", kHome.string()}});
  INFO(r.stdout_text);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("skip    " + (ex / "engine").string()));
  CHECK_THAT(r.stdout_text, ContainsSubstring("engine isn't a CMake project (no CMakeLists.txt; a checkout of nosuchapp has one: set $NOSUCHAPP_DIR to it)"));
  std::ofstream(kHome / "engine" / "CMakeLists.txt") << "project(engine)\n";  // a checkout's: the build runs (and fails here)
  r = cli({"example", "check", (ex / "engine").string()}, {}, {{"NOSUCHAPP_DIR", kHome.string()}});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, !ContainsSubstring("isn't a CMake project"));
  fs::remove_all(kHome / "engine");
  fs::remove_all(ex / "engine");

  // a result off its golden value: FAIL, saying which and by how much
  put(ex / "csv" / "golden.json", "{\n  \"time\": [0, 1],\n  \"x\": [1, 2.4]\n}\n");
  put(ex / "station" / "expected.json", "{\"status\": \"done\", \"signals\": {\"n1\": [0.4, 0.01]}, \"logs\": [\"never said\"]}\n");
  r = cli({"example", "check", (ex / "csv").string(), (ex / "station").string(), "--json"});
  CHECK(r.exit_code == 1);
  const json j = json::parse(r.stdout_text);
  CHECK(j["counts"]["FAIL"] == 2);
  CHECK_THAT(j.dump(), ContainsSubstring("x[1] = 2.5, expected 2.4"));
  CHECK_THAT(j.dump(), ContainsSubstring("n1 = 0.5, expected 0.4 ± 0.01"));
  CHECK_THAT(j.dump(), ContainsSubstring("no log line contains 'never said'"));

  // --update rewrites them from a run: one result per line; an expected.json keeps each tolerance and its logs
  REQUIRE(cli({"example", "check", (ex / "csv").string(), (ex / "station").string(), "--update"}).ok());
  CHECK(slurp(ex / "csv" / "golden.json") == "{\n  \"time\": [0.0, 1.0],\n  \"x\": [1.0, 2.5]\n}\n");  // as golden.py wrote them
  const json e = json::parse(slurp(ex / "station" / "expected.json"));
  CHECK(e["signals"]["n1"] == json::array({0.5, 0.01}));
  CHECK(e["logs"] == json::array({"never said"}));
  // a signal without a tolerance is written as the run gave it, so the next check passes; and with no file yet, one is made
  put(ex / "station" / "expected.json", "{\"signals\": {\"n1\": 0}}\n");
  manifest(ex / "fine",
           "[[check]]\nrun = [\"sh\", \"-c\", \"echo '{\\\"type\\\":\\\"signal\\\",\\\"node\\\":\\\"n1\\\",\\\"v\\\":0.1234567891}'; "
           "echo '{\\\"type\\\":\\\"run.finished\\\",\\\"status\\\":\\\"done\\\"}'\"]\noutput = \"simplicial\"\ngolden = \"expected.json\"\n");
  auto u = cli({"example", "check", (ex / "fine").string(), "--update"});
  INFO(u.stdout_text << u.stderr_text);
  REQUIRE(u.ok());
  CHECK(json::parse(slurp(ex / "fine" / "expected.json")) == json{{"status", "done"}, {"signals", {{"n1", 0.1234567891}}}});
  CHECK(cli({"example", "check", (ex / "fine").string()}).ok());
  fs::remove_all(ex / "fine");
  CHECK(cli({"example", "check", (ex / "json").string(), "--list"}).stdout_text.find("Demo · d") != std::string::npos);
  manifest(ex / "bad", "");
  fs::remove(ex / "bad" / "example.toml");
  put(ex / "bad" / "example.toml", "kind = \"flow\"\n");
  CHECK_THAT(cli({"example", "check", (ex / "bad").string()}).stdout_text, ContainsSubstring("example.toml needs app, name, description"));

  // golden, file and dir stay inside the example: never absolute, never .. (review of #401), and --update writes nothing outside
  manifest(ex / "out-golden", "[[check]]\nrun = [\"sh\", \"-c\", \"echo '{\\\"x\\\": 1}'\"]\noutput = \"json\"\ngolden = \"../../outside.json\"\n");
  manifest(ex / "out-file", "[[check]]\nrun = [\"true\"]\noutput = \"csv\"\nfile = \"/etc/hostname\"\ngolden = \"g.json\"\n");
  manifest(ex / "out-dir", "[[check]]\ndir = \"..\"\nrun = [\"touch\", \"ran-here\"]\noutput = \"exit\"\n");
  for (const char* name : {"out-golden", "out-file", "out-dir"}) {
    INFO(name);
    r = cli({"example", "check", (ex / name).string(), "--update"});
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stdout_text, ContainsSubstring("isn't a path inside the example"));
  }
  CHECK_FALSE(fs::exists(kHome / "golden" / "outside.json"));
  CHECK_FALSE(fs::exists(ex / "ran-here"));
  for (const char* name : {"out-golden", "out-file", "out-dir"}) fs::remove_all(ex / name);

  // an installed package's examples: --package, run in a scratch copy (they are read-only), never --update by id
  const fs::path pkg = package_folder("checked", example_addon("demo"));
  fs::remove_all(pkg / "examples");
  fs::create_directories(pkg / "examples");
  fs::copy(ex / "builds", pkg / "examples" / "demo", fs::copy_options::recursive);
  REQUIRE(cli({"package", "install", "--from", pkg.string()}).ok());
  r = cli({"example", "check", "--package", "checked"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("ok      checked/demo"));
  CHECK_FALSE(fs::exists(kHome / "examples" / "checked" / "demo" / "build"));  // nothing written into it
  CHECK(cli({"example", "check", "checked/demo"}).ok());
  CHECK(cli({"example", "check", "checked/demo", "--update"}).exit_code == 1);
  CHECK(cli({"example", "check", "--package", "nothing-installed"}).exit_code == 2);
  CHECK(cli({"example", "check"}).exit_code == 2);
  REQUIRE(cli({"package", "remove", "checked"}).ok());
  fs::remove_all(kHome / "examples");
}

// The repositories under `root` over smart HTTP (git http-backend) at 127.0.0.1:<port>, since a package's git source is
// never file://; stopped when the last copy of what it returns goes
std::shared_ptr<void> serve_git(const fs::path& root, int port) {
  const fs::path serve = kHome / "git-http.py";
  fs::create_directories(kHome);
  std::ofstream(serve) << "import http.server, os, socketserver, subprocess, sys\n" NO_LOOKUP_SERVER
                          "class H(http.server.BaseHTTPRequestHandler):\n"
                          "    def go(self):\n"
                          "        path, _, query = self.path.partition('?')\n"
                          "        body = self.rfile.read(int(self.headers.get('Content-Length') or 0))\n"
                          "        env = dict(os.environ, GIT_PROJECT_ROOT=sys.argv[1], GIT_HTTP_EXPORT_ALL='1', PATH_INFO=path,\n"
                          "                   QUERY_STRING=query, REQUEST_METHOD=self.command, CONTENT_LENGTH=str(len(body)),\n"
                          "                   CONTENT_TYPE=self.headers.get('Content-Type', ''), REMOTE_ADDR='127.0.0.1',\n"
                          "                   HTTP_CONTENT_ENCODING=self.headers.get('Content-Encoding', ''),\n"
                          "                   GIT_PROTOCOL=self.headers.get('Git-Protocol', ''))\n"
                          "        out = subprocess.run(['git', 'http-backend'], input=body, env=env, capture_output=True).stdout\n"
                          "        head, _, rest = out.partition(b'\\r\\n\\r\\n')\n"
                          "        status, headers = 200, []\n"
                          "        for line in head.decode().split('\\r\\n'):\n"
                          "            k, _, v = line.partition(':')\n"
                          "            if k.lower() == 'status': status = int(v.split()[0])\n"
                          "            elif k: headers.append((k, v.strip()))\n"
                          "        self.send_response(status)\n"
                          "        for k, v in headers: self.send_header(k, v)\n"
                          "        self.send_header('Content-Length', str(len(rest)))\n"
                          "        self.end_headers()\n"
                          "        self.wfile.write(rest)\n"
                          "    do_GET = do_POST = go\n"
                          "    def log_message(self, *a): pass\n"
                          "NoLookupServer(('127.0.0.1', "
                       << port << "), H).serve_forever()\n";
  const int pid = ProcessRunner::run_detached({"python3", serve.string(), root.string()});
  std::shared_ptr<void> server(nullptr, [pid](void*) { ProcessRunner::kill_pid(pid); });
  for (int i = 0; i < 50 && ProcessRunner::run_sync({"curl", "-s", "http://127.0.0.1:" + std::to_string(port) + "/"}).exit_code == 7; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  return server;
}

TEST_CASE("a git source's subdir: that folder of the repository is the add-on; inside it, never ..", "[cli][package-install][examples]") {
  const fs::path repo = kHome / "repos" / "carts";
  fs::remove_all(repo);
  fs::create_directories(repo / "examples" / "pole");
  fs::create_directories(repo / "engine");
  std::ofstream(repo / "examples" / "pole" / "example.toml") << "kind = \"flow\"\napp = \"simplicial\"\nname = \"Pole\"\ndescription = \"d\"\n";
  std::ofstream(repo / "engine" / "solver.cpp") << "// the toolkit beside it\n";
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", repo.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    const auto r = ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20));
    REQUIRE(r.ok());
    return r.stdout_text.substr(0, r.stdout_text.find_last_not_of('\n') + 1);
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  git({"tag", "-a", "v1.0.0", "-m", "v1.0.0"});
  const std::string commit = git({"rev-parse", "HEAD"});
  const std::string url = "https://example.invalid/carts.git";
  // the repository over smart HTTP, since a package's git source is never file://
  const auto server = serve_git(repo.parent_path(), 27412);
  const std::vector<std::pair<std::string, std::string>> local = {
      {"GIT_CONFIG_COUNT", "1"}, {"GIT_CONFIG_KEY_0", "url.http://127.0.0.1:27412/carts/.git.insteadOf"}, {"GIT_CONFIG_VALUE_0", url}};
  const auto addon = [&](const std::string& subdir) {
    return "[[addon]]\nkind = \"example\"\nname = \"pole\"\nsource = { git = \"" + url + "\", tag = \"v1.0.0\", commit = \"" + commit + "\", subdir = \"" +
           subdir + "\" }\n";
  };
  fs::remove_all(kHome / "examples");
  const fs::path pkg = package_folder("subcarts", addon("examples/pole"));
  auto r = cli({"package", "install", "--from", pkg.string()}, {}, local);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const fs::path at = kHome / "examples" / "subcarts" / "pole";
  CHECK(fs::is_regular_file(at / "example.toml"));
  CHECK_FALSE(fs::exists(at / "engine"));  // only that folder
  CHECK(record("subcarts/pole")["source"] == url + "@v1.0.0#examples/pole");
  CHECK(json::parse(cli({"package", "info", "--from", pkg.string(), "--json"}).stdout_text)["addons"][0]["source"]["subdir"] == "examples/pole");
  REQUIRE(cli({"package", "remove", "subcarts"}).ok());
  const auto no_stage = [&] {  // its checkout's stage is gone, its id's / nesting no folder that stays (review of #398)
    std::error_code ec;
    return !fs::exists(kHome / "cache" / "addons", ec) || fs::is_empty(kHome / "cache" / "addons", ec);
  };
  CHECK(no_stage());

  // a subdir that isn't there: nothing installed; one that leaves the repository, or is absolute: not a manifest
  set_version(pkg, "subcarts", "1.0.0", addon("examples/nope"));
  r = cli({"package", "install", "--from", pkg.string()}, {}, local);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("subdir examples/nope isn't a folder in the repository"));
  CHECK(packages_installed().empty());

  // the same version from a folder, pinned to a new commit (review of #404): the new commit installs, never the
  // checkout kept from the one before (which has no examples/nope)
  fs::create_directories(repo / "examples" / "nope");
  std::ofstream(repo / "examples" / "nope" / "example.toml") << "kind = \"flow\"\napp = \"simplicial\"\nname = \"Nope\"\ndescription = \"d\"\n";
  git({"add", "-A"});
  git({"commit", "-q", "-m", "nope"});
  git({"tag", "-a", "v1.0.0-nope", "-m", "nope"});
  set_version(pkg, "subcarts", "1.0.0",
              "[[addon]]\nkind = \"example\"\nname = \"nope\"\nsource = { git = \"" + url + "\", tag = \"v1.0.0-nope\", commit = \"" +
                  git({"rev-parse", "HEAD"}) + "\", subdir = \"examples/nope\" }\n");
  r = cli({"package", "install", "--from", pkg.string()}, {}, local);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::is_regular_file(kHome / "examples" / "subcarts" / "nope" / "example.toml"));
  REQUIRE(cli({"package", "remove", "subcarts"}).ok());
  fs::remove_all(repo / "examples" / "nope");

  for (const std::string bad : {"../x", "/etc", "examples/../../x", "./examples"}) {
    set_version(pkg, "subcarts", "1.0.0", addon(bad));
    CHECK(cli({"package", "info", "--from", pkg.string()}).exit_code == 2);
  }

  // links (review of #404): a subdir that is a link to the repository's top, out of it, or to /tmp, and an example
  // whose file links out: each refused, nothing installed
  int n = 0;
  for (const auto& [subdir, link, target] : std::vector<std::tuple<std::string, std::string, std::string>>{
           {"examples/top", "examples/top", ".."},
           {"examples/out", "examples/out", "../.."},
           {"examples/tmp", "examples/tmp", "/tmp"},
           {"examples/pole", "examples/pole/leak", "/etc/hostname"}}) {
    INFO(subdir << " -> " << target);
    for (const char* l : {"examples/top", "examples/out", "examples/tmp", "examples/pole/leak"}) fs::remove(repo / l);
    fs::create_symlink(target, repo / link);
    git({"add", "-A"});
    git({"commit", "-q", "-m", "link " + std::to_string(++n)});
    const std::string tag = "v1.0." + std::to_string(n);
    git({"tag", "-a", tag, "-m", tag});
    // the same version each time: a kept checkout is a commit's, so each new commit is fetched
    set_version(pkg, "subcarts", "1.0.0",
                "[[addon]]\nkind = \"example\"\nname = \"pole\"\nsource = { git = \"" + url + "\", tag = \"" + tag + "\", commit = \"" +
                    git({"rev-parse", "HEAD"}) + "\", subdir = \"" + subdir + "\" }\n");
    r = cli({"package", "install", "--from", pkg.string()}, {}, local);
    CHECK(r.exit_code == 2);
    CHECK(packages_installed().empty());
    CHECK_FALSE(fs::exists(kHome / "examples" / "subcarts"));
    const bool said = r.stderr_text.find("links outside") != std::string::npos ||
                      r.stderr_text.find("isn't a folder in the repository") != std::string::npos ||
                      r.stderr_text.find("isn't an example") != std::string::npos;
    CHECK(said);
  }
  CHECK(no_stage());
  fs::remove_all(kHome / "examples");
}

TEST_CASE("package update from git: the newest version tag; a failing new version puts the old one back", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("upgit", kKit);
  tag_folder(dir, "v1.0.0");
  const std::string url = "file://" + dir.string();
  REQUIRE(cli({"package", "install", "--from", url + "@v1.0.0"}).ok());
  const std::string old_commit = packages_installed()[0]["commit"];

  // v1.1.0 adds an add-on whose install fails: the update fails and 1.0.0 is back, as it was
  set_version(dir, "upgit", "1.1.0", kKit + "[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  tag_folder(dir, "v1.1.0");
  auto r = cli({"package", "update", "upgit"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("1.0.0 is back"));
  auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["version"] == "1.0.0");
  CHECK(pk[0]["source"] == url + "@v1.0.0");  // its own source, not the kept copy
  CHECK(pk[0]["commit"] == old_commit);
  CHECK(record("kit-a")["owner"] == "upgit");

  // v1.2.0 is fine: it is taken over v1.1.0, and the record names its tag and commit
  set_version(dir, "upgit", "1.2.0", kKit);
  tag_folder(dir, "v1.2.0");
  r = cli({"package", "update"});  // every package
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  pk = packages_installed();
  CHECK(pk[0]["version"] == "1.2.0");
  CHECK(pk[0]["source"] == url + "@v1.2.0");
  CHECK(pk[0]["commit"] != old_commit);
  REQUIRE(cli({"package", "remove", "upgit"}).ok());
  remove_app("demo");
}

TEST_CASE("package update: a .pbpkg doesn't update, and a version another package can't take is refused", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path base = package_folder("upbase", kKit), top = package_folder("uptop", "", "[dependencies]\nupbase = \"^1.0.0\"\n");
  REQUIRE(cli({"package", "install", "--from", base.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", top.string()}).ok());
  set_version(base, "upbase", "2.0.0", kKit);
  auto r = cli({"package", "update", "upbase"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("uptop needs upbase ^1.0.0"));
  CHECK(packages_installed()[1]["version"] == "1.0.0");  // nothing changed
  REQUIRE(cli({"package", "remove", "uptop"}).ok());
  REQUIRE(cli({"package", "remove", "upbase"}).ok());

  const fs::path out = kHome / "out-up";
  fs::remove_all(out);
  const fs::path packed = package_folder("upfile", kKit);
  REQUIRE(cli({"package", "pack", packed.string(), "--to", out.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", (out / "upfile-1.0.0.pbpkg").string()}).ok());
  r = cli({"package", "update", "upfile"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("a .pbpkg doesn't update · for a new file: paperboat package remove upfile, then paperboat package install --from <file>"));
  REQUIRE(cli({"package", "remove", "upfile"}).ok());
  remove_app("demo");
}

// ── package make (pb#255): a package from your own files; each installer says which files it takes ──

TEST_CASE("package make: your files grouped by the kind that takes them, a manifest that installs", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path mine = kHome / "my-work", to = kHome / "made-pkgs";
  fs::remove_all(to);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  std::ofstream(mine / "b.kit") << "two\n";
  std::ofstream(mine / "tiny.runtime.toml") << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                               "[native]\nrequires = \"sh\"\n";
  auto r = cli({"package", "make", "mytools", (mine / "a.kit").string(), (mine / "b.kit").string(), (mine / "tiny.runtime.toml").string(),
                "--to", to.string(), "--license", "MIT"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const fs::path pkg = to / "mytools";
  CHECK(fs::exists(pkg / "demo-kit" / "a.kit"));
  CHECK(fs::exists(pkg / "demo-kit" / "b.kit"));
  CHECK(fs::exists(pkg / "runtimes" / "tiny.runtime.toml"));
  CHECK(fs::exists(mine / "a.kit"));  // copied, never moved
  const auto j = json::parse(cli({"package", "info", "--from", pkg.string(), "--json"}).stdout_text);
  CHECK(j["version"] == "0.1.0");
  CHECK(j["license"] == "MIT");
  REQUIRE(j["addons"].size() == 2);
  CHECK(j["addons"][0]["kind"] == "demo-kit");
  CHECK(j["addons"][0]["name"] == "mytools");
  CHECK(j["addons"][1]["kind"] == "runtime");
  CHECK(j["addons"][1]["name"] == "tinyrt");
  names_no_place(pkg, {to, mine});

  // the manifest's own command, run in the folder; what is recorded is the folder
  r = cli({"package", "install", "--from", "."}, {}, {}, pkg);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  // its real path, as a Mac's TMPDIR, which goes through a link, has it
  CHECK_THAT(slurp(log), ContainsSubstring("kit install mytools --path " + (fs::canonical(pkg) / "demo-kit").string()));
  CHECK(fs::exists(kHome / "runtimes" / "tinyrt"));
  for (const auto& row : json::parse(cli({"package", "list", "--json"}).stdout_text))
    if (row["name"] == "mytools") CHECK(fs::path(row["source"].get<std::string>()).filename() == "mytools");
  REQUIRE(cli({"package", "remove", "mytools"}).ok());
  remove_app("demo");
}

TEST_CASE("package make refuses what no installer takes, a file two take, and a folder that is there", "[cli][package-install]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path mine = kHome / "my-work2", to = kHome / "made-pkgs2";
  fs::remove_all(to);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  std::ofstream(mine / "notes.xyz") << "?\n";
  auto r = cli({"package", "make", "p", (mine / "notes.xyz").string(), "--to", to.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no installed app or runtime makes an app package of notes.xyz"));
  CHECK(cli({"package", "make", "p", "--to", to.string()}).exit_code == 2);  // no files
  CHECK(cli({"package", "make", "p", mine.string(), "--to", to.string()}).exit_code == 2);  // a folder: name the files
  // a second app that takes .kit files too
  fake_app("other", "1.0.0", "other-kit");
  std::ofstream(kHome / "apps" / "other" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  r = cli({"package", "make", "p", (mine / "a.kit").string(), "--to", to.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("both demo-kit and other-kit"));
  remove_app("other");
  REQUIRE(cli({"package", "make", "p", (mine / "a.kit").string(), "--to", to.string()}).ok());
  CHECK(cli({"package", "make", "p", (mine / "a.kit").string(), "--to", to.string()}).exit_code == 2);  // never over one that is there
  remove_app("demo");
}

// ── hub packages (paperboat#259, P7.2): made into a hub, installed for you from it, recorded "from hub X" ──

namespace {
fs::path a_hub(const std::string& dir) {
  const fs::path hub = kHome / dir;
  fs::remove_all(hub);
  fs::create_directories(hub / ".paperboat");
  std::ofstream(hub / ".paperboat" / "hub.toml") << "# the hub's settings\nid = \"h1\"\nname = \"Pump study\"\nauthor = \"Mara\"\n";
  return hub;
}
json status_of(const std::string& name) {
  const json all = json::parse(cli({"package", "status", "--json"}).stdout_text);  // kept: a temporary's ["packages"] would dangle
  for (const auto& p : all["packages"])
    if (p["name"] == name) return p;
  return nullptr;
}
}  // namespace

TEST_CASE("package make --dry-run: each file and what takes it, nothing written", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path mine = kHome / "my-work3", to = kHome / "made-pkgs3";
  fs::remove_all(to);
  fs::remove_all(mine);  // its own, whatever ran before (the order is random)
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  std::ofstream(mine / "flow.csv") << "1,2\n";
  const auto r = cli({"package", "make", "mytools", (mine / "a.kit").string(), (mine / "flow.csv").string(), "--to", to.string(), "--dry-run", "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const json j = json::parse(r.stdout_text);
  REQUIRE(j["files"].size() == 2);
  CHECK(j["files"][0]["kind"] == "demo-kit");
  CHECK(j["files"][0]["label"] == "Demo kits");
  CHECK(j["files"][0]["by"] == "app demo");
  CHECK(j["files"][1]["kind"].is_null());  // nothing takes .csv: said, not refused
  REQUIRE(j["addons"].size() == 1);
  CHECK(j["addons"][0]["kind"] == "demo-kit");
  CHECK(j["addons"][0]["name"] == "mytools");
  CHECK(j["addons"][0]["files"].size() == 1);
  CHECK(j["folder"] == (to / "mytools").string());
  CHECK(j["installed"].is_null());  // no package of that name installed
  CHECK_FALSE(fs::exists(to));  // nothing written
  // a name an installed package has: `installed` is its row, as `package list --json` gives it (so the app can say so)
  REQUIRE(cli({"package", "install", "--from", package_folder("made-taken", kKit).string()}).ok());
  const auto t = cli({"package", "make", "made-taken", (mine / "a.kit").string(), "--to", to.string(), "--dry-run", "--json"});
  INFO(t.stderr_text);
  REQUIRE(t.ok());
  json row;
  for (const auto& p : packages_installed())
    if (p["name"] == "made-taken") row = p;
  CHECK(json::parse(t.stdout_text)["installed"] == row);
  CHECK(row["version"] == "1.0.0");
  REQUIRE(cli({"package", "remove", "made-taken"}).ok());
  // a folder (the Launcher's Choose a folder…): every file in it and under it, by name, the hidden ones left out
  fs::create_directories(mine / "lib");
  fs::create_directories(mine / ".git");
  std::ofstream(mine / "lib" / "b.kit") << "two\n";
  std::ofstream(mine / ".git" / "c.kit") << "hidden\n";
  std::ofstream(mine / ".hidden.kit") << "hidden\n";
  const auto f = cli({"package", "make", "mytools", mine.string(), "--dry-run", "--json"});
  INFO(f.stderr_text);
  REQUIRE(f.ok());
  const json fj = json::parse(f.stdout_text);
  std::vector<std::string> listed;
  for (const auto& x : fj["files"]) listed.push_back(fs::path(x["file"].get<std::string>()).lexically_relative(fs::absolute(mine)).generic_string());
  CHECK(listed == std::vector<std::string>{"a.kit", "flow.csv", "lib/b.kit"});
  CHECK(fj["addons"][0]["files"].size() == 2);
  CHECK(cli({"package", "make", "mytools", mine.string(), "--to", to.string()}).exit_code == 2);  // making names its files
  // no --to: the folder it runs in, said as a plain full path (never `<folder>/./mytools`, as a dry make from Simplicial said), and so is a
  // --to with `.` or `..` in it
  const auto here = cli({"package", "make", "mytools", (mine / "a.kit").string(), "--dry-run", "--json"}, {}, {}, mine);
  INFO(here.stderr_text);
  REQUIRE(here.ok());
  CHECK(json::parse(here.stdout_text)["folder"] == (fs::canonical(mine) / "mytools").string());  // the folder it runs in, as the system gives it (macOS: /private/var/…)
  const auto dots = cli({"package", "make", "mytools", (mine / "a.kit").string(), "--to", (mine / "lib" / ".." / ".").string(), "--dry-run", "--json"});
  REQUIRE(dots.ok());
  CHECK(json::parse(dots.stdout_text)["folder"] == (fs::absolute(mine).lexically_normal() / "mytools").string());
  remove_app("demo");
}

// The runtimes take files too (paperboat#259, P7.3): .jl into a julia-package, .mo into a modelica-library, each
// declared by its runtime.toml's make; nothing in the CLI names them.
TEST_CASE("package make: .jl and .mo go to the runtimes that declare them", "[cli][hub-packages]") {
  const fs::path mine = kHome / "my-work-rt", to = kHome / "made-rt";
  fs::remove_all(to);
  fs::create_directories(mine);
  std::ofstream(mine / "tools.jl") << "twice(x) = 2x\n";
  std::ofstream(mine / "Tank.mo") << "model Tank Real h; equation der(h) = -h; end Tank;\n";
  const auto r = cli({"package", "make", "my-tools", (mine / "tools.jl").string(), (mine / "Tank.mo").string(), "--to", to.string(), "--dry-run", "--json"});
  INFO(r.stderr_text << r.stdout_text);
  REQUIRE(r.ok());
  const json j = json::parse(r.stdout_text);
  CHECK(j["files"][0]["kind"] == "julia-package");
  CHECK(j["files"][0]["by"] == "runtime julia");
  CHECK(j["files"][1]["kind"] == "modelica-library");
  CHECK(j["files"][1]["by"] == "runtime omc");
  for (const auto& x : j["addons"]) CHECK(x["name"] == "MyTools");  // a module its language imports: my-tools is MyTools
  // one part, one capital: mytools is Mytools (the owner, review of #336; the mockup's MyTools only illustrated it)
  const json one = json::parse(cli({"package", "make", "mytools", (mine / "tools.jl").string(), "--to", to.string(), "--dry-run", "--json"}).stdout_text);
  CHECK(one["addons"][0]["name"] == "Mytools");
  REQUIRE(cli({"package", "make", "my-tools", (mine / "tools.jl").string(), (mine / "Tank.mo").string(), "--to", to.string()}).ok());
  CHECK(fs::is_regular_file(to / "my-tools" / "julia-package" / "tools.jl"));
  CHECK(fs::is_regular_file(to / "my-tools" / "modelica-library" / "Tank.mo"));
  CHECK_THAT(slurp(to / "my-tools" / "paperboat-package.toml"), ContainsSubstring("name   = \"MyTools\""));
}

TEST_CASE("package make --hub: into the hub's packages/, and added to its hub.toml [packages]", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path hub = a_hub("hub-make"), mine = kHome / "my-work4";
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  auto r = cli({"package", "make", "mytools", (mine / "a.kit").string(), "--hub", hub.string(), "--license", "MIT"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(hub / "packages" / "mytools" / "demo-kit" / "a.kit"));
  const auto o = cli({"package", "make", "other", (mine / "a.kit").string(), "--hub", hub.string(), "--json"});
  INFO(o.stderr_text);
  REQUIRE(o.ok());
  const json oj = json::parse(o.stdout_text);  // the answer says the version it wrote, so an app needn't assume one
  CHECK(oj["version"] == toml::parse_file((hub / "packages" / "other" / "paperboat-package.toml").string())["package"]["version"].value_or(std::string()));
  CHECK(oj["version"] == "0.1.0");
  CHECK(fs::equivalent(oj["folder"].get<std::string>(), hub / "packages" / "other"));  // macOS: /var is /private/var
  const std::string text = slurp(hub / ".paperboat" / "hub.toml");
  CHECK_THAT(text, ContainsSubstring("# the hub's settings"));  // the rest of the file as it was
  const toml::table t = toml::parse(text);
  CHECK(t["name"].value_or(std::string()) == "Pump study");
  CHECK(t["packages"]["mytools"]["path"].value_or(std::string()) == "packages/mytools");
  CHECK(t["packages"]["other"]["path"].value_or(std::string()) == "packages/other");
  names_no_place(hub / "packages" / "mytools", {hub, mine});
  names_no_place(hub / "packages" / "other", {hub, mine});
  // the hub's check sees them
  const json c = json::parse(cli({"package", "check", hub.string(), "--json"}).stdout_text);
  REQUIRE(c.size() == 2);
  CHECK(c[0]["state"] == "missing");
  // refused: --hub and --to, a folder that isn't a hub, a name the hub has
  CHECK(cli({"package", "make", "x", (mine / "a.kit").string(), "--hub", hub.string(), "--to", mine.string()}).exit_code == 2);
  CHECK(cli({"package", "make", "x", (mine / "a.kit").string(), "--hub", mine.string()}).exit_code == 2);
  std::ofstream(hub / ".paperboat" / "hub.toml", std::ios::app) << "listed = \"^0.1\"\n";  // under [packages], at the end
  r = cli({"package", "make", "listed", (mine / "a.kit").string(), "--hub", hub.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("already has listed"));

  // a hub.toml its [packages] can't be added to as text (inline, or by dotted keys, as a hand edit or another tool may
  // write it): refused before anything is written, the hub.toml as it was and no package folder (review of #335)
  for (const std::string packages : {"packages = { other = \"^0.1\" }\n", "packages.other = \"^0.1\"\n"}) {
    INFO(packages);
    const fs::path odd = a_hub("hub-make-inline");
    const fs::path file = odd / ".paperboat" / "hub.toml";
    std::ofstream(file, std::ios::app) << packages;
    const std::string was = slurp(file);
    r = cli({"package", "make", "mytools", (mine / "a.kit").string(), "--hub", odd.string()});
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("can't add mytools to"));
    CHECK(slurp(file) == was);
    CHECK_FALSE(fs::exists(odd / "packages" / "mytools"));
    CHECK(json::parse(cli({"package", "check", odd.string(), "--json"}).stdout_text).size() == 1);  // still readable: its other
    fs::remove_all(odd);
  }
  remove_app("demo");
}

namespace {
// a second hub on the list, and packages made in a hub and installed from it
fs::path orchard_hub(const std::string& dir, const std::string& asks) {
  const fs::path hub = kHome / dir;
  fs::remove_all(hub);
  fs::create_directories(hub / ".paperboat");
  std::ofstream(hub / ".paperboat" / "hub.toml") << "id = \"h2\"\nname = \"Orchard Sensors\"\n\n[packages]\n"
                                                 << asks << " = \"^0.1\"\n";
  return hub;
}
void from_hub(const fs::path& hub, const fs::path& file, const std::string& name) {
  REQUIRE(cli({"package", "make", name, file.string(), "--hub", hub.string(), "--license", "MIT"}).ok());
  REQUIRE(cli({"package", "install", "--from", (hub / "packages" / name).string(), "--hub", hub.string()}).ok());
}

ProcessResult cli_tty(std::vector<std::string> args, const fs::path& data, const std::string& answer) {
  args.insert(args.begin(), std::string(PAPERBOAT_BIN_DIR) + "/paperboat");
  const int master = ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (master < 0 || ::grantpt(master) != 0 || ::unlockpt(master) != 0) return {1, {}, "could not create test terminal", false};
  const char* slave_name = ::ptsname(master);
  if (!slave_name) {
    ::close(master);
    return {1, {}, "could not name test terminal", false};
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(master);
    return {1, {}, "could not fork test CLI", false};
  }
  if (pid == 0) {
    ::setsid();
    const int slave = ::open(slave_name, O_RDWR);
    if (slave < 0 || ::ioctl(slave, TIOCSCTTY, 0) != 0 || ::dup2(slave, STDIN_FILENO) < 0 || ::dup2(slave, STDOUT_FILENO) < 0 ||
        ::dup2(slave, STDERR_FILENO) < 0)
      _exit(125);
    if (slave > STDERR_FILENO) ::close(slave);
    ::close(master);
    ::setenv("PAPERBOAT_HOME", kHome.c_str(), 1);
    ::setenv("PAPERBOAT_RUNTIME_DIR", (kHome / "run").c_str(), 1);
    ::setenv("XDG_DATA_HOME", (kHome / "xdg").c_str(), 1);
    ::setenv("PAPERBOAT_LAUNCHER_SOCKET", "", 1);
    ::setenv("PAPERBOAT_GITHUB_API", "file:///nowhere", 1);
    ::setenv("PAPERBOAT_TOOL_DIRS", "", 1);
    ::setenv("PAPERBOAT_DATA_DIR", data_dir(data).c_str(), 1);
    for (const auto& [key, value] : web()) ::setenv(key.c_str(), value.c_str(), 1);
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    ::execv(argv[0], argv.data());
    _exit(126);
  }

  std::string output;
  bool sent = false, exited = false;
  int status = 0;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
  while (std::chrono::steady_clock::now() < deadline) {
    pollfd fds{master, POLLIN | POLLHUP, 0};
    ::poll(&fds, 1, 100);
    if (fds.revents & (POLLIN | POLLHUP)) {
      char buffer[2048];
      const ssize_t got = ::read(master, buffer, sizeof buffer);
      if (got > 0) output.append(buffer, static_cast<std::size_t>(got));
      else if (got < 0 && errno != EIO && errno != EINTR) break;
    }
    if (!sent && (output.find("[Y/n]") != std::string::npos || output.find("[y/N]") != std::string::npos)) {
      if (::write(master, answer.data(), answer.size()) != static_cast<ssize_t>(answer.size())) break;
      sent = true;
    }
    const pid_t got = ::waitpid(pid, &status, WNOHANG);
    if (got == pid) {
      exited = true;
      if (!(fds.revents & POLLIN)) break;
    }
  }
  if (!exited) {
    ::kill(pid, SIGTERM);
    ::waitpid(pid, &status, 0);
  }
  ::close(master);
  return {exited && WIFEXITED(status) ? WEXITSTATUS(status) : 1, std::move(output), {}, !exited};
}
}  // namespace

TEST_CASE("package remove: a package the hub made stays in its [packages], and can be made again", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path hub = a_hub("hub-unmake"), mine = kHome / "my-work-unmake";
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  std::ofstream(mine / "b.kit") << "two\n";
  const fs::path file = hub / ".paperboat" / "hub.toml", made = hub / "packages" / "tanks";
  const auto make = [&](std::vector<std::string> more) {
    std::vector<std::string> args = {"package", "make", "tanks", (mine / "a.kit").string(), (mine / "b.kit").string(), "--hub", hub.string(), "--license", "MIT"};
    args.insert(args.end(), more.begin(), more.end());
    return cli(args);
  };
  const auto there = [&] { return json::parse(make({"--dry-run", "--json"}).stdout_text)["there"].get<bool>(); };
  from_hub(hub, mine / "a.kit", "tanks");
  const std::string listed = slurp(file);
  CHECK_THAT(listed, ContainsSubstring("tanks = { path = \"packages/tanks\" }"));
  auto r = cli({"package", "remove", "tanks"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(file) == listed);  // the hub still offers it
  CHECK(fs::exists(made / "demo-kit" / "a.kit"));

  // made again with one file more: what the folder holds is about to be written again; the line stays the one it was
  CHECK_FALSE(there());
  r = make({});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(made / "demo-kit" / "b.kit"));
  CHECK(slurp(file) == listed);

  // something of yours in the folder: it is there already, and nothing is written
  std::ofstream(made / "notes.txt") << "mine\n";
  CHECK(there());
  r = make({});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("is there already"));
  CHECK(slurp(file) == listed);

  // the folder deleted by hand, the line still there: made again
  fs::remove_all(made);
  r = make({});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::exists(made / "demo-kit" / "a.kit"));
  CHECK(slurp(file) == listed);
  remove_app("demo");
}

TEST_CASE("hub remove: the packages only this hub brought go on a yes; what another hub or you asked for stays", "[cli][hub-packages]") {
  const fs::path log = handler_app("demo-kit"), mine = kHome / "my-work-remove";
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  fs::remove_all(mine);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  const fs::path hub = a_hub("hub-take"), other = orchard_hub("hub-orchard", "sharedkit");
  REQUIRE(cli({"hub", "add", other.string()}).ok());
  REQUIRE(cli({"hub", "add", hub.string()}).ok());
  from_hub(hub, mine / "a.kit", "onlykit");
  from_hub(hub, mine / "a.kit", "sharedkit");
  // yours: installed by you, and the hub asks for it
  const fs::path elsewhere = kHome / "made-remove";
  fs::remove_all(elsewhere);
  fs::create_directories(elsewhere);
  REQUIRE(cli({"package", "make", "yourkit", (mine / "a.kit").string(), "--to", elsewhere.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", (elsewhere / "yourkit").string()}).ok());
  std::ofstream(hub / ".paperboat" / "hub.toml", std::ios::app) << "yourkit = \"^0.1\"\n";
  const auto listed = [&] { return cli({"hub", "list"}).stdout_text.find("Pump study") != std::string::npos; };
  REQUIRE(listed());
  CHECK_THAT(cli({"package", "doctor"}).stdout_text, ContainsSubstring("onlykit 0.1.0 came from hub Pump study"));

  auto r = cli({"hub", "remove", hub.string(), "--dry-run", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  json j = json::parse(r.stdout_text);
  CHECK(j["brought"] == json::array({{{"name", "onlykit"}, {"version", "0.1.0"}, {"adds", json::array({"Demo kits"})}}}));
  CHECK(j["stays"] == json::array({{{"name", "sharedkit"}, {"why", "Orchard Sensors asks for it too"}}, {{"name", "yourkit"}, {"why", "you installed it yourself"}}}));
  CHECK(listed());

  // no terminal and no --yes: only the hub leaves the list, and what it brought is said
  r = cli({"hub", "remove", hub.string()});
  REQUIRE(r.ok());
  CHECK_FALSE(listed());
  CHECK_THAT(r.stdout_text, ContainsSubstring("Only Pump study brought onlykit, still installed: paperboat package remove <package>"));
  CHECK(status_of("onlykit").is_object());

  // a no at the terminal keeps everything
  REQUIRE(cli({"hub", "add", hub.string()}).ok());
  auto t = cli_tty({"hub", "remove", hub.string()}, kHome / "no-indexes", "\n");
  INFO(t.stdout_text);
  CHECK(t.exit_code == 1);
  CHECK_THAT(t.stdout_text, ContainsSubstring("onlykit 0.1.0"));
  CHECK_THAT(t.stdout_text, ContainsSubstring("remove this package? [y/N]"));
  CHECK_THAT(t.stdout_text, ContainsSubstring("Pump study stays on the list"));
  CHECK(listed());

  // a yes: the one only it brought goes, through its handler; the others stay
  fs::remove(log);
  t = cli_tty({"hub", "remove", hub.string()}, kHome / "no-indexes", "y\n");
  INFO(t.stdout_text);
  CHECK(t.exit_code == 0);
  CHECK_THAT(t.stdout_text, ContainsSubstring("removed onlykit"));
  CHECK_FALSE(listed());
  CHECK(status_of("onlykit").is_null());
  CHECK(status_of("sharedkit").is_object());
  CHECK(status_of("yourkit").is_object());
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall onlykit"));
  CHECK(slurp(log).find("uninstall sharedkit") == std::string::npos);
  REQUIRE(cli({"package", "remove", "sharedkit"}).ok());
  REQUIRE(cli({"package", "remove", "yourkit"}).ok());
  REQUIRE(cli({"hub", "remove", other.string()}).ok());
  remove_app("demo");
}

TEST_CASE("hub remove --yes: one that can't be removed stays and is named; the hub still leaves the list", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path mine = kHome / "my-work-stuck", hub = a_hub("hub-stuck");
  fs::remove_all(mine);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  REQUIRE(cli({"hub", "add", hub.string()}).ok());
  from_hub(hub, mine / "a.kit", "stuckkit");
  from_hub(hub, mine / "a.kit", "freekit");
  const fs::path bin = kHome / "apps" / "demo" / "bin" / "demo";
  const std::string whole = slurp(bin);
  std::string script = whole;
  script.insert(script.find('\n') + 1, "[ \"$2\" = uninstall ] && [ \"$3\" = stuckkit ] && exit 3\n");
  std::ofstream(bin) << script;
  const auto r = cli({"hub", "remove", hub.string(), "--yes", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  const json j = json::parse(r.stdout_text);
  CHECK(j["removed"]["name"] == "Pump study");
  CHECK(j["removed_packages"] == json::array({"freekit"}));
  REQUIRE(j["failed"].size() == 1);
  CHECK(j["failed"][0]["name"] == "stuckkit");
  CHECK(cli({"hub", "list"}).stdout_text.find("Pump study") == std::string::npos);
  CHECK(status_of("stuckkit").is_object());
  CHECK(status_of("freekit").is_null());
  std::ofstream(bin) << whole;
  REQUIRE(cli({"package", "remove", "stuckkit"}).ok());
  remove_app("demo");
}

namespace {
// The ways a hub's hub.toml is there and can't be read, each with why; `mend` puts the file back with `text`.
struct Unread {
  std::string why;
  std::function<void()> spoil;
};
std::vector<Unread> unread_ways(const fs::path& hub) {
  const fs::path dir = hub / ".paperboat", file = dir / "hub.toml";
  std::vector<Unread> all = {{"the file is empty", [=] { std::ofstream(file, std::ios::trunc) << "\n"; }}};
  if (::getuid() != 0) {  // nothing is closed to root
    all.push_back({"permission is denied", [=] { fs::permissions(file, fs::perms::none); }});
    all.push_back({"permission is denied", [=] { fs::permissions(dir, fs::perms::none); }});
  }
  return all;
}
void mend(const fs::path& hub, const std::string& text) {
  fs::permissions(hub / ".paperboat", fs::perms::owner_all);
  fs::permissions(hub / ".paperboat" / "hub.toml", fs::perms::owner_read | fs::perms::owner_write);
  std::ofstream(hub / ".paperboat" / "hub.toml", std::ios::trunc) << text;
}
}  // namespace

TEST_CASE("hub remove: while another hub's hub.toml can't be read, what this hub brought stays and why is said (#977)", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path mine = kHome / "my-work-unread";
  fs::remove_all(mine);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  // by their real paths, as the commands name them: a Mac's folder for temporary files is reached through a link
  const fs::path hub = fs::canonical(a_hub("hub-take-unread")), other = fs::canonical(orchard_hub("hub-orchard-unread", "sharedkit"));
  REQUIRE(cli({"hub", "add", other.string()}).ok());
  REQUIRE(cli({"hub", "add", hub.string()}).ok());
  from_hub(hub, mine / "a.kit", "sharedkit");
  from_hub(hub, mine / "a.kit", "onlykit");
  const fs::path file = other / ".paperboat" / "hub.toml";
  const std::string text = slurp(file), own = slurp(hub / ".paperboat" / "hub.toml");
  const auto dry = [&] {
    const auto r = cli({"hub", "remove", "h1", "--dry-run", "--json"});
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };
  const json only = json::array({{{"name", "onlykit"}, {"version", "0.1.0"}, {"adds", json::array({"Demo kits"})}}});
  const json shared = json::array({{{"name", "sharedkit"}, {"why", "Orchard Sensors asks for it too"}}});

  auto ways = unread_ways(other);
  ways.push_back({"", [&] { std::ofstream(file, std::ios::trunc) << "id = \"h2\"\n[packages\n"; }});  // no valid TOML: where, and why
  for (const auto& way : ways) {
    INFO(way.why);
    way.spoil();
    const json j = dry();
    mend(other, text);
    CHECK(j["brought"].empty());
    REQUIRE(j["stays"].size() == 2);
    for (const auto& s : j["stays"]) CHECK(s["why"].get<std::string>().starts_with(file.string() + " can't be read: " + way.why));
  }
  // readable again: as ever
  json j = dry();
  CHECK(j["brought"] == only);
  CHECK(j["stays"] == shared);
  // its own hub.toml can't be read: what it brought is known without it
  for (const auto& way : unread_ways(hub)) {
    INFO(way.why);
    way.spoil();
    j = dry();
    mend(hub, own);
    CHECK(j["brought"] == only);
    CHECK(j["stays"] == shared);
  }

  // on a yes too: the hub leaves the list, its packages stay
  unread_ways(other)[0].spoil();
  const auto r = cli({"hub", "remove", "h1", "--yes"});
  mend(other, text);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 0);
  CHECK_THAT(r.stdout_text, ContainsSubstring("onlykit stays: " + file.string() + " can't be read: the file is empty."));
  CHECK(cli({"hub", "list"}).stdout_text.find("Pump study") == std::string::npos);
  CHECK(status_of("onlykit").is_object());
  CHECK(status_of("sharedkit").is_object());
  REQUIRE(cli({"package", "remove", "onlykit"}).ok());
  REQUIRE(cli({"package", "remove", "sharedkit"}).ok());
  REQUIRE(cli({"hub", "remove", other.string()}).ok());
  remove_app("demo");
}

TEST_CASE("package doctor: a hub whose hub.toml can't be read isn't gone, and why is said (#977)", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path mine = kHome / "my-work-doctor", hub = fs::canonical(a_hub("hub-doctor"));  // its real path, as doctor names it
  fs::remove_all(mine);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  from_hub(hub, mine / "a.kit", "hubkit");
  const fs::path file = hub / ".paperboat" / "hub.toml";
  const std::string text = slurp(file);
  for (const auto& way : unread_ways(hub)) {
    INFO(way.why);
    way.spoil();
    const auto r = cli({"package", "doctor", "--json"}), said = cli({"package", "doctor"});
    mend(hub, text);
    const std::string why = file.string() + " can't be read: " + way.why;
    CHECK(r.exit_code == 1);
    const json d = json::parse(r.stdout_text);
    REQUIRE(d["from_hubs"].size() == 1);
    CHECK(d["from_hubs"][0]["gone"] == false);
    CHECK(d["from_hubs"][0].value("problem", "") == why);
    CHECK(std::ranges::count_if(d["problems"], [&](const json& p) { return p["what"] == "hubkit came from hub Pump study: " + why; }) == 1);
    CHECK_THAT(said.stdout_text, ContainsSubstring("✗ hubkit came from hub Pump study: " + why));
    CHECK_THAT(said.stdout_text, !ContainsSubstring("any more"));
    CHECK_THAT(said.stdout_text, !ContainsSubstring("hubkit 0.1.0 came from hub"));  // said once
  }
  const auto r = cli({"package", "doctor"});  // readable again
  CHECK_THAT(r.stdout_text, ContainsSubstring("hubkit 0.1.0 came from hub Pump study"));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("can't be read"));
  REQUIRE(cli({"package", "remove", "hubkit"}).ok());
  remove_app("demo");
}

TEST_CASE("package install --hub: recorded from the hub, kept through an update; a clash and a gone hub said", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path hub = a_hub("hub-install"), mine = kHome / "my-work5";
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  REQUIRE(cli({"package", "make", "hubkit", (mine / "a.kit").string(), "--hub", hub.string()}).ok());
  const fs::path pkg = hub / "packages" / "hubkit";
  CHECK(cli({"package", "install", "--from", pkg.string(), "--hub", mine.string()}).exit_code == 2);  // not a hub
  CHECK(cli({"package", "install", "--from", mine.string(), "--hub", hub.string()}).exit_code == 2);  // not in the hub's packages/
  auto r = cli({"package", "install", "--from", pkg.string() + "/", "--hub", hub.string()});  // "…/hubkit/" is that folder
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  json p = status_of("hubkit");
  REQUIRE(p.is_object());
  CHECK(p["hub"] == json{{"id", "h1"}, {"name", "Pump study"}, {"path", fs::weakly_canonical(hub).string()}});
  CHECK_THAT(cli({"package", "list"}).stdout_text, ContainsSubstring("from hub Pump study"));
  json c = json::parse(cli({"package", "check", hub.string(), "--json"}).stdout_text);
  CHECK(c[0]["state"] == "ok");
  CHECK(c[0]["path"] == fs::weakly_canonical(pkg).string());  // the hub's own says its folder installed too: an app tells it apart (pb#349)

  // a new version in the hub: an update, and still from the hub
  const fs::path manifest = pkg / "paperboat-package.toml";
  std::string m = slurp(manifest);
  m.replace(m.find("\"0.1.0\""), 7, "\"0.2.0\"");
  std::ofstream(manifest) << m;
  c = json::parse(cli({"package", "check", hub.string(), "--json"}).stdout_text);
  CHECK(c[0]["state"] == "old");
  CHECK(c[0]["install"]["update"] == true);
  r = cli({"package", "update", "hubkit"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  p = status_of("hubkit");
  CHECK(p["version"] == "0.2.0");
  CHECK(p["hub"]["id"] == "h1");
  CHECK(p["hub"]["path"] == fs::weakly_canonical(hub).string());  // where the hub is: its Source is said in it (the Launcher)

  // a clash: the hub's hubkit, and yours from elsewhere
  REQUIRE(cli({"package", "remove", "hubkit"}).ok());
  const fs::path elsewhere = kHome / "elsewhere";
  fs::remove_all(elsewhere);
  fs::create_directories(elsewhere);
  REQUIRE(cli({"package", "make", "hubkit", (mine / "a.kit").string(), "--to", elsewhere.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", (elsewhere / "hubkit").string()}).ok());
  c = json::parse(cli({"package", "check", hub.string(), "--json"}).stdout_text);
  CHECK(c[0]["clash"] == true);
  CHECK(c[0]["state"] == "missing");  // yours from elsewhere is not the hub's: the hub's is offered beside it
  CHECK(c[0]["install"]["update"] == false);
  CHECK_FALSE(c[0]["install"].contains("index"));  // the hub's own: its path, no index (pb#349)
  CHECK(c[0]["from"] == (elsewhere / "hubkit").string());
  r = cli({"package", "install", "--from", pkg.string(), "--hub", hub.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("hubkit is installed from " + (elsewhere / "hubkit").string()));
  REQUIRE(cli({"package", "remove", "hubkit"}).ok());

  // the hub's folder gone: doctor says which package came from it
  REQUIRE(cli({"package", "install", "--from", pkg.string(), "--hub", hub.string()}).ok());
  fs::rename(hub, kHome / "hub-install-moved");
  const json d = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  REQUIRE(d["from_hubs"].size() == 1);
  CHECK(d["from_hubs"][0]["name"] == "hubkit");
  CHECK(d["from_hubs"][0]["hub"] == "Pump study");
  CHECK(d["from_hubs"][0]["gone"] == true);
  REQUIRE(cli({"package", "remove", "hubkit"}).ok());
  remove_app("demo");
}

TEST_CASE("package install: only a package made in a hub is recorded from it, whatever hub the command runs in", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path hub = a_hub("hub-record"), mine = kHome / "my-work-record";
  fs::remove_all(mine);
  fs::create_directories(mine);
  std::ofstream(mine / "a.kit") << "one\n";
  std::ofstream(mine / "b.kit") << "two\n";
  REQUIRE(cli({"package", "make", "loosekit", (mine / "a.kit").string(), "--to", mine.string()}).ok());
  REQUIRE(cli({"package", "make", "ownkit", (mine / "b.kit").string(), "--hub", hub.string()}).ok());
  const std::vector<std::pair<std::string, std::string>> in_hub = {{"PAPERBOAT_ACTIVE_HUB", hub.string()}};  // as the Launcher runs a command

  auto r = cli({"package", "install", "--from", (mine / "loosekit").string()}, {}, in_hub);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(status_of("loosekit")["hub"].is_null());
  const fs::path manifest = mine / "loosekit" / "paperboat-package.toml";
  std::string m = slurp(manifest);
  m.replace(m.find("\"0.1.0\""), 7, "\"0.2.0\"");
  std::ofstream(manifest) << m;
  REQUIRE(cli({"package", "update", "loosekit"}, {}, in_hub).ok());
  CHECK(status_of("loosekit")["version"] == "0.2.0");
  CHECK(status_of("loosekit")["hub"].is_null());

  REQUIRE(cli({"package", "install", "--from", (hub / "packages" / "ownkit").string()}, {}, in_hub).ok());
  CHECK(status_of("ownkit")["hub"]["id"] == "h1");
  REQUIRE(cli({"package", "remove", "ownkit"}).ok());
  REQUIRE(cli({"package", "remove", "loosekit"}).ok());
  remove_app("demo");
}

// The site export needs Malachite's code, so its commands.toml adds `hub site` under paperboat's own `hub` word and it runs through the
// app. The commands paperboat has stay its own, whatever an installed Malachite still lists: `hub trust` and `hub untrust` (0.14 to
// 0.16), and every hub command (0.13).
TEST_CASE("an installed app adds a verb under paperboat's own hub word: hub site runs through it, the ones paperboat has stay native", "[cli][hub-cli]") {
  const fs::path data = kHome / "data", app = kHome / "apps" / "malachite";
  fs::remove_all(kHome);
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"malachite\"\nrepo = \"x/malachite\"\nlaunch = \"bin/serve\"\nport = 27221\ncommands = []\n";
  // Malachite 0.14's commands.toml, verbatim (malachite#603 at bde8e74)
  const std::string three =
      "[[command]]\n"
      "id = \"hub.site\"\n"
      "name = \"hub site\"\n"
      "args = \"<hub> <folder> [--check] [--json] [--guides <file>] [--unreleased] [--version <v>] [--site <url>] [--search <url>]\"\n"
      "desc = \"Export a hub (a known one, or any folder) as a site: a folder of pages any static server shows; --check fails on broken links and contents; --guides and --unreleased say where pb: links to other guides go; --version, --unreleased, --site and --search say what a docs build is\"\n"
      "group = \"Hubs\"\n"
      "[[command]]\n"
      "id = \"hub.trust\"\n"
      "name = \"hub trust\"\n"
      "args = \"<hub>\"\n"
      "desc = \"Trust a hub: its own packages install when it opens, without asking\"\n"
      "group = \"Hubs\"\n"
      "[[command]]\n"
      "id = \"hub.untrust\"\n"
      "name = \"hub untrust\"\n"
      "args = \"<hub>\"\n"
      "desc = \"Trust a hub no more: its own packages ask before they install\"\n"
      "group = \"Hubs\"\n";
  const std::string old_ones =
      "[[command]]\nid = \"hub.list\"\nname = \"hub list\"\nalias = [\"hubs\"]\ndesc = \"Malachite's own list\"\ngroup = \"Hubs\"\n"
      "[[command]]\nid = \"hub.show\"\nname = \"hub show\"\nargs = \"<hub>\"\ndesc = \"Malachite's own show\"\ngroup = \"Hubs\"\n";
  const auto install = [&](const std::string& commands) {
    fs::create_directories(app / "bin");
    std::ofstream(kHome / "apps" / "malachite.toml") << "version = \"0.14.0\"\nfrom = \"\"\n";
    std::ofstream(app / "commands.toml") << "cli = \"bin/malachite\"\n"
                                         << commands;
    std::ofstream(app / "bin" / "malachite") << "#!/bin/sh\necho \"malachite got: $*\"\n";
    fs::permissions(app / "bin" / "malachite", fs::perms::owner_all);
  };
  const auto native = [&](const json& help, const std::string& name) {
    int n = 0;
    for (const auto& c : help) {
      if (c["name"] != name) continue;
      ++n;
      CHECK(c["app"].get<std::string>().empty());
    }
    return n;
  };

  // not installed: the words are plain unknown ones, and the group says what it has
  auto r = cli({"hub", "site", "docs", "out"}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no command 'hub site docs'"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("hub has list, show, new"));

  for (const std::string& commands : {three, old_ones + three}) {  // 0.14's three, and 0.13's, which lists the others as well
    install(commands);
    r = cli({"hub", "site", "docs", "out", "--check"}, data);
    INFO(r.stderr_text);
    CHECK(r.ok());
    CHECK(r.stdout_text == "malachite got: hub site docs out --check\n");  // every word as typed
    for (const std::string verb : {"trust", "untrust"}) {
      r = cli({"hub", verb, "docs"}, data);
      CHECK(r.exit_code == 2);
      CHECK_THAT(r.stdout_text, !ContainsSubstring("malachite got"));
      CHECK_THAT(r.stderr_text, ContainsSubstring("no hub 'docs'"));
    }
    r = cli({"hub", "list", "--json"}, data);  // paperboat's own: no hubs here, a list
    REQUIRE(r.ok());
    CHECK(json::parse(r.stdout_text).is_array());
    CHECK_THAT(r.stdout_text, !ContainsSubstring("malachite got"));
    r = cli({"hubs", "--json"}, data);
    CHECK_THAT(r.stdout_text, !ContainsSubstring("malachite got"));
    CHECK_THAT(cli({"hub", "show", "nothing"}, data).stdout_text, !ContainsSubstring("malachite got"));

    const json help = json::parse(cli({"help", "--json"}, data).stdout_text);
    CHECK(native(help, "hub list") == 1);  // not listed twice: one id, one row in the palette
    CHECK(native(help, "hub show") == 1);
    CHECK(native(help, "hub trust") == 1);
    CHECK(native(help, "hub untrust") == 1);
    std::set<std::string> ids;
    for (const auto& c : help) CHECK(ids.insert(c["id"].get<std::string>()).second);
    const auto row = std::ranges::find_if(help, [&](const json& c) { return c["name"] == "hub site"; });
    REQUIRE(row != help.end());
    CHECK((*row)["app"] == "malachite");
    CHECK((*row)["group"] == "Hubs");
    r = cli({"hub"}, data);  // the group lists what it has: paperboat's and the app's
    CHECK_THAT(r.stdout_text, ContainsSubstring("hub list"));
    CHECK_THAT(r.stdout_text, ContainsSubstring("hub site <hub> <folder>"));
    CHECK_THAT(r.stdout_text, ContainsSubstring("hub untrust <hub>"));
  }
  fs::remove_all(kHome);
}

// 0.12 wrote [packages] inherit_user into a hub's settings. Nothing reads it now: the hub is one like any other.
TEST_CASE("a hub.toml that still has inherit_user: the packages are the user's, and the key is no package", "[cli][hub-packages]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path hub = a_hub("hub-old-setting"), work = kHome / "work-old-setting";
  fs::remove_all(work);
  fs::create_directories(work);
  std::ofstream(work / "u.kit") << "user\n";
  std::ofstream(work / "h.kit") << "hub\n";
  std::ofstream(hub / ".paperboat" / "hub.toml", std::ios::app) << "\n[packages]\ninherit_user = false\n";

  REQUIRE(cli({"package", "make", "userpkg", (work / "u.kit").string(), "--to", work.string()}).ok());
  REQUIRE(cli({"package", "install", "--from", (work / "userpkg").string()}).ok());
  REQUIRE(cli({"package", "make", "ownpkg", (work / "h.kit").string(), "--hub", hub.string()}).ok());
  const json check = json::parse(cli({"package", "check", hub.string(), "--json"}).stdout_text);
  REQUIRE(check.size() == 1);
  CHECK(check[0]["name"] == "ownpkg");
  const auto r = cli({"package", "install", "--from", (hub / "packages" / "ownpkg").string(), "--hub", hub.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());

  // one record, the user's: the hub's page shows it, with what the hub brought marked as from it
  const json shown = json::parse(cli({"package", "status", "--hub", hub.string(), "--json"}).stdout_text);
  CHECK_FALSE(shown.contains("inheritUser"));
  CHECK(shown["hub"]["id"] == "h1");
  CHECK(shown["packages"] == json::parse(cli({"package", "status", "--json"}).stdout_text)["packages"]);
  CHECK(status_of("userpkg")["hub"].is_null());
  CHECK(status_of("ownpkg")["hub"]["id"] == "h1");
  CHECK_FALSE(fs::exists(kHome / "hubs" / "h1" / "packages"));
  REQUIRE(cli({"package", "remove", "ownpkg"}).ok());
  REQUIRE(cli({"package", "remove", "userpkg"}).ok());
  remove_app("demo");
}

// ── the hub verbs keep the safeguards Malachite's hub commands have: writes whole or not at all, a move that can't lose the hub, a
// history that holds the same lock and refuses what Malachite's refuses, a value that is written as typed ──

namespace {

// A clean slate for the hub files of $PAPERBOAT_HOME (the list of hubs, trust, each hub's history), before and after a test.
struct HubSlate {
  HubSlate() { wipe(); }
  ~HubSlate() { wipe(); }
  static void wipe() {
    std::error_code ec;
    fs::remove(kHome / "hubs.toml", ec);
    fs::remove(kHome / "trusted-hubs.json", ec);
    fs::remove(kHome / "hub-names.json", ec);
    fs::remove_all(kHome / "hubs", ec);
  }
};

struct HubFx {
  fs::path base, dir;
  std::string id, name;
};

HubFx make_hub(const std::string& tag, const std::string& name = "Furuta Lab", const std::vector<std::pair<std::string, std::string>>& env = {}) {
  HubFx h;
  h.base = kHome / ("hub-safe-" + tag);
  std::error_code ec;
  fs::permissions(h.base, fs::perms::owner_all, ec);
  fs::remove_all(h.base, ec);
  fs::create_directories(h.base);
  h.dir = h.base / "lab";
  h.name = name;
  const auto made = cli({"hub", "new", name, "--in", h.dir.string(), "--json"}, {}, env);
  INFO(made.stderr_text);
  REQUIRE(made.ok());
  h.id = json::parse(made.stdout_text)["id"].get<std::string>();
  return h;
}

// Git on the hub's history folder as Malachite's History keeps it: how a test makes the versions an app's server would.
ProcessResult hub_git(const HubFx& h, const std::vector<std::string>& args, const std::string& index = "") {
  std::vector<std::string> cmd = {"git", "-c", "commit.gpgsign=false"};
  cmd.insert(cmd.end(), args.begin(), args.end());
  std::vector<std::pair<std::string, std::string>> env = {{"GIT_DIR", (kHome / "hubs" / h.id / "git").string()}, {"GIT_WORK_TREE", h.dir.string()}, {"GIT_AUTHOR_NAME", "Ada"}, {"GIT_AUTHOR_EMAIL", "ada@lab"}, {"GIT_COMMITTER_NAME", "Ada"}, {"GIT_COMMITTER_EMAIL", "ada@lab"}, {"LC_ALL", "C"}};
  if (!index.empty()) env.emplace_back("GIT_INDEX_FILE", index);
  return ProcessRunner::run_sync(cmd, h.dir, env, std::chrono::seconds(30));
}
std::string trimmed(std::string s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  return s;
}
// `script` in sh with the history's Git environment (a pipe into mktree, say); its trimmed output.
std::string hub_git_sh(const HubFx& h, const std::string& script) {
  const auto r = ProcessRunner::run_sync({"sh", "-c", script}, h.dir,
                                         {{"GIT_DIR", (kHome / "hubs" / h.id / "git").string()}, {"GIT_WORK_TREE", h.dir.string()}, {"GIT_AUTHOR_NAME", "Ada"}, {"GIT_AUTHOR_EMAIL", "ada@lab"}, {"GIT_COMMITTER_NAME", "Ada"}, {"GIT_COMMITTER_EMAIL", "ada@lab"}, {"LC_ALL", "C"}},
                                         std::chrono::seconds(30));
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  return trimmed(r.stdout_text);
}
// What is in the hub now becomes a version, as an app's server saves it; returns its id.
std::string save_version(const HubFx& h, const std::string& what) {
  REQUIRE(cli({"hub", "history", h.id}).ok());  // opens the history: its Git folder, and what it leaves out
  REQUIRE(hub_git(h, {"add", "-A"}).ok());
  const auto c = hub_git(h, {"commit", "-q", "-m", what});
  INFO(c.stdout_text << c.stderr_text);
  REQUIRE(c.ok());
  return trimmed(hub_git(h, {"rev-parse", "--short=12", "HEAD"}).stdout_text);
}
json versions_of(const HubFx& h, const std::string& rel = "") {
  std::vector<std::string> args = {"hub", "history", h.id};
  if (!rel.empty()) args.push_back(rel);
  args.push_back("--json");
  const auto r = cli(args);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  return json::parse(r.stdout_text);
}
void put(const fs::path& file, const std::string& text) {
  fs::create_directories(file.parent_path());
  std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}
mode_t mode_of(const fs::path& file) {
  struct stat st{};
  REQUIRE(::lstat(file.c_str(), &st) == 0);
  return st.st_mode & 07777;
}
json trusted_hubs() {
  std::ifstream in(kHome / "trusted-hubs.json");
  if (!in) return json::array();
  return json::parse(in)["hubs"];
}

}  // namespace

TEST_CASE("hub new --in: the folder given is the hub, never a home folder or a disk's root", "[cli][hub-cli]") {
  const fs::path home = kHome / "a-person";
  fs::remove_all(home);
  fs::create_directories(home);
  const std::vector<std::pair<std::string, std::string>> env = {{"HOME", home.string()}, {"USERPROFILE", home.string()}};
  auto r = cli({"hub", "new", "Lab", "--in", home.string() + "/"}, {}, env);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("is your home folder, which is never a hub itself"));
  CHECK_FALSE(fs::exists(home / ".paperboat"));
  r = cli({"hub", "new", "Lab", "--in", home.root_path().string()}, {}, env);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("is a disk's root, which is never a hub itself"));
  fs::remove_all(home);
}

TEST_CASE("hub new --in: what the folder's apps had in their own trash is in the hub's, there to put back", "[cli][hub-cli][hub-old-trash]") {
  const HubSlate slate;
  const fs::path base = kHome / "hub-old-trash", dir = base / "lab", to = dir / ".paperboat" / "trash";
  std::error_code ec;
  fs::remove_all(base, ec);
  const auto text_of = [](const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  // thrown away in an app, as its server does it in a plain folder; where the entry is
  const auto gone = [&](const std::string& app, const std::string& path, const std::string& text) {
    put(dir / path, text);
    const fs::path own = dir / app / "trash";
    return own / trash::Folder(dir, own, "Ada").put(path)["id"].get<std::string>();
  };
  const auto make = [&](std::vector<std::string> more = {}) {
    std::vector<std::string> args = {"hub", "new", "Furuta Lab", "--in", dir.string()};
    args.insert(args.end(), more.begin(), more.end());
    return cli(args);
  };
  const std::string warned = "couldn't be moved there: ";

  SECTION("of all three apps, each back where it was") {
    gone(".simplicial", "models/arm.sls", "arm");
    gone(".articula", "bodies/Arm.mo", "body");
    gone(".julix", "runs/step.csv", "1,2");
    gone(".julix", "trashed.json", "{}");  // kept a folder down in its entry
    const auto r = make();
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    CHECK(r.stderr_text.empty());
    trash::Folder hub(dir, to, "Ada");
    REQUIRE(hub.list().size() == 4);
    for (const auto& t : hub.list()) CHECK(hub.restore(t["id"])["path"] == t["path"]);
    CHECK(text_of(dir / "models/arm.sls") == "arm");
    CHECK(text_of(dir / "bodies/Arm.mo") == "body");
    CHECK(text_of(dir / "runs/step.csv") == "1,2");
    CHECK(text_of(dir / "trashed.json") == "{}");
    for (const char* app : {".simplicial", ".articula", ".julix"}) CHECK(fs::is_empty(dir / app / "trash"));
  }

  SECTION("an entry whose id another one has: both are there") {
    const std::string id = "2026-09-01T10-00-00-000Z-0a1b2c";
    // the hub's own trash is there already: a hub once, whose hub.toml is gone
    for (const char* app : {".paperboat", ".simplicial", ".articula", ".julix"}) {
      put(dir / app / "trash" / id / "notes" / "a.md", app);
      put(dir / app / "trash" / id / "trashed.json", R"({"path":"notes/a.md","kind":"file","time":"2026-09-01T10:00:00.000Z","actor":"Ada","seq":1})");
    }
    REQUIRE(make().ok());
    const trash::Folder hub(dir, to, "Ada");
    REQUIRE(hub.list().size() == 4);
    std::set<std::string> held;
    for (const auto& t : hub.list()) held.insert(text_of(hub.held(t["id"])));
    CHECK(held == std::set<std::string>{".paperboat", ".simplicial", ".articula", ".julix"});
    CHECK(text_of(to / id / "notes" / "a.md") == ".paperboat");  // the one that was there keeps its id
  }

  SECTION("what can't be moved stays and is named, all in one warning") {
    if (::geteuid() == 0) SKIP("root moves any folder");
    const fs::path a = gone(".simplicial", "a.sls", "a"), b = gone(".julix", "b.jl", "b");
    gone(".articula", "c.mo", "c");
    for (const auto& p : {a, b}) fs::permissions(p, fs::perms::owner_read | fs::perms::owner_exec);
    const auto r = make({"--json"});
    for (const auto& p : {a, b}) fs::permissions(p, fs::perms::owner_all);
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    const std::string why = "permission is denied", left_a = a.lexically_relative(dir).string(), left_b = b.lexically_relative(dir).string();
    CHECK(r.stderr_text.ends_with(warned + left_a + " (" + why + "), " + left_b + " (" + why + ")\n"));
    CHECK(std::ranges::count(r.stderr_text, '\n') == 1);
    CHECK(json::parse(r.stdout_text)["trashLeft"] == json::array({{{"path", left_a}, {"why", why}}, {{"path", left_b}, {"why", why}}}));
    CHECK(text_of(a / "a.sls") == "a");
    CHECK(text_of(b / "b.jl") == "b");
    CHECK(trash::Folder(dir, to, "Ada").list().size() == 1);
  }

  SECTION("never through a link, nor what is no entry") {
    const fs::path a = gone(".simplicial", "a.sls", "a"), out = base / "elsewhere";
    put(out / "trash" / "2026-09-01T10-00-00-000Z-0a1b2c" / "mine.md", "mine");
    fs::create_directory_symlink(out, dir / ".julix");                                     // an app's folder that is a link
    fs::create_directory_symlink(out / "trash", dir / ".simplicial" / "trash" / "linked");  // an entry that is one
    put(dir / ".simplicial" / "trash" / "notes.txt", "a file");
    fs::create_directories(dir / ".paperboat");
    fs::create_directory_symlink(out, to);  // and the hub's trash
    const auto r = make();
    REQUIRE(r.ok());
    CHECK(r.stderr_text.ends_with(warned + ".simplicial/trash (.paperboat/trash isn't a folder of the hub's own)\n"));
    CHECK(text_of(a / "a.sls") == "a");
    fs::remove(to);
    fs::remove(dir / ".paperboat" / "hub.toml");
    REQUIRE(make().stderr_text.empty());
    CHECK(trash::Folder(dir, to, "Ada").list().size() == 1);
    CHECK(fs::is_symlink(dir / ".simplicial" / "trash" / "linked"));
    CHECK(text_of(dir / ".simplicial" / "trash" / "notes.txt") == "a file");
    CHECK(text_of(out / "trash" / "2026-09-01T10-00-00-000Z-0a1b2c" / "mine.md") == "mine");
  }
  fs::remove_all(base, ec);
}

TEST_CASE("hub history and restore: versions read, and a file or the hub put back, as Malachite's History does", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("history");
  put(h.dir / "notes" / "intro.md", "# Intro\n");
  put(h.dir / "private.md", "mine\n");
  put(h.dir / "run.sh", "echo 1\n");
  fs::permissions(h.dir / "private.md", fs::perms::owner_read | fs::perms::owner_write);
  fs::permissions(h.dir / "run.sh", fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read | fs::perms::others_read);
  const std::string v1 = save_version(h, "First");

  put(h.dir / "notes" / "intro.md", "# Intro, edited\n");
  put(h.dir / "private.md", "mine, edited\n");
  fs::permissions(h.dir / "run.sh", fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec);
  put(h.dir / "extra.md", "added later\n");
  const std::string v2 = save_version(h, "Second");

  // the whole hub's versions, newest first; one file's, in its own words
  const json all = versions_of(h);
  REQUIRE(all.size() == 2);
  CHECK(all[0]["id"] == v2);
  CHECK(all[0]["what"] == "Second");
  CHECK(all[1]["id"] == v1);
  CHECK_FALSE(all[0]["time"].get<std::string>().empty());
  const json one = versions_of(h, "notes/intro.md");
  REQUIRE(one.size() == 2);
  CHECK(one[0]["what"] == "Edited");
  CHECK(one[1]["what"] == "Added");
  CHECK(versions_of(h, "extra.md").size() == 1);
  CHECK(cli({"hub", "history", h.id}).stdout_text.find(v2) != std::string::npos);  // the table too

  // a file back as it was; what was added since stays; the version before is kept
  const auto back = cli({"hub", "restore", h.id, v1, "notes/intro.md", "--json"});
  INFO(back.stderr_text);
  REQUIRE(back.ok());
  const json said = json::parse(back.stdout_text);
  CHECK(said["restored"] == "notes/intro.md");
  CHECK(said["from"] == v1);
  CHECK_FALSE(said["version"].get<std::string>().empty());
  CHECK(slurp(h.dir / "notes" / "intro.md") == "# Intro\n");
  CHECK(slurp(h.dir / "private.md") == "mine, edited\n");
  const json after_file = versions_of(h);
  REQUIRE(after_file.size() == 3);
  CHECK_THAT(after_file[0]["what"].get<std::string>(), StartsWith("Restored notes/intro.md from "));

  // the whole hub: a file's mode stays (0600 stays), a version's own runnable bit comes back (the file isn't runnable any more); a file
  // that isn't in the version is left where it is
  const auto whole = cli({"hub", "restore", h.id, v1});
  INFO(whole.stderr_text);
  REQUIRE(whole.ok());
  CHECK(slurp(h.dir / "private.md") == "mine\n");
  CHECK(mode_of(h.dir / "private.md") == 0600);
  CHECK((mode_of(h.dir / "run.sh") & 0111) == 0);
  CHECK(slurp(h.dir / "extra.md") == "added later\n");
  CHECK_THAT(versions_of(h)[0]["what"].get<std::string>(), StartsWith("Restored the hub from "));

  // what a restore is asked cannot be done: nothing is written, no version is made
  const std::size_t count = versions_of(h).size();
  CHECK(cli({"hub", "restore", h.id, "abcdef1"}).exit_code == 2);                      // no such version
  CHECK(cli({"hub", "restore", h.id, "not-a-version"}).exit_code == 2);
  CHECK(cli({"hub", "restore", h.id, v1, "../outside.md"}).exit_code == 2);            // outside the hub
  CHECK(cli({"hub", "restore", h.id, v1, "nowhere/at-all.md"}).exit_code != 0);        // not in that version
  const auto own = cli({"hub", "restore", h.id, v1, ".paperboat/hub.toml"});          // the hub's own: its id and settings
  CHECK(own.exit_code == 2);
  CHECK_THAT(own.stderr_text, ContainsSubstring("hub's own"));
  CHECK(cli({"hub", "restore", h.id, v1, ".paperboat"}).exit_code == 2);
  fs::create_symlink(h.base, h.dir / "way-out");                                       // a link that leaves the hub
  const auto out = cli({"hub", "restore", h.id, v1, "way-out/x.md"});
  CHECK(out.exit_code == 2);
  CHECK_THAT(out.stderr_text, ContainsSubstring("outside the hub"));
  fs::remove(h.dir / "way-out");
  CHECK(versions_of(h).size() == count);
  CHECK_FALSE(fs::exists(h.base / "outside.md"));
  // and nothing of its own is left behind: no lock, no temporary index
  CHECK_FALSE(fs::exists(kHome / "hubs" / h.id / "git.lock"));
  for (const auto& e : fs::directory_iterator(kHome / "hubs" / h.id / "git")) CHECK(e.path().filename().string().find("restore-") != 0);
}

// The notes of tests/data/sealed were sealed by Malachite itself: one with line feeds, one whose text has CR LF, one without a last
// line break. What came back over them proves their hashes are worked out as Malachite does it.
TEST_CASE("hub restore: a sealed note stays as it is; only the text that was sealed comes back", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("sealed");
  const fs::path fixtures = fs::path(PAPERBOAT_SOURCE_DIR) / "tests" / "data" / "sealed";
  const std::vector<std::string> notes = {"encoder.md", "gains.md", "motor.md"};
  const auto sealed_as = [&](const std::string& n) { return slurp(fixtures / n); };
  for (const auto& n : notes) put(h.dir / n, "a draft of " + n + "\n");
  put(h.dir / "plan.md", "plan\n");
  const std::string drafts = save_version(h, "Drafts");
  for (const auto& n : notes) put(h.dir / n, sealed_as(n));
  const std::string sealed = save_version(h, "Sealed");
  put(h.dir / "gains.md", sealed_as("gains.md") + "added to a sealed note\n");
  const std::string tampered = save_version(h, "Another program");

  // another program writes over the sealed notes, one with a byte order mark and CR LF in its front matter
  for (const auto& n : notes) put(h.dir / n, sealed_as(n) + "more\n");
  std::string windows = "\xEF\xBB\xBF" + sealed_as("motor.md");
  for (std::size_t at = 0; (at = windows.find('\n', at)) != std::string::npos; at += 2) windows.insert(at, "\r");
  put(h.dir / "motor.md", windows);
  put(h.dir / "plan.md", "plan, edited\n");
  const auto written = [&] { return std::vector<std::string>{slurp(h.dir / "encoder.md"), slurp(h.dir / "gains.md"), slurp(h.dir / "motor.md")}; };
  const auto before = written();

  // the drafts' version: every sealed note stays and is named, the rest comes back
  auto r = cli({"hub", "restore", h.id, drafts, "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["stays"] == json(notes));
  CHECK_FALSE(json::parse(r.stdout_text)["version"].get<std::string>().empty());
  CHECK(slurp(h.dir / "plan.md") == "plan\n");
  CHECK(written() == before);

  // one of them asked for: refused, and nothing is written or made a version of
  put(h.dir / "plan.md", "plan, again\n");
  const std::size_t count = versions_of(h).size();
  r = cli({"hub", "restore", h.id, drafts, "gains.md"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("gains.md is sealed: it stays as it is"));
  CHECK(written() == before);
  CHECK(versions_of(h).size() == count);
  // and where nothing else differs, nothing is restored and no version is made
  put(h.dir / "plan.md", "plan\n");
  r = cli({"hub", "restore", h.id, drafts});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("nothing restored from " + drafts) && ContainsSubstring("motor.md is sealed: it stays as it is"));
  CHECK(written() == before);
  CHECK(versions_of(h).size() == count);

  // a version whose text isn't the one its hash is of doesn't come back either
  r = cli({"hub", "restore", h.id, tampered, "gains.md"});
  CHECK(r.exit_code == 2);
  CHECK(written() == before);

  // the text that was sealed comes back over what was made of it
  r = cli({"hub", "restore", h.id, sealed, "gains.md"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(h.dir / "gains.md") == sealed_as("gains.md"));
  r = cli({"hub", "restore", h.id, sealed, "--json"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["stays"].empty());
  for (const auto& n : notes) CHECK(slurp(h.dir / n) == sealed_as(n));
}

// A hub whose folder is gone was listed under its folder's name, and `hub move "Pendulum course" <folder>` found no hub
TEST_CASE("a hub whose folder is gone keeps its own name, and is found by it or by its folder's", "[cli][hub-cli]") {
  const HubSlate slate;
  const HubFx h = make_hub("named");
  const auto listed = [] { return json::parse(cli({"hub", "list", "--json"}).stdout_text); };
  // the name it has now is the one kept, whoever gave it: here its own settings, as another computer writes them
  const fs::path toml = h.dir / ".paperboat" / "hub.toml";
  std::string text = slurp(toml);
  text.replace(text.find("Furuta Lab"), 10, "Pendulum course");
  std::ofstream(toml) << text;
  REQUIRE(listed()[0]["name"] == "Pendulum course");
  CHECK(slurp(kHome / "hubs.toml").find("Pendulum course") == std::string::npos);  // the list the apps write too is as it was

  const fs::path away = h.base / "elsewhere";
  fs::rename(h.dir, away);
  const json gone = listed();
  REQUIRE(gone.size() == 1);
  CHECK(gone[0]["name"] == "Pendulum course");
  CHECK(gone[0]["missing"] == true);
  for (const char* word : {"Pendulum course", "lab"}) {
    const auto r = cli({"hub", "show", word});
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("can't find Pendulum course's folder"));
    CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat hub move 'Pendulum course' <folder>"));
  }
  const auto moved = cli({"hub", "move", "Pendulum course", away.string()});
  INFO(moved.stderr_text);
  REQUIRE(moved.ok());
  CHECK(cli({"hub", "show", "Pendulum course"}).ok());

  // renamed here, then gone before anything read it again
  REQUIRE(cli({"hub", "rename", "Pendulum course", "Furuta Lab"}).ok());
  fs::rename(away, h.dir);
  CHECK(listed()[0]["name"] == "Furuta Lab");
  REQUIRE(cli({"hub", "remove", "Furuta Lab"}).ok());
  CHECK(listed().empty());
  CHECK(slurp(kHome / "hub-names.json").find("Furuta Lab") == std::string::npos);
}

TEST_CASE("hub history and restore: a path is a name, never a pattern", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("literal");
  put(h.dir / "*.md", "star 1\n");
  put(h.dir / "a1.md", "a 1\n");
  put(h.dir / "b.md", "b 1\n");
  const std::string v1 = save_version(h, "One");
  put(h.dir / "a1.md", "a 2\n");
  put(h.dir / "b.md", "b 2\n");
  const std::string v2 = save_version(h, "Two");
  put(h.dir / "*.md", "star 3\n");
  const std::string v3 = save_version(h, "Three");
  (void)v2;

  // only the file called *.md: the two versions that held it, not those of a1.md and b.md that a pattern would take in
  const json star = versions_of(h, "*.md");
  REQUIRE(star.size() == 2);
  CHECK(star[0]["id"] == v3);
  CHECK(star[1]["id"] == v1);
  CHECK(versions_of(h, "a?.md").empty());
  CHECK(versions_of(h, ":(glob)**/*.md").empty());

  const auto back = cli({"hub", "restore", h.id, v1, "*.md"});
  INFO(back.stderr_text);
  REQUIRE(back.ok());
  CHECK(slurp(h.dir / "*.md") == "star 1\n");
  CHECK(slurp(h.dir / "a1.md") == "a 2\n");  // not touched: a pattern would have put it back too
  CHECK(slurp(h.dir / "b.md") == "b 2\n");
}

TEST_CASE("hub restore refuses a version that writes a link or a path that isn't safe", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("refuse");
  put(h.dir / "notes.md", "one\n");
  save_version(h, "One");
  put(h.dir / "notes.md", "two\n");
  save_version(h, "Two");
  const std::size_t count = versions_of(h).size();
  const std::string blob = hub_git_sh(h, "printf 'x' | git hash-object -w --stdin");
  struct Crafted {
    const char* what;
    const char* script;
  };
  // each a version made by hand, as another machine's bundle could bring one
  const Crafted crafted[] = {
      {"a link in .paperboat/", "T=$(printf '120000 blob %s\\ttrash\\n' $B | git mktree); R=$(printf '040000 tree %s\\t.paperboat\\n' $T | git mktree); git commit-tree $R -p HEAD -m x"},
      {"a part that is ..", "T=$(printf '100644 blob %s\\t..\\n' $B | git mktree); R=$(printf '040000 tree %s\\tsub\\n' $T | git mktree); git commit-tree $R -p HEAD -m x"},
      {"a part macOS reads as ..", "T=$(printf '100644 blob %s\\t.\\342\\200\\214.\\n' $B | git mktree); R=$(printf '040000 tree %s\\tsub\\n' $T | git mktree); git commit-tree $R -p HEAD -m x"},
      {"a .git of its own", "T=$(printf '100644 blob %s\\tconfig\\n' $B | git mktree); R=$(printf '040000 tree %s\\t.git\\n' $T | git mktree); git commit-tree $R -p HEAD -m x"},
  };
  for (const auto& c : crafted) {
    INFO(c.what);
    const std::string id = hub_git_sh(h, "B=" + blob + "; " + c.script + " | cut -c1-12");
    const auto r = cli({"hub", "restore", h.id, id});
    INFO(r.stderr_text);
    CHECK(r.exit_code != 0);
    CHECK_THAT(r.stderr_text, ContainsSubstring("can't safely be written"));
    CHECK(slurp(h.dir / "notes.md") == "two\n");
    CHECK_FALSE(fs::exists(h.dir / ".paperboat" / "trash"));
    CHECK(versions_of(h).size() == count);  // not even the version before: nothing was begun
    CHECK_FALSE(fs::exists(h.base / "sub"));
    CHECK_FALSE(fs::exists(h.dir / ".git"));
  }
}

namespace {

// Each setting of a repository that names a program: how a repository gets it ($MARK is the program, which only makes the file
// $OUT/ran; $F the repository's own file), and the plain git that shows it is live. `init` in place of a plain `git init` and commit.
struct RepoSetting {
  const char *name, *init, *give, *shows;
};
const RepoSetting kRepoSettings[] = {
    {"a file system monitor", "", "git config core.fsmonitor \"$MARK\"", "git status"},
    {"hooks", "",
     "mkdir -p \"$OUT/hooks\"; for h in pre-commit prepare-commit-msg commit-msg post-commit post-index-change reference-transaction pre-auto-gc post-checkout post-merge; do cp \"$MARK\" .git/hooks/$h; cp \"$MARK\" \"$OUT/hooks/$h\"; done; git config core.hooksPath \"$OUT/hooks\"",
     "git commit -q --allow-empty -m two"},
    {"a clean filter", "", "git config filter.x.clean \"$MARK\"; echo '*.md filter=x' > .gitattributes", "echo more >> $F; git add -A || true"},
    {"a smudge filter", "", "git config filter.x.smudge \"$MARK\"; echo '*.md filter=x' > .gitattributes", "rm $F; git checkout -q -- $F"},
    {"a process filter", "", "git config filter.x.process \"$MARK\"; echo '*.md filter=x' > .gitattributes", "echo more >> $F; git add -A || true"},
    {"a text conversion", "", "git config diff.x.textconv \"$MARK\"; echo '*.md diff=x' > .gitattributes", "echo more >> $F; git diff"},
    {"an external diff", "", "git config diff.external \"$MARK\"", "echo more >> $F; git diff"},
    // git starts a pager only on a terminal: `git var` says which program it would start there
    {"a pager", "", "for k in core.pager pager.log pager.diff pager.status pager.commit; do git config $k \"$MARK\"; done", "sh -c \"$(git var GIT_PAGER)\""},
    {"aliases", "", "for a in st add status commit log diff init ls-files cat-file rev-parse; do git config alias.$a \"!'$MARK'\"; done", "git st"},
    {"included files", "",
     "printf '[core]\\n\\tfsmonitor = %s\\n' \"$MARK\" > \"$HUB/more.cfg\"; git config include.path \"$HUB/more.cfg\"; git config 'includeIf.gitdir:**.path' \"$HUB/more.cfg\"",
     "git status"},
    {"a work tree set elsewhere", "",
     "mkdir -p \"$OUT/elsewhere\"; echo x > \"$OUT/elsewhere/elsewhere.md\"; git config core.worktree \"$OUT/elsewhere\"; git config core.fsmonitor \"$MARK\"",
     "git status"},
    {"a .git that is a file", "git init -q -b main --separate-git-dir=\"$OUT/apart.git\"; git add -A; git commit -q -m one",
     "test -f .git; git config core.fsmonitor \"$MARK\"", "git status"},
    {"a submodule",
     "mkdir -p \"$OUT/source\"; echo one > \"$OUT/source/i.md\"; git -C \"$OUT/source\" init -q -b main; git -C \"$OUT/source\" add -A; git -C \"$OUT/source\" commit -q -m one; "
     "git init -q -b main; git add -A; git commit -q -m one; git -c protocol.file.allow=always submodule add -q \"$OUT/source\" inner; git commit -q -m inner",
     "git -C inner config core.fsmonitor \"$MARK\"; git config diff.submodule diff; git config submodule.recurse true; git config status.submoduleSummary true", "git status"},
};

// `script` in sh in `cwd`, git as the person runs it there.
void as_the_person(const fs::path& cwd, const fs::path& out, const fs::path& hub, const std::string& script) {
  const std::string clean =
      "for k in $(env | sed -n 's/^\\(GIT_[A-Za-z0-9_]*\\)=.*/\\1/p'); do unset $k; done; export GIT_CONFIG_NOSYSTEM=1 "
      "GIT_AUTHOR_NAME=Ada GIT_AUTHOR_EMAIL=ada@lab GIT_COMMITTER_NAME=Ada GIT_COMMITTER_EMAIL=ada@lab; set -e; ";
  const auto r = ProcessRunner::run_sync({"sh", "-c", clean + script}, cwd,
                                         {{"MARK", (out / "mark.sh").string()}, {"OUT", out.string()}, {"HUB", hub.string()}, {"F", cwd == hub ? "n.md" : "s.md"}},
                                         std::chrono::seconds(30));
  INFO(script << "\n"
              << r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
}

}  // namespace

TEST_CASE("hub history and restore: no setting of a repository in or around the hub is used", "[cli][hub-cli][hub-safe]") {
  int i = 0;
  for (const RepoSetting& s : kRepoSettings)
    for (const bool nested : {false, true}) {
      INFO(s.name << (nested ? ", in a repository in the hub" : ", in the hub's own repository"));
      const HubSlate slate;
      const HubFx h = make_hub("own-git-" + std::to_string(i++));
      const fs::path out = h.base, ran = out / "ran", repo = nested ? h.dir / "sub" : h.dir;
      put(out / "mark.sh", "#!/bin/sh\n: > '" + ran.string() + "'\n");
      fs::permissions(out / "mark.sh", fs::perms::owner_all);
      put(h.dir / "n.md", "one\n");
      put(h.dir / "sub" / "s.md", "one\n");
      as_the_person(repo, out, h.dir, *s.init ? s.init : "git init -q -b main; git add -A; git commit -q -m one");
      const std::string v1 = save_version(h, "One");  // as Malachite 0.14 and before recorded it
      as_the_person(repo, out, h.dir, s.give);
      fs::remove(ran);
      as_the_person(repo, out, h.dir, s.shows);
      REQUIRE(fs::exists(ran));  // the setting is live: a plain git runs the program
      fs::remove(ran);
      put(h.dir / "n.md", "two\n");
      put(h.dir / "sub" / "s.md", "two\n");

      CHECK_FALSE(versions_of(h).empty());
      CHECK_FALSE(fs::exists(ran));
      const auto file = cli({"hub", "restore", h.id, v1, "n.md"});
      INFO(file.stderr_text);
      CHECK(file.ok());
      CHECK_FALSE(fs::exists(ran));
      const auto whole = cli({"hub", "restore", h.id, v1});
      INFO(whole.stderr_text);
      CHECK(whole.ok());
      CHECK_FALSE(fs::exists(ran));
      CHECK(slurp(h.dir / "n.md") == "one\n");  // the version's bytes
      // a repository of its own keeps its files to itself; the hub's own repository changes nothing of what is kept
      CHECK(slurp(h.dir / "sub" / "s.md") == (nested ? "two\n" : "one\n"));
      CHECK_FALSE(fs::exists(h.dir / "elsewhere.md"));
    }
}

TEST_CASE("hub restore: a repository made since the version is left to itself; no GIT_ variable and no git in the hub decide anything", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("own-git-env");
  const fs::path out = h.base, ran = out / "ran", mark = out / "mark.sh", away = out / "away";
  put(mark, "#!/bin/sh\n: > '" + ran.string() + "'\n");
  fs::permissions(mark, fs::perms::owner_all);
  put(h.dir / "n.md", "one\n");
  const std::string v1 = save_version(h, "One");

  put(h.dir / "fresh" / "f.md", "f\n");
  as_the_person(h.dir / "fresh", out, h.dir, "git init -q -b main; git add -A; git commit -q -m one; git config core.fsmonitor \"$MARK\"");
  put(h.dir / "empty" / "e.md", "e\n");
  as_the_person(h.dir / "empty", out, h.dir, "git init -q -b main; git config core.fsmonitor \"$MARK\"");  // with no commit yet
  for (const char* f : {"git", "bin/git"}) {
    put(h.dir / f, "#!/bin/sh\nexec '" + mark.string() + "'\n");
    fs::permissions(h.dir / f, fs::perms::owner_all);
  }
  put(h.dir / "n.md", "two\n");

  const char* path = std::getenv("PATH");
  const auto r = cli({"hub", "restore", h.id, v1, "n.md"}, {},
                     {{"PATH", ".:bin:" + (h.dir / "bin").string() + ":" + (path ? path : "/usr/bin:/bin")},
                      {"GIT_DIR", away.string()},
                      {"GIT_WORK_TREE", away.string()},
                      {"GIT_INDEX_FILE", (away / "index").string()},
                      {"GIT_OBJECT_DIRECTORY", (away / "objects").string()},
                      {"GIT_EXTERNAL_DIFF", mark.string()},
                      {"GIT_CONFIG_PARAMETERS", "'core.fsmonitor'='" + mark.string() + "'"}},
                     h.dir);
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK_FALSE(fs::exists(ran));
  CHECK_FALSE(fs::exists(away));
  CHECK(slurp(h.dir / "n.md") == "one\n");
  CHECK(slurp(h.dir / "fresh" / "f.md") == "f\n");
  // neither folder is in any version
  CHECK(hub_git(h, {"ls-tree", "--name-only", "HEAD", "--", "fresh", "empty"}).stdout_text.empty());
}

TEST_CASE("hub restore: a version a Git LFS filter made restores the file, not its pointer", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("own-git-lfs");
  put(h.dir / "run.bin", "the first run\n");
  save_version(h, "One");  // the folder and the history's Git are there
  // what such a version holds, and where the filter keeps the bytes
  const std::string oid = "0f0e0d0c0b0a09080706050403020100ffeeddccbbaa99887766554433221100";
  const fs::path kept = kHome / "hubs" / h.id / "git" / "lfs" / "objects" / "0f" / "0e" / oid;
  put(kept, "the bytes the filter kept\n");
  put(h.dir / "run.bin", "version https://git-lfs.github.com/spec/v1\noid sha256:" + oid + "\nsize 26\n");
  const std::string pointer = save_version(h, "Pointer");
  put(h.dir / "run.bin", "the latest run\n");
  const auto r = cli({"hub", "restore", h.id, pointer, "run.bin"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(h.dir / "run.bin") == "the bytes the filter kept\n");
}

TEST_CASE("hub history waits for the lock Malachite's History holds, and takes over one nobody holds", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("lock");
  put(h.dir / "a.md", "a\n");
  const std::string v1 = save_version(h, "One");
  const fs::path lock = kHome / "hubs" / h.id / "git.lock";
  const auto take = [&](long pid) {
    fs::create_directories(lock);
    std::ofstream(lock / "pid") << pid;
  };
  const auto seconds = [](std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
  };

  // held by a process that is there (this one): the verb waits, and goes on when it is let go
  take(static_cast<long>(::getpid()));
  std::thread letgo([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(900));
    std::error_code ec;
    fs::remove_all(lock, ec);
  });
  auto from = std::chrono::steady_clock::now();
  const auto waited = cli({"hub", "history", h.id, "--json"});
  const double took = seconds(from);
  letgo.join();
  INFO(waited.stderr_text);
  REQUIRE(waited.ok());
  CHECK(took >= 0.7);
  CHECK(json::parse(waited.stdout_text).size() == 1);
  CHECK_FALSE(fs::exists(lock));

  // held by a process that is gone: taken over at once
  const auto gone = ProcessRunner::run_sync({"sh", "-c", "echo $$"});
  REQUIRE(gone.ok());
  take(std::stol(gone.stdout_text));
  from = std::chrono::steady_clock::now();
  CHECK(cli({"hub", "history", h.id}).ok());
  CHECK(seconds(from) < 5);
  CHECK_FALSE(fs::exists(lock));

  // older than two minutes, with the pid of a process that started after it was made (this one): its owner's pid, given
  // again. A day old: in a run of all these tests at once this process is there for more than five minutes
  take(static_cast<long>(::getpid()));
  const timespec old[2] = {{std::time(nullptr) - 300, 0}, {std::time(nullptr) - 300, 0}};
  const timespec day[2] = {{std::time(nullptr) - 86400, 0}, {std::time(nullptr) - 86400, 0}};
  REQUIRE(::utimensat(AT_FDCWD, lock.c_str(), day, 0) == 0);
  from = std::chrono::steady_clock::now();
  CHECK(cli({"hub", "history", h.id}).ok());
  CHECK(seconds(from) < 5);
  CHECK_FALSE(fs::exists(lock));

  // older than two minutes, and its owner was there before it (the system's first process, up for longer): it works on, so the
  // verb waits, and says for whom
  const auto up = ProcessRunner::run_sync({"/bin/ps", "-o", "etime=", "-p", "1"});
  if (std::regex_search(up.stdout_text, std::regex(R"(\d[-:]\d\d:\d\d|[1-9]\d:\d\d)"))) {  // an hour, or ten minutes
    take(1);
    REQUIRE(::utimensat(AT_FDCWD, lock.c_str(), old, 0) == 0);
    std::thread done([&] {
      std::this_thread::sleep_for(std::chrono::milliseconds(3000));
      std::error_code ec;
      fs::remove_all(lock, ec);
    });
    from = std::chrono::steady_clock::now();
    const auto busy = cli({"hub", "history", h.id, "--json"});
    const double held = seconds(from);
    done.join();
    INFO(busy.stderr_text);
    REQUIRE(busy.ok());
    CHECK(held >= 2.8);
    CHECK_THAT(busy.stderr_text, ContainsSubstring("the hub's history is in use by process 1: waiting for it"));
    CHECK(json::parse(busy.stdout_text).size() == 1);
  }

  // a restore holds it too, and lets it go (a failed one as well)
  put(h.dir / "a.md", "b\n");
  CHECK(cli({"hub", "restore", h.id, v1}).ok());
  CHECK_FALSE(fs::exists(lock));
  CHECK(cli({"hub", "restore", h.id, "abcdef1"}).exit_code == 2);
  CHECK_FALSE(fs::exists(lock));
}

// Who wrote what in a shared hub is known to the Malachite that shares it alone: a restore has it make their versions first
// (malachite#687). A stand-in for its server, which says where it is beside the hub's history (Malachite's server/sharing.ts).
TEST_CASE("hub restore comes after the versions of who wrote in a shared hub, and a server that was killed doesn't hold it up", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("shared");
  put(h.dir / "a.md", "one\n");
  put(h.dir / "b.md", "old\n");
  const std::string v1 = save_version(h, "One");
  put(h.dir / "b.md", "new\n");
  save_version(h, "Two");

  const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
  REQUIRE(listener >= 0);
  REQUIRE(::fcntl(listener, F_SETFD, FD_CLOEXEC) == 0);
  sockaddr_in at{};
  at.sin_family = AF_INET, at.sin_addr.s_addr = htonl(INADDR_LOOPBACK), at.sin_port = 0;
  REQUIRE(::bind(listener, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0);
  REQUIRE(::listen(listener, 4) == 0);
  socklen_t len = sizeof at;
  REQUIRE(::getsockname(listener, reinterpret_cast<sockaddr*>(&at), &len) == 0);
  const fs::path file = kHome / "hubs" / h.id / "sharing.json";
  const auto says = [&](long pid, const fs::path& root) {
    put(file, json{{"pid", pid}, {"port", ntohs(at.sin_port)}, {"root", root.string()}, {"key", "a-key"}}.dump());
  };
  const auto asked = [&](int ms) {
    pollfd ready{listener, POLLIN, 0};
    return ::poll(&ready, 1, ms) == 1;
  };
  const auto what = [&](std::size_t i) { return versions_of(h)[i]["what"].get<std::string>(); };

  // the server makes the version of who wrote, and answers: the restore's own come after
  put(h.dir / "a.md", "one by Ada\n");
  says(static_cast<long>(::getpid()), fs::canonical(h.dir));
  auto restored = std::async(std::launch::async, [&] { return cli({"hub", "restore", h.id, v1, "b.md"}); });
  const bool came = asked(20000);
  std::string request;
  if (came) {
    const int fd = ::accept(listener, nullptr, nullptr);
    char chunk[4096];
    while (request.find("\r\n\r\n") == std::string::npos) {
      const ssize_t n = ::read(fd, chunk, sizeof chunk);
      if (n <= 0) break;
      request.append(chunk, static_cast<std::size_t>(n));
    }
    save_version(h, "Edited by Ada");
    CHECK(slurp(h.dir / "b.md") == "new\n");  // nothing is written before
    const std::string answer = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 13\r\nConnection: close\r\n\r\n{\"made\":true}";
    CHECK(::write(fd, answer.data(), answer.size()) == static_cast<ssize_t>(answer.size()));
    ::close(fd);
  }
  const auto r = restored.get();
  INFO(r.stderr_text);
  REQUIRE(came);
  CHECK_THAT(request, StartsWith("POST /api/versions/checkpoint HTTP/1.1\r\n"));
  CHECK_THAT(request, ContainsSubstring("x-paperboat-versions: a-key\r\n"));
  REQUIRE(r.ok());
  CHECK(slurp(h.dir / "b.md") == "old\n");
  REQUIRE(versions_of(h).size() == 4);  // no "Before a restore": everything is in a version already
  CHECK_THAT(what(0), StartsWith("Restored b.md from "));
  CHECK(what(1) == "Edited by Ada");

  // a server that shares a copy of the hub, or was killed, isn't asked
  const auto gone = ProcessRunner::run_sync({"sh", "-c", "echo $$"});
  REQUIRE(gone.ok());
  for (const bool copy : {true, false}) {
    copy ? says(static_cast<long>(::getpid()), fs::canonical(h.base)) : says(std::stol(gone.stdout_text), fs::canonical(h.dir));
    put(h.dir / "b.md", copy ? "newer\n" : "newest\n");
    REQUIRE(cli({"hub", "restore", h.id, v1, "b.md"}).ok());
    CHECK_FALSE(asked(0));
    CHECK(what(1) == "Before a restore");
  }
  // its number is another program's by now, and nobody listens there: the restore goes on
  ::close(listener);
  says(static_cast<long>(::getpid()), fs::canonical(h.dir));
  put(h.dir / "b.md", "again\n");
  CHECK(cli({"hub", "restore", h.id, v1, "b.md"}).ok());
  CHECK(what(1) == "Before a restore");
  put(file, "not json");
  CHECK(cli({"hub", "restore", h.id, v1, "a.md"}).ok());
}

TEST_CASE("the lists of hubs and of trusted hubs keep every entry when commands run at once", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const fs::path base = kHome / "hub-safe-at-once";
  std::error_code ec;
  fs::remove_all(base, ec);
  fs::create_directories(base);
  const auto names = [] {
    std::vector<std::string> out;
    const auto r = cli({"hub", "list", "--json"});
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    for (const auto& h : json::parse(r.stdout_text)) out.push_back(h["name"].get<std::string>());
    std::ranges::sort(out);
    return out;
  };
  const auto at_once = [](const std::vector<std::vector<std::string>>& commands) {
    std::vector<ProcessResult> results(commands.size());
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < commands.size(); ++i) threads.emplace_back([&, i] { results[i] = cli(commands[i]); });
    for (auto& t : threads) t.join();
    for (const auto& r : results) {
      INFO(r.stderr_text);
      CHECK(r.ok());
    }
  };

  std::vector<std::vector<std::string>> make, take_off;
  std::vector<std::string> all;
  for (int i = 0; i < 8; ++i) {
    all.push_back("Furuta " + std::to_string(i));
    make.push_back({"hub", "new", all.back(), "--in", (base / std::to_string(i)).string()});
    take_off.push_back({"hub", "remove", all.back(), "--yes"});
  }
  at_once(make);
  CHECK(names() == all);
  CHECK(trusted_hubs().size() == 8);
  at_once(take_off);
  CHECK(names().empty());
  CHECK(trusted_hubs().empty());

  // another writer in the middle of a change (a Malachite, which takes the same lock): the command waits for it, then
  // changes the lists as that one left them
  const fs::path lock = kHome / "hubs.lock";
  const auto list_before = slurp(kHome / "hubs.toml");
  const json trust_before = trusted_hubs();
  fs::create_directories(lock);
  std::ofstream(lock / "pid") << ::getpid();
  std::atomic<bool> done = false;
  ProcessResult made;
  std::thread command([&] {
    made = cli({"hub", "new", "Waited", "--in", (base / "waited").string()});
    done = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(900));
  CHECK_FALSE(done.load());
  const fs::path other = base / "other";
  fs::create_directories(other / ".paperboat");
  std::ofstream(other / ".paperboat" / "hub.toml") << "id = \"hother\"\nname = \"Other\"\n";
  std::ofstream(kHome / "hubs.toml") << list_before << "\n[[hub]]\nid = \"hother\"\npath = \"" << other.string() << "\"\nplace = \"local\"\n";
  json hubs = trust_before;
  hubs.push_back({{"id", "hother"}, {"path", other.string()}, {"at", 1}});
  std::ofstream(kHome / "trusted-hubs.json") << json{{"version", 1}, {"hubs", hubs}, {"asked", json::array()}}.dump();
  fs::remove_all(lock, ec);
  command.join();
  INFO(made.stderr_text);
  REQUIRE(made.ok());
  CHECK(names() == std::vector<std::string>{"Other", "Waited"});
  CHECK(trusted_hubs().size() == 2);
  CHECK_FALSE(fs::exists(lock));
}

TEST_CASE("a lock left by a killed command is taken over by one command at a time", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const fs::path base = kHome / "hub-safe-dead-lock", lock = kHome / "hubs.lock", free = kHome / "hubs.lock.free";
  std::error_code ec;
  fs::remove_all(base, ec);
  fs::create_directories(base);
  const auto make = [&](const std::string& name) { return cli({"hub", "new", name, "--in", (base / name).string()}); };
  const auto hubs = [] { return json::parse(cli({"hub", "list", "--json"}).stdout_text).size(); };
  const auto take = [](const fs::path& dir, const std::string& pid) {
    fs::create_directories(dir);
    put(dir / "pid", pid);
  };
  const std::string self = std::to_string(::getpid());
  const auto run = ProcessRunner::run_sync({"sh", "-c", "echo $$"});
  REQUIRE(run.ok());
  const std::string gone = run.stdout_text;

  // another program is at it, as Malachite is with a lock of the same name: the command leaves the dead lock to it, and the
  // lock that program has made in its place meanwhile, too
  take(free, self);
  take(lock, gone);
  std::atomic<bool> done = false;
  ProcessResult waited;
  std::thread command([&] {
    waited = make("Waited");
    done = true;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(900));
  CHECK_FALSE(done.load());
  CHECK(fs::exists(lock));
  take(lock, self);
  fs::remove_all(free, ec);
  std::this_thread::sleep_for(std::chrono::milliseconds(900));
  CHECK_FALSE(done.load());
  CHECK(slurp(lock / "pid") == self);
  fs::remove_all(lock, ec);
  command.join();
  INFO(waited.stderr_text);
  CHECK(waited.ok());
  CHECK(hubs() == 1);

  // the one that was killed was at another's
  take(free, gone);
  take(lock, gone);
  CHECK(make("After").ok());
  CHECK(hubs() == 2);

  // four commands find it at one moment, its owner's pid given again (this process, there for less than a day)
  const timespec day[2] = {{std::time(nullptr) - 86400, 0}, {std::time(nullptr) - 86400, 0}};
  for (int round = 0; round < 8; ++round) {
    take(lock, self);
    REQUIRE(::utimensat(AT_FDCWD, lock.c_str(), day, 0) == 0);
    std::vector<ProcessResult> made(4);
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < made.size(); ++i)
      threads.emplace_back([&, i] { made[i] = make("Furuta " + std::to_string(round) + "-" + std::to_string(i)); });
    for (auto& t : threads) t.join();
    for (const auto& r : made) {
      INFO(r.stderr_text);
      CHECK(r.ok());
    }
    CHECK(hubs() == 2 + 4 * static_cast<std::size_t>(round + 1));
  }
  CHECK_FALSE(fs::exists(lock));
  CHECK_FALSE(fs::exists(free));
}

TEST_CASE("a dead lock that can't be removed ends the command, and it says which one and why", "[cli][hub-cli][hub-safe]") {
  if (::geteuid() == 0) SKIP("root can remove every lock");
  const HubSlate slate;
  const fs::path base = kHome / "hub-safe-stuck-lock";
  std::error_code ec;
  fs::remove_all(base, ec);
  fs::create_directories(base);
  const auto run = ProcessRunner::run_sync({"sh", "-c", "echo $$"});
  REQUIRE(run.ok());
  // the lock, and the one for its removal
  for (const char* name : {"hubs.lock", "hubs.lock.free"}) {
    const fs::path stuck = kHome / name;
    fs::create_directories(kHome / "hubs.lock");
    put(kHome / "hubs.lock" / "pid", run.stdout_text);
    fs::create_directories(stuck);
    put(stuck / "pid", run.stdout_text);
    fs::permissions(stuck, fs::perms::owner_read | fs::perms::owner_exec);
    // one that tries for ever is stopped after 5 seconds of work
    const auto made = cli_sh(R"(ulimit -t 5; exec "$1" hub new Stuck --in "$2")", {(base / name).string()});
    fs::permissions(stuck, fs::perms::owner_all);
    INFO(name << ": " << made.stderr_text);
    CHECK(made.exit_code == 1);
    CHECK_THAT(made.stderr_text, ContainsSubstring("can't remove " + stuck.string() + ": permission is denied"));
    fs::remove_all(kHome / "hubs.lock", ec);
    fs::remove_all(kHome / "hubs.lock.free", ec);
  }
  CHECK(cli({"hub", "new", "Free", "--in", (base / "free").string()}).ok());
}

TEST_CASE("hub move: refuses what would lose the hub, follows it with its trust and its records", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("move");
  put(h.dir / "notes" / "a.md", "a\n");
  const auto still_here = [&] {
    CHECK(fs::is_regular_file(h.dir / ".paperboat" / "hub.toml"));
    CHECK(fs::is_regular_file(h.dir / "notes" / "a.md"));
    const json list = json::parse(cli({"hub", "list", "--json"}).stdout_text);
    REQUIRE(list.size() == 1);
    CHECK(list[0]["path"] == fs::weakly_canonical(h.dir).string());
  };

  // into itself, onto itself, into a folder of its own
  const auto inside = cli({"hub", "move", h.id, (h.dir / "notes" / "deeper").string()});
  CHECK(inside.exit_code == 2);
  CHECK_THAT(inside.stderr_text, ContainsSubstring("inside"));
  CHECK_FALSE(fs::exists(h.dir / "notes" / "deeper"));
  CHECK(cli({"hub", "move", h.id, h.dir.string()}).exit_code == 2);
  still_here();

  // onto something that is there: a file, a folder with anything in it (an empty one is a place for it)
  put(h.base / "a-file", "x");
  const auto onto_file = cli({"hub", "move", h.id, (h.base / "a-file").string()});
  CHECK(onto_file.exit_code == 2);
  CHECK_THAT(onto_file.stderr_text, ContainsSubstring("exists"));
  put(h.base / "taken" / "mine.md", "mine\n");
  CHECK(cli({"hub", "move", h.id, (h.base / "taken").string()}).exit_code == 2);
  CHECK(slurp(h.base / "taken" / "mine.md") == "mine\n");
  still_here();

  // a hub a server has open (its serving.pid names a process that is there)
  put(h.dir / ".paperboat" / "serving.pid", std::to_string(::getpid()));
  const auto open_elsewhere = cli({"hub", "move", h.id, (h.base / "elsewhere").string()});
  CHECK(open_elsewhere.exit_code == 2);
  CHECK_THAT(open_elsewhere.stderr_text, ContainsSubstring("open"));
  CHECK_FALSE(fs::exists(h.base / "elsewhere"));
  fs::remove(h.dir / ".paperboat" / "serving.pid");
  still_here();

  // its trust, its packages' record: both name its folder, and both follow it
  const std::string was = fs::canonical(h.dir).string();
  const json trust = trusted_hubs();
  REQUIRE(trust.size() == 1);  // a hub made here is the user's own
  CHECK(trust[0]["id"] == h.id);
  CHECK(trust[0]["path"] == was);
  const fs::path packages_record = kHome / "packages" / "installed.toml";
  const std::string record_before = fs::exists(packages_record) ? slurp(packages_record) : "";
  fs::create_directories(packages_record.parent_path());
  std::ofstream(packages_record)
      << "[[package]]\nname = \"p\"\nversion = \"1.0.0\"\nhub = \"" << h.id << "\"\nhub_name = \"Furuta Lab\"\nhub_path = \"" << was << "\"\n";
  put(h.base / "empty-place" / "keep", "");
  fs::remove(h.base / "empty-place" / "keep");
  // the recent list every app shares: the hub and its files; not a folder beside it whose name only begins the same
  const std::string there = fs::weakly_canonical(h.base / "empty-place").string();
  put(kHome / "recent.json", json{{"version", 1},
                                  {"recent",
                                   {{{"kind", "file"}, {"path", was + "/notes/a.md"}, {"hub", h.id}, {"app", "malachite"}, {"at", 5}},
                                    {{"kind", "hub"}, {"path", there}, {"hub", h.id}, {"at", 4}},
                                    {{"kind", "hub"}, {"path", was}, {"hub", h.id}, {"at", 3}},
                                    {{"kind", "folder"}, {"path", was + "-2"}, {"at", 2}}}}}
                                 .dump());

  const auto moved = cli({"hub", "move", h.id, (h.base / "empty-place").string(), "--json"});
  INFO(moved.stderr_text);
  REQUIRE(moved.ok());
  const fs::path now = h.base / "empty-place";
  CHECK_FALSE(fs::exists(h.dir));
  CHECK(slurp(now / "notes" / "a.md") == "a\n");
  const json list = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(list.size() == 1);
  CHECK(list[0]["path"] == fs::weakly_canonical(now).string());
  CHECK(list[0]["trusted"] == true);
  const json trust_now = trusted_hubs();
  REQUIRE(trust_now.size() == 1);
  CHECK(trust_now[0]["path"] == fs::canonical(now).string());
  const toml::table record = toml::parse_file(packages_record.string());
  CHECK(record["package"][0]["hub_path"].value_or(std::string()) == fs::weakly_canonical(now).string());
  const json recent = json::parse(slurp(kHome / "recent.json"))["recent"];
  REQUIRE(recent.size() == 3);  // the hub once, though it was opened at both places
  CHECK(recent[0] == json{{"kind", "file"}, {"path", there + "/notes/a.md"}, {"hub", h.id}, {"app", "malachite"}, {"at", 5}});
  CHECK(recent[1]["path"] == there);
  CHECK(recent[2]["path"] == was + "-2");

  // pointed at a place it was moved to by hand; and a recent list that is broken stops no move
  const fs::path by_hand = h.base / "by-hand", last = h.base / "last";
  fs::rename(now, by_hand);
  REQUIRE(cli({"hub", "move", h.id, by_hand.string()}).ok());
  CHECK(json::parse(slurp(kHome / "recent.json"))["recent"][0]["path"] == fs::weakly_canonical(by_hand).string() + "/notes/a.md");
  put(kHome / "recent.json", "{broken");
  CHECK(cli({"hub", "move", h.id, last.string()}).ok());
  CHECK(slurp(kHome / "recent.json") == "{broken");
  fs::remove(kHome / "recent.json");

  // taking it off the list takes its trust off with it
  REQUIRE(cli({"hub", "remove", h.id}).ok());
  CHECK(trusted_hubs().empty());
  if (record_before.empty()) fs::remove(packages_record);
  else std::ofstream(packages_record) << record_before;
}

// An extended attribute of a file or folder: false where the disk keeps none.
bool note(const fs::path& f, const std::string& text) {
#ifdef __APPLE__
  return ::setxattr(f.c_str(), "user.paperboat.test", text.data(), text.size(), 0, 0) == 0;
#else
  return ::setxattr(f.c_str(), "user.paperboat.test", text.data(), text.size(), 0) == 0;
#endif
}
std::string note_of(const fs::path& f) {
  std::string text(256, '\0');
#ifdef __APPLE__
  const ssize_t n = ::getxattr(f.c_str(), "user.paperboat.test", text.data(), text.size(), 0, 0);
#else
  const ssize_t n = ::getxattr(f.c_str(), "user.paperboat.test", text.data(), text.size());
#endif
  text.resize(n > 0 ? static_cast<std::size_t>(n) : 0);
  return text;
}

TEST_CASE("hub move across disks: copied with dates and modes, checked, then the original goes; a copy that fails leaves it all as it was", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("exdev");
  const std::pair<std::string, std::string> other_disk{"PAPERBOAT_TEST_EXDEV", "1"};  // rename says it is another disk
  put(h.dir / "notes" / "old.md", "from long ago\n");
  put(h.dir / "private.md", "mine\n");
  put(h.dir / "bin" / "run.sh", "echo\n");
  fs::create_directories(h.dir / "empty");
  fs::create_symlink("notes/old.md", h.dir / "link.md");
  fs::permissions(h.dir / "private.md", fs::perms::owner_read | fs::perms::owner_write);
  fs::permissions(h.dir / "bin" / "run.sh", fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec);
  fs::permissions(h.dir / "empty", fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec);
  const auto date = [](const fs::path& f) {
    struct stat st{};
    REQUIRE(::lstat(f.c_str(), &st) == 0);
    return std::pair<long long, long>{static_cast<long long>(st.st_mtime), 0L};
  };
  const timespec long_ago[2] = {{1577836800, 0}, {1577836800, 0}};  // 2020-01-01
  REQUIRE(::utimensat(AT_FDCWD, (h.dir / "notes" / "old.md").c_str(), long_ago, 0) == 0);
  // a file that is mostly empty takes no room on the new disk, and what a person or a program noted on a file or folder goes with it
  put(h.dir / "run.dat", "starts");
  fs::resize_file(h.dir / "run.dat", 32 << 20);
  std::fstream(h.dir / "run.dat", std::ios::binary | std::ios::in | std::ios::out).seekp(10 << 20) << "in the middle";
  const auto room = [](const fs::path& f) {
    struct stat st{};
    REQUIRE(::stat(f.c_str(), &st) == 0);
    return static_cast<long long>(st.st_blocks) * 512;
  };
  const std::string contents = slurp(h.dir / "run.dat");
  const bool sparse = room(h.dir / "run.dat") < (4 << 20);  // a disk without sparse files, or without attributes, can't make this case
  const bool noted = note(h.dir / "private.md", "pump rig") && note(h.dir / "empty", "to sort");
  REQUIRE(::utimensat(AT_FDCWD, (h.dir / "empty").c_str(), long_ago, 0) == 0);

  // a copy that can't be made: a file nobody may read (a user that reads anything, root, can't make this case)
  put(h.dir / "locked.md", "no\n");
  fs::permissions(h.dir / "locked.md", fs::perms::none);
  if (::access((h.dir / "locked.md").c_str(), R_OK) != 0) {
    const fs::path target = h.base / "new-disk";
    const auto failed = cli({"hub", "move", h.id, target.string()}, {}, {other_disk});
    CHECK(failed.exit_code == 1);
    CHECK_THAT(failed.stderr_text, ContainsSubstring("locked.md"));
    CHECK_THAT(failed.stderr_text, ContainsSubstring("stays where it was"));
    CHECK_FALSE(fs::exists(target));
    for (const auto& e : fs::directory_iterator(h.base)) CHECK(e.path().filename().string().find(".moving-") == std::string::npos);  // nothing of the copy is left
    CHECK(slurp(h.dir / "notes" / "old.md") == "from long ago\n");
    const json list = json::parse(cli({"hub", "list", "--json"}).stdout_text);
    REQUIRE(list.size() == 1);
    CHECK(list[0]["path"] == fs::weakly_canonical(h.dir).string());
  }
  fs::permissions(h.dir / "locked.md", fs::perms::owner_read | fs::perms::owner_write);
  fs::remove(h.dir / "locked.md");

  const fs::path target = h.base / "new-disk";
  const auto r = cli({"hub", "move", h.id, target.string()}, {}, {other_disk});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_FALSE(fs::exists(h.dir));
  CHECK(slurp(target / "notes" / "old.md") == "from long ago\n");
  CHECK(date(target / "notes" / "old.md").first == 1577836800);
  CHECK(date(target / "empty").first == 1577836800);
  CHECK(mode_of(target / "private.md") == 0600);
  CHECK(mode_of(target / "bin" / "run.sh") == 0755);
  CHECK(mode_of(target / "empty") == 0750);
  CHECK(slurp(target / "run.dat") == contents);
  if (sparse) CHECK(room(target / "run.dat") < (4 << 20));
  if (noted) {
    CHECK(note_of(target / "private.md") == "pump rig");
    CHECK(note_of(target / "empty") == "to sort");
  }
  CHECK(fs::is_symlink(target / "link.md"));
  CHECK(fs::read_symlink(target / "link.md") == "notes/old.md");
  CHECK(fs::is_regular_file(target / ".paperboat" / "hub.toml"));
  for (const auto& e : fs::directory_iterator(h.base)) CHECK(e.path().filename().string().find(".moving-") == std::string::npos);
  const json list = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(list.size() == 1);
  CHECK(list[0]["path"] == fs::weakly_canonical(target).string());
  CHECK(trusted_hubs()[0]["path"] == fs::canonical(target).string());

  // a real other disk, where there is one (the tests' folder isn't /dev/shm's)
  struct stat here{}, shm{};
  if (::stat(kHome.c_str(), &here) == 0 && ::stat("/dev/shm", &shm) == 0 && here.st_dev != shm.st_dev && ::access("/dev/shm", W_OK) == 0) {
    const fs::path far = fs::path("/dev/shm") / ("pb-hub-move-" + std::to_string(::getpid()));
    const auto across = cli({"hub", "move", h.id, far.string()});
    INFO(across.stderr_text);
    REQUIRE(across.ok());
    CHECK(slurp(far / "notes" / "old.md") == "from long ago\n");
    CHECK(date(far / "notes" / "old.md").first == 1577836800);
    CHECK_FALSE(fs::exists(target));
    REQUIRE(cli({"hub", "remove", h.id}).ok());
    fs::remove_all(far);
  }
}

// #752: the move went through and the packages' record didn't: it kept the old folder, and the command it said to run was
// refused as "the folder it is in already"
TEST_CASE("hub move: the list, the trust and the packages' record follow all together, or the hub stays where it was", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("moveall");
  put(h.dir / "notes" / "a.md", "a\n");
  const std::string was = fs::canonical(h.dir).string();
  const fs::path record = kHome / "packages" / "installed.toml", to = h.base / "moved";
  put(record, "[[package]]\nname = \"p\"\nversion = \"1.0.0\"\nhub = \"" + h.id + "\"\nhub_name = \"Furuta Lab\"\nhub_path = \"" + was + "\"\n");
  const std::string record_before = slurp(record), list_before = slurp(kHome / "hubs.toml");
  const json trust_before = trusted_hubs();
  const std::string trust_file_before = slurp(kHome / "trusted-hubs.json");
  const auto untouched = [&](const fs::path& at) {
    CHECK(slurp(at / "notes" / "a.md") == "a\n");
    CHECK_FALSE(fs::exists(to));
    CHECK(slurp(record) == record_before);
    CHECK(slurp(kHome / "hubs.toml") == list_before);
    CHECK(trusted_hubs() == trust_before);
  };

  // a package command holds the record: nothing moves
  {
    const int lock = ::open((kHome / "packages" / "write.lock").c_str(), O_RDWR | O_CREAT, 0644);
    REQUIRE(lock >= 0);
    REQUIRE(::flock(lock, LOCK_EX | LOCK_NB) == 0);
    const auto busy = cli({"hub", "move", h.id, to.string()});
    ::close(lock);
    CHECK(busy.exit_code == 1);
    CHECK_THAT(busy.stderr_text, ContainsSubstring("a package command is running"));
    untouched(h.dir);
  }

  // so does the first package command of all, before there is a record: the hub it installs for doesn't move under it
  {
    fs::rename(record, record.string() + ".aside");
    const int lock = ::open((kHome / "packages" / "write.lock").c_str(), O_RDWR | O_CREAT, 0644);
    REQUIRE(lock >= 0);
    REQUIRE(::flock(lock, LOCK_EX | LOCK_NB) == 0);
    const auto busy = cli({"hub", "move", h.id, to.string()});
    ::close(lock);
    fs::rename(record.string() + ".aside", record);
    CHECK(busy.exit_code == 1);
    CHECK_THAT(busy.stderr_text, ContainsSubstring("a package command is running"));
    untouched(h.dir);
  }

  // and a package command waits for a move, which it names: this one stands still at the list of hubs, held here
  {
    const fs::path list_lock = kHome / "hubs.lock";
    fs::create_directory(list_lock);
    put(list_lock / "pid", std::to_string(::getpid()));
    ProcessResult moved, refused;
    std::thread move([&] { moved = cli({"hub", "move", h.id, to.string()}); });
    for (int i = 0; i < 1000 && !fs::exists(to); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    refused = cli({"package", "remove", "p"});
    fs::remove_all(list_lock);
    move.join();
    INFO(moved.stderr_text << refused.stderr_text);
    CHECK(moved.ok());
    CHECK(refused.exit_code == 2);
    CHECK_THAT(refused.stderr_text, ContainsSubstring("paperboat hub move Furuta Lab is running"));
    CHECK(slurp(kHome / "packages" / "write.lock").empty());
    REQUIRE(cli({"hub", "move", h.id, was}).ok());
    CHECK(slurp(kHome / "hubs.toml") == list_before);
    put(record, record_before);
    put(kHome / "trusted-hubs.json", trust_file_before);
  }

  // the list fails last, when the trust and the record say the new folder already (a folder is in its place, so the hub is
  // named by its own): they say the old one again
  {
    fs::rename(kHome / "hubs.toml", kHome / "hubs.aside");
    fs::create_directory(kHome / "hubs.toml");
    for (const bool other_disk : {false, true}) {
      INFO("another disk: " << other_disk);
      std::vector<std::pair<std::string, std::string>> env;
      if (other_disk) env.emplace_back("PAPERBOAT_TEST_EXDEV", "1");
      const auto failed = cli({"hub", "move", was, to.string()}, {}, env);
      CHECK(failed.exit_code == 1);
      CHECK_THAT(failed.stderr_text, ContainsSubstring("it stays where it was"));
      CHECK(slurp(h.dir / "notes" / "a.md") == "a\n");
      CHECK_FALSE(fs::exists(to));
      CHECK(trusted_hubs()[0]["path"] == was);
      CHECK(toml::parse_file(record.string())["package"][0]["hub_path"].value_or(std::string()) == was);
    }
    fs::remove(kHome / "hubs.toml");
    fs::rename(kHome / "hubs.aside", kHome / "hubs.toml");
    put(record, record_before);
    put(kHome / "trusted-hubs.json", trust_file_before);
  }

  // a name the list can't hold is refused before anything is copied
  const auto bytes = cli({"hub", "move", h.id, h.base.string() + "/l\xe9"
                                                                 "b"},
                         {}, {{"PAPERBOAT_TEST_EXDEV", "1"}});
  CHECK(bytes.exit_code == 2);
  CHECK_THAT(bytes.stderr_text, ContainsSubstring("isn't UTF-8 text") && !ContainsSubstring("couldn't be moved"));
  untouched(h.dir);

  // a record that can't be written once the folder has moved (read-only; root writes it anyway): the folder goes back, or
  // the copy made on another disk goes, and the original is there
  if (::geteuid() != 0) {
    fs::permissions(record, fs::perms::owner_read);
    for (const bool other_disk : {false, true}) {
      INFO("another disk: " << other_disk);
      std::vector<std::pair<std::string, std::string>> env;
      if (other_disk) env.emplace_back("PAPERBOAT_TEST_EXDEV", "1");
      const auto failed = cli({"hub", "move", h.id, to.string()}, {}, env);
      CHECK(failed.exit_code == 1);
      CHECK_THAT(failed.stderr_text, ContainsSubstring("installed.toml is read-only"));
      CHECK_THAT(failed.stderr_text, ContainsSubstring("it stays where it was"));
      untouched(h.dir);
    }

    // moved by hand, then pointed at: the same, and the same command does it once the record can be written
    fs::rename(h.dir, to);
    const auto failed = cli({"hub", "move", h.id, to.string()});
    CHECK(failed.exit_code == 1);
    CHECK(slurp(kHome / "hubs.toml") == list_before);
    CHECK(trusted_hubs() == trust_before);
    fs::permissions(record, fs::perms::owner_read | fs::perms::owner_write);
  } else {
    fs::rename(h.dir, to);
  }
  const auto found = cli({"hub", "move", h.id, to.string()});
  INFO(found.stderr_text);
  REQUIRE(found.ok());
  const json listed = json::parse(cli({"hub", "list", "--json"}).stdout_text)[0];
  CHECK(listed["path"] == fs::weakly_canonical(to).string());
  CHECK(listed["trusted"] == false);  // trusted in the folder it was in: this one is only named
  CHECK(toml::parse_file(record.string())["package"][0]["hub_path"].value_or(std::string()) == fs::weakly_canonical(to).string());
  fs::remove(record);
}

// The notes left in $PAPERBOAT_HOME/hubs/<id>/ of commands that were stopped
std::vector<std::string> notes_of(const HubFx& h) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(kHome / "hubs" / h.id, ec))
    if (const std::string n = e.path().filename().string(); n.ends_with(".json")) out.push_back(n);
  return out;
}

TEST_CASE("a hub move that was killed: the next command says where the hub is, and only a copy that holds nothing else goes", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("killed");
  put(h.dir / "notes" / "a.md", "a\n");
  put(h.dir / "big.txt", std::string(3 << 20, 'a'));
  const fs::path base = fs::canonical(h.base), from = base / "lab", to = base / "moved";
  const auto listed = [] { return json::parse(cli({"hub", "list", "--json"}).stdout_text)[0]["path"].get<std::string>(); };
  const auto copies = [&] {
    std::vector<fs::path> out;
    for (const auto& e : fs::directory_iterator(base))
      if (e.path().filename().string().starts_with(".moved.moving-")) out.push_back(e.path());
    return out;
  };
  // a file past the limit ends the process (SIGXFSZ), in the middle of the copy to another disk
  const auto killed = [&] {
    const auto r = cli_sh(R"(ulimit -c 0; ulimit -f 1024; PAPERBOAT_TEST_EXDEV=1; export PAPERBOAT_TEST_EXDEV; exec "$1" hub move "$2" "$3")", {h.id, to.string()});
    CHECK_FALSE(r.ok());
    REQUIRE(copies().size() == 1);
    REQUIRE(notes_of(h).size() == 1);
  };
  const auto whole = [&](const fs::path& at) {
    CHECK(slurp(at / "notes" / "a.md") == "a\n");
    CHECK(slurp(at / "big.txt").size() == 3u << 20);
    CHECK(listed() == at.string());
  };
  const auto silent = [&] {
    CHECK(cli({"hub", "list"}).stderr_text.empty());
    CHECK(notes_of(h).empty());
  };

  // the unfinished copy goes; an app that reads --json shows nothing, so that run leaves it to the next command
  killed();
  CHECK(cli({"hub", "list", "--json"}).stderr_text.empty());
  REQUIRE(copies().size() == 1);
  const auto said = cli({"hub", "list"});
  CHECK(said.ok());
  CHECK_THAT(said.stderr_text, ContainsSubstring("a move of Furuta Lab was stopped part way") && ContainsSubstring("the copy that was being made is removed"));
  CHECK(copies().empty());
  whole(from);
  silent();

  // with a file in it that the hub hasn't, it stays, and is named
  killed();
  const fs::path copy = copies()[0];
  put(copy / "notes" / "mine.md", "mine\n");
  const auto kept = cli({"hub", "show", h.id});
  CHECK(kept.ok());
  CHECK_THAT(kept.stderr_text, ContainsSubstring(copy.filename().string()) && ContainsSubstring("remove it by hand"));
  CHECK(slurp(copy / "notes" / "mine.md") == "mine\n");
  whole(from);
  silent();
  fs::remove_all(copy);

  // stopped later than a limit can stop it: the note, and what is there then
  const auto note = [&] {
    put(kHome / "hubs" / h.id / "move-1.json",
        json{{"id", h.id}, {"hub", h.id}, {"name", h.name}, {"from", from.string()}, {"to", to.string()}, {"copy", (base / ".moved.moving-1").string()}}.dump());
  };
  const auto copied = [&] { REQUIRE(cli_sh(R"(cp -a "$2" "$3")", {from.string(), to.string()}).ok()); };
  // the whole copy is in place, and the packages' record and the trust name it already
  const fs::path record = kHome / "packages" / "installed.toml";
  put(record, "[[package]]\nname = \"p\"\nversion = \"1.0.0\"\nhub = \"" + h.id + "\"\nhub_name = \"Furuta Lab\"\nhub_path = \"" + to.string() + "\"\n");
  json trust = json::parse(slurp(kHome / "trusted-hubs.json"));
  trust["hubs"][0]["path"] = to.string();
  put(kHome / "trusted-hubs.json", trust.dump());
  copied();
  note();
  CHECK_THAT(cli({"hub", "list"}).stderr_text, ContainsSubstring("the copy that was being made is removed"));
  CHECK_FALSE(fs::exists(to));
  whole(from);
  CHECK(trusted_hubs()[0]["path"] == from.string());
  CHECK(toml::parse_file(record.string())["package"][0]["hub_path"].value_or(std::string()) == from.string());
  fs::remove(record);
  silent();

  // the same, and one of the two has changed since: both stay
  copied();
  put(to / "notes" / "a.md", "b\n");
  note();
  CHECK_THAT(cli({"hub", "list"}).stderr_text, ContainsSubstring("a copy that isn't the same"));
  CHECK(slurp(to / "notes" / "a.md") == "b\n");
  whole(from);
  silent();
  fs::remove_all(to);

  // a link to the hub in the copy's place is the hub, no copy of it
  fs::create_directory_symlink(from, to);
  note();
  CHECK_THAT(cli({"hub", "list"}).stderr_text, ContainsSubstring("remove it by hand"));
  whole(from);
  silent();
  fs::remove(to);

  // the folder has moved and the list doesn't say so yet: it is said until the hub is pointed at it
  fs::rename(from, to);
  note();
  const std::string point = "paperboat hub move " + h.id + " " + to.string();
  CHECK_THAT(cli({"hub", "list"}).stderr_text, ContainsSubstring(point));
  CHECK_THAT(cli({"hub", "show", h.id}).stderr_text, ContainsSubstring(point));
  const auto pointed = cli({"hub", "move", h.id, to.string()});
  REQUIRE(pointed.ok());
  CHECK_THAT(pointed.stdout_text, !ContainsSubstring("isn't trusted"));
  CHECK(trusted_hubs().size() == 1);  // the folder that was moved: its trust is with it
  CHECK(trusted_hubs()[0]["path"] == to.string());
  whole(to);

  // the list says the new folder, and the original isn't gone: it is named, and stays
  put(from / "notes" / "a.md", "a\n");
  CHECK_THAT(cli({"hub", "list"}).stderr_text, ContainsSubstring("/lab is its old folder"));
  CHECK(slurp(from / "notes" / "a.md") == "a\n");
  whole(to);
  silent();
}

TEST_CASE("a hub restore that was killed: the next command clears what it left and says how to finish it or go back", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("killedback");
  const std::string big(3 << 20, 'a');
  put(h.dir / "a note.md", "one\n");
  put(h.dir / "big.txt", big);
  const std::string v1 = save_version(h, "One");
  put(h.dir / "a note.md", "two\n");
  put(h.dir / "big.txt", "small\n");
  const auto temporary = [&] {
    std::vector<fs::path> out;
    for (const auto& e : fs::directory_iterator(h.dir))
      if (e.path().extension() == ".tmp") out.push_back(e.path());
    return out;
  };
  const auto killed = [&] {
    const auto r = cli_sh(R"(ulimit -c 0; ulimit -f 1024; exec "$1" hub restore "$2" "$3")", {h.id, v1});
    CHECK_FALSE(r.ok());
    REQUIRE(notes_of(h).size() == 1);
    REQUIRE(temporary().size() == 1);
    CHECK(slurp(h.dir / "a note.md") == "one\n");
    CHECK(slurp(h.dir / "big.txt") == "small\n");
  };

  killed();
  const fs::path git = kHome / "hubs" / h.id / "git";
  put(git / "index.lock", "");  // as a Git that was killed with it leaves
  const fs::path mine = h.dir / "mine.md.4242.tmp";
  put(mine, "mine\n");
  const std::string before = trimmed(hub_git(h, {"rev-parse", "--short=12", "HEAD"}).stdout_text);
  const auto said = cli({"hub", "history", h.id});
  INFO(said.stderr_text);
  CHECK(said.ok());
  const std::string again = "paperboat hub restore " + h.id + " ";
  CHECK_THAT(said.stderr_text, ContainsSubstring("a restore of Furuta Lab from " + v1 + " was stopped part way") && ContainsSubstring(again + v1 + " finishes it") && ContainsSubstring(again + before + " goes back"));
  CHECK(temporary() == std::vector<fs::path>{mine});
  CHECK_FALSE(fs::exists(git / "index.lock"));
  CHECK(notes_of(h).empty());
  CHECK(cli({"hub", "history", h.id}).stderr_text.empty());

  // both work
  REQUIRE(cli({"hub", "restore", h.id, before}).ok());
  CHECK(slurp(h.dir / "a note.md") == "two\n");
  REQUIRE(cli({"hub", "restore", h.id, v1}).ok());
  CHECK(slurp(h.dir / "a note.md") == "one\n");
  CHECK(slurp(h.dir / "big.txt") == big);
  CHECK(notes_of(h).empty());

  // a temporary file with something else in it is not the restore's
  fs::remove(mine);
  put(h.dir / "a note.md", "two\n");
  put(h.dir / "big.txt", "small\n");
  killed();
  put(temporary()[0], "mine too\n");
  CHECK_THAT(cli({"hub", "list"}).stderr_text, ContainsSubstring("was stopped part way"));
  CHECK(temporary().size() == 1);
}

TEST_CASE("hub history where there is no Git: no versions, and nothing is made or waited for", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("nogit");
  const fs::path none = h.base / "none";
  fs::create_directory(none);
  const auto history = cli({"hub", "history", h.id}, {}, {{"PATH", none.string()}});
  INFO(history.stderr_text);
  CHECK(history.ok());
  CHECK_THAT(history.stdout_text, ContainsSubstring("has no versions yet"));
  CHECK_FALSE(fs::exists(kHome / "hubs" / h.id));
}

TEST_CASE("a hub is moved or restored by one command at a time", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("onlyone");
  put(h.dir / "a.md", "one\n");
  const std::string v1 = save_version(h, "One");
  put(h.dir / "a.md", "two\n");
  const fs::path to = h.base / "moved";
  // the note of a restore that works, held as the restore holds it
  const fs::path note = kHome / "hubs" / h.id / "restore-1.json";
  put(note, "{}");
  const int works = ::open(note.c_str(), O_RDWR | O_CLOEXEC);
  REQUIRE(works >= 0);
  REQUIRE(::flock(works, LOCK_EX | LOCK_NB) == 0);
  for (const std::vector<std::string>& second : {std::vector<std::string>{"hub", "move", h.id, to.string()}, {"hub", "restore", h.id, v1}}) {
    const auto refused = cli(second);
    CHECK(refused.exit_code == 1);
    CHECK_THAT(refused.stderr_text, ContainsSubstring("Furuta Lab is being restored by process 1"));
  }
  CHECK_FALSE(fs::exists(to));
  CHECK(slurp(h.dir / "a.md") == "two\n");
  CHECK(notes_of(h) == std::vector<std::string>{"restore-1.json"});
  ::close(works);
  fs::remove(note);
  REQUIRE(cli({"hub", "restore", h.id, v1}).ok());
  REQUIRE(cli({"hub", "move", h.id, to.string()}).ok());
  CHECK(slurp(to / "a.md") == "one\n");
  CHECK(notes_of(h).empty());
}

// the folder has moved, the list can't be written and the folder can't go back: what is said to type works, spaces and all
TEST_CASE("hub move: the command that points to a hub which couldn't go back works as it is printed", "[cli][hub-cli][hub-safe]") {
  if (::geteuid() == 0) SKIP("root writes a read-only folder");
  const HubSlate slate;
  const HubFx h = make_hub("noback");
  const fs::path to = h.base / "a new place" / "lab", shut = h.base / "shut", list_lock = kHome / "hubs.lock";
  fs::create_directory(shut);
  REQUIRE(cli({"hub", "move", h.id, (shut / "lab").string()}).ok());
  // the move stands still at the list of hubs, held here, while its old place and the list are made read-only
  fs::create_directory(list_lock);
  put(list_lock / "pid", std::to_string(::getpid()));
  ProcessResult moved;
  std::thread move([&] { moved = cli({"hub", "move", h.id, to.string()}); });
  for (int i = 0; i < 1000 && !fs::exists(to); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  fs::permissions(shut, fs::perms::owner_read | fs::perms::owner_exec);
  fs::permissions(kHome / "hubs.toml", fs::perms::owner_read);
  fs::remove_all(list_lock);
  move.join();
  fs::permissions(shut, fs::perms::owner_all);
  fs::permissions(kHome / "hubs.toml", fs::perms::owner_read | fs::perms::owner_write);
  INFO(moved.stderr_text);
  CHECK(moved.exit_code == 1);
  std::smatch m;
  const std::string said = moved.stderr_text;
  REQUIRE(std::regex_search(said, m, std::regex("· paperboat (hub move .*) points to it")));
  REQUIRE(cli_sh(R"(eval "\"\$1\" $2")", {m[1].str()}).ok());
  const json listed = json::parse(cli({"hub", "list", "--json"}).stdout_text)[0];
  CHECK(listed["path"] == fs::weakly_canonical(to).string());
  CHECK(listed["trusted"] == true);  // it is the folder that was moved
}

TEST_CASE("a hub is trusted only in the folder where a person trusted it, and one that paperboat moves keeps its trust", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("trustplace");
  const fs::path base = fs::canonical(h.base), lab = base / "lab", other = base / "other";
  const auto listed = [] {
    const json list = json::parse(cli({"hub", "list", "--json"}).stdout_text);
    REQUIRE(list.size() == 1);
    return list[0];
  };
  const auto is = [&](const fs::path& at, bool trusted) {
    const json now = listed();
    CHECK(now["path"] == at.string());
    CHECK(now["trusted"] == trusted);
    const json shown = json::parse(cli({"hub", "show", at.string(), "--json"}).stdout_text);
    CHECK(shown["trusted"] == trusted);
  };
  is(lab, true);  // made here

  // moved by paperboat, on one disk or to another: still trusted, there and nowhere else
  for (const bool other_disk : {false, true}) {
    INFO("another disk: " << other_disk);
    std::vector<std::pair<std::string, std::string>> env;
    if (other_disk) env.emplace_back("PAPERBOAT_TEST_EXDEV", "1");
    REQUIRE(cli({"hub", "move", h.id, other.string()}, {}, env).ok());
    is(other, true);
    CHECK(trusted_hubs().size() == 1);
    REQUIRE(cli({"hub", "move", h.id, lab.string()}, {}, env).ok());
    is(lab, true);
    CHECK(trusted_hubs().size() == 1);
  }

  // the folder is gone and another is named as the hub's: not trusted, and the command says so
  json trust = json::parse(slurp(kHome / "trusted-hubs.json"));
  trust["asked"] = json::array({{{"id", h.id}, {"path", lab.string()}, {"name", "mytools"}, {"version", "0.1.0"}}});
  put(kHome / "trusted-hubs.json", trust.dump());
  fs::copy(lab, other, fs::copy_options::recursive);
  fs::remove_all(lab);
  auto named = cli({"hub", "move", h.id, other.string()});
  INFO(named.stderr_text);
  REQUIRE(named.ok());
  CHECK_THAT(named.stdout_text, ContainsSubstring("isn't trusted in its new folder yet · paperboat hub trust " + h.id + " trusts it"));
  is(other, false);
  CHECK(trusted_hubs().empty());  // nor in the folder it left
  const json asked = json::parse(slurp(kHome / "trusted-hubs.json"))["asked"];
  REQUIRE(asked.size() == 1);  // what it was asked is not asked again
  CHECK(asked[0]["path"] == other.string());

  // the same, as an app asks it; one that wasn't trusted says nothing of it
  fs::rename(other, lab);
  named = cli({"hub", "move", h.id, lab.string(), "--json"});
  REQUIRE(named.ok());
  CHECK(json::parse(named.stdout_text)["trusted"] == false);
  CHECK_FALSE(json::parse(named.stdout_text).contains("missing"));
  fs::rename(lab, other);
  CHECK_THAT(cli({"hub", "move", h.id, other.string()}).stdout_text, !ContainsSubstring("trusted"));

  // a hub moved to a place the list has from before brings what it had, not what the place had
  for (const bool other_disk : {false, true}) {
    INFO("another disk: " << other_disk);
    std::vector<std::pair<std::string, std::string>> env;
    if (other_disk) env.emplace_back("PAPERBOAT_TEST_EXDEV", "1");
    json before = json::parse(slurp(kHome / "trusted-hubs.json"));
    before["hubs"] = json::array({{{"id", h.id}, {"path", lab.string()}, {"at", 1}}, {{"id", "h_bench"}, {"path", lab.string()}, {"at", 1}}, {{"id", "h_bench"}, {"path", "/bench"}, {"at", 1}}});
    put(kHome / "trusted-hubs.json", before.dump());
    is(other, false);
    REQUIRE(cli({"hub", "move", h.id, lab.string()}, {}, env).ok());
    is(lab, false);
    REQUIRE(trusted_hubs().size() == 1);  // the other hubs keep theirs
    CHECK(trusted_hubs()[0]["path"] == "/bench");
    REQUIRE(cli({"hub", "move", h.id, other.string()}, {}, env).ok());
    is(other, false);
  }

  // nor does a move that is undone, or one that can't begin
  if (::geteuid() != 0) {
    const auto place_known = [&] {
      put(kHome / "trusted-hubs.json", json{{"version", 1}, {"hubs", json::array({{{"id", h.id}, {"path", lab.string()}, {"at", 1}}})}, {"asked", json::array()}}.dump());
    };
    place_known();
    const fs::path record = kHome / "packages" / "installed.toml";
    put(record, "[[package]]\nname = \"p\"\nversion = \"1.0.0\"\nhub = \"" + h.id + "\"\nhub_name = \"Furuta Lab\"\nhub_path = \"" + other.string() + "\"\n");
    fs::permissions(record, fs::perms::owner_read);
    CHECK(cli({"hub", "move", h.id, lab.string()}).exit_code == 1);
    fs::permissions(record, fs::perms::owner_read | fs::perms::owner_write);
    fs::remove(record);
    CHECK_FALSE(fs::exists(lab));
    is(other, false);

    place_known();
    fs::permissions(kHome / "trusted-hubs.json", fs::perms::owner_read);
    const auto stays = cli({"hub", "move", h.id, lab.string()});
    fs::permissions(kHome / "trusted-hubs.json", fs::perms::owner_read | fs::perms::owner_write);
    CHECK(stays.exit_code == 1);
    CHECK_THAT(stays.stderr_text, ContainsSubstring("Furuta Lab couldn't be moved") && ContainsSubstring("it stays where it was"));
    CHECK_FALSE(fs::exists(lab));
    is(other, false);
  }

  // a copy is another folder, on the list or not
  put(kHome / "trusted-hubs.json", json{{"version", 1}, {"hubs", json::array({{{"id", h.id}, {"path", other.string()}, {"at", 1}}})}, {"asked", json::array()}}.dump());
  fs::copy(other, lab, fs::copy_options::recursive);
  CHECK(json::parse(cli({"hub", "show", lab.string(), "--json"}).stdout_text)["trusted"] == false);
  REQUIRE(cli({"hub", "add", lab.string()}).ok());
  is(lab, false);
  CHECK(json::parse(cli({"hub", "show", other.string(), "--json"}).stdout_text)["trusted"] == true);
  REQUIRE(cli({"hub", "rename", lab.string(), "Bench"}).ok());
  is(lab, false);
}

// ── hub trust and hub untrust: a person at this computer trusts a hub, in the folder it is in. Nothing else does ──

TEST_CASE("hub trust and hub untrust: one hub, in its folder; what was trusted before stays so, and the rest of the file is kept", "[cli][hub-cli][hub-safe][hub-trust]") {
  const HubSlate slate;
  const fs::path file = kHome / "trusted-hubs.json";
  const HubFx h = make_hub("trust"), bench = make_hub("trust-bench", "Bench");
  const std::string lab = fs::canonical(h.dir).string();
  const auto trusted = [&](const HubFx& hub) {
    const json out = json::parse(cli({"hub", "show", hub.dir.string(), "--json"}).stdout_text);
    return out["trusted"].get<bool>();
  };
  CHECK(trusted(h));  // made here

  // what a Malachite of before wrote, with a key this paperboat doesn't know: trusted, and as it was after a second time
  put(file, json{{"version", 1},
                 {"hubs", json::array({{{"id", h.id}, {"path", lab}, {"at", 7}, {"by", "ada"}}, {{"id", bench.id}, {"path", fs::canonical(bench.dir).string()}, {"at", 8}}})},
                 {"asked", json::array({{{"id", h.id}, {"path", lab}, {"name", "mytools"}, {"version", "0.1.0"}}})}}
                .dump());
  const std::string before = slurp(file);
  CHECK(trusted(h));
  CHECK(trusted(bench));
  auto r = cli({"hub", "trust", h.id});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("trusted Furuta Lab (") && ContainsSubstring("its own packages install when it opens, without asking"));
  CHECK(slurp(file) == before);

  // untrusted: this one alone; what it was asked about stays, so nobody is asked that again
  r = cli({"hub", "untrust", h.id});
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("Furuta Lab (") && ContainsSubstring("isn't trusted now: its own packages ask before they install"));
  CHECK_FALSE(trusted(h));
  CHECK(trusted(bench));
  json now = json::parse(slurp(file));
  REQUIRE(now["hubs"].size() == 1);
  CHECK(now["hubs"][0]["id"] == bench.id);
  CHECK(now["asked"].size() == 1);
  CHECK(cli({"hub", "untrust", h.id}).ok());  // twice is once

  // by its name and by its folder, and what an app reads
  r = cli({"hub", "trust", "Furuta Lab", "--json"});
  REQUIRE(r.ok());
  json out = json::parse(r.stdout_text);
  CHECK(out["id"] == h.id);
  CHECK(out["path"] == lab);
  CHECK(out["trusted"] == true);
  CHECK(trusted(h));
  CHECK(json::parse(slurp(file))["asked"].size() == 1);
  out = json::parse(cli({"hub", "untrust", h.dir.string(), "--json"}).stdout_text);
  CHECK(out["trusted"] == false);
  CHECK_FALSE(trusted(h));
  CHECK((mode_of(file) & 0022) == 0);  // written by nobody else

  // a hub whose folder is gone can be trusted no more, and not trusted
  REQUIRE(cli({"hub", "trust", h.id}).ok());
  fs::rename(h.dir, h.base / "elsewhere");
  r = cli({"hub", "trust", h.id});
  CHECK(r.exit_code != 0);
  CHECK(cli({"hub", "untrust", h.id}).ok());
  CHECK(trusted_hubs().size() == 1);
  fs::rename(h.base / "elsewhere", h.dir);
  CHECK_FALSE(trusted(h));

  // no hub, no word
  CHECK(cli({"hub", "trust"}).exit_code == 2);
  CHECK(cli({"hub", "trust", "nothing"}).exit_code == 2);
  CHECK(cli({"hub", "untrust", "nothing"}).exit_code == 2);
  fs::create_directories(h.base / "plain");
  CHECK(cli({"hub", "trust", (h.base / "plain").string()}).exit_code == 2);
  CHECK(trusted_hubs().size() == 1);

  // commands at once each keep the other's
  REQUIRE(cli({"hub", "untrust", bench.id}).ok());
  std::vector<std::thread> both;
  for (const auto& id : {h.id, bench.id}) both.emplace_back([id] { cli({"hub", "trust", id}); });
  for (auto& t : both) t.join();
  CHECK(trusted_hubs().size() == 2);
}

TEST_CASE("nothing in a hub trusts it: not its files, not a copy, another name, another folder or the id of a trusted one", "[cli][hub-cli][hub-safe][hub-trust]") {
  const HubSlate slate;
  const HubFx h = make_hub("untrusted");
  const fs::path base = fs::canonical(h.base), lab = base / "lab";
  const auto trusted = [&](const fs::path& at) {
    const auto r = cli({"hub", "show", at.string(), "--json"});
    INFO(at << r.stderr_text);
    REQUIRE(r.ok());
    const bool shown = json::parse(r.stdout_text)["trusted"].get<bool>();
    for (const auto& x : json::parse(cli({"hub", "list", "--json"}).stdout_text))
      if (x["path"] == at.string()) CHECK(x.value("trusted", false) == shown);
    return shown;
  };
  REQUIRE(trusted(lab));
  const json only = trusted_hubs();

  // its own files say it is: a hub that came from somebody else
  const fs::path sent = base / "sent";
  put(sent / ".paperboat" / "hub.toml", "id = \"h_sent\"\nname = \"Sent\"\ntrusted = true\n\n[trust]\ntrusted = true\n");
  const std::string claims = json{{"version", 1}, {"hubs", json::array({{{"id", "h_sent"}, {"path", sent.string()}, {"at", 1}}})}, {"asked", json::array()}}.dump();
  put(sent / "trusted-hubs.json", claims);
  put(sent / ".paperboat" / "trusted-hubs.json", claims);
  CHECK_FALSE(trusted(sent));
  REQUIRE(cli({"hub", "add", sent.string()}).ok());
  CHECK_FALSE(trusted(sent));
  CHECK_FALSE(json::parse(cli({"hub", "show", "h_sent", "--json"}, sent).stdout_text)["trusted"].get<bool>());

  // it takes the id of a trusted hub, with a copy or by hand
  fs::copy(lab, base / "copy", fs::copy_options::recursive);
  CHECK_FALSE(trusted(base / "copy"));
  put(sent / ".paperboat" / "hub.toml", "id = \"" + h.id + "\"\nname = \"Furuta Lab\"\n");
  CHECK_FALSE(trusted(sent));
  CHECK(trusted(lab));

  // it takes the name of another hub for its id, or is in a folder of that name: the word is no answer to which one
  put(sent / ".paperboat" / "hub.toml", "id = \"Bench\"\nname = \"Sent\"\n");
  REQUIRE(cli({"hub", "add", sent.string()}).ok());
  const HubFx bench = make_hub("untrusted-bench", "Bench");
  REQUIRE(cli({"hub", "untrust", bench.dir.string()}).ok());
  const auto which = cli({"hub", "trust", "Bench"});
  INFO(which.stdout_text << which.stderr_text);
  CHECK(which.exit_code == 2);
  CHECK_THAT(which.stderr_text, ContainsSubstring("2 hubs go by Bench: name one by its folder (") && ContainsSubstring(sent.string()));
  CHECK_FALSE(trusted(sent));
  CHECK_FALSE(trusted(fs::canonical(bench.dir)));
  REQUIRE(cli({"hub", "trust", bench.dir.string()}).ok());
  CHECK_FALSE(trusted(sent));
  CHECK(trusted(fs::canonical(bench.dir)));
  REQUIRE(cli({"hub", "remove", bench.id, "--yes"}).ok());
  CHECK(trusted_hubs() == only);
  put(sent / ".paperboat" / "hub.toml", "id = \"" + h.id + "\"\nname = \"Furuta Lab\"\n");

  // two folders with one id: each is trusted for itself, and no more for itself
  REQUIRE(cli({"hub", "trust", (base / "copy").string()}).ok());
  CHECK(trusted(base / "copy"));
  CHECK(trusted(lab));
  CHECK_FALSE(trusted(sent));
  REQUIRE(cli({"hub", "untrust", (base / "copy").string()}).ok());
  CHECK_FALSE(trusted(base / "copy"));
  CHECK(trusted(lab));

  // a trusted folder that becomes another hub isn't trusted as that one
  const std::string own = slurp(lab / ".paperboat" / "hub.toml");
  put(lab / ".paperboat" / "hub.toml", "id = \"h_other\"\nname = \"Other\"\n");
  CHECK_FALSE(trusted(lab));
  put(lab / ".paperboat" / "hub.toml", own);
  CHECK(trusted(lab));

  // moved or renamed by hand, or reached by a link that then leads elsewhere
  fs::rename(lab, base / "byhand");
  CHECK_FALSE(trusted(base / "byhand"));
  fs::rename(base / "byhand", lab);
  CHECK(trusted(lab));
  fs::create_directory_symlink(lab, base / "link");
  CHECK(trusted_hubs() == only);
  REQUIRE(cli({"hub", "untrust", lab.string()}).ok());
  REQUIRE(cli({"hub", "trust", (base / "link").string()}).ok());
  REQUIRE(trusted_hubs().size() == 1);
  CHECK(trusted_hubs()[0]["path"] == lab.string());  // the folder itself, not the link
  fs::remove(base / "link");
  fs::create_directory_symlink(base / "copy", base / "link");
  CHECK_FALSE(json::parse(cli({"hub", "show", (base / "link").string(), "--json"}).stdout_text)["trusted"].get<bool>());

  // renamed or changed with paperboat it is the same hub in the same folder
  REQUIRE(cli({"hub", "rename", lab.string(), "Bench"}).ok());
  CHECK(trusted(lab));

  // a hub.toml with no id, or one that is no id, is trusted by nobody
  for (const std::string& toml : {std::string("name = \"No id\"\n"), std::string("id = \"../../etc\"\nname = \"No id\"\n")}) {
    put(lab / ".paperboat" / "hub.toml", toml);
    const auto r = cli({"hub", "trust", h.id});
    INFO(toml << r.stdout_text << r.stderr_text);
    CHECK(r.exit_code != 0);
    for (const auto& x : json::parse(cli({"hub", "list", "--json"}).stdout_text))
      if (x["path"] == lab.string()) CHECK_FALSE(x.value("trusted", false));
  }
}

TEST_CASE("hub trust: a list that can't be read trusts nothing and stays as it is", "[cli][hub-cli][hub-safe][hub-trust]") {
  const HubSlate slate;
  const HubFx h = make_hub("badlist");
  const fs::path file = kHome / "trusted-hubs.json", to = h.base / "new";
  for (const std::string& text : {std::string("{\"version\": 1, \"hubs\": ["), std::string("[]"), std::string()}) {
    put(file, text);
    INFO("the list: " << text);
    CHECK(json::parse(cli({"hub", "show", h.id, "--json"}).stdout_text)["trusted"] == false);
    auto r = cli({"hub", "trust", h.id});
    CHECK(r.exit_code == 1);
    CHECK_THAT(r.stderr_text, ContainsSubstring("the list of the hubs you trust, can't be read, so it stays as it is"));
    r = cli({"hub", "new", "Bench", "--in", to.string()});
    CHECK(r.exit_code == 1);
    CHECK_FALSE(fs::exists(to));
    CHECK(slurp(file) == text);
  }
}

// A guest's commands run here with PAPERBOAT_FROM=share, and the servers a guest works in with PAPERBOAT_SHARE_HOME.
TEST_CASE("the guests of a shared hub can't change which hubs are trusted", "[cli][hub-cli][hub-safe][hub-trust]") {
  const HubSlate slate;
  const HubFx h = make_hub("guests"), bench = make_hub("guests-bench", "Bench");
  REQUIRE(cli({"hub", "untrust", bench.id}).ok());
  const std::string before = slurp(kHome / "trusted-hubs.json"), list = slurp(kHome / "hubs.toml");
  const std::vector<std::vector<std::pair<std::string, std::string>>> guests = {{{"PAPERBOAT_FROM", "share"}}, {{"PAPERBOAT_SHARE_HOME", (h.base / "share").string()}}};
  for (const auto& env : guests) {
    INFO(env[0].first);
    for (const auto& args : std::vector<std::vector<std::string>>{{"hub", "trust", bench.id}, {"hub", "untrust", h.id}, {"hub", "trust", bench.dir.string(), "--json"}, {"hub", "new", "Mine", "--in", (h.base / "mine").string()}}) {
      const auto r = cli(args, {}, env);
      INFO(args[1] << r.stdout_text);
      CHECK(r.exit_code == 2);
      CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("can't be changed from a shared hub"));
    }
    CHECK_FALSE(fs::exists(h.base / "mine"));
    CHECK(slurp(kHome / "trusted-hubs.json") == before);
    CHECK(slurp(kHome / "hubs.toml") == list);
  }
}

TEST_CASE("hub move across disks: what is saved in the original after the copy was checked is not removed with it", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("lateedit");
  put(h.dir / "notes" / "a.md", "a\n");
  const fs::path to = h.base / "moved", list_lock = kHome / "hubs.lock";
  // the move stands still at the list of hubs, held here: the copy is checked and in place
  fs::create_directory(list_lock);
  put(list_lock / "pid", std::to_string(::getpid()));
  ProcessResult moved;
  std::thread move([&] { moved = cli({"hub", "move", h.id, to.string()}, {}, {{"PAPERBOAT_TEST_EXDEV", "1"}}); });
  for (int i = 0; i < 1000 && !fs::exists(to); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  put(h.dir / "notes" / "new.md", "new\n");
  fs::remove_all(list_lock);
  move.join();
  INFO(moved.stderr_text);
  CHECK(moved.ok());
  CHECK_THAT(moved.stderr_text, ContainsSubstring("changed while it was copied") && ContainsSubstring("so it stays"));
  CHECK(slurp(h.dir / "notes" / "new.md") == "new\n");
  CHECK(slurp(to / "notes" / "a.md") == "a\n");
}

TEST_CASE("hub files are written whole or not at all: a write that fails leaves the old file as it was", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("failwrite");
  // a hub.toml longer than the one block `ulimit -f 1` lets a process write
  REQUIRE(cli({"hub", "config", h.id, "ignore", std::string(1500, 'x') + "/"}).ok());
  const fs::path toml_file = h.dir / ".paperboat" / "hub.toml";
  const std::string before = slurp(toml_file);
  REQUIRE(before.size() > 1500);
  const auto no_temp_files = [](const fs::path& dir, const std::string& prefix = "") {
    for (const auto& e : fs::directory_iterator(dir))
      if (e.path().filename().string().starts_with(prefix)) CHECK(e.path().extension() != ".tmp");
  };

  const auto cut = cli_sh(R"(trap '' XFSZ; ulimit -f 1; exec "$1" hub rename "$2" "Another name")", {h.id});
  CHECK(cut.exit_code != 0);
  CHECK_THAT(cut.stderr_text, ContainsSubstring("couldn't be saved"));
  CHECK(slurp(toml_file) == before);
  no_temp_files(h.dir / ".paperboat");
  CHECK(json::parse(cli({"hub", "list", "--json"}).stdout_text)[0]["name"] == h.name);

  const auto cut_config = cli_sh(R"(trap '' XFSZ; ulimit -f 1; exec "$1" hub config "$2" keep 90d)", {h.id});
  CHECK(cut_config.exit_code != 0);
  CHECK(slurp(toml_file) == before);

  // the list of hubs: more than a block of it, then a hub that can't be added to it
  const std::string list_before = slurp(kHome / "hubs.toml");
  REQUIRE_FALSE(list_before.empty());
  std::string grown = list_before;
  for (int i = 0; grown.size() < 1200; ++i) grown += "\n[[hub]]\nid = \"x" + std::to_string(i) + "\"\npath = \"" + (kHome / "nowhere" / ("hub" + std::to_string(i))).string() + "\"\nplace = \"local\"\n";
  std::ofstream(kHome / "hubs.toml") << grown;
  const auto cut_new = cli_sh(R"(trap '' XFSZ; ulimit -f 1; exec "$1" hub new "$2" --in "$3")", {"Second", (h.base / "second").string()});
  CHECK(cut_new.exit_code != 0);
  CHECK_THAT(cut_new.stderr_text, ContainsSubstring("hubs.toml couldn't be saved"));
  CHECK(slurp(kHome / "hubs.toml") == grown);
  no_temp_files(kHome, "hubs.toml");

  // a hub.toml nobody may write
  if (::geteuid() != 0) {
    fs::permissions(toml_file, fs::perms::owner_read | fs::perms::group_read);
    const auto ro = cli({"hub", "rename", h.id, "Read-only"});
    CHECK(ro.exit_code != 0);
    CHECK_THAT(ro.stderr_text, ContainsSubstring("read-only"));
    CHECK(slurp(toml_file) == before);
    fs::permissions(toml_file, fs::perms::owner_read | fs::perms::owner_write);
  }
}

#ifdef PAPERBOAT_TEST_NO_FOLDER_SYNC
// #752: the file is in place once it is renamed over the old one: a folder that can't be synced then is not a failed save
TEST_CASE("a saved file is not said to have failed when its folder can't be synced afterwards", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("nofoldersync");
  const std::vector<std::pair<std::string, std::string>> broken = {{"LD_PRELOAD", PAPERBOAT_TEST_NO_FOLDER_SYNC}};
  const auto r = cli({"hub", "rename", h.id, "Pendulum"}, {}, broken);
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK(json::parse(cli({"hub", "list", "--json"}).stdout_text)[0]["name"] == "Pendulum");
  const auto set = cli({"settings", "set", R"({"scale": 1.5})"}, {}, broken);
  INFO(set.stderr_text);
  CHECK(set.ok());
  CHECK(json::parse(cli({"settings"}).stdout_text)["scale"] == 1.5);
  fs::remove(kHome / "settings.json");
}
#endif

TEST_CASE("hub rename and config: a value is written as typed, or refused in words", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  struct Machine {  // the machine a log is written under, for every call below
    Machine() { ::setenv("PAPERBOAT_MACHINE", "test box", 1); }
    ~Machine() { ::unsetenv("PAPERBOAT_MACHINE"); }
  } machine;
  const HubFx h = make_hub("special");
  const auto name_now = [&] { return json::parse(cli({"hub", "list", "--json"}).stdout_text)[0]["name"].get<std::string>(); };
  const auto shown = [&] { return json::parse(cli({"hub", "show", h.id, "--json"}).stdout_text); };

  // what a replacement pattern, a shell, a regular expression or a TOML line would make of it, and what isn't ASCII
  const std::string names[] = {"$1 & $& \\0 `x` ; end", "C# notes # not a comment", "Étude: 日本語 ✓", "a\\b\\\\c", "tab\there", "back\\nslash", "[packages] = x", "- \\u0041 \\x41", "'single'"};
  for (const auto& n : names) {
    INFO("name " << n);
    const auto r = cli({"hub", "rename", h.id, n});
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    CHECK(name_now() == n);
    CHECK(shown()["name"] == n);
    // and the file is still TOML that every reader reads the same: Malachite's, which reads it line by line and cuts a ` # comment` off
    // first, finds no `#` in it to cut at
    CHECK(toml::parse_file((h.dir / ".paperboat" / "hub.toml").string())["name"].value_or(std::string()) == n);
    CHECK(slurp(h.dir / ".paperboat" / "hub.toml").find('#') == std::string::npos);
  }
  // refused in words, nothing written: a quote or a line break in a name, an empty one, a keep that isn't one
  const std::string before = slurp(h.dir / ".paperboat" / "hub.toml");
  for (const std::string& bad : {std::string("say \"hi\""), std::string("two\nlines"), std::string(""), std::string("   ")}) {
    INFO("bad name [" << bad << "]");
    const auto r = cli({"hub", "rename", h.id, bad});
    CHECK(r.exit_code == 2);
    CHECK_FALSE(r.stderr_text.empty());
  }
  CHECK(cli({"hub", "config", h.id, "author", "a \"quoted\" one"}).exit_code == 2);
  const auto keep = cli({"hub", "config", h.id, "keep", "forever"});
  CHECK(keep.exit_code == 2);
  CHECK_THAT(keep.stderr_text, ContainsSubstring("90d"));
  CHECK(slurp(h.dir / ".paperboat" / "hub.toml") == before);
  CHECK(cli({"hub", "new", "say \"hi\"", "--in", (h.base / "q").string()}).exit_code == 2);

  // the name, author and ignore keep what was typed (trimmed, as Malachite trims), whatever it holds
  const std::string ignore = "out/ $& *.tmp \\ \"quoted\" é\nsecond line\t# x";
  REQUIRE(cli({"hub", "config", h.id, "ignore", ignore}).ok());
  REQUIRE(cli({"hub", "config", h.id, "author", "  Ada $1 & Éve  "}).ok());
  const json c = json::parse(cli({"hub", "config", h.id, "--json"}).stdout_text);
  CHECK(c["ignore"] == ignore);
  CHECK(slurp(h.dir / ".paperboat" / "hub.toml").find('#') == std::string::npos);
  CHECK(c["author"] == "Ada $1 & Éve");
  CHECK(json::parse(cli({"hub", "config", h.id, "ignore", "--json"}).stdout_text)["ignore"] == ignore);
  REQUIRE(cli({"hub", "config", h.id, "keep", "90d"}).ok());
  CHECK(json::parse(cli({"hub", "config", h.id, "keep", "--json"}).stdout_text)["keep"] == "90d");

  // the activity log, as Malachite writes it: a line a step, a folder a machine
  const fs::path log_dir = h.dir / ".paperboat" / "log" / "test-box";
  REQUIRE(fs::is_directory(log_dir));
  std::vector<std::string> actions;
  for (const auto& month : fs::directory_iterator(log_dir)) {
    std::ifstream in(month.path());
    for (std::string line; std::getline(in, line);) {
      const json e = json::parse(line);
      actions.push_back(e["action"]);
      if (e["action"] == "hub.config" && e["details"]["key"] == "ignore") {
        CHECK(e["details"]["to"] == ignore);
        CHECK(e.contains("time"));
        CHECK(e.contains("actor"));
      }
    }
  }
  CHECK(actions.front() == "hub.created");
  CHECK(std::count(actions.begin(), actions.end(), "hub.config") >= 4);
}

TEST_CASE("hub new keeps for ever and leaves out what apps export, as a hub made by Malachite does; a hub.toml without them says so the same", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("defaults");
  const json c = json::parse(cli({"hub", "config", h.id, "--json"}).stdout_text);
  CHECK(c["keep"] == "always");
  CHECK(c["ignore"] == ".paperboat/out/ out/ *.tmp");
  CHECK(json::parse(cli({"hub", "show", h.id, "--json"}).stdout_text)["keep"] == "always");

  // a hub.toml that says nothing of either (one Malachite made before it kept them, or typed by hand)
  const fs::path bare = kHome / "hub-safe-bare";
  fs::remove_all(bare);
  fs::create_directories(bare / ".paperboat");
  std::ofstream(bare / ".paperboat" / "hub.toml") << "id = \"hbare\"\nname = \"Bare\"\n";
  REQUIRE(cli({"hub", "add", bare.string()}).ok());
  const json b = json::parse(cli({"hub", "config", "hbare", "--json"}).stdout_text);
  CHECK(b["keep"] == "always");
  CHECK(b["ignore"] == ".paperboat/out/ out/ *.tmp");
  CHECK(json::parse(cli({"hub", "show", "hbare", "--json"}).stdout_text)["keep"] == "always");
  // a keep it doesn't know is the default too
  std::ofstream(bare / ".paperboat" / "hub.toml") << "id = \"hbare\"\nname = \"Bare\"\nkeep = \"1 year\"\nignore = \"\"\n";
  CHECK(json::parse(cli({"hub", "config", "hbare", "--json"}).stdout_text)["keep"] == "always");
  CHECK(json::parse(cli({"hub", "config", "hbare", "--json"}).stdout_text)["ignore"] == "");  // an ignore that is there, empty, is empty
  // a layout a change can't be written into safely: said without an empty "()" (pb#752)
  std::ofstream(bare / ".paperboat" / "hub.toml") << "id = \"hbare\"\nname = \"Bare\"\nabout = \"\"\"\nkeep = \"90d\"\n\"\"\"\nkeep = \"1y\"\n";
  const auto odd = cli({"hub", "config", "hbare", "keep", "always"});
  CHECK(odd.exit_code == 2);
  CHECK_THAT(odd.stderr_text, ContainsSubstring("hub.toml has keep laid out in a way this can't change safely: edit it by hand"));
  // out/ is out of the overview of a hub made here
  put(h.dir / "out" / "export.csv", "x\n");
  put(h.dir / "note.md", "x\n");
  CHECK(json::parse(cli({"hub", "show", h.id, "--json"}).stdout_text)["holds"]["files"] == 1);
}

TEST_CASE("an example is never a hub: not added, not made in, not listed", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const fs::path root = kHome / "hub-safe-examples";
  fs::remove_all(root);
  const fs::path example = root / "group" / "pump";
  fs::create_directories(example / ".paperboat");
  fs::create_directories(example / "sub");
  std::ofstream(example / "example.toml") << "name = \"Pump\"\n";
  std::ofstream(example / ".paperboat" / "hub.toml") << "id = \"hexample\"\nname = \"Pump\"\n";
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_EXAMPLES_DIR", root.string()}};

  const auto add = cli({"hub", "add", example.string()}, {}, env);
  CHECK(add.exit_code == 2);
  CHECK_THAT(add.stderr_text, ContainsSubstring("is the example group/pump"));
  CHECK_THAT(add.stderr_text, ContainsSubstring("paperboat example copy"));
  const auto made = cli({"hub", "new", "Mine", "--in", (example / "sub").string()}, {}, env);
  CHECK(made.exit_code == 2);
  CHECK_THAT(made.stderr_text, ContainsSubstring("read-only"));
  CHECK_FALSE(fs::exists(example / "sub" / ".paperboat"));
  CHECK(json::parse(cli({"hub", "list", "--json"}, {}, env).stdout_text).empty());

  // a list written by a version that took them in: the example is not shown, a hub of the user's is
  const HubFx mine = make_hub("examples-mine");
  std::ofstream(kHome / "hubs.toml", std::ios::app) << "\n[[hub]]\nid = \"hexample\"\npath = \"" << example.string() << "\"\nplace = \"local\"\n";
  const json list = json::parse(cli({"hub", "list", "--json"}, {}, env).stdout_text);
  REQUIRE(list.size() == 1);
  CHECK(list[0]["id"] == mine.id);
  CHECK(cli({"hub", "show", "hexample", "--json"}, {}, env).exit_code == 2);

  // a copy of one is the user's, and a hub
  const fs::path copy = root / "my-copy";
  fs::create_directories(copy / ".paperboat");
  std::ofstream(copy / "example.toml") << "name = \"Pump\"\n";
  std::ofstream(copy / ".paperboat" / "hub.toml") << "id = \"hcopy\"\nname = \"My copy\"\n";
  CHECK(cli({"hub", "add", copy.string()}, {}, env).ok());
}

TEST_CASE("hub show and list are JSON whatever bytes a file's name holds", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx h = make_hub("latin1");
  put(h.dir / "fine.md", "x\n");
  const std::string odd = std::string("caf\xE9 \xFF\xFE.md");  // Latin-1, not UTF-8
  {
    std::ofstream out(h.dir / odd);
    if (!out) SKIP("this file system takes no name that isn't UTF-8");
    out << "latin one\n";
  }
  const auto shown = cli({"hub", "show", h.id, "--limit", "100", "--json"});
  INFO(shown.stderr_text);
  REQUIRE(shown.ok());
  const json s = json::parse(shown.stdout_text);  // valid JSON
  CHECK(s["holds"]["files"] == 2);
  bool saw_odd = false;
  for (const auto& r : s["recent"])
    if (r["path"].get<std::string>().find(".md") != std::string::npos && r["path"] != "fine.md") saw_odd = true;
  CHECK(saw_odd);
  // a conflict copy with such a name is listed, in the list too
  const std::string conflict = std::string("note \xE9 (conflicted copy).md");
  put(h.dir / conflict, "x\n");
  const auto listed = cli({"hub", "list", "--json"});
  INFO(listed.stderr_text);
  REQUIRE(listed.ok());
  const json l = json::parse(listed.stdout_text);
  REQUIRE(l.size() == 1);
  CHECK(l[0]["notes"] == 3);
  CHECK(l[0]["conflicts"].size() == 1);
  CHECK(cli({"hub", "show", h.id}).ok());  // the text too
}

TEST_CASE("a hub.toml that isn't strict TOML but Malachite reads is read, and said so, not 'can't find the folder'", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const fs::path dir = kHome / "hub-safe-lenient";
  fs::remove_all(dir);
  fs::create_directories(dir / ".paperboat");
  // a value TOML refuses (unquoted text), a comment after a quoted one; the table after them is as it was written
  std::ofstream(dir / ".paperboat" / "hub.toml") << "# mine\nid = \"hlenient\"\nname = Lab Notes\nauthor = \"Ada\" # who\nkeep = \"90d\"\n\n[packages]\ninherit_user = false\n";
  put(dir / "one.md", "x\n");
  const auto added = cli({"hub", "add", dir.string()});
  INFO(added.stderr_text);
  REQUIRE(added.ok());
  const json l = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(l.size() == 1);
  CHECK(l[0]["name"] == "Lab Notes");
  CHECK_FALSE(l[0].contains("missing"));
  CHECK(l[0]["notes"] == 1);
  CHECK_THAT(l[0]["notice"].get<std::string>(), ContainsSubstring("isn't valid TOML"));
  CHECK_THAT(cli({"hub", "list"}).stdout_text, !ContainsSubstring("can't find the folder"));
  const json s = json::parse(cli({"hub", "show", "hlenient", "--json"}).stdout_text);
  CHECK(s["keep"] == "90d");
  CHECK(s["author"] == "Ada");
  CHECK_FALSE(s["notice"].get<std::string>().empty());

  // a change rewrites its top-level keys as Malachite does when it saves, and keeps the table after them
  REQUIRE(cli({"hub", "rename", "hlenient", "Lab Notes 2"}).ok());
  const std::string text = slurp(dir / ".paperboat" / "hub.toml");
  const toml::table t = toml::parse(text);  // strict now
  CHECK(t["name"].value_or(std::string()) == "Lab Notes 2");
  CHECK(t["author"].value_or(std::string()) == "Ada");
  CHECK(t["keep"].value_or(std::string()) == "90d");
  CHECK(t["packages"]["inherit_user"].value_or(true) == false);
  CHECK_FALSE(json::parse(cli({"hub", "show", "hlenient", "--json"}).stdout_text).contains("notice"));
}

TEST_CASE("hub list --no-counts reads no hub's files; a list or a hub that shows counts still has them", "[cli][hub-cli]") {
  const HubSlate slate;
  const HubFx h = make_hub("counted", "Furuta Lab");
  const HubFx other = make_hub("other", "Pendulum Bench");
  put(h.dir / "fine.md", "x\n");
  put(h.dir / "fine (conflicted copy).md", "x\n");

  const auto quick = cli({"hub", "list", "--json", "--no-counts"});
  INFO(quick.stderr_text);
  REQUIRE(quick.ok());
  const json q = json::parse(quick.stdout_text);
  REQUIRE(q.size() == 2);
  for (const auto& one : q) {
    CHECK_FALSE(one.contains("notes"));
    CHECK_FALSE(one.contains("conflicts"));
    CHECK(one.contains("trusted"));  // what hub.toml and the list say is all there
  }

  const json full = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  const json& counted = full[0]["id"] == h.id ? full[0] : full[1];
  CHECK(counted["notes"] == 2);
  CHECK(counted["conflicts"].size() == 1);
  CHECK_THAT(cli({"hub", "list"}).stdout_text, ContainsSubstring("1 conflict copy"));

  // one hub named: its counts are read, as before
  CHECK(json::parse(cli({"hub", "show", h.id, "--json"}).stdout_text)["conflicts"].size() == 1);
  const json removal = json::parse(cli({"hub", "remove", h.id, "--dry-run", "--json"}).stdout_text);
  CHECK(removal["hub"]["notes"] == 2);
  CHECK(removal["hub"]["conflicts"].size() == 1);
  const json renamed = json::parse(cli({"hub", "rename", h.id, "Furuta Rig", "--json"}).stdout_text);
  CHECK(renamed["notes"] == 2);
  CHECK(renamed["conflicts"].size() == 1);
  const json moved = json::parse(cli({"hub", "move", h.id, (h.base / "moved").string(), "--json"}).stdout_text);
  CHECK(moved["notes"] == 2);
  CHECK(moved["conflicts"].size() == 1);
}

TEST_CASE("a registered folder that is there and has no hub settings isn't a hub; one that is gone is missing", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const HubFx old = make_hub("old-name", "Old Lab");    // a hub made before the settings moved to .paperboat/
  const HubFx gone = make_hub("gone-folder", "Gone Lab");  // a folder moved away by hand
  fs::rename(old.dir / ".paperboat", old.dir / ".malachite");
  fs::rename(gone.dir, gone.base / "elsewhere");

  const json list = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(list.size() == 2);
  const json &was = list[0]["id"] == old.id ? list[0] : list[1], &away = list[0]["id"] == gone.id ? list[0] : list[1];
  // the folder is there: it isn't a hub (notHub says why); `missing` stays, as every app reads it to know a hub can't be used
  CHECK(was["notHub"] == true);
  CHECK(was["missing"] == true);
  CHECK_FALSE(was.contains("notes"));
  CHECK(was["name"] == "Old Lab");  // its settings can't be read: the name it had when they could
  // the folder is gone: missing, and not said to be anything else
  CHECK(away["missing"] == true);
  CHECK_FALSE(away.contains("notHub"));
  CHECK_FALSE(away.contains("problem"));

  const std::string words = cli({"hub", "list"}).stdout_text;
  CHECK_THAT(words, ContainsSubstring("isn't a hub: no .paperboat/hub.toml"));
  CHECK_THAT(words, ContainsSubstring("can't find the folder"));
  // one line each: the folder that is there never says "can't find"
  std::istringstream lines(words);
  for (std::string line; std::getline(lines, line);) {
    if (line.find("hub-safe-old-name") != std::string::npos) CHECK_THAT(line, !ContainsSubstring("can't find"));
    if (line.find("hub-safe-gone-folder") != std::string::npos) CHECK_THAT(line, !ContainsSubstring("isn't a hub"));
  }

  // every verb that needs the hub says which it is, in words and in --json
  for (const char* verb : {"show", "history", "config"}) {
    INFO(verb);
    const auto r = cli({"hub", verb, old.id});
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("is not a hub"));
    CHECK_THAT(r.stderr_text, !ContainsSubstring("can't find"));
    const json j = json::parse(cli({"hub", verb, old.id, "--json"}).stdout_text);
    CHECK(j["notHub"] == true);
    CHECK(j["missing"] == true);  // as in the list: unusable; notHub says why, and is read first
    CHECK_THAT(j["error"].get<std::string>(), ContainsSubstring("is not a hub"));

    const auto m = cli({"hub", verb, gone.id});
    CHECK(m.exit_code == 2);
    CHECK_THAT(m.stderr_text, ContainsSubstring("can't find"));
    CHECK_THAT(m.stderr_text, !ContainsSubstring("is not a hub"));
    const json mj = json::parse(cli({"hub", verb, gone.id, "--json"}).stdout_text);
    CHECK(mj["missing"] == true);
    CHECK_FALSE(mj.contains("notHub"));
  }
  const auto rename = cli({"hub", "rename", old.id, "New name"});
  CHECK(rename.exit_code == 2);
  CHECK_THAT(rename.stderr_text, ContainsSubstring("is not a hub"));

  // it can be taken off the list; a folder that is gone is pointed at where it is now
  CHECK(cli({"hub", "remove", old.id}).ok());
  CHECK(cli({"hub", "move", gone.id, (gone.base / "elsewhere").string()}).ok());
  const json after = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(after.size() == 1);
  CHECK_FALSE(after[0].contains("missing"));
  CHECK_FALSE(after[0].contains("notHub"));
}

TEST_CASE("a hub whose hub.toml can't be read, or is empty, is no plain folder: every verb says why and writes nothing (#751)", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  HubFx h = make_hub("unread");
  h.dir = fs::canonical(h.dir);  // as the commands name it: a Mac's folder for temporary files is reached through a link
  const fs::path file = h.dir / ".paperboat" / "hub.toml";
  const std::string text = slurp(file);
  struct How {
    const char *what, *why;
    std::function<void()> spoil;
  };
  std::vector<How> all = {{"empty", "the file is empty", [&] { std::ofstream(file, std::ios::trunc) << "\n"; }}};
  if (::getuid() != 0) {  // nothing is closed to root
    all.push_back({"no access", "permission is denied", [&] { fs::permissions(file, fs::perms::none); }});
    all.push_back({"no access to .paperboat", "permission is denied", [&] { fs::permissions(file.parent_path(), fs::perms::none); }});
  }
  for (const auto& how : all) {
    INFO(how.what);
    const std::string list_was = slurp(kHome / "hubs.toml");
    how.spoil();
    const json l = json::parse(cli({"hub", "list", "--json"}).stdout_text);
    REQUIRE(l.size() == 1);
    CHECK(l[0]["missing"] == true);
    CHECK_FALSE(l[0].contains("notHub"));
    CHECK(l[0].value("problem", "") == "can't read " + file.string() + ": " + how.why);

    const std::string dir = h.dir.string();
    for (const auto& args : std::vector<std::vector<std::string>>{{"hub", "show", h.id},
                                                                  {"hub", "show", dir},
                                                                  {"hub", "add", dir},
                                                                  {"hub", "new", "Another", "--in", dir},
                                                                  {"hub", "config", h.id, "keep", "90d"},
                                                                  {"hub", "rename", h.id, "Another"},
                                                                  {"hub", "history", h.id},
                                                                  {"package", "check", dir}}) {
      const auto r = cli(args);
      INFO(args[0] << " " << args[1] << ": " << r.stdout_text << r.stderr_text);
      CHECK(r.exit_code == 2);
      CHECK_THAT(r.stderr_text, ContainsSubstring(file.string()));
      CHECK_THAT(r.stderr_text, ContainsSubstring(how.why));
      CHECK_THAT(r.stderr_text, !ContainsSubstring("a hub"));  // neither "is not a hub" nor "is a hub already"
    }

    if (::getuid() != 0) {
      fs::permissions(file.parent_path(), fs::perms::owner_all);
      fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    }
    CHECK(slurp(file) == (std::string(how.what) == "empty" ? "\n" : text));  // nothing written over it
    CHECK(slurp(kHome / "hubs.toml") == list_was);
    std::ofstream(file, std::ios::trunc) << text;
    CHECK(json::parse(cli({"hub", "show", h.id, "--json"}).stdout_text)["id"] == h.id);  // readable again: the hub as it was
  }
}

TEST_CASE("a hub id that isn't one never reaches a path or Git", "[cli][hub-cli][hub-safe]") {
  const HubSlate slate;
  const fs::path dir = kHome / "hub-safe-badid";
  fs::remove_all(dir);
  fs::create_directories(dir / ".paperboat");
  std::ofstream(dir / ".paperboat" / "hub.toml") << "id = \"../../escaped\"\nname = \"Bad\"\n";
  const auto added = cli({"hub", "add", dir.string()});
  CHECK(added.exit_code == 2);
  CHECK_THAT(added.stderr_text, ContainsSubstring("invalid hub id"));

  // listed by hand (an older list, a copied one): shown as unreadable, not found as a folder that isn't there, and no verb builds a path from it
  std::ofstream(kHome / "hubs.toml") << "[[hub]]\nid = \"hsafe\"\npath = \"" << dir.string() << "\"\nplace = \"local\"\n";
  const json l = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(l.size() == 1);
  CHECK(l[0]["missing"] == true);  // unusable, as every app reads it; problem says why
  CHECK_THAT(l[0]["problem"].get<std::string>(), ContainsSubstring("invalid hub id"));
  for (const char* verb : {"history", "show"}) {
    const auto r = cli({"hub", verb, "hsafe"});
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring("invalid hub id"));
  }
  const auto restore = cli({"hub", "restore", "hsafe", "abcdef1"});
  CHECK(restore.exit_code == 2);
  CHECK_FALSE(fs::exists(kHome.parent_path() / "escaped"));
  CHECK_FALSE(fs::exists(kHome / "escaped"));
  CHECK_FALSE(fs::exists(kHome / "hubs" / ".." / ".." / "escaped"));
  // a hub in a folder that exists, in a hubs.toml whose id isn't one
  const fs::path ok_dir = kHome / "hub-safe-badid-list";
  fs::remove_all(ok_dir);
  fs::create_directories(ok_dir / ".paperboat");
  std::ofstream(ok_dir / ".paperboat" / "hub.toml") << "id = \"hfine\"\nname = \"Fine\"\n";
  std::ofstream(kHome / "hubs.toml") << "[[hub]]\nid = \"../x\"\npath = \"" << ok_dir.string() << "\"\nplace = \"local\"\n";
  const json l2 = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(l2.size() == 1);
  CHECK(l2[0].contains("problem"));
}

TEST_CASE("native paperboat hub CLI: lifecycle, history/restore, and #732 read-only overview", "[cli][hub-cli]") {
  const fs::path base = kHome / "native-hub-test", dir = base / "my-lab", moved = base / "my-lab-moved";
  fs::remove_all(base);
  fs::create_directories(base);

  // hub new creates .paperboat/hub.toml and registers in hubs.toml
  const auto made = json::parse(cli({"hub", "new", "My Lab", "--in", dir.string(), "--json"}).stdout_text);
  REQUIRE(fs::is_regular_file(dir / ".paperboat" / "hub.toml"));
  CHECK(made["name"] == "My Lab");
  CHECK_FALSE(made["id"].get<std::string>().empty());

  // Empty hub overview: all zeros, recent empty (distinct from missing hub)
  const auto empty = json::parse(cli({"hub", "show", made["id"].get<std::string>(), "--json"}).stdout_text);
  CHECK(empty["fileTypes"] == json{{"notes", 0}, {"models", 0}, {"runs", 0}, {"media", 0}, {"others", 0}});
  CHECK(empty["holds"]["files"] == 0);
  CHECK(empty["recent"] == json::array());

  // Missing hub returns non-zero (never confused with empty hub)
  CHECK(cli({"hub", "show", "nonexistent-hub-id", "--json"}).exit_code == 2);

  // Populate files covering all 5 #732 categories, nested runs/, .diagram.svg, .tmp, ignored, dotfile
  fs::create_directories(dir / "notes");
  fs::create_directories(dir / "runs" / "r1");
  fs::create_directories(dir / "sub" / "runs" / "r2");
  fs::create_directories(dir / ".paperboat" / "simplicial");
  std::ofstream(dir / "notes" / "intro.md") << "# Intro\n";
  std::ofstream(dir / "pump.mo") << "model Pump end Pump;\n";
  std::ofstream(dir / "flow.psf") << "{}\n";
  std::ofstream(dir / "unit.pst") << "pst\n";
  std::ofstream(dir / "spec.pss") << "pss\n";
  std::ofstream(dir / "arch.diagram.svg") << "<svg/>\n";
  std::ofstream(dir / "shot.png") << "png\n";
  std::ofstream(dir / "clip.mp4") << "mp4\n";
  std::ofstream(dir / "audio.flac") << "flac\n";
  std::ofstream(dir / "script.jl") << "1+1\n";
  std::ofstream(dir / "runs" / "r1" / "summary.md") << "runs beats notes\n";
  std::ofstream(dir / "sub" / "runs" / "r2" / "plot.png") << "runs beats media\n";
  std::ofstream(dir / "result.pbr") << "pbr\n";
  std::ofstream(dir / "scratch.tmp") << "excluded\n";
  std::ofstream(dir / "notes" / ".intro.md.writing") << "123-4";  // a program writes intro.md now (paperboat::files::Hold)
  std::ofstream(dir / ".paperboat" / "simplicial" / "state.json") << "{}\n";

  // Ignore pattern & config round-trip
  REQUIRE(cli({"hub", "config", made["id"].get<std::string>(), "ignore", "ignored_dir/"}).ok());
  fs::create_directories(dir / "ignored_dir");
  std::ofstream(dir / "ignored_dir" / "skip.md") << "ignored\n";

  const std::string before_toml = slurp(dir / ".paperboat" / "hub.toml");
  const auto ov = json::parse(cli({"hub", "show", made["id"].get<std::string>(), "--limit", "5", "--json"}).stdout_text);
  // hub show is strictly read-only: hub.toml unchanged and no .gitignore created
  CHECK(slurp(dir / ".paperboat" / "hub.toml") == before_toml);
  CHECK_FALSE(fs::exists(dir / ".gitignore"));

  const auto& ft = ov["fileTypes"];
  CHECK(ft == json{{"notes", 1}, {"models", 4}, {"runs", 3}, {"media", 4}, {"others", 1}});
  const std::size_t sum = ft["notes"].get<std::size_t>() + ft["models"].get<std::size_t>() + ft["runs"].get<std::size_t>() +
                          ft["media"].get<std::size_t>() + ft["others"].get<std::size_t>();
  CHECK(sum == ov["holds"]["files"].get<std::size_t>());
  CHECK(ov["holds"]["files"] == 13);
  CHECK(ov["holds"]["runs"] == 1);  // runs/r1, the one straight under runs/ at the root: not the 3 files of the Runs slice
  CHECK(ov["recent"].size() == 5);  // --limit 5 honored

  // Rename, config get/set, list
  REQUIRE(cli({"hub", "rename", made["id"].get<std::string>(), "Pump Study"}).ok());
  const auto listed = json::parse(cli({"hub", "list", "--json"}).stdout_text);
  REQUIRE(listed.size() == 1);
  CHECK(listed[0]["name"] == "Pump Study");
  CHECK(listed[0]["notes"] == 3);  // the names ending .md, as Malachite's list counts them (ignore and runs/ are the overview's)

  // history and restore, through the verbs: versions made as an app's server makes them, read and put back
  {
    const HubFx fx{base, dir, made["id"].get<std::string>(), "Pump Study"};
    const std::string v1 = save_version(fx, "Before the edit");
    put(dir / "notes" / "intro.md", "# Intro, edited\n");
    const std::string v2 = save_version(fx, "After the edit");
    const json vs = versions_of(fx);
    REQUIRE(vs.size() == 2);
    CHECK(vs[0]["id"] == v2);
    CHECK(vs[0]["what"] == "After the edit");
    CHECK(vs[1]["id"] == v1);
    const auto back = cli({"hub", "restore", fx.id, v1, "notes/intro.md", "--json"});
    INFO(back.stderr_text);
    REQUIRE(back.ok());
    CHECK(slurp(dir / "notes" / "intro.md") == "# Intro\n");
    CHECK(versions_of(fx).size() == 3);
    CHECK(hub_git(fx, {"log", "--name-only", "--format="}).stdout_text.find(".writing") == std::string::npos);
    CHECK(fs::exists(dir / "notes" / ".intro.md.writing"));
  }

  // Move and remove
  REQUIRE(cli({"hub", "move", made["id"].get<std::string>(), moved.string()}).ok());
  CHECK(fs::is_regular_file(moved / ".paperboat" / "hub.toml"));
  CHECK_FALSE(fs::exists(dir));
  REQUIRE(cli({"hub", "remove", made["id"].get<std::string>()}).ok());
  CHECK(json::parse(cli({"hub", "list", "--json"}).stdout_text).empty());
  CHECK(fs::is_regular_file(moved / ".paperboat" / "hub.toml"));  // files stay on disk

  // Add back
  REQUIRE(cli({"hub", "add", moved.string()}).ok());
  CHECK(json::parse(cli({"hub", "list", "--json"}).stdout_text).size() == 1);
  REQUIRE(cli({"hub", "remove", made["id"].get<std::string>()}).ok());
}

// Whether the tests' own disk takes `A` and `a` for one name, as a Mac's does.
bool one_case() {
  static const bool is = [] {
    put(kHome / "one-case", "");
    return fs::exists(kHome / "ONE-CASE");
  }();
  return is;
}

TEST_CASE("hub history and restore: a note or a folder renamed only in case goes on by its new name", "[cli][hub-cli][hub-safe]") {
  if (!one_case()) SKIP("this disk has tank.md and Tank.md as two files");
  const HubSlate slate;
  const HubFx h = make_hub("case-rename");
  const std::vector<std::string> was = {"tank.md", "\u00e9t\u00e9.md", "runs/a.md"}, now = {"Tank.md", "\u00c9t\u00e9.md", "Runs/a.md"};
  const auto write = [&](const std::vector<std::string>& names, const std::string& text) {
    for (const auto& n : names) put(h.dir / n, n.substr(n.size() - 4) + text);
  };
  const auto files = [&] {
    std::set<std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(h.dir))
      if (const std::string rel = fs::relative(e.path(), h.dir).generic_string(); e.is_regular_file() && !rel.starts_with(".paperboat/")) out.insert(rel);
    return out;
  };
  // what the newest version holds of the hub's files
  const auto versioned = [&] {
    std::set<std::string> out;
    std::istringstream in(hub_git(h, {"-c", "core.quotepath=false", "ls-tree", "-r", "--name-only", "HEAD"}).stdout_text);
    for (std::string l; std::getline(in, l);)
      if (!l.starts_with(".paperboat/")) out.insert(l);
    return out;
  };
  write(was, "one\n");
  put(h.dir / "seed.md", "1\n");
  const std::string first = save_version(h, "First");
  for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{{was[0], now[0]}, {was[1], now[1]}, {"runs", "Runs"}}) {
    fs::rename(h.dir / from, h.dir / "on its way");
    fs::rename(h.dir / "on its way", h.dir / to);
  }
  write(now, "two\n");
  put(h.dir / "seed.md", "2\n");
  // a restore of another file makes a version of what is there first
  REQUIRE(cli({"hub", "restore", h.id, first, "seed.md"}).ok());
  CHECK(versioned() == std::set<std::string>{now[0], now[1], now[2], "seed.md"});
  const std::string renamed = versions_of(h)[1]["id"].get<std::string>();
  for (const auto& n : now) {
    INFO(n);
    CHECK(versions_of(h, n).size() == 1);
    put(h.dir / n, "three\n");
    CHECK(cli({"hub", "restore", h.id, renamed, n}).ok());
    CHECK(slurp(h.dir / n) == n.substr(n.size() - 4) + "two\n");
  }
  // the hub as it was before the rename: the texts come back, and no note goes or is there twice
  const auto back = cli({"hub", "restore", h.id, first});
  INFO(back.stderr_text);
  REQUIRE(back.ok());
  for (const auto& n : now) CHECK(slurp(h.dir / n) == n.substr(n.size() - 4) + "one\n");
  CHECK(files().size() == 4);
  CHECK(versioned().size() == 4);
}

// The hub's disk as a case of hub-ignore.json has it: its settings are there by another name too where `A` and `a` are one.
// False: this disk can't be so.
bool disk_as(const fs::path& hub, const json& c) {
  if (one_case()) return c.value("folds", true);
  const fs::path other = hub / ".paperboat" / "HUB.TOML";
  if (c.value("folds", false)) put(other, "");
  else fs::remove(other);
  return true;
}

// The one rule of `ignore`: the table Malachite's ignoreTest and @paperboat/client's hubIgnoreTest are held to as well
TEST_CASE("hub show leaves out what tests/data/hub-ignore.json says each ignore pattern does", "[cli][hub-cli]") {
  std::ifstream in(fs::path(PAPERBOAT_SOURCE_DIR) / "tests" / "data" / "hub-ignore.json");
  const json table = json::parse(in);
  const fs::path base = kHome / "hub-ignore";
  std::error_code ec;
  fs::remove_all(base, ec);
  int n = 0;
  for (const auto& c : table["cases"]) {
    const std::string patterns = c["patterns"].get<std::string>(), path = c["path"].get<std::string>();
    INFO(c["why"].get<std::string>() << ": " << patterns << " · " << path);
    const fs::path hub = base / std::to_string(n++);
    fs::create_directories(hub / ".paperboat");
    std::ofstream(hub / ".paperboat" / "hub.toml") << "id = \"hignore\"\nname = \"Furuta Lab\"\nignore = " << c["patterns"].dump() << "\n";
    fs::create_directories((hub / path).parent_path());
    std::ofstream(hub / path) << "x";
    if (!disk_as(hub, c)) continue;
    const auto shown = cli({"hub", "show", hub.string(), "--json"});
    INFO(shown.stderr_text);
    REQUIRE(shown.ok());
    const json overview = json::parse(shown.stdout_text);
    std::vector<std::string> counted;
    for (const auto& row : overview["recent"]) counted.push_back(row["path"].get<std::string>());
    CHECK(counted == (c["leftOut"].get<bool>() ? std::vector<std::string>{} : std::vector<std::string>{path}));
  }
}

// The same table for the versions: a restore makes one of the hub as it is first
TEST_CASE("hub restore's version leaves out what tests/data/hub-ignore.json says each ignore pattern does", "[cli][hub-cli]") {
  const HubSlate slate;
  const HubFx h = make_hub("ignore");
  put(h.dir / "seed.md", "one\n");
  const std::string first = save_version(h, "First");
  int n = 0;
  // the files of the hub's last version, after a restore of seed.md: its own and seed.md left aside
  const auto versioned = [&] {
    put(h.dir / "seed.md", std::to_string(++n) + "\n");
    const auto r = cli({"hub", "restore", h.id, first, "seed.md"});
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    return hub_git_sh(h, "git ls-tree -r -z --name-only HEAD | tr '\\0' '\\n' | grep -vixF -e seed.md -e .paperboat/hub.toml || true");
  };
  const auto leave_out = [&](const std::string& patterns) { REQUIRE(cli({"hub", "config", h.id, "ignore", patterns}).ok()); };
  std::ifstream in(fs::path(PAPERBOAT_SOURCE_DIR) / "tests" / "data" / "hub-ignore.json");
  const json table = json::parse(in);
  for (const auto& c : table["cases"]) {
    const std::string patterns = c["patterns"].get<std::string>(), path = c["path"].get<std::string>();
    INFO(c["why"].get<std::string>() << ": " << patterns << " · " << path);
    if (!disk_as(h.dir, c)) continue;
    leave_out(patterns);
    put(h.dir / path, "x");
    CHECK(versioned() == (c["leftOut"].get<bool>() ? "" : path));
    fs::remove_all(h.dir / path.substr(0, path.find('/')));
  }
  // the hub's disk counts, not the one its history is on, where Git found one name for both
  if (disk_as(h.dir, {{"folds", false}})) {
    REQUIRE(hub_git(h, {"config", "core.ignorecase", "true"}).ok());
    leave_out("A.txt");
    put(h.dir / "a.txt", "x");
    CHECK(versioned() == "a.txt");
    fs::remove(h.dir / "a.txt");
  }
  // an accent that is a character of its own, as a Mac writes it: Git there has it as one with its letter, and so has the hub
  const std::string apart = "cafe\u0301.md";
  for (const char* patterns : {"caf?.md", "caf\u00e9.md"}) {
    INFO(patterns);
    leave_out(patterns);
    put(h.dir / apart, "x");
    const auto shown = cli({"hub", "show", h.dir.string(), "--json"});
    REQUIRE(shown.ok());
    const json overview = json::parse(shown.stdout_text);
    const bool counted = std::ranges::any_of(overview["recent"], [](const json& row) { return row["path"].get<std::string>().starts_with("caf"); });
    CHECK(versioned().empty() == !counted);
#ifdef __APPLE__
    CHECK_FALSE(counted);
#else
    CHECK(counted);
#endif
    fs::remove(h.dir / apart);
  }
  // a file that has versions already is in no new one, and its old ones stay
  leave_out("*.tmp");
  put(h.dir / "données" / "café.md", "x");
  CHECK(versioned() == "données/café.md");
  const std::string had = hub_git_sh(h, "git rev-parse HEAD");
  leave_out("donn?es/");
  CHECK(versioned().empty());
  CHECK(slurp(h.dir / "données" / "café.md") == "x");
  CHECK(hub_git_sh(h, "git show " + had + ":données/café.md") == "x");
}

// tests/data/hub-overview.json: one small hub and the overview this command gives of it. The fixture says how the tree is built and what
// is asked, in its `about`.
TEST_CASE("hub show: the overview of tests/data/hub-overview.json", "[cli][hub-cli]") {
  std::ifstream in(PAPERBOAT_SOURCE_DIR "/tests/data/hub-overview.json");
  const json fx = json::parse(in);
  const fs::path hub = kHome / "overview-fixture";
  fs::remove_all(hub);
  fs::create_directories(hub / ".paperboat");
  std::ofstream(hub / ".paperboat" / "hub.toml") << fx["hub"]["toml"].get<std::string>();
  const long long start = static_cast<long long>(std::time(nullptr));  // the clock's start, whole seconds
  const auto set_time = [](const fs::path& file, long long sec, long nsec) {
    const timespec at[2] = {{static_cast<time_t>(sec), nsec}, {static_cast<time_t>(sec), nsec}};
    return ::utimensat(AT_FDCWD, file.c_str(), at, 0) == 0;
  };
  const auto put = [&](const std::string& rel, const std::string& text) {
    fs::create_directories((hub / rel).parent_path());
    std::ofstream(hub / rel, std::ios::binary) << text;
  };
  // 2026-11-21T09:30:00.250Z as seconds and nanoseconds since 1970
  const auto parse = [](const std::string& at) {
    std::tm tm{};
    int ms = 0;
    REQUIRE(std::sscanf(at.c_str(), "%d-%d-%dT%d:%d:%d.%dZ", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec, &ms) == 7);
    tm.tm_year -= 1900, tm.tm_mon -= 1;
    return std::pair<long long, long>{::timegm(&tm), ms * 1000000L};
  };
  for (const auto& f : fx["files"]) {
    const std::string rel = f["path"];
    put(rel, f.contains("text") ? f["text"].get<std::string>() : std::string(f["size"].get<std::size_t>(), 'x'));
    if (f.contains("mtimeSeconds")) {  // a time past what a Date holds, when the file system keeps it; else the fallback, which is no date a list shows either
      const auto [sec, nsec] = parse(f["fallbackMtime"]);
      struct stat st{};
      if (!set_time(hub / rel, f["mtimeSeconds"].get<long long>(), 0) || ::stat((hub / rel).c_str(), &st) != 0 || st.st_mtime != f["mtimeSeconds"].get<long long>())
        REQUIRE(set_time(hub / rel, sec, nsec));
    } else if (f.contains("mtimeFromNowSeconds")) {
      REQUIRE(set_time(hub / rel, start + f["mtimeFromNowSeconds"].get<long long>(), 0));
    } else {
      const auto [sec, nsec] = parse(f["mtime"]);
      REQUIRE(set_time(hub / rel, sec, nsec));
    }
  }
  for (const auto& b : fx["bulk"]) {
    const auto [sec, nsec] = parse(b["mtime"]);
    for (int i = 0; i < b["count"].get<int>(); ++i) {
      char name[16];
      std::snprintf(name, sizeof(name), "f%03d", i);
      const std::string rel = b["dir"].get<std::string>() + "/" + name + "." + b["ext"].get<std::string>();
      put(rel, std::string(b["size"].get<std::size_t>(), 'x'));
      REQUIRE(set_time(hub / rel, sec + i * b["stepSeconds"].get<long long>(), nsec));
    }
  }
  for (const auto& folder : fx["folders"]) fs::create_directories(hub / folder.get<std::string>());
  for (const auto& link : fx["links"]) fs::create_symlink(link["to"].get<std::string>(), hub / link["path"].get<std::string>());
  std::vector<fs::path> shut;
  for (const auto& folder : fx["unreadable"]) {
    const fs::path dir = hub / folder.get<std::string>();
    fs::permissions(dir, fs::perms::none);
    if (std::error_code ec; fs::directory_iterator(dir, ec), !ec) {  // a user that reads it anyway (root) leaves nothing to skip: take it out
      fs::permissions(dir, fs::perms::owner_all);
      fs::remove_all(dir);
    } else {
      shut.push_back(dir);
    }
  }

  // a modifiedAt of {fromNowSeconds} is the clock's start plus that
  const auto iso = [](long long sec) {
    char text[32];
    const std::time_t t = static_cast<std::time_t>(sec);
    std::tm tm{};
    ::gmtime_r(&t, &tm);
    std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S.000Z", &tm);
    return std::string(text);
  };
  json want_recent = fx["expected"]["recent"];
  for (auto& row : want_recent)
    if (row["modifiedAt"].is_object()) row["modifiedAt"] = iso(start + row["modifiedAt"]["fromNowSeconds"].get<long long>());
  const auto show = [&](const json& ask) {
    std::vector<std::string> args = {"hub", "show", hub.string(), "--json"};
    if (!ask.is_null()) args.insert(args.end(), {"--limit", std::to_string(ask.get<int>())});
    return cli(args);
  };

  const auto r = show(nullptr);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const json got = json::parse(r.stdout_text), &want = fx["expected"];
  CHECK(got["holds"]["files"] == want["files"]);
  CHECK(got["holds"]["bytes"] == want["bytes"]);
  CHECK(got["holds"] == want["holds"]);  // the totals line only: no category repeated in it
  CHECK(got["fileTypes"] == want["fileTypes"]);
  CHECK(got["recent"] == want_recent);
  for (const auto& limit : fx["limits"]) {
    const auto some = show(limit["ask"]);
    REQUIRE(some.ok());
    const json rows = json::parse(some.stdout_text)["recent"];
    INFO("limit " << limit["ask"].dump());
    CHECK(rows.size() == limit["rows"].get<std::size_t>());
    for (std::size_t i = 0; i < rows.size() && i < want_recent.size(); ++i) CHECK(rows[i] == want_recent[i]);
  }
  for (const auto& dir : shut) fs::permissions(dir, fs::perms::owner_all);
  fs::remove_all(hub);
}

// ── review of pb#278: pre-releases, an update cut short, restoring offline, project add-ons ──

TEST_CASE("package update skips pre-release tags unless --pre", "[cli][package-install]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("uppre", kKit);
  tag_folder(dir, "v1.0.0");
  const std::string url = "file://" + dir.string();
  REQUIRE(cli({"package", "install", "--from", url + "@v1.0.0"}).ok());
  set_version(dir, "uppre", "1.1.0-beta.1", kKit);
  tag_folder(dir, "v1.1.0-beta.1");
  auto r = cli({"package", "update", "uppre"});
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("uppre 1.0.0 is the newest"));
  r = cli({"package", "update", "uppre", "--pre"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed()[0]["version"] == "1.1.0-beta.1");
  REQUIRE(cli({"package", "remove", "uppre"}).ok());
  remove_app("demo");
}

TEST_CASE("an update cut short (killed after the old version went) is found by doctor and put right by the next command", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("upkill", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  set_version(dir, "upkill", "1.1.0", kKit);
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kit-a"}])";
  const auto killed = cli({"package", "update", "upkill"}, {}, {{"PAPERBOAT_TEST_DIE_AFTER", "update-remove"}});
  CHECK(killed.exit_code != 0);
  // the old one went, the new one never came (read from the record: any package command would put it right)
  const auto* left = toml::parse_file((kHome / "packages" / "installed.toml").string())["package"].as_array();
  CHECK((!left || left->empty()));
  auto d = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  std::string all;
  for (const auto& p : d["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("an update of upkill 1.0.0 → 1.1.0 was cut short"));
  const auto r = cli({"package", "list", "--json"});  // any package command puts it right
  INFO(r.stderr_text);
  CHECK_THAT(r.stderr_text, ContainsSubstring("upkill 1.0.0 is back"));
  const auto pk = json::parse(r.stdout_text);
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["version"] == "1.0.0");
  CHECK(pk[0]["source"] == fs::absolute(dir).string());
  CHECK(record("kit-a")["owner"] == "upkill");
  CHECK(json::parse(cli({"package", "doctor", "--json"}).stdout_text)["problems"].empty());
  REQUIRE(cli({"package", "remove", "upkill"}).ok());
  remove_app("demo");
}

TEST_CASE("a package command while an update runs leaves it be: only a dead update is put right (pb#342)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("uprace", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  set_version(dir, "uprace", "1.1.0", kKit);
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kit-a"}])";
  // the update stops after the old version went, until `go` is there: a slow install, as a real one is
  const fs::path go = kHome / "go", journal = kHome / "packages" / "updating" / "uprace.toml";
  auto update = std::async(std::launch::async, [&] { return cli({"package", "update", "uprace"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", "update-remove:" + go.string()}}); });
  for (int i = 0; i < 200 && !(fs::exists(journal) && toml::parse_file(journal.string())["step"].value_or(std::string()) == "installing"); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  REQUIRE(fs::exists(journal));
  // another package command meanwhile: it lists, and puts nothing right; doctor says nothing is cut short
  const auto listed = cli({"package", "list", "--json"});
  INFO(listed.stderr_text);
  CHECK(listed.ok());
  CHECK_THAT(listed.stderr_text, !ContainsSubstring("cut short"));
  CHECK(fs::exists(journal));
  const auto d = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  for (const auto& p : d["problems"]) CHECK_THAT(p["what"].get<std::string>(), !ContainsSubstring("cut short"));
  std::ofstream(go) << "";
  const auto r = update.get();
  INFO(r.stderr_text);
  CHECK(r.ok());
  // one record, the new version's, and its add-on with it
  const auto pk = json::parse(cli({"package", "list", "--json"}).stdout_text);
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["version"] == "1.1.0");
  CHECK(record("kit-a")["owner"] == "uprace");
  CHECK_FALSE(fs::exists(journal));
  REQUIRE(cli({"package", "remove", "uprace"}).ok());
  remove_app("demo");
}

// QA before 0.3.0 (NEW-1, NEW-2, NEW-3): every command that changes packages or add-ons holds one packages write lock for
// its whole life, so one while another process changes them is refused, in the holder's own words, at either step of an
// update; it never runs beside it (a remove the update then undid; an add-on added while the update had neither the
// package nor the add-on recorded, NEW-3). A command that only reads takes none.
TEST_CASE("a command that changes packages while another one does is refused, naming it: the packages write lock (pb#351, pb#352, NEW-3)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("upbusy", kKit), other = package_folder("upother", "");
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  const fs::path journal = kHome / "packages" / "updating" / "upbusy.toml";
  const std::string running = "paperboat package update upbusy is running; try again when it is done";
  for (const std::string step : {"removing", "installing"}) {
    INFO("held while " << step);
    set_version(dir, "upbusy", step == "removing" ? "1.1.0" : "1.2.0", kKit);
    std::ofstream(kHome / "demo-list.json") << R"([{"name":"kit-a"}])";
    const fs::path go = kHome / ("go-" + step);
    const std::string hold = (step == "removing" ? "update-removing:" : "update-remove:") + go.string();
    auto update = std::async(std::launch::async, [&] { return cli({"package", "update", "upbusy"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", hold}}); });
    for (int i = 0; i < 200 && !(fs::exists(journal) && toml::parse_file(journal.string())["step"].value_or(std::string()) == step); ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    REQUIRE(fs::exists(journal));
    // while installing, neither upbusy nor kit-a is in installed.toml: an add-on add or remove found no package to wait for
    for (const std::vector<std::string>& c : std::vector<std::vector<std::string>>{
             {"package", "remove", "upbusy"}, {"package", "update", "upbusy"}, {"package", "install", "--from", dir.string()}, {"package", "install", "upbusy"}, {"addon", "add", "demo-kit", "kit-a"}, {"addon", "remove", "demo-kit", "kit-a"}, {"package", "install", "--from", other.string()}, {"package", "doctor", "--fix"}}) {
      const auto r = cli(c);
      INFO(c[0] << " " << c[1] << ": " << r.stdout_text << r.stderr_text);
      CHECK(r.exit_code == 2);
      CHECK_THAT(r.stderr_text, ContainsSubstring(running));
      CHECK_THAT(r.stdout_text, !ContainsSubstring("removed"));
    }
    // what only reads goes on: it takes no lock
    for (const std::vector<std::string>& c : std::vector<std::vector<std::string>>{{"package", "list"}, {"package", "doctor"}, {"addon", "list"}}) {
      const auto r = cli(c);
      INFO(c[0] << " " << c[1] << ": " << r.stderr_text);
      CHECK(r.exit_code != 2);
      CHECK_THAT(r.stderr_text, !ContainsSubstring("is running"));
    }
    // the package is in the list all along, said to be updating, though no record has it while the new version goes in;
    // and a dry run of every update names the command that has it (pb#360)
    const std::string from = step == "removing" ? "1.0.0" : "1.1.0", to = step == "removing" ? "1.1.0" : "1.2.0";
    CHECK_THAT(cli({"package", "list"}).stdout_text, ContainsSubstring("upbusy") && ContainsSubstring(from + " → " + to + ", updating now"));
    const auto rows = json::parse(cli({"package", "list", "--json"}).stdout_text);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0]["name"] == "upbusy");
    CHECK(rows[0]["version"] == from);
    CHECK(rows[0].value("updating", "") == to);
    const auto dry = cli({"package", "update", "--dry-run"});
    CHECK(dry.ok());
    CHECK_THAT(dry.stderr_text, ContainsSubstring(running));
    std::ofstream(go) << "";
    const auto r = update.get();
    INFO(r.stderr_text);
    CHECK(r.ok());
  }
  // the updates finished alone: one record, the last version's, its add-on with it; nothing else came in
  const auto pk = json::parse(cli({"package", "list", "--json"}).stdout_text);
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["version"] == "1.2.0");
  CHECK_FALSE(pk[0].contains("updating"));
  CHECK(record("kit-a")["owner"] == "upbusy");
  CHECK(json::parse(cli({"package", "doctor", "--json"}).stdout_text)["problems"].empty());
  // a lock file no one holds (its holder died) blocks nothing
  CHECK(cli({"package", "install", "--from", other.string()}).ok());
  REQUIRE(cli({"package", "remove", "upother"}).ok());
  REQUIRE(cli({"package", "remove", "upbusy"}).ok());
  remove_app("demo");
}

// QA's nit on #353: a command held off by a plain remove was told an update was running. The holder writes what it is.
TEST_CASE("a refusal names the command that holds the packages write lock (NEW-3)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("upnamed", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  const fs::path go = kHome / "go-remove";
  auto remove = std::async(std::launch::async, [&] { return cli({"package", "remove", "upnamed"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", "remove:" + go.string()}}); });
  const fs::path lock = kHome / "packages" / "write.lock";
  for (int i = 0; i < 200 && slurp(lock).find("package remove") == std::string::npos; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const auto r = cli({"addon", "add", "demo-kit", "kit-b"});
  INFO(r.stderr_text);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat package remove upnamed is running; try again when it is done"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("an update"));
  std::ofstream(go) << "";
  CHECK(remove.get().ok());
  CHECK(slurp(lock).empty());  // the holder's words go with it
  remove_app("demo");
}

// QA's NEW-3 left a package recorded with none of its add-ons, and the add-on loose at another version; doctor said
// nothing. It reads what each package asks for from its kept manifest.
TEST_CASE("doctor reports a package whose add-ons aren't recorded, and a loose add-on it asks for at another version (NEW-3)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("upasks", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  // NEW-3's end: the package without its add-on, which was added again by hand, loose, at another version
  const fs::path installed = kHome / "packages" / "installed.toml";
  auto t = toml::parse_file(installed.string());
  auto* rows = t["addon"].as_array();
  REQUIRE(rows);
  rows->clear();
  rows->push_back(toml::table{{"kind", "julia-package"}, {"name", "Crayons"}, {"owner", "loose"}, {"by", "runtime julia"}, {"version", "4.1.1"}, {"source", "General Crayons@4.1.1"}});
  std::ofstream(installed) << t << "\n";
  const fs::path kept = kHome / "packages" / "src" / "upasks" / "1.0.0" / "paperboat-package.toml";
  REQUIRE(fs::exists(kept));
  std::ofstream(kept, std::ios::app) << "\n[[addon]]\nkind = \"julia-package\"\nname = \"Crayons\"\nsource = { registry = \"General\", version = \"4.1.0\" }\n";
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"kit-a"}])";
  const auto d = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  std::string all;
  for (const auto& p : d["problems"]) all += p["what"].get<std::string>() + " · " + p.value("fix", std::string()) + "\n";
  INFO(all);
  CHECK_THAT(all, ContainsSubstring("upasks 1.0.0 asks for demo-kit kit-a, which isn't recorded as its"));
  CHECK_THAT(all, ContainsSubstring("julia-package Crayons 4.1.1 is loose, but upasks 1.0.0 asks for it at 4.1.0"));
  CHECK_THAT(all, ContainsSubstring("paperboat package remove upasks, then install it again"));
  CHECK_THAT(all, ContainsSubstring("asks for it at 4.1.0 · paperboat addon remove julia-package Crayons, then paperboat package remove upasks"));
  fs::remove(installed);  // the julia record has no runtime behind it here (a runtime's add-ons need paperboatd)
  fs::remove_all(kHome / "packages" / "src" / "upasks");
  remove_app("demo");
}

TEST_CASE("doctor reports a package with two records (pb#342)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path dir = package_folder("uptwice", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  // the record a healed live update left: the package twice
  const fs::path installed = kHome / "packages" / "installed.toml";
  auto t = toml::parse_file(installed.string());
  auto* rows = t["package"].as_array();
  REQUIRE(rows);
  toml::table twice = *rows->at(0).as_table();
  twice.insert_or_assign("version", "0.9.0");
  rows->push_back(twice);
  std::ofstream(installed) << t << "\n";
  const auto d = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  std::string all;
  for (const auto& p : d["problems"]) all += p["what"].get<std::string>() + " · " + p.value("fix", std::string()) + "\n";
  CHECK_THAT(all, ContainsSubstring("uptwice has 2 records (1.0.0, 0.9.0)"));
  REQUIRE(cli({"package", "remove", "uptwice"}).ok());
  remove_app("demo");
}

TEST_CASE("a git add-on is installed from its kept copy, never fetched again, when one is kept (a restore, offline)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  // a package whose add-on's repository can't be reached; its copy kept as an install keeps it
  const fs::path dir = package_folder("offline",
                                      "[[addon]]\nkind = \"demo-kit\"\nname = \"far\"\n"
                                      "source = { git = \"https://example.invalid/far.git\", tag = \"v1\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n");
  const fs::path kept = kHome / "packages" / "src" / "offline" / "1.0.0-addons" / "demo-kit-far-0123456789abcdef0123456789abcdef01234567";
  fs::create_directories(kept);
  std::ofstream(kept / "kit.toml") << "name = \"far\"\n";
  const auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install far --path "));
  CHECK(record("far")["commit"] == "0123456789abcdef0123456789abcdef01234567");
  REQUIRE(cli({"package", "remove", "offline"}).ok());
  remove_app("demo");
}

// ── review of pb#279: a licence never written raw, no half-made folder, the longest ending wins ──

TEST_CASE("package make: a licence that isn't one is refused, two files of one name leave nothing, the longest ending wins", "[cli][package-install]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\", \".toml\"]\n";  // a broad .toml
  const fs::path mine = kHome / "my-work6", to = kHome / "made-pkgs6";
  fs::remove_all(to);
  fs::create_directories(mine / "a");
  fs::create_directories(mine / "b");
  std::ofstream(mine / "a" / "x.kit") << "a\n";
  std::ofstream(mine / "b" / "x.kit") << "b\n";
  std::ofstream(mine / "tiny.runtime.toml") << "name = \"tinyrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                                               "[native]\nrequires = \"sh\"\n";
  // TOML written into the manifest through --license: refused, nothing made
  auto r = cli({"package", "make", "p", (mine / "a" / "x.kit").string(), "--to", to.string(), "--license", "MIT\"\n[package]\nname = \"evil"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("isn't a licence"));
  CHECK_FALSE(fs::exists(to / "p"));
  // two files called x.kit for one kind: refused before anything is written
  r = cli({"package", "make", "p", (mine / "a" / "x.kit").string(), (mine / "b" / "x.kit").string(), "--to", to.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("x.kit is named twice"));
  CHECK_FALSE(fs::exists(to / "p"));
  // .runtime.toml is the platform's runtime kind, not the app's broad .toml
  r = cli({"package", "make", "p", (mine / "tiny.runtime.toml").string(), "--to", to.string(), "--license", "Apache-2.0 OR MIT"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const auto j = json::parse(cli({"package", "info", "--from", (to / "p").string(), "--json"}).stdout_text);
  CHECK(j["addons"][0]["kind"] == "runtime");
  CHECK(j["license"] == "Apache-2.0 OR MIT");
  remove_app("demo");
}

TEST_CASE("a .pbpkg whose folders can't be entered still installs, and leaves nothing behind (review of pb#277)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  fs::create_directories(kHome);
  const fs::path f = kHome / "closed.pbpkg";
  const std::string py =
      "import io, sys, tarfile\n"
      "t = tarfile.open(sys.argv[1], 'w:gz')\n"
      "def add(name, body=b'', d=False):\n"
      "    i = tarfile.TarInfo(name); i.type = tarfile.DIRTYPE if d else tarfile.REGTYPE; i.mode = 0o644\n"
      "    i.size = 0 if d else len(body); t.addfile(i, None if d else io.BytesIO(body))\n"
      "add('paperboat-package.toml', b'paperboat-package = 1\\n[package]\\nname = \"closed\"\\nversion = \"1.0.0\"\\n"
      "[[addon]]\\nkind = \"demo-kit\"\\nname = \"kit-a\"\\nsource = { path = \"kits/kit-a\" }\\n')\n"
      "add('kits', d=True)\nadd('kits/kit-a', d=True)\nadd('kits/kit-a/kit.toml', b'name = \"kit-a\"\\n')\n"
      "t.close()\n";
  REQUIRE(ProcessRunner::run_sync({"python3", "-c", py, f.string()}, {}, {}, std::chrono::seconds(20)).ok());
  const auto r = cli({"package", "install", "--from", f.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install kit-a"));
  CHECK(fs::is_empty(kHome / "cache" / "packages"));  // the unpacked copy is gone, nothing left that can't be removed
  REQUIRE(cli({"package", "remove", "closed"}).ok());
  remove_app("demo");
}

TEST_CASE("an update killed while the old version is half removed is finished and the old one put back whole (review of pb#278, K2)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"a"},{"name":"b"},{"name":"c"}])";
  const auto kit = [](const char* n) { return std::string("[[addon]]\nkind = \"demo-kit\"\nname = \"") + n + "\"\nsource = { path = \"kits/kit-a\" }\n"; };
  const fs::path dir = package_folder("rk2", kit("a") + kit("b") + kit("c"));
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  set_version(dir, "rk2", "1.1.0", kit("a") + kit("b") + kit("c"));
  fs::remove(log);
  // removal goes last first: c is uninstalled, b is set loose for its removal, and the kill lands there
  const auto killed = cli({"package", "update", "rk2"}, {}, {{"PAPERBOAT_TEST_DIE_AFTER", "update-remove-one"}});
  CHECK(killed.exit_code != 0);
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall c"));
  CHECK(record("b")["owner"] == "loose");
  CHECK(record("c").is_null());
  // doctor says the cut-short update, not also that the package lacks what the update had taken out (pb#360)
  const std::string said = cli({"package", "doctor", "--json"}).stdout_text;
  CHECK_THAT(said, ContainsSubstring("rk2"));
  CHECK_THAT(said, !ContainsSubstring("which isn't recorded as its"));

  const auto r = cli({"package", "list", "--json"});
  INFO(r.stderr_text);
  CHECK_THAT(r.stderr_text, ContainsSubstring("rk2 1.0.0 is back"));
  const auto pk = json::parse(r.stdout_text);
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["version"] == "1.0.0");
  CHECK(pk[0]["addons"] == 3);
  for (const char* n : {"a", "b", "c"}) {
    INFO(n);
    CHECK(record(n)["owner"] == "rk2");
    CHECK(record(n)["owners"] == json{"rk2"});
  }
  CHECK_THAT(slurp(log), ContainsSubstring("kit install c"));                             // c is installed again
  // b was in the middle of its removal when the kill came: finished, then installed fresh, never taken back half-removed
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall b\n"));
  CHECK_THAT(slurp(log), ContainsSubstring("kit install b"));
  CHECK_FALSE(fs::exists(kHome / "packages" / "updating" / "rk2.toml"));                 // only once it is whole
  CHECK(json::parse(cli({"package", "doctor", "--json"}).stdout_text)["problems"].empty());
  REQUIRE(cli({"package", "remove", "rk2"}).ok());
  CHECK(addons().empty());  // b went with the package: it was never yours
  remove_app("demo");
}

TEST_CASE("an update killed while the new version is half installed: its extra add-on goes, the old version is back (review of pb#278, K1)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit");
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"a"}])";
  const auto kit = [](const char* n) { return std::string("[[addon]]\nkind = \"demo-kit\"\nname = \"") + n + "\"\nsource = { path = \"kits/kit-a\" }\n"; };
  const fs::path dir = package_folder("rk1", kit("a"));
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  set_version(dir, "rk1", "1.1.0", kit("d") + kit("a"));  // 1.1.0 adds d, installed first
  const auto killed = cli({"package", "update", "rk1"}, {}, {{"PAPERBOAT_TEST_DIE_AFTER", "install-one"}});
  CHECK(killed.exit_code != 0);
  CHECK(record("d")["owner"] == "loose");  // d is in, nobody's yet
  const auto r = cli({"package", "list", "--json"});
  INFO(r.stderr_text);
  CHECK_THAT(r.stderr_text, ContainsSubstring("rk1 1.0.0 is back"));
  CHECK(record("d").is_null());  // taken out again: the old version never had it
  CHECK_THAT(slurp(log), ContainsSubstring("kit uninstall d"));
  CHECK(record("a")["owner"] == "rk1");
  CHECK(record("a")["yours"].is_null());
  CHECK(json::parse(r.stdout_text)[0]["version"] == "1.0.0");
  REQUIRE(cli({"package", "remove", "rk1"}).ok());
  CHECK(addons().empty());
  remove_app("demo");
}

// pb#444: the dry run of a toolkit that was built here said nothing of it, and the install failed partway for want of CMake
TEST_CASE("package install --dry-run: an app that builds an add-on here says what that takes, and what of it isn't here (pb#444)", "[cli][package-install]") {
  const fs::path log = handler_app("demo-kit"), addons = kHome / "apps" / "demo" / "addons.toml";
  const fs::path dir = package_folder("built", kKit), bin = kHome / "build-tools";
  fs::remove_all(bin);
  fs::create_directories(bin);
  const auto program = [&](const char* name) {
    std::ofstream(bin / name) << "#!/bin/sh\n";
    fs::permissions(bin / name, fs::perms::owner_all);
  };
  const auto plan = [&](const std::string& cxx = "") {
    const auto r = cli({"package", "install", "--from", dir.string(), "--dry-run", "--json"}, {}, {{"PATH", bin.string()}, {"CXX", cxx}});
    INFO(r.stderr_text);
    return json::parse(r.stdout_text);
  };
  const auto why = [](const json& j) { return j["addons"][0]["why"].get<std::string>(); };

  CHECK(why(plan()) == "→ Demo kits");  // its app says nothing of a build
  std::ofstream(addons, std::ios::app) << "builds = [\"cmake\", \"c++\", \"a-later-tool\"]\n";
  json j = plan();
  CHECK(why(j) == "→ Demo kits, built on this computer with CMake and a C++ compiler; CMake and a C++ compiler aren't here");
  CHECK(j["ok"] == false);
  REQUIRE(j["problems"].size() == 1);
  CHECK_THAT(j["problems"][0].get<std::string>(), ContainsSubstring("demo-kit kit-a is built on this computer, and CMake and a C++ compiler aren't here"));
  program("clang++");
  CHECK_THAT(plan()["problems"][0].get<std::string>(), ContainsSubstring("CMake isn't here"));
  program("cmake");
  j = plan();
  CHECK(why(j) == "→ Demo kits, built on this computer with CMake and a C++ compiler");
  CHECK(j["ok"] == true);
  CHECK_THAT(plan("no-such-cxx -O2")["problems"][0].get<std::string>(), ContainsSubstring("a C++ compiler isn't here"));  // $CXX is the one it would run

  // the install itself stops there too, before the app is asked for anything
  fs::remove(bin / "cmake");
  const auto r = cli({"package", "install", "--from", dir.string()}, {}, {{"PATH", bin.string()}, {"CXX", ""}});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("CMake isn't here"));
  CHECK_FALSE(fs::exists(log));

  // one that brings its plugin builds nothing
  const fs::path ready = package_folder("ready", kKit + "plugin = { url = \"https://example.invalid/kit-a.plugin.wasm\", sha256 = \"" + std::string(64, 'a') + "\" }\n");
  const auto brought = cli({"package", "install", "--from", ready.string(), "--dry-run", "--json"}, {}, {{"PATH", bin.string()}});
  CHECK(json::parse(brought.stdout_text)["addons"][0]["why"] == "→ Demo kits");
  CHECK(brought.exit_code == 0);
  remove_app("demo");
}

// simplicial#412: a package's add-on with a prebuilt plugin (a toolkit's <name>.plugin.wasm). Paperboat fetches it into
// its cache by its sha256, checks it, and tells the app's install where it is (PAPERBOAT_ADDON_PLUGIN), so the app
// builds nothing; addons.toml has no word for it, so an app that doesn't know it installs as before. One whose bytes
// aren't the pinned ones is never given to the app.
TEST_CASE("a package's add-on plugin is fetched, checked by its sha256 and passed to the app (simplicial#412)", "[cli][package-install]") {
  (void)handler_app("demo-kit");
  {  // the app's install says the plugin it was given, and what is in it
    const fs::path bin = kHome / "apps" / "demo" / "bin" / "demo";
    const std::string script = slurp(bin);
    std::ofstream(bin) << "#!/bin/sh\n[ \"$2\" = install ] && echo \"plugin=$PAPERBOAT_ADDON_PLUGIN $(cat \"$PAPERBOAT_ADDON_PLUGIN\" 2>/dev/null)\" >> '"
                       << (kHome / "demo-plugins").string() << "'\n"
                       << script.substr(script.find('\n') + 1);
    fs::remove(kHome / "demo-plugins");
  }
  const std::string bytes = "the kit's module";
  const std::string sha = paperboat::update::sha256_hex(bytes);
  const std::string kit = kKit + "plugin = { url = \"https://example.invalid/kit-a.plugin.wasm\", sha256 = \"" + sha + "\" }\n";
  // fetched before (or by another package): the cache has it under its sha256, so nothing is downloaded
  const fs::path cached = kHome / "cache" / "plugins" / sha / "kit-a.plugin.wasm";
  fs::create_directories(cached.parent_path());
  std::ofstream(cached) << bytes;
  const fs::path dir = package_folder("plugpkg", kit);
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(slurp(kHome / "demo-plugins") == "plugin=" + cached.string() + " " + bytes + "\n");
  REQUIRE(cli({"package", "remove", "plugpkg"}).ok());

  // bytes that aren't the pinned ones: fetched again (example.invalid never answers), and the app is never run
  fs::remove(kHome / "demo-plugins");
  std::ofstream(cached) << "something else";
  r = cli({"package", "install", "--from", dir.string()});
  CHECK_FALSE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("kit-a.plugin.wasm"));
  CHECK_FALSE(fs::exists(kHome / "demo-plugins"));
  CHECK_FALSE(fs::exists(cached));  // not kept: the next try fetches it
  CHECK(record("kit-a").is_null());

  // an add-on without one: nothing passed
  const fs::path plain = package_folder("plainpkg", kKit);
  REQUIRE(cli({"package", "install", "--from", plain.string()}).ok());
  CHECK(slurp(kHome / "demo-plugins") == "plugin= \n");
  REQUIRE(cli({"package", "remove", "plainpkg"}).ok());
  remove_app("demo");
}

// The toolkit is put back from the kept copy of its repository, which lost the address of its ready plugin: the app was
// asked to build it, and said CMake is missing
TEST_CASE("package doctor --fix puts an add-on with a ready plugin back with its plugin", "[cli][package-install]") {
  fs::remove_all(kHome);
  (void)handler_app("demo-kit");
  const fs::path plugins = kHome / "demo-plugins", list = kHome / "demo-list.json";
  {
    const fs::path bin = kHome / "apps" / "demo" / "bin" / "demo";
    const std::string script = slurp(bin);
    std::ofstream(bin) << "#!/bin/sh\n[ \"$2\" = install ] && echo \"plugin=$PAPERBOAT_ADDON_PLUGIN\" >> '" << plugins.string() << "'\n"
                       << script.substr(script.find('\n') + 1);
  }
  std::ofstream(list) << R"([{"name":"kit-a"}])";
  const std::string bytes = "the kit's module", sha = paperboat::update::sha256_hex(bytes), commit(40, 'a');
  const fs::path cached = kHome / "cache" / "plugins" / sha / "kit-a.plugin.wasm";
  fs::create_directories(cached.parent_path());
  std::ofstream(cached) << bytes;
  // the repository as an install at this commit kept it: nothing is fetched
  const fs::path kept = kHome / "packages" / "src" / "plugged" / ("1.0.0-addons") / ("demo-kit-kit-a-" + commit);
  fs::create_directories(kept);
  std::ofstream(kept / "kit.toml") << "name = \"kit-a\"\n";
  const fs::path dir = package_folder("plugged",
                                      "[[addon]]\nkind = \"demo-kit\"\nname = \"kit-a\"\nsource = { git = \"https://example.invalid/kit-a.git\", "
                                      "tag = \"v1.0.0\", commit = \"" +
                                          commit +
                                          "\" }\nplugin = { url = \"https://example.invalid/kit-a.plugin.wasm\", "
                                          "sha256 = \"" +
                                          sha + "\" }\n");
  const auto installed = cli({"package", "install", "--from", dir.string()});
  INFO(installed.stderr_text);
  REQUIRE(installed.ok());
  REQUIRE(slurp(plugins) == "plugin=" + cached.string() + "\n");

  std::ofstream(list) << "[]";  // uninstalled in the app
  fs::remove(plugins);
  const auto r = cli({"package", "doctor", "--fix", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("put back demo-kit kit-a of package plugged"));
  CHECK(slurp(plugins) == "plugin=" + cached.string() + "\n");
  remove_app("demo");
  fs::remove_all(kHome);
}

// ── indexes (pb#256): where packages are found by name ──

namespace {

// An index folder: index.toml and packages/<name>/<version>.toml entries.
fs::path index_folder(const std::string& name) {
  const fs::path root = kHome / "indexes-src" / name;
  fs::remove_all(root);
  fs::create_directories(root / "packages");
  std::ofstream(root / "index.toml") << "paperboat-index = 1\nname = \"" << name << "\"\ndescription = \"A test index\"\n";
  return root;
}
void index_entry(const fs::path& root, const std::string& name, const std::string& version, const std::string& provides) {
  fs::create_directories(root / "packages" / name);
  std::ofstream(root / "packages" / name / (version + ".toml"))
      << "paperboat-package = 1\n[package]\nname = \"" << name << "\"\nversion = \"" << version << "\"\ndescription = \"Blocks for " << name << "\"\n"
      << "[[addon]]\nkind = \"toolkit\"\nname = \"" << name << "\"\nprovides = [" << provides << "]\n"
      << "source = { git = \"https://example.org/" << name << ".git\", tag = \"v" << version << "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
}

void component_entry(const fs::path& root, const std::string& package, const std::string& package_version, const std::string& kind,
                     const std::string& component, const std::string& component_version = "1.0.0") {
  fs::create_directories(root / "packages" / package);
  std::ofstream(root / "packages" / package / (package_version + ".toml"))
      << "paperboat-package = 1\n[package]\nname = \"" << package << "\"\nversion = \"" << package_version
      << "\"\ndescription = \"A package containing " << component << "\"\n"
      << "[[addon]]\nkind = \"" << kind << "\"\nname = \"" << component << "\"\ndescription = \"The " << component
      << " component\"\nsource = { git = \"https://example.org/" << component << ".git\", tag = \"v" << component_version << "\", commit = \""
      << std::string(40, '1') << "\" }\n";
}

void package_index_entry(const fs::path& root, const std::string& package, const std::string& version, const std::string& addons) {
  fs::create_directories(root / "packages" / package);
  std::ofstream(root / "packages" / package / (version + ".toml"))
      << "paperboat-package = 1\n[package]\nname = \"" << package << "\"\nversion = \"" << version
      << "\"\nlabel = \"Demo package\"\ndescription = \"A package with related app packages\"\n"
      << addons;
}

fs::path direct_component_app() {
  const fs::path log = handler_app("demo-kit"), app = kHome / "apps" / "demo", bin = app / "bin" / "demo";
  std::ofstream(app / "commands.toml") << "cli = \"bin/demo\"\n[[command]]\nid = \"demo.kit.install\"\nname = \"kit install\"\n"
                                          "args = \"<kit>[@<version>] | <folder>\"\ndesc = \"Install one kit\"\ngroup = \"Toolkits\"\n";
  std::ofstream(bin) << "#!/bin/sh\necho \"$*\" >> '" << log.string() << "'\n"
                                                                         "if [ \"$4\" = --json ]; then printf '{\"installed\":\"%s\"}\\n' \"$3\"; fi\n"
                                                                         "if [ \"$4\" = --path ]; then cp -R \"$5\" '"
                     << kHome.string() << "/demo-got-'\"$3\"; fi\n"
                                          "exit 0\n";
  fs::permissions(bin, fs::perms::owner_all);
  return log;
}

std::string installable_offer_index(const fs::path& index) {
  const fs::path tree = kHome / "offer-archive";
  fs::remove_all(tree);
  fs::create_directories(tree / "kit-suite" / "kit-a");
  fs::create_directories(tree / "kit-suite" / "kit-b");
  std::ofstream(tree / "kit-suite" / "kit-a" / "kit.toml") << "name = \"kit-a\"\n";
  std::ofstream(tree / "kit-suite" / "kit-b" / "kit.toml") << "name = \"kit-b\"\n";
  const std::string sha = publish("kit-suite.tar.gz", tree, {"kit-suite"});
  package_index_entry(index, "demo-suite", "1.0.0",
                      url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") +
                          url_addon("demo-kit", "kit-b", "kit-suite.tar.gz", sha, "kit-b"));
  return sha;
}

}  // namespace

TEST_CASE("direct app component installs report package offers without prompting when there is no TTY", "[cli][index][package-offer]") {
  const fs::path log = direct_component_app();

  const fs::path data = kHome / "offer-data", index = index_folder("offers");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers\"\nsource = \"" << index.generic_string() << "\"\n";
  component_entry(index, "demo-suite", "1.0.0", "demo-kit", "kit-a");
  CHECK_THAT(cli({"help", "kit", "install"}, data).stdout_text, ContainsSubstring("[--yes | --only]"));

  const auto direct = cli({"kit", "install", "kit-a"}, data);
  REQUIRE(direct.ok());
  CHECK_THAT(direct.stderr_text, ContainsSubstring("demo-suite"));
  CHECK(slurp(log) == "kit install kit-a\n");

  const auto machine = cli({"kit", "install", "kit-a", "--json"}, data);
  INFO(machine.stdout_text << machine.stderr_text);
  REQUIRE(machine.ok());
  CHECK(json::parse(machine.stdout_text)["offers"][0]["package"] == "demo-suite");
  CHECK_THAT(slurp(log), ContainsSubstring("kit install kit-a --json"));
  remove_app("demo");
}

TEST_CASE("direct component offers preserve standalone paths and managed ownership", "[cli][index][package-offer]") {
  const fs::path log = direct_component_app();
  const fs::path data = kHome / "offer-direct-data", index = index_folder("offers");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers\"\nsource = \"" << index.generic_string() << "\"\n";
  component_entry(index, "demo-suite", "1.0.0", "demo-kit", "kit-a");

  const std::string calls_before = slurp(log);
  auto r = cli({"kit", "install", "kit-a", "--only"}, data);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());
  CHECK(packages_installed().empty());
  CHECK(slurp(log) == calls_before + "kit install kit-a\n");

  r = cli({"kit", "install", "not-indexed"}, data);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install not-indexed\n"));

  const fs::path local = kHome / "local-kit";
  fs::create_directories(local);
  r = cli({"kit", "install", local.string()}, data);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install " + local.string()));

  const std::string pinned = "https://example.org/remote-kit.git@0123456789abcdef0123456789abcdef01234567";
  r = cli({"kit", "install", pinned}, data);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install " + pinned));

  const fs::path package = package_folder("managed-offer", kKit);
  REQUIRE(cli({"package", "install", "--from", package.string()}).ok());
  const json managed = json::parse(cli({"package", "offer", "demo-kit", "kit-a", "--json"}, data).stdout_text);
  CHECK(managed["already_installed"] == true);
  CHECK(managed["installed_by"] == json::array({"managed-offer"}));
  CHECK(managed["offers"].empty());
  const std::string managed_calls = slurp(log);
  r = cli({"kit", "install", "kit-a"}, data);
  REQUIRE(r.ok());
  CHECK(slurp(log) == managed_calls);
  CHECK_THAT(r.stderr_text, ContainsSubstring("managed-offer"));
  CHECK(packages_installed().size() == 1);
  REQUIRE(cli({"package", "remove", "managed-offer"}).ok());
  remove_app("demo");
}

TEST_CASE("direct component offers respect kind and component version collisions", "[cli][index][package-offer]") {
  direct_component_app();
  const fs::path data = kHome / "offer-collision-data", index = index_folder("offers");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers\"\nsource = \"" << index.generic_string() << "\"\n";
  component_entry(index, "demo-suite", "1.0.0", "demo-kit", "kit-a", "1.0.0");
  component_entry(index, "demo-suite", "2.0.0", "demo-kit", "kit-a", "2.0.0");
  component_entry(index, "other-kind", "9.0.0", "demo-lib", "kit-a", "1.0.0");

  auto r = cli({"kit", "install", "kit-a@1.0.0", "--json"}, data);
  REQUIRE(r.ok());
  json offers = json::parse(r.stdout_text)["offers"];
  REQUIRE(offers.size() == 1);
  CHECK(offers[0]["package"] == "demo-suite");
  CHECK(offers[0]["version"] == "1.0.0");
  CHECK(offers[0]["contents"][0]["kind"] == "demo-kit");
  CHECK(offers[0]["contents"][0]["name"] == "kit-a");
  const json lookup = json::parse(cli({"package", "offer", "demo-kit", "kit-a@1.0.0", "--json"}, data).stdout_text);
  CHECK(lookup["kind"] == "demo-kit");
  CHECK(lookup["range"] == "1.0.0");
  CHECK(lookup["already_installed"] == false);
  CHECK(lookup["offers"] == offers);
  CHECK(packages_installed().empty());
  CHECK_THAT(cli({"package", "offer", "demo-kit", "not-indexed"}, data).stdout_text,
             ContainsSubstring("no Paperboat package contains demo-kit not-indexed"));

  r = cli({"kit", "install", "kit-a", "--json"}, data);
  REQUIRE(r.ok());
  offers = json::parse(r.stdout_text)["offers"];
  REQUIRE(offers.size() == 1);
  CHECK(offers[0]["package"] == "demo-suite");
  CHECK(offers[0]["version"] == "2.0.0");
  remove_app("demo");
}

TEST_CASE("the runtime package add command reports the same package lookup for a direct component", "[cli][index][package-offer]") {
  libs_runtime(true, kNative);
  const fs::path runtime = kHome / "src" / "libs.runtime.toml";
  REQUIRE(cli({"addon", "add", "runtime", runtime.string()}, {}, kNative).ok());

  const fs::path data = kHome / "offer-runtime-data", index = index_folder("offers");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers\"\nsource = \"" << index.generic_string() << "\"\n";
  package_index_entry(index, "demo-suite", "0.1.0",
                      "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Fixture\", version = \"1.2.0\" }\n");

  const auto direct = cli({"package", "add", "libsrt", "Foo@1.2.0", "--json"}, data, kNative);
  INFO(direct.stdout_text << direct.stderr_text);
  REQUIRE(direct.ok());
  const json result = json::parse(direct.stdout_text);
  REQUIRE(result["offers"].size() == 1);
  CHECK(result["offers"][0]["package"] == "demo-suite");
  CHECK(record("Foo")["owner"] == "loose");
  CHECK(record("Foo")["version"] == "1");  // the fixture runtime reports the version it lists, as the real handler does
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());  // it was started on this test's own data folder
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}, {}, kNative).ok());
}

// The control package without CMake: `package offer` said that no package has the toolkit, and the install put in what
// the package needs before it found that the package itself can't be built.
TEST_CASE("a package that can't be built on this computer is offered with what is missing, and an install of it changes nothing", "[cli][index][package-offer]") {
  const fs::path log = direct_component_app();
  const fs::path addons = kHome / "apps" / "demo" / "addons.toml";
  // a second kind, which builds nothing and has install words of its own: one that two kinds share is nobody's
  const std::string kinds = slurp(addons);
  std::string plain = kinds;
  plain.replace(plain.find("demo-kit"), 8, "demo-plain");
  plain.replace(plain.find("\"install\", \"{name}\""), 9, "\"put\"");
  std::ofstream(addons) << kinds << "builds = [\"c++\"]\n"
                        << plain;
  const fs::path data = kHome / "offer-builds-data", index = index_folder("offers-builds");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers-builds\"\nsource = \"" << index.generic_string() << "\"\n";
  const std::string sha = installable_offer_index(index);
  package_index_entry(index, "demo-base", "0.2.0", url_addon("demo-plain", "kit-b", "kit-suite.tar.gz", sha, "kit-b"));
  package_index_entry(index, "demo-suite", "1.0.0", url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") + "[dependencies]\ndemo-base = \"^0.2.0\"\n");
  const auto with = [](const std::string& cxx) {
    auto env = web();
    env.emplace_back("CXX", cxx);
    return env;
  };
  const auto none = with("no-such-cxx"), here = with("sh");
  const std::string missing = "demo-kit kit-a is built on this computer, and a C++ compiler isn't here";

  // offered, with what is missing; the person's words say it too
  const auto offers = [&](const auto& env) { return json::parse(cli({"package", "offer", "demo-kit", "kit-a", "--json"}, data, env).stdout_text)["offers"]; };
  json got = offers(none);
  REQUIRE(got.size() == 1);
  CHECK(got[0]["package"] == "demo-suite");
  REQUIRE(got[0]["problems"].size() == 1);
  CHECK_THAT(got[0]["problems"][0].get<std::string>(), ContainsSubstring(missing));
  auto r = cli({"package", "offer", "demo-kit", "kit-a"}, data, none);
  CHECK_THAT(r.stdout_text, ContainsSubstring("demo-suite 1.0.0, which can't be installed on this computer yet"));
  CHECK_THAT(r.stdout_text, ContainsSubstring(missing));
  got = offers(here);
  REQUIRE(got.size() == 1);
  CHECK(got[0]["problems"].empty());

  // the list says it on the row, but not to a guest, who installs nothing here
  const auto row = [&](std::vector<std::string> args, const auto& env) {
    const json rows = json::parse(cli(args, data, env).stdout_text);
    const auto it = std::ranges::find_if(rows, [](const json& x) { return x["id"] == "package:demo-suite"; });
    REQUIRE(it != rows.end());
    return *it;
  };
  CHECK_THAT(row({"list", "--json"}, none).value("why", ""), ContainsSubstring(missing));
  CHECK_FALSE(row({"list", "--json"}, here).contains("why"));
  CHECK_FALSE(row({"list", "--guest", "", "--json"}, none).contains("why"));

  // the install refuses as the dry run does, before anything goes in: not even what the package needs
  const std::string calls = slurp(log);
  r = cli({"package", "install", "demo-suite", "--dry-run", "--json"}, data, none);
  CHECK(r.exit_code == 1);
  CHECK_THAT(json::parse(r.stdout_text)["problems"][0].get<std::string>(), ContainsSubstring(missing));
  r = cli({"package", "install", "demo-suite"}, data, none);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demo-suite 1.0.0 can't be installed; nothing was changed"));
  CHECK_THAT(r.stderr_text, ContainsSubstring(missing));
  CHECK(packages_installed().empty());
  CHECK(slurp(log) == calls);

  // the part on its own: the package is said, and not asked about or taken
  r = cli({"kit", "install", "kit-a", "--yes"}, data, none);
  CHECK_THAT(r.stderr_text, ContainsSubstring(missing));
  CHECK(packages_installed().empty());
  CHECK(slurp(log) == calls + "kit install kit-a\n");

  // what a package needs can't go in: said with its name, and nothing changes either
  package_index_entry(index, "demo-top", "1.0.0", url_addon("demo-plain", "kit-b", "kit-suite.tar.gz", sha, "kit-b") + "[dependencies]\ndemo-suite = \"^1.0.0\"\n");
  r = cli({"package", "install", "demo-top"}, data, none);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demo-suite 1.0.0: " + missing));
  CHECK(packages_installed().empty());

  // the compiler is here: it goes in, with what it needs
  r = cli({"package", "install", "demo-suite"}, data, here);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed().size() == 2);
  REQUIRE(cli({"package", "remove", "demo-suite"}).ok());
  REQUIRE(cli({"package", "remove", "demo-base"}).ok());
  remove_app("demo");
}

TEST_CASE("every package that holds the part is installed on a yes; without one only what was asked by name", "[cli][index][package-offer]") {
  const fs::path log = direct_component_app();
  const fs::path data = kHome / "offer-many-data", index = index_folder("offers-many");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers-many\"\nsource = \"" << index.generic_string() << "\"\n";
  const std::string sha = installable_offer_index(index);
  package_index_entry(index, "demo-suite-b", "1.0.0",
                      url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") + url_addon("demo-kit", "kit-b", "kit-suite.tar.gz", sha, "kit-b"));

  auto r = cli({"kit", "install", "kit-a", "--json"}, data, web());
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["offers"].size() == 2);
  CHECK(json::parse(r.stdout_text)["offer_choice"] == "only");
  CHECK(packages_installed().empty());
  r = cli({"kit", "install", "kit-a"}, data, web());
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("demo-suite, demo-suite-b"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("--yes"));
  CHECK(packages_installed().empty());

  const std::string calls_before = slurp(log);
  r = cli({"kit", "install", "kit-a", "--yes", "--json"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const json done = json::parse(r.stdout_text);
  CHECK(done["offer_choice"] == "package");
  REQUIRE(done["packages"].size() == 2);
  CHECK(done["packages"][0]["name"] == "demo-suite");
  CHECK(done["packages"][1]["name"] == "demo-suite-b");
  CHECK(packages_installed().size() == 2);
  CHECK(slurp(log) != calls_before);  // the app installed each package's kits, not the one typed beside them
  REQUIRE(cli({"package", "remove", "demo-suite-b"}).ok());
  REQUIRE(cli({"package", "remove", "demo-suite"}).ok());

  // one of them fails: the ones before it stay installed
  package_index_entry(index, "demo-suite-b", "1.0.1",
                      url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") +
                          url_addon("demo-kit", "kit-c", "kit-suite.tar.gz", std::string(64, '0'), "kit-b"));
  r = cli({"kit", "install", "kit-a", "--yes", "--json"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code != 0);
  const json failed = json::parse(r.stdout_text);
  CHECK_THAT(failed["error"].get<std::string>(), ContainsSubstring("SHA-256"));
  REQUIRE(failed["packages"].size() == 1);
  CHECK(failed["packages"][0]["name"] == "demo-suite");
  REQUIRE(packages_installed().size() == 1);
  CHECK(packages_installed()[0]["name"] == "demo-suite");
  REQUIRE(cli({"package", "remove", "demo-suite"}).ok());
  remove_app("demo");
}

TEST_CASE("a direct app component offer preserves a missing app command error", "[cli][index][package-offer]") {
  direct_component_app();
  const fs::path data = kHome / "offer-missing-app-data", index = index_folder("offers");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers\"\nsource = \"" << index.generic_string() << "\"\n";
  component_entry(index, "demo-suite", "1.0.0", "demo-kit", "kit-a");
  fs::remove(kHome / "apps" / "demo" / "bin" / "demo");

  const auto failed = cli({"kit", "install", "kit-a"}, data);
  CHECK(failed.exit_code == 1);
  CHECK_THAT(failed.stderr_text, ContainsSubstring("could not start"));
  CHECK(packages_installed().empty());
  remove_app("demo");
}

TEST_CASE("at a terminal one question takes every package that holds the part, a no nothing, another answer nothing",
          "[cli][index][package-offer][tty]") {
  direct_component_app();
  const fs::path data = kHome / "offer-tty-data", index = index_folder("offers-tty");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers-tty\"\nsource = \"" << index.generic_string() << "\"\n";
  const std::string sha = installable_offer_index(index);

  auto terminal = cli_tty({"kit", "install", "kit-a"}, data, "\n");
  INFO(terminal.stdout_text << terminal.stderr_text);
  REQUIRE(terminal.exit_code == 0);
  CHECK_THAT(terminal.stdout_text, ContainsSubstring("Install the whole package? [Y/n]"));
  CHECK(packages_installed().size() == 1);
  CHECK(record("kit-a")["owner"] == "demo-suite");
  CHECK(record("kit-b")["owner"] == "demo-suite");
  REQUIRE(cli({"package", "remove", "demo-suite"}).ok());

  package_index_entry(index, "demo-suite-b", "1.0.0",
                      url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") + url_addon("demo-kit", "kit-b", "kit-suite.tar.gz", sha, "kit-b"));
  terminal = cli_tty({"kit", "install", "kit-a"}, data, "y\n");
  INFO(terminal.stdout_text << terminal.stderr_text);
  REQUIRE(terminal.exit_code == 0);
  CHECK_THAT(terminal.stdout_text, ContainsSubstring("Install them all? [Y/n]"));
  CHECK_THAT(terminal.stdout_text, ContainsSubstring("demo-suite 1.0.0"));
  CHECK_THAT(terminal.stdout_text, ContainsSubstring("demo-suite-b 1.0.0"));
  CHECK(packages_installed().size() == 2);
  REQUIRE(cli({"package", "remove", "demo-suite-b"}).ok());
  REQUIRE(cli({"package", "remove", "demo-suite"}).ok());

  for (const std::string answer : {"n\n", "2\n"}) {
    fs::remove(kHome / "demo.log");
    terminal = cli_tty({"kit", "install", "kit-a"}, data, answer);
    INFO(terminal.stdout_text << terminal.stderr_text);
    CHECK(terminal.exit_code == (answer == "n\n" ? 1 : 2));
    CHECK_THAT(terminal.stdout_text, ContainsSubstring(answer == "n\n" ? "was not installed" : "isn't a choice"));
    CHECK(packages_installed().empty());
    CHECK_FALSE(fs::exists(kHome / "demo.log"));
  }
  remove_app("demo");
}

// QA's N2 and N3 (simplicial#282's re-check, with the real CLI). N2: a package's add-on that an app installs (a toolkit)
// was recorded with no version, and check took an empty version for a checkout, which fits any range: control 0.3.0
// was "ok" for ^0.4.0, and nothing offered the update. The add-on now keeps the version it has in its package, the app's
// install is told it (PAPERBOAT_ADDON_VERSION), and check compares it; a record from before, with none, is taken at its
// package's version. N3: one range check can't read refused the whole list; now that need's row says so (state
// "unreadable", with why) and the others are checked.
TEST_CASE("package check compares the version a package's add-on was installed at; a range it can't read is that row's (QA N2, N3)", "[cli][check]") {
  const fs::path log = handler_app("demo-kit");
  {  // the app's install is told the version
    const fs::path bin = kHome / "apps" / "demo" / "bin" / "demo";
    const std::string script = slurp(bin);
    std::ofstream(bin) << "#!/bin/sh\n[ \"$2\" = install ] && echo \"$PAPERBOAT_ADDON_VERSION\" >> '" << (kHome / "demo-versions").string() << "'\n"
                       << script.substr(script.find('\n') + 1);
    fs::remove(kHome / "demo-versions");
  }
  const fs::path dir = package_folder("kitpkg", kKit);  // kit-a, at its package's version, 1.0.0
  auto r = cli({"package", "install", "--from", dir.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(record("kit-a")["version"] == "1.0.0");
  CHECK(slurp(kHome / "demo-versions") == "1.0.0\n");

  const auto check = [&](const json& needs) {
    const auto c = cli({"package", "check", "--needs", needs.dump(), "--json"});
    INFO(c.stderr_text << c.stdout_text);
    REQUIRE(c.ok());
    return json::parse(c.stdout_text);
  };
  const auto need = [](const std::string& range) { return json{{"kind", "demo-kit"}, {"name", "kit-a"}, {"range", range}}; };
  json j = check(json::array({need("^1.0.0"), need("^1.2.0"), need("^0.4.0"), need("^2.0.0")}));
  REQUIRE(j.size() == 4);
  CHECK(j[0]["state"] == "ok");
  CHECK(j[0]["have"] == "1.0.0");
  CHECK(j[0]["from"] == "kitpkg");
  CHECK(j[1]["state"] == "old");  // too old: never "ok" (no index offers a newer one here, so nothing to install)
  CHECK(j[1]["have"] == "1.0.0");
  CHECK(j[2]["state"] == "newer");
  CHECK(j[3]["state"] == "old");

  // a record from before this, with no version: taken at its package's
  {
    const fs::path installed = kHome / "packages" / "installed.toml";
    auto t = toml::parse_file(installed.string());
    for (auto& x : *t["addon"].as_array()) x.as_table()->erase("version");
    std::ofstream(installed) << t << "\n";
  }
  CHECK(record("kit-a")["version"] == "");
  j = check(json::array({need("^1.2.0")}));
  CHECK(j[0]["state"] == "old");
  CHECK(j[0]["have"] == "1.0.0");

  // N3: a range it can't read is that need's row; the others are checked
  j = check(json::array({need("^1.0.0"), {{"kind", "demo-kit"}, {"name", "other"}, {"range", "^0.1"}}, {{"kind", "demo-kit"}, {"name", "more"}, {"range", "~>0.1"}}}));
  REQUIRE(j.size() == 3);
  CHECK(j[0]["state"] == "ok");
  CHECK(j[1]["state"] == "unreadable");
  CHECK(j[1]["name"] == "other");
  CHECK(j[1]["range"] == "^0.1");
  CHECK_THAT(j[1]["why"].get<std::string>(), StartsWith("'^0.1' isn't a range Paperboat reads"));
  CHECK(j[1]["install"].is_null());
  CHECK(j[2]["state"] == "unreadable");
  CHECK_THAT(cli({"package", "check", "--needs", json::array({need("^1.0.0"), {{"kind", "demo-kit"}, {"name", "other"}, {"range", "^0.1"}}}).dump()}).stdout_text,
             ContainsSubstring("other ^0.1: '^0.1' isn't a range Paperboat reads"));

  // one whose kept manifest gives the add-on a version of its own (a tag): taken at that, as an install records it now
  {
    const fs::path kept = kHome / "packages" / "src" / "kitpkg" / "1.0.0" / "paperboat-package.toml";
    REQUIRE(fs::is_regular_file(kept));
    std::string text = slurp(kept);
    const std::string from = "source = { path = \"kits/kit-a\" }";
    REQUIRE(text.find(from) != std::string::npos);
    text.replace(text.find(from), from.size(),
                 "source = { git = \"https://example.invalid/kit-a.git\", tag = \"v0.3.1\", commit = \"0123456789abcdef0123456789abcdef01234567\" }");
    std::ofstream(kept) << text;
  }
  j = check(json::array({need("^0.3.0"), need("^1.0.0")}));
  CHECK(j[0]["state"] == "ok");
  CHECK(j[0]["have"] == "0.3.1");
  CHECK(j[1]["state"] == "old");

  REQUIRE(cli({"package", "remove", "kitpkg"}).ok());
  fs::remove(log);
  remove_app("demo");  // its rewritten demo would be the next test's (package doctor's "couldn't list", seed 2370257149)
}

// pb#344: package check offers only an install that would happen. Not a package you have at that version already (its
// add-on waits), nor one older than yours (a step back neither install nor update does), nor one whose plan is refused
// (another version pinned); each of those says why instead.
TEST_CASE("package check offers no install that can't happen, and says why (pb#344)", "[cli][check]") {
  libs_runtime(true, kNative);
  REQUIRE(cli({"addon", "add", "demo-lib", "Foo"}, {}, kNative).ok());  // yours, at 1.0.0
  {
    const fs::path installed = kHome / "packages" / "installed.toml";
    auto t = toml::parse_file(installed.string());
    for (auto& x : *t["addon"].as_array())
      if ((*x.as_table())["name"].value_or(std::string()) == "Foo") x.as_table()->insert_or_assign("version", "1.0.0");
    std::ofstream(installed) << t << "\n";
  }
  const fs::path lab = index_folder("lab344");
  const auto entry = [&](const std::string& pkg, const std::string& version, const std::string& addon) {
    fs::create_directories(lab / "packages" / pkg);
    std::ofstream(lab / "packages" / pkg / (version + ".toml"))
        << "paperboat-package = 1\n[package]\nname = \"" << pkg << "\"\nversion = \"" << version << "\"\n"
        << addon;
  };
  const auto toolkit = [](const std::string& name, const std::string& tag, const std::string& provides) {
    return "[[addon]]\nkind = \"toolkit\"\nname = \"" + name + "\"\nprovides = [" + provides + "]\nsource = { git = \"https://example.org/" + name +
           ".git\", tag = \"v" + tag + "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
  };
  entry("ctl", "0.3.0", toolkit("ctl", "0.3.0", "\"lqr\""));
  entry("cr", "0.1.0", toolkit("crayons", "4.1.1", ""));  // the newer package has the older add-on (QA's index)
  entry("cr", "0.2.0", toolkit("crayons", "4.1.0", ""));
  entry("pins-two", "0.1.0", "[[addon]]\nkind = \"demo-lib\"\nname = \"Foo\"\nsource = { registry = \"Demo\", version = \"2.0.0\" }\n");
  REQUIRE(cli({"index", "add", "lab344", lab.string()}).ok());
  // ctl 0.3.0 is installed and its toolkit waits (no app takes toolkit here); cr 0.2.0 is installed with crayons 4.1.0
  std::ofstream(kHome / "packages" / "installed.toml", std::ios::app)
      << "\n[[package]]\nname = \"ctl\"\nversion = \"0.3.0\"\nsource = \"index:lab344\"\n"
      << "[[addon]]\nkind = \"toolkit\"\nname = \"ctl\"\nowner = \"ctl\"\nowners = [\"ctl\"]\nstate = \"pending\"\n"
      << "[[package]]\nname = \"cr\"\nversion = \"0.2.0\"\nsource = \"index:lab344\"\n"
      << "[[addon]]\nkind = \"toolkit\"\nname = \"crayons\"\nversion = \"4.1.0\"\nowner = \"cr\"\nowners = [\"cr\"]\n";
  const json needs = json::array({
      {{"kind", "toolkit"}, {"name", "lqr"}, {"range", "^0.3.0"}},
      {{"kind", "toolkit"}, {"name", "crayons"}, {"range", "4.1.1"}},
      {{"kind", "demo-lib"}, {"name", "Foo"}, {"range", "^2.0.0"}},
  });
  const auto r = cli({"package", "check", "--needs", needs.dump(), "--json"}, {}, kNative);
  INFO(r.stderr_text << r.stdout_text);
  const json j = json::parse(r.stdout_text);
  REQUIRE(j.size() == 3);
  CHECK(j[0]["state"] == "missing");
  CHECK(j[0]["install"].is_null());
  CHECK(j[0]["why"] == "ctl 0.3.0 is installed: its toolkit waits for an app that takes toolkit");
  CHECK(j[1]["state"] == "old");
  CHECK(j[1]["install"].is_null());
  CHECK(j[1]["why"] == "cr 0.2.0 is installed, newer than the 0.1.0 that has it: no step back is offered");
  CHECK(j[2]["state"] == "old");
  CHECK(j[2]["install"].is_null());
  CHECK_THAT(j[2]["why"].get<std::string>(), ContainsSubstring("pins-two needs Foo 2.0.0, and you have 1.0.0 (added by you)"));
  // and in words, from a terminal
  const auto t = cli({"package", "check", "--needs", needs.dump()}, {}, kNative);
  CHECK_THAT(t.stdout_text, ContainsSubstring("lqr ^0.3.0: isn't installed · ctl 0.3.0 is installed: its toolkit waits"));
  REQUIRE(cli({"addon", "remove", "demo-lib", "Foo"}, {}, kNative).ok());
  CHECK(cli({"daemon", "stop"}).ok());
  REQUIRE(cli({"addon", "remove", "runtime", "libsrt"}).ok());
  fs::remove(kHome / "packages" / "installed.toml");
  REQUIRE(cli({"index", "remove", "lab344"}).ok());
}

// A need (kind, name, range) against what you have and the indexes (paperboat#259, P7.1): one row each, with the one
// install known to fit (simplicial#237's rule), found through provides.
TEST_CASE("package check: each need's state, and an install only when a version is known to fit", "[cli][check]") {
  const fs::path lab = index_folder("lab");
  const auto entry = [&](const std::string& pkg, const std::string& version, const std::string& kind, const std::string& addon, const std::string& provides,
                         const std::string& extra = "") {
    fs::create_directories(lab / "packages" / pkg);
    std::ofstream(lab / "packages" / pkg / (version + ".toml"))
        << "paperboat-package = 1\n[package]\nname = \"" << pkg << "\"\nversion = \"" << version << "\"\n"
        << extra << "[[addon]]\nkind = \"" << kind
        << "\"\nname = \"" << addon << "\"\nprovides = [" << provides << "]\n"
        << "source = { git = \"https://example.org/" << pkg << ".git\", tag = \"v" << version << "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
  };
  entry("control", "0.2.0", "toolkit", "control", "\"lqr\"");
  entry("control", "0.3.1", "toolkit", "control", "\"lqr\", \"kalman\"");
  entry("buildings", "10.0.0", "modelica-library", "Buildings", "");
  entry("ibpsa", "2.1.0", "modelica-library", "IBPSA", "");
  entry("ibpsa", "3.0.1", "modelica-library", "IBPSA", "");
  entry("control-pro", "1.0.0", "toolkit", "control-pro", "", "entitlement = [\"paperboatlab/control-pro\"]\n");
  REQUIRE(cli({"index", "add", "lab", lab.string()}).ok());
  // what you have: ibpsa 2.1.0 (a package) and a loose toolkit big 1.0.0
  fs::create_directories(kHome / "packages");
  std::ofstream(kHome / "packages" / "installed.toml")
      << "[[package]]\nname = \"ibpsa\"\nversion = \"2.1.0\"\nsource = \"index:lab\"\n"
      << "[[addon]]\nkind = \"modelica-library\"\nname = \"IBPSA\"\nversion = \"2.1.0\"\nowner = \"ibpsa\"\nowners = [\"ibpsa\"]\n"
      << "[[addon]]\nkind = \"toolkit\"\nname = \"big\"\nversion = \"1.0.0\"\nowner = \"loose\"\n";

  const json needs = json::array({
      {{"kind", "toolkit"}, {"name", "control"}, {"range", "^0.3.1"}},
      {{"kind", "toolkit"}, {"name", "kalman"}},
      {{"kind", "modelica-library"}, {"name", "Buildings"}, {"range", "10.0.0"}},
      {{"kind", "modelica-library"}, {"name", "IBPSA"}, {"range", "^3.0.0"}},
      {{"kind", "toolkit"}, {"name", "big"}, {"range", "^0.2.0"}},
      {{"kind", "toolkit"}, {"name", "vision"}, {"range", "^0.1.0"}},
      {{"kind", "modelica-library"}, {"name", "Modelica"}, {"range", "4.0.0"}, {"have", "4.0.0"}},
      {{"kind", "toolkit"}, {"name", "control-pro"}, {"range", "^1.0.0"}},
      {{"kind", "modelica-library"}, {"name", "IBPSA"}, {"range", "^2.0.0"}},
      {{"kind", "toolkit"}, {"name", "control"}, {"range", "^0.9.0"}},
      {{"kind", "modelica-library"}, {"name", "Buildings"}, {"range", "10.0.0"}, {"have", "10.1.0"}},
  });
  const auto r = cli({"package", "check", "--needs", needs.dump(), "--json"});
  INFO(r.stderr_text << r.stdout_text);
  REQUIRE(r.ok());
  const json j = json::parse(r.stdout_text);
  REQUIRE(j.size() == needs.size());
  const auto install = [](const json& row) { return row["install"].is_null() ? std::string("-") : row["install"]["package"].get<std::string>() + " " + row["install"]["version"].get<std::string>(); };
  CHECK(j[0]["state"] == "missing");
  CHECK(install(j[0]) == "control 0.3.1");
  CHECK(j[0]["install"]["index"] == "lab");  // which index it comes from, for an app to say (pb#349)
  CHECK(j[0]["range"] == "^0.3.1");
  CHECK(j[1]["state"] == "missing");  // a block's name, found through provides
  CHECK(install(j[1]) == "control 0.3.1");
  CHECK(j[2]["state"] == "missing");
  CHECK(install(j[2]) == "buildings 10.0.0");  // a library offered by its package's name
  CHECK(j[3]["state"] == "old");
  CHECK(j[3]["have"] == "2.1.0");
  CHECK(j[3]["from"] == "ibpsa");
  CHECK(install(j[3]) == "ibpsa 3.0.1");
  CHECK(j[3]["install"]["update"] == true);  // the package is installed: an update
  CHECK(j[4]["state"] == "newer");  // a newer major version: nothing offered
  CHECK(j[4]["have"] == "1.0.0");
  CHECK(j[4]["from"] == "loose");
  CHECK(install(j[4]) == "-");
  CHECK(j[5]["state"] == "unknown");
  CHECK(install(j[5]) == "-");
  CHECK(j[6]["state"] == "ok");  // the app's own (omc's Modelica)
  CHECK(j[6]["have"] == "4.0.0");
  CHECK(j[7]["state"] == "unlicensed");  // paid, and no licence until P10
  CHECK(install(j[7]) == "-");
  CHECK(j[8]["state"] == "ok");
  CHECK(j[8]["from"] == "ibpsa");
  CHECK(j[9]["state"] == "missing");  // free, but no version in range: missing, nothing offered (never unlicensed)
  CHECK(install(j[9]) == "-");
  CHECK(j[10]["state"] == "newer");  // newer within the major: never an install that goes back
  CHECK(j[10]["have"] == "10.1.0");
  CHECK(install(j[10]) == "-");

  // words for a person, and refusals
  CHECK_THAT(cli({"package", "check", "--needs", needs.dump()}).stdout_text, ContainsSubstring("control ^0.3.1: isn't installed · install control 0.3.1"));
  const std::string said = cli({"package", "check", "--needs", needs.dump()}).stdout_text;
  CHECK_THAT(said, ContainsSubstring("big ^0.2.0: you have 1.0.0, a newer major version: it may not open as made"));
  CHECK_THAT(said, ContainsSubstring("Buildings 10.0.0: you have 10.1.0, newer than the 10.0.0 it was made with"));
  CHECK(cli({"package", "check", "--needs", "not json"}).exit_code == 2);
  CHECK(cli({"package", "check", "--needs", R"([{"kind":"toolkit"}])"}).exit_code == 2);  // a need has a name
  CHECK(cli({"package", "check", "--needs", R"([{"kind":"toolkit","name":"x","range":"~>1"}])"}).ok());  // a range fits() can't read: its row says so (QA's N3)
  CHECK(cli({"package", "check"}).exit_code == 2);  // needs or a folder

  // a hub: .paperboat/hub.toml [packages], an index package and one that lives in the hub
  const fs::path hub = kHome / "hub";
  fs::create_directories(hub / ".paperboat");
  fs::create_directories(hub / "packages" / "mytools");
  std::ofstream(hub / ".paperboat" / "hub.toml") << "id = \"h1\"\nname = \"Pump study\"\n\n[packages]\ncontrol = \"^0.3.0\"\nibpsa = \"^2.0.0\"\nmytools = { path = \"packages/mytools\" }\n";
  std::ofstream(hub / "packages" / "mytools" / "paperboat-package.toml") << "paperboat-package = 1\n[package]\nname = \"mytools\"\nversion = \"0.2.0\"\n";
  const auto h = cli({"package", "check", hub.string(), "--json"});
  INFO(h.stderr_text);
  REQUIRE(h.ok());
  json hj = json::parse(h.stdout_text);
  REQUIRE(hj.size() == 3);
  std::map<std::string, json> by;
  for (const auto& row : hj) by[row["name"]] = row;
  CHECK(by["control"]["kind"] == "package");
  CHECK(by["control"]["state"] == "missing");
  CHECK(install(by["control"]) == "control 0.3.1");
  CHECK(by["ibpsa"]["state"] == "ok");
  CHECK(by["mytools"]["state"] == "missing");
  CHECK(by["mytools"]["range"] == "0.2.0");  // the hub's own version, exactly
  CHECK(install(by["mytools"]) == "mytools 0.2.0");
  CHECK(by["mytools"]["install"]["path"] == fs::weakly_canonical(hub / "packages" / "mytools").string());
  // the hub's own is the hub's: a mytools from elsewhere isn't it (the notice offers the hub's); the hub's at 0.3.0 is
  // newer than the hub says, nothing offered; at 0.2.0 it is met
  const auto with_mytools = [&](const std::string& version, const std::string& source) {
    std::ofstream(kHome / "packages" / "installed.toml") << "[[package]]\nname = \"ibpsa\"\nversion = \"2.1.0\"\nsource = \"index:lab\"\n"
                                                         << "[[package]]\nname = \"mytools\"\nversion = \"" << version << "\"\nsource = \"" << source << "\"\n";
    const auto c = cli({"package", "check", hub.string(), "--json"});
    INFO(c.stderr_text);
    for (const auto& row : json::parse(c.stdout_text))
      if (row["name"] == "mytools") return row;
    return json();
  };
  const std::string own = (hub / "packages" / "mytools").string();
  json m = with_mytools("0.2.0", "index:lab");
  CHECK(m["state"] == "missing");
  CHECK(m["have"] == "0.2.0");  // what you have, said
  CHECK(install(m) == "mytools 0.2.0");
  CHECK(m["install"]["path"] == fs::weakly_canonical(own).string());
  CHECK(m["install"]["update"] == false);  // not an update of yours: another package of that name
  m = with_mytools("0.3.0", own);
  CHECK(m["state"] == "newer");
  CHECK(install(m) == "-");
  m = with_mytools("0.2.0", own + "/");
  CHECK(m["state"] == "ok");
  m = with_mytools("0.1.0", own);
  CHECK(m["state"] == "old");
  CHECK(m["install"]["update"] == true);
  // a folder that isn't a hub, and a path entry that leaves the hub
  CHECK(cli({"package", "check", (kHome / "packages").string()}).exit_code == 2);
  std::ofstream(hub / ".paperboat" / "hub.toml") << "[packages]\nevil = { path = \"../outside\" }\n";
  CHECK(cli({"package", "check", hub.string()}).exit_code == 2);

  fs::remove(kHome / "packages" / "installed.toml");
  REQUIRE(cli({"index", "remove", "lab"}).ok());
}

TEST_CASE("index add, list, remove; search and provides read every index", "[cli][index]") {
  const fs::path lab = index_folder("lab");
  index_entry(lab, "control", "0.2.0", "\"lqr\"");
  index_entry(lab, "control", "0.3.0", "\"lqr\", \"kalman\"");
  index_entry(lab, "optimization", "0.1.1", "\"qp\"");
  auto r = cli({"index", "add", "lab", lab.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  auto j = json::parse(cli({"index", "list", "--json"}).stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["name"] == "lab");
  CHECK(j[0]["packages"] == 2);
  CHECK(j[0]["fetched"].is_null());  // a folder: read where it is, never fetched
  CHECK(cli({"index", "add", "lab", lab.string()}).exit_code == 2);  // a name once

  j = json::parse(cli({"package", "search", "contr", "--json"}).stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["name"] == "control");
  CHECK(j[0]["version"] == "0.3.0");  // the newest
  CHECK(j[0]["index"] == "lab");
  CHECK(json::parse(cli({"package", "search", "blocks for optim", "--json"}).stdout_text)[0]["name"] == "optimization");  // and descriptions
  CHECK(json::parse(cli({"package", "search", "nothing-like-it", "--json"}).stdout_text).empty());
  CHECK_THAT(cli({"package", "search", "control"}).stdout_text, ContainsSubstring("0.3.0"));

  j = json::parse(cli({"package", "provides", "toolkit", "kalman", "--json"}).stdout_text);
  REQUIRE(j.size() == 1);
  CHECK(j[0]["name"] == "control");
  CHECK(j[0]["version"] == "0.3.0");
  CHECK(json::parse(cli({"package", "provides", "toolkit", "lqr", "--json"}).stdout_text).size() == 1);  // the newest that has it
  CHECK(json::parse(cli({"package", "provides", "julia-package", "lqr", "--json"}).stdout_text).empty());  // another kind

  REQUIRE(cli({"index", "remove", "lab"}).ok());
  CHECK(json::parse(cli({"index", "list", "--json"}).stdout_text).empty());
  CHECK(cli({"index", "remove", "lab"}).exit_code == 2);
}

// An index's CI adds the index and fails on anything said: an entry that doesn't read has to be said (">=0.13" is no range)
TEST_CASE("index add says which entries it skips, and adds the rest", "[cli][index]") {
  const fs::path lab = index_folder("short");
  index_entry(lab, "control", "0.3.0", "\"lqr\"");
  std::ofstream(lab / "packages" / "control" / "0.3.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"control\"\nversion = \"0.3.0\"\npaperboat = \">=0.13\"\n";
  const auto r = cli({"index", "add", "short", lab.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat: index short: packages/control/0.3.0.toml doesn't read"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("'>=0.13' isn't a version range"));
  REQUIRE(cli({"index", "remove", "short"}).ok());
}

TEST_CASE("index add refuses what isn't an index; a git index is cloned and updated", "[cli][index]") {
  const fs::path bad = kHome / "not-an-index";
  fs::create_directories(bad);
  auto r = cli({"index", "add", "bad", bad.string()});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("index.toml"));
  CHECK(cli({"index", "add", "Bad Name", bad.string()}).exit_code == 2);

  const fs::path remote = index_folder("remote");
  index_entry(remote, "control", "0.3.0", "\"lqr\"");
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  r = cli({"index", "add", "remote", "file://" + remote.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(cli({"package", "search", "control", "--json"}).stdout_text)[0]["version"] == "0.3.0");
  index_entry(remote, "control", "0.4.0", "\"lqr\"");
  git({"add", "-A"});
  git({"commit", "-q", "-m", "two"});
  REQUIRE(cli({"index", "update", "remote"}).ok());
  CHECK(json::parse(cli({"package", "search", "control", "--json"}).stdout_text)[0]["version"] == "0.4.0");
  // when its copy was fetched, for the Launcher's "read 2 h ago" (P9, M1)
  const json fetched = json::parse(cli({"index", "list", "--json"}).stdout_text)[0]["fetched"];
  REQUIRE(fetched.is_string());
  CHECK_THAT(fetched.get<std::string>(), Catch::Matchers::Matches("\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}Z"));
  REQUIRE(cli({"index", "remove", "remote"}).ok());
  CHECK_FALSE(fs::exists(kHome / "cache" / "indexes" / "remote"));
}

// ── installing by name from the indexes (pb#256) ──

namespace {

// An index entry of kind demo-kit whose git source can't be reached, with the kept copy an install of that version
// takes instead (as a restore does), so the tests never need the network.
void kit_entry(const fs::path& root, const std::string& name, const std::string& version, const std::string& deps = "") {
  fs::create_directories(root / "packages" / name);
  std::ofstream(root / "packages" / name / (version + ".toml"))
      << "paperboat-package = 1\n[package]\nname = \"" << name << "\"\nversion = \"" << version << "\"\ndescription = \"" << name << " kit\"\n"
      << deps
      << "[[addon]]\nkind = \"demo-kit\"\nname = \"" << name << "\"\nprovides = [\"" << name << "_block\"]\n"
      << "source = { git = \"https://example.invalid/" << name << ".git\", tag = \"v" << version << "\", commit = \"0123456789abcdef0123456789abcdef01234567\" }\n";
}
// its kept copy: at the entry's commit, as kept_addon keys it
void keep_kit(const std::string& name, const std::string& version) {
  const fs::path kept = kHome / "packages" / "src" / name / (version + "-addons") / ("demo-kit-" + name + "-0123456789abcdef0123456789abcdef01234567");
  fs::create_directories(kept);
  std::ofstream(kept / "kit.toml") << "name = \"" << name << "\"\n";
}

}  // namespace

TEST_CASE("package install <name>: the newest version that fits, its dependencies first, recorded as from its index", "[cli][index]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path lab = index_folder("labi");
  kit_entry(lab, "ctl", "0.2.0");
  kit_entry(lab, "ctl", "0.3.0", "[dependencies]\nopt = \"^0.1.0\"\n");
  kit_entry(lab, "opt", "0.1.1");
  keep_kit("ctl", "0.3.0");
  keep_kit("opt", "0.1.1");
  REQUIRE(cli({"index", "add", "labi", lab.string()}).ok());

  CHECK_THAT(cli({"package", "install", "nothing-here"}).stderr_text, ContainsSubstring("no package nothing-here in the indexes"));
  CHECK_THAT(cli({"package", "install", "ctl@^9.0.0"}).stderr_text, ContainsSubstring("no version of ctl in ^9.0.0"));

  // a dry run (QA on 0.3.1, B8): the plan, exit 0, one JSON document, and nothing written: no package, no record, no
  // index-seen hash (it wrote installed.toml outside the packages write lock, and failed)
  const auto read = [](const fs::path& f) { return fs::exists(f) ? slurp(f) : std::string("(none)"); };
  const std::string state_before = read(kHome / "packages" / "installed.toml"), seen_before = read(kHome / "packages" / "index-seen.toml");
  for (const bool as_json : {false, true}) {
    std::vector<std::string> args = {"package", "install", "ctl", "--dry-run"};
    if (as_json) args.push_back("--json");
    const auto d = cli(args);
    INFO(d.stdout_text << d.stderr_text);
    CHECK(d.ok());
    if (as_json) {
      json plan = json::parse(d.stdout_text, nullptr, false);  // not const: a missing key reads as null
      CHECK(plan["ok"] == true);  // one document: the plan
      // and its dependency's plan in it, under its row, never on stderr (#387)
      REQUIRE(plan["dependencies"].size() == 1);
      CHECK(plan["dependencies"][0]["name"] == "opt");
      CHECK(plan["dependencies"][0]["plan"]["package"]["version"] == "0.1.1");
      CHECK(plan["dependencies"][0]["plan"]["addons"].size() == 1);
      CHECK(d.stderr_text.empty());
    }
    CHECK(packages_installed().empty());
    CHECK(read(kHome / "packages" / "installed.toml") == state_before);
    CHECK(read(kHome / "packages" / "index-seen.toml") == seen_before);
  }
  CHECK(slurp(log).empty());  // no handler asked

  auto r = cli({"package", "install", "ctl"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  const auto pk = packages_installed();
  REQUIRE(pk.size() == 2);
  const auto by = [&](const std::string& n) {
    for (const auto& p : pk)
      if (p["name"] == n) return p;
    return json();
  };
  CHECK(by("ctl")["version"] == "0.3.0");
  CHECK(by("ctl")["source"] == "index:labi ctl@0.3.0");
  CHECK(by("opt")["version"] == "0.1.1");  // its dependency, installed with it
  CHECK(by("opt")["source"] == "index:labi opt@0.1.1");
  const std::string calls = slurp(log);
  CHECK(calls.find("kit install opt") < calls.find("kit install ctl"));

  // the index gets opt 0.1.2: update takes it from the index
  kit_entry(lab, "opt", "0.1.2");
  keep_kit("opt", "0.1.2");
  r = cli({"package", "update", "opt"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("updated opt 0.1.1 → 0.1.2"));
  REQUIRE(cli({"package", "remove", "ctl"}).ok());
  REQUIRE(cli({"package", "remove", "opt"}).ok());
  REQUIRE(cli({"index", "remove", "labi"}).ok());
  remove_app("demo");
}

TEST_CASE("package install <name>: a dependency it installed is removed again when the package fails", "[cli][index]") {
  handler_app("demo-kit");
  const fs::path lab = index_folder("labf");
  kit_entry(lab, "brk", "1.0.0", "[dependencies]\ndep = \"^1.0.0\"\n");
  kit_entry(lab, "dep", "1.0.0");
  keep_kit("dep", "1.0.0");  // brk has no kept copy and its repository can't be reached: it fails
  REQUIRE(cli({"index", "add", "labf", lab.string()}).ok());
  const auto r = cli({"package", "install", "brk"});
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("dep, installed for it, removed again"));
  CHECK(packages_installed().empty());
  REQUIRE(cli({"index", "remove", "labf"}).ok());
  remove_app("demo");
}

// QA of 0.7.0, P2 and N14a: with no git, every command said its index "can't be reached" with nothing after the colon,
// and index list put the whole error in its PACKAGES column.
TEST_CASE("an index with no git on PATH: said as git missing, not offline; index list says it once, short", "[cli][index]") {
  const fs::path remote = index_folder("nogit");
  index_entry(remote, "control", "0.3.0", "\"lqr\"");
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  const std::string url = "file://" + remote.string();
  const fs::path none = kHome / "no-git-bin";  // a PATH with no git in it
  fs::create_directories(none);
  const std::vector<std::pair<std::string, std::string>> nogit = {{"PATH", none.string()}};
  // never fetched, so no copy: refused, with git's absence as the reason
  auto r = cli({"index", "add", "nogit", url}, {}, nogit);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("can't be reached, and no copy of it is here: could not fetch " + url + ": git is not installed"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("offline"));
  // added while git works, its copy then gone: every command says why, and none says offline
  REQUIRE(cli({"index", "add", "nogit", url}).ok());
  fs::remove_all(kHome / "cache" / "indexes" / "nogit");
  r = cli({"package", "search", "control"}, {}, nogit);
  CHECK_THAT(r.stderr_text, ContainsSubstring("skipping index nogit: index nogit can't be reached, and no copy of it is here: could not fetch " + url + ": git is not installed"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("offline"));
  r = cli({"app", "list"}, {}, nogit);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no index could be read (git is not installed)"));
  // index list: a short word in the column, the error once below it
  r = cli({"index", "list"}, {}, nogit);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("✗ unreachable"));
  std::size_t said = 0;
  for (std::size_t at = 0; (at = r.stdout_text.find("git is not installed", at)) != std::string::npos; ++at) ++said;
  CHECK(said == 1);
  const auto table = r.stdout_text.substr(0, r.stdout_text.find("\n\n"));  // the table: no error in it
  CHECK_THAT(table, !ContainsSubstring("git is not installed"));
  REQUIRE(cli({"index", "remove", "nogit"}).ok());
}

TEST_CASE("an index offline: the cache is used and said, an explicit update fails, and the network isn't tried on every command (review of pb#282)", "[cli][index]") {
  const fs::path remote = index_folder("faraway");
  index_entry(remote, "control", "0.3.0", "\"lqr\"");
  std::ofstream(remote / "packages" / "control" / "0.9.0.toml") << "not toml [";  // one bad entry: skipped and said, never hiding the rest
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  REQUIRE(cli({"index", "add", "faraway", "file://" + remote.string()}).ok());
  auto r = cli({"package", "search", "control", "--json"});
  CHECK(json::parse(r.stdout_text)[0]["version"] == "0.3.0");
  CHECK_THAT(r.stderr_text, ContainsSubstring("control/0.9.0.toml doesn't read"));
  // an update that finds a copy says it is up to date; one that had none fetched it (#372)
  r = cli({"index", "update", "faraway"});
  CHECK_THAT(r.stdout_text, ContainsSubstring("index faraway is up to date"));
  fs::remove_all(kHome / "cache" / "indexes" / "faraway");
  r = cli({"index", "update", "faraway"});
  CHECK_THAT(r.stdout_text, ContainsSubstring("index faraway fetched"));
  CHECK(json::parse(cli({"index", "list", "--json"}).stdout_text)[0]["state"] == "ok");

  fs::remove_all(remote);  // the network is gone
  r = cli({"index", "update", "faraway"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("offline: using the cache from"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("there is no repository there, or it is private)"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("fatal"));  // git's own words (#687)
  // plain index list says so beside the count
  const auto plain = cli({"index", "list"});
  CHECK_THAT(plain.stdout_text, ContainsSubstring("1 · offline"));
  CHECK_THAT(plain.stdout_text + plain.stderr_text, !ContainsSubstring("fatal"));
  // the Launcher names it in words, from the state and the copy's time: never git's stderr
  const json listed = json::parse(cli({"index", "list", "--json"}).stdout_text);
  const auto faraway = std::ranges::find_if(listed, [](const json& i) { return i["name"] == "faraway"; });
  REQUIRE(faraway != listed.end());
  CHECK((*faraway)["state"] == "offline");
  CHECK((*faraway)["error"] == "");
  CHECK((*faraway)["fetched"].is_string());
  CHECK((*faraway)["packages"] == 1);
  // QA N14: git's words on the line they explain, never a ")" on a line of its own
  CHECK(r.stderr_text.find("\n)") == std::string::npos);
  CHECK(r.stderr_text.find(")\n") != std::string::npos);
  // and an index that can't be reached isn't added, said as unreachable, not as "not an index"
  r = cli({"index", "add", "faraway2", "file://" + remote.string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, StartsWith("paperboat: index faraway2 can't be reached, and no copy of it is here: could not fetch file://"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("not an index"));
  CHECK_THAT(r.stderr_text, !ContainsSubstring("fatal"));
  // the cache is an hour old: the next command tries once, then backs off instead of trying on every command
  const fs::path cache = kHome / "cache" / "indexes" / "faraway";
  fs::last_write_time(cache / ".paperboat-fetched", fs::file_time_type::clock::now() - std::chrono::hours(2));
  fs::remove(cache / ".paperboat-failed");
  r = cli({"package", "search", "control", "--json"});
  CHECK(json::parse(r.stdout_text)[0]["version"] == "0.3.0");
  CHECK_THAT(r.stderr_text, ContainsSubstring("offline: using the cache from"));
  r = cli({"package", "search", "control", "--json"});
  CHECK(json::parse(r.stdout_text)[0]["version"] == "0.3.0");
  CHECK_THAT(r.stderr_text, ContainsSubstring("not tried again until"));
  REQUIRE(cli({"index", "remove", "faraway"}).ok());
}

TEST_CASE("two refreshes of an index at once: from a cold cache both read it, and a stale one is fetched once, never called offline (pb#365)", "[cli][index]") {
  const fs::path remote = index_folder("together");
  index_entry(remote, "control", "0.3.0", "\"lqr\"");
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  REQUIRE(cli({"index", "add", "together", "file://" + remote.string()}).ok());
  const fs::path indexes = kHome / "cache" / "indexes", cache = indexes / "together";
  const auto fetching = [&] {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(indexes, ec))
      if (e.path().filename().string().starts_with("together.fetching")) return true;
    return false;
  };
  // the first holds after its clone, its folder whole; the second starts then (the old code failed it on that folder)
  const auto both = [&](const std::string& name) {
    const fs::path go = kHome / ("go-" + name);
    auto first = std::async(std::launch::async, [&] {
      return cli({"package", "search", "control", "--json"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", "index-fetched:" + go.string()}});
    });
    for (int i = 0; i < 400 && !fetching(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    REQUIRE(fetching());
    auto second = std::async(std::launch::async, [&] { return cli({"package", "search", "control", "--json"}); });
    std::this_thread::sleep_for(std::chrono::milliseconds(500));  // the second waits for the first's lock meanwhile
    std::ofstream(go) << "go\n";
    return std::pair{first.get(), second.get()};
  };

  fs::remove_all(cache);  // cold: no copy yet
  auto [a, b] = both("cold");
  INFO(a.stderr_text << "\n"
                     << b.stderr_text);
  REQUIRE(a.ok());
  REQUIRE(b.ok());
  CHECK(json::parse(a.stdout_text)[0]["version"] == "0.3.0");
  CHECK(json::parse(b.stdout_text)[0]["version"] == "0.3.0");
  CHECK_FALSE(fetching());
  CHECK_FALSE(fs::exists(cache / ".paperboat-failed"));

  // stale: an hour old, so both would fetch; the second finds it fetched once it has the lock
  fs::last_write_time(cache / ".paperboat-fetched", fs::file_time_type::clock::now() - std::chrono::hours(2));
  auto [c, d] = both("stale");
  INFO(c.stderr_text << "\n"
                     << d.stderr_text);
  REQUIRE(c.ok());
  REQUIRE(d.ok());
  CHECK_THAT(c.stderr_text + d.stderr_text, !ContainsSubstring("offline"));
  CHECK_FALSE(fetching());
  CHECK_FALSE(fs::exists(cache / ".paperboat-failed"));
  CHECK(json::parse(d.stdout_text)[0]["version"] == "0.3.0");
  REQUIRE(cli({"index", "remove", "together"}).ok());
}

// ── review of pb#283: the whole plan first, the newest version across indexes, a rewritten entry never silently taken ──

TEST_CASE("package install <name>: a failure rolls back the whole closure, and a diamond installs each package once", "[cli][index]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path lab = index_folder("labc");
  kit_entry(lab, "top", "1.0.0", "[dependencies]\nmid = \"*\"\n");  // top's own add-on can't be fetched: it fails
  kit_entry(lab, "mid", "1.0.0", "[dependencies]\nleaf = \"*\"\n");
  kit_entry(lab, "leaf", "1.0.0");
  keep_kit("mid", "1.0.0");
  keep_kit("leaf", "1.0.0");
  kit_entry(lab, "dtop", "1.0.0", "[dependencies]\na = \"*\"\nc = \"*\"\n");
  kit_entry(lab, "a", "1.0.0", "[dependencies]\nc = \"*\"\n");
  kit_entry(lab, "c", "1.0.0");
  for (const char* n : {"dtop", "a", "c"}) keep_kit(n, "1.0.0");
  REQUIRE(cli({"index", "add", "labc", lab.string()}).ok());

  auto r = cli({"package", "install", "top"});
  CHECK(r.exit_code != 0);
  CHECK(packages_installed().empty());  // mid and leaf, installed for it, are both gone again
  CHECK_THAT(r.stderr_text, ContainsSubstring("removed again"));

  fs::remove(log);
  r = cli({"package", "install", "dtop"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed().size() == 3);
  const std::string calls = slurp(log);
  CHECK(calls.find("kit install c") != std::string::npos);
  CHECK(calls.find("kit install c") == calls.rfind("kit install c"));  // c once
  CHECK(calls.find("kit install c") < calls.find("kit install a"));
  CHECK(calls.find("kit install a") < calls.find("kit install dtop"));
  for (const char* n : {"dtop", "a", "c"}) REQUIRE(cli({"package", "remove", n}).ok());
  REQUIRE(cli({"index", "remove", "labc"}).ok());
  remove_app("demo");
}

TEST_CASE("a package name belongs to the first index that lists it; a later index never takes it over (dependency confusion)", "[cli][index]") {
  handler_app("demo-kit");
  const fs::path first = index_folder("first"), second = index_folder("second");
  kit_entry(first, "nx", "1.0.0");
  kit_entry(second, "nx", "2.0.0");  // a newer dup in a later index: must not win
  kit_entry(first, "own", "1.0.0", "[dependencies]\ndep = \"*\"\n");
  kit_entry(first, "dep", "1.0.0");
  kit_entry(second, "dep", "9.0.0");  // nor for a dependency
  for (const auto& [n, v] : std::vector<std::pair<std::string, std::string>>{{"nx", "1.0.0"}, {"nx", "2.0.0"}, {"own", "1.0.0"}, {"dep", "1.0.0"}})
    keep_kit(n, v);
  REQUIRE(cli({"index", "add", "first", first.string()}).ok());
  REQUIRE(cli({"index", "add", "second", second.string()}).ok());

  // search shows the later index's listing as shadowed
  const auto found = json::parse(cli({"package", "search", "nx", "--json"}).stdout_text);
  REQUIRE(found.size() == 2);
  for (const auto& f : found) CHECK(f["shadowed"] == (f["index"] == "second"));

  auto r = cli({"package", "install", "nx"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("nx is also in index second"));
  REQUIRE(cli({"package", "install", "own"}).ok());
  std::map<std::string, std::string> source;
  for (const auto& p : packages_installed()) source[p["name"]] = p["source"];
  CHECK(source["nx"] == "index:first nx@1.0.0");    // not second's 2.0.0
  CHECK(source["dep"] == "index:first dep@1.0.0");  // a dependency too
  // an installed package stays bound to its index: update never moves it to second's 2.0.0
  CHECK_THAT(cli({"package", "update", "nx"}).stdout_text, ContainsSubstring("nx 1.0.0 is the newest"));

  // chosen on purpose, per package: --index
  for (const char* n : {"nx", "own", "dep"}) REQUIRE(cli({"package", "remove", n}).ok());
  keep_kit("nx", "2.0.0");  // removing nx took its kept copies with it
  r = cli({"package", "install", "nx", "--index", "second"});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed()[0]["source"] == "index:second nx@2.0.0");
  CHECK(cli({"package", "install", "zz", "--index", "nowhere"}).exit_code == 2);
  REQUIRE(cli({"package", "remove", "nx"}).ok());
  REQUIRE(cli({"index", "remove", "first"}).ok());
  REQUIRE(cli({"index", "remove", "second"}).ok());
  remove_app("demo");
}

TEST_CASE("an index that rewrote an installed version is said, and never silently repins it (review of pb#282)", "[cli][index]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "demo-list.json") << R"([{"name":"rw"}])";
  const fs::path lab = index_folder("labr");
  kit_entry(lab, "rw", "1.0.0");
  keep_kit("rw", "1.0.0");
  REQUIRE(cli({"index", "add", "labr", lab.string()}).ok());
  REQUIRE(cli({"package", "install", "rw"}).ok());
  // the index force-rewrites rw 1.0.0 to another commit
  std::ofstream(lab / "packages" / "rw" / "1.0.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"rw\"\nversion = \"1.0.0\"\n[[addon]]\nkind = \"demo-kit\"\nname = \"rw\"\n"
      << "source = { git = \"https://example.invalid/rw.git\", tag = \"v1.0.0\", commit = \"fedcba9876543210fedcba9876543210fedcba98\" }\n";
  auto r = cli({"package", "update", "rw"});
  CHECK_THAT(r.stderr_text, ContainsSubstring("index labr rewrote rw 1.0.0"));
  auto d = json::parse(cli({"package", "doctor", "--json"}).stdout_text);
  std::string all;
  for (const auto& p : d["problems"]) all += p["what"].get<std::string>() + "\n";
  CHECK_THAT(all, ContainsSubstring("index labr rewrote rw 1.0.0"));
  // removed and installed again: refused, unless the rewrite is taken on purpose
  REQUIRE(cli({"package", "remove", "rw"}).ok());
  r = cli({"package", "install", "rw"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("--accept-rewrite"));
  CHECK(packages_installed().empty());
  REQUIRE(cli({"index", "remove", "labr"}).ok());
  remove_app("demo");
}

// ── signed indexes (pb#256): SHA256SUMS signed with ssh-keygen -Y sign (namespace paperboat-index), the key the trust ──

namespace {

// A throwaway Ed25519 key (no passphrase, as CI's) and its public line.
std::string test_key(const fs::path& file) {
  fs::create_directories(file.parent_path());
  fs::remove(file);
  fs::remove(file.string() + ".pub");
  REQUIRE(ProcessRunner::run_sync({"ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "test", "-f", file.string()}, {}, {}, std::chrono::seconds(20)).ok());
  std::ifstream in(file.string() + ".pub");
  std::string line;
  std::getline(in, line);
  return line;
}
ProcessResult sign(const fs::path& index, const fs::path& key) {
  return ProcessRunner::run_sync({"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/sign_index.py", index.string(), key.string()}, {}, {},
                                 std::chrono::seconds(30));
}

}  // namespace

TEST_CASE("a signed index: its signature checked against the recorded key; an entry that doesn't match is skipped", "[cli][index]") {
  const fs::path idx = index_folder("signed"), key = kHome / "keys" / "index";
  const std::string pub = test_key(key);
  index_entry(idx, "control", "0.3.0", "\"lqr\"");
  index_entry(idx, "optimization", "0.1.1", "\"qp\"");
  auto s = sign(idx, key);
  INFO(s.stderr_text);
  REQUIRE(s.ok());
  REQUIRE(fs::exists(idx / "SHA256SUMS"));
  REQUIRE(fs::exists(idx / "SHA256SUMS.sig"));

  auto r = cli({"index", "add", "signed", idx.string(), "--key", pub});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(cli({"index", "list", "--json"}).stdout_text)[0]["signed"] == true);
  CHECK(json::parse(cli({"package", "search", "o", "--json"}).stdout_text).size() == 2);

  // an entry changed after signing: skipped and said, the rest still read
  index_entry(idx, "control", "0.3.0", "\"lqr\", \"backdoor\"");
  r = cli({"package", "search", "o", "--json"});
  CHECK(json::parse(r.stdout_text).size() == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("control/0.3.0.toml doesn't match its signature"));
  // an entry added after signing: not signed, skipped
  index_entry(idx, "extra", "1.0.0", "\"x\"");
  CHECK_THAT(cli({"package", "search", "extra"}).stderr_text, ContainsSubstring("extra/1.0.0.toml isn't signed"));

  // the list itself changed, or signed by another key: the whole index is refused
  std::ofstream(idx / "SHA256SUMS", std::ios::app) << "0000000000000000000000000000000000000000000000000000000000000000  packages/x/1.0.0.toml\n";
  r = cli({"package", "search", "o", "--json"});
  CHECK(json::parse(r.stdout_text).empty());
  CHECK_THAT(r.stderr_text, ContainsSubstring("signature doesn't verify"));
  const fs::path other = kHome / "keys" / "other";
  test_key(other);
  REQUIRE(sign(idx, other).ok());
  CHECK_THAT(cli({"package", "search", "o"}).stderr_text, ContainsSubstring("signature doesn't verify"));
  REQUIRE(cli({"index", "remove", "signed"}).ok());

  // a key given for an index that isn't signed: refused
  const fs::path plain = index_folder("plain");
  index_entry(plain, "control", "0.3.0", "\"lqr\"");
  CHECK_THAT(cli({"index", "add", "plain", plain.string(), "--key", pub}).stderr_text, ContainsSubstring("isn't signed"));
  CHECK(cli({"index", "add", "plain", plain.string(), "--key", "not a key"}).exit_code == 2);
}

TEST_CASE("a package offer comes only from an entry its index's signature covers", "[cli][index][package-offer]") {
  direct_component_app();
  const fs::path idx = index_folder("offers-signed"), key = kHome / "keys" / "offers-signed";
  const std::string pub = test_key(key);
  component_entry(idx, "demo-suite", "1.0.0", "demo-kit", "kit-a");
  REQUIRE(sign(idx, key).ok());
  REQUIRE(cli({"index", "add", "offers-signed", idx.string(), "--key", pub}).ok());
  component_entry(idx, "demo-extra", "1.0.0", "demo-kit", "kit-x");  // added after signing

  json found = json::parse(cli({"package", "offer", "demo-kit", "kit-a", "--json"}).stdout_text);
  REQUIRE(found["offers"].size() == 1);
  CHECK(found["offers"][0]["index"] == "offers-signed");
  found = json::parse(cli({"package", "offer", "demo-kit", "kit-x", "--json"}).stdout_text);
  CHECK(found["offers"].empty());
  REQUIRE(cli({"index", "remove", "offers-signed"}).ok());
  remove_app("demo");
}

TEST_CASE("a part a package leaves out on this system is neither offered nor taken for installed", "[cli][index][package-offer]") {
  const fs::path log = direct_component_app(), data = kHome / "offer-left-out-data", index = index_folder("offers-left-out");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers-left-out\"\nsource = \"" << index.generic_string() << "\"\n";
  const std::string left_out = "[[addon]]\nkind = \"demo-kit\"\nname = \"kit-b\"\noptional = true\nhost = \">=99.0.0\"\nsource = { path = \"kits/kit-a\" }\n";
  package_index_entry(index, "demo-suite", "1.0.0",
                      "[[addon]]\nkind = \"demo-kit\"\nname = \"kit-c\"\noptional = true\nhost = \">=99.0.0\"\n"
                      "source = { git = \"https://example.org/kit-c.git\", tag = \"v1.0.0\", commit = \"" +
                          std::string(40, '1') + "\" }\n");
  CHECK(json::parse(cli({"package", "offer", "demo-kit", "kit-c", "--json"}, data).stdout_text)["offers"].empty());

  const fs::path package = package_folder("part-left-out", kKit + left_out);
  auto r = cli({"package", "install", "--from", package.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(cli({"package", "offer", "demo-kit", "kit-b", "--json"}, data).stdout_text)["already_installed"] == false);
  r = cli({"kit", "install", "kit-b"}, data);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());
  CHECK_THAT(slurp(log), ContainsSubstring("kit install kit-b\n"));
  REQUIRE(cli({"package", "remove", "part-left-out"}).ok());
  remove_app("demo");
}

TEST_CASE("an installed package is not offered again, whatever a newer version adds", "[cli][index][package-offer]") {
  direct_component_app();
  const fs::path data = kHome / "offer-again-data", index = index_folder("offers-again");
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers-again\"\nsource = \"" << index.generic_string() << "\"\n";
  const std::string sha = installable_offer_index(index);
  const auto installed = cli({"package", "install", "demo-suite"}, data, web());
  INFO(installed.stderr_text);
  REQUIRE(installed.ok());
  package_index_entry(index, "demo-suite", "2.0.0",
                      url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") + url_addon("demo-kit", "kit-z", "kit-suite.tar.gz", sha, "kit-b"));
  const json found = json::parse(cli({"package", "offer", "demo-kit", "kit-z", "--json"}, data).stdout_text);
  CHECK(found["already_installed"] == false);
  CHECK(found["offers"].empty());
  REQUIRE(cli({"package", "remove", "demo-suite"}).ok());
  remove_app("demo");
}

TEST_CASE("an app's install is handed over as typed when nothing is offered or taken", "[cli][index][package-offer]") {
  direct_component_app();
  const fs::path data = kHome / "offer-exec-data", index = index_folder("offers-exec"), parent = kHome / "demo-parent";
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"offers-exec\"\nsource = \"" << index.generic_string() << "\"\n";
  component_entry(index, "demo-suite", "1.0.0", "demo-kit", "kit-a");
  // what started the app: paperboat hands over (the test is its parent), it doesn't wait on a child
  std::ofstream(kHome / "apps" / "demo" / "bin" / "demo") << "#!/bin/sh\nps -o command= -p $PPID > '" << parent.string() << "'\n";
  for (const std::vector<std::string>& words : {std::vector<std::string>{"kit", "install", "not-indexed"},
                                                {"kit", "install", "kit-a"},
                                                {"kit", "install", "kit-a", "--only"},
                                                {"kit", "install", "kit-a", "--yes", "--only"}}) {
    fs::remove(parent);
    REQUIRE(cli(words, data).ok());
    CHECK_THAT(slurp(parent), ContainsSubstring("paperboat_cli_tests"));
  }
  CHECK(packages_installed().empty());
  remove_app("demo");
}

TEST_CASE("an index that declares its key is trusted on first add; one that declares signing with no key recorded is refused", "[cli][index]") {
  const fs::path idx = index_folder("tofu"), key = kHome / "keys" / "tofu";
  const std::string pub = test_key(key);
  std::ofstream(idx / "index.toml") << "paperboat-index = 1\nname = \"tofu\"\n[signing]\nkey = \"" << pub << "\"\n";
  index_entry(idx, "control", "0.3.0", "\"lqr\"");
  REQUIRE(sign(idx, key).ok());
  auto r = cli({"index", "add", "tofu", idx.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text + r.stdout_text, ContainsSubstring("trusting the key it declares"));
  CHECK(json::parse(cli({"package", "search", "control", "--json"}).stdout_text).size() == 1);
  REQUIRE(cli({"index", "remove", "tofu"}).ok());
  // recorded without a key (as an older paperboat did), an index that says it is signed is never read unchecked
  std::ofstream(kHome / "indexes.toml") << "[[index]]\nname = \"tofu\"\nsource = \"" << idx.string() << "\"\n";
  r = cli({"package", "search", "control", "--json"});
  CHECK(json::parse(r.stdout_text).empty());
  CHECK_THAT(r.stderr_text, ContainsSubstring("no key is recorded for it"));
  fs::remove(kHome / "indexes.toml");
}

TEST_CASE("a signed index's serial only goes up: an older signed snapshot is refused; a recorded key is exactly one key", "[cli][index]") {
  const fs::path idx = index_folder("replay"), key = kHome / "keys" / "replay", old = kHome / "replay-old";
  const std::string pub = test_key(key);
  index_entry(idx, "control", "0.3.0", "\"lqr\"");
  index_entry(idx, "gone", "1.0.0", "\"x\"");
  REQUIRE(sign(idx, key).ok());
  CHECK_THAT(slurp(idx / "index.toml"), ContainsSubstring("serial = "));
  fs::remove_all(old);
  fs::copy(idx, old, fs::copy_options::recursive);  // the snapshot an attacker keeps
  REQUIRE(cli({"index", "add", "replay", idx.string(), "--key", pub}).ok());
  fs::remove_all(idx / "packages" / "gone");
  index_entry(idx, "control", "0.4.0", "\"lqr\"");
  REQUIRE(sign(idx, key).ok());
  CHECK(json::parse(cli({"package", "search", "o", "--json"}).stdout_text).size() == 1);  // seen: the newer serial
  // the old snapshot back (0.4.0 gone, the removed package returning), validly signed: refused
  fs::remove_all(idx);
  fs::copy(old, idx, fs::copy_options::recursive);
  auto r = cli({"package", "search", "o", "--json"});
  CHECK(json::parse(r.stdout_text).empty());
  CHECK_THAT(r.stderr_text, ContainsSubstring("an old snapshot replayed, refused"));
  // signed without a serial: refused
  std::ofstream(idx / "index.toml") << "paperboat-index = 1\nname = \"replay\"\n";
  std::ofstream(idx / "SHA256SUMS") << "";
  REQUIRE(ProcessRunner::run_sync({"python3", "-c",
                                   "import sys,hashlib,pathlib,subprocess;r=pathlib.Path(sys.argv[1]);"
                                   "(r/'SHA256SUMS').write_text(hashlib.sha256((r/'index.toml').read_bytes()).hexdigest()+'  index.toml\\n');"
                                   "(r/'SHA256SUMS.sig').unlink();subprocess.run(['ssh-keygen','-q','-Y','sign','-f',sys.argv[2],'-n','paperboat-index',str(r/'SHA256SUMS')],check=True)",
                                   idx.string(), key.string()},
                                  {}, {}, std::chrono::seconds(30))
              .ok());
  CHECK_THAT(cli({"package", "search", "o"}).stderr_text, ContainsSubstring("signed without a serial"));
  REQUIRE(cli({"index", "remove", "replay"}).ok());  // forgets its serial: added again, the old snapshot is fresh trust
  CHECK(slurp(kHome / "index-serials.toml").find("replay") == std::string::npos);

  // indexes.toml edited by hand: a key with a second one after a newline, or anything but one key, is refused; one key
  // with its .pub comment is that key
  const std::string bare = pub.substr(0, pub.find(' ', 12));
  fs::remove_all(idx);
  fs::copy(old, idx, fs::copy_options::recursive);
  for (const std::string& bad : std::vector<std::string>{bare + "\nssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
                                                         bare + " test\nssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", "ssh-rsa AAAA"}) {
    std::ofstream(kHome / "indexes.toml") << "[[index]]\nname = \"replay\"\nsource = \"" << idx.string() << "\"\nkey = " << json(bad).dump() << "\n";
    r = cli({"package", "search", "o", "--json"});
    CHECK(json::parse(r.stdout_text).empty());
    CHECK_THAT(r.stderr_text, ContainsSubstring("isn't one Ed25519 public key"));
  }
  for (const std::string& good : {bare, bare + " paperboat-index"}) {
    std::ofstream(kHome / "indexes.toml") << "[[index]]\nname = \"replay\"\nsource = \"" << idx.string() << "\"\nkey = \"" << good << "\"\n";
    CHECK(json::parse(cli({"package", "search", "o", "--json"}).stdout_text).size() == 2);
  }
  fs::remove(kHome / "indexes.toml");
}

namespace {

// A signed index served from git (file://), as paperboatlab's is from GitHub, added with its key.
void signed_git_index(const std::string& name) {
  const fs::path idx = index_folder(name), key = kHome / "keys" / name;
  const std::string pub = test_key(key);
  index_entry(idx, "control", "0.3.0", "\"lqr\"");
  REQUIRE(sign(idx, key).ok());
  for (std::vector<std::string> args : {std::vector<std::string>{"init", "-q", "-b", "main"}, {"add", "-A"}, {"commit", "-q", "-m", "one"}}) {
    args.insert(args.begin(), {"git", "-C", idx.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  }
  const auto r = cli({"index", "add", name, "file://" + idx.string(), "--key", pub});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
}
bool lists_control(const ProcessResult& r) {
  const auto j = json::parse(r.stdout_text, nullptr, false);
  return r.ok() && j.is_array() && !j.empty() && j[0]["name"] == "control";
}
void wait_for(const fs::path& f) {
  for (int i = 0; i < 400 && !fs::exists(f); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  REQUIRE(fs::exists(f));
}
ProcessResult search_held(const std::string& hold) {
  return cli({"package", "search", "control", "--json"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", hold}});
}

}  // namespace

TEST_CASE("two reads of a signed index at once both read it: its serial is recorded under a lock, from a file of each its own (pb#367)", "[cli][index]") {
  signed_git_index("serialrace");
  const fs::path go = kHome / "go-serial";
  fs::remove(go), fs::remove(go.string() + ".held");
  fs::remove(kHome / "index-serials.toml");  // both see a serial new here, as on a fresh install
  // the first holds between writing its serial and renaming it into place; the second writes its own meanwhile
  auto first = std::async(std::launch::async, [&] { return search_held("serial-written:" + go.string()); });
  wait_for(go.string() + ".held");
  auto second = std::async(std::launch::async, [&] { return cli({"package", "search", "control", "--json"}); });
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  std::ofstream(go) << "go\n";
  const auto a = first.get(), b = second.get();
  INFO(a.stderr_text << "\n"
                     << b.stderr_text);
  CHECK(lists_control(a));
  CHECK(lists_control(b));
  CHECK(toml::parse_file((kHome / "index-serials.toml").string())["serialrace"].value_or(std::int64_t{0}) > 0);

  // and many rounds from a cold cache, as QA's repro: two searches at once, never one that lists nothing
  const fs::path cache = kHome / "cache" / "indexes" / "serialrace";
  int lost = 0;
  for (int round = 0; round < 15; ++round) {
    fs::remove_all(cache), fs::remove(kHome / "index-serials.toml");
    auto x = std::async(std::launch::async, [&] { return cli({"package", "search", "control", "--json"}); });
    auto y = std::async(std::launch::async, [&] { return cli({"package", "search", "control", "--json"}); });
    const auto rx = x.get(), ry = y.get();
    if (!lists_control(rx) || !lists_control(ry)) ++lost, UNSCOPED_INFO(rx.stderr_text << "\n"
                                                                                       << ry.stderr_text);
  }
  CHECK(lost == 0);
  REQUIRE(cli({"index", "remove", "serialrace"}).ok());
}

TEST_CASE("index files aren't left behind: a serial that can't be recorded says why, and a killed fetch's folder goes (pb#374)", "[cli][index]") {
  signed_git_index("leftover");
  const fs::path serials = kHome / "index-serials.toml";
  const auto temps = [] {
    std::vector<std::string> out;
    for (const auto& e : fs::directory_iterator(kHome))
      if (const auto n = e.path().filename().string(); n.starts_with("index-serials.toml.") && n != "index-serials.toml.lock") out.push_back(n);
    return out;
  };
  const auto said = ContainsSubstring("index leftover: couldn't record serial");

  // the record can't be renamed into place (a folder is there): every command that reads the index says so
  fs::remove(serials);
  fs::create_directories(serials);
  const auto r = cli({"package", "search", "control", "--json"});
  CHECK(lists_control(r));
  CHECK_THAT(r.stderr_text, said && ContainsSubstring("can't write " + serials.string() + ": is a directory"));
  CHECK_THAT(cli({"index", "list"}).stderr_text, said);
  CHECK_THAT(cli({"index", "update", "leftover"}).stderr_text, said);
  CHECK(temps() == std::vector<std::string>{});
  fs::remove_all(serials);

  // the record can't be written at all, the home read-only (root writes it anyway): the write's own error
  if (::geteuid() != 0) {
    const struct ReadOnly {
      fs::perms was = fs::status(kHome).permissions();
      ReadOnly() { fs::permissions(kHome, fs::perms::owner_read | fs::perms::owner_exec); }
      ~ReadOnly() { fs::permissions(kHome, was); }
    } read_only;
    for (const auto& args : {std::vector<std::string>{"package", "search", "control", "--json"}, {"index", "list"}})
      CHECK_THAT(cli(args).stderr_text, said && ContainsSubstring("permission is denied") && !ContainsSubstring("cannot rename"));
  }

  // what a fetch killed before its swap leaves: the next fetch takes it away
  const fs::path left = kHome / "cache" / "indexes" / "leftover.fetching-1";
  fs::create_directories(left / "packages");
  REQUIRE(cli({"index", "update", "leftover"}).ok());
  CHECK_FALSE(fs::exists(left));
  REQUIRE(cli({"index", "remove", "leftover"}).ok());
}

TEST_CASE("a read during index update never sees the copy half swapped: reads hold the index shared, the fetch exclusive (pb#367)", "[cli][index]") {
  signed_git_index("swaprace");
  const fs::path go_read = kHome / "go-read", go_swap = kHome / "go-swap";
  for (const auto& f : {go_read, go_swap}) fs::remove(f), fs::remove(f.string() + ".held");
  // a read that has checked the copy and not read it yet; a forced update then wants to swap it
  auto read = std::async(std::launch::async, [&] { return search_held("index-refreshed:" + go_read.string()); });
  wait_for(go_read.string() + ".held");
  auto update = std::async(std::launch::async, [&] {
    return cli({"index", "update", "swaprace"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", "index-swap:" + go_swap.string()}});
  });
  for (int i = 0; i < 30 && !fs::exists(go_swap.string() + ".held"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const bool swapped_under_the_read = fs::exists(go_swap.string() + ".held");
  std::ofstream(go_read) << "go\n";
  const auto r = read.get();
  INFO(r.stderr_text);
  CHECK_FALSE(swapped_under_the_read);  // the update waited for the read
  CHECK(lists_control(r));
  wait_for(go_swap.string() + ".held");  // then it swaps
  std::ofstream(go_swap) << "go\n";
  const auto u = update.get();
  INFO(u.stderr_text);
  CHECK(u.ok());

  // and many rounds: forced updates in a loop, reads in another, every read lists the index
  std::atomic<bool> updating = true;
  auto updates = std::async(std::launch::async, [&] {
    int failed = 0;
    for (int i = 0; i < 10; ++i) failed += cli({"index", "update", "swaprace"}).ok() ? 0 : 1;
    updating = false;
    return failed;
  });
  int reads = 0, lost = 0;
  while (updating) {
    const auto x = cli({"package", "search", "control", "--json"});
    ++reads;
    if (!lists_control(x)) ++lost, UNSCOPED_INFO(x.stderr_text);
  }
  CHECK(updates.get() == 0);
  CHECK(reads > 0);
  CHECK(lost == 0);
  REQUIRE(cli({"index", "remove", "swaprace"}).ok());
}

TEST_CASE("a refresh never waits for a read: its own command's returns at once, another's after a bounded wait, using the copy (pb#367)", "[cli][index]") {
  signed_git_index("held");
  // one command: load_indexes keeps each index read (shared), then refreshes it forced; flock is per open file, so
  // waiting for the lock alone would wait for itself
  const auto start = std::chrono::steady_clock::now();
  auto r = cli({"package", "search", "control", "--json"}, {}, {{"PAPERBOAT_TEST_REFRESH_AFTER_LOAD", "1"}});
  INFO(r.stderr_text);
  CHECK(lists_control(r));
  CHECK_THAT(r.stderr_text, ContainsSubstring("index held is in use by this command: using the copy from"));
  CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));

  // another command reads it (an install holds it for minutes); a refresh that is due, and a forced one, use the copy
  const fs::path go = kHome / "go-held", stamp = kHome / "cache" / "indexes" / "held" / ".paperboat-fetched";
  fs::remove(go), fs::remove(go.string() + ".held");
  auto reader = std::async(std::launch::async, [&] { return search_held("index-refreshed:" + go.string()); });
  wait_for(go.string() + ".held");
  fs::last_write_time(stamp, fs::file_time_type::clock::now() - std::chrono::hours(2));
  const std::vector<std::pair<std::string, std::string>> short_wait = {{"PAPERBOAT_TEST_INDEX_WAIT_MS", "500"}};
  r = cli({"package", "search", "control", "--json"}, {}, short_wait);
  INFO(r.stderr_text);
  CHECK(lists_control(r));
  CHECK_THAT(r.stderr_text, ContainsSubstring("index held is in use by another command: using the copy from"));
  CHECK_FALSE(fs::exists(kHome / "cache" / "indexes" / "held" / ".paperboat-failed"));  // in use isn't offline
  {
    const json listed = json::parse(cli({"index", "list", "--json"}, {}, short_wait).stdout_text);  // the Launcher's note, not a failure (#372)
    const auto held = std::ranges::find_if(listed, [](const json& i) { return i["name"] == "held"; });
    REQUIRE(held != listed.end());
    CHECK((*held)["state"] == "in use");
    CHECK((*held)["packages"] == 1);
  }
  r = cli({"index", "update", "held"}, {}, short_wait);
  CHECK(r.exit_code == 1);  // an update asked for that couldn't fetch says so
  CHECK_THAT(r.stderr_text, ContainsSubstring("in use by another command"));
  std::ofstream(go) << "go\n";
  CHECK(lists_control(reader.get()));
  REQUIRE(cli({"index", "update", "held"}).ok());  // the read done, it fetches
  REQUIRE(cli({"index", "remove", "held"}).ok());
}

TEST_CASE("no read waits for a fetch: the clone holds a lock of its own, the copy's only for its swap (pb#369)", "[cli][index]") {
  signed_git_index("stall");
  const fs::path cache = kHome / "cache" / "indexes" / "stall", stamp = cache / ".paperboat-fetched";
  const auto fast_read = [&](const std::string& said = "") {
    const auto start = std::chrono::steady_clock::now();
    const auto r = cli({"package", "search", "control", "--json"});
    INFO(r.stderr_text);
    CHECK(lists_control(r));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
    if (!said.empty()) CHECK_THAT(r.stderr_text, ContainsSubstring(said));
  };

  // a fetch held after its clone, before its swap
  const fs::path go = kHome / "go-stall";
  fs::remove(go), fs::remove(go.string() + ".held");
  auto held = std::async(std::launch::async, [&] {
    return cli({"index", "update", "stall"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", "index-fetched:" + go.string()}});
  });
  wait_for(go.string() + ".held");
  fast_read();
  fs::last_write_time(stamp, fs::file_time_type::clock::now() - std::chrono::hours(2));
  fast_read("being fetched by another command: using the copy from");  // due, and another command fetches: the copy there
  std::ofstream(go) << "go\n";
  CHECK(held.get().ok());

  // QA's repro: a server that never answers (git insteadOf pointing at it), `index update` stalled on it
  const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
  REQUIRE(listener >= 0);
  REQUIRE(::fcntl(listener, F_SETFD, FD_CLOEXEC) == 0);  // no child keeps it open (macOS has no SOCK_CLOEXEC)
  sockaddr_in at{};
  at.sin_family = AF_INET, at.sin_addr.s_addr = htonl(INADDR_LOOPBACK), at.sin_port = 0;
  REQUIRE(::bind(listener, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0);
  REQUIRE(::listen(listener, 16) == 0);
  socklen_t len = sizeof at;
  REQUIRE(::getsockname(listener, reinterpret_cast<sockaddr*>(&at), &len) == 0);
  const std::string silent = "http://127.0.0.1:" + std::to_string(ntohs(at.sin_port)) + "/stall.git";
  const std::string source = json::parse(cli({"index", "list", "--json"}).stdout_text)[0]["source"];
  auto stalled = std::async(std::launch::async, [&] {
    return cli({"index", "update", "stall"}, {},
               {{"GIT_CONFIG_COUNT", "1"}, {"GIT_CONFIG_KEY_0", "url." + silent + ".insteadOf"}, {"GIT_CONFIG_VALUE_0", source}});
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  CHECK(stalled.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);  // still waiting on the server
  fast_read();
  fs::last_write_time(stamp, fs::file_time_type::clock::now() - std::chrono::hours(2));
  fast_read("being fetched by another command");
  ::close(listener);  // the server goes: the update fails, and keeps the copy
  const auto u = stalled.get();
  INFO(u.stderr_text);
  CHECK(u.exit_code == 1);
  CHECK(fs::exists(cache / "index.toml"));
  REQUIRE(cli({"index", "remove", "stall"}).ok());
}

TEST_CASE("scripts/check_index.py: tags still at their pinned commits, and a published version never changed (pb#256)", "[cli][index]") {
  // a toolkit repository with a tag, and an index whose entry pins it
  const fs::path tk = kHome / "repos" / "tk", idx = kHome / "check-index";
  fs::remove_all(tk);
  fs::remove_all(idx);
  fs::create_directories(tk);
  const auto git = [&](const fs::path& dir, std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    const auto r = ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20));
    REQUIRE(r.ok());
    return r.stdout_text.substr(0, r.stdout_text.find_last_not_of('\n') + 1);
  };
  git(tk, {"init", "-q", "-b", "main"});
  std::ofstream(tk / "toolkit.toml") << "name = \"tk\"\n";
  git(tk, {"add", "-A"});
  git(tk, {"commit", "-q", "-m", "one"});
  git(tk, {"tag", "-a", "v1.0.0", "-m", "v1.0.0"});
  const std::string commit = git(tk, {"rev-parse", "HEAD"});
  const auto entry = [&](const std::string& pin) {
    fs::create_directories(idx / "packages" / "tk");
    std::ofstream(idx / "packages" / "tk" / "1.0.0.toml")
        << "paperboat-package = 1\n[package]\nname = \"tk\"\nversion = \"1.0.0\"\n[[addon]]\nkind = \"toolkit\"\nname = \"tk\"\n"
        << "source = { git = \"file://" << tk.string() << "\", tag = \"v1.0.0\", commit = \"" << pin << "\" }\n";
  };
  fs::create_directories(idx);
  std::ofstream(idx / "index.toml") << "paperboat-index = 1\nname = \"check\"\n";
  entry(commit);
  const auto check = [&](std::vector<std::string> extra = {}) {
    std::vector<std::string> argv = {"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/check_index.py", idx.string()};
    argv.insert(argv.end(), extra.begin(), extra.end());
    return ProcessRunner::run_sync(argv, {}, {{"GIT_ALLOW_PROTOCOL", "file"}}, std::chrono::seconds(60));
  };
  auto r = check();
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  entry("0123456789abcdef0123456789abcdef01234567");  // the tag isn't at that commit
  r = check();
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("v1.0.0 is " + commit.substr(0, 12)));
  // an add-on's plugin (simplicial#412) that its URL no longer serves: refused, as the install would refuse it
  entry(commit);
  std::ofstream(idx / "packages" / "tk" / "1.0.0.toml", std::ios::app)
      << "plugin = { url = \"https://example.invalid/tk.plugin.wasm\", sha256 = \"" << std::string(64, 'a') << "\" }\n";
  r = check();
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("tk's plugin https://example.invalid/tk.plugin.wasm can not be fetched"));

  // an example add-on (pb#296): says its description and app, and its commit has an example.toml with that app
  const fs::path exrepo = kHome / "repos" / "ex";
  fs::remove_all(exrepo);
  fs::create_directories(exrepo);
  git(exrepo, {"init", "-q", "-b", "main"});
  std::ofstream(exrepo / "example.toml") << "kind = \"flow\"\napp = \"simplicial\"\nname = \"Pole\"\n";
  git(exrepo, {"add", "-A"});
  git(exrepo, {"commit", "-q", "-m", "one"});
  git(exrepo, {"tag", "-a", "v1.0.0", "-m", "v1.0.0"});
  const std::string excommit = git(exrepo, {"rev-parse", "HEAD"});
  const auto example_entry = [&](const std::string& keys) {
    fs::create_directories(idx / "packages" / "carts");
    std::ofstream(idx / "packages" / "carts" / "1.0.0.toml")
        << "paperboat-package = 1\n[package]\nname = \"carts\"\nversion = \"1.0.0\"\n[[addon]]\nkind = \"example\"\nname = \"pole\"\n"
        << keys
        << "source = { git = \"file://" << exrepo.string() << "\", tag = \"v1.0.0\", commit = \"" << excommit << "\" }\n";
  };
  entry(commit);
  example_entry("description = \"Balance it\"\napp = \"simplicial\"\n");
  r = check();
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  example_entry("");
  r = check();
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("example pole: say its description and app"));
  example_entry("description = \"Balance it\"\napp = \"julix\"\n");
  r = check();
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("its app is julix, but its example.toml says simplicial"));
  fs::remove_all(idx / "packages" / "carts");

  // the index as a repository: a published version changed in a later commit is refused
  entry(commit);
  git(idx, {"init", "-q", "-b", "main"});
  git(idx, {"add", "-A"});
  git(idx, {"commit", "-q", "-m", "publish"});
  std::ofstream(idx / "packages" / "tk" / "1.0.0.toml", std::ios::app) << "# changed\n";
  git(idx, {"commit", "-q", "-am", "rewrite"});
  r = check({"--base", "HEAD~1"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("packages/tk/1.0.0.toml is published"));
  // and so is a moved one: a published entry stays where it is
  git(idx, {"reset", "-q", "--hard", "HEAD~1"});
  fs::create_directories(idx / "packages" / "tk" / "1.0.0");
  git(idx, {"mv", "packages/tk/1.0.0.toml", "packages/tk/1.0.0/paperboat-package.toml"});
  git(idx, {"commit", "-q", "-m", "move"});
  r = check({"--base", "HEAD~1"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("packages/tk/1.0.0.toml is published"));
  entry(commit);  // and both: one version, one entry
  r = check();
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stderr_text, ContainsSubstring("packages/tk/1.0.0/paperboat-package.toml and 1.0.0.toml beside its folder are both version 1.0.0"));
  fs::remove(idx / "packages" / "tk" / "1.0.0.toml");  // as moved: the next step goes back from it to the published one

  // [signing] declared before a paperboat release records that key: refused; once it does, fine
  git(idx, {"reset", "-q", "--hard", "HEAD~1"});
  const std::string pub = test_key(kHome / "keys" / "check");
  std::ofstream(idx / "index.toml", std::ios::app) << "[signing]\nkey = \"" << pub << "\"\n";
  std::ofstream(kHome / "platform-indexes.toml") << "[[index]]\nname = \"check\"\nsource = \"x\"\n";
  r = check({"--platform", (kHome / "platform-indexes.toml").string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("Ship the key in a paperboat release first"));
  // the key as paperboat reads it: bare or with its .pub comment it is the key; a second key after it never passes
  for (const std::string& shipped : {pub.substr(0, pub.find(' ', 12)), pub + " more words"}) {
    std::ofstream(kHome / "platform-indexes.toml") << "[[index]]\nname = \"check\"\nsource = \"x\"\nkey = " << json(shipped).dump() << "\n";
    r = check({"--platform", (kHome / "platform-indexes.toml").string()});
    INFO(r.stderr_text);
    CHECK(r.ok());
  }
  std::ofstream(kHome / "platform-indexes.toml") << "[[index]]\nname = \"check\"\nsource = \"x\"\nkey = "
                                                 << json(pub + "\nssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA").dump() << "\n";
  r = check({"--platform", (kHome / "platform-indexes.toml").string()});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text + r.stderr_text, ContainsSubstring("isn't one Ed25519 public key"));
}

TEST_CASE("the platform reads paperboatlab's index on GitHub (pb#256)", "[cli][index]") {
  const auto t = toml::parse_file(std::string(PAPERBOAT_SOURCE_DIR) + "/indexes.toml");
  const auto* first = t["index"].as_array()->get(0)->as_table();
  CHECK((*first)["name"].value_or(std::string()) == "paperboatlab");
  CHECK((*first)["source"].value_or(std::string()) == "https://github.com/paperboatlab/paperboat-index");
  // its signing key, recorded bare: one Ed25519 key, so every client checks the index's signature with it
  CHECK(std::regex_match((*first)["key"].value_or(std::string()), std::regex("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI[A-Za-z0-9+/]{43}")));
}

TEST_CASE("toolkit list: base, then the indexes' toolkit packages, with needs, blocks and pins: what Simplicial reads (pb#256)", "[cli][index]") {
  const fs::path idx = kHome / "kit-index";
  fs::remove_all(idx);
  fs::create_directories(idx / "packages" / "control");
  fs::create_directories(idx / "packages" / "newkit");
  std::ofstream(idx / "index.toml") << "paperboat-index = 1\nname = \"kits\"\n";
  const auto entry = [&](const std::string& name, const std::string& v, const std::string& provides, const std::string& deps, const std::string& kit = "") {
    std::ofstream(idx / "packages" / name / (v + ".toml"))
        << "paperboat-package = 1\n[package]\nname = \"" << name << "\"\nversion = \"" << v << "\"\ndescription = \"" << name << " " << v
        << "\"\nrepo = \"https://example.org/" << name << ".git\"\n"
        << deps << "[[addon]]\nkind = \"toolkit\"\nname = \"" << (kit.empty() ? name : kit)
        << "\"\nsource = { git = \"https://example.org/" << name << ".git\", tag = \"v" << v << "\", commit = \"" << std::string(40, v[0])
        << "\" }\nprovides = [" << provides << "]\n";
  };
  entry("control", "8.0.0", "\"old\"", "");
  entry("control", "9.0.0", "\"pid\", \"lqr\"", "[dependencies]\noptimization = \"*\"\n");
  entry("newkit", "1.0.0", "\"thing\"", "");
  // a toolkit is listed by its own name, not its package's, and so is what another needs
  for (const auto* n : {"wrapper", "on-top"}) fs::create_directories(idx / "packages" / n);
  entry("wrapper", "1.0.0", "\"wrapped\"", "", "inner");
  entry("on-top", "1.0.0", "\"top\"", "[dependencies]\nwrapper = \"*\"\n", "ontop");
  REQUIRE(cli({"index", "add", "kits", idx.string()}).ok());
  const auto t = json::parse(cli({"toolkit", "list", "--json"}).stdout_text);
  cli({"index", "remove", "kits"});
  std::map<std::string, json> by;
  for (const auto& k : t) by[k["name"]] = k;
  REQUIRE(t.size() == 5);
  CHECK(t[0]["name"] == "base");  // then the indexes' by name
  CHECK(t[3]["name"] == "newkit");
  CHECK_FALSE(by.contains("wrapper"));
  CHECK(by["ontop"]["needs"] == json{"inner"});
  CHECK(by["control"]["description"] == "control 9.0.0");
  CHECK(by["control"]["blocks"] == json{"pid", "lqr"});
  CHECK(by["control"]["needs"] == json{"optimization"});
  CHECK(by["control"]["commits"] == json{{"v8.0.0", std::string(40, '8')}, {"v9.0.0", std::string(40, '9')}});
  CHECK(by["newkit"]["kind"] == "optional");
  CHECK(std::ranges::all_of(t, [](const json& k) { return k.contains("commits"); }));
}

TEST_CASE("the platform names no app for toolkits and hub examples: apps.toml and the example do", "[cli][index]") {
  const fs::path data = kHome / "data", repo = kHome / "examples-src";
  fs::create_directories(data);
  fs::create_directories(repo / "hubs" / "lab");
  std::ofstream(data / "indexes.toml") << "";
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"bench\"\nlabel = \"Bench\"\nlaunch = \"bin/serve\"\nport = 47222\nhosts = [\"toolkit\"]\n";
  std::ofstream(repo / "golden.py") << "";
  std::ofstream(repo / "hubs" / "lab" / "example.toml") << "kind = \"hub\"\napp = \"bench\"\nname = \"Lab\"\n";
  const auto kits = cli({"toolkit", "list"}, data);
  INFO(kits.stderr_text);
  CHECK_THAT(kits.stdout_text, ContainsSubstring("Toolkits install into Bench, which isn't installed yet."));
  const auto listed = json::parse(cli({"example", "list", "--json"}, data, {{"PAPERBOAT_EXAMPLES_DIR", repo.string()}}).stdout_text);
  REQUIRE(listed.size() == 1);
  CHECK(listed[0]["app"] == "bench");
  fs::remove_all(repo);
  fs::remove_all(data);
}

TEST_CASE("toolkit list: with no index ever fetched, base and the toolkits installed, and it says why", "[cli][index]") {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"far\"\nsource = \"file://" << (kHome / "no-such-index").string() << "\"\n";
  fs::create_directories(kHome / "toolkits" / "handkit");
  fs::create_directories(kHome / "toolkits" / ".build");  // Simplicial's build folder: not a toolkit
  const auto r = cli({"toolkit", "list", "--json"}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("no index could be read (offline, or never fetched): only the toolkits installed are listed"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("skipping index far: "));  // why the fetch failed
  const auto t = json::parse(r.stdout_text);
  REQUIRE(t.size() == 2);
  CHECK(t[0]["name"] == "base");
  CHECK(t[1]["name"] == "handkit");
  CHECK(t[1]["commits"] == json::object());
  fs::remove_all(kHome / "toolkits");
  fs::remove_all(data);
}

// ── packages.changed and packages.failed (pb#258): the CLI tells a running paperboatd after each transaction ──

namespace {

// A subscriber of our own on the test's daemon: every packages.* event it hears (or the others asked for), in order.
struct Listener {
  std::mutex m;
  std::vector<json> events;
  std::thread t;
  explicit Listener(const fs::path& socket, const std::string& to = "packages.") {
    auto c = std::make_shared<ControlClient>(socket, false);
    c->call("subscribe");
    t = std::thread([this, c, to] {
      c->on_event = [this, to](const json& e) {
        if (e.value("event", "").starts_with(to)) {
          std::lock_guard lock(m);
          events.push_back(e);
        }
        return true;
      };
      try {
        c->listen();
      } catch (const std::exception&) {
      }
    });
  }
  ~Listener() {
    if (t.joinable()) t.detach();  // ends when the daemon stops
  }
  // the next event, waiting up to 10 s; `about`: the next that names that package, past any other
  json next(const std::string& about = "") {
    for (int i = 0; i < 100; ++i) {
      {
        std::lock_guard lock(m);
        while (!events.empty()) {
          json e = events.front();
          events.erase(events.begin());
          if (about.empty() || e.value("package", "") == about) return e;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return nullptr;
  }
  bool quiet() {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::lock_guard lock(m);
    return events.empty();
  }
};

}  // namespace

TEST_CASE("packages.changed and packages.failed reach a subscriber, from the CLI, whoever ran it", "[cli][package-events]") {
  const std::vector<std::pair<std::string, std::string>> native = {{"PAPERBOAT_BACKENDS", "native"}};
  // no daemon running: a change starts none
  handler_app("demo-kit");
  const fs::path dir = package_folder("tools", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  CHECK_FALSE(fs::exists(kHome / "run" / "control.sock"));
  REQUIRE(cli({"package", "remove", "tools"}).ok());

  REQUIRE(cli({"runtime", "list", "--json"}, {}, native).ok());  // starts it
  Listener l(kHome / "run" / "control.sock");

  auto r = cli({"package", "install", "--from", dir.string()}, {}, {{"PAPERBOAT_FROM", "launcher"}});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  json e = l.next();
  REQUIRE(e.is_object());
  CHECK(e["event"] == "packages.changed");
  CHECK(e["kinds"] == json{"demo-kit"});
  CHECK(e["from"] == "launcher");
  REQUIRE(e["added"].size() == 1);
  CHECK(e["added"][0]["name"] == "kit-a");
  CHECK(e["added"][0]["owners"] == json{"tools"});
  CHECK(e["removed"].empty());
  CHECK(e["packages"] == json{{{"name", "tools"}, {"version", "1.0.0"}, {"was", ""}}});

  // packages.status: what package status says, through the daemon
  ControlClient c(kHome / "run" / "control.sock", false);
  const json status = c.call("packages.status");
  CHECK(status == json::parse(cli({"package", "status", "--json"}).stdout_text));
  REQUIRE(status["packages"].size() == 1);
  CHECK(status["packages"][0]["name"] == "tools");
  CHECK(status["packages"][0]["addons"][0]["goes_to"] == json{{"by", "app demo"}, {"label", "Demo kits"}});
  CHECK(status["kinds"].size() >= 1);
  CHECK(c.call("licence.token", {{"entitlement", "paperboatlab/x"}}) == json{{"token", nullptr}});
  // paperboatd's own refusal names its message, which ControlError keeps (the CLI passes it on as msg)
  try {
    c.call("no.such.op");
    FAIL("an unknown op is refused");
  } catch (const ControlError& e) {
    CHECK(std::string(e.what()) == "unknown op \"no.such.op\"");
    CHECK(e.msg == "paperboat.msg.unknown-op");
  }
  try {
    c.call("packages.changed", {{"kinds", "not a list"}});
    FAIL("a malformed event is refused");
  } catch (const ControlError& e) {
    CHECK(e.msg == "paperboat.msg.must-be-words");
  }

  // refused: nothing changed, and why (from a terminal by default)
  r = cli({"package", "install", "--from", dir.string()});
  CHECK(r.exit_code == 2);
  e = l.next();
  REQUIRE(e.is_object());
  CHECK(e["event"] == "packages.failed");
  CHECK(e["package"] == "tools");
  CHECK_THAT(e["why"].get<std::string>(), ContainsSubstring("tools 1.0.0 is installed"));
  CHECK(e["from"] == "terminal");

  // an add-on that fails: failed, and no changed (the runtime it had added is rolled back)
  const fs::path breaking = package_folder("breaking", kRuntime + "[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  CHECK(cli({"package", "install", "--from", breaking.string()}).exit_code == 1);
  e = l.next();
  REQUIRE(e.is_object());
  CHECK(e["event"] == "packages.failed");
  CHECK(e["package"] == "breaking");
  CHECK_THAT(e["why"].get<std::string>(), ContainsSubstring("was not installed"));
  CHECK_THAT(e["why"].get<std::string>(), ContainsSubstring("rolled back"));

  // a dry run and a read change nothing and say nothing
  cli({"package", "install", "--from", dir.string(), "--dry-run"});
  CHECK(cli({"package", "list"}).ok());
  CHECK(l.quiet());

  REQUIRE(cli({"package", "remove", "tools"}).ok());
  e = l.next();
  REQUIRE(e.is_object());
  CHECK(e["event"] == "packages.changed");
  CHECK(e["added"].empty());
  CHECK(e["removed"].size() == 1);
  CHECK(e["packages"] == json{{{"name", "tools"}, {"version", ""}, {"was", "1.0.0"}}});

  // the daemon checks what it relays
  CHECK_THROWS(c.call("packages.changed", {{"kinds", "demo-kit"}}));
  CHECK_THROWS(c.call("packages.failed", {{"package", "x"}}));
  CHECK(cli({"daemon", "stop"}).ok());
  remove_app("demo");
  fs::remove_all(kHome);
}

// pb#360: refused because another command is changing packages, which only its own terminal heard of
TEST_CASE("a command refused while another changes packages sends packages.failed too", "[cli][package-events]") {
  handler_app("demo-kit");
  const fs::path dir = package_folder("tools", kKit);
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  REQUIRE(cli({"runtime", "list", "--json"}, {}, {{"PAPERBOAT_BACKENDS", "native"}}).ok());  // starts paperboatd
  Listener l(kHome / "run" / "control.sock");

  const fs::path go = kHome / "go-remove", lock = kHome / "packages" / "write.lock";
  fs::remove(go);  // an earlier test leaves one: with it there, the remove would not pause
  auto remove = std::async(std::launch::async, [&] { return cli({"package", "remove", "tools"}, {}, {{"PAPERBOAT_TEST_HOLD_AFTER", "remove:" + go.string()}}); });
  for (int i = 0; i < 200 && slurp(lock).find("package remove") == std::string::npos; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(cli({"addon", "add", "demo-kit", "kit-b"}, {}, {{"PAPERBOAT_FROM", "launcher"}}).exit_code == 2);
  // its own event: on a busy machine a paperboatd that a test before this one left can pass on the install's only now
  json e = l.next("kit-b");
  std::ofstream(go) << "";  // whatever it sent, the remove is let go before anything is checked
  CHECK(remove.get().ok());
  REQUIRE(e.is_object());
  CHECK(e["event"] == "packages.failed");
  CHECK(e["package"] == "kit-b");
  CHECK_THAT(e.value("why", ""), ContainsSubstring("paperboat package remove tools is running"));
  CHECK(e["from"] == "launcher");
  CHECK(cli({"daemon", "stop"}).ok());
  remove_app("demo");
  fs::remove_all(kHome);
}

// ── packages that come with an app (RFC §8, pb#258): the app's [packages] in apps.toml, exact versions ──

TEST_CASE("an app's packages: installed with it at its version, refused to remove or update, gone with it", "[cli][app-pins]") {
  leftover_demo();  // what a test before it can leave (pb#395)
  fs::remove_all(kHome);  // doctor reads the whole home: this test starts from an empty one
  handler_app("demo-kit");
  const fs::path lab = index_folder("pins");
  kit_entry(lab, "plots", "0.4.1");
  kit_entry(lab, "plots", "0.5.0");
  keep_kit("plots", "0.4.1");
  keep_kit("plots", "0.5.0");
  const fs::path data = kHome / "pins-data", checkout = kHome / "pinapp-src";
  fs::create_directories(data);
  fs::create_directories(checkout / "bin");
  std::ofstream(data / "indexes.toml") << "";
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\nexit 0\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  const auto registry = [&](const std::string& pins) {
    std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"pinapp\"\nlabel = \"Pin App\"\nrepo = \"x/pinapp\"\nlaunch = \"bin/serve\"\nport = 27220\n"
                                         "uses = [\"demo-kit\", \"example\"]\n"
                                      << pins;
  };
  registry("packages = { plots = \"0.4.1\" }\n");
  std::ofstream(kHome / "demo-list.json") << "[{\"name\": \"plots\"}]";  // what the kit handler says it has
  const auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data); };
  REQUIRE(run({"index", "add", "pins", lab.string()}).ok());

  const json app = json::parse(run({"app", "list", "--json"}).stdout_text)[0];
  CHECK(app["uses"] == json{"demo-kit", "example"});
  CHECK(app["packages"] == json{{"plots", "0.4.1"}});

  auto r = run({"package", "update"});
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("no package to update: none is installed"));
  r = run({"app", "install", "pinapp", "--from", checkout.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  json st = json::parse(run({"package", "status", "--json"}).stdout_text);
  REQUIRE(st["packages"].size() == 1);
  CHECK(st["packages"][0]["name"] == "plots");
  CHECK(st["packages"][0]["version"] == "0.4.1");  // the pinned one, not the newest
  CHECK(st["packages"][0]["pinned_by"]["app"] == "pinapp");
  CHECK(st["packages"][0]["pinned_by"]["label"] == "Pin App");
  CHECK(st["packages"][0]["yours"] == false);
  CHECK(st["packages"][0]["used_by"] == json{{{"app", "pinapp"}, {"label", "Pin App"}}});  // it uses demo-kit
  CHECK(toml::parse_file((kHome / "packages" / "installed.toml").string())["package"][0]["by"].value_or(std::string()) == "app:pinapp");

  r = run({"package", "remove", "plots"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("plots comes with Pin App: it goes when Pin App goes"));
  r = run({"package", "update", "plots"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("plots comes with Pin App: it updates when Pin App updates"));
  r = run({"package", "update"});  // every package: the app's are skipped
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("every package came with an app, and updates with it (paperboat app update <app>)"));
  CHECK(packages_installed()[0]["version"] == "0.4.1");
  CHECK(run({"package", "doctor"}).ok());

  // a new pin: doctor says so, --fix moves it to the pinned version
  registry("packages = { plots = \"0.5.0\" }\n");
  r = run({"package", "doctor"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("plots 0.5.0 comes with Pin App, but 0.4.1 is installed"));
  r = run({"package", "doctor", "--fix"});
  INFO(r.stdout_text + r.stderr_text);
  CHECK(r.ok());
  CHECK(packages_installed()[0]["version"] == "0.5.0");
  CHECK(run({"package", "doctor"}).ok());

  // missing: said, and --fix installs it
  fs::remove_all(kHome / "packages" / "installed.toml");
  CHECK_THAT(run({"package", "doctor"}).stdout_text, ContainsSubstring("plots 0.5.0 comes with Pin App, but isn't installed"));

  // the app goes: its package goes with it
  REQUIRE(run({"package", "doctor", "--fix"}).ok());
  REQUIRE(packages_installed().size() == 1);
  REQUIRE(run({"app", "uninstall", "pinapp"}).ok());
  CHECK(packages_installed().empty());

  // one you installed first stays yours: the app pins it, and removing the app keeps it
  keep_kit("plots", "0.5.0");  // the kept source went with it, as package remove's does
  REQUIRE(run({"package", "install", "plots@0.5.0"}).ok());
  REQUIRE(run({"app", "install", "pinapp", "--from", checkout.string()}).ok());
  st = json::parse(run({"package", "status", "--json"}).stdout_text);
  CHECK(st["packages"][0]["pinned_by"]["app"] == "pinapp");
  CHECK(st["packages"][0]["yours"] == true);
  REQUIRE(run({"app", "uninstall", "pinapp"}).ok());
  REQUIRE(packages_installed().size() == 1);
  CHECK(json::parse(run({"package", "status", "--json"}).stdout_text)["packages"][0]["pinned_by"].is_null());
  REQUIRE(run({"package", "remove", "plots"}).ok());

  // a pin that can't install doesn't fail the app; it is said
  keep_kit("plots", "0.4.1");
  registry("packages = { plots = \"9.9.9\" }\n");
  r = run({"app", "install", "pinapp", "--from", checkout.string()});
  CHECK(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("plots 9.9.9 comes with Pin App, but couldn't be installed"));
  registry("packages = { plots = \"0.4\" }\n");
  CHECK_THAT(run({"app", "list"}).stderr_text, ContainsSubstring("pins plots at a version that isn't one"));
  REQUIRE(cli({"app", "uninstall", "pinapp"}, data).ok());
  remove_app("demo");
  fs::remove_all(kHome);
}

// review of #463: a package whose app (from an archive) is rolled back takes that app's pins with it; an app put back
// has its own pins again
TEST_CASE("archive sources: an app rolled back takes its pins with it, and the app put back has its own again", "[cli][package-install][archive][app-pins]") {
  fs::remove_all(kHome);
  handler_app("demo-kit");
  const fs::path lab = index_folder("pins"), data = kHome / "pins-data";
  kit_entry(lab, "charts", "0.1.0");
  kit_entry(lab, "plots", "0.5.0");
  keep_kit("charts", "0.1.0");
  keep_kit("plots", "0.5.0");
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  std::ofstream(data / "indexes.toml") << "";
  std::ofstream(kHome / "demo-list.json") << "[]";
  REQUIRE(cli({"index", "add", "pins", lab.string()}, data).ok());
  const fs::path rel = app_release("pinner", "2.0.0", 27263);
  std::ofstream(rel / "app.toml", std::ios::app) << "[packages]\ncharts = \"0.1.0\"\n";
  const std::string sha = publish("pinner-2.0.0.tar.gz", kHome / "rel", {"pinner-2.0.0"});
  const fs::path dir = package_folder("pinner", url_addon("app", "pinner", "pinner-2.0.0.tar.gz", sha) +
                                                    url_addon("example", "nothing", "pinner-2.0.0.tar.gz", sha, "examples/nothing"));
  // none before: neither the app nor the package it pins after
  auto r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("rolled back"));
  CHECK_FALSE(fs::exists(fs::symlink_status(kHome / "apps" / "pinner")));
  CHECK(packages_installed().empty());
  // a checkout that pins another package: put back with its own pin, and nothing of the rolled-back app's
  keep_kit("charts", "0.1.0");
  const fs::path checkout = app_release("pinner", "1.0.0", 27263);
  std::ofstream(checkout / "app.toml", std::ios::app) << "[packages]\nplots = \"0.5.0\"\n";
  r = cli({"app", "install", "pinner", "--from", checkout.string()}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  REQUIRE(packages_installed().size() == 1);
  r = cli({"package", "install", "--from", dir.string()}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("app pinner as it was"));
  CHECK(fs::is_symlink(kHome / "apps" / "pinner"));
  const auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["name"] == "plots");
  CHECK(pk[0]["version"] == "0.5.0");
  CHECK(cli({"app", "uninstall", "pinner"}, data).ok());
  CHECK(packages_installed().empty());
  fs::remove_all(kHome);
}

TEST_CASE("an app's pin never loses the package you had: back from its kept source, and yours from a folder stays", "[cli][app-pins]") {
  handler_app("demo-kit");
  const fs::path lab = index_folder("pins");
  kit_entry(lab, "plots", "0.4.1");
  kit_entry(lab, "plots", "0.5.0");
  keep_kit("plots", "0.4.1");  // 0.5.0 isn't kept: its repository can't be reached, so it can't install
  const fs::path data = kHome / "pins-data", checkout = kHome / "pinapp-src";
  fs::create_directories(data);
  fs::create_directories(checkout / "bin");
  std::ofstream(data / "indexes.toml") << "";
  std::ofstream(checkout / "bin" / "serve") << "#!/bin/sh\nexit 0\n";
  fs::permissions(checkout / "bin" / "serve", fs::perms::owner_all);
  const auto registry = [&](const std::string& pins) {
    std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"pinapp\"\nlabel = \"Pin App\"\nrepo = \"x/pinapp\"\nlaunch = \"bin/serve\"\nport = 27220\n"
                                         "uses = [\"demo-kit\"]\n"
                                      << pins;
  };
  std::ofstream(kHome / "demo-list.json") << "[{\"name\": \"plots\"}]";
  const auto run = [&](std::vector<std::string> args) { return cli(std::move(args), data); };
  REQUIRE(run({"index", "add", "pins", lab.string()}).ok());
  registry("packages = { plots = \"0.4.1\" }\n");
  REQUIRE(run({"app", "install", "pinapp", "--from", checkout.string()}).ok());
  REQUIRE(packages_installed()[0]["version"] == "0.4.1");
  const std::string source = packages_installed()[0]["source"];

  // the pin moves on, the new version can't install, and the index no longer has the one you had: it comes back
  // from its kept source, as it was
  fs::remove(lab / "packages" / "plots" / "0.4.1.toml");
  run({"index", "update"});
  registry("packages = { plots = \"0.5.0\" }\n");
  auto r = run({"package", "doctor", "--fix"});
  INFO(r.stdout_text + r.stderr_text);
  CHECK_THAT(r.stderr_text, ContainsSubstring("plots 0.4.1 is back"));
  REQUIRE(packages_installed().size() == 1);
  CHECK(packages_installed()[0]["version"] == "0.4.1");
  CHECK(packages_installed()[0]["source"] == source);
  CHECK_FALSE(fs::exists(kHome / "packages" / "updating" / "plots.toml"));
  CHECK(fs::exists(kHome / "packages" / "src" / "plots" / "0.4.1"));  // still kept, for the next try

  // a version no index has: nothing is removed
  registry("packages = { plots = \"7.0.0\" }\n");
  r = run({"package", "doctor", "--fix"});
  CHECK_THAT(r.stderr_text, ContainsSubstring("no index has plots 7.0.0, so plots stays at 0.4.1"));
  CHECK(packages_installed()[0]["version"] == "0.4.1");
  REQUIRE(run({"app", "uninstall", "pinapp"}).ok());
  REQUIRE(packages_installed().empty());

  // yours, from a folder: the app's pin marks it, never moves or removes it
  const fs::path mine = package_folder("plots", "[[addon]]\nkind = \"demo-kit\"\nname = \"plots\"\nsource = { path = \"kits/kit-a\" }\n");
  REQUIRE(run({"package", "install", "--from", mine.string()}).ok());
  registry("packages = { plots = \"0.4.1\" }\n");
  r = run({"app", "install", "pinapp", "--from", checkout.string()});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("plots 1.0.0 is yours, from " + mine.string() + ": it stays as it is (Pin App comes with 0.4.1)"));
  json st = json::parse(run({"package", "status", "--json"}).stdout_text);
  CHECK(st["packages"][0]["version"] == "1.0.0");
  CHECK(st["packages"][0]["pinned_by"]["app"] == "pinapp");
  CHECK(st["packages"][0]["yours"] == true);
  CHECK(run({"package", "doctor"}).ok());
  REQUIRE(run({"app", "uninstall", "pinapp"}).ok());
  REQUIRE(packages_installed().size() == 1);
  CHECK(packages_installed()[0]["source"] == mine.string());
  REQUIRE(run({"package", "remove", "plots"}).ok());
  remove_app("demo");
  fs::remove_all(kHome);
}

TEST_CASE("the Packages page's reads: every package in the indexes with its add-ons; an installed one's own icon", "[cli][app-pins]") {
  const fs::path log = handler_app("demo-kit");
  const fs::path lab = index_folder("page");
  kit_entry(lab, "ctl", "0.3.0", "license = \"GPL-3.0-only\"\n");
  kit_entry(lab, "opt", "0.1.1");
  REQUIRE(cli({"index", "add", "page", lab.string()}).ok());
  const json all = json::parse(cli({"package", "search", "--json"}).stdout_text);  // no word: every package
  REQUIRE(all.size() == 2);
  CHECK(all[0]["name"] == "ctl");
  CHECK(all[0]["addons"] == json{{{"kind", "demo-kit"}, {"name", "ctl"}, {"provides", {"ctl_block"}}, {"description", ""}, {"alias", json::array()}, {"app", ""}}});
  CHECK(all[0]["license"] == "GPL-3.0-only");
  CHECK(all[0]["signed"] == false);
  CHECK(json::parse(cli({"package", "search", "opt", "--json"}).stdout_text).size() == 1);

  const fs::path dir = package_folder("arty", kKit, "description = \"With its own icon\"\nicon = \"icon.svg\"\n");
  std::ofstream(dir / "icon.svg") << "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 8 8'/>";
  REQUIRE(cli({"package", "install", "--from", dir.string()}).ok());
  json st = json::parse(cli({"package", "status", "--json"}).stdout_text);
  REQUIRE(st["packages"].size() == 1);
  CHECK(st["packages"][0]["description"] == "With its own icon");
  CHECK(st["packages"][0]["icon"] == (kHome / "packages" / "src" / "arty" / "1.0.0" / "icon.svg").string());  // its kept copy's
  // too big: none, and the generic icon shows
  std::ofstream(kHome / "packages" / "src" / "arty" / "1.0.0" / "icon.svg") << std::string(70 * 1024, ' ');
  CHECK(json::parse(cli({"package", "status", "--json"}).stdout_text)["packages"][0]["icon"].is_null());
  REQUIRE(cli({"package", "remove", "arty"}).ok());
  remove_app("demo");
  fs::remove_all(kHome);
}

// ── release QA of P5 and P6 (pb#326, pb#329, pb#330) ──

TEST_CASE("launcher --page packages opens the Packages page; toolkits still lands there (pb#326)", "[cli]") {
  const fs::path seen = kHome / "launcher-args", bin = kHome / "bin" / "fake-launcher";
  fs::create_directories(bin.parent_path());
  std::ofstream(bin) << "#!/bin/sh\necho \"$*\" > " << seen.string() << ".t; mv " << seen.string() << ".t " << seen.string() << "\n";
  fs::permissions(bin, fs::perms::owner_all);
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_LAUNCHER", bin.string()}};
  const auto args = [&] {  // the stand-in runs detached: its words, once written
    for (int i = 0; i < 200 && !fs::exists(seen); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(25));
    std::string s = slurp(seen);
    fs::remove(seen);
    return s;
  };
  auto r = cli({"launcher", "--page", "packages"}, {}, env);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(args() == "--page packages\n");
  r = cli({"launcher", "--page", "toolkits"}, {}, env);  // an app's old words: the Launcher maps them onto Packages
  REQUIRE(r.ok());
  CHECK(args() == "--page toolkits\n");
  r = cli({"launcher", "--hubs"}, {}, env);
  REQUIRE(r.ok());
  CHECK(args() == "--hubs\n");
  r = cli({"launcher", "--page", "hubs"}, {}, env);
  CHECK(r.exit_code == 2);
  r = cli({"launcher", "--page", "nope"}, {}, env);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("apps, stations, packages, runtimes or console"));
  const auto help = json::parse(cli({"help", "launcher", "--json"}).stdout_text);
  CHECK_THAT(help["args"].get<std::string>(), ContainsSubstring("packages"));
  CHECK_THAT(help["args"].get<std::string>(), ContainsSubstring("--hubs"));
  CHECK_THAT(help["args"].get<std::string>(), !ContainsSubstring("hubs|"));
  CHECK_THAT(help["args"].get<std::string>(), !ContainsSubstring("toolkits"));
}

TEST_CASE("an unknown subcommand names the words as typed, not the command (pb#329)", "[cli]") {
  auto r = cli({"package", "nonsense"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no command 'package nonsense'"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("package has "));
  CHECK_THAT(r.stderr_text, ContainsSubstring("install"));
  r = cli({"nonsense"});
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("no command 'nonsense' · paperboat help lists them"));
}

TEST_CASE("no runtime's add note speaks of a project: packages are yours, in every folder (pb#330)", "[cli]") {
  int notes = 0;
  for (const auto& d : fs::directory_iterator(fs::path(PAPERBOAT_SOURCE_DIR) / "runtimes")) {
    if (!fs::exists(d.path() / "runtime.toml")) continue;
    const toml::table t = toml::parse_file((d.path() / "runtime.toml").string());
    if (const auto note = t["packages"]["note"].value<std::string>()) {
      ++notes;
      INFO(d.path().filename().string() << ": " << *note);
      CHECK(note->find("project") == std::string::npos);
    }
  }
  CHECK(notes > 0);
}

TEST_CASE("a refusal says its message: the catalogue's words, its id as msg in --json (paperboat-ui docs/export.md)", "[cli]") {
  auto r = cli({"nonsense", "--json"});
  CHECK(r.exit_code == 2);
  auto e = json::parse(r.stdout_text);
  CHECK(e["msg"] == "paperboat.msg.no-command");
  CHECK(e["error"] == "no command 'nonsense' · paperboat help lists them");
  r = cli({"package", "nonsense", "--json"});
  e = json::parse(r.stdout_text);
  CHECK(e["msg"] == "paperboat.msg.no-command-in-group");
  CHECK_THAT(e["error"].get<std::string>(), StartsWith("no command 'package nonsense' · package has "));
  // what a refusal carried before stays beside it
  r = cli({"launcher", "--page", "nope", "--json"}, {}, {{"PAPERBOAT_LAUNCHER", "browser"}});
  e = json::parse(r.stdout_text);
  CHECK((e["msg"] == "paperboat.msg.no-launcher" || e["msg"] == "paperboat.msg.no-page"));
  // without --json, the words alone, as before
  CHECK(cli({"nonsense"}).stderr_text == "paperboat: no command 'nonsense' · paperboat help lists them\n");
}

TEST_CASE("every message the CLI says is in its catalogue, and its {values} fill in", "[cli]") {
  std::ifstream in(fs::path(PAPERBOAT_SOURCE_DIR) / "src" / "cli" / "main.cpp");
  const std::string code((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const std::regex said_id(R"re("(paperboat\.msg\.[a-z0-9-]+)")re");
  std::set<std::string> ids;
  for (auto it = std::sregex_iterator(code.begin(), code.end(), said_id); it != std::sregex_iterator(); ++it) ids.insert((*it)[1]);
  CHECK(ids.size() > 200);
  for (const auto& id : ids) {
    INFO(id);
    CHECK_NOTHROW(said::words(id));
  }
  CHECK(said::words("paperboat.msg.no-session", {{"session", "julix-8080"}}) == "no session named julix-8080; paperboat session list shows them");
  CHECK(said::words("paperboat.msg.no-session") == "no session named {session}; paperboat session list shows them");  // a miss shows
  CHECK_THROWS(said::words("paperboat.msg.no-such-message"));
  // the library says it itself in events, paperboatd from the catalogue: the same words
  CHECK(said::words("paperboat.msg.not-on-path", {{"program", "pasta"}}) == NotOnPath("pasta", "").what());
}

#ifdef __linux__
// #388: a Mac's podman runs in a machine, whose PATH is its own
TEST_CASE("paperboatd says which program podman didn't find on its PATH, and what to do", "[cli]") {
  const fs::path bin = kHome / "bare-podman";
  fs::create_directories(bin);
  std::ofstream(bin / "podman") << "#!/bin/sh\n"
                                   "case \"$1\" in\n"
                                   "  info) echo '{\"host\":{\"security\":{}},\"version\":{}}' ;;\n"
                                   "  run) echo 'exec: \"pasta\": executable file not found in $PATH' >&2; exit 127 ;;\n"
                                   "  ps) echo '[]' ;;\n"
                                   "esac\n";
  fs::permissions(bin / "podman", fs::perms::owner_all);
  const std::string path = std::getenv("PATH");
  const auto r = cli({"package", "list", "julia", "--json"}, {}, {{"PAPERBOAT_BACKENDS", "podman"}, {"PATH", bin.string() + ":" + path}});
  INFO(r.stdout_text << r.stderr_text);
  CHECK_FALSE(r.ok());
  auto e = json::parse(r.stdout_text);
  CHECK(e["error"] == "paperboatd didn't find pasta on its PATH: run `paperboat daemon stop`, then try again");
  CHECK(e["msg"] == "paperboat.msg.not-on-path");
  CHECK(cli({"daemon", "stop"}).ok());
  fs::remove_all(kHome);
}
#endif

// ── apps through the index (P9 PR 4, pb#261): an app is a package; its app.toml beside the entry ──

namespace {

// An app package in an index folder: packages/<app>/<version>.toml (the app and its example, from one archive) and
// <version>/app.toml, the app's app.toml as the index knows it before install
// `words`: its commands and opens lines, else its own (<app>-word, <app>x)
void app_entry(const fs::path& index, const std::string& app, const std::string& version, int port, const std::string& words = "") {
  const fs::path rel = app_release(app, version, port);
  std::ofstream(rel / "app.toml", std::ios::app) << "description = \"An app from the index\"\nicon = \"icon.png\"\n"
                                                 << (words.empty() ? "commands = [\"" + app + "-word\"]\nopens = [\"" + app + "x\"]\n" : words);
  std::ofstream(rel / "icon.png") << "png";
  const std::string file = app + "-" + version + ".tar.gz", sha = publish(file, kHome / "rel", {app + "-" + version});
  fs::create_directories(index / "packages" / app);
  std::ofstream(index / "packages" / app / (version + ".toml"))
      << "paperboat-package = 1\n[package]\nname = \"" << app << "\"\nversion = \"" << version << "\"\ndescription = \"The " << app << " app\"\n"
      << "repo = \"https://example.org/" << app << "\"\n"
      << url_addon("app", app, file, sha) << "[[addon]]\nkind = \"example\"\nname = \"hello\"\ndescription = \"Hello\"\napp = \"" << app
      << "\"\nsource = { url = \"https://example.org/" << file << "\", sha256 = \"" << sha << "\", subdir = \"examples/hello\" }\n";
  fs::create_directories(index / "packages" / app / version);
  fs::copy_file(rel / "app.toml", index / "packages" / app / version / "app.toml", fs::copy_options::overwrite_existing);
}
fs::path no_apps() {  // a data folder whose apps.toml lists none: every app here is the index's
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "";
  return data;
}

}  // namespace

namespace {
// Everything an install can change here, file by file (a link by where it leads): what is installed, and the record's rows.
std::map<std::string, std::string> all_installed() {
  std::map<std::string, std::string> out;
  for (const char* part : {"apps", "runtimes", "examples", "kits", "state/deps", "packages/src", "packages/installing"}) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(kHome / part, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
      const std::string at = it->path().lexically_relative(kHome).generic_string();
      if (it->is_symlink()) out[at] = "→ " + fs::read_symlink(it->path()).string();
      else if (it->is_regular_file()) out[at] = slurp(it->path());
    }
  }
  const fs::path record_file = kHome / "packages" / "installed.toml";
  if (fs::exists(record_file)) {
    const toml::table t = toml::parse_file(record_file.string());
    for (const char* key : {"addon", "package"})
      if (const auto* list = t[key].as_array())
        for (const auto& row : *list) {
          toml::table r = *row.as_table();
          for (const char* when : {"added", "installed"}) r.erase(when);
          std::ostringstream text;
          text << r;
          out[std::string(key) + " " + r["kind"].value_or(std::string()) + " " + r["name"].value_or(std::string())] = text.str();
        }
  }
  return out;
}

// A home with your library Lib 1.0, your checkout of the app halfapp, and an index whose package `top` needs `base` and
// puts in one of each: a library in place of yours (with one of its own), a runtime, a kit, halfapp 2.0.0 (which comes with the
// package plots) and an example. `versioned`: the runtime keeps each version of a library apart, as omc does; else one, as Pkg.
struct HalfWay {
  fs::path data;
  std::vector<std::pair<std::string, std::string>> env = web();
  static void clear() {  // a package's examples are read-only
    std::error_code ec;
    for (const auto& f : fs::recursive_directory_iterator(kHome / "examples", ec))
      if (f.is_directory(ec)) fs::permissions(f.path(), fs::perms::owner_all, ec);
    fs::remove_all(kHome);
  }
  explicit HalfWay(bool versioned) {
    clear();
    data = no_apps();
    env.insert(env.end(), kNative.begin(), kNative.end());
    handler_app("demo-kit");
    const fs::path kits = kHome / "kits", bin = kHome / "apps" / "demo" / "bin" / "demo";
    fs::create_directories(kits);
    std::ofstream(bin) << "#!/bin/sh\ncd '" << kits.string() << "'\ncase $2 in\n  install) cp -r \"$5\" \"$3\" ;;\n  uninstall) rm -rf \"$3\" ;;\n"
                       << "  list) s=; printf '['; for k in *; do [ -d \"$k\" ] || continue; printf '%s{\"name\":\"%s\"}' \"$s\" \"$k\"; s=,; done; printf ']' ;;\nesac\n";
    const fs::path runtime = kHome / "src" / "hlibs.runtime.toml";
    fs::create_directories(runtime.parent_path());
    std::ofstream(runtime) << "name = \"hlrt\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n"
                              "[native]\nrequires = \"sh\"\n[packages]\nkind = \"demo-hlib\"\nrun = [\"sh\", \"-c\", \"{script}\"]\n"
                              "start = 'L=\"$PAPERBOAT_DEPS/hlibs\"; mkdir -p \"$L\"; '\nuser_start = 'L=\"$PAPERBOAT_DEPS/hlibs\"; mkdir -p \"$L\"; '\n"
                              "add = 'touch \"$L/{name} 1\"; '\nremove = 'rm -f \"$L/{name} \"*; '\n"
                              "list = 'for d in \"$L\"/*; do [ -e \"$d\" ] || continue; d=${d##*/}; echo \"PKG ${d%% *} ${d#* }\"; done; true'\n"
                           << (versioned ? "add_version = 'touch \"$L/{name} {version}\"; [ {version} = 1.0 ] || touch \"$L/Dep 0.1\"; '\n"
                                           "remove_version = 'rm -f \"$L/{name} {version}\"; '\n"
                                         : "add_version = 'rm -f \"$L/{name} \"*; touch \"$L/{name} {version}\"; '\n");
    REQUIRE(run({"addon", "add", "runtime", runtime.string()}).ok());
    REQUIRE(run({"addon", "add", "demo-hlib", "Lib@1.0"}).ok());
    REQUIRE(run({"app", "install", "halfapp", "--from", app_release("halfapp", "1.0.0", 27264).string()}).ok());

    std::ofstream(app_release("halfapp", "2.0.0", 27264) / "app.toml", std::ios::app) << "[packages]\nplots = \"0.5.0\"\n";
    const std::string app = publish("halfapp-2.0.0.tar.gz", kHome / "rel", {"halfapp-2.0.0"});
    const fs::path src = package_folder("half-src", "");
    const std::string kit = publish("kit.tar.gz", src / "kits", {"kit-a"});
    fs::copy_file(src / "rt" / "tiny.runtime.toml", src / "rt" / "runtime.toml");
    const std::string tiny = publish("rt.tar.gz", src, {"rt"});
    const fs::path index = index_folder("half");
    package_index_entry(index, "base", "1.0.0", url_addon("demo-kit", "base-kit", "kit.tar.gz", kit));
    package_index_entry(index, "plots", "0.5.0", url_addon("demo-kit", "plots", "kit.tar.gz", kit));
    package_index_entry(index, "top", "1.0.0",
                        "[dependencies]\nbase = \"^1.0.0\"\n[[addon]]\nkind = \"demo-hlib\"\nname = \"Lib\"\nsource = { registry = \"Demo\", version = \"2.0\" }\n" +
                            url_addon("runtime", "tinyrt", "rt.tar.gz", tiny) + url_addon("demo-kit", "top-kit", "kit.tar.gz", kit) +
                            url_addon("app", "halfapp", "halfapp-2.0.0.tar.gz", app) + url_addon("example", "hello", "halfapp-2.0.0.tar.gz", app, "examples/hello"));
    REQUIRE(run({"index", "add", "half", index.string()}).ok());
  }
  ~HalfWay() {
    cli({"daemon", "stop"});
    clear();
  }
  ProcessResult run(std::vector<std::string> args, const std::string& die = "") const {
    auto e = env;
    if (!die.empty()) e.emplace_back("PAPERBOAT_TEST_DIE_AFTER", die);
    return cli(std::move(args), data, e);
  }
  inline static const std::vector<std::string> kInstall = {"package", "install", "top", "--replace"};
  // The install killed at `step`:<n>, then a command that changes packages: everything is as it was. `reads`: commands
  // that only read come between, which say it once and change nothing.
  void killed(const std::string& at, bool reads) const {
    const std::string cut = "an install of top 1.0.0 was cut short";
    const auto before = all_installed();
    const std::string packages_before = reads ? run({"package", "list", "--json"}).stdout_text : "", addons_before = reads ? run({"addon", "list", "--json"}).stdout_text : "";
    const auto r = run(kInstall, at);
    INFO(at << "\n"
            << r.stdout_text << r.stderr_text);
    REQUIRE(r.exit_code == 137);
    if (reads) {
      const auto start = all_installed();
      const auto packages = run({"package", "list", "--json"}), rows = run({"addon", "list", "--json"}), doctor = run({"package", "doctor"});
      CHECK(packages.stdout_text == packages_before);
      CHECK_THAT(packages.stderr_text, ContainsSubstring(cut + ": the next command that changes packages takes back"));
      CHECK(packages.stderr_text.find(cut) == packages.stderr_text.rfind(cut));
      CHECK(json::parse(rows.stdout_text).size() == json::parse(addons_before).size());
      CHECK(doctor.exit_code == 1);
      CHECK_THAT(doctor.stdout_text, ContainsSubstring(cut));
      CHECK_THAT(doctor.stdout_text, !ContainsSubstring("installed but not recorded"));
      CHECK(all_installed() == start);
    }
    // one that changes packages, though it is refused itself
    const auto next = reads ? run({"package", "doctor", "--fix"}) : run({"package", "remove", "no-such-package"});
    INFO(next.stdout_text << next.stderr_text);
    CHECK(next.exit_code == (reads ? 0 : 2));
    CHECK_THAT(next.stderr_text, ContainsSubstring(cut + ": what it had put in is taken out again"));
    const auto after = all_installed();
    for (const auto& [where, text] : before) CHECK((after.contains(where) ? where + ": " + after.at(where) : "gone: " + where) == where + ": " + text);
    for (const auto& [where, text] : after) CHECK((before.contains(where) ? "" : where) == "");
    REQUIRE(after == before);
  }
};
}  // namespace

// A flow made into a package said nothing of the toolkit it needs, so it installed without it
// and couldn't run. What the files need goes in the manifest, and an install from the file brings it.
TEST_CASE("a package says what it needs, and an install from its file brings that from the indexes, all of it or nothing", "[cli][index][package-install][package-needs]") {
  handler_app("demo-kit");
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  const fs::path data = kHome / "needs-data", index = index_folder("needs"), mine = kHome / "needs-work", out = kHome / "needs-out";
  fs::remove_all(out);
  fs::create_directories(data);
  fs::create_directories(mine);
  std::ofstream(data / "indexes.toml") << "[[index]]\nname = \"needs\"\nsource = \"" << index.generic_string() << "\"\n";
  const std::string sha = installable_offer_index(index);
  package_index_entry(index, "demo-base", "0.2.0", url_addon("demo-kit", "kit-b", "kit-suite.tar.gz", sha, "kit-b"));
  package_index_entry(index, "demo-suite", "1.0.0", url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") + "[dependencies]\ndemo-base = \"^0.2.0\"\n");
  package_index_entry(index, "demo-suite", "1.1.0", url_addon("demo-kit", "kit-a", "kit-suite.tar.gz", sha, "kit-a") + "[dependencies]\ndemo-base = \"^0.2.0\"\n");
  std::ofstream(mine / "tank.kit") << "one\n";
  const auto env = web();
  const auto make = [&](const std::string& name, const std::string& needs, std::vector<std::string> more = {}) {
    std::vector<std::string> args{"package", "make", name, (mine / "tank.kit").string(), "--to", out.string(), "--needs", needs};
    args.insert(args.end(), more.begin(), more.end());
    return cli(args, data, env);
  };
  const auto needed = [&](const std::string& name) {
    const toml::table t = toml::parse_file((out / name / "paperboat-package.toml").string());
    std::map<std::string, std::string> got;
    if (const auto* d = t["dependencies"].as_table())
      for (const auto& [k, v] : *d) got[std::string(k.str())] = v.value_or(std::string());
    return got;
  };
  using Needs = std::map<std::string, std::string>;

  // by name: the index's newest, or the range given
  auto r = make("tank", "demo-suite, demo-base@>=0.2.0 <0.9.0");
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(needed("tank") == Needs{{"demo-suite", "^1.1.0"}, {"demo-base", ">=0.2.0 <0.9.0"}});
  CHECK_THAT(r.stdout_text, ContainsSubstring("needs package demo-suite ^1.1.0"));
  // as an app reads it from the file: the package that brings each. An index's range is the add-on's where both have one version
  r = make("tank2", R"([{"kind":"demo-kit","name":"kit-a","range":"^1.0.0"},{"kind":"demo-kit","name":"lonely"}])", {"--json"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  json said = json::parse(r.stdout_text);
  CHECK(said["dependencies"] == json::object({{"demo-suite", "^1.0.0"}}));
  CHECK(needed("tank2") == Needs{{"demo-suite", "^1.0.0"}});
  // what no package has: made all the same, and said, in the manifest too
  const std::string alone = "tank2 needs demo-kit lonely, which is in no package: who installs tank2 has to add it";
  REQUIRE(said["unpackaged"].size() == 1);
  CHECK(said["unpackaged"][0]["name"] == "lonely");
  CHECK(said["unpackaged"][0]["why"] == alone);
  CHECK_THAT(slurp(out / "tank2" / "paperboat-package.toml"), ContainsSubstring("\n# " + alone + "\n"));
  // a dry run says the same and writes nothing
  r = make("tank3", R"([{"kind":"demo-kit","name":"kit-b"}])", {"--dry-run", "--json"});
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["dependencies"] == json::object({{"demo-base", "^0.2.0"}}));
  CHECK_FALSE(fs::exists(out / "tank3"));
  // a file's own range that can't be read stops nothing: needed as one without a range
  r = make("tank3", R"([{"kind":"demo-kit","name":"kit-a","range":"^1"}])", {"--dry-run", "--json"});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(json::parse(r.stdout_text)["dependencies"] == json::object({{"demo-suite", "^1.1.0"}}));
  // refused, with nothing made: a name nobody has, a range that isn't one, and a name that would write lines of its own
  for (const auto& [bad, why] : std::map<std::string, std::string>{
           {"no-such-package", "there is no package no-such-package to need"},
           {"demo-suite@^1", "'^1' isn't a range of versions for demo-suite"},
           {R"([{"kind":"demo-kit","name":"x\n[dependencies]\nevil = \"*\""}])", "--needs takes packages by name"},
           {"demo suite", "--needs takes packages by name"}}) {
    r = make("bad", bad);
    INFO(bad << ": " << r.stderr_text);
    CHECK(r.exit_code == 2);
    CHECK_THAT(r.stderr_text, ContainsSubstring(why));
    CHECK_FALSE(fs::exists(out / "bad"));
  }

  // the file to share: a dry run has the plan of what it needs under it, and the install brings it first
  REQUIRE(cli({"package", "pack", (out / "tank").string(), "--to", out.string()}, data, env).ok());
  const std::string file = (out / "tank-0.1.0.pbpkg").string();
  r = cli({"package", "install", "--from", file, "--dry-run", "--json"}, data, env);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  said = json::parse(r.stdout_text);
  REQUIRE(said["dependencies"].size() == 2);
  for (const auto& d : said["dependencies"]) CHECK(d["plan"]["package"]["version"] == (d["name"] == "demo-suite" ? "1.1.0" : "0.2.0"));
  CHECK(packages_installed().empty());
  r = cli({"package", "install", "--from", file}, data, env);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("tank 0.1.0 needs demo-base 0.2.0 and demo-suite 1.1.0: from the indexes, installed first"));
  std::map<std::string, std::string> from;
  for (const auto& p : packages_installed()) from[p["name"].get<std::string>()] = p["source"].get<std::string>();
  REQUIRE(from.size() == 3);
  CHECK(from["tank"] == file);
  CHECK_THAT(from["demo-suite"], ContainsSubstring("index:needs"));
  CHECK_THAT(from["demo-base"], ContainsSubstring("index:needs"));
  // made here now: the package you have it from, at its version
  r = make("tank4", "demo-suite");
  REQUIRE(r.ok());
  CHECK(needed("tank4") == Needs{{"demo-suite", "^1.1.0"}});
  for (const char* name : {"tank", "demo-suite", "demo-base"}) REQUIRE(cli({"package", "remove", name}).ok());

  // its own part fails: what came for it goes again
  fs::remove_all(kHome / "packages" / "src");  // the copies of packages that are gone
  const auto before = all_installed();
  const fs::path breaks = package_folder("needs-breaks", "[dependencies]\ndemo-suite = \"^1.0.0\"\n[[addon]]\nkind = \"demo-kit\"\nname = \"breaks\"\nsource = { path = \"kits/kit-a\" }\n");
  r = cli({"package", "install", "--from", breaks.string()}, data, env);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("installed for it, removed again"));
  CHECK(packages_installed().empty());
  CHECK(fs::exists(breaks / "paperboat-package.toml"));  // your folder stays yours
  // ended once what it needs is in: the next command that changes packages takes all of it back
  auto dies = env;
  dies.emplace_back("PAPERBOAT_TEST_DIE_AFTER", "install-each:2");
  CHECK(cli({"package", "install", "--from", file}, data, dies).exit_code == 137);
  CHECK(cli({"package", "remove", "no-such-package"}, data, env).exit_code == 2);
  CHECK(packages_installed().empty());
  CHECK(all_installed() == before);

  // nobody has it: refused with its name, before anything changes; the dry run says the same
  const fs::path lost = package_folder("needs-lost", "[dependencies]\nabsent = \"^1.0.0\"\ndemo-suite = \"^1.0.0\"\n");
  r = cli({"package", "install", "--from", lost.string()}, data, env);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("needs-lost needs package absent ^1.0.0, which isn't installed and can't be fetched"));
  r = cli({"package", "install", "--from", lost.string(), "--dry-run", "--json"}, data, env);
  CHECK(r.exit_code == 1);
  CHECK_THAT(json::parse(r.stdout_text)["problems"][0].get<std::string>(), ContainsSubstring("needs package absent ^1.0.0"));
  CHECK(all_installed() == before);
  // no connection, and no copy of the index yet: that is why, with the name of what is missing
  const fs::path away = kHome / "needs-away";
  fs::create_directories(away);
  std::ofstream(away / "indexes.toml") << "[[index]]\nname = \"far\"\nsource = \"file://" << (kHome / "no-such-index.git").generic_string() << "\"\n";
  r = cli({"package", "install", "--from", file}, away, env);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("tank needs package demo-base >=0.2.0 <0.9.0, which isn't installed and can't be fetched: index far can't be read now"));
  CHECK(all_installed() == before);
  // a hub's own package: opening the hub fetches nothing, and the refusal names the command
  const fs::path hub = a_hub("hub-needs"), inside = hub / "packages" / "tank2";
  fs::create_directories(inside.parent_path());
  fs::copy(out / "tank2", inside, fs::copy_options::recursive);
  r = cli({"package", "install", "--from", inside.string(), "--hub", hub.string()}, data, env);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("tank2 needs package demo-suite ^1.0.0 · paperboat package install demo-suite"));
  CHECK(all_installed() == before);

  // an index that rewrote an entry since it was installed here is never taken silently, as for an install by name
  REQUIRE(cli({"package", "install", "demo-suite"}, data, env).ok());
  for (const char* name : {"demo-suite", "demo-base"}) REQUIRE(cli({"package", "remove", name}).ok());
  const auto now = all_installed();
  std::ofstream(index / "packages" / "demo-suite" / "1.1.0.toml", std::ios::app) << "# not as it was\n";
  r = cli({"package", "install", "--from", file}, data, env);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("index needs rewrote demo-suite 1.1.0 since it was installed here"));
  r = cli({"package", "install", "--from", file, "--dry-run", "--json"}, data, env);
  CHECK(r.exit_code == 1);
  CHECK_THAT(json::parse(r.stdout_text)["problems"][0].get<std::string>(), ContainsSubstring("rewrote demo-suite 1.1.0"));
  CHECK(packages_installed().empty());
  CHECK(all_installed() == now);
  r = cli({"package", "install", "--from", file, "--accept-rewrite"}, data, env);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK(packages_installed().size() == 3);
  for (const char* name : {"tank", "demo-suite", "demo-base"}) CHECK(cli({"package", "remove", name}).ok());
  remove_app("demo");
}

// The doc bot on 0.16: an install that was ended half way left what had gone in so far, some of it in no record
TEST_CASE("an install killed at any step: a command that only reads says so, the next that changes packages takes it all back", "[cli][index][install-cut-short]") {
  const HalfWay h(true);
  const auto before = all_installed();
  // one to its end, which names each step it comes to, and out again
  const auto whole = h.run(HalfWay::kInstall, "?");
  INFO(whole.stdout_text << whole.stderr_text);
  REQUIRE(whole.ok());
  std::vector<std::string> kills;
  std::map<std::string, int> times;
  std::istringstream said(whole.stderr_text);
  for (std::string line; std::getline(said, line);)
    if (line.starts_with("test step ")) kills.push_back(line.substr(10) + ":" + std::to_string(++times[line.substr(10)]));
  std::set<std::string> steps;
  for (const auto& [step, n] : times) steps.insert(step);
  CHECK(steps == std::set<std::string>{"install-noted", "install-adding", "install-aside", "install-added", "install-one", "install-package", "install-each", "install-over"});
  CHECK(json::parse(h.run({"package", "list", "--json"}).stdout_text).size() == 3);
  CHECK(h.run({"package", "doctor"}).exit_code == 0);
  CHECK(fs::is_empty(kHome / "packages" / "installing"));
  CHECK_FALSE(fs::exists(kHome / "apps" / ".halfapp.was"));
  REQUIRE(h.run({"package", "remove", "top"}).ok());
  REQUIRE(h.run({"package", "remove", "base"}).ok());
  REQUIRE(h.run({"addon", "add", "demo-hlib", "Lib@1.0"}).ok());
  REQUIRE(h.run({"app", "install", "halfapp", "--from", (kHome / "rel" / "halfapp-1.0.0").string()}).ok());
  fs::remove_all(kHome / "packages" / "src" / "plots");  // the copy kept of what came with the app, which goes without it
  REQUIRE(all_installed() == before);
  for (const auto& at : kills) h.killed(at, at.ends_with(":1"));
}

TEST_CASE("an install killed as it changes a library: the version you had is back, where a runtime keeps one at a time", "[cli][index][install-cut-short]") {
  const HalfWay h(false);
  for (const char* at : {"install-adding:2", "install-added:2", "install-one:2"}) h.killed(at, false);  // the first is base-kit
}

TEST_CASE("an install killed half way: what can't be taken back is said with its folder and tried again, and holds up nothing else", "[cli][index][install-cut-short]") {
  if (::geteuid() == 0) SKIP("root may change any folder");
  const HalfWay h(true);
  const auto before = all_installed();
  // Lib, the runtime tinyrt and top-kit are in
  CHECK(h.run({"package", "install", "top", "--replace"}, "install-one:4").exit_code == 137);
  const fs::path stuck = kHome / "runtimes" / "tinyrt";
  REQUIRE(fs::exists(stuck / "runtime.toml"));
  fs::permissions(stuck, fs::perms::owner_read | fs::perms::owner_exec);
  auto r = h.run({"addon", "add", "demo-hlib", "Other@1.0"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());  // its own work is done
  CHECK_THAT(r.stderr_text, ContainsSubstring("not all of what it had put in could be taken out"));
  CHECK_THAT(r.stderr_text, ContainsSubstring("could not remove " + stuck.string()));
  CHECK_FALSE(fs::exists(kHome / "kits" / "top-kit"));  // the rest is out
  CHECK_FALSE(fs::exists(kHome / "kits" / "base-kit"));
  CHECK(record("Lib")["version"] == "1.0");
  CHECK(fs::exists(kHome / "packages" / "installing" / "top.toml"));
  r = h.run({"package", "doctor", "--fix"});
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring(stuck.string()));
  fs::permissions(stuck, fs::perms::owner_all);
  r = h.run({"addon", "remove", "demo-hlib", "Other"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("what it had put in is taken out again"));
  CHECK(all_installed() == before);

  // the same package can go in again while something of it is stuck: that is its now, and nothing takes it back after
  CHECK(h.run({"package", "install", "top", "--replace"}, "install-one:4").exit_code == 137);
  fs::permissions(stuck, fs::perms::owner_read | fs::perms::owner_exec);
  r = h.run({"package", "install", "top", "--replace"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  fs::permissions(stuck, fs::perms::owner_all);
  r = h.run({"addon", "add", "demo-hlib", "Other@1.0"});
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(r.stderr_text, !ContainsSubstring("cut short"));
  CHECK(record("tinyrt")["owner"] == "top");
  CHECK(record("top-kit")["owner"] == "top");
  CHECK(h.run({"package", "doctor"}).exit_code == 0);
}

// ── `paperboat list`: what a search can find of the manifests, here and in the indexes ──

namespace {
const std::string kCommit = "0123456789abcdef0123456789abcdef01234567";
std::string git_addon(const std::string& kind, const std::string& name, const std::string& more = "") {
  return "[[addon]]\nkind = \"" + kind + "\"\nname = \"" + name + "\"\n" + more + "source = { git = \"https://example.org/x.git\", tag = \"v1.0.0\", commit = \"" + kCommit + "\" }\n";
}
// after its add-on, whose `provides` has the type
const std::string kKalmanWords = "[[addon.blocks]]\ntype = \"kalman\"\nlabel = \"Kalman filter\"\ndescription = \"Estimates a state from what is measured.\"\nalias = [\"observer\"]\n";
void list_entry(const fs::path& index, const std::string& name, const std::string& version, const std::string& addons, const std::string& words = "") {
  put(index / "packages" / name / (version + ".toml"), "paperboat-package = 1\n[package]\nname = \"" + name + "\"\nversion = \"" + version + "\"\n" + words + addons);
}
// `platform`: the index that ships with Paperboat, in this data folder's indexes.toml
fs::path list_data(const fs::path& platform) {
  const fs::path data = no_apps();
  put(data / "indexes.toml", "[[index]]\nname = \"" + platform.filename().string() + "\"\nsource = \"" + platform.generic_string() + "\"\n");
  return data;
}
json rows_of(const fs::path& data, std::vector<std::pair<std::string, std::string>> env = {}) {
  const auto r = cli({"list", "--json"}, data, std::move(env));
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  return json::parse(r.stdout_text);
}
std::set<std::string> ids_of(const json& rows) {  // each once; without the runtimes here, which are this build's
  std::set<std::string> ids, here;
  for (const auto& x : rows) CHECK((x["kind"] == "runtime" && x["installed"] == true ? here : ids).insert(x["id"]).second);
  return ids;
}
json row_of(const json& rows, const std::string& id) {
  for (const auto& x : rows)
    if (x["id"] == id) return x;
  return nullptr;
}
}  // namespace

TEST_CASE("paperboat list: what the indexes have and isn't installed, each thing once, by its own words", "[cli][list]") {
  fs::remove_all(kHome);
  const fs::path own = index_folder("own"), mine = index_folder("mine"), data = list_data(own);
  list_entry(own, "solid", "1.0.0", "[[addon]]\nkind = \"app\"\nname = \"solid\"\nsource = { url = \"https://example.org/solid.tar.gz\", sha256 = \"" + std::string(64, 'a') + "\", platforms = [\"any\"] }\n");
  put(own / "packages" / "solid" / "1.0.0" / "app.toml",
      "name = \"solid\"\nlabel = \"Solid\"\ndescription = \"Solids from flat faces.\"\nlaunch = \"bin/serve\"\nport = 27260\nopens = [\"sol\"]\nalias = [\"cad\"]\n"
      "[[actions]]\nid = \"extrude\"\nlabel = \"Extrude…\"\ndescription = \"Push a flat profile into a solid.\"\nalias = [\"pad\", \"pull\"]\non = [\"face\", \"sketch\"]\n"
      "[[actions]]\nid = \"check\"\nlabel = \"Check\"\ntypes = [\"sol\", \"@hub\"]\n"
      "[[actions]]\nid = \"card\"\nlabel = \"Card\"\ntypes = [\"sol\"]\nwhere = [\"card\"]\n");
  list_entry(own, "kit", "1.0.0", git_addon("toolkit", "old", "provides = [\"gone\"]\n"));
  list_entry(own, "kit", "1.1.0", git_addon("toolkit", "arm", "provides = [\"kalman\", \"lqr\"]\n") + kKalmanWords + git_addon("later-kind", "leg", "description = \"Two legs.\"\nalias = [\"walk\"]\n") + git_addon("example", "hello", "description = \"Says hello.\"\napp = \"solid\"\n"));
  list_entry(own, "filters", "1.0.0", git_addon("toolkit", "bayes", "description = \"The best estimate.\"\nalias = [\"sensor fusion\"]\nprovides = [\"kalman\"]\n"), "label = \"Filters\"\nalias = [\"tracking\"]\n");
  list_entry(own, "rust-rt", "1.0.0", git_addon("runtime", "rust", "alias = [\"cargo\"]\n"), "label = \"Rust\"\ndescription = \"Rust code in notes.\"\n");
  list_entry(own, "carts", "1.0.0", git_addon("example", "pole"));
  list_entry(own, "elsewhere", "1.0.0", "[[addon]]\nkind = \"toolkit\"\nname = \"elsewhere\"\nprovides = [\"far\"]\nsource = { url = \"https://example.org/e.tar.gz\", sha256 = \"" + std::string(64, 'b') + "\", platforms = [\"darwin-arm64\"] }\n");
  list_entry(mine, "kit", "9.0.0", git_addon("toolkit", "taken-over", "provides = [\"bad\"]\n"));
  list_entry(mine, "bench", "1.0.0", git_addon("toolkit", "bench"));
  REQUIRE(cli({"index", "add", "mine", mine.string()}, data).ok());

  const json rows = rows_of(data, {{"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}});
  // the app and the runtime stand for their packages, a package with one thing is one row; not one with no build for
  // this computer, nor one that another index's package of the same name stands before
  CHECK(ids_of(rows) == std::set<std::string>{"app:solid", "solid.extrude", "solid.check", "package:kit", "toolkit:kit/arm", "later-kind:kit/leg", "example:kit/hello", "block:kit/kalman",
                                              "block:kit/lqr", "package:filters", "block:filters/kalman", "runtime:rust", "example:carts/pole", "package:bench"});
  for (const auto& x : rows) CHECK(x["installed"] == (x["kind"] == "runtime" && x["id"] != "runtime:rust"));
  CHECK(row_of(rows, "solid.extrude") == json{{"id", "solid.extrude"}, {"kind", "action"}, {"label", "Extrude…"}, {"description", "Push a flat profile into a solid."}, {"alias", {"pad", "pull"}}, {"on", {"face", "sketch"}}, {"app", "solid"}, {"package", "solid"}, {"from", "paperboat"}, {"installed", false}});
  CHECK(row_of(rows, "solid.check")["on"] == json::array({"file.sol"}));
  CHECK(row_of(rows, "app:solid")["alias"] == json::array({"cad"}));
  const json filters = row_of(rows, "package:filters");
  CHECK(filters["label"] == "Filters");
  CHECK(filters["description"] == "The best estimate.");
  CHECK(filters["alias"] == json::array({"tracking", "sensor fusion"}));
  CHECK(row_of(rows, "later-kind:kit/leg")["description"] == "Two legs.");
  CHECK(row_of(rows, "runtime:rust")["description"] == "Rust code in notes.");
  CHECK(row_of(rows, "example:kit/hello")["app"] == "solid");
  CHECK(row_of(rows, "block:kit/kalman")["package"] == "kit");
  CHECK(row_of(rows, "block:kit/kalman")["label"] == "Kalman filter");  // in its words, one without them by its type
  CHECK(row_of(rows, "block:kit/kalman")["description"] == "Estimates a state from what is measured.");
  CHECK(row_of(rows, "block:kit/kalman")["alias"] == json::array({"observer"}));
  CHECK(row_of(rows, "block:kit/lqr")["label"] == "lqr");
  CHECK(row_of(rows, "block:filters/kalman")["label"] == "kalman");
  for (const char* word : {"kalman filter", "from what is measured", "OBSERVER"}) {  // and `package search` finds its package by them
    INFO(word);
    const json found = json::parse(cli({"package", "search", word, "--json"}, data).stdout_text);
    REQUIRE(found.size() == 1);
    CHECK(found[0]["name"] == "kit");
  }
  CHECK(row_of(rows, "package:kit")["from"] == "paperboat");
  CHECK(row_of(rows, "package:bench")["from"] == "yours");  // an index you added
  const auto said = cli({"list"}, data);
  CHECK(said.ok());
  CHECK_THAT(said.stdout_text, ContainsSubstring("(install filters)"));

  // the same example is here, among paperboat-examples: that one can be opened
  put(kHome / "cache" / "examples" / "carts" / "pole" / "example.toml", "kind = \"flow\"\napp = \"simplicial\"\nname = \"Pole\"\n");
  CHECK(row_of(rows_of(data), "example:carts/pole")["installed"] == true);
  // your indexes.toml can't be read: said, and only what comes from the indexes is missing
  put(kHome / "indexes.toml", "[[index\n");
  const auto broken = cli({"list", "--json"}, data);
  CHECK(broken.ok());
  CHECK_THAT(broken.stderr_text, ContainsSubstring("indexes.toml"));
  CHECK(ids_of(json::parse(broken.stdout_text)) == std::set<std::string>{"example:carts/pole"});
  fs::remove_all(kHome);
}

TEST_CASE("paperboat list: what is installed, by its own manifest: in no index, older than its index's, from a hub, waiting", "[cli][list]") {
  fs::remove_all(kHome);
  handler_app("demo-kit");  // an app installed from its release
  put(kHome / "apps" / "demo" / "app.toml", "name = \"demo\"\nlabel = \"Demo\"\ndescription = \"A demo.\"\nlaunch = \"bin/demo\"\nport = 27262\nhosts = [\"demo-kit\"]\n");
  const fs::path checkout = kHome / "my-checkout";  // and one linked from a folder
  put(checkout / "app.toml", "name = \"mine\"\nlabel = \"Mine\"\ndescription = \"My own.\"\nlaunch = \"serve\"\nport = 27263\n");
  put(checkout / "serve", "#!/bin/sh\n");
  fs::permissions(checkout / "serve", fs::perms::owner_all);
  fs::create_directory_symlink(checkout, kHome / "apps" / "mine");
  put(kHome / "apps" / "mine.toml", "version = \"\"\nfrom = \"" + checkout.string() + "\"\n");
  const fs::path own = index_folder("own"), data = list_data(own);
  kit_entry(own, "grip", "1.0.0");
  keep_kit("grip", "1.0.0");
  REQUIRE(cli({"package", "install", "grip"}, data).ok());
  list_entry(own, "grip", "2.0.0", git_addon("toolkit", "newer", "provides = [\"tomorrow\"]\n"), "label = \"Grip 2\"\n");
  const fs::path lab = package_folder("lab", kKit + kRuntime + kWaits + example_addon("pole") + "[[addon]]\nkind = \"toolkit\"\nname = \"blocks\"\nprovides = [\"sum\"]\nsource = { path = \"kits/kit-a\" }\n[[addon.blocks]]\ntype = \"sum\"\nlabel = \"Sum of signals\"\n",
                                      "label = \"The lab's\"\nalias = [\"bench\"]\n");
  example_in(lab, "pole", "Pole on a cart");
  auto r = cli({"package", "install", "--from", lab.string()}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  const fs::path hub = a_hub("hub-list"), rig = hub / "packages" / "rig";
  put(rig / "paperboat-package.toml", "paperboat-package = 1\n[package]\nname = \"rig\"\nversion = \"1.0.0\"\n[[addon]]\nkind = \"demo-kit\"\nname = \"rig-kit\"\nsource = { path = \"kit\" }\n");
  put(rig / "kit" / "kit.toml", "name = \"rig-kit\"\n");
  r = cli({"package", "install", "--from", rig.string(), "--hub", hub.string()}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());

  const json rows = rows_of(data);
  CHECK(row_of(rows, "package:grip")["installed"] == true);
  CHECK(row_of(rows, "package:grip")["label"] == "grip");  // 1.0.0's, not what 2.0.0 would bring
  CHECK(row_of(rows, "package:grip")["from"] == "paperboat");
  CHECK(row_of(rows, "block:grip/tomorrow").is_null());
  // in no index: its rows are there all the same, and it is stood for by the runtime it brings
  CHECK(row_of(rows, "runtime:tinyrt")["package"] == "lab");
  CHECK(row_of(rows, "runtime:tinyrt")["from"] == "yours");
  CHECK(row_of(rows, "runtime:python")["from"] == "paperboat");
  CHECK(row_of(rows, "demo-kit:lab/kit-a")["installed"] == true);
  CHECK(row_of(rows, "later-kind:lab/waits")["installed"] == false);  // nothing here takes its kind yet
  CHECK(row_of(rows, "block:lab/sum")["installed"] == false);
  CHECK(row_of(rows, "block:lab/sum")["label"] == "Sum of signals");  // from the manifest that was kept with it
  const json pole = row_of(rows, "example:lab/pole");
  CHECK(pole["label"] == "Pole on a cart");
  CHECK(pole["app"] == "simplicial");
  CHECK(pole["from"] == "yours");
  const json from_hub = row_of(rows, "package:rig");
  CHECK(from_hub["from"] == "hub");
  CHECK(fs::equivalent(from_hub["hub"].get<std::string>(), hub));
  CHECK(row_of(rows, "app:demo")["from"] == "paperboat");
  CHECK(row_of(rows, "app:demo")["installed"] == true);
  CHECK(row_of(rows, "app:mine")["from"] == "yours");
  CHECK(rows.dump().find(checkout.string()) == std::string::npos);
  ids_of(rows);  // each once

  // gone with it; and a package whose kept manifest can't be read is still known by its name
  REQUIRE(cli({"package", "remove", "lab"}, data).ok());
  fs::remove(kHome / "packages" / "src" / "rig" / "1.0.0" / "paperboat-package.toml");
  const json after = rows_of(data);
  for (const auto& x : after) CHECK(x.value("package", "") != "lab");
  CHECK(row_of(after, "package:rig")["label"] == "rig");
  fs::remove_all(kHome);
}

TEST_CASE("paperboat list --guest: what somebody who works in a shared hub may be told of", "[cli][list]") {
  fs::remove_all(kHome);
  handler_app("demo-kit");
  const fs::path own = index_folder("own"), mine = index_folder("mine"), data = list_data(own);
  kit_entry(own, "grip", "1.0.0");  // installed from Paperboat's index; the next two are only in an index
  list_entry(own, "arm", "1.0.0", git_addon("toolkit", "arm", "provides = [\"lqr\"]\n"));
  list_entry(mine, "bench", "1.0.0", git_addon("toolkit", "bench"));
  list_entry(own, "sums", "1.0.0", git_addon("toolkit", "blocks", "provides = [\"add\"]\n"));  // brings what the host has of their own
  keep_kit("grip", "1.0.0");
  REQUIRE(cli({"index", "add", "mine", mine.string()}, data).ok());
  REQUIRE(cli({"package", "install", "grip"}, data).ok());
  const fs::path lab = package_folder("lab", kKit + kRuntime + example_addon("pole") + "[[addon]]\nkind = \"toolkit\"\nname = \"blocks\"\nprovides = [\"sum\"]\nsource = { path = \"kits/kit-a\" }\n");
  example_in(lab, "pole", "Pole on a cart");
  REQUIRE(cli({"package", "install", "--from", lab.string()}, data).ok());
  const auto shared = [&](const std::string& folder, const std::string& name) {
    const fs::path hub = a_hub(folder), pkg = hub / "packages" / name;
    put(pkg / "paperboat-package.toml", "paperboat-package = 1\n[package]\nname = \"" + name + "\"\nversion = \"1.0.0\"\n" + example_addon("rail"));
    example_in(pkg, "rail", "Rail");
    const auto r = cli({"package", "install", "--from", pkg.string(), "--hub", hub.string()}, data);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return hub;
  };
  const fs::path hub = shared("hub-a", "rig"), other = shared("hub-b", "rope");
  const auto told = [&](const std::string& folder) {
    const auto r = cli({"list", "--guest", folder, "--json"}, data);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };

  const json all = rows_of(data), rows = told(hub.string());
  const std::set<std::string> host = ids_of(all), everyones = {"package:grip", "package:arm", "block:arm/lqr"};
  for (const char* id : {"runtime:tinyrt", "demo-kit:lab/kit-a", "block:lab/sum", "example:lab/pole", "package:bench", "example:rig/rail", "example:rope/rail", "package:sums", "block:sums/add"}) {
    INFO(id);
    CHECK_FALSE(row_of(all, id).is_null());
  }
  const auto and_of = [&](std::set<std::string> more) { return more.insert(everyones.begin(), everyones.end()), more; };
  CHECK(ids_of(rows) == and_of({"example:rig/rail"}));
  CHECK(ids_of(told(other.string())) == and_of({"example:rope/rail"}));
  CHECK(ids_of(told("")) == everyones);  // a share of no hub
  CHECK(row_of(rows, "runtime:tinyrt").is_null());
  CHECK_FALSE(row_of(rows, "runtime:python").is_null());
  CHECK(row_of(rows, "package:arm")["installed"] == false);
  // as the host's own row, without where it is from
  for (const json& row : rows) {
    json its = row_of(all, row["id"].get<std::string>());
    CHECK(its.erase("from") == 1);
    its.erase("hub");
    CHECK(row == its);
  }
  for (const std::string& word : {kHome.string(), fs::canonical(kHome).string(), std::string("\"lab\""), std::string("lab/"), std::string("tinyrt"), std::string("bench")}) {
    INFO(word);
    CHECK(rows.dump().find(word) == std::string::npos);
  }
  // the hub reached through a link, as a Mac's folder for temporary files is
  fs::create_directory_symlink(hub, kHome / "linked");
  CHECK(told((kHome / "linked").string()) == rows);

  // what a guest makes there needs is named by the same rule: what only the host has is in no package
  std::ofstream(kHome / "apps" / "demo" / "addons.toml", std::ios::app) << "make = [\".kit\"]\n";
  put(hub / "tank.kit", "one\n");
  const auto needs = [&](const std::string& name, const std::string& list, const std::optional<fs::path>& guest) {
    std::vector<std::string> args{"package", "make", name, (hub / "tank.kit").string(), "--hub", hub.string(), "--needs", list, "--dry-run", "--json"};
    if (guest) args.insert(args.end(), {"--guest", guest->string()});
    const auto r = cli(args, data);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };
  const std::string three = R"([{"kind":"toolkit","name":"arm"},{"kind":"toolkit","name":"blocks"},{"kind":"demo-kit","name":"kit-a"}])", rail = R"([{"kind":"example","name":"rail"}])";
  CHECK(needs("tools", three, std::nullopt)["dependencies"] == json{{"arm", "^1.0.0"}, {"lab", "^1.0.0"}});
  const json guests = needs("tools", three, hub);
  CHECK(guests["dependencies"] == json{{"arm", "^1.0.0"}, {"sums", "^1.0.0"}});  // blocks: the index's, though the host has their own
  REQUIRE(guests["unpackaged"].size() == 1);
  CHECK(guests["unpackaged"][0]["name"] == "kit-a");
  CHECK(guests.dump().find("\"lab\"") == std::string::npos);
  CHECK(needs("tools", rail, hub)["dependencies"] == json{{"rig", "^1.0.0"}});  // the hub's own
  CHECK(needs("tools", rail, other)["dependencies"] == json{{"rope", "^1.0.0"}});
  CHECK(needs("lab", rail, std::nullopt)["installed"].is_object());
  CHECK(needs("lab", rail, hub)["installed"].is_null());

  const auto gone = cli({"list", "--guest", (kHome / "gone").string(), "--json"}, data);
  CHECK(gone.exit_code == 2);
  CHECK(gone.stdout_text.find("package:grip") == std::string::npos);
  for (const char* name : {"lab", "rig", "rope"}) REQUIRE(cli({"package", "remove", name}, data).ok());  // their examples are read-only
  fs::remove_all(kHome);
}

TEST_CASE("paperboat list: the network is never asked, however old the copies are, or with none", "[cli][list]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), remote = index_folder("remote");
  put(data / "apps.toml", "[[apps]]\nname = \"later\"\nlabel = \"Later\"\nrepo = \"https://github.com/example/later\"\ndescription = \"An app\"\nlaunch = \"bin/later\"\nport = 27261\n");
  list_entry(remote, "bench", "1.0.0", git_addon("toolkit", "bench"));
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  REQUIRE(cli({"index", "add", "remote", "file://" + remote.string()}, data).ok());
  // both copies far past the age at which other commands fetch again; and what would fetch only says that it was called
  const fs::path copies = kHome / "cache" / "examples", asked = kHome / "asked", bin = kHome / "stand-ins";
  put(copies / "optim" / "beam" / "example.toml", "kind = \"flow\"\napp = \"simplicial\"\nname = \"Beam\"\ndescription = \"A beam\"\n");
  const auto old = fs::file_time_type::clock::now() - std::chrono::hours(100);
  fs::last_write_time(copies, old);
  fs::last_write_time(kHome / "cache" / "indexes" / "remote" / ".paperboat-fetched", old);
  for (const char* name : {"git", "curl", "gh"}) {
    put(bin / name, "#!/bin/sh\necho \"" + std::string(name) + " $*\" >> '" + asked.string() + "'\nexit 1\n");
    fs::permissions(bin / name, fs::perms::owner_all);
  }
  const std::pair<std::string, std::string> path{"PATH", bin.string() + ":" + std::getenv("PATH")};
  json rows = rows_of(data, {path});
  CHECK(row_of(rows, "package:bench")["installed"] == false);
  CHECK(row_of(rows, "example:optim/beam")["from"] == "paperboat");
  CHECK(row_of(rows, "app:later")["installed"] == false);  // GitHub never asked: whether it has a release isn't known
  CHECK((fs::last_write_time(copies) == old));  // one bool: Catch can't print a file time on macOS

  fs::remove_all(kHome / "cache");
  rows = rows_of(data, {path});
  CHECK(row_of(rows, "package:bench").is_null());
  CHECK(row_of(rows, "example:optim/beam").is_null());
  CHECK(!row_of(rows, "runtime:python").is_null());
  CHECK_FALSE(fs::exists(asked));

  // what GitHub said when it was last asked: no release yet, so there is nothing to install
  put(kHome / "cache" / "releases" / "example_later.json", "[]");
  CHECK(row_of(rows_of(data, {path}), "app:later").is_null());
  CHECK_FALSE(fs::exists(asked));
  cli({"package", "search"}, data, {path});
  CHECK(fs::exists(asked));  // a command that does ask is seen here
  fs::remove_all(kHome);
}

// ── paperboat#981: a network that is there and answers nothing ──

namespace {
// A server that takes every connection and says nothing, as a network behind a sign-in page does. `asked` counts the
// connections it took, `open` those whose program still has them.
class SilentServer {
 public:
  SilentServer() {
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    ::fcntl(fd_, F_SETFD, FD_CLOEXEC);  // no child keeps it open (macOS has no SOCK_CLOEXEC)
    sockaddr_in at{};
    at.sin_family = AF_INET, at.sin_addr.s_addr = htonl(INADDR_LOOPBACK), at.sin_port = 0;
    socklen_t len = sizeof at;
    if (::bind(fd_, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0 || ::listen(fd_, 16) != 0 ||
        ::getsockname(fd_, reinterpret_cast<sockaddr*>(&at), &len) != 0)
      throw std::runtime_error("no server");
    url = "http://127.0.0.1:" + std::to_string(ntohs(at.sin_port));
    serving_ = std::thread([this] {
      std::vector<pollfd> fds{{fd_, POLLIN, 0}};
      while (!stop_) {
        if (::poll(fds.data(), static_cast<nfds_t>(fds.size()), 50) <= 0) continue;
        for (std::size_t i = fds.size() - 1; i > 0; --i) {
          char chunk[4096];
          if (!fds[i].revents || ::read(fds[i].fd, chunk, sizeof chunk) > 0) continue;
          ::close(fds[i].fd), fds.erase(fds.begin() + static_cast<long>(i)), --open;
        }
        if (!(fds[0].revents & POLLIN)) continue;
        const int one = ::accept(fd_, nullptr, nullptr);
        if (one < 0) continue;
        ::fcntl(one, F_SETFD, FD_CLOEXEC);
        fds.push_back({one, POLLIN, 0}), ++open, ++asked;
      }
      for (std::size_t i = 1; i < fds.size(); ++i) ::close(fds[i].fd);
    });
  }
  ~SilentServer() {
    stop_ = true;
    serving_.join();
    ::close(fd_);
  }
  SilentServer(const SilentServer&) = delete;
  SilentServer& operator=(const SilentServer&) = delete;
  std::string url;
  std::atomic<int> asked{0}, open{0};

 private:
  int fd_ = -1;
  std::atomic<bool> stop_{false};
  std::thread serving_;
};

bool within(std::chrono::milliseconds time, const std::function<bool()>& yes) {
  for (const auto until = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < until;) {
    if (yes()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return yes();
}

std::size_t times(const std::string& text, const std::string& word) {
  std::size_t n = 0;
  for (std::size_t at = 0; (at = text.find(word, at)) != std::string::npos; at += word.size()) ++n;
  return n;
}

// The CLI run beside the test, its process known: a signal goes to it alone, as Ctrl C does (what it starts is in groups
// of their own) and as the Launcher's page does when it is left.
struct Beside {
  fs::path pid_file = kHome / "beside.pid", err = kHome / "beside.err";
  std::future<ProcessResult> result;
  Beside(std::vector<std::string> args, const fs::path& data, std::vector<std::pair<std::string, std::string>> env = {}) {
    fs::remove(pid_file), fs::remove(err);
    args.insert(args.begin(), {"/bin/sh", "-c", "echo $$ > \"$0.t\" && mv \"$0.t\" \"$0\"; e=$1; shift; exec \"$@\" 2> \"$e\"", pid_file.string(), err.string(),
                               std::string(PAPERBOAT_BIN_DIR) + "/paperboat"});
    // first, so the test's own wins: sh keeps the last of two
    env.insert(env.begin(), {{"PAPERBOAT_HOME", kHome.string()}, {"PAPERBOAT_RUNTIME_DIR", (kHome / "run").string()}, {"PAPERBOAT_LAUNCHER_SOCKET", ""}, {"PAPERBOAT_GITHUB_API", "file:///nowhere"}, {"PAPERBOAT_TOOL_DIRS", ""}, {"PAPERBOAT_DATA_DIR", data_dir(data)}});
    result = std::async(std::launch::async, [args, env] { return ProcessRunner::run_sync(args, {}, env, std::chrono::seconds(45)); });
  }
  void signal(int sig) {
    wait_for(pid_file);
    ::kill(std::stoi(slurp(pid_file)), sig);
  }
};

// A home whose index `far` is at `source`, with a copy of it from two hours ago, and one of the examples from three days ago.
fs::path far_index(const std::string& source, bool copy = true) {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), cache = kHome / "cache";
  put(data / "apps.toml", "[[apps]]\nname = \"later\"\nlabel = \"Later\"\nrepo = \"https://github.com/example/later\"\ndescription = \"An app\"\nlaunch = \"bin/later\"\nport = 27261\n");
  put(kHome / "indexes.toml", "[[index]]\nname = \"far\"\nsource = \"" + source + "\"\n");
  if (!copy) return data;
  const fs::path kept = index_folder("far");
  index_entry(kept, "control", "0.3.0", "\"lqr\"");
  put(kept / ".paperboat-fetched", "2026-01-02T03:04:05Z\n");
  fs::create_directories(cache / "indexes");
  fs::rename(kept, cache / "indexes" / "far");
  fs::last_write_time(cache / "indexes" / "far" / ".paperboat-fetched", fs::file_time_type::clock::now() - std::chrono::hours(2));
  put(cache / "examples" / "optim" / "beam" / "example.toml", "kind = \"flow\"\napp = \"simplicial\"\nname = \"Beam\"\ndescription = \"A beam\"\n");
  fs::last_write_time(cache / "examples", fs::file_time_type::clock::now() - std::chrono::hours(72));
  return data;
}

bool fetching_left() {
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(kHome / "cache" / "indexes", ec))
    if (e.path().filename().string().find(".fetching-") != std::string::npos) return true;
  return false;
}
}  // namespace

TEST_CASE("a network that answers nothing: a command with a copy uses it in seconds and says so once, and the next doesn't wait (#981)", "[cli][index][network]") {
  SilentServer server;
  const fs::path data = far_index(server.url + "/far.git"), cache = kHome / "cache" / "indexes" / "far";
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_GITHUB_API", server.url}, {"PAPERBOAT_EXAMPLES_DIR", ""}};
  const auto timed = [&](std::vector<std::string> args) {
    const auto began = std::chrono::steady_clock::now();
    auto r = cli(std::move(args), data, env);
    return std::pair{r, std::chrono::steady_clock::now() - began};
  };
  const std::string copy = "using the cache from 2026-01-02T03:04:05Z";

  // the index's host and GitHub both say nothing: one wait and a short one, not one for each
  const auto [apps, apps_took] = timed({"app", "list", "--json"});
  INFO(apps.stderr_text);
  REQUIRE(apps.ok());
  CHECK(apps_took < std::chrono::seconds(12));  // 6; a busy computer takes longer
  CHECK(times(apps.stderr_text, copy) == 1);
  CHECK_THAT(apps.stderr_text, ContainsSubstring("its host doesn't answer"));
  CHECK(json::parse(apps.stdout_text)[0]["stale"]["reason"] == "offline");
  REQUIRE(server.asked >= 2);

  // the next ones ask nobody, and each still says which copy it shows
  int asked = server.asked;
  for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{{"app", "list"}, {"package", "search", "control"}, {"toolkit", "list"}, {"example", "search", "--index", "beam"}}) {
    const auto r = cli(args, data, env);
    INFO(args[0] << " " << args[1] << ": " << r.stderr_text);
    CHECK(r.ok());
    CHECK(times(r.stderr_text, copy) == 1);
  }
  CHECK(json::parse(cli({"index", "list", "--json"}, data, env).stdout_text)[0]["state"] == "offline");
  CHECK(server.asked == asked);

  // each on its own, the first to find it out
  fs::remove(cache / ".paperboat-failed");
  const auto [search, search_took] = timed({"package", "search", "control", "--json"});
  INFO(search.stderr_text);
  CHECK(lists_control(search));
  CHECK(search_took < std::chrono::seconds(10));  // 4
  CHECK(times(search.stderr_text, copy) == 1);
  CHECK(server.asked > asked);
  asked = server.asked;

  if (fs::exists(fs::path(PAPERBOAT_BIN_DIR).parent_path().parent_path() / "paperboat-examples" / "golden.py")) return;  // a checkout beside this one is read instead
  fs::remove(kHome / "cache" / "releases" / ".github.ask");
  const auto at = fs::last_write_time(kHome / "cache" / "examples");
  const auto [examples, examples_took] = timed({"example", "list", "--json"});
  INFO(examples.stderr_text);
  REQUIRE(examples.ok());
  CHECK(json::parse(examples.stdout_text)[0]["id"] == "optim/beam");
  CHECK(examples_took < std::chrono::seconds(10));
  CHECK(times(examples.stderr_text, "examples: using the copy from ") == 1);
  CHECK((fs::last_write_time(kHome / "cache" / "examples") == at));  // still from when it is
  CHECK(server.asked > asked);
  asked = server.asked;
  CHECK_THAT(cli({"example", "list"}, data, env).stderr_text, ContainsSubstring("examples: using the copy from "));
  CHECK(server.asked == asked);
  fs::remove_all(kHome);
}

TEST_CASE("a network that answers nothing, and no copy: it ends with the reason, once for the reads of one page (#981)", "[cli][index][network]") {
  SilentServer server;
  const fs::path data = far_index(server.url + "/far.git", false);
  const auto began = std::chrono::steady_clock::now();
  auto listing = std::async(std::launch::async, [&] { return cli({"index", "list", "--json"}, data); });  // the Launcher's Packages page reads both
  const auto search = cli({"package", "search", "--json"}, data);
  const auto listed = listing.get();
  CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(18));  // 10, and not twice
  const std::string why = "index far can't be reached, and no copy of it is here: could not fetch " + server.url + "/far.git: its host doesn't answer";
  INFO(search.stderr_text << listed.stdout_text);
  CHECK(json::parse(search.stdout_text) == json::array());
  CHECK_THAT(search.stderr_text, ContainsSubstring(why));
  const json row = json::parse(listed.stdout_text)[0];
  CHECK(row["state"] == "unreachable");
  CHECK_THAT(row["error"].get<std::string>(), StartsWith(why));
  CHECK_THAT(search.stderr_text + listed.stderr_text, ContainsSubstring("waiting for 127.0.0.1, 10 seconds at most"));
  const int asked = server.asked;
  CHECK_THAT(cli({"package", "search"}, data).stderr_text, ContainsSubstring("not tried again until a minute after"));
  CHECK(server.asked == asked);

  // an update asked for tries at once
  Beside update({"index", "update", "far"}, data);
  CHECK(within(std::chrono::seconds(5), [&] { return server.asked > asked; }));
  update.signal(SIGINT);
  CHECK(update.result.get().exit_code == 128 + SIGINT);
  fs::remove_all(kHome);
}

TEST_CASE("Ctrl C while an index is fetched: no git and no folder is left, and the next command doesn't wait (#981)", "[cli][index][network]") {
  const auto ended_in = [](Beside& command, int sig) {
    const auto began = std::chrono::steady_clock::now();
    command.signal(sig);
    CHECK(command.result.get().exit_code == 128 + sig);
    CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));
  };
  {  // the host has said nothing
    SilentServer server;
    const fs::path data = far_index(server.url + "/far.git");
    Beside search({"package", "search", "control"}, data);
    REQUIRE(within(std::chrono::seconds(10), [&] { return server.open > 0; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    ended_in(search, SIGINT);
    CHECK(within(std::chrono::seconds(2), [&] { return server.open == 0; }));  // git's connection went with it
    CHECK_FALSE(fetching_left());
    const int asked = server.asked;
    CHECK_THAT(cli({"package", "search", "control"}, data).stderr_text, ContainsSubstring("not tried again until"));
    CHECK(server.asked == asked);
  }
  // the host has answered, and the clone is under way: a git that starts one and gets no further
  const fs::path data = far_index("file://" + (kHome / "indexes-src" / "remote").string()), remote = index_folder("remote"), bin = kHome / "stand-ins", clone = kHome / "clone.pid";
  index_entry(remote, "control", "0.4.0", "\"lqr\"");
  for (std::vector<std::string> args : {std::vector<std::string>{"init", "-q", "-b", "main"}, {"add", "-A"}, {"commit", "-q", "-m", "one"}}) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  }
  const std::string path = std::getenv("PATH");
  put(bin / "git", "#!/bin/sh\nfor a; do [ \"$a\" = clone ] && clone=1; last=$a; done\n[ -z \"$clone\" ] && { PATH='" + path + "'; export PATH; exec git \"$@\"; }\nmkdir -p \"$last/packages\"\necho $$ > '" +
                       clone.string() + ".t' && mv '" + clone.string() + ".t' '" + clone.string() + "'\nexec sleep 40\n");
  fs::permissions(bin / "git", fs::perms::owner_all);
  Beside search({"package", "search", "control"}, data, {{"PATH", bin.string() + ":" + path}});
  wait_for(clone);
  CHECK(fetching_left());
  ended_in(search, SIGTERM);  // a page that is left ends it so
  const int git = std::stoi(slurp(clone));
  CHECK(within(std::chrono::seconds(2), [&] { return ::kill(git, 0) != 0; }));
  if (::kill(git, 0) == 0) ::kill(git, SIGKILL);  // a failure leaves nothing running either
  CHECK_FALSE(fetching_left());
  const auto r = cli({"package", "search", "control", "--json"}, data);  // it answered: asked again at once
  CHECK(json::parse(r.stdout_text)[0]["version"] == "0.4.0");
  fs::remove_all(kHome);
}

TEST_CASE("app list --kept: what is here, however old, and never the network (#994)", "[cli][index][network]") {
  SilentServer server;  // takes every connection and says nothing: GitHub's and the index's
  const fs::path data = far_index(server.url + "/far.git"), releases = kHome / "cache" / "releases";
  put(releases / "example_later.json", R"([{"tag_name":"v1.2.0","assets":[]}])");
  fs::last_write_time(releases / "example_later.json", fs::file_time_type::clock::now() - std::chrono::hours(48));
  put(kHome / "apps" / "later.toml", "version = \"1.0.0\"\nfrom = \"\"\n");
  const std::vector<std::pair<std::string, std::string>> env = {{"PAPERBOAT_GITHUB_API", server.url}, {"PAPERBOAT_EXAMPLES_DIR", ""}};
  const auto kept = [&] {
    const auto began = std::chrono::steady_clock::now();
    const auto r = cli({"app", "list", "--kept", "--json"}, data, env);
    INFO(r.stderr_text);
    REQUIRE(r.ok());
    CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));  // a list that asks waits 4 s at least
    return json::parse(r.stdout_text)[0];
  };
  json app = kept();
  CHECK(app["installed"]["version"] == "1.0.0");
  CHECK(app["available"] == "1.2.0");
  CHECK(app["stale"].is_null());
  CHECK(server.asked == 0);
  // nor do the indexes' packages: Packages' Available takes the copy first
  const auto search = cli({"package", "search", "--kept", "--json"}, data, env);
  INFO(search.stdout_text << search.stderr_text);
  REQUIRE(search.ok());
  CHECK(json::parse(search.stdout_text)[0]["name"] == "control");
  CHECK(server.asked == 0);
  // the other lists a page shows ask nothing either
  CHECK(cli({"package", "status", "--json"}, data, env).ok());
  CHECK(cli({"runtime", "list", "--json"}, data, env).ok());
  CHECK(server.asked == 0);

  // a back-off that stands is still said, so a kept list is not taken for an answer (#623)
  put(releases / ".github.ask", json{{"retry", std::time(nullptr) + 600}, {"limit", true}, {"api", server.url}}.dump());
  CHECK(kept()["stale"]["reason"] == "limit");

  // nothing kept at all: the installed app all the same, with nothing to offer
  fs::remove_all(kHome / "cache");
  app = kept();
  CHECK(app["installed"]["version"] == "1.0.0");
  CHECK(app["available"].is_null());
  CHECK(server.asked == 0);
  fs::remove_all(kHome);
}

TEST_CASE("app list asks for the apps' releases together, the first alone (#994)", "[cli][network]") {
  fs::remove_all(kHome);
  const fs::path data = kHome / "data", stub = kHome / "together.py", port = kHome / "port", asks = kHome / "asks", mode = kHome / "mode", most = kHome / "most";
  std::string apps;
  for (const char* name : {"one", "two", "three", "four"}) apps += "[[apps]]\nname = \"" + std::string(name) + "\"\nrepo = \"x/" + name + "\"\n";
  put(data / "apps.toml", apps);
  // every answer takes a second; `most`: how many waited at once. Mode `limit`: x/three is at GitHub's limit, at once.
  // Mode `hang`: the first answers, the others never do
  put(stub,
      "import http.server, socketserver, sys, threading, time\n"
      "lock, now, top, n = threading.Lock(), 0, 0, 0\n"
      "class H(http.server.BaseHTTPRequestHandler):\n"
      "  def do_GET(self):\n"
      "    global now, top, n\n"
      "    mode = open(sys.argv[3]).read()\n"
      "    with lock:\n"
      "      now, n = now + 1, n + 1\n"
      "      top = max(top, now)\n"
      "      mine = n\n"
      "      open(sys.argv[2], 'a').write(self.path + '\\n')\n"
      "      open(sys.argv[4], 'w').write(str(top))\n"
      "    if mode == 'limit' and '/x/three/' in self.path:\n"
      "      self.send_response(403); self.send_header('X-RateLimit-Remaining', '41'); self.send_header('Retry-After', '600'); self.end_headers()\n"
      "    else:\n"
      "      time.sleep(60 if mode == 'hang' and mine > 1 else 1)\n"
      "      body = b'[{\"tag_name\": \"v1.2.0\"}]'\n"
      "      self.send_response(200); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)\n"
      "    with lock: now -= 1\n"
      "  def log_message(self, *a): pass\n"
      "class Server(socketserver.ThreadingMixIn, socketserver.TCPServer): daemon_threads = True\n"
      "s = Server(('127.0.0.1', 0), H)\n"
      "open(sys.argv[1] + '.t', 'w').write(str(s.server_address[1]))\n"
      "import os; os.replace(sys.argv[1] + '.t', sys.argv[1])\n"
      "s.serve_forever()\n");
  put(mode, "");
  const struct Server {  // stopped however the test ends
    int pid;
    ~Server() { ProcessRunner::kill_pid(pid); }
  } server{ProcessRunner::run_detached({"python3", stub.string(), port.string(), asks.string(), mode.string(), most.string()})};
  wait_for(port);
  const std::vector<std::pair<std::string, std::string>> env{{"PAPERBOAT_GITHUB_API", "http://127.0.0.1:" + slurp(port)}};
  const auto asked = [&] {
    const std::string all = fs::exists(asks) ? slurp(asks) : std::string();
    return std::ranges::count(all, '\n');
  };
  const auto list = [&] {
    const auto r = cli({"app", "list", "--refresh", "--json"}, data, env);
    INFO(r.stdout_text << r.stderr_text);
    REQUIRE(r.ok());
    return json::parse(r.stdout_text);
  };

  json l = list();
  CHECK(asked() == 4);
  CHECK(slurp(most) == "3");  // the first alone, then the other three at once
  for (const json& app : l) CHECK(app["available"] == "1.2.0");

  // the limit, met by one of those asked together, is kept although another answers after it
  put(mode, "limit");
  l = list();
  CHECK(l[2]["stale"]["reason"] == "limit");
  CHECK(l[2]["available"] == "1.2.0");  // the list kept
  const auto after = asked();
  CHECK(fs::exists(kHome / "cache" / "releases" / ".github.ask"));
  list();
  CHECK(asked() == after);

  // Ctrl C while several wait: the command ends, and no curl of it is left
  fs::remove_all(kHome / "cache");
  fs::remove(asks);
  put(mode, "hang");
  ProcessRunner::kill_pid(server.pid);  // a new one: its count of asks starts again
  fs::remove(port);
  const Server hanging{ProcessRunner::run_detached({"python3", stub.string(), port.string(), asks.string(), mode.string(), most.string()})};
  wait_for(port);
  const std::string url = "http://127.0.0.1:" + slurp(port);
  Beside command({"app", "list", "--refresh"}, data, {{"PAPERBOAT_GITHUB_API", url}});
  REQUIRE(within(std::chrono::seconds(20), [&] { return asked() == 4; }));
  const auto began = std::chrono::steady_clock::now();
  command.signal(SIGINT);
  CHECK(command.result.get().exit_code == 128 + SIGINT);
  CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));
  CHECK(within(std::chrono::seconds(2), [&] { return !ProcessRunner::run_sync({"pgrep", "-f", url + "/repos/"}).ok(); }));
  fs::remove_all(kHome);
}

TEST_CASE("an install that needs the network waits longer than a read, says that it waits, and Ctrl C ends it whole (#981)", "[cli][index][network]") {
  SilentServer server;
  const fs::path data = far_index(server.url + "/far.git");
  Beside install({"package", "install", "--from", "https://lab.example/kit.git@v1.0.0"}, data,
                 {{"GIT_CONFIG_COUNT", "1"}, {"GIT_CONFIG_KEY_0", "url." + server.url + "/kit.git.insteadOf"}, {"GIT_CONFIG_VALUE_0", "https://lab.example/kit.git"}});
  CHECK(within(std::chrono::seconds(20), [&] { return slurp(install.err).find("paperboat: waiting for lab.example, 10 minutes at most\n") != std::string::npos; }));
  std::this_thread::sleep_for(std::chrono::seconds(6));  // past every limit of a read
  CHECK(install.result.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
  CHECK(server.open > 0);
  install.signal(SIGINT);
  CHECK(install.result.get().exit_code == 128 + SIGINT);
  CHECK(within(std::chrono::seconds(2), [&] { return server.open == 0; }));
  CHECK(times(slurp(install.err), "waiting for") == 1);
  std::error_code ec;
  CHECK(fs::is_empty(kHome / "cache" / "packages", ec));
  fs::remove_all(kHome);
}

TEST_CASE("paperboat list: what a manifest says is short, plain text", "[cli][list]") {
  fs::remove_all(kHome);
  const fs::path own = index_folder("own"), data = list_data(own);
  std::string crabs;
  for (int i = 0; i < 81; ++i) crabs += "🦀";
  list_entry(own, "odd", "1.0.0", git_addon("toolkit", "odd", "provides = [\"ok\", \"<b>bold</b>\", \"two\\nlines\"]\n"),
             "label = \"Turned\\u202e\"\ndescription = \"" + crabs + "\"\nalias = [\"rs\", \"two\\nlines\", \"" + std::string(25, 'x') + "\", \" \", \"a\", \"b\", \"c\", \"d\", \"e\", \"f\", \"g\", \"h\"]\n");
  const json rows = rows_of(data), odd = row_of(rows, "package:odd");
  CHECK(odd["label"] == "odd");
  CHECK(odd["description"] == crabs.substr(0, 79 * std::string("🦀").size()) + "…");
  CHECK(odd["alias"] == json::array({"rs", "a", "b", "c", "d", "e", "f", "g"}));
  CHECK(row_of(rows, "block:odd/<b>bold</b>")["label"] == "<b>bold</b>");  // shown as it is written: text, never markup
  CHECK(row_of(rows, "block:odd/two\nlines").is_null());
  fs::remove_all(kHome);
}

TEST_CASE("list.changed: a subscriber hears when the list has other rows, and only then", "[cli][list][package-events]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), remote = index_folder("remote");
  const auto publish_index = [&](const std::string& what) {
    for (std::vector<std::string> args : {std::vector<std::string>{"init", "-q", "-b", "main"}, {"add", "-A"}, {"commit", "-q", "-m", what}}) {
      args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
      REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
    }
  };
  list_entry(remote, "bench", "1.0.0", git_addon("toolkit", "bench"));
  publish_index("one");
  const fs::path tools = package_folder("tools", kRuntime + example_addon("pole"));
  example_in(tools, "pole", "Pole");
  // no daemon: none is started for it
  REQUIRE(cli({"package", "install", "--from", tools.string()}, data).ok());
  CHECK_FALSE(fs::exists(kHome / "run" / "control.sock"));
  REQUIRE(cli({"package", "remove", "tools"}, data).ok());

  REQUIRE(cli({"runtime", "list", "--json"}, data, {{"PAPERBOAT_BACKENDS", "native"}}).ok());  // starts it
  Listener l(kHome / "run" / "control.sock", "list.");
  const auto heard = [&](std::vector<std::string> args) {
    const auto r = cli(std::move(args), data);
    INFO(r.stdout_text << r.stderr_text);
    CHECK(r.ok());
    CHECK(l.next() == json{{"event", "list.changed"}});
  };
  heard({"package", "install", "--from", tools.string()});
  CHECK(row_of(rows_of(data), "example:tools/pole")["installed"] == true);
  cli({"package", "install", "--from", tools.string()}, data);  // refused: it is here
  cli({"package", "remove", "tools", "--dry-run"}, data);
  cli({"package", "remove", "not-here"}, data);
  CHECK(l.quiet());
  heard({"package", "remove", "tools"});

  // an app from a folder is in no package, so packages.changed never says it
  const fs::path app = kHome / "my-app";
  put(app / "app.toml", "name = \"mine\"\nlabel = \"Mine\"\ndescription = \"My own.\"\nlaunch = \"serve\"\nport = 27264\n");
  put(app / "serve", "#!/bin/sh\n");
  fs::permissions(app / "serve", fs::perms::owner_all);
  heard({"app", "install", "mine", "--from", app.string()});
  heard({"app", "uninstall", "mine"});

  // an index: added; fetched again with nothing new; with something new, by a search that finds the copy an hour old
  const fs::path stamp = kHome / "cache" / "indexes" / "remote" / ".paperboat-fetched";
  const auto an_hour_old = [&] { fs::last_write_time(stamp, fs::file_time_type::clock::now() - std::chrono::hours(2)); };
  heard({"index", "add", "remote", "file://" + remote.string()});
  CHECK(cli({"index", "update"}, data).ok());
  an_hour_old();
  CHECK(cli({"package", "search", "--json"}, data).ok());
  CHECK(l.quiet());
  list_entry(remote, "arm", "1.0.0", git_addon("toolkit", "arm"));
  publish_index("two");
  an_hour_old();
  heard({"package", "search", "--json"});
  CHECK(row_of(rows_of(data), "package:arm")["installed"] == false);

  // a hub on the list changes no row; the package that only it brought goes with it
  const fs::path hub = a_hub("hub-event"), rig = hub / "packages" / "rig";
  put(rig / "paperboat-package.toml", "paperboat-package = 1\n[package]\nname = \"rig\"\nversion = \"1.0.0\"\n" + example_addon("pole"));
  example_in(rig, "pole", "Pole");
  CHECK(cli({"hub", "add", hub.string()}, data).ok());
  CHECK(l.quiet());
  heard({"package", "install", "--from", rig.string(), "--hub", hub.string()});
  heard({"hub", "remove", "h1", "--yes"});
  CHECK(row_of(rows_of(data), "example:rig/pole").is_null());

  heard({"index", "remove", "remote"});
  CHECK(l.quiet());
  CHECK(cli({"daemon", "stop"}, data).ok());
  fs::remove_all(kHome);
}

TEST_CASE("apps through the index: listed before install, installed, updated and uninstalled as their package", "[cli][app][index-apps]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), lab = index_folder("lab");
  app_entry(lab, "demoapp", "1.0.0", 27270, R"(commands = ["demoapp-word"]
opens = ["demoappx"]
[types.demoappx]
label = "Demo file"
icon = "file-code"
new = "Demo file"
[[actions]]
id = "open"
label = "Open in Demo"
description = "Draws it"
alias = ["plot"]
types = ["demoappx", "otherappx", "@hub"]
run = "page"
where = ["menu", "search"]
primary = true
[[actions]]
id = "run"
label = "Run file"
types = ["demoappx", "@station"]
run = "cli"
cli = "demoapp-word run {file} {hub} {port}"
)");
  REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok());

  // before install: what the index's app.toml says, and where it comes from
  json app = app_named(json::parse(cli({"app", "list", "--json"}, data, web()).stdout_text), "demoapp");
  CHECK(app["label"] == "Demo 1.0.0");
  CHECK(app["description"] == "An app from the index");
  CHECK(app["installed"].is_null());
  CHECK(app["package"] == "demoapp");
  CHECK(app["source"] == "index");
  CHECK(app["index"] == "lab");
  CHECK(app["available"] == "1.0.0");
  CHECK(app["opens"] == json::array({"demoappx"}));
  CHECK(app["types"] == json{{"demoappx", {{"label", "Demo file"}, {"icon", "file-code"}, {"new", "Demo file"}}}});
  const json index_actions = json::array({json{{"id", "open"}, {"name", "demoapp.open"}, {"label", "Open in Demo"}, {"types", {"demoappx", "otherappx", "@hub"}}, {"run", "page"}, {"where", {"menu", "search"}}, {"primary", true}, {"description", "Draws it"}, {"alias", {"plot"}}},
                                          json{{"id", "run"}, {"name", "demoapp.run"}, {"label", "Run file"}, {"types", {"demoappx", "@station"}}, {"run", "cli"}, {"cli", "demoapp-word run {file} {hub} {port}"}, {"description", ""}, {"alias", json::array()}}});
  CHECK(app["actions"] == index_actions);
  CHECK(app["icon"].is_null());  // not installed: the Launcher shows its own mark
  // the terminal's table says where it comes from, as the Launcher's From line does (M1)
  auto table = cli({"app", "list"}, data).stdout_text;
  CHECK_THAT(table, ContainsSubstring("FROM"));
  CHECK_THAT(table, ContainsSubstring("in the index lab · paperboat app install demoapp"));
  // the hint: the word its app.toml adds, before it is installed
  auto r = cli({"demoapp-word"}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("paperboat app install demoapp` adds it"));

  // app install: its package, from the index
  r = cli({"app", "install", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::is_regular_file(kHome / "apps" / "demoapp" / "bin" / "serve"));
  CHECK_FALSE(fs::is_symlink(kHome / "apps" / "demoapp"));
  const auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["name"] == "demoapp");
  CHECK(pk[0]["source"] == "index:lab demoapp@1.0.0");
  CHECK(fs::is_regular_file(kHome / "examples" / "demoapp" / "hello" / "example.toml"));
  app = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp");
  CHECK(app["installed"]["version"] == "1.0.0");
  CHECK(app["package"] == "demoapp");
  CHECK(app["source"] == "index");
  CHECK(app["actions"] == index_actions);
  CHECK(app["icon"] == (kHome / "apps" / "demoapp" / "icon.png").string());
  table = cli({"app", "list"}, data).stdout_text;
  CHECK_THAT(table, ContainsSubstring("lab · unsigned"));
  CHECK_THAT(table, !ContainsSubstring("in the index lab"));
  // installed again: said, nothing changed
  r = cli({"app", "install", "demoapp"}, data, web());
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demoapp is installed"));

  // app update: the package's newer version, the app's new copy with it
  app_entry(lab, "demoapp", "1.1.0", 27270);
  CHECK_THAT(cli({"app", "list"}, data).stdout_text, ContainsSubstring("1.0.0 → 1.1.0"));  // the newer version beside it
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  app = app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp");
  CHECK(app["installed"]["version"] == "1.1.0");
  CHECK(app["label"] == "Demo 1.1.0");
  CHECK(packages_installed()[0]["version"] == "1.1.0");

  // app uninstall: the whole package
  r = cli({"app", "uninstall", "demoapp"}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  // said once (QA of 0.6.0, N1a: "removed demoapp" came from the package's remove too, on stderr)
  const std::string said = r.stdout_text + r.stderr_text;
  CHECK(said.find("removed demoapp") != std::string::npos);
  CHECK(said.find("removed demoapp") == said.rfind("removed demoapp"));
  CHECK(packages_installed().empty());
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp"));
  CHECK_FALSE(fs::exists(kHome / "examples" / "demoapp"));
  // listed again as the index's, not installed
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp")["installed"].is_null());
  fs::remove_all(kHome);
}

TEST_CASE("apps through the index: offline with a cached index, and with none cached app list says so", "[cli][app][index-apps]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), remote = index_folder("remote-apps");
  app_entry(remote, "demoapp", "1.0.0", 27271);
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", remote.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  git({"init", "-q", "-b", "main"});
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  REQUIRE(cli({"index", "add", "remote", "file://" + remote.string()}, data).ok());
  // the index out of reach: its cached copy still serves app list, and the app installs from its archive
  fs::rename(remote, remote.string() + ".gone");
  auto r = cli({"index", "update", "remote"}, data);
  CHECK_FALSE(r.ok());
  r = cli({"app", "list", "--json"}, data, web());
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_named(json::parse(r.stdout_text), "demoapp")["available"] == "1.0.0");
  r = cli({"app", "install", "demoapp"}, data, web());
  INFO(r.stderr_text);
  CHECK(r.ok());
  CHECK(cli({"app", "uninstall", "demoapp"}, data).ok());
  // none cached and out of reach: app list says why its list is short
  fs::remove_all(kHome / "cache" / "indexes");
  r = cli({"app", "list"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("no index could be read"));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("demoapp"));
  fs::remove_all(kHome);
}

TEST_CASE("apps through the index: a signed index's app.toml must match its signature", "[cli][app][index-apps]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), idx = index_folder("signed-apps"), key = kHome / "keys" / "index";
  const std::string pub = test_key(key);
  app_entry(idx, "demoapp", "1.0.0", 27272);
  REQUIRE(sign(idx, key).ok());
  REQUIRE(cli({"index", "add", "signed-apps", idx.string(), "--key", pub}, data).ok());
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp")["label"] == "Demo 1.0.0");
  // changed after signing: the index's app.toml is dropped, said, and the app isn't listed from it
  std::ofstream(idx / "packages" / "demoapp" / "1.0.0" / "app.toml", std::ios::app) << "# changed\n";
  const auto r = cli({"app", "list", "--json"}, data);
  CHECK_THAT(r.stderr_text, ContainsSubstring("packages/demoapp/1.0.0/app.toml doesn't match its signature"));
  CHECK(app_named(json::parse(r.stdout_text), "demoapp").is_null());
  fs::remove_all(kHome);
}

// ── the index's checks for apps and runtimes (P9 PR 5): scripts/check_index.py and scripts/apps_from_index.py ──

namespace {
ProcessResult check_index(const fs::path& idx, std::vector<std::pair<std::string, std::string>> env = {}) {
  const auto w = web();
  env.insert(env.end(), w.begin(), w.end());
  env.emplace_back("PAPERBOAT_DATA_DIR", data_dir());
  return ProcessRunner::run_sync({"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/check_index.py", idx.string(), "--paperboat",
                                  std::string(PAPERBOAT_BIN_DIR) + "/paperboat"},
                                 {}, env, std::chrono::seconds(60));
}
std::string out_of(const ProcessResult& r) { return r.stdout_text + r.stderr_text; }
void replace_in(const fs::path& f, const std::string& from, const std::string& to) {
  std::string t = slurp(f);
  REQUIRE(t.find(from) != std::string::npos);
  t.replace(t.find(from), from.size(), to);
  std::ofstream(f) << t;
}
}  // namespace

// pb#415: an app built per machine lists one archive per build; each is checked as the one archive is
TEST_CASE("scripts/check_index.py: an app's builds per platform, each archive checked", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("apps-builds");
  const fs::path rel = app_release("demoapp", "1.0.0", 30475);
  std::ofstream(rel / "app.toml", std::ios::app) << "description = \"An app from the index\"\n";
  const std::string linux_sha = publish("demoapp-1.0.0-linux-x86_64.tar.gz", kHome / "rel", {"demoapp-1.0.0"}),
                    mac_sha = publish("demoapp-1.0.0-darwin-arm64.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  fs::create_directories(idx / "packages" / "demoapp" / "1.0.0");
  fs::copy_file(rel / "app.toml", idx / "packages" / "demoapp" / "1.0.0" / "app.toml");
  const auto entry = [&](const std::string& mac) {
    std::ofstream(idx / "packages" / "demoapp" / "1.0.0.toml")
        << "paperboat-package = 1\n[package]\nname = \"demoapp\"\nversion = \"1.0.0\"\npaperboat = \">=0.9.0\"\n"
        << "[[addon]]\nkind = \"app\"\nname = \"demoapp\"\nsource = [\n"
        << "  { url = \"https://example.org/demoapp-1.0.0-linux-x86_64.tar.gz\", sha256 = \"" << linux_sha << "\", platforms = [\"linux-x86_64\"] },\n"
        << "  { url = \"https://example.org/" << mac << "\", sha256 = \"" << mac_sha << "\", platforms = [\"darwin-arm64\"] },\n]\n";
  };
  entry("demoapp-1.0.0-darwin-arm64.tar.gz");
  auto r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());
  // the second build gone from the web: said of that build
  entry("demoapp-1.0.0-darwin-x86_64.tar.gz");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages/demoapp/1.0.0.toml: app demoapp (darwin-arm64): "));
  // a list that isn't archives
  std::ofstream(idx / "packages" / "demoapp" / "1.0.0.toml")
      << "paperboat-package = 1\n[package]\nname = \"demoapp\"\nversion = \"1.0.0\"\n[[addon]]\nkind = \"app\"\nname = \"demoapp\"\n"
      << "source = [{ git = \"https://example.org/x.git\", commit = \"" << std::string(40, '0') << "\" }]\n";
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("an app add-on is its release's archive (a url source with its sha256, or one per platform)"));
  fs::remove_all(kHome);
}

// What an app's release attaches for the index's pull request (P9): written from its own archives, nothing typed by hand
TEST_CASE("scripts/index_entry.py: an app release's archives become its index entry, which the index's check passes", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("apps-entry");
  const fs::path rel = app_release("demoapp", "1.0.0", 30475);
  std::ofstream(rel / "app.toml", std::ios::app) << "description = \"An app from the index\"\n";
  std::ofstream(rel / "examples" / "hello" / "example.toml", std::ios::app) << "description = \"Says hello\"\n";
  const std::string release = "furutalab/demoapp/releases/download/v1.0.0/";
  publish(release + "demoapp-1.0.0.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  publish(release + "demoapp-1.0.0-darwin-arm64.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  const auto make = [&] {
    const fs::path at = kWeb / "example.org" / release;
    return ProcessRunner::run_sync({"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/index_entry.py", idx.string(),
                                    "linux-x86_64=" + (at / "demoapp-1.0.0.tar.gz").string(), "darwin-arm64=" + (at / "demoapp-1.0.0-darwin-arm64.tar.gz").string(),
                                    "--repo", "https://example.org/furutalab/demoapp.git", "--license", "MIT", "--requires", ">=0.9.0",
                                    "--paperboat", std::string(PAPERBOAT_BIN_DIR) + "/paperboat"},
                                   {}, {{"PAPERBOAT_DATA_DIR", data_dir()}}, std::chrono::seconds(60));
  };
  auto r = make();
  INFO(out_of(r));
  REQUIRE(r.ok());
  const fs::path at = idx / "packages-2" / "demoapp" / "1.0.0";
  CHECK(slurp(at / "app.toml") == slurp(rel / "app.toml"));
  CHECK_FALSE(fs::exists(idx / "packages" / "demoapp"));
  r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());
  // and paperboat reads it, the app and its example, without a word
  const auto data = kHome / "data";
  REQUIRE(cli({"index", "add", "entry", idx.string()}, data).ok());
  r = cli({"package", "search", "hello", "--json"}, data);
  CHECK(r.stderr_text.empty());
  CHECK_THAT(r.stdout_text, ContainsSubstring("demoapp"));

  // an app.toml paperboat refuses: said, and nothing written
  fs::remove_all(idx / "packages-2");
  std::ofstream(rel / "app.toml", std::ios::app) << "colour = \"teal\"\n";
  publish(release + "demoapp-1.0.0.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  publish(release + "demoapp-1.0.0-darwin-arm64.tar.gz", kHome / "rel", {"demoapp-1.0.0"});
  r = make();
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("colour"));
  CHECK_FALSE(fs::exists(idx / "packages-2"));
  fs::remove_all(kHome);
}

TEST_CASE("scripts/check_index.py: an app's package: its archive, its app.toml beside it, its port, opens and words (P9)", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("apps-check");
  app_entry(idx, "demoapp", "1.0.0", 30475);
  auto r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());
  const fs::path entry = idx / "packages" / "demoapp" / "1.0.0.toml", beside = idx / "packages" / "demoapp" / "1.0.0" / "app.toml";

  // the app.toml beside the entry is the archive's, byte for byte; and it is there
  std::ofstream(beside, std::ios::app) << "# not the release's\n";
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages/demoapp/1.0.0/app.toml isn't the app.toml in its archive"));
  fs::remove(beside);
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages/demoapp/1.0.0/app.toml is missing"));
  // beside the entry as <version>.app.toml, 0.5.0 would read it as an entry and warn on every command (QA N11)
  fs::copy_file(idx / "packages" / "demoapp" / "1.0.0.toml", idx / "packages" / "demoapp" / "1.0.0.app.toml");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages/demoapp/1.0.0.app.toml: an app's app.toml is packages/<name>/<version>/app.toml"));
  fs::remove(idx / "packages" / "demoapp" / "1.0.0.app.toml");

  // the archive: its SHA-256, and its folder <app>-<version>
  app_entry(idx, "demoapp", "1.0.0", 30475);
  const std::string text = slurp(entry);
  replace_in(entry, "sha256 = \"", "sha256 = \"0");
  {
    std::string t = slurp(entry);
    const auto at = t.find("sha256 = \"") + 10;
    t.erase(at + 64, 1);  // 64 hex again, a wrong one
    std::ofstream(entry) << t;
  }
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("doesn't match its sha256"));
  std::ofstream(entry) << text;
  fs::copy_file(entry, idx / "packages" / "demoapp" / "1.0.1.toml");
  fs::create_directories(idx / "packages" / "demoapp" / "1.0.1");
  fs::copy_file(beside, idx / "packages" / "demoapp" / "1.0.1" / "app.toml");
  replace_in(idx / "packages" / "demoapp" / "1.0.1.toml", "version = \"1.0.0\"", "version = \"1.0.1\"");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("its archive's folder is demoapp-1.0.0, not demoapp-1.0.1"));
  fs::remove(idx / "packages" / "demoapp" / "1.0.1.toml");
  fs::remove_all(idx / "packages" / "demoapp" / "1.0.1");

  // named after its package; from an archive, never git
  replace_in(entry, "name = \"demoapp\"\nsource", "name = \"otherapp\"\nsource");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("an app's package is named after it: app otherapp in package demoapp"));
  std::ofstream(entry) << text;

  // a home port in 30471-30499, one app's only; a file type and a first word one app's only
  app_entry(idx, "demoapp", "1.0.0", 27270);
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("port 27270 isn't a home port (30471-30499)"));
  app_entry(idx, "demoapp", "1.0.0", 30475);
  app_entry(idx, "otherapp", "1.0.0", 30475);
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("port 30475 is both demoapp's and otherapp's"));
  app_entry(idx, "otherapp", "1.0.0", 30476, "commands = [\"demoapp-word\"]\nopens = [\"demoappx\"]\n");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring(".demoappx is opened by both demoapp and otherapp"));
  CHECK_THAT(out_of(r), ContainsSubstring("the command word demoapp-word is both demoapp's and otherapp's"));
  // an add-on kind is one app's to host (QA of 0.6.0, N3); toolkit, a word of paperboat's own, is the app's that hosts it
  app_entry(idx, "demoapp", "1.0.0", 30475, "commands = [\"demoapp-word\", \"toolkit\"]\nhosts = [\"toolkit\"]\n");
  app_entry(idx, "otherapp", "1.0.0", 30476, "commands = [\"otherapp-word\"]\nhosts = [\"toolkit\"]\n");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("the add-on kind toolkit is hosted by both demoapp and otherapp"));
  // review of #490: as app check, a word of paperboat's own only for a kind the app hosts, never one paperboat installs
  app_entry(idx, "otherapp", "1.0.0", 30476, "commands = [\"otherapp-word\", \"package\"]\nhosts = [\"example\"]\n");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("app otherapp: otherapp-1.0.0/app.toml: commands has 'package', a word of paperboat's own"));
  CHECK_THAT(out_of(r), ContainsSubstring("app otherapp: otherapp-1.0.0/app.toml: hosts has 'example', a kind paperboat installs itself"));
  CHECK_THAT(out_of(r), !ContainsSubstring("commands has 'toolkit'"));
  app_entry(idx, "otherapp", "1.0.0", 30476);
  app_entry(idx, "demoapp", "1.0.0", 30475);
  r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());

  // QA of 0.6.0, NB2: what paperboat's app check refuses, the index refuses: its own rules, run by paperboat
  for (const auto& [words, said] : std::vector<std::pair<std::string, std::string>>{
           {"needs = [\"ruby\"]\n", "needs has 'ruby', which paperboat doesn't know"},
           {"lauch = \"bin/serve\"\n", "lauch is unknown"},
           {"colour = \"red\"\n", "colour is unknown"},
           {"commands = [\"toolkit\"]\nhosts = [\"toolkit\"]\n", "hosts names kinds, but the folder has no addons.toml"}}) {
    app_entry(idx, "otherapp", "1.0.0", 30476, words);
    r = check_index(idx);
    INFO(words << out_of(r));
    CHECK(r.exit_code == 1);
    CHECK_THAT(out_of(r), ContainsSubstring("packages/otherapp/1.0.0.toml: app otherapp: otherapp-1.0.0/app.toml: " + said));
  }
  // an install passes over a key it doesn't know, so the index names it, in the entry too
  app_entry(idx, "otherapp", "1.0.0", 30476);
  replace_in(idx / "packages" / "otherapp" / "1.0.0.toml", "description = \"The otherapp app\"\n", "description = \"The otherapp app\"\nkeywords = [\"x\"]\n");
  r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages/otherapp/1.0.0.toml: package.keywords: unknown (a typo, or a newer format?)"));
  // QA of 0.6.0, N12: a kind it uses that nothing declares is a typo that hears nothing, ever; the platform's and the
  // runtimes' kinds are known
  app_entry(idx, "otherapp", "1.0.0", 30476, "uses = [\"julia-pakage\"]\n");
  r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages/otherapp/1.0.0/app.toml: uses has 'julia-pakage', a kind no runtime, app or index declares"));
  app_entry(idx, "otherapp", "1.0.0", 30476, "uses = [\"julia-package\", \"example\"]\n");
  r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());

  // Actions may cross file ownership and mix extensions with places. Distinct file types may each have a primary.
  app_entry(idx, "demoapp", "1.0.0", 30475,
            "commands = [\"demoapp-word\"]\nopens = [\"demoappx\"]\n"
            "[[actions]]\nid = \"inspect\"\nlabel = \"Inspect\"\ntypes = [\"demoappx\", \"otherappx\", \"@hub\"]\nrun = \"page\"\n"
            "[[actions]]\nid = \"open\"\nlabel = \"Open\"\ntypes = [\"demoappx\"]\nrun = \"page\"\nprimary = true\n");
  app_entry(idx, "otherapp", "1.0.0", 30476,
            "commands = [\"otherapp-word\"]\nopens = [\"otherappx\"]\n"
            "[[actions]]\nid = \"open\"\nlabel = \"Open\"\ntypes = [\"otherappx\", \"@station\"]\nrun = \"page\"\nprimary = true\n");
  r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());

  // Two apps cannot both claim the primary action for an extension, including when one action names another app's type.
  app_entry(idx, "demoapp", "1.0.0", 30475,
            "commands = [\"demoapp-word\"]\nopens = [\"demoappx\"]\n"
            "[[actions]]\nid = \"export\"\nlabel = \"Export\"\ntypes = [\"otherappx\", \"@hub\"]\nrun = \"page\"\nprimary = true\n");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK(out_of(r) == "packages/otherapp/1.0.0/app.toml: .otherappx has primary actions in both demoapp and otherapp\n");

  // and without a paperboat to run, it says so rather than pass
  r = ProcessRunner::run_sync({"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/check_index.py", idx.string()}, {}, web(), std::chrono::seconds(60));
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("can't be checked as paperboat checks it: give --paperboat"));
  fs::remove_all(kHome);
}

TEST_CASE("scripts/check_index.py: a runtime add-on's image is pinned by digest and its signer checked (P9)", "[cli][index]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("runtime-check"), src = kHome / "rt";
  // a cosign that says yes for one signer only: check_runtime_signers.py runs it
  const fs::path bin = kHome / "bin";
  fs::create_directories(bin);
  std::ofstream(bin / "cosign") << "#!/bin/sh\ncase \"$*\" in *paperboatlab/paperboat*) exit 0;; esac\necho 'no matching signatures' >&2\nexit 1\n";
  fs::permissions(bin / "cosign", fs::perms::owner_all);
  const std::vector<std::pair<std::string, std::string>> env = {{"PATH", bin.string() + ":" + std::getenv("PATH")}};
  const auto runtime = [&](const std::string& image) {
    fs::remove_all(src);
    fs::create_directories(src / "patio-0.1.0" / "runtime" / "ros2");
    std::ofstream(src / "patio-0.1.0" / "runtime" / "ros2" / "runtime.toml")
        << "name = \"ros2\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[image]\n"
        << image;
    const std::string sha = publish("patio-0.1.0.tar.gz", src, {"patio-0.1.0"});
    fs::create_directories(idx / "packages" / "patio");
    std::ofstream(idx / "packages" / "patio" / "0.1.0.toml") << "paperboat-package = 1\n[package]\nname = \"patio\"\nversion = \"0.1.0\"\n"
                                                             << url_addon("runtime", "ros2", "patio-0.1.0.tar.gz", sha, "runtime/ros2");
  };
  const std::string digest = "sha256:" + std::string(64, 'a');
  runtime("ref = \"ghcr.io/paperboatlab/ros2:0.1.0\"\ndigest = \"" + digest + "\"\nsigner = \"https://github.com/paperboatlab/paperboat/.+\"\n");
  auto r = check_index(idx, env);
  INFO(out_of(r));
  CHECK(r.ok());
  runtime("ref = \"ghcr.io/paperboatlab/ros2:0.1.0\"\nsigner = \"https://github.com/paperboatlab/paperboat/.+\"\n");
  r = check_index(idx, env);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("runtime ros2: its image isn't pinned by digest"));
  runtime("ref = \"ghcr.io/paperboatlab/ros2:0.1.0\"\ndigest = \"" + digest + "\"\n");
  r = check_index(idx, env);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("runtime ros2: its image names no signer"));
  runtime("ref = \"ghcr.io/paperboatlab/ros2:0.1.0\"\ndigest = \"" + digest + "\"\nsigner = \"https://github.com/someone/else/.+\"\n");
  r = check_index(idx, env);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("is not signed by https://github.com/someone/else/.+"));
  fs::remove_all(kHome);
}

TEST_CASE("a runtime add-on from an archive's folder installs its runtime.toml (P9)", "[cli][package-install][archive]") {
  fs::remove_all(kHome);
  const fs::path src = kHome / "rt";
  fs::create_directories(src / "kit-0.1.0" / "runtime" / "tiny");
  std::ofstream(src / "kit-0.1.0" / "runtime" / "tiny" / "runtime.toml")
      << "name = \"tiny\"\nversion = \"0.1.0\"\nprotocol = \"paperboat-runtime/0\"\nmodes = [\"exec\"]\n[native]\nrequires = \"sh\"\n";
  const std::string sha = publish("kit-0.1.0.tar.gz", src, {"kit-0.1.0"});
  const fs::path dir = package_folder("tinykit", url_addon("runtime", "tiny", "kit-0.1.0.tar.gz", sha, "runtime/tiny"));
  const auto r = cli({"package", "install", "--from", dir.string()}, {}, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(fs::is_regular_file(kHome / "runtimes" / "tiny" / "runtime.toml"));
  REQUIRE(cli({"package", "remove", "tinykit"}).ok());
  CHECK_FALSE(fs::exists(kHome / "runtimes" / "tiny"));
  fs::remove_all(kHome);
}

// QA N10: an example whose archive can't be downloaded was said to have no example.toml; the download's failure is said
TEST_CASE("scripts/check_index.py: an example's archive that can't be downloaded says so, not that it has no example.toml", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("example-gone");
  app_entry(idx, "demoapp", "1.0.0", 30475);
  REQUIRE(check_index(idx).ok());
  fs::remove(kWeb / "example.org" / "demoapp-1.0.0.tar.gz");  // the archive gone from its URL
  const auto r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("example hello: https://example.org/demoapp-1.0.0.tar.gz can't be downloaded"));
  CHECK_THAT(out_of(r), !ContainsSubstring("has no example.toml"));
  fs::remove_all(kHome);
}

TEST_CASE("scripts/apps_from_index.py: apps.toml's entries for the index's apps, the others kept as they are (P9)", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("apps-make"), apps = kHome / "apps.toml";
  app_entry(idx, "demoapp", "1.0.0", 30475);
  app_entry(idx, "demoapp", "1.1.0", 30475,
            "commands = [\"demoapp-word\"]\nopens = [\"demoappx\"]\nruntimes = [\"julia@1.11\"]\n"
            "uses = [\"julia-package\"]\npackages = { julixplot = \"0.2.0\" }\n");
  // the newer one in packages-2/: one list of versions
  fs::create_directories(idx / "packages-2" / "demoapp");
  fs::rename(idx / "packages" / "demoapp" / "1.1.0.toml", idx / "packages-2" / "demoapp" / "1.1.0.toml");
  fs::rename(idx / "packages" / "demoapp" / "1.1.0", idx / "packages-2" / "demoapp" / "1.1.0");
  fs::create_directories(kHome);
  const std::string hand = "[[apps]]\nname        = \"handapp\"\nlabel       = \"Hand\"   # written by hand\nlaunch      = \"bin/hand\"\nport        = 30477\n";
  std::ofstream(apps) << "# The app registry\n\n"
                      << hand << "\n[[apps]]\nname = \"demoapp\"\nlabel = \"Old\"\nlaunch = \"bin/old\"\nport = 30475\n";
  const auto r = ProcessRunner::run_sync({"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/apps_from_index.py", idx.string(), apps.string()}, {}, {},
                                         std::chrono::seconds(30));
  INFO(out_of(r));
  REQUIRE(r.ok());
  const std::string made = slurp(apps);
  INFO(made);
  CHECK(made.starts_with("# The app registry\n\n" + hand));  // the header and an app the index hasn't: as they were
  CHECK_THAT(made, ContainsSubstring("[[apps]]\nname        = \"demoapp\"\nlabel       = \"Demo 1.1.0\"\nrepo        = \"https://example.org/demoapp\"\n"
                                     "description = \"An app from the index\"\nruntimes    = [\"julia@1.11\"]\nlaunch      = \"bin/serve\"\nport        = 30475\n"
                                     "commands    = [\"demoapp-word\"]\nopens       = [\"demoappx\"]\nuses        = [\"julia-package\"]\n"
                                     "packages    = { julixplot = \"0.2.0\" }\n"));
  CHECK_THAT(made, !ContainsSubstring("Old"));
  CHECK_THAT(made, !ContainsSubstring("icon"));  // not a key older clients know
  // and it reads as apps.toml: this paperboat lists both
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  fs::copy_file(apps, data / "apps.toml");
  const json list = json::parse(cli({"app", "list", "--json"}, data).stdout_text);
  CHECK(app_named(list, "demoapp")["label"] == "Demo 1.1.0");
  CHECK(app_named(list, "handapp")["label"] == "Hand");
  fs::remove_all(kHome);
}

TEST_CASE("the fixture index with an app's package reads here: its app listed before install (tests/data/index-apps)", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps();
  REQUIRE(cli({"index", "add", "fixture", std::string(PAPERBOAT_SOURCE_DIR) + "/tests/data/index-apps"}, data).ok());
  const auto r = cli({"app", "list", "--json"}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());  // nothing skipped: the entry in <version>/ reads too
  CHECK(app_named(json::parse(r.stdout_text), "fixapp")["label"] == "Fix");
  const json found = json::parse(cli({"package", "search", "--json"}, data).stdout_text);
  CHECK(found.size() == 2);
  // fixkit 0.2.0 sits in packages/fixkit/0.2.0/paperboat-package.toml, where 0.5.0 never reads it (QA of 0.6.0, NB3)
  for (const auto& p : found)
    if (p["name"] == "fixkit") CHECK(p["version"] == "0.2.0");
  fs::remove_all(kHome);
}

// ── an app installed from its GitHub release, once an index lists it (P9 PR 6): adopted by its package, or its package
// installed in its place; a checkout stays as it was ──

namespace {
// kHome gone, with any read-only example a failed test left in it
void wipe_home() {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(kHome, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    if (!fs::is_symlink(it->path())) fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
  fs::remove_all(kHome);
}
// A data folder whose apps.toml lists `app` by its GitHub repository, as Paperboat's does while no index has it
fs::path release_apps(const std::string& app, int port) {
  const fs::path data = kHome / "data";
  fs::create_directories(data);
  std::ofstream(data / "apps.toml") << "[[apps]]\nname = \"" << app << "\"\nlabel = \"" << app << "\"\nrepo = \"x/" << app << "\"\nlaunch = \"bin/serve\"\nport = " << port << "\n";
  return data;
}
// `app install` of <app> <version> from its GitHub release: its folder, its marker with the version, no record. The
// release has no app.toml, as those out today have none.
void release_install(const fs::path& data, const std::string& app, const std::string& version, int port) {
  const fs::path stage = kHome / "released", top = stage / (app + "-" + version), gh = kHome / "github";
  fs::remove_all(stage);
  fs::create_directories(stage);
  fs::copy(app_release(app, version, port), top, fs::copy_options::recursive);
  fs::remove(top / "app.toml");
  std::ofstream(top / "stamp") << "installed from its release\n";  // gone if anything reinstalled it
  const std::string file = app + "-" + version + ".tar.gz";
  const fs::path tgz = kHome / "github-assets" / file;
  fs::create_directories(tgz.parent_path());
  REQUIRE(ProcessRunner::run_sync({"tar", "-czf", tgz.string(), "-C", stage.string(), top.filename().string()}).ok());
  fs::create_directories(gh / "repos" / "x" / app);
  std::ofstream(gh / "repos" / "x" / app / "releases") << json{{{"tag_name", "v" + version}, {"html_url", "u"}, {"assets", {{{"name", file}, {"browser_download_url", "file://" + tgz.string()}, {"digest", "sha256:" + paperboat::update::sha256_file(tgz)}}}}}}.dump();
  const auto r = cli({"app", "install", app}, data, {{"PAPERBOAT_GITHUB_API", "file://" + gh.string()}, {"PAPERBOAT_TEST_PLATFORM", "linux-x86_64"}});
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
}
// A project folder with a file of the user's, and the app's session on it
std::string open_project(const fs::path& data, const std::string& app, const fs::path& project) {
  fs::create_directories(project);
  if (!fs::exists(project / "mine.txt")) std::ofstream(project / "mine.txt") << "mine\n";
  const auto r = cli({"app", "open", app, project.string(), "--no-open", "--json"}, data);
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  return json::parse(r.stdout_text)["id"];
}
bool running(const fs::path& data, const std::string& session) {
  return std::ranges::any_of(json::parse(cli({"session", "list", "--json"}, data).stdout_text), [&](const json& s) { return s["id"] == session; });
}
}  // namespace

TEST_CASE("an app installed from its release: at the index's version it is adopted with nothing downloaded; update, uninstall and doctor work", "[cli][app][index-apps]") {
  wipe_home();
  const fs::path data = release_apps("demoapp", 30475), lab = index_folder("lab"), project = kHome / "project";
  release_install(data, "demoapp", "1.0.0", 30475);
  CHECK(record("demoapp").is_null());
  const std::string session = open_project(data, "demoapp", project);
  const fs::path checkout = app_release("localapp", "0.1.0", 30480);
  REQUIRE(cli({"app", "install", "localapp", "--from", checkout.string()}, data).ok());
  app_entry(lab, "demoapp", "1.0.0", 30475);
  REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok());
  fs::remove_all(kWeb);  // nothing may be downloaded: the web is gone
  fs::remove_all(kHome / "cache" / "sources");

  // doctor says it, and how
  auto r = cli({"package", "doctor"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("app demoapp 1.0.0 was installed from its GitHub release: package demoapp (index lab) has it"));
  CHECK(packages_installed().empty());

  r = cli({"package", "doctor", "--fix"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("adopted app demoapp 1.0.0 into package demoapp (index lab): nothing was downloaded"));
  const auto pk = packages_installed();
  REQUIRE(pk.size() == 1);
  CHECK(pk[0]["name"] == "demoapp");
  CHECK(pk[0]["version"] == "1.0.0");
  CHECK(pk[0]["source"] == "index:lab demoapp@1.0.0");
  CHECK(record("demoapp")["owner"] == "demoapp");
  CHECK(fs::is_regular_file(kHome / "apps" / "demoapp" / "stamp"));  // never reinstalled
  CHECK(fs::is_regular_file(kHome / "examples" / "demoapp" / "hello" / "example.toml"));  // from the app's own folder
  // the app's folder stood for its archive in that install only: nothing of it is in the archive cache (review of #468)
  CHECK((!fs::exists(kHome / "cache" / "sources") || fs::is_empty(kHome / "cache" / "sources")));
  CHECK(record("localapp").is_null());  // a checkout: yours as it was, never a package's
  const json list = json::parse(cli({"app", "list", "--json"}, data).stdout_text);
  CHECK(app_named(list, "demoapp")["source"] == "index");
  CHECK(app_named(list, "localapp")["source"] == "checkout");
  CHECK(running(data, session));
  // again: nothing more to do, though the release it came from has no app.toml to compare (QA of 0.6.0, N4)
  r = cli({"package", "doctor"}, data);
  INFO(r.stdout_text);
  CHECK(r.ok());

  // app update: as any package's, not while it runs
  r = cli({"app", "update", "demoapp"}, data);
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demoapp is running"));
  CHECK(running(data, session));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());
  app_entry(lab, "demoapp", "1.1.0", 30475);
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed()[0]["version"] == "1.1.0");
  CHECK(slurp(project / "mine.txt") == "mine\n");
  CHECK(running(data, open_project(data, "demoapp", project)));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());

  // an app.toml that isn't its index's: said
  std::ofstream(kHome / "apps" / "demoapp" / "app.toml", std::ios::app) << "# changed here\n";
  r = cli({"package", "doctor"}, data);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("app demoapp's app.toml isn't the one index lab has for demoapp 1.1.0"));
  CHECK(cli({"app", "uninstall", "demoapp"}, data).ok());
  CHECK(cli({"app", "uninstall", "localapp"}, data).ok());
  CHECK(packages_installed().empty());
  CHECK(record("demoapp").is_null());
  CHECK(slurp(project / "mine.txt") == "mine\n");
  wipe_home();
}

TEST_CASE("an app installed from its release, at a version the index hasn't: said, and app update installs its package; uninstall works as it is", "[cli][app][index-apps]") {
  wipe_home();
  const fs::path data = release_apps("demoapp", 30475), lab = index_folder("lab"), project = kHome / "project";
  app_entry(lab, "demoapp", "1.0.0", 30475);
  const auto listed = [&] { REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok()); };
  const auto unlisted = [&] { REQUIRE(cli({"index", "remove", "lab"}, data).ok()); };

  // uninstalled as it is, before anything records or adopts it
  release_install(data, "demoapp", "0.9.0", 30475);
  listed();
  REQUIRE(cli({"app", "uninstall", "demoapp"}, data).ok());
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp"));
  CHECK(record("demoapp").is_null());

  unlisted();
  release_install(data, "demoapp", "0.9.0", 30475);
  const std::string session = open_project(data, "demoapp", project);
  listed();
  auto r = cli({"package", "doctor", "--fix"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("app demoapp 0.9.0 is in no index at that version (package demoapp has 1.0.0)"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("paperboat app update demoapp installs its package in its place"));  // said once: the fix line has the command
  CHECK_THAT(r.stdout_text, !ContainsSubstring("0.0): paperboat app update"));
  CHECK(r.ok());  // an update to have is news, not a problem (QA of 0.6.0, N4)
  CHECK(record("demoapp")["owner"] == "loose");
  r = cli({"package", "doctor", "--json"}, data);
  CHECK(r.ok());
  CHECK(json::parse(r.stdout_text)["problems"].empty());
  CHECK_THAT(json::parse(r.stdout_text)["notes"][0]["what"].get<std::string>(), ContainsSubstring("is in no index at that version"));
  CHECK(packages_installed().empty());

  // not while it runs: it stays as it was
  r = cli({"app", "update", "demoapp"}, data, web());
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demoapp is running"));
  CHECK(running(data, session));
  CHECK(fs::is_regular_file(kHome / "apps" / "demoapp" / "stamp"));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed()[0]["version"] == "1.0.0");
  CHECK(record("demoapp")["owner"] == "demoapp");
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp" / "stamp"));  // the package's copy took its place
  CHECK(slurp(project / "mine.txt") == "mine\n");
  CHECK(running(data, open_project(data, "demoapp", project)));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());
  r = cli({"package", "doctor"}, data);
  INFO(r.stdout_text);
  CHECK(r.ok());
  REQUIRE(cli({"app", "uninstall", "demoapp"}, data).ok());
  CHECK(packages_installed().empty());

  // the first package command adopts one too, though it changes nothing of the app's
  unlisted();
  release_install(data, "demoapp", "1.0.0", 30475);
  listed();
  const fs::path other = package_folder("other", "[[addon]]\nkind = \"zed-kind\"\nname = \"z\"\nsource = { path = \"kits/kit-a\" }\n");  // waits
  r = cli({"package", "install", "--from", other.string()}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("adopted app demoapp 1.0.0 into package demoapp"));
  CHECK(record("demoapp")["owner"] == "demoapp");
  REQUIRE(cli({"app", "uninstall", "demoapp"}, data).ok());
  REQUIRE(cli({"package", "remove", "other"}, data).ok());
  CHECK(slurp(project / "mine.txt") == "mine\n");
  wipe_home();
}

namespace {
std::string app_version(const std::string& app) {
  return toml::parse_file((kHome / "apps" / (app + ".toml")).string())["version"].value_or(std::string());
}
}  // namespace

TEST_CASE("package update: what can't be downloaded or installed changes nothing: the old version stays, an adopted app too", "[cli][app][index-apps]") {
  wipe_home();
  const fs::path data = release_apps("demoapp", 30475), lab = index_folder("lab");
  release_install(data, "demoapp", "1.0.0", 30475);  // then adopted: nothing of its archive is in the cache
  app_entry(lab, "demoapp", "1.0.0", 30475);
  REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok());
  REQUIRE(cli({"package", "doctor", "--fix"}, data, web()).ok());
  const auto unchanged = [&] {
    CHECK(fs::is_regular_file(kHome / "apps" / "demoapp" / "stamp"));  // never taken out, not even to put back
    CHECK(packages_installed()[0]["version"] == "1.0.0");
    CHECK(record("demoapp")["owner"] == "demoapp");
  };
  // a new version that needs a package that isn't here
  app_entry(lab, "demoapp", "1.1.0", 30475);
  const fs::path entry = lab / "packages" / "demoapp" / "1.1.0.toml";
  const std::string asked = slurp(entry);
  replace_in(entry, "[[addon]]", "[dependencies]\nabsent = \"^1.0.0\"\n[[addon]]");
  fs::remove_all(kWeb);  // offline: neither the new archive nor the old one can be fetched
  auto r = cli({"package", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  CHECK_FALSE(r.ok());
  CHECK_THAT(r.stderr_text, ContainsSubstring("needs package absent"));
  unchanged();
  // a new version whose archive can't be downloaded, by either command
  std::ofstream(entry) << asked;
  for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{{"package", "update", "demoapp"}, {"app", "update", "demoapp"}}) {
    r = cli(args, data, web());
    INFO(r.stdout_text << r.stderr_text);
    CHECK_FALSE(r.ok());
    CHECK_THAT(r.stderr_text, ContainsSubstring("demoapp 1.0.0 is as it was"));
    unchanged();
  }
  CHECK(cli({"package", "doctor"}, data).ok());
  // online again: it updates
  app_entry(lab, "demoapp", "1.1.0", 30475);
  r = cli({"package", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(packages_installed()[0]["version"] == "1.1.0");
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp" / "stamp"));
  wipe_home();
}

TEST_CASE("package install: a release's copy at another version gives way to the package's, all or nothing", "[cli][app][index-apps]") {
  wipe_home();
  const fs::path data = release_apps("demoapp", 30475), lab = index_folder("lab"), project = kHome / "project";
  const fs::path stamp = kHome / "apps" / "demoapp" / "stamp";
  release_install(data, "demoapp", "0.9.0", 30475);
  app_entry(lab, "demoapp", "1.0.0", 30475);
  REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok());
  const std::string session = open_project(data, "demoapp", project);

  // not while it runs
  auto r = cli({"package", "install", "demoapp"}, data, web());
  CHECK(r.exit_code == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demoapp is running"));
  CHECK(running(data, session));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());

  r = cli({"package", "install", "demoapp", "--dry-run"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  CHECK_THAT(r.stdout_text, ContainsSubstring("replaces your demoapp 0.9.0 with 1.0.0"));

  // the archive doesn't match its SHA-256, or can't be had: the old app stays as it was, and opens
  const fs::path archive = kWeb / "example.org" / "demoapp-1.0.0.tar.gz", held = kHome / "held.tar.gz";
  fs::rename(archive, held);
  std::ofstream(archive) << "other bytes";
  r = cli({"package", "install", "demoapp"}, data, web());
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("doesn't match the SHA-256"));
  fs::remove(archive);
  r = cli({"package", "install", "demoapp"}, data, web());
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("could not download"));
  CHECK(packages_installed().empty());
  CHECK(app_version("demoapp") == "0.9.0");
  CHECK(fs::is_regular_file(stamp));
  CHECK(record("demoapp")["owner"] == "loose");
  CHECK(record("demoapp")["version"] == "0.9.0");
  CHECK(running(data, open_project(data, "demoapp", project)));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());

  fs::rename(held, archive);
  r = cli({"package", "install", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_version("demoapp") == "1.0.0");
  CHECK_FALSE(fs::exists(stamp));
  CHECK(record("demoapp")["owner"] == "demoapp");
  CHECK(record("demoapp")["version"] == "1.0.0");
  CHECK(packages_installed()[0]["version"] == "1.0.0");
  CHECK(cli({"package", "doctor"}, data).ok());
  CHECK(slurp(project / "mine.txt") == "mine\n");
  // the package put it there, so it goes with the package
  REQUIRE(cli({"package", "remove", "demoapp"}, data).ok());
  CHECK_FALSE(fs::exists(kHome / "apps" / "demoapp"));
  wipe_home();
}

TEST_CASE("an app older than its package's record says: doctor finds it and puts the package's in place, as app update does", "[cli][app][index-apps]") {
  wipe_home();
  const fs::path data = release_apps("demoapp", 30475), lab = index_folder("lab"), project = kHome / "project";
  const fs::path stamp = kHome / "apps" / "demoapp" / "stamp";
  app_entry(lab, "demoapp", "1.0.0", 30475);
  REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok());
  REQUIRE(cli({"app", "install", "demoapp"}, data, web()).ok());
  // what a Paperboat that adopted a loose app at another version left: the package at 1.0.0, the release's copy on disk
  const auto left_behind = [&] {
    fs::remove_all(kHome / "apps" / "demoapp");
    fs::copy(app_release("demoapp", "0.9.0", 30475), kHome / "apps" / "demoapp", fs::copy_options::recursive);
    fs::remove(kHome / "apps" / "demoapp" / "app.toml");
    std::ofstream(stamp) << "installed from its release\n";
    std::ofstream(kHome / "apps" / "demoapp.toml") << "version = \"0.9.0\"\n";
  };
  left_behind();

  auto r = cli({"package", "doctor"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("app demoapp is 0.9.0, but its package demoapp has it at 1.0.0"));
  CHECK_THAT(r.stdout_text, ContainsSubstring("paperboat package doctor --fix puts 1.0.0 in its place"));
  CHECK_THAT(r.stdout_text, !ContainsSubstring("app.toml isn't the one"));
  CHECK(app_version("demoapp") == "0.9.0");

  // while it runs it stays as it is
  const std::string session = open_project(data, "demoapp", project);
  r = cli({"package", "doctor", "--fix"}, data, web());
  CHECK(r.exit_code == 1);
  CHECK_THAT(r.stdout_text, ContainsSubstring("demoapp is running"));
  CHECK(running(data, session));
  r = cli({"app", "update", "demoapp"}, data, web());
  CHECK(r.exit_code == 2);
  CHECK(fs::is_regular_file(stamp));
  REQUIRE(cli({"app", "stop", "demoapp"}, data).ok());

  r = cli({"package", "doctor", "--fix"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_version("demoapp") == "1.0.0");
  CHECK_FALSE(fs::exists(stamp));
  CHECK(record("demoapp")["version"] == "1.0.0");
  CHECK(cli({"package", "doctor"}, data).ok());

  left_behind();
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("demoapp 1.0.0 installed (package demoapp)"));
  CHECK(app_version("demoapp") == "1.0.0");
  CHECK_FALSE(fs::exists(stamp));
  // and when the package has a newer one by then, the update takes it
  left_behind();
  app_entry(lab, "demoapp", "1.1.0", 30475);
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_version("demoapp") == "1.1.0");
  CHECK_FALSE(fs::exists(stamp));
  CHECK(packages_installed()[0]["version"] == "1.1.0");
  CHECK(cli({"package", "doctor"}, data).ok());
  REQUIRE(cli({"app", "uninstall", "demoapp"}, data).ok());
  wipe_home();
}

TEST_CASE("an app newer than the index's: no update puts it back, and it says so", "[cli][app][index-apps]") {
  wipe_home();
  const fs::path data = release_apps("demoapp", 30475), lab = index_folder("lab");
  const fs::path stamp = kHome / "apps" / "demoapp" / "stamp";
  release_install(data, "demoapp", "1.2.0", 30475);
  app_entry(lab, "demoapp", "1.0.0", 30475);
  REQUIRE(cli({"index", "add", "lab", lab.string()}, data).ok());

  auto r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("demoapp 1.2.0 is newer than the 1.0.0 in index lab: it stays"));
  CHECK(app_version("demoapp") == "1.2.0");
  CHECK(fs::is_regular_file(stamp));
  CHECK(packages_installed().empty());
  r = cli({"package", "doctor"}, data);
  CHECK(r.ok());
  CHECK_THAT(r.stdout_text, !ContainsSubstring("installs its package in its place"));
  // installing its package by name would put it back: refused, unless asked to
  r = cli({"package", "install", "demoapp"}, data, web());
  CHECK(r.exit_code != 0);
  CHECK_THAT(r.stderr_text, ContainsSubstring("demoapp 1.0.0, and you have 1.2.0, which is newer"));
  CHECK(app_version("demoapp") == "1.2.0");
  CHECK(fs::is_regular_file(stamp));
  r = cli({"package", "install", "demoapp", "--replace"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_version("demoapp") == "1.0.0");

  // its package's, then moved past it (a nightly's app update does that): no update goes back to 1.1.0
  std::ofstream(kHome / "apps" / "demoapp.toml") << "version = \"1.2.0\"\n";
  app_entry(lab, "demoapp", "1.1.0", 30475);
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("demoapp 1.2.0 is newer than the 1.1.0 in index lab: it stays"));
  r = cli({"package", "update"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK_THAT(r.stdout_text, ContainsSubstring("app demoapp 1.2.0 is newer than the 1.1.0 of demoapp 1.1.0: it stays"));
  CHECK(app_version("demoapp") == "1.2.0");
  CHECK(packages_installed()[0]["version"] == "1.0.0");
  CHECK(cli({"package", "doctor"}, data).ok());
  // a version past it is taken
  app_entry(lab, "demoapp", "1.3.0", 30475);
  r = cli({"app", "update", "demoapp"}, data, web());
  INFO(r.stdout_text << r.stderr_text);
  REQUIRE(r.ok());
  CHECK(app_version("demoapp") == "1.3.0");
  CHECK(packages_installed()[0]["version"] == "1.3.0");
  REQUIRE(cli({"app", "uninstall", "demoapp"}, data).ok());
  wipe_home();
}

// A paperboatd that is stopping (it was idle, or an update replaced it) refuses every acquire. The client library, and
// so the paperboat command, asks the next one itself, on a new connection subscribed again as the old one was. A
// stand-in paperboatd: its first connection refuses, its second grants.
TEST_CASE("an acquire refused by a stopping paperboatd is asked again of the next one", "[cli]") {
  const fs::path sock = kHome / "run-stopping" / "control.sock";
  fs::create_directories(sock.parent_path());
  const int listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
  sockaddr_un sa{};
  sa.sun_family = AF_UNIX;
  std::strncpy(sa.sun_path, sock.c_str(), sizeof sa.sun_path - 1);
  REQUIRE(::bind(listener, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
  REQUIRE(::listen(listener, 4) == 0);
  std::vector<std::string> second;  // the ops the second connection got
  std::thread server([&] {
    for (int conn = 0; conn < 2; ++conn) {
      pollfd ready{listener, POLLIN, 0};
      if (::poll(&ready, 1, 5000) <= 0) return;  // a client that never came back: the test fails below, never hangs
      const int fd = ::accept(listener, nullptr, nullptr);
      if (fd < 0) return;
      std::string buf;
      char chunk[4096];
      for (bool done = false; !done;) {
        const ssize_t n = ::read(fd, chunk, sizeof chunk);
        if (n <= 0) break;
        buf.append(chunk, static_cast<std::size_t>(n));
        for (std::size_t nl; !done && (nl = buf.find('\n')) != std::string::npos;) {
          const json req = json::parse(buf.substr(0, nl));
          buf.erase(0, nl + 1);
          if (conn == 1) second.push_back(req["op"]);
          json reply = {{"id", req["id"]}, {"ok", true}, {"result", json::object()}};
          if (req["op"] == "acquire" && conn == 0)
            reply = {{"id", req["id"]}, {"ok", false}, {"error", "paperboatd is stopping"}, {"msg", "paperboat.msg.daemon-stopping"}};
          else if (req["op"] == "acquire") reply["result"] = {{"id", "l-1"}};
          const std::string line = reply.dump() + "\n";
          CHECK(::write(fd, line.data(), line.size()) == static_cast<ssize_t>(line.size()));
          done = req["op"] == "acquire";
        }
      }
      if (conn == 1) {  // the lease is the new connection's: held until the client lets go
        while (::read(fd, chunk, sizeof chunk) > 0) {
        }
      }
      ::close(fd);
    }
  });
  try {
    ControlClient c(sock, false);
    c.call("subscribe");
    CHECK(c.call("acquire", {{"runtime", "julia"}, {"mode", "session"}})["id"] == "l-1");
  } catch (const std::exception& e) {
    FAIL_CHECK("refused: " << e.what());
  }
  server.join();
  ::close(listener);
  CHECK(second == std::vector<std::string>{"subscribe", "acquire"});
  // what it says when it is refused for good: an idle exit as well as an update
  CHECK_THAT(said::words("paperboat.msg.daemon-stopping"), StartsWith("paperboatd is stopping (it was idle, "));
  // given up after its time, with paperboatd's words
  const int refusing = ::socket(AF_UNIX, SOCK_STREAM, 0);
  fs::remove(sock);
  REQUIRE(::bind(refusing, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
  REQUIRE(::listen(refusing, 16) == 0);
  std::atomic<bool> stop = false;
  std::thread always([&] {
    while (!stop) {
      const int fd = ::accept(refusing, nullptr, nullptr);
      if (fd < 0 || stop) break;
      char chunk[4096];
      std::string buf;
      for (ssize_t n; buf.find('\n') == std::string::npos && (n = ::read(fd, chunk, sizeof chunk)) > 0;) buf.append(chunk, static_cast<std::size_t>(n));
      if (!buf.empty()) {
        const json req = json::parse(buf.substr(0, buf.find('\n')));
        const std::string line = json{{"id", req["id"]}, {"ok", false}, {"error", "paperboatd is stopping"}, {"msg", "paperboat.msg.daemon-stopping"}}.dump() + "\n";
        CHECK(::write(fd, line.data(), line.size()) > 0);
      }
      ::close(fd);
    }
  });
  {
    ControlClient c(sock, false);
    c.retry_stopping = std::chrono::milliseconds(600);
    const auto t0 = std::chrono::steady_clock::now();
    CHECK_THROWS_WITH(c.call("acquire", {{"runtime", "julia"}, {"mode", "session"}}), "paperboatd is stopping");
    CHECK(std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(600));
  }
  stop = true;
  const int wake = ::socket(AF_UNIX, SOCK_STREAM, 0);  // accept returns: the loop sees stop
  CHECK(::connect(wake, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0);
  always.join();
  ::close(wake);
  ::close(refusing);
  fs::remove_all(kHome);
}

// ── packages-2/: a second folder an index's entries are in, which a Paperboat before 0.15.0 never reads (P9) ──

TEST_CASE("an entry of a later format is passed over: only index list and package doctor say how many (P9)", "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path data = no_apps(), lab = index_folder("lab");
  app_entry(lab, "demoapp", "1.0.0", 47270);
  for (const auto& [name, version] : {std::pair{"demoapp", "2.0.0"}, std::pair{"laterapp", "3.0.0"}}) {
    fs::create_directories(lab / "packages-2" / name / version);
    std::ofstream(lab / "packages-2" / name / version / "paperboat-package.toml") << "paperboat-package = 2\n[shape]\nof = \"another\"\n";
  }
  auto r = cli({"index", "add", "lab", lab.string()}, data);
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  CHECK(r.stderr_text.empty());
  for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{
           {"app", "list"}, {"package", "search", "app"}, {"package", "list"}, {"app", "install", "demoapp"}, {"package", "update"}, {"app", "update", "demoapp"}}) {
    r = cli(args, data, web());
    INFO(r.stdout_text << r.stderr_text);
    CHECK(r.ok());
    CHECK_THAT(r.stdout_text + r.stderr_text, !ContainsSubstring("laterapp") && !ContainsSubstring("newer Paperboat") && !ContainsSubstring("skipped"));
  }
  CHECK(app_named(json::parse(cli({"app", "list", "--json"}, data).stdout_text), "demoapp")["installed"]["version"] == "1.0.0");
  r = cli({"index", "list"}, data);
  CHECK(r.stderr_text.empty());
  CHECK_THAT(r.stdout_text, ContainsSubstring("lab: 2 packages need a newer Paperboat"));
  const json row = json::parse(cli({"index", "list", "--json"}, data).stdout_text)[0];
  CHECK(row["packages"] == 1);  // demoapp: laterapp has nothing this paperboat reads
  CHECK(row.value("newer", 0) == 2);
  r = cli({"package", "doctor"}, data);
  INFO(r.stdout_text << r.stderr_text);
  CHECK(r.ok());  // a note, not a problem
  CHECK_THAT(r.stdout_text, ContainsSubstring("index lab: 2 packages need a newer Paperboat"));
  fs::remove_all(lab / "packages-2" / "demoapp");
  CHECK_THAT(cli({"index", "list"}, data).stdout_text, ContainsSubstring("lab: 1 package needs a newer Paperboat"));
  wipe_home();
}

TEST_CASE("a signed index's packages-2/ is under its signature as packages/ is: changed, added and missing files are refused (P9)", "[cli][index]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("two-signed"), key = kHome / "keys" / "two-signed";
  const std::string pub = test_key(key);
  const auto second = [&](const std::string& name, const std::string& provides) {
    index_entry(idx, name, "1.0.0", provides);
    fs::create_directories(idx / "packages-2" / name);
    fs::rename(idx / "packages" / name / "1.0.0.toml", idx / "packages-2" / name / "1.0.0.toml");
    fs::remove(idx / "packages" / name);
  };
  const auto later = [&](const std::string& shape) {
    fs::create_directories(idx / "packages-2" / "later");
    std::ofstream(idx / "packages-2" / "later" / "2.0.0.toml") << "paperboat-package = 2\n"
                                                               << shape;
  };
  index_entry(idx, "control", "1.0.0", "\"lqr\"");
  second("optimization", "\"qp\"");
  second("estimation", "\"kalman\"");
  later("of = 1\n");
  auto s = sign(idx, key);
  INFO(s.stderr_text);
  REQUIRE(s.ok());
  for (const std::string line : {"  packages-2/optimization/1.0.0.toml\n", "  packages-2/later/2.0.0.toml\n"})
    CHECK_THAT(slurp(idx / "SHA256SUMS"), ContainsSubstring(line));
  auto r = cli({"index", "add", "two-signed", idx.string(), "--key", pub});
  INFO(r.stderr_text);
  REQUIRE(r.ok());
  r = cli({"package", "search", "--json"});
  CHECK(r.stderr_text.empty());
  CHECK(json::parse(r.stdout_text).size() == 3);
  CHECK(json::parse(cli({"index", "list", "--json"}).stdout_text)[0]["newer"] == 1);

  second("optimization", "\"qp\", \"backdoor\"");  // changed after signing
  r = cli({"package", "search", "--json"});
  CHECK(json::parse(r.stdout_text).size() == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("packages-2/optimization/1.0.0.toml doesn't match its signature"));
  second("extra", "\"x\"");  // added after signing
  r = cli({"package", "search", "--json"});
  CHECK(json::parse(r.stdout_text).size() == 2);
  CHECK_THAT(r.stderr_text, ContainsSubstring("packages-2/extra/1.0.0.toml isn't signed"));
  fs::remove(idx / "packages-2" / "estimation" / "1.0.0.toml");  // taken away
  CHECK_THAT(cli({"package", "search"}).stderr_text, ContainsSubstring("packages-2/estimation/1.0.0.toml is signed but isn't there"));
  later("of = 2\n");  // one that is passed over is checked too, and then not counted
  r = cli({"package", "search"});
  CHECK_THAT(r.stderr_text, ContainsSubstring("packages-2/later/2.0.0.toml doesn't match its signature"));
  CHECK(json::parse(cli({"index", "list", "--json"}).stdout_text)[0]["newer"] == 0);
  fs::remove(idx / "packages" / "control" / "1.0.0.toml");  // and packages/ no longer loses a file without a word
  CHECK_THAT(cli({"package", "search"}).stderr_text, ContainsSubstring("packages/control/1.0.0.toml is signed but isn't there"));
  REQUIRE(cli({"index", "remove", "two-signed"}).ok());
  fs::remove_all(kHome);
}

TEST_CASE("scripts/check_index.py: packages-2/ is checked as packages/ is; a version in both and a later format are refused (P9)",
          "[cli][index][index-apps]") {
  fs::remove_all(kHome);
  const fs::path idx = index_folder("two-checked");
  const auto git = [&](std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", idx.string(), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"});
    REQUIRE(ProcessRunner::run_sync(args, {}, {}, std::chrono::seconds(20)).ok());
  };
  app_entry(idx, "demoapp", "1.0.0", 30475);
  fs::create_directories(idx / "packages-2");
  fs::rename(idx / "packages" / "demoapp", idx / "packages-2" / "demoapp");
  auto r = check_index(idx);
  INFO(out_of(r));
  CHECK(r.ok());
  const fs::path entry = idx / "packages-2" / "demoapp" / "1.0.0.toml", beside = idx / "packages-2" / "demoapp" / "1.0.0" / "app.toml";
  const std::string text = slurp(entry), own = slurp(beside);
  std::ofstream(beside, std::ios::app) << "# not the release's\n";
  CHECK_THAT(out_of(check_index(idx)), ContainsSubstring("packages-2/demoapp/1.0.0/app.toml isn't the app.toml in its archive"));
  std::ofstream(beside) << own;

  app_entry(idx, "otherapp", "1.0.0", 30475);  // one list of apps: a home port is one app's, whichever folder it is in
  CHECK_THAT(out_of(check_index(idx)), ContainsSubstring("port 30475 is both demoapp's and otherapp's"));
  fs::remove_all(idx / "packages" / "otherapp");

  app_entry(idx, "demoapp", "1.0.0", 30475);  // the same name and version in both
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("are both demoapp 1.0.0: keep one"));
  fs::remove_all(idx / "packages" / "demoapp");

  replace_in(entry, "paperboat-package = 1", "paperboat-package = 2");
  r = check_index(idx);
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages-2/demoapp/1.0.0.toml: paperboat-package = 2, later than 1"));
  std::ofstream(entry) << text;

  git({"init", "-q", "-b", "main"});  // what is published in packages-2/ stays as it is
  git({"add", "-A"});
  git({"commit", "-q", "-m", "one"});
  std::ofstream(entry, std::ios::app) << "# changed\n";
  git({"commit", "-q", "-am", "two"});
  auto env = web();
  env.emplace_back("PAPERBOAT_DATA_DIR", data_dir());
  r = ProcessRunner::run_sync({"python3", std::string(PAPERBOAT_SOURCE_DIR) + "/scripts/check_index.py", idx.string(), "--paperboat",
                               std::string(PAPERBOAT_BIN_DIR) + "/paperboat", "--base", "HEAD~1"},
                              {}, env, std::chrono::seconds(60));
  CHECK(r.exit_code == 1);
  CHECK_THAT(out_of(r), ContainsSubstring("packages-2/demoapp/1.0.0.toml is published"));
  wipe_home();
}
