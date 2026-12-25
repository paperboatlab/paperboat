#include "paperboat/manifest.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
#include <regex>
#include <sstream>

namespace paperboat {

namespace {

const std::vector<std::string> kModes = {"station", "session", "exec"};
const std::vector<std::string> kMounts = {"project", "deps", "shared_deps", "user", "source", "work", "ipc", "lib"};

[[noreturn]] void fail(const fs::path& source, const std::string& key, const std::string& what) {
  throw ManifestError(source.string() + ": " + key + ": " + what);
}

std::string str(const toml::table& t, const std::string& key, const fs::path& src, bool required, std::string fallback = "") {
  const auto* node = t.get(key);
  if (!node) {
    if (required) fail(src, key, "missing");
    return fallback;
  }
  if (!node->is_string()) fail(src, key, "must be a string");
  return std::string(*node->value<std::string>());
}

std::vector<std::string> strings(const toml::node* node, const fs::path& src, const std::string& key) {
  std::vector<std::string> out;
  if (!node) return out;
  const auto* arr = node->as_array();
  if (!arr) fail(src, key, "must be an array of strings");
  for (const auto& v : *arr) {
    if (!v.is_string()) fail(src, key, "must be an array of strings");
    out.emplace_back(*v.value<std::string>());
  }
  return out;
}

std::map<std::string, std::vector<std::string>> entries(const toml::table* t, const fs::path& src, const std::string& key) {
  std::map<std::string, std::vector<std::string>> out;
  if (!t) return out;
  for (const auto& [k, v] : *t) {
    const std::string mode(k.str());
    if (std::ranges::find(kModes, mode) == kModes.end()) fail(src, key + "." + mode, "unknown mode (station, session, exec)");
    out[mode] = strings(&v, src, key + "." + mode);
  }
  return out;
}

// One letter more, less or other, or two swapped: `a` and `b` aren't the same.
bool a_slip(std::string_view a, std::string_view b) {
  if (a.size() > b.size()) std::swap(a, b);
  const auto i = static_cast<std::size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
  if (b.size() == a.size() + 1) return a.substr(i) == b.substr(i + 1);
  if (b.size() != a.size() || i == a.size()) return false;
  return a.substr(i + 1) == b.substr(i + 1) ||
         (i + 1 < a.size() && a[i] == b[i + 1] && a[i + 1] == b[i] && a.substr(i + 2) == b.substr(i + 2));
}

std::chrono::seconds duration(const std::string& text, const fs::path& src, const std::string& key) {
  static const std::regex re(R"(^\s*(\d+)\s*(ms|s|m|h)?\s*$)");
  std::smatch m;
  if (!std::regex_match(text, m, re)) fail(src, key, "a duration like \"30s\" or \"2m\"");
  const long long n = std::stoll(m[1]);
  const std::string unit = m[2].matched ? m[2].str() : "s";
  if (unit == "ms") return std::chrono::seconds(std::max<long long>(1, n / 1000));
  if (unit == "m") return std::chrono::seconds(n * 60);
  if (unit == "h") return std::chrono::seconds(n * 3600);
  return std::chrono::seconds(n);
}

std::vector<long long> numbers(std::string_view v) {
  std::vector<long long> out;
  std::size_t i = 0;
  while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) {
    long long n = 0;
    while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) n = n * 10 + (v[i++] - '0');
    out.push_back(n);
    if (i < v.size() && v[i] == '.') ++i;
    else break;
  }
  return out;
}

// How many characters `s` has; none when one of them isn't text: a control character, or a mark that turns the
// direction or shows nothing (U+200B, 200E, 200F, 2028 to 202E, 2066 to 2069), which would show another text than it is.
std::optional<std::size_t> characters(std::string_view s) {
  std::size_t n = 0;
  const auto at = [&](std::size_t i) { return i < s.size() ? static_cast<unsigned char>(s[i]) : 0u; };
  for (std::size_t i = 0; i < s.size(); ++i) {
    const unsigned c = at(i), b = at(i + 1), d = at(i + 2);
    if (c < 0x20 || c == 0x7f || (c == 0xc2 && b < 0xa0)) return std::nullopt;
    if (c == 0xe2 && b == 0x80 && (d == 0x8b || d == 0x8e || d == 0x8f || (d >= 0xa8 && d <= 0xae))) return std::nullopt;
    if (c == 0xe2 && b == 0x81 && d >= 0xa6 && d <= 0xa9) return std::nullopt;
    n += (c & 0xc0) != 0x80;
  }
  return n;
}

}  // namespace

