// The container's numbers (container.md 3.3): the one spelling of a double, and what a reader takes and refuses.
#include <paperboat/pbr/pbr.hpp>

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <system_error>

#if defined(_LIBCPP_VERSION) && !(defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L)
#define PBR_STRTOD_L 1  // libc++ before LLVM 20 has no std::from_chars for a double: strtod_l in the C locale
#include <xlocale.h>
#endif

namespace paperboat::pbr {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

bool equals_nocase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    char c = a[i];
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (c != b[i]) return false;
  }
  return true;
}

// [+-]?([0-9]+(\.[0-9]*)?|\.[0-9]+)([eE][+-]?[0-9]+)?
bool is_number(std::string_view s) {
  std::size_t i = 0;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
  std::size_t whole = 0, frac = 0;
  while (i < s.size() && digit(s[i])) ++i, ++whole;
  if (i < s.size() && s[i] == '.') {
    ++i;
    while (i < s.size() && digit(s[i])) ++i, ++frac;
  }
  if (whole == 0 && frac == 0) return false;
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    std::size_t exp = 0;
    while (i < s.size() && digit(s[i])) ++i, ++exp;
    if (exp == 0) return false;
  }
  return i == s.size();
}

// A number past the range: whether its magnitude is large (Inf) or small (0), from its digits and exponent.
[[maybe_unused]] bool overflows(std::string_view s) {
  std::size_t i = (s[0] == '+' || s[0] == '-') ? 1 : 0;
  long long point = 0, first = -1, pos = 0;  // the first nonzero digit's place, counted from the point
  bool seen_point = false;
  for (; i < s.size() && s[i] != 'e' && s[i] != 'E'; ++i) {
    if (s[i] == '.') {
      seen_point = true;
      point = pos;
      continue;
    }
    if (first < 0 && s[i] != '0') first = pos;
    ++pos;
  }
  if (!seen_point) point = pos;
  long long exp = 0;
  if (i < s.size()) {
    ++i;
    const bool neg = i < s.size() && s[i] == '-';
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    for (; i < s.size(); ++i) exp = exp > 100000 ? exp : exp * 10 + (s[i] - '0');
    if (neg) exp = -exp;
  }
  return first >= 0 && point - first + exp > 0;
}

}  // namespace

std::string format_double(double x) {
  if (std::isnan(x)) return "NaN";
  if (std::isinf(x)) return x > 0 ? "Inf" : "-Inf";
  const std::string sign = std::signbit(x) ? "-" : "";
  if (x == 0) return sign + "0";
  // the shortest digits that round-trip, as d.ddde±x
  char buf[64];
  const auto r = std::to_chars(buf, buf + sizeof buf, std::fabs(x), std::chars_format::scientific);
  const std::string_view sci(buf, static_cast<std::size_t>(r.ptr - buf));
  const auto e = sci.find('e');
  std::string digits;
  for (const char c : sci.substr(0, e))
    if (c != '.') digits += c;
  while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
  int exp10 = 0;
  std::from_chars(sci.data() + e + (sci[e + 1] == '+' ? 2 : 1), sci.data() + sci.size(), exp10);
  const int n = exp10 + 1;  // the value is 0.digits x 10^n
  const int k = static_cast<int>(digits.size());
  std::string s;
  if (k <= n && n <= 21) {
    s = digits + std::string(static_cast<std::size_t>(n - k), '0');
  } else if (0 < n && n <= 21) {
    s = digits.substr(0, static_cast<std::size_t>(n)) + "." + digits.substr(static_cast<std::size_t>(n));
  } else if (-6 < n && n <= 0) {
    s = "0." + std::string(static_cast<std::size_t>(-n), '0') + digits;
  } else {
    const int ex = n - 1;
    s = digits.substr(0, 1);
    if (k > 1) s += "." + digits.substr(1);
    s += ex >= 0 ? "e+" : "e-";
    s += std::to_string(ex < 0 ? -ex : ex);
  }
  return sign + s;
}

double parse_double(std::string_view text) {
  std::string_view body = text;
  const bool negative = !body.empty() && body[0] == '-';
  if (!body.empty() && (body[0] == '+' || body[0] == '-')) body.remove_prefix(1);
  if (equals_nocase(body, "nan")) return std::numeric_limits<double>::quiet_NaN();
  if (equals_nocase(body, "inf") || equals_nocase(body, "infinity"))
    return negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
  if (!is_number(text)) throw Error("not a number: \"" + std::string(text) + "\"");
  double v = 0;
#ifdef PBR_STRTOD_L
  static const locale_t c_locale = newlocale(LC_ALL_MASK, "C", nullptr);
  const std::string copy(body);
  v = strtod_l(copy.c_str(), nullptr, c_locale);  // ERANGE: HUGE_VAL past the largest, 0 or a subnormal below
#else
  const auto r = std::from_chars(body.data(), body.data() + body.size(), v, std::chars_format::general);
  if (r.ec == std::errc::result_out_of_range) v = overflows(body) ? std::numeric_limits<double>::infinity() : 0.0;
  else if (r.ec != std::errc() || r.ptr != body.data() + body.size())
    throw Error("not a number: \"" + std::string(text) + "\"");
#endif
  return negative ? -v : v;
}

std::int64_t parse_i64(std::string_view text) {
  std::string_view s = text;
  if (!s.empty() && s[0] == '-') s.remove_prefix(1);
  bool ok = !s.empty();
  for (const char c : s) ok = ok && digit(c);
  std::int64_t v = 0;
  if (ok) {
    const auto r = std::from_chars(text.data(), text.data() + text.size(), v);
    ok = r.ec == std::errc() && r.ptr == text.data() + text.size();
  }
  if (!ok) throw Error("not an i64: \"" + std::string(text) + "\"");
  return v;
}

bool parse_bool(std::string_view text) {
  if (text == "0") return false;
  if (text == "1") return true;
  throw Error("not a bool (0 or 1): \"" + std::string(text) + "\"");
}

}  // namespace paperboat::pbr
