#include "paperboat/package.hpp"

#include "paperboat/manifest.hpp"
#include "paperboat/version.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

namespace paperboat {

namespace {

namespace fs = std::filesystem;

struct Reader {
  fs::path source;

  [[noreturn]] void fail(const std::string& key, const std::string& what) const {
    throw PackageError(source.string() + ": " + key + ": " + what);
  }

  // Every key of `t` must be one of `known`: where bytes come from is read whole or not at all.
  void only(const toml::table& t, const std::string& at, std::initializer_list<std::string_view> known) const {
    for (const auto& [k, v] : t)
      if (std::ranges::find(known, k.str()) == known.end()) fail(at + std::string(k.str()), "unknown (a typo, or a newer format?)");
  }

  // The keys of `t` that aren't `known`, into `unknown`; one that decides something is an error here too (decides()).
  void note(const toml::table& t, const std::string& at, std::initializer_list<std::string_view> known, std::vector<std::string>& unknown) const {
    for (const auto& [k, v] : t) {
      if (std::ranges::find(known, k.str()) != known.end()) continue;
      if (decides(k.str())) fail(at + std::string(k.str()), "unknown (a typo, or a newer format?)");
      unknown.push_back(at + std::string(k.str()));
    }
  }

  std::string str(const toml::table& t, const std::string& at, const std::string& key, bool required) const {
    const auto* node = t.get(key);
    if (!node) {
      if (required) fail(at + key, "missing");
      return "";
    }
    if (!node->is_string()) fail(at + key, "must be a string");
    return std::string(*node->value<std::string>());
  }

  std::vector<std::string> strings(const toml::table& t, const std::string& at, const std::string& key, bool one_allowed = false) const {
    std::vector<std::string> out;
    const auto* node = t.get(key);
    if (!node) return out;
    if (one_allowed && node->is_string()) return {std::string(*node->value<std::string>())};
    const auto* arr = node->as_array();
    if (!arr) fail(at + key, "must be a list of strings");
    for (const auto& v : *arr) {
      if (!v.is_string()) fail(at + key, "must be a list of strings");
      out.emplace_back(*v.value<std::string>());
    }
    return out;
  }

