// What a writer leaves out of a container (container.md 5.6): what looks like a key, token or password. Scanned by
// hand: a log line is as long as a program makes it, and std::regex recurses over it. Each rule goes over a text once,
// however much of it there is to take out: a part is as large as an app makes it.
#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "internal.hpp"

namespace paperboat::pbr {

using json = nlohmann::json;

namespace {

constexpr std::string_view kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
constexpr std::size_t kJsonDepth = 200;  // a JSON text nested deeper is gone through as any other text
constexpr int kJsonInJson = 8;           // and so is one in a string of one in a string … so many times

bool alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }
bool token_char(char c) { return alnum(c) || c == '_' || c == '-'; }

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

// A text with some of it replaced, the pieces given in their order.
class Cuts {
 public:
  explicit Cuts(std::string& text) : text_(text) {}
  void add(std::size_t from, std::size_t to, std::string_view with = kRemoved) {
    out_.append(text_, done_, from - done_).append(with);
    done_ = to;
    ++n_;
  }
  int done() {  // into the text; how many there were
    if (n_) text_ = std::move(out_.append(text_, done_));
    return n_;
  }

 private:
  std::string& text_;
  std::string out_ = {};
  std::size_t done_ = 0;
  int n_ = 0;
};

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
  Cuts cuts(text);
  std::size_t from = 0;
  int n = 0;  // the end of one that began before is none
  if (open) {
    const std::size_t end = end_of_key(text, 0);
    if (end == std::string::npos) {
      if (key_line(text)) text = kRemoved;
      return 0;
    }
    open = false;
    cuts.add(0, end);
    from = end;
  }
  for (std::size_t at = text.find("-----BEGIN ", from); at != std::string::npos; at = text.find("-----BEGIN ", from)) {
    const std::size_t dashes = text.find("-----", at + 11);
    if (dashes == std::string::npos ||
        std::string_view(text).substr(at, dashes - at).find("PRIVATE KEY") == std::string_view::npos) {
      from = at + 11;
      continue;
    }
    from = end_of_key(text, dashes + 5);
    open = from == std::string::npos;
    if (open) from = text.size();
    cuts.add(at, from);
    ++n;
  }
  cuts.done();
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
    Cuts cuts(text);
    const bool jwt = prefix == "eyJ";  // three parts with a dot between
    std::size_t from = 0, end = 0, dots = 0;  // the characters after the last prefix: a later one among them ends there too
    for (std::size_t at = text.find(prefix), next = 0; at != std::string::npos; at = text.find(prefix, next)) {
      next = at + 1;
      if (at > 0 && alnum(text[at - 1])) continue;
      const std::size_t start = at + prefix.size();
      if (start < end) {
        for (; from < start; ++from) dots -= text[from] == '.';
      } else {
        for (from = end = start, dots = 0;
             end < text.size() && ((plain ? alnum(text[end]) : token_char(text[end])) || (jwt && text[end] == '.')); ++end)
          dots += text[end] == '.';
      }
      const std::string_view rest = std::string_view(text).substr(start, end - start);
      if (rest.size() < least || (jwt && dots != 2)) continue;
      // AWS's ids are capitals and digits; "sk-" also begins words and CSS classes, a key has both a capital and a digit
      if ((prefix == "AKIA" || prefix == "ASIA") &&
          !std::all_of(rest.begin(), rest.end(), [](char c) { return alnum(c) && !(c >= 'a' && c <= 'z'); }))
        continue;
      next = end;
      if (prefix == "sk-" && (rest.find_first_of("0123456789") == std::string_view::npos ||
                              std::none_of(rest.begin(), rest.end(), [](char c) { return c >= 'A' && c <= 'Z'; })))
        continue;
      cuts.add(at, end);
    }
    n += cuts.done();
  }
  return n;
}

// The names whose value is a secret. A password of any length; the others from 8 characters, as "token=3" is a count.
constexpr std::string_view kNames[] = {"password", "passwd", "secret", "token", "api_key", "apikey"};
std::size_t least_of(std::string_view name) { return name == "password" || name == "passwd" ? 1 : 8; }

// name=value, quoted or not (PGPASSWORD=…, client_secret="…"): where the value of the name that ends at `i` is.
struct Assigned {
  std::size_t from = 0, to = 0;
  char quote = '\0';  // the one before it
};
std::optional<Assigned> assigned(const std::string& text, std::size_t i, std::size_t least) {
  const auto spaces = [&] {
    while (i < text.size() && text[i] == ' ') ++i;
  };
  spaces();
  if (i >= text.size() || text[i] != '=' || text.compare(i, 2, "==") == 0) return std::nullopt;
  ++i;
  spaces();
  const char quote = i < text.size() && (text[i] == '"' || text[i] == '\'') ? text[i++] : '\0';
  const std::size_t end = std::min(quote ? text.find(quote, i) : text.find_first_of(" \t\r\n&;,)]}<>\"'", i), text.size());
  if (end - i < least || text.compare(i, kRemoved.size(), kRemoved) == 0) return std::nullopt;
  return Assigned{i, end, quote};
}

