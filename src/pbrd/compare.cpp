#include "compare.hpp"

#include "shared.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

namespace paperboat::pbrd {
namespace {

namespace pbr = paperboat::pbr;
using pbr::Datum;
using pbr::Value;

bool missing_value(const Datum& d) { return std::holds_alternative<std::monostate>(d); }

std::optional<double> number_of(const Datum& d) {
  if (const auto* x = std::get_if<double>(&d)) return *x;
  if (const auto* i = std::get_if<std::int64_t>(&d)) return static_cast<double>(*i);
  if (const auto* b = std::get_if<bool>(&d)) return *b ? 1.0 : 0.0;
  return std::nullopt;
}

// How far apart two values are: 0 when they are the same, NaN when they differ by no number (one of them missing or
// NaN, two texts).
double apart(const Datum& a, const Datum& b) {
  if (missing_value(a) || missing_value(b)) return missing_value(a) && missing_value(b) ? 0 : std::nan("");
  if (const auto d = gap(a, b)) return std::fabs(*d);
  return a == b ? 0 : std::nan("");
}

// One file's rows at the times it is asked for, which come in order and pass over none of its own.
class Side {
 public:
  Side(RowSource rows, std::vector<Between> how) : rows_(std::move(rows)), how_(std::move(how)) { take(); }
  bool more() const { return more_; }
  double t() const { return t_; }  // of the next rows

  void at(double t, Moment& out) {
    out.rows = 0;
    if (more_ && t_ == t) {
      out.left = row_;
      while (more_ && t_ == t) {
        out.right = row_;
        ++out.rows;
        take();
      }
      before_ = out.right;
      before_t_ = t;
      seen_ = true;
      return;
    }
    out.left.assign(how_.size(), Datum{});
    if (seen_ && more_)
      for (std::size_t k = 0; k < how_.size(); ++k) out.left[k] = lying_between(k, t);
    out.right = out.left;
  }

 private:
  void take() { more_ = rows_(t_, row_); }

  Datum lying_between(std::size_t k, double t) const {
    if (how_[k] == Between::hold) return before_[k];
    const auto* x = std::get_if<double>(&before_[k]);
    const auto* y = std::get_if<double>(&row_[k]);
    if (how_[k] == Between::none || !x || !y) return {};
    return *x == *y ? *x : *x + (*y - *x) * (t - before_t_) / (t_ - before_t_);
  }