  void match(const std::string& value, const std::regex& re, const std::string& key, const std::string& what) const {
    if (!std::regex_match(value, re)) fail(key, "'" + value + "' isn't " + what);
  }
};

const std::regex kPackageName(R"([a-z0-9][a-z0-9-]{0,63})");
const std::regex kAddonName(R"([A-Za-z0-9][A-Za-z0-9._-]{0,127})");  // kinds and add-on names: never anything a shell reads
const std::regex kEntitlement(R"([a-z0-9][a-z0-9-]*/[a-z0-9][a-z0-9-]*)");
const std::regex kCommit(R"([0-9a-f]{40})");
const std::regex kSha256(R"([0-9a-f]{64})");
const std::regex kArtifact(R"(sha256:[0-9a-f]{64})");
// A repository a published package may name: never a local path (file://, a bare path) or a transport helper (ext::),
// and never a host, user or path that starts with "-", which ssh or git could read as an option.
// A URL's user, host and port are spelled out (a host is letters, digits, . and -; a port is digits), so nothing after
// an @ or a : can be an option.
const std::regex kRemote(
    R"((https|git|ssh)://([A-Za-z0-9][A-Za-z0-9._~%-]*@)?[A-Za-z0-9][A-Za-z0-9.-]*(:[0-9]+)?(/[^\s]*)?)"
    R"(|[A-Za-z0-9][A-Za-z0-9._-]*@[A-Za-z0-9][A-Za-z0-9.-]*:[^\s-][^\s]*)");
// A version pinned in a foreign registry, in its own scheme (PyPI 2024.2, 1.0rc1, 1!2.0; 4.0.0+maint.om): a digit, and
// nothing a range or a word like "latest" is made of.
const std::regex kForeignPin(R"([A-Za-z0-9][A-Za-z0-9._+!-]*)");
const std::regex kHttps(R"(https://\S+)");
// The machines a url or store source may name (pb#415, the PM 2026-12-15); aarch64 is read as arm64, never written.
const std::vector<std::string> kPlatforms = {"linux-x86_64", "linux-arm64", "darwin-arm64", "darwin-x86_64", "any"};

std::vector<std::string> read_platforms(const Reader& r, const toml::table& t, const std::string& at) {
  std::vector<std::string> out = r.strings(t, at, "platforms");
  if (t.contains("platforms") && out.empty()) r.fail(at + "platforms", "empty: name the machines it is built for, or [\"any\"]");
  for (auto& p : out) {
    if (p.ends_with("-aarch64")) p = p.substr(0, p.size() - 7) + "arm64";
    if (std::ranges::find(kPlatforms, p) == kPlatforms.end())
      r.fail(at + "platforms", "'" + p + "' isn't a platform: linux-x86_64, linux-arm64, darwin-arm64, darwin-x86_64 or any");
    if (std::ranges::count(out, p) > 1) r.fail(at + "platforms", "'" + p + "' is listed twice");
  }
  if (out.size() > 1 && std::ranges::find(out, "any") != out.end()) r.fail(at + "platforms", "any stands alone: it is every machine");
  return out;
}

AddonSource read_source(const Reader& r, const toml::table& t, const std::string& at) {
  static const std::vector<std::string> kForms = {"git", "url", "path", "registry", "store"};
  AddonSource s;
  for (const auto& form : kForms)
    if (t.contains(form)) {
      if (!s.type.empty()) r.fail(at.substr(0, at.size() - 1), "only one of git, url, path, registry or store");
      s.type = form;
    }
  if (s.type.empty()) r.fail(at.substr(0, at.size() - 1), "needs one of git, url, path, registry or store");
  const auto inside = [&](const std::string& key, const std::string& v, const std::string& what) {
    const fs::path p(v);
    if (v.empty() || p.is_absolute() || v.starts_with('~') || v.find('\\') != std::string::npos ||
        std::ranges::any_of(p, [](const fs::path& part) { return part == ".." || part == "."; }))
      r.fail(at + key, "'" + v + "' must be relative and inside the " + what);
  };
  if (s.type == "git") {
    r.only(t, at, {"git", "tag", "commit", "subdir"});
    s.git = r.str(t, at, "git", true), s.tag = r.str(t, at, "tag", false), s.commit = r.str(t, at, "commit", true);
    s.subdir = r.str(t, at, "subdir", false);
    if (t.contains("subdir")) inside("subdir", s.subdir, "repository");
    r.match(s.git, kRemote, at + "git", "a repository URL");
    r.match(s.commit, kCommit, at + "commit", "a full commit (40 hex): a tag or branch can move");
  } else if (s.type == "url") {
    r.only(t, at, {"url", "sha256", "subdir", "platforms"});
    s.url = r.str(t, at, "url", true), s.sha256 = r.str(t, at, "sha256", true);
    s.platforms = read_platforms(r, t, at);
    s.subdir = r.str(t, at, "subdir", false);
    if (t.contains("subdir")) inside("subdir", s.subdir, "archive");
    r.match(s.url, kHttps, at + "url", "an https URL");
    r.match(s.sha256, kSha256, at + "sha256", "a SHA-256 (64 hex)");
  } else if (s.type == "path") {
    r.only(t, at, {"path"});
    s.path = r.str(t, at, "path", true);
    const fs::path p(s.path);
    if (s.path.empty() || p.is_absolute() || s.path.starts_with('~') ||
        std::ranges::any_of(p, [](const fs::path& part) { return part == ".."; }))
      r.fail(at + "path", "'" + s.path + "' must be relative and inside the package");
  } else if (s.type == "registry") {
    r.only(t, at, {"registry", "version"});
    s.registry = r.str(t, at, "registry", true), s.version = r.str(t, at, "version", true);
    if (s.registry.empty()) r.fail(at + "registry", "empty");
    if (!std::regex_match(s.version, kForeignPin) || s.version.find_first_of("0123456789") == std::string::npos)
      r.fail(at + "version", "'" + s.version + "' isn't one version in the registry's own scheme: a registry source is pinned too");
  } else {
    r.only(t, at, {"store", "artifact", "platforms"});
    s.store = r.str(t, at, "store", true), s.artifact = r.str(t, at, "artifact", true);
    s.platforms = read_platforms(r, t, at);
    r.match(s.store, kHttps, at + "store", "an https URL");
    r.match(s.artifact, kArtifact, at + "artifact", "sha256:<64 hex>");
  }
  return s;
}

}  // namespace

PackageManifest parse_package(std::string_view text, const fs::path& source) {
  const Reader r{source};
  toml::table t;
  try {
    t = toml::parse(text, source.string());
  } catch (const toml::parse_error& e) {
    const auto& at = e.source().begin;
    throw PackageError(source.string() + ": line " + std::to_string(at.line) + ", column " + std::to_string(at.column) + ": " +
                       std::string(e.description()));
  }
  PackageManifest p;
  r.note(t, "", {"paperboat-package", "package", "dependencies", "addon"}, p.unknown);
  const auto* format = t.get("paperboat-package");
  if (!format) r.fail("paperboat-package", "missing (the format version: paperboat-package = 1)");
  if (!format->is_integer()) r.fail("paperboat-package", "must be a number");
  const int64_t f = *format->value<int64_t>();
  if (f < 1 || f > kPackageFormat) r.fail("paperboat-package", "format " + std::to_string(f) + " isn't known to this paperboat: update it");
  p.format = static_cast<int>(f);

  const auto* pkg_node = t.get("package");
  if (!pkg_node) r.fail("package", "missing");
  const auto* pkg = pkg_node->as_table();
  if (!pkg) r.fail("package", "must be a table ([package])");
  const std::string at = "package.";
  r.note(*pkg, at, {"name", "version", "label", "description", "alias", "license", "publisher", "repo", "paperboat", "icon", "entitlement", "editions"}, p.unknown);
  p.name = r.str(*pkg, at, "name", true), p.version = r.str(*pkg, at, "version", true);
  r.match(p.name, kPackageName, at + "name", "a package name (a-z, 0-9 and -)");
  if (!valid_version(p.version)) r.fail(at + "version", "'" + p.version + "' isn't a version (1.2.3, 1.2.3-beta.1)");
  p.label = r.str(*pkg, at, "label", false), p.description = r.str(*pkg, at, "description", false);
  p.alias = aliases(r.strings(*pkg, at, "alias"), at + "alias", p.odd);
  p.license = r.str(*pkg, at, "license", false), p.publisher = r.str(*pkg, at, "publisher", false);
  p.repo = r.str(*pkg, at, "repo", false), p.paperboat = r.str(*pkg, at, "paperboat", false);
  if (!valid_range(p.paperboat)) r.fail(at + "paperboat", "'" + p.paperboat + "' isn't a version range (docs/develop/package-versions.md)");
  p.icon = r.str(*pkg, at, "icon", false);  // RFC §4 (amended 2026-12-06): shown as an image, never run
  if (!p.icon.empty()) {
    const std::filesystem::path icon(p.icon);
    const auto ext = icon.extension().string();
    if (icon.is_absolute() || p.icon.find("://") != std::string::npos || std::ranges::any_of(icon, [](const auto& part) { return part == ".."; }) ||
        (ext != ".svg" && ext != ".png"))
      r.fail(at + "icon", "'" + p.icon + "' must be a .svg or .png file inside the package");
  }
  p.entitlement = r.strings(*pkg, at, "entitlement", true);
  for (const auto& e : p.entitlement) r.match(e, kEntitlement, at + "entitlement", "publisher/product");
  p.editions = r.strings(*pkg, at, "editions");
  for (const auto& e : p.editions) {
    r.match(e, kPackageName, at + "editions", "an edition name");
    if (std::ranges::count(p.editions, e) > 1) r.fail(at + "editions", "'" + e + "' is listed twice");
  }

  if (const auto* node = t.get("dependencies")) {
    const auto* deps = node->as_table();
    if (!deps) r.fail("dependencies", "must be a table of package = range");
    for (const auto& [k, v] : *deps) {
      const std::string name(k.str()), key = "dependencies." + name;
      r.match(name, kPackageName, key, "a package name");
      if (name == p.name) r.fail(key, "a package can't depend on itself");
      if (!v.is_string()) r.fail(key, "must be a range string (\"^1.2.0\")");
      const std::string range(*v.value<std::string>());
      if (!valid_range(range)) r.fail(key, "'" + range + "' isn't a version range");
      p.dependencies[name] = range;
    }
  }

  if (const auto* node = t.get("addon")) {
    const auto* arr = node->as_array();
    if (!arr) r.fail("addon", "must be a list of [[addon]] tables");
    std::set<std::pair<std::string, std::string>> seen;
    for (std::size_t i = 0; i < arr->size(); ++i) {
      const std::string a = "addon[" + std::to_string(i) + "].";
      const auto* at_i = arr->get(i)->as_table();
      if (!at_i) r.fail(a.substr(0, a.size() - 1), "must be a table");
      r.note(*at_i, a, {"kind", "name", "source", "provides", "blocks", "host", "optional", "edition", "description", "alias", "app", "plugin"}, p.unknown);
      Addon x;
      x.kind = r.str(*at_i, a, "kind", true), x.name = r.str(*at_i, a, "name", true);
      r.match(x.kind, kAddonName, a + "kind", "a kind (letters, digits, . _ -)");
      r.match(x.name, kAddonName, a + "name", "a name (letters, digits, . _ -)");
      if (!seen.emplace(x.kind, x.name).second) r.fail(a.substr(0, a.size() - 1), x.kind + " " + x.name + " is listed twice");
      const auto* src = at_i->get("source");
      if (!src) r.fail(a + "source", "missing (where its bytes come from, pinned)");
      if (const auto* list = src->as_array()) {  // one build per machine (pb#415): url or store sources, each naming its platforms
        if (list->empty()) r.fail(a + "source", "an empty list: one source per build, each with its platforms");
        for (std::size_t k = 0; k < list->size(); ++k) {
          const std::string sat = a + "source[" + std::to_string(k) + "]";
          if (!list->get(k)->is_table()) r.fail(sat, "must be a table ({ url = …, sha256 = …, platforms = […] })");
          AddonSource s = read_source(r, *list->get(k)->as_table(), sat + ".");
          if (s.type != "url" && s.type != "store") r.fail(sat, "a list of sources holds builds: url or store sources, each with its platforms");
          if (s.platforms.empty()) r.fail(sat + ".platforms", "missing: in a list, each source names the machines it is built for");
          for (const auto& plat : s.platforms)
            for (const auto& before : x.sources)
              if (serves(before, plat) || plat == "any") r.fail(sat + ".platforms", "'" + plat + "' is served by an earlier source already");
          x.sources.push_back(std::move(s));
        }
      } else if (const auto* one = src->as_table()) {
        x.sources.push_back(read_source(r, *one, a + "source."));
      } else {
        r.fail(a + "source", "must be a table ({ git = …, commit = … }), or a list of builds");
      }
      {
        const std::string here = host_platform();
        const auto it = std::ranges::find_if(x.sources, [&](const AddonSource& s) { return serves(s, here); });
        x.built_here = it != x.sources.end();
        x.source = x.built_here ? *it : x.sources.front();
      }
      x.provides = r.strings(*at_i, a, "provides");
      if (const auto* listed = at_i->get("blocks")) {
        const auto* blocks = listed->as_array();
        if (!blocks) r.fail(a + "blocks", "must be a list of [[addon.blocks]] tables");
        for (std::size_t k = 0; k < blocks->size(); ++k) {
          const std::string block = a + "blocks[" + std::to_string(k) + "]", bat = block + ".";
          const auto* said = blocks->get(k)->as_table();
          if (!said) r.fail(block, "must be a table");
          r.note(*said, bat, {"type", "label", "description", "alias"}, p.unknown);
          BlockWords w;
          w.type = r.str(*said, bat, "type", true);
          w.label = sentence(r.str(*said, bat, "label", false), bat + "label", p.odd);
          w.description = sentence(r.str(*said, bat, "description", false), bat + "description", p.odd);
          w.alias = aliases(r.strings(*said, bat, "alias"), bat + "alias", p.odd);
          if (std::ranges::find(x.provides, w.type) == x.provides.end()) p.odd.push_back(bat + "type: '" + w.type + "' isn't in this add-on's provides: it doesn't count");
          else if (std::ranges::find(x.blocks, w.type, &BlockWords::type) != x.blocks.end()) p.odd.push_back(bat + "type: '" + w.type + "' has its words already: it doesn't count");
          else x.blocks.push_back(std::move(w));
        }
      }
      x.host = r.str(*at_i, a, "host", false);
      if (!valid_range(x.host)) r.fail(a + "host", "'" + x.host + "' isn't a version range");
      if (const auto* o = at_i->get("optional")) {
        if (!o->is_boolean()) r.fail(a + "optional", "must be true or false");
        x.optional = *o->value<bool>();
      }
      x.edition = r.str(*at_i, a, "edition", false);
      x.description = r.str(*at_i, a, "description", false);
      if (x.description.size() > 500 || x.description.find_first_of("\n\r") != std::string::npos) r.fail(a + "description", "one line of at most 500 characters");
      x.alias = aliases(r.strings(*at_i, a, "alias"), a + "alias", p.odd);
      if (const auto* pl = at_i->get("plugin")) {
        if (!pl->is_table()) r.fail(a + "plugin", "must be a table ({ url = …, sha256 = … })");
        const std::string pat = a + "plugin.";
        r.only(*pl->as_table(), pat, {"url", "sha256"});
        x.plugin.url = r.str(*pl->as_table(), pat, "url", true), x.plugin.sha256 = r.str(*pl->as_table(), pat, "sha256", true);
        r.match(x.plugin.url, kHttps, pat + "url", "an https URL");
        r.match(x.plugin.sha256, kSha256, pat + "sha256", "a SHA-256 (64 hex)");
      }
      x.app = r.str(*at_i, a, "app", false);
      if (!x.app.empty()) r.match(x.app, kAddonName, a + "app", "an app's name (letters, digits, . _ -)");
      if (!x.edition.empty() && std::ranges::find(p.editions, x.edition) == p.editions.end())
        r.fail(a + "edition", "'" + x.edition + "' isn't one of package.editions");
      if ((x.source.type == "store" || !x.edition.empty()) && !p.paid())
        r.fail(a.substr(0, a.size() - 1), "a gated app package (a store source or an edition) needs package.entitlement");
      p.addons.push_back(std::move(x));
    }
  }
  return p;
}

std::vector<std::string> platforms_of(const AddonSource& s) {
  if (!s.platforms.empty()) return s.platforms;
  if (s.type == "url") return {"linux-x86_64"};  // an archive from before platforms: Linux x86_64's builds (pb#415)
  return {"any"};
}

bool serves(const AddonSource& s, const std::string& platform) {
  const auto ps = platforms_of(s);
  return std::ranges::find(ps, "any") != ps.end() || std::ranges::find(ps, platform) != ps.end();
}

std::string host_platform() {
  if (const char* t = std::getenv("PAPERBOAT_TEST_PLATFORM"); t && *t) return t;
#if defined(__APPLE__)
  const std::string os = "darwin";
#elif defined(_WIN32)
  const std::string os = "windows";
#else
  const std::string os = "linux";
#endif
#if defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
  return os + "-arm64";
#elif defined(__x86_64__) || defined(_M_X64)
  return os + "-x86_64";
#else
  return os + "-other";
#endif
}

bool valid_git_url(std::string_view url) { return std::regex_match(url.begin(), url.end(), kRemote); }

bool valid_addon_name(std::string_view name) { return std::regex_match(name.begin(), name.end(), kAddonName); }

PackageManifest load_package(const fs::path& file) {
  std::ifstream in(file);
  if (!in) throw PackageError(file.string() + ": cannot read");
  std::stringstream ss;
  ss << in.rdbuf();
  return parse_package(ss.str(), file);
}

nlohmann::json to_json(const PackageManifest& p) {
  nlohmann::json addons = nlohmann::json::array();
  const auto source_json = [](const AddonSource& s) {
    nlohmann::json src = {{"type", s.type}};
    const auto put = [&](const char* key, const std::string& v) {
      if (!v.empty()) src[key] = v;
    };
    put("git", s.git), put("tag", s.tag), put("commit", s.commit), put("url", s.url), put("sha256", s.sha256), put("path", s.path), put("subdir", s.subdir);
    put("registry", s.registry), put("version", s.version), put("store", s.store), put("artifact", s.artifact);
    if (!s.platforms.empty()) src["platforms"] = s.platforms;
    return src;
  };
  for (const auto& a : p.addons) {
    addons.push_back({{"kind", a.kind}, {"name", a.name}, {"source", source_json(a.source)}, {"provides", a.provides}, {"host", a.host}, {"optional", a.optional}, {"edition", a.edition}, {"description", a.description}, {"alias", a.alias}, {"app", a.app}});
    if (a.sources.size() > 1) {  // every build, and whether one is this machine's (pb#415)
      addons.back()["sources"] = nlohmann::json::array();
      for (const auto& s : a.sources) addons.back()["sources"].push_back(source_json(s));
    }
    if (!a.built_here) addons.back()["built_here"] = false;
    for (const auto& w : a.blocks) addons.back()["blocks"].push_back({{"type", w.type}, {"label", w.label}, {"description", w.description}, {"alias", w.alias}});
    if (!a.plugin.url.empty()) addons.back()["plugin"] = {{"url", a.plugin.url}, {"sha256", a.plugin.sha256}};
  }
  return {{"format", p.format}, {"name", p.name}, {"version", p.version}, {"label", p.label}, {"description", p.description}, {"alias", p.alias}, {"license", p.license}, {"publisher", p.publisher}, {"repo", p.repo}, {"paperboat", p.paperboat}, {"icon", p.icon}, {"dependencies", p.dependencies}, {"paid", p.paid()}, {"entitlement", p.entitlement}, {"editions", p.editions}, {"addons", addons}};
}

}  // namespace paperboat
