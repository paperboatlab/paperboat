#include "secrets.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <string_view>

namespace {

const std::string kStruck = "…";

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// A link in `s`: its host's part starts at `host`, what signs in ends before it (from `from`), and what follows its ? or #
// starts at `query` (`end`: it has none).
struct Url {
  std::size_t from, host, query, end;
};

std::optional<Url> next_url(std::string_view s, std::size_t pos) {
  const auto scheme = s.find("://", pos);
  if (scheme == std::string_view::npos) return std::nullopt;
  Url u{scheme + 3, scheme + 3, 0, scheme + 3};
  while (u.end < s.size() && !std::isspace(static_cast<unsigned char>(s[u.end])) && s[u.end] != '"' && s[u.end] != '<' && s[u.end] != '>') ++u.end;
  const std::string_view rest = s.substr(u.from, u.end - u.from);
  const std::string_view authority = rest.substr(0, rest.find_first_of("/?#"));
  std::size_t at = authority.rfind('@');
  // a password typed with / ? or # in it: what reads as the port is no number, so the last @ ends it
  if (at == std::string_view::npos)
    if (const auto colon = authority.find(':'); colon != std::string_view::npos && authority.front() != '[' &&
                                                !std::ranges::all_of(authority.substr(colon + 1), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
      at = rest.rfind('@');
  if (at != std::string_view::npos) u.host = u.from + at + 1;
  const auto query = s.substr(u.host, u.end - u.host).find_first_of("?#");
  u.query = query == std::string_view::npos ? u.end : u.host + query;
  return u;
}

// Who signs in and what follows ? or #, of every link.
void strike_links(std::string& s) {
  for (std::size_t pos = 0; const auto u = next_url(s, pos); pos = u->from) {
    if (u->query + 1 < u->end) s.replace(u->query + 1, u->end - u->query - 1, kStruck);
    if (u->host > u->from) s.replace(u->from, u->host - u->from - 1, kStruck);
  }
}

// The parts of a link that sign in: a text may have them without the link around them.
void parts_of(std::string_view word, std::vector<std::string>& out) {
  const auto add = [&](std::string_view part) {
    if (part.size() >= 4) out.emplace_back(part);
  };
  for (std::size_t pos = 0; const auto u = next_url(word, pos); pos = u->end) {
    if (u->host > u->from) {
      const std::string_view who = word.substr(u->from, u->host - 1 - u->from);
      add(who);
      if (const auto colon = who.find(':'); colon != std::string_view::npos) add(who.substr(colon + 1));
    }
    if (u->query >= u->end) continue;
    std::string_view tail = word.substr(u->query + 1, u->end - u->query - 1);
    while (!tail.empty()) {
      const auto n = tail.find_first_of("&#");
      const std::string_view part = tail.substr(0, n);
      add(part.substr(part.find('=') + 1));  // a value, or the whole of one without =
      tail.remove_prefix(n == std::string_view::npos ? tail.size() : n + 1);
    }
  }
}

// Keys and tokens by their form.
void strike_tokens(std::string& s) {
  struct Shape {
    std::string_view prefix;
    std::size_t more;  // characters after it, at least
  };
  static constexpr std::array<Shape, 20> shapes{{{"github_pat_", 16}, {"ghp_", 16}, {"gho_", 16}, {"ghu_", 16}, {"ghs_", 16}, {"ghr_", 16}, {"glpat-", 16}, {"sk-", 16}, {"xoxa-", 10}, {"xoxb-", 10}, {"xoxp-", 10}, {"xoxr-", 10}, {"xoxs-", 10}, {"npm_", 30}, {"pypi-", 30}, {"hf_", 30}, {"AKIA", 16}, {"ASIA", 16}, {"AIza", 30}, {"eyJ", 20}}};
  for (const auto& shape : shapes)
    for (auto at = s.find(shape.prefix); at != std::string::npos; at = s.find(shape.prefix, at + 1)) {
      if (at > 0 && std::isalnum(static_cast<unsigned char>(s[at - 1]))) continue;  // inside another word
      auto end = at + shape.prefix.size();
      while (end < s.size() && (word_char(s[end]) || s[end] == '-' || (s[end] == '.' && shape.prefix == "eyJ"))) ++end;
      if (end - at - shape.prefix.size() >= shape.more) s.replace(at, end - at, kStruck);
    }
}

std::string lower_of(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// The value after a word that names a secret: `password: x`, `TOKEN=x`, `"secret": "x"`, `Authorization: Bearer x`.
void strike_values(std::string& s) {
  static constexpr std::array<std::string_view, 12> names{"password", "passwd", "passphrase", "token", "secret", "api_key",
                                                          "apikey", "api-key", "access_key", "authorization", "credential", "bearer"};
  std::string low = lower_of(s);
  for (const auto name : names) {
    for (auto at = low.find(name); at != std::string::npos; at = low.find(name, at + 1)) {
      std::size_t i = at + name.size();
      const auto skip = [&](std::string_view these) {
        while (i < s.size() && these.find(s[i]) != std::string_view::npos) ++i;
      };
      while (i < s.size() && word_char(s[i])) ++i;  // tokens, SECRET_KEY
      if (name == "bearer") {
        if (i >= s.size() || s[i] != ' ') continue;
      } else {
        skip("\"' ");
        if (i >= s.size() || (s[i] != '=' && s[i] != ':')) continue;
        ++i;
      }
      skip("\"' ");
      for (const std::string_view scheme : {"bearer ", "basic ", "token "})
        if (low.compare(i, scheme.size(), scheme) == 0) i += scheme.size();
      std::size_t end = i;
      while (end < s.size() && std::string_view(" \t\"',;&)}]").find(s[end]) == std::string_view::npos) ++end;
      if (end - i < 4 || s.compare(i, end - i, kStruck) == 0) continue;
      s.replace(i, end - i, kStruck);
      low = lower_of(s);
    }
  }
}

}  // namespace

Secrets::Secrets(const std::vector<std::string>& typed) {
  for (const auto& word : typed) parts_of(word, parts_);
  std::ranges::sort(parts_, [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
}

void Secrets::strike(std::string& text) const {
  for (const auto& part : parts_)
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + kStruck.size())) text.replace(at, part.size(), kStruck);
  strike_links(text);
  strike_tokens(text);
  strike_values(text);
}

void Secrets::strike(nlohmann::json& value) const {
  if (value.is_string()) {
    std::string text = value.get<std::string>();
    strike(text);
    value = std::move(text);
  } else if (value.is_structured()) {
    for (auto& part : value) strike(part);
  }
}