int remove_assigned(std::string& text) {
  int n = 0;
  for (const std::string_view name : kNames) {
    const std::string low = lower(text);
    Cuts cuts(text);
    for (std::size_t at = low.find(name); at != std::string::npos; at = low.find(name, at)) {
      at += name.size();
      if (const auto value = assigned(text, at, least_of(name))) {
        cuts.add(value->from, value->to);
        at = value->to;
      }
    }
    n += cuts.done();
  }
  return n;
}

// In a program's text, a value that stands for another: "password={pw}", "$PW", "%s".
bool stands_for_another(char c) { return c == '{' || c == '$' || c == '%'; }

// The password of a URL (scheme://user:password@host).
int remove_url_passwords(std::string& text, bool program = false) {
  Cuts cuts(text);
  for (std::size_t at = text.find("://"); at != std::string::npos; at = text.find("://", at + 3)) {
    const std::size_t end = std::min(text.find_first_of("/ \t\r\n\"'", at + 3), text.size());
    const std::string_view user = std::string_view(text).substr(at + 3, end - at - 3);
    const std::size_t host = user.rfind('@'), colon = user.find(':');
    if (host == std::string_view::npos || colon >= host || colon + 1 == host) continue;
    const std::string_view password = user.substr(colon + 1);
    if (password.starts_with(kRemoved) || (program && stands_for_another(password[0]))) continue;
    cuts.add(at + 3 + colon + 1, at + 3 + host);
  }
  return cuts.done();
}

// An HTTP bearer's token.
int remove_bearers(std::string& text) {
  const std::string low = lower(text);
  Cuts cuts(text);
  for (std::size_t at = low.find("bearer "); at != std::string::npos; at = low.find("bearer ", at)) {
    at += 7;
    std::size_t end = at;
    while (end < text.size() && (token_char(text[end]) || std::string_view(".=+/~").find(text[end]) != std::string_view::npos))
      ++end;
    if (end - at < 16) continue;
    cuts.add(at, end);
    at = end;
  }
  return cuts.done();
}

// ---- a JSON text ----

// The keys whose strings name things: a followed value is not taken out of one.
bool names_things(std::string_view key) {
  static const std::set<std::string_view> keys = {"app", "created", "format", "from", "hash", "id", "ids",
                                                  "kind", "name", "part", "path", "sha256", "table", "to",
                                                  "type", "unit", "version", "wall"};
  return keys.contains(key);
}

// Its strings in their order: where each stands, and by what name. That is its key; a `value` has the name that the
// `name`, `key` or `id` beside it says, else its table's own. A key is a text with no name.
class JsonTexts : public nlohmann::json_sax<json> {
 public:
  struct Found {
    std::size_t from = 0, to = 0;
    std::string text = {}, name = {};
    bool follow = true;  // false: a key, or what names a thing
  };
  std::vector<Found> found = {};

  explicit JsonTexts(std::string_view text) : text_(text) {}

