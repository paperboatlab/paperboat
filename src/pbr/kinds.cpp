// The kinds this library knows: the kinds registry's files (docs/pbr/kinds/<kind>.toml), embedded when it is built.
// What a reader counts as unknown stays in code, one function per kind the library reads.
#include <algorithm>
#include <cstdlib>

#include "internal.hpp"

namespace paperboat::pbr {

namespace {

std::vector<std::string> strings(const Value& file, std::string_view key) {
  std::vector<std::string> out;
  const Value* v = file.find(key);
  if (!v) return out;
  if (!v->is_array()) throw Error("a kind's " + std::string(key) + " is not an array");
  for (const auto& x : v->items()) {
    if (!x.is_string()) throw Error("a kind's " + std::string(key) + " holds a value that is not a string");
    out.push_back(x.as_string());
  }
  return out;
}

KeyPath key_path(const std::string& dotted) {
  KeyPath path;
  std::size_t from = 0;
  for (;;) {
    const auto dot = dotted.find('.', from);
    path.push_back(dotted.substr(from, dot - from));
    if (dot == std::string::npos) return path;
    from = dot + 1;
  }
}

// What a reader of each kind counts as unknown, by the kind's name.
std::function<std::vector<std::string>(const Container&)> unknown_of(const std::string& kind) {
  if (kind == "results") return results_unknown;
  return {};
}

}  // namespace

Kind parse_kind(std::string_view toml) {
  const Value file = parse_manifest(toml);
  Kind k;
  const Value* name = file.find("kind");
  if (!name || !name->is_string() || name->as_string().empty()) throw Error("a kind's file has no kind");
  k.name = name->as_string();
  const std::string version = file.string_or("kind_version");
  const auto dot = version.find('.');
  auto digits = [](std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
  };
  if (dot == std::string::npos || !digits(std::string_view(version).substr(0, dot)) ||
      !digits(std::string_view(version).substr(dot + 1)))
    throw Error("kind " + k.name + ": kind_version is \"" + version + "\", not \"major.minor\"");
  k.major = std::atoi(version.substr(0, dot).c_str());
  k.minor = std::atoi(version.substr(dot + 1).c_str());
  for (auto& r : strings(file, "roles")) k.roles.insert(std::move(r));
  for (auto& r : strings(file, "primary_roles")) k.primary_roles.insert(std::move(r));
  for (auto& r : strings(file, "data_roles")) k.data_roles.insert(std::move(r));
  for (auto& r : strings(file, "extra_roles")) k.extra_roles.insert(std::move(r));
  for (auto& i : strings(file, "inline")) k.inline_keys.insert(std::move(i));
  if (const Value* layout = file.find("layout")) {
    if (!layout->is_table()) throw Error("kind " + k.name + ": layout is not a table");
    for (const auto& section : layout->keys()) {
      KeyPath path = key_path(section);
      if (path.front() != k.name) throw Error("kind " + k.name + ": layout names " + section + ", outside its section");
      k.keys[std::move(path)] = strings(*layout, section);
    }
  }
  k.unknown = unknown_of(k.name);
  return k;
}

const Kind* find_kind(std::string_view name) {
  static const std::map<std::string, Kind, std::less<>> kinds = [] {
    std::map<std::string, Kind, std::less<>> out;
    for (std::size_t i = 0; i < kKindFileCount; ++i) {
      Kind k = parse_kind(kKindFiles[i].toml);
      if (k.name != kKindFiles[i].name)
        throw Error("docs/pbr/kinds/" + std::string(kKindFiles[i].name) + ".toml holds kind " + k.name);
      out.emplace(k.name, std::move(k));
    }
    return out;
  }();
  const auto it = kinds.find(name);
  return it == kinds.end() ? nullptr : &it->second;
}

const Kind& results_kind() {
  static const Kind& kind = []() -> const Kind& {
    const Kind* k = find_kind("results");
    if (!k) throw Error("the kinds registry has no results kind");
    return *k;
  }();
  return kind;
}

}  // namespace paperboat::pbr
