#pragma once
// What a write case of the conformance fixtures gives a run's writer (docs/pbr/conformance/README.md, input.json), for
// the library's own and for the service's.
#include <paperboat/pbr/results.hpp>

#include <bit>
#include <map>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

namespace pbr_cases {

namespace pbr = paperboat::pbr;
using ojson = nlohmann::ordered_json;

inline double from_bits(const std::string& hex) { return std::bit_cast<double>(std::stoull(hex, nullptr, 16)); }

// The fixtures' JSON form to the values a caller gives, a table's keys in their order.
inline pbr::Value from_json(const ojson& j) {
  if (j.is_object()) {
    if (j.size() == 1 && j.contains("f64")) return from_bits(j["f64"].get<std::string>());
    if (j.size() == 1 && j.contains("datetime")) return pbr::Value::datetime(j["datetime"].get<std::string>());
    pbr::Value t;
    for (const auto& [k, x] : j.items()) t.set(k, from_json(x));
    return t;
  }
  if (j.is_array()) {
    pbr::Value a = pbr::Value::array();
    for (const auto& x : j) a.push_back(from_json(x));
    return a;
  }
  if (j.is_boolean()) return j.get<bool>();
  if (j.is_number_integer()) return j.get<std::int64_t>();
  if (j.is_string()) return j.get<std::string>();
  FAIL("a JSON value with no TOML form: " << j.dump());
  return {};
}

inline pbr::Datum value_of(const ojson& v, const std::string& type) {
  if (v.is_null()) return {};
  if (type == "f64") return from_bits(v.get<std::string>());
  if (type == "i64") return static_cast<std::int64_t>(std::stoll(v.get<std::string>()));
  if (type == "bool") return v.get<bool>();
  return v.get<std::string>();
}

inline std::optional<std::string> opt_text(const ojson& row, const char* key) {
  if (!row.contains(key) || row[key].is_null()) return std::nullopt;
  return row[key].get<std::string>();
}

inline std::optional<double> opt_double(const ojson& row, const char* key) {
  if (!row.contains(key) || row[key].is_null()) return std::nullopt;
  return from_bits(row[key].get<std::string>());
}

// Everything but the manifest and the end.
inline void fill(pbr::RunWriter& w, const ojson& given) {
  if (given.contains("sources"))
    for (const auto& s : given["sources"])
      w.source(s["path"].get<std::string>(), s["text"].get<std::string>(), s.value("copied", std::string()));
  std::map<std::string, std::string> types;
  for (const auto& s : w.manifest().at("results").at("signal").items())
    for (const auto& e : pbr::element_ids(s)) types[e] = pbr::signal_type(s);
  if (given.contains("tables"))
    for (const auto& [table_id, columns] : given["tables"].items()) {
      std::vector<pbr::Column> cols;
      for (const auto& [id, values] : columns.items()) {
        pbr::Column col{id, {}};
        for (const auto& v : values) col.values.push_back(value_of(v, id == "t" ? "f64" : types.at(id)));
        cols.push_back(std::move(col));
      }
      w.table(table_id, cols);
    }
  if (given.contains("events")) {
    std::vector<pbr::Event> rows;
    for (const auto& e : given["events"])
      rows.push_back({opt_double(e, "t"), opt_text(e, "kind"), opt_text(e, "name"), opt_text(e, "value"),
                      opt_text(e, "note"), opt_text(e, "signal")});
    w.events(rows);
  }
  if (given.contains("parameters")) {
    std::vector<pbr::Parameter> rows;
    for (const auto& p : given["parameters"]) {
      const auto v = opt_text(p, "value");
      rows.push_back({opt_text(p, "kind"), opt_text(p, "name"), v ? pbr::Datum(*v) : pbr::Datum(), opt_text(p, "type"),
                      opt_text(p, "unit"), opt_text(p, "path"), opt_text(p, "description")});
    }
    w.parameters(rows);
  }
  if (given.contains("log")) {
    std::vector<pbr::LogLine> rows;
    for (const auto& l : given["log"])
      rows.push_back(
          {opt_text(l, "wall"), opt_double(l, "t"), opt_text(l, "level"), opt_text(l, "source"), opt_text(l, "text")});
    w.log(rows);
  }
}

}  // namespace pbr_cases