  bool key(string_t& k) override {
    add(k, {}, false);
    levels_.back().key = k;
    return true;
  }
  bool string(string_t& s) override {
    if (levels_.empty()) return add(s, {});
    Level& in = levels_[levels_.back().object];
    if (!in.keyed) return add(s, {});  // in a list that is in no table
    const bool follow = !names_things(in.key);
    if (in.key == "value") in.values.push_back(found.size());
    if (&in == &levels_.back()) {
      const int rank = in.key == "name" ? 3 : in.key == "key" ? 2
                                          : in.key == "id"    ? 1
                                                              : 0;
      if (rank > in.rank) in.rank = rank, in.name = s;
    }
    return add(s, in.key, follow);
  }
  bool start_object(std::size_t) override { return enter(true); }
  bool end_object() override {
    const Level in = std::move(levels_.back());
    levels_.pop_back();
    if (in.of_value && !in.rank) {  // what its `value` is called, the table it is in says at its end
      auto& values = levels_[levels_.back().object].values;
      values.insert(values.end(), in.values.begin(), in.values.end());
    } else {
      for (const std::size_t i : in.values) found[i].name = in.name;
    }
    return true;
  }
  bool start_array(std::size_t) override { return enter(false); }
  bool end_array() override {
    levels_.pop_back();
    return true;
  }
  bool null() override { return true; }
  bool boolean(bool) override { return true; }
  bool number_integer(number_integer_t) override { return true; }
  bool number_unsigned(number_unsigned_t) override { return true; }
  bool number_float(number_float_t, const string_t&) override { return true; }
  bool binary(binary_t&) override { return true; }
  bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }

 private:
  struct Level {
    std::size_t object = 0;  // the level of the table it is in: itself, or a list's
    bool keyed = false;      // false: a list in no table
    bool of_value = false;   // a table at a `value`
    std::string key = {}, name = {};
    int rank = 0;  // what said the name: a `name` before a `key` before an `id`
    std::vector<std::size_t> values = {};  // the strings of its `value`
  };

  bool enter(bool table) {
    if (levels_.size() == kJsonDepth) return false;
    const std::size_t in = table || levels_.empty() ? levels_.size() : levels_.back().object;
    std::string name = table && !levels_.empty() ? levels_[levels_.back().object].key : std::string();
    levels_.push_back({.object = in, .keyed = table || (in < levels_.size() && levels_[in].keyed), .of_value = name == "value", .name = name});
    return true;
  }
  bool add(const std::string& s, const std::string& name, bool follow = true) {
    const std::size_t from = text_.find('"', at_);
    for (at_ = from + 1; text_[at_] != '"'; ++at_) at_ += text_[at_] == '\\';
    ++at_;
    found.push_back({from, at_, s, name, follow});
    return true;
  }

  std::string_view text_;
  std::size_t at_ = 0;
  std::vector<Level> levels_ = {};
};

int remove_all(std::string& text, bool& open, int depth, Followed* followed, bool follow);

// ---- a value that is followed: one removed for its name ----

constexpr std::size_t kFollowed = 8;  // from this many bytes, with a letter and a digit in it

void note(Followed& followed, const std::string& value) {
  const auto has = [&](auto one) { return std::any_of(value.begin(), value.end(), one); };
  if (value.size() < kFollowed || !has([](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }) ||
      !has([](char c) { return c >= '0' && c <= '9'; }))
    return;
  followed.count += followed.by_start[value.substr(0, kFollowed)].insert(value).second;
}

// [removed] for each followed value in the text, the longest where more than one begins.
int take(std::string& text, const Followed& followed) {
  if (!followed.count) return 0;
  Cuts cuts(text);
  for (std::size_t at = 0; at + kFollowed <= text.size();) {
    std::size_t length = 0;
    if (const auto found = followed.by_start.find(std::string_view(text).substr(at, kFollowed));
        found != followed.by_start.end())
      for (const auto& value : found->second)
        if (value.size() > length && std::string_view(text).substr(at).starts_with(value)) length = value.size();
    if (length) cuts.add(at, at + length);
    at += length ? length : 1;
  }
  return cuts.done();
}

// A setting: all of it when its name says that it is a secret.
int remove_value(std::string& value, const std::string& name, int depth, Followed* followed, bool follow) {
  if (names_secret(name)) {
    if (value.empty() || value == kRemoved) return 0;
    if (followed) note(*followed, value);
    value = kRemoved;
    return 1;
  }
  bool open = false;
  return remove_all(value, open, depth, followed, follow);
}

// A JSON table or list, each string of it as a setting; nullopt for any other text. The rest stays as it is spelt.
std::optional<int> remove_from_json(std::string& text, int depth, Followed* followed) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos || (text[first] != '{' && text[first] != '[') || depth == kJsonInJson) return std::nullopt;
  JsonTexts strings(text);
  if (!json::sax_parse(text, &strings)) return std::nullopt;
  int n = 0;
  Cuts cuts(text);
  for (auto& s : strings.found)
    if (const int k = remove_value(s.text, s.name, depth + 1, followed, s.follow)) {
      cuts.add(s.from, s.to, json(s.text).dump(-1, ' ', false, json::error_handler_t::replace));
      n += k;
    }
  cuts.done();
  return n;
}

int remove_all(std::string& text, bool& open, int depth, Followed* followed, bool follow) {
  if (!open)
    if (const auto n = remove_from_json(text, depth, followed)) return *n;
  int n = remove_key_blocks(text, open);
  n += remove_url_passwords(text);
  n += remove_bearers(text);
  n += remove_tokens(text);
  n += remove_assigned(text);
  if (followed && follow) n += take(text, *followed);  // last: what a pattern finds is longer
  return n;
}

// ---- a program's text ----

bool program(std::string_view path) {
  static const std::set<std::string, std::less<>> endings = {".c", ".cc", ".cpp", ".h", ".hpp", ".jl", ".js", ".lua",
                                                             ".m", ".mjs", ".mo", ".py", ".r", ".rs", ".ts"};
  const std::size_t dot = path.rfind('.');
  return dot != std::string_view::npos && endings.contains(lower(path.substr(dot)));
}