std::string sentence(const std::string& said, const std::string& key, std::vector<std::string>& odd) {
  const auto n = characters(said);
  if (!n) return odd.push_back(key + ": not shown: it holds a line break or another character that isn't text"), "";
  if (*n <= kSentenceLength) return said;
  odd.push_back(key + ": " + std::to_string(*n) + " characters, and " + std::to_string(kSentenceLength) + " are shown: one short sentence");
  std::size_t end = 0;  // the first byte of the character that goes
  for (std::size_t seen = 0; end < said.size(); ++end)
    if ((static_cast<unsigned char>(said[end]) & 0xc0) != 0x80 && seen++ == kSentenceLength - 1) break;
  return said.substr(0, end) + "…";
}

std::vector<std::string> aliases(const std::vector<std::string>& said, const std::string& key, std::vector<std::string>& odd) {
  std::vector<std::string> out;
  for (const auto& w : said) {
    const auto n = characters(w);
    if (!n || w.find_first_not_of(' ') == std::string::npos) odd.push_back(key + ": a word is empty or isn't text: it doesn't count");
    else if (*n > kAliasLength) odd.push_back(key + ": '" + w + "' is longer than " + std::to_string(kAliasLength) + " characters: it doesn't count");
    else if (out.size() == kAliases) odd.push_back(key + ": '" + w + "' is past the first " + std::to_string(kAliases) + ": it doesn't count");
    else out.push_back(w);
  }
  return out;
}

bool decides(std::string_view key) {
  static const std::vector<std::string_view> deciding = {
      // what runs, and as whom
      "run", "exec", "command", "commands", "script", "scripts", "shell", "launch", "entry", "image", "native", "plugin", "precompile",
      "enabled", "sandbox", "isolation", "privileged", "root", "user",
      // what it reaches
      "permission", "permissions", "allow", "deny", "access", "network", "internet", "host", "hosts", "port", "mounts", "folders", "volumes",
      "devices", "filesystem", "capability", "capabilities", "limits", "env", "secret", "secrets",
      // who signed it, and what it must be
      "signature", "signatures", "signed", "signer", "signing", "issuer", "trust", "trusted", "digest", "sha256", "checksum",
      // where it comes from and what it needs
      "repo", "source", "paperboat", "needs", "requires", "dependencies", "edition", "editions", "entitlement"};
  const auto one = [](std::string_view word) {
    return std::ranges::any_of(deciding, [&](std::string_view w) { return word == w || (w.size() >= 5 && a_slip(word, w)); });
  };
  std::string whole, word;  // `allow-network`, `allow_network` and `allowNetwork` are words; `net-work` is one too
  for (const char c : key) {
    const auto u = static_cast<unsigned char>(c);
    if (!std::isalnum(u) || std::isupper(u)) {
      if (one(word)) return true;
      word.clear();
    }
    if (std::isalnum(u)) word += static_cast<char>(std::tolower(u)), whole += static_cast<char>(std::tolower(u));
  }
  return one(word) || one(whole);
}

std::string Manifest::image() const {
  if (image_digest.empty()) return image_ref;
  // ref@digest: the tag is dropped, the digest decides (a registry ignores a tag beside a digest anyway)
  std::string repo = image_ref;
  const auto slash = repo.rfind('/');
  const auto colon = repo.rfind(':');
  if (colon != std::string::npos && (slash == std::string::npos || colon > slash)) repo.erase(colon);
  return repo + "@" + image_digest;
}

