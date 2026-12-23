// What a writer leaves out of a container (container.md 5.6): what looks like a key, token or password. Scanned by
// hand: a log line is as long as a program makes it, and std::regex recurses over it.
#include <algorithm>
#include <cctype>

#include "internal.hpp"

namespace paperboat::pbr {

namespace {

constexpr std::string_view kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

bool alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }
bool token_char(char c) { return alnum(c) || c == '_' || c == '-'; }

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

// Replaces [from, to) and returns where the replacement ends.
std::size_t cut(std::string& text, std::size_t from, std::size_t to) {
  text.replace(from, to - from, kRemoved);
  return from + kRemoved.size();
}

// The end of the -----END …----- line at or after `from`; npos when there is none.
std::size_t end_of_key(const std::string& text, std::size_t from) {
  const std::size_t end = text.find("-----END ", from);
  if (end == std::string::npos) return end;
  const std::size_t dashes = text.find("-----", end + 9);
  return dashes == std::string::npos ? text.size() : dashes + 5;
}

// A line of a private key's body, or of its headers.
bool key_line(const std::string& line) {
  const std::size_t first = line.find_first_not_of(" \t\r"), last = line.find_last_not_of(" \t\r");
  if (first == std::string::npos) return false;
  const std::string_view body = std::string_view(line).substr(first, last - first + 1);
  if (body.starts_with("Proc-Type:") || body.starts_with("DEK-Info:")) return true;
  return body.find_first_not_of(kBase64) == std::string_view::npos && (body.size() >= 16 || body.ends_with('='));
}

// Private key blocks. `open` says one has begun and not ended, over the lines of a log.
int remove_key_blocks(std::string& text, bool& open) {
  std::size_t from = 0;
  if (open) {
    const std::size_t end = end_of_key(text, 0);
    if (end == std::string::npos) {
      if (key_line(text)) text = kRemoved;
      return 0;
    }
    open = false;
    from = cut(text, 0, end);
  }
  int n = 0;
  for (std::size_t at = text.find("-----BEGIN ", from); at != std::string::npos; at = text.find("-----BEGIN ", from)) {
    const std::size_t dashes = text.find("-----", at + 11);
    if (dashes == std::string::npos ||
        std::string_view(text).substr(at, dashes - at).find("PRIVATE KEY") == std::string_view::npos) {
      from = at + 11;
      continue;
    }
    const std::size_t end = end_of_key(text, dashes + 5);
    open = end == std::string::npos;
    from = cut(text, at, open ? text.size() : end);
    ++n;
  }
  return n;
}

// A token by the prefix its maker gives it, at least `least` characters after it; `plain`: letters and digits only,
// so that a long name (hf_..._..., npm_config_...) is not one.
struct Prefix {
  std::string_view prefix;
  std::size_t least;
  bool plain = false;
};
constexpr Prefix kPrefixes[] = {
    {"ghp_", 20, true},
    {"gho_", 20, true},
    {"ghu_", 20, true},
    {"ghs_", 20, true},
    {"ghr_", 20, true},
    {"github_pat_", 22},
    {"glpat-", 20},
    {"sk-", 20},
    {"sk_live_", 16, true},
    {"rk_live_", 16, true},
    {"xoxb-", 10},
    {"xoxp-", 10},
    {"xoxa-", 10},
    {"xoxr-", 10},
    {"xoxs-", 10},
    {"AKIA", 16},
    {"ASIA", 16},
    {"AIza", 35},
    {"hf_", 30, true},
    {"npm_", 36, true},
    {"pypi-AgE", 40},
    {"eyJ", 30},  // a JSON web token
};

int remove_tokens(std::string& text) {
  int n = 0;
  for (const auto& [prefix, least, plain] : kPrefixes) {
    for (std::size_t at = text.find(prefix); at != std::string::npos; at = text.find(prefix, at + 1)) {
      if (at > 0 && alnum(text[at - 1])) continue;
      const bool jwt = prefix == "eyJ";  // three parts with a dot between
      std::size_t end = at + prefix.size(), dots = 0;
      while (end < text.size() && ((plain ? alnum(text[end]) : token_char(text[end])) || (jwt && text[end] == '.')))
        dots += text[end++] == '.';
      const std::string_view rest = std::string_view(text).substr(at + prefix.size(), end - at - prefix.size());
      if (rest.size() < least || (jwt && dots != 2)) continue;
      // AWS's ids are capitals and digits; "sk-" also begins words and CSS classes, a key has both a capital and a digit
      if ((prefix == "AKIA" || prefix == "ASIA") &&
          !std::all_of(rest.begin(), rest.end(), [](char c) { return alnum(c) && !(c >= 'a' && c <= 'z'); }))
        continue;
      if (prefix == "sk-" && (rest.find_first_of("0123456789") == std::string_view::npos ||
                              std::none_of(rest.begin(), rest.end(), [](char c) { return c >= 'A' && c <= 'Z'; })))
        continue;
      cut(text, at, end);
      ++n;
    }
  }
  return n;
}

// The names whose value is a secret. A password of any length; the others from 8 characters, as "token=3" is a count.
constexpr std::string_view kNames[] = {"password", "passwd", "secret", "token", "api_key", "apikey"};
std::size_t least_of(std::string_view name) { return name == "password" || name == "passwd" ? 1 : 8; }

// name=value, quoted or not (PGPASSWORD=…, client_secret="…").
int remove_assigned(std::string& text) {
  int n = 0;
  std::string low = lower(text);
  for (const std::string_view name : kNames) {
    for (std::size_t at = low.find(name); at != std::string::npos; at = low.find(name, at + 1)) {
      std::size_t i = at + name.size();
      const auto spaces = [&] {
        while (i < text.size() && text[i] == ' ') ++i;
      };
      spaces();
      if (i >= text.size() || text[i] != '=' || text.compare(i, 2, "==") == 0) continue;
      ++i;
      spaces();
      const char quote = i < text.size() && (text[i] == '"' || text[i] == '\'') ? text[i++] : '\0';
      const std::size_t end = std::min(quote ? text.find(quote, i) : text.find_first_of(" \t\r\n&;,)]}<>\"'", i), text.size());
      if (end - i < least_of(name) || text.compare(i, kRemoved.size(), kRemoved) == 0) continue;
      cut(text, i, end);
      low = lower(text);
      ++n;
    }
  }
  return n;
}

// The password of a URL (scheme://user:password@host).
int remove_url_passwords(std::string& text) {
  int n = 0;
  for (std::size_t at = text.find("://"); at != std::string::npos; at = text.find("://", at + 3)) {
    const std::size_t end = std::min(text.find_first_of("/ \t\r\n\"'", at + 3), text.size());
    const std::size_t host = text.rfind('@', end);
    if (host == std::string::npos || host < at + 3) continue;
    const std::size_t colon = text.find(':', at + 3);
    if (colon >= host || colon + 1 == host || text.compare(colon + 1, kRemoved.size(), kRemoved) == 0) continue;
    cut(text, colon + 1, host);
    ++n;
  }
  return n;
}

// An HTTP bearer's token.
int remove_bearers(std::string& text) {
  int n = 0;
  std::string low = lower(text);
  for (std::size_t at = low.find("bearer "); at != std::string::npos; at = low.find("bearer ", at + 1)) {
    const std::size_t from = at + 7;
    std::size_t end = from;
    while (end < text.size() && (token_char(text[end]) || std::string_view(".=+/~").find(text[end]) != std::string_view::npos))
      ++end;
    if (end - from < 16) continue;
    cut(text, from, end);
    low = lower(text);
    ++n;
  }
  return n;
}

}  // namespace

int remove_secrets(std::string& text, bool& open) {
  int n = remove_key_blocks(text, open);
  n += remove_url_passwords(text);
  n += remove_bearers(text);
  n += remove_tokens(text);
  n += remove_assigned(text);
  return n;
}

int remove_secrets(std::string& value, const std::string& name) {
  const std::string said = lower(name);
  if (std::any_of(std::begin(kNames), std::end(kNames), [&](std::string_view n) { return said.ends_with(n); })) {
    if (value.empty() || value == kRemoved) return 0;
    value = kRemoved;
    return 1;
  }
  bool open = false;
  return remove_secrets(value, open);
}

bool holds_key(std::string_view text) {
  std::string copy(text);
  bool open = false;
  return remove_key_blocks(copy, open) > 0 || remove_tokens(copy) > 0;
}

}  // namespace paperboat::pbr