  RowSource rows_;
  std::vector<Between> how_;
  std::vector<Datum> row_, before_;  // the next row, and the last one passed
  double t_ = 0, before_t_ = 0;
  bool more_ = false, seen_ = false;
};

// ---- the two files' signals ----

// An element column of a signal, in one file or in both.
struct Element {
  std::string id;
  const Value *a = nullptr, *b = nullptr;  // its [[results.signal]] entry
  double most = 0;                         // the largest difference, and where
  std::optional<double> most_at = {}, first = {};  // first: the first time the two are not the same
};

std::vector<Element> elements(const pbr::Results& a, const pbr::Results& b) {
  std::vector<Element> out;
  std::map<std::string, std::size_t> at;
  for (const auto* s : a.signals)
    for (const auto& id : pbr::element_ids(*s)) {
      at[id] = out.size();
      out.push_back({id, s});
    }
  for (const auto* s : b.signals)
    for (const auto& id : pbr::element_ids(*s)) {
      if (const auto found = at.find(id); found != at.end()) out[found->second].b = s;
      else out.push_back({id, nullptr, s});
    }
  return out;
}

bool is_number(const Value& signal) {
  const std::string type = pbr::signal_type(signal);
  return type == "f64" || type == "i64" || type == "bool";
}

const Value& table_of(const pbr::Results& r, const Value& signal) {
  const Value* t = r.table(signal.string_or("table"));
  if (!t) invalid("signal " + signal.string_or("id") + " names no table of the file");
  return *t;
}

// The hash `part` is listed with: none when it is not listed, or an edit changed it and no undo put it back
// (container.md 5.7).
std::optional<std::string> unedited(const pbr::Results& r, const std::string& part) {
  const auto found = r.container.parts.find(part);
  if (found == r.container.parts.end() || !found->second.listed) return std::nullopt;
  const std::string hash = bare_hash(found->second.entry.string_or("sha256"));
  if (hash.empty()) return std::nullopt;  // a file being written lists no hashes
  const Value* edits = r.manifest().find("edit");
  if (!edits) return hash;
  for (const auto& edit : edits->items()) {
    const Value *parts = edit.find("parts"), *before = edit.find("before");
    if (!parts || !before) continue;
    for (std::size_t i = 0; i < parts->items().size() && i < before->items().size(); ++i)
      if (parts->items()[i].as_string() == part)  // the first edit of it says what it was
        return bare_hash(before->items()[i].as_string()) == hash ? std::optional(hash) : std::nullopt;
  }
  return hash;
}

ojson tables(const pbr::Results& a, const pbr::Results& b) {
  std::vector<std::string> ids;
  std::set<std::string> seen;
  for (const auto* r : {&a, &b})
    for (const auto* t : r->tables)
      if (seen.insert(t->string_or("id")).second) ids.push_back(t->string_or("id"));
  ojson out = ojson::array();
  for (const auto& id : ids) {
    const Value *x = a.table(id), *y = b.table(id);
    bool identical = false;
    if (x && y) {
      const auto h = unedited(a, x->string_or("part"));
      identical = h && h == unedited(b, y->string_or("part"));
    }
    out.push_back({{"id", id}, {"identical", identical}});
  }
  return out;
}

// ---- against a reference ----

bool is_reference(const pbr::Results& r) {
  const Value* results = r.manifest().find("results");
  const Value* v = results ? results->find("reference") : nullptr;
  return v && v->is_bool() && v->as_bool();
}

struct Tolerance {
  double rtol = 0, atol = 0;
};

// A signal's tolerance, each key its own, else the file's, else nothing: exact.
Tolerance tolerance_of(const pbr::Results& reference, const Value& signal) {
  Tolerance out;
  const Value* results = reference.manifest().find("results");
  for (const Value* from : {results ? results->find("tolerance") : nullptr, signal.find("tolerance")}) {
    if (!from) continue;
    if (const Value* v = from->find("rtol"); v && (v->is_double() || v->is_integer())) out.rtol = v->as_double();
    if (const Value* v = from->find("atol"); v && (v->is_double() || v->is_integer())) out.atol = v->as_double();
  }
  return out;
}

// Whether `x` is as close to the reference's `r` as it must be. Where the reference has nothing, anything is.
bool within(const Datum& r, const Datum& x, const Tolerance& tolerance) {
  if (missing_value(r)) return true;
  const double d = apart(r, x);
  if (d == 0) return true;
  const auto value = number_of(r);
  return value && std::isfinite(*value) && d <= tolerance.atol + tolerance.rtol * std::fabs(*value);
}

}  // namespace

Between between(const Value& signal, const Value* table) {
  const std::string how = pbr::signal_type(signal) == "f64" ? interpolation(signal, table) : "hold";
  return how == "linear" ? Between::linear : how == "none" ? Between::none
                                                           : Between::hold;
}

void beside(RowSource a, std::vector<Between> how_a, RowSource b, std::vector<Between> how_b,
            const std::function<bool(double, const Moment&, const Moment&)>& at) {
  Side x(std::move(a), std::move(how_a)), y(std::move(b), std::move(how_b));
  Moment in_a, in_b;
  while (x.more() || y.more()) {
    const double t = !y.more() ? x.t() : !x.more() ? y.t()
                                                   : std::min(x.t(), y.t());
    x.at(t, in_a);
    y.at(t, in_b);
    if (!at(t, in_a, in_b)) return;
  }
}

std::optional<double> gap(const Datum& a, const Datum& b) {
  const auto *i = std::get_if<std::int64_t>(&a), *j = std::get_if<std::int64_t>(&b);
  if (i && j) {  // exact however big the two are
    const auto from = [](std::int64_t low, std::int64_t high) {
      return static_cast<double>(static_cast<std::uint64_t>(high) - static_cast<std::uint64_t>(low));
    };
    return *j >= *i ? from(*i, *j) : -from(*j, *i);
  }
  const auto p = number_of(a), q = number_of(b);
  if (!p || !q) return std::nullopt;
  if (*p == *q || (std::isnan(*p) && std::isnan(*q))) return 0;
  return *q - *p;
}

ojson compare(const pbr::Results& a, const RowsOf& rows_a, const pbr::Results& b, const RowsOf& rows_b) {
  std::vector<Element> all = elements(a, b);
  // a is the reference when both say they are
  const bool a_judges = is_reference(a), judged = a_judges || is_reference(b);
  const pbr::Results& reference = a_judges ? a : b;
  std::vector<bool> passes(all.size(), true);

  // the signals of both, by the tables they are on: each pair of tables is read once
  std::map<std::pair<std::string, std::string>, std::vector<std::size_t>> pairs;
  for (std::size_t i = 0; i < all.size(); ++i)
    if (all[i].a && all[i].b) pairs[{all[i].a->string_or("table"), all[i].b->string_or("table")}].push_back(i);
  for (const auto& [on, members] : pairs) {
    const Value &x = table_of(a, *all[members.front()].a), &y = table_of(b, *all[members.front()].b);
    const std::string in_x = x.string_or("unit", "s"), in_y = y.string_or("unit", "s");
    if (in_x != in_y)
      invalid("t of table " + on.first + " is in " + in_x + " in one file and of table " + on.second + " in " + in_y +
              " in the other");
    std::vector<std::string> ids;
    std::vector<Between> how_a, how_b;
    std::vector<Tolerance> tolerances;
    for (const std::size_t i : members) {
      ids.push_back(all[i].id);
      how_a.push_back(between(*all[i].a, &x));
      how_b.push_back(between(*all[i].b, &y));
      tolerances.push_back(tolerance_of(reference, a_judges ? *all[i].a : *all[i].b));
    }
    beside(rows_a(on.first, ids), how_a, rows_b(on.second, ids), how_b,
           [&](double t, const Moment& in_a, const Moment& in_b) {
             const Moment &r = a_judges ? in_a : in_b, &other = a_judges ? in_b : in_a;
             for (std::size_t k = 0; k < members.size(); ++k) {
               Element& e = all[members[k]];
               for (const auto side : {&Moment::left, &Moment::right}) {
                 const double d = apart((in_a.*side)[k], (in_b.*side)[k]);
                 if (d == 0) continue;
                 if (!e.first) e.first = t;
                 if (d > e.most) {
                   e.most = d;
                   e.most_at = t;
                 }
               }
               // judged at the reference's own rows: between them it says nothing sharper than its interpolation
               if (judged && r.rows &&
                   !(within(r.left[k], other.left[k], tolerances[k]) && within(r.right[k], other.right[k], tolerances[k])))
                 passes[members[k]] = false;
             }
             return true;
           });
  }

  ojson signals = ojson::array(), verdicts = ojson::array();
  bool pass = true;
  for (std::size_t i = 0; i < all.size(); ++i) {
    const Element& e = all[i];
    const bool both = e.a && e.b;
    const bool number = both && is_number(*e.a) && is_number(*e.b);
    signals.push_back(
        {{"id", e.id},
         {"in", both ? "both" : e.a ? "a"
                                    : "b"},
         {"same_unit", both ? ojson(e.a->string_or("unit") == e.b->string_or("unit")) : ojson(nullptr)},
         {"max_diff", number ? double_json(e.most) : ojson(nullptr)},
         {"at", number && e.most_at ? double_json(*e.most_at) : ojson(nullptr)},
         {"first_diff", e.first ? double_json(*e.first) : ojson(nullptr)}});
    if (!judged || !(a_judges ? e.a : e.b)) continue;
    const bool ok = both && passes[i];  // a signal the other has not is not met
    verdicts.push_back({{"id", e.id}, {"pass", ok}});
    pass = pass && ok;
  }
  ojson out = {{"tables", tables(a, b)}, {"signals", signals}, {"reference", nullptr}};
  if (judged) out["reference"] = {{"pass", pass}, {"signals", verdicts}};
  return out;
}

}  // namespace paperboat::pbrd