// The quote a place is in on its line, 0 for none; asked in the places' order.
class Quotes {
 public:
  explicit Quotes(std::string_view text) : text_(text) {}
  char around(std::size_t place) {
    for (; at_ < place; ++at_) {
      const char c = text_[at_];
      if (c == '\n') in_ = '\0';
      else if (in_ && c == '\\') ++at_;
      else if (in_) in_ = c == in_ ? '\0' : in_;
      else if (c == '"' || c == '\'' || c == '`') in_ = c;
    }
    return in_;
  }

 private:
  std::string_view text_;
  std::size_t at_ = 0;
  char in_ = '\0';
};

// A value written out: in quotes, a number, or in a text that is in quotes. password = input() and password=pw are none.
bool assigns_secret(const std::string& text) {
  const std::string low = lower(text);
  for (const std::string_view name : kNames) {
    Quotes quotes(text);
    for (std::size_t at = low.find(name); at != std::string::npos; at = low.find(name, at)) {
      const char in = quotes.around(at);
      at += name.size();
      const auto value = assigned(text, at, least_of(name));
      if (!value || stands_for_another(text[value->from]) || (in && value->quote == in)) continue;  // "password=" + pw
      if (value->quote || in || std::isdigit(static_cast<unsigned char>(text[value->from]))) return true;
    }
  }
  return false;
}

}  // namespace

bool names_secret(std::string_view name) {
  const std::string said = lower(name);
  return std::any_of(std::begin(kNames), std::end(kNames), [&](std::string_view n) { return said.ends_with(n); });
}

std::string secret_by(const std::string& name, const std::optional<std::string>& path) {
  if (!path || names_secret(name)) return name;
  for (std::size_t from = 0, dot = 0; dot != std::string::npos; from = dot + 1) {
    dot = path->find('.', from);
    const std::string part = path->substr(from, dot - from);
    if (names_secret(part)) return part;
  }
  return name;
}

int remove_secrets(std::string& text, bool& open, Followed* followed) { return remove_all(text, open, 0, followed, true); }

int remove_secrets(std::string& value, const std::string& name, Followed* followed) {
  return remove_value(value, name, 0, followed, true);
}

namespace {

// Of a manifest, a followed value is taken out of these: the rest names things.
int remove_of_manifest(Value& value, const std::string& name, Followed* followed, bool follow) {
  static const std::set<std::string_view> texts = {"description", "note", "summary", "title", "value"};
  int n = 0;
  if (value.is_string()) {
    std::string text = value.as_string();
    if ((n = remove_value(text, name, 0, followed, follow))) value = Value(text);
  } else if (value.is_array()) {
    for (auto& v : value.items()) n += remove_of_manifest(v, name, followed, follow);
  } else if (value.is_table()) {
    std::string of = name;
    for (const char* key : {"id", "key", "name"})
      if (const Value* said = value.find(key); said && said->is_string()) of = said->as_string();
    for (std::size_t i = 0; i < value.size(); ++i) {
      const std::string& key = value.keys()[i];
      n += remove_of_manifest(value.items()[i], key == "value" ? of : key, followed, texts.contains(key));
    }
  }
  return n;
}

}  // namespace

int remove_secrets(Value& value, const std::string& name, Followed* followed) {
  return remove_of_manifest(value, name, followed, false);
}

int remove_secrets_of_part(std::string& text, bool& open, Followed* followed) {
  if (!open)
    if (const auto n = remove_from_json(text, 0, followed)) return *n;
  Cuts cuts(text);
  int n = 0;
  for (std::size_t from = 0; from < text.size();) {
    const std::size_t end = std::min(text.find('\n', from), text.size());
    std::string line = text.substr(from, end - from);
    n += remove_all(line, open, 0, followed, true);
    if (std::string_view(text).substr(from, end - from) != line) cuts.add(from, end, line);
    from = end + 1;
  }
  cuts.done();
  return n;
}

bool holds_secret(std::string_view source, std::string_view path, Followed* followed) {
  std::string text(source);
  bool open = false;
  if (!program(path)) {
    if (remove_secrets(text, open, followed) > 0) return true;  // what a JSON text names is followed from here on
  } else if (remove_key_blocks(text, open) > 0 || remove_url_passwords(text, true) > 0 || remove_bearers(text) > 0 ||
             remove_tokens(text) > 0 || assigns_secret(text)) {
    return true;
  }
  std::string whole(source);  // a followed value anywhere in it, a name's place too
  return followed && take(whole, *followed) > 0;
}

}  // namespace paperboat::pbr