bool Manifest::has_mode(std::string_view mode) const { return std::ranges::find(modes, mode) != modes.end(); }

Manifest parse_manifest(std::string_view text, const fs::path& source) {
  toml::table t;
  try {
    t = toml::parse(text, source.string());
  } catch (const toml::parse_error& e) {
    std::ostringstream msg;
    msg << e.description() << " (line " << e.source().begin.line << ")";
    fail(source, "toml", msg.str());
  }
  Manifest m;
  m.source = source;
  const auto known = [&](const toml::table* in, const std::string& at, std::initializer_list<std::string_view> keys) {
    if (!in) return;
    for (const auto& [k, v] : *in) {
      if (std::ranges::find(keys, k.str()) != keys.end()) continue;
      if (decides(k.str())) fail(source, at + std::string(k.str()), "unknown key");
      m.unknown.push_back(at + std::string(k.str()));
    }
  };
  known(&t, "", {"name", "label", "description", "alias", "version", "protocol", "enabled", "modes", "image", "entry", "mounts", "env", "limits", "capabilities", "native", "packages", "healthcheck", "deps", "toolkits", "cancel", "precompile"});
  known(t["image"].as_table(), "image.", {"ref", "digest", "arch", "signer", "issuer", "cannot"});
  known(t["limits"].as_table(), "limits.", {"memory", "cpus", "pids"});
  known(t["capabilities"].as_table(), "capabilities.", {"transports", "granularities"});
  known(t["native"].as_table(), "native.", {"requires", "entry", "host_env", "cannot"});
  known(t["healthcheck"].as_table(), "healthcheck.", {"hello_timeout"});
  m.name = str(t, "name", source, true);
  static const std::regex name_re("^[a-z][a-z0-9-]*$");
  if (!std::regex_match(m.name, name_re)) fail(source, "name", "lowercase letters, digits and '-', starting with a letter");
  m.label = str(t, "label", source, false, m.name);
  m.description = sentence(str(t, "description", source, false), "description", m.odd);
  m.alias = aliases(strings(t.get("alias"), source, "alias"), "alias", m.odd);
  m.version = str(t, "version", source, true);
  if (numbers(m.version).empty()) fail(source, "version", "must start with a number (\"1.11.6\")");
  m.protocol = str(t, "protocol", source, true);
  if (const auto* e = t.get("enabled")) {
    if (!e->is_boolean()) fail(source, "enabled", "true or false");
    m.enabled = e->value_or(true);
  }
  m.modes = strings(t.get("modes"), source, "modes");
  if (m.modes.empty()) fail(source, "modes", "at least one of station, session, exec");
  for (const auto& mode : m.modes)
    if (std::ranges::find(kModes, mode) == kModes.end()) fail(source, "modes", "unknown mode \"" + mode + "\"");

  if (const auto* image = t["image"].as_table()) {
    m.image_ref = str(*image, "ref", source, true);
    m.image_digest = str(*image, "digest", source, false);
    static const std::regex digest_re("^sha256:[0-9a-f]{64}$");
    if (!m.image_digest.empty() && !std::regex_match(m.image_digest, digest_re))
      fail(source, "image.digest", "must be sha256:<64 lowercase hex>");
    m.arch = strings(image->get("arch"), source, "image.arch");
    m.image_signer = str(*image, "signer", source, false);
    m.image_issuer = str(*image, "issuer", source, false, m.image_issuer);
    if (!m.image_signer.empty() && m.image_digest.empty()) fail(source, "image.signer", "a signed image must be pinned (image.digest)");
    if (const auto* cannot = image->get("cannot")) {
      const auto* c = cannot->as_table();
      if (!c) fail(source, "image.cannot", "a table: rootless_docker = \"what to say there\"");
      for (const auto& [k, v] : *c)
        if (k.str() != "rootless_docker") fail(source, "image.cannot." + std::string(k.str()), "unknown key (rootless_docker)");
      m.cannot_rootless_docker = str(*c, "rootless_docker", source, true);
    }
  }

  m.entry = entries(t["entry"].as_table(), source, "entry");
  for (const auto& mode : m.modes)
    if (mode != "exec" && !m.image_ref.empty() && !m.entry.contains(mode))
      fail(source, "entry." + mode, "missing: the command for mode " + mode);

  m.mounts = {{"project", "/work/project"}, {"deps", "/work/deps"}, {"shared_deps", "/work/shared-deps"}, {"user", "/work/user"}, {"source", "/work/source"}, {"work", "/work/out"}, {"ipc", "/run/pb"}, {"lib", "/opt/pb"}};
  if (const auto* mounts = t["mounts"].as_table())
    for (const auto& [k, v] : *mounts) {
      const std::string key(k.str());
      if (key == "only") {  // the host folders a lease gets, and no other (the build image's, pb#300)
        if (!v.is_array()) fail(source, "mounts.only", "a list of mounts ([\"project\", \"work\"])");
        for (const auto& e : *v.as_array()) {
          const auto name = e.value<std::string>();
          if (!name || std::ranges::find(kMounts, *name) == kMounts.end())
            fail(source, "mounts.only", "unknown mount (project, deps, shared_deps, user, source, work, ipc, lib)");
          m.mounts_only.push_back(*name);
        }
        continue;
      }
      if (std::ranges::find(kMounts, key) == kMounts.end()) fail(source, "mounts." + key, "unknown mount (project, deps, shared_deps, user, source, work, ipc, lib)");
      if (!v.is_string() || !v.value<std::string>()->starts_with("/")) fail(source, "mounts." + key, "an absolute path");
      m.mounts[key] = *v.value<std::string>();
    }

  if (!m.mounts_only.empty())
    for (const auto& mode : m.modes)
      if (mode != "exec" && !m.mounts_allow("ipc")) fail(source, "mounts.only", "a " + mode + " talks to the daemon through ipc: list it");

  if (const auto* env = t["env"].as_table())
    for (const auto& [k, v] : *env) {
      if (!v.is_string()) fail(source, "env." + std::string(k.str()), "must be a string");
      m.env.emplace_back(std::string(k.str()), *v.value<std::string>());
    }

  if (const auto* cancel = t["cancel"].as_table()) {
    for (const auto& [k, v] : *cancel)
      if (k.str() != "keep") fail(source, "cancel." + std::string(k.str()), "unknown key (keep)");
    m.cancel_keep = strings(cancel->get("keep"), source, "cancel.keep");
  }
  if (const auto* deps = t["deps"].as_table()) {
    for (const auto& [k, v] : *deps)
      if (k.str() != "shared" && k.str() != "per_system") fail(source, "deps." + std::string(k.str()), "unknown key (shared, per_system)");
    if ((*deps)["shared"] && !(*deps)["shared"].is_boolean()) fail(source, "deps.shared", "must be true or false");
    m.deps_shared = (*deps)["shared"].value_or(false);
    m.deps_per_system = strings(deps->get("per_system"), source, "deps.per_system");
    for (const auto& name : m.deps_per_system)
      if (name.empty() || name.find_first_of("/\\:,") != std::string::npos || name == "." || name == "..")
        fail(source, "deps.per_system", "\"" + name + "\" is not a folder name directly in the volume");
  }
  if (const auto* pre = t.get("precompile")) {
    if (!pre->is_table()) fail(source, "precompile", "a table: run = [the command that builds the image]");
    for (const auto& [k, v] : *pre->as_table())
      if (k.str() != "run") fail(source, "precompile." + std::string(k.str()), "unknown key (run)");
    m.precompile = strings(pre->as_table()->get("run"), source, "precompile.run");
    if (m.precompile.empty()) fail(source, "precompile.run", "missing");
    if (!m.has_mode("exec")) fail(source, "precompile", "runs as an exec lease: modes must have exec");
    if (!m.mounts_allow("deps") || !m.mounts_allow("lib")) fail(source, "mounts.only", "precompile builds the library's image in the package volume: list deps and lib");
  }
  if (const auto* limits = t["limits"].as_table()) {
    m.limits.memory = str(*limits, "memory", source, false);
    if (const auto c = (*limits)["cpus"].value<double>()) m.limits.cpus = *c;
    if (const auto p = (*limits)["pids"].value<int64_t>()) m.limits.pids = static_cast<int>(*p);
  }
  if (const auto* caps = t["capabilities"].as_table()) {
    m.transports = strings(caps->get("transports"), source, "capabilities.transports");
    m.granularities = strings(caps->get("granularities"), source, "capabilities.granularities");
  }
  if (const auto* native = t["native"].as_table()) {
    m.native_requires = str(*native, "requires", source, true);
    m.native_entry = entries((*native)["entry"].as_table(), source, "native.entry");
    m.native_host_env = strings(native->get("host_env"), source, "native.host_env");
    if (const auto* cannot = native->get("cannot")) {
      if (!cannot->is_table()) fail(source, "native.cannot", "a table: <system> = \"what to say there\"");
      for (const auto& [k, v] : *cannot->as_table()) {
        const std::string sys(k.str());
        if (sys != "macos" && sys != "linux" && sys != "windows") fail(source, "native.cannot", "\"" + sys + "\" is not a system (macos, linux, windows)");
        if (!v.is_string() || v.as_string()->get().empty()) fail(source, "native.cannot." + sys, "what to say there, as a string");
        m.native_cannot[sys] = v.as_string()->get();
      }
    }
    for (const auto& k : m.native_host_env)  // only [env]'s own: another name is a typo, doing nothing
      if (std::ranges::none_of(m.env, [&](const auto& e) { return e.first == k; }))
        fail(source, "native.host_env", "\"" + k + "\" is not a variable of [env]");
  }
  if (m.image_ref.empty() && m.native_requires.empty()) fail(source, "image", "a runtime needs an [image] or a [native] recipe");
  if (const auto* kits = t.get("toolkits")) {
    if (!kits->is_table()) fail(source, "toolkits", "a table: <name> = { version, sources, needs }");
    static const std::regex kit_re("^[a-z][a-z0-9_]*$"), hash_re("^[0-9a-f]{64}$");
    for (const auto& [k, v] : *kits->as_table()) {
      const std::string key = "toolkits." + std::string(k.str());
      if (!std::regex_match(std::string(k.str()), kit_re)) fail(source, key, "a toolkit's name: lowercase letters, digits and '_'");
      const auto* kit = v.as_table();
      if (!kit) fail(source, key, "a table: { version, sources, needs }");
      for (const auto& [f, _] : *kit)
        if (f.str() != "version" && f.str() != "sources" && f.str() != "needs") fail(source, key + "." + std::string(f.str()), "unknown key (version, sources, needs)");
      Manifest::Toolkit tk{.version = str(*kit, "version", source, true), .sources = str(*kit, "sources", source, true), .needs = strings(kit->get("needs"), source, key + ".needs")};
      if (!std::regex_match(tk.sources, hash_re)) fail(source, key + ".sources", "the sha256 of its sources: 64 lowercase hex");
      m.toolkits.emplace(std::string(k.str()), std::move(tk));
    }
    for (const auto& [name, tk] : m.toolkits)
      for (const auto& need : tk.needs)
        if (!m.toolkits.contains(need)) fail(source, "toolkits." + name + ".needs", "\"" + need + "\" is not a toolkit it carries");
  }
  if (const auto* p = t["packages"].as_table()) {
    static const std::vector<std::string> parts = {"start", "list", "add", "add_version", "add_url", "add_url_rev", "remove", "remove_version",
                                                   "restore_version", "user_restore_version",
                                                   "add_path", "user_start", "user_list", "user_add", "user_add_version", "user_add_url", "user_add_url_rev", "user_add_path",
                                                   "user_remove", "user_remove_version", "user_check", "user_check_end", "user_change", "user_change_end"};
    Packages pk;
    for (const auto& [k, v] : *p) {
      const std::string key(k.str()), at = "packages." + key;
      if (std::ranges::find(parts, key) != parts.end()) pk.scripts[key] = str(*p, key, source, true);
      else if (key == "kind") pk.kind = str(*p, key, source, true);
      else if (key == "registry") pk.registry = str(*p, key, source, true);
      else if (key == "source") pk.source = str(*p, key, source, true);
      else if (key == "search") pk.search = str(*p, key, source, true);
      else if (key == "note") pk.note = str(*p, key, source, true);
      else if (key == "folder") {
        pk.folder = str(*p, key, source, true);
        if (pk.folder.starts_with('/') || pk.folder.find("{name}") == std::string::npos || pk.folder.find("{version}") == std::string::npos)
          fail(source, at, "a path under HOME with {name} and {version}");
      }
      else if (key == "run") pk.run = strings(&v, source, at);
      else if (key == "make") {
        pk.make = strings(&v, source, at);
        for (const auto& e : pk.make)
          if (e.size() < 2 || e[0] != '.') fail(source, at, "file name endings: \".jl\"");
      } else if (key == "writes_project") {
        if (!v.is_boolean()) fail(source, at, "true or false");
        pk.writes_project = v.value_or(false);
      } else if (key == "shelf") {
        const auto* arr = v.as_array();
        if (!arr) fail(source, at, "an array of {name, note}");
        for (const auto& item : *arr) {
          const auto* i = item.as_table();
          if (!i) fail(source, at, "an array of {name, note}");
          pk.shelf.emplace_back(str(*i, "name", source, true), str(*i, "note", source, false));
        }
      } else fail(source, at, "unknown key");
    }
    if (pk.run.empty()) fail(source, "packages.run", "missing");
    for (const char* k : {"add", "remove", "list"})
      if (!pk.scripts.contains(k)) fail(source, std::string("packages.") + k, "missing");
    if (!pk.make.empty() && !pk.scripts.contains("add_path") && !pk.scripts.contains("user_add_path"))
      fail(source, "packages.add_path", "missing: what make takes, add_path installs");
    for (const auto& [k, v] : pk.scripts)
      if (k.starts_with("user_") && !pk.user()) fail(source, "packages.user_start", "missing: " + k + " is for the user scope, which starts with it");
    for (const std::string k : {"user_check", "user_change"})  // one opens what the other closes
      if (const std::string end = k + "_end"; pk.scripts.contains(k) != pk.scripts.contains(end))
        fail(source, "packages." + (pk.scripts.contains(k) ? end : k), "missing: " + k + " and " + end + " go together (the start and the end)");
    m.packages = std::move(pk);
  }
  if (const auto* hc = t["healthcheck"].as_table())
    m.hello_timeout = duration(str(*hc, "hello_timeout", source, false, "30s"), source, "healthcheck.hello_timeout");
  return m;
}

