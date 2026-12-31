#include "paperboat/version.hpp"

#include <array>
#include <optional>
#include <vector>

// One grammar, written the same way here and in packages/client/src/version.ts (tests/data/fits.json keeps them equal):
//   range      := sep* (part (sep* "," sep* part)*)? sep*        (nothing but separators: any version)
//   part       := constraint (sep+ constraint)*                  (every constraint must fit)
//   constraint := "*" | op? sep* version
//   op         := ">=" | "<=" | "^" | "<" | "="
//   version    := "v"? num "." num "." num (("-" | "+") [0-9A-Za-z.-]+)?   (the suffix is read and ignored)
//   num        := 1 to 9 ASCII digits;  sep := space | tab
// A version to test (fits' first argument) is read by its first three numbers: what follows them is ignored.

namespace paperboat {
namespace {

using Version = std::array<long, 3>;

bool sep(char c) { return c == ' ' || c == '\t'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool suffix_char(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-'; }

// Reads "v"? num.num.num at `s`, moving past it; none (and `s` unspecified) when it isn't there.
std::optional<Version> read_numbers(std::string_view& s) {
  if (s.starts_with('v')) s.remove_prefix(1);
  Version v{};
  for (std::size_t i = 0; i < 3; ++i) {
    if (i > 0) {
      if (!s.starts_with('.')) return std::nullopt;
      s.remove_prefix(1);
    }
    std::size_t n = 0;
    long x = 0;
    while (n < s.size() && digit(s[n])) {
      if (++n > 9) return std::nullopt;
      x = x * 10 + (s[n - 1] - '0');
    }
    if (n == 0) return std::nullopt;
    v[i] = x;
    s.remove_prefix(n);
  }
  return v;
}

// A version to test: its first three numbers, after spaces and tabs; anything after them is ignored.
std::optional<Version> read_version(std::string_view s) {
  while (!s.empty() && sep(s.front())) s.remove_prefix(1);
  auto v = read_numbers(s);
  if (v && !s.empty() && digit(s.front())) return std::nullopt;  // a tenth digit: not a version
  return v;
}

// A whole version, strictly: numbers, then an optional suffix, then nothing.
std::optional<Version> read_strict(std::string_view& s) {
  auto v = read_numbers(s);
  if (!v) return std::nullopt;
  if (!s.empty() && (s.front() == '-' || s.front() == '+')) {
    std::size_t n = 1;
    while (n < s.size() && suffix_char(s[n])) ++n;
    if (n == 1) return std::nullopt;
    s.remove_prefix(n);
  }
  if (!s.empty() && !sep(s.front()) && s.front() != ',') return std::nullopt;
  return v;
}

struct Constraint {
  std::string_view op;  // "^", ">=", "<=", "<", "=" or "*"
  Version v{};
};

std::optional<std::vector<Constraint>> read_range(std::string_view s) {
  std::vector<Constraint> out;
  const auto skip = [&] {
    while (!s.empty() && sep(s.front())) s.remove_prefix(1);
  };
  skip();
  if (s.empty()) return out;
  bool need = true;  // at the start, or after a comma: a constraint must come
  for (;;) {
    skip();
    if (s.empty()) return need ? std::nullopt : std::optional(out);
    if (s.front() == ',') {
      if (need) return std::nullopt;
      s.remove_prefix(1), need = true;
      continue;
    }
    Constraint c{.op = "="};
    if (s.front() == '*') {
      s.remove_prefix(1);
      if (!s.empty() && !sep(s.front()) && s.front() != ',') return std::nullopt;
      c.op = "*";
    } else {
      for (std::string_view op : {">=", "<=", "^", "<", "="})
        if (s.starts_with(op)) {
          c.op = op;
          s.remove_prefix(op.size());
          break;
        }
      skip();
      const auto v = read_strict(s);
      if (!v) return std::nullopt;
      c.v = *v;
    }
    out.push_back(c);
    need = false;
  }
}

}  // namespace

bool fits(std::string_view version, std::string_view range) {
  const auto parts = read_range(range);
  if (parts && parts->empty()) return true;  // no range
  const auto have = read_version(version);
  if (!have) return true;  // dev, a checkout: as the .pss check does, before the range is read
  if (!parts) return false;
  for (const auto& [op, want] : *parts) {
    const bool ok = op == "*"    ? true
                    : op == "^"  ? (*have)[0] == want[0] && *have >= want
                    : op == ">=" ? *have >= want
                    : op == "<=" ? *have <= want
                    : op == "<"  ? *have < want
                                 : *have == want;
    if (!ok) return false;
  }
  return true;
}

bool past(std::string_view version, std::string_view range) {
  const auto parts = read_range(range);
  const auto have = read_version(version);
  if (!parts || !have || fits(version, range)) return false;
  for (const auto& [op, want] : *parts)  // every lower bound holds: it failed only above
    if ((op == "^" || op == ">=" || op == "=") && *have < want) return false;
  return true;
}

Past past_of(std::string_view version, std::string_view range) {
  Past out;
  const auto parts = read_range(range);
  const auto have = read_version(version);
  if (!parts || !have) return out;
  std::optional<Version> base;
  for (const auto& [op, want] : *parts)
    if ((op == "^" || op == ">=" || op == "=") && (!base || want < *base)) base = want;
  if (!base) return out;
  const Version& b = *base;
  out.base = std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]);
  out.breaks = (*have)[0] > b[0] || (b[0] == 0 && (*have)[0] == 0 && (*have)[1] > b[1]);
  return out;
}

std::string needed(std::string_view version, std::string_view range) {
  if (fits(version, range) || past(version, range)) return "";
  const auto parts = read_range(range);
  if (!parts) return "";
  std::optional<Version> floor;
  for (const auto& [op, want] : *parts)
    if ((op == "^" || op == ">=" || op == "=") && (!floor || want > *floor)) floor = want;
  if (!floor) return "";
  const Version& f = *floor;
  return std::to_string(f[0]) + "." + std::to_string(f[1]) + "." + std::to_string(f[2]);
}

bool valid_range(std::string_view range) { return read_range(range).has_value(); }

bool valid_version(std::string_view version) {
  std::string_view s = version;
  return read_strict(s).has_value() && s.empty();
}

}  // namespace paperboat
