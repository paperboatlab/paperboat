// The manifest's values: a TOML value, its tables' keys in order.
#include <paperboat/pbr/pbr.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "internal.hpp"

namespace paperboat::pbr {

namespace {
const char* type_name(Value::Type t) {
  switch (t) {
    case Value::Type::boolean: return "a boolean";
    case Value::Type::integer: return "an integer";
    case Value::Type::floating: return "a double";
    case Value::Type::string: return "a string";
    case Value::Type::datetime: return "a date and time";
    case Value::Type::array: return "an array";
    case Value::Type::table: return "a table";
  }
  return "a value";
}
}  // namespace

Value Value::array(std::vector<Value> items) {
  Value v;
  v.type_ = Type::array;
  v.items_ = std::move(items);
  return v;
}

std::string spelt_time(std::string_view s) {
  const auto digits = [&](std::size_t at, std::size_t n) {  // -1: not a number
    int v = 0;
    for (std::size_t i = at; i < at + n; ++i) {
      if (i >= s.size() || s[i] < '0' || s[i] > '9') return -1;
      v = v * 10 + (s[i] - '0');
    }
    return v;
  };
  const auto one_of = [&](std::size_t at, std::string_view chars) { return at < s.size() && chars.find(s[at]) != std::string_view::npos; };
  const std::string as_it_is(s);
  const int y = digits(0, 4), mo = digits(5, 2), d = digits(8, 2), h = digits(11, 2), mi = digits(14, 2), sec = digits(17, 2);
  if (std::min({y, mo, d, h, mi, sec}) < 0 || !one_of(4, "-") || !one_of(7, "-") || !one_of(10, "Tt ") || !one_of(13, ":") || !one_of(16, ":"))
    return as_it_is;
  std::size_t at = 19;
  int ms = 0;
  if (one_of(at, ".")) {
    const std::size_t first = ++at;
    for (; digits(at, 1) >= 0; ++at)
      if (at < first + 3) ms = ms * 10 + digits(at, 1);
    if (at == first) return as_it_is;
    for (std::size_t n = at - first; n < 3; ++n) ms *= 10;
  }
  int offset = 0;
  if (one_of(at, "Zz")) {
    ++at;
  } else if (one_of(at, "+-") && digits(at + 1, 2) >= 0 && one_of(at + 3, ":") && digits(at + 4, 2) >= 0) {
    offset = (digits(at + 1, 2) * 60 + digits(at + 4, 2)) * (s[at] == '-' ? -1 : 1);
    at += 6;
  } else {
    return as_it_is;
  }
  using namespace std::chrono;
  const year_month_day day{year{y} / mo / d};
  if (at != s.size() || !day.ok()) return as_it_is;
  const auto t = sys_days{day} + hours{h} + minutes{mi - offset};
  const auto midnight = floor<days>(t);
  const year_month_day ymd{midnight};
  const hh_mm_ss hms{t - midnight};
  char b[64];
  std::snprintf(b, sizeof b, "%04d-%02u-%02uT%02d:%02d:%02d", static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()),
                static_cast<int>(hms.hours().count()), static_cast<int>(hms.minutes().count()), sec);
  std::string out = b;
  if (ms) std::snprintf(b, sizeof b, ".%03d", ms), out += b;
  return out + "Z";
}

Value Value::datetime(std::string rfc3339) {
  Value v(spelt_time(rfc3339));
  v.type_ = Type::datetime;
  return v;
}

bool Value::is_tables() const {
  if (type_ != Type::array || items_.empty()) return false;
  for (const auto& x : items_)
    if (!x.is_table()) return false;
  return true;
}

bool Value::as_bool() const {
  if (type_ != Type::boolean) throw Error(std::string("expected a boolean, not ") + type_name(type_));
  return b_;
}

std::int64_t Value::as_int() const {
  if (type_ != Type::integer) throw Error(std::string("expected an integer, not ") + type_name(type_));
  return i_;
}

double Value::as_double() const {
  if (type_ == Type::integer) return static_cast<double>(i_);
  if (type_ != Type::floating) throw Error(std::string("expected a double, not ") + type_name(type_));
  return d_;
}

const std::string& Value::as_string() const {
  if (type_ != Type::string && type_ != Type::datetime)
    throw Error(std::string("expected a string, not ") + type_name(type_));
  return s_;
}

std::string Value::string_or(std::string_view key, std::string fallback) const {
  const Value* v = find(key);
  return v && v->is_string() ? v->s_ : fallback;
}

Value* Value::find(std::string_view key) {
  if (type_ != Type::table) return nullptr;
  for (std::size_t i = 0; i < keys_.size(); ++i)
    if (keys_[i] == key) return &items_[i];
  return nullptr;
}

const Value* Value::find(std::string_view key) const { return const_cast<Value*>(this)->find(key); }

const Value& Value::at(std::string_view key) const {
  const Value* v = find(key);
  if (!v) throw Error("no key " + std::string(key));
  return *v;
}

Value& Value::set(std::string_view key, Value v) {
  if (type_ != Type::table) throw Error(std::string("a key set in ") + type_name(type_));
  if (Value* old = find(key)) return *old = std::move(v);
  keys_.emplace_back(key);
  items_.push_back(std::move(v));
  return items_.back();
}

Value& Value::get_or_add(std::string_view key, Value v) {
  if (Value* old = find(key)) return *old;
  return set(key, std::move(v));
}

bool Value::erase(std::string_view key) {
  for (std::size_t i = 0; i < keys_.size(); ++i)
    if (keys_[i] == key) {
      keys_.erase(keys_.begin() + static_cast<std::ptrdiff_t>(i));
      items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
      return true;
    }
  return false;
}

bool operator==(const Value& a, const Value& b) {
  if (a.type_ != b.type_) return false;
  switch (a.type_) {
    case Value::Type::boolean: return a.b_ == b.b_;
    case Value::Type::integer: return a.i_ == b.i_;
    case Value::Type::floating:
      return (std::isnan(a.d_) && std::isnan(b.d_)) ||
             std::bit_cast<std::uint64_t>(a.d_) == std::bit_cast<std::uint64_t>(b.d_);
    case Value::Type::string:
    case Value::Type::datetime: return a.s_ == b.s_;
    case Value::Type::array: return a.items_ == b.items_;
    case Value::Type::table: {
      if (a.keys_.size() != b.keys_.size()) return false;
      for (std::size_t i = 0; i < a.keys_.size(); ++i) {
        const Value* o = b.find(a.keys_[i]);
        if (!o || !(a.items_[i] == *o)) return false;
      }
      return true;
    }
  }
  return false;
}

}  // namespace paperboat::pbr