Manifest load_manifest(const fs::path& file) {
  std::ifstream in(file);
  if (!in) throw ManifestError(file.string() + ": cannot read");
  std::stringstream ss;
  ss << in.rdbuf();
  return parse_manifest(ss.str(), file);
}

nlohmann::json to_json(const Manifest& m) {
  return {{"id", m.id()},
          {"name", m.name},
          {"label", m.label},
          {"description", m.description},
          {"alias", m.alias},
          {"version", m.version},
          {"protocol", m.protocol},
          {"modes", m.modes},
          {"image", {{"ref", m.image_ref}, {"digest", m.image_digest}, {"arch", m.arch}, {"run", m.image()}, {"signer", m.image_signer}}},
          {"pinned", m.pinned()},
          {"native", {{"requires", m.native_requires}, {"cannot", m.native_cannot}, {"modes", [&] {
                                                                                       std::vector<std::string> modes;
                                                                                       for (const auto& [k, v] : m.native_entry) modes.push_back(k);
                                                                                       return modes;
                                                                                     }()}}},
          {"limits", {{"memory", m.limits.memory}, {"cpus", m.limits.cpus}, {"pids", m.limits.pids}}},
          {"transports", m.transports},
          {"granularities", m.granularities},
          // what a client shows of [packages] (the scripts are the CLI's)
          {"packages", m.packages ? nlohmann::json{{"registry", m.packages->registry}, {"source", m.packages->source}, {"search", !m.packages->search.empty()}, {"note", m.packages->note}, {"shelf", [&] {
                                                                                                                                                                                               nlohmann::json shelf = nlohmann::json::array();
                                                                                                                                                                                               for (const auto& [n, note] : m.packages->shelf) shelf.push_back({{"name", n}, {"note", note}});
                                                                                                                                                                                               return shelf;
                                                                                                                                                                                             }()},
                                                   {"kind", m.packages->kind}}
                                  : nullptr},
          {"source", m.source.string()}};
}

namespace {
// A repository URL and its revision go into a runtime's script as they are ({name}, {version} of add_url and
// add_url_rev: Julia's Pkg.add(url="…", rev="…")). Only letters, digits and . _ ~ % + / - : @ reach it: never a quote,
// backslash, $, parenthesis, space or ;, which could end the string and run code or replace the pinned commit.
const std::regex kScriptUrl(
    R"((https|git|ssh)://([A-Za-z0-9._~%-]+@)?[A-Za-z0-9][A-Za-z0-9.-]*(:[0-9]+)?(/[A-Za-z0-9._~%+/-]*)?)"
    R"(|[A-Za-z0-9][A-Za-z0-9._-]*@[A-Za-z0-9][A-Za-z0-9.-]*:[A-Za-z0-9._~%+][A-Za-z0-9._~%+/-]*)"
    R"(|file:///[A-Za-z0-9._~%+][A-Za-z0-9._~%+/-]*)");  // a local repository, by its absolute path
const std::regex kScriptRev(R"([A-Za-z0-9._+][A-Za-z0-9._+/-]{0,127})");

void check_script_url(const std::string& url, const std::string& rev) {
  if (!std::regex_match(url, kScriptUrl)) throw std::runtime_error("not a repository URL a runtime installs from: " + url);
  if (!rev.empty() && !std::regex_match(rev, kScriptRev)) throw std::runtime_error("not a commit or tag a runtime installs at: " + rev);
}
}  // namespace

std::pair<std::vector<std::string>, nlohmann::json> package_command(const Packages& pk, const std::string& op, const std::string& name,
                                                                    const std::string& version, bool url, bool user, bool path) {
  nlohmann::json policy = nlohmann::json::object();
  if (op == "add" || op == "restore") policy["network"] = true;
  if (op != "list" && pk.writes_project && !user) policy["writable_project"] = true;
  const auto has = [&](const std::string& k) { return pk.scripts.contains(k) || (user && pk.scripts.contains("user_" + k)); };
  const auto part_of = [&](const std::string& k) { return user && pk.scripts.contains("user_" + k) ? pk.scripts.at("user_" + k) : pk.scripts.at(k); };
  std::string script = has("start") ? part_of("start") : "";
  // a change for every folder is made between these two, where the runtime has them: on a copy, swapped in at the end.
  // "mend" is the two alone, for what a change that was killed has left (`package doctor --fix`)
  const bool on_copy = user && op != "list" && pk.scripts.contains("user_change");
  if (on_copy) script += pk.scripts.at("user_change");
  if (op != "list" && op != "mend") {
    if (path && (op != "add" || !has("add_path"))) throw std::runtime_error("this runtime doesn't install from a folder (no [packages] add_path)");
    // a URL at a commit (a package's git source, pb#260): add_url_rev, where the runtime has it
    if (url && !version.empty() && !has("add_url_rev")) throw std::runtime_error("this runtime doesn't install a repository at a commit (no [packages] add_url_rev)");
    if (url && !path) check_script_url(name, version);
    const std::string part = path                                       ? "add_path"
                             : url                                      ? (version.empty() ? "add_url" : "add_url_rev")
                             : version.empty() || !has(op + "_version") ? op
                                                                        : op + "_version";
    script += expand({part_of(part)}, {{"name", name}, {"version", version}})[0];
  }
  if (on_copy) script += pk.scripts.at("user_change_end");
  script += part_of("list");
  return {expand(pk.run, {{"script", script}}), policy};
}

std::optional<std::pair<std::vector<std::string>, nlohmann::json>> check_command(const Packages& pk, const std::vector<PackageAdd>& adds) {
  if (!pk.user() || !pk.scripts.contains("user_check")) return std::nullopt;
  const auto part_of = [&](const std::string& k) -> const std::string* {
    if (pk.scripts.contains("user_" + k)) return &pk.scripts.at("user_" + k);
    return pk.scripts.contains(k) ? &pk.scripts.at(k) : nullptr;
  };
  std::string script = pk.scripts.at("user_start") + pk.scripts.at("user_check");
  for (const auto& a : adds) {
    if (a.url) check_script_url(a.name, a.version);
    const std::string* part = a.url                                          ? part_of(a.version.empty() ? "add_url" : "add_url_rev")
                              : !a.version.empty() && part_of("add_version") ? part_of("add_version")
                                                                             : part_of("add");
    if (!part) part = part_of("add");
    script += expand({*part}, {{"name", a.name}, {"version", a.version}})[0];
  }
  if (pk.scripts.contains("user_check_end")) script += pk.scripts.at("user_check_end");
  return std::pair{expand(pk.run, {{"script", script}}), nlohmann::json{{"network", true}}};
}

int compare_versions(std::string_view a, std::string_view b) {
  const auto x = numbers(a), y = numbers(b);
  for (std::size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
    const long long p = i < x.size() ? x[i] : -1, q = i < y.size() ? y[i] : -1;
    if (p != q) return p < q ? -1 : 1;
  }
  // the same numbers: what follows the - (semver's prerelease) orders them; none comes after any
  const auto pre = [](std::string_view v) { const auto at = v.find('-'); return at == v.npos ? std::string_view{} : v.substr(at + 1); };
  std::string_view p = pre(a), q = pre(b);
  if (p.empty() || q.empty()) return p.empty() == q.empty() ? 0 : p.empty() ? 1
                                                                            : -1;
  // a nightly of main is above every other pre-release of its version (beta, rc), below the release itself: dev follows main
  const auto nightly = [](std::string_view s) { return s.substr(0, s.find('.')) == "nightly"; };
  if (nightly(p) != nightly(q)) return nightly(p) ? 1 : -1;
  // dot-separated: numbers numerically, before words; words as text; fewer parts first
  const auto num = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }); };
  while (!p.empty() || !q.empty()) {
    if (p.empty() || q.empty()) return p.empty() ? -1 : 1;
    const auto i = p.find('.'), j = q.find('.');
    const std::string_view s = p.substr(0, i), t = q.substr(0, j);
    p = i == p.npos ? std::string_view{} : p.substr(i + 1);
    q = j == q.npos ? std::string_view{} : q.substr(j + 1);
    if (num(s) && num(t)) {
      if (s.size() != t.size()) return s.size() < t.size() ? -1 : 1;  // no leading zeros: longer is larger
      if (s != t) return s < t ? -1 : 1;
    } else if (num(s) != num(t)) {
      return num(s) ? -1 : 1;
    } else if (s != t) {
      return s < t ? -1 : 1;
    }
  }
  return 0;
}

bool version_matches(std::string_view want, std::string_view have) {
  if (want.empty()) return true;
  const auto w = numbers(want), h = numbers(have);
  if (w.size() > h.size()) return false;
  return std::equal(w.begin(), w.end(), h.begin());
}

std::vector<std::string> expand(const std::vector<std::string>& argv, const std::map<std::string, std::string>& vars) {
  std::vector<std::string> out;
  out.reserve(argv.size());
  for (std::string a : argv) {
    for (const auto& [k, v] : vars) {
      const std::string key = "{" + k + "}";
      for (std::size_t at = a.find(key); at != std::string::npos; at = a.find(key, at + v.size())) a.replace(at, key.size(), v);
    }
    out.push_back(std::move(a));
  }
  return out;
}

}  // namespace paperboat
