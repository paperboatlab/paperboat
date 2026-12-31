// paperboat::pbr against the conformance fixtures (docs/pbr/conformance/README.md): every read/ case reads to its
// expected values (each double by its bits), every write/ case writes each part's exact bytes; and its kinds from the
// registry (docs/pbr/kinds) write the manifests the library's own table wrote before the registry.
//
// PBR_FIXTURES in the environment names another folder of fixtures.
#include <paperboat/pbr/convert.hpp>
#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/results.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>

#include <sys/stat.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <miniz.h>
#include <nlohmann/json.hpp>

#include "../src/pbr/internal.hpp"  // read_zip_directory
#include "pbr_cases.hpp"

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;
using json = nlohmann::json;
using ojson = nlohmann::ordered_json;
using namespace pbr_cases;

namespace {

fs::path fixtures() {
  if (const char* env = std::getenv("PBR_FIXTURES"); env && *env) return env;
  return PBR_FIXTURES;
}

std::string bits(double x) {
  char b[17];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(x)));
  return b;
}

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

template <typename J>
J read_json(const fs::path& p) {
  return J::parse(slurp(p));
}

// A manifest's values in the fixtures' JSON form: a double as its bits, a date and time as its text.
json as_json(const pbr::Value& v) {
  switch (v.type()) {
    case pbr::Value::Type::boolean: return v.as_bool();
    case pbr::Value::Type::integer: return v.as_int();
    case pbr::Value::Type::floating: return {{"f64", bits(v.as_double())}};
    case pbr::Value::Type::string: return v.as_string();
    case pbr::Value::Type::datetime: return {{"datetime", v.as_string()}};
    case pbr::Value::Type::array: {
      json a = json::array();
      for (const auto& x : v.items()) a.push_back(as_json(x));
      return a;
    }
    case pbr::Value::Type::table: {
      json o = json::object();
      for (std::size_t i = 0; i < v.size(); ++i) o[v.keys()[i]] = as_json(v.items()[i]);
      return o;
    }
  }
  return nullptr;
}

// A decoded cell in the fixtures' form: a double as its bits, an i64 as its digits.
json cell_json(const pbr::Datum& d) {
  if (const auto* x = std::get_if<double>(&d)) return bits(*x);
  if (const auto* i = std::get_if<std::int64_t>(&d)) return std::to_string(*i);
  if (const auto* b = std::get_if<bool>(&d)) return *b;
  if (const auto* s = std::get_if<std::string>(&d)) return *s;
  return nullptr;
}

json opt(const std::optional<std::string>& s) { return s ? json(*s) : json(nullptr); }
json opt_bits(const std::optional<double>& x) { return x ? json(bits(*x)) : json(nullptr); }

std::map<std::string, std::string> files_of(const fs::path& folder) {
  std::map<std::string, std::string> found;
  for (const auto& e : fs::recursive_directory_iterator(folder))
    if (e.is_regular_file()) {
      const auto rel = fs::relative(e.path(), folder).generic_u8string();
      found[std::string(rel.begin(), rel.end())] = slurp(e.path());
    }
  return found;
}

std::vector<std::pair<std::string, fs::path>> cases(const std::string& kind) {
  std::vector<std::pair<std::string, fs::path>> out;
  const fs::path root = fixtures() / kind;
  std::vector<fs::path> groups;
  for (const auto& e : fs::directory_iterator(root))
    if (e.is_directory()) groups.push_back(e.path());
  std::sort(groups.begin(), groups.end());
  for (const auto& g : groups) {
    if (fs::exists(g / "input.json") || fs::exists(g / "expected.json")) {
      out.emplace_back(g.filename().string(), g);
      continue;
    }
    std::vector<fs::path> inner;
    for (const auto& e : fs::directory_iterator(g))
      if (e.is_directory()) inner.push_back(e.path());
    std::sort(inner.begin(), inner.end());
    for (const auto& c : inner) out.emplace_back(g.filename().string() + "/" + c.filename().string(), c);
  }
  return out;
}

class StringStream : public pbr::Stream {
 public:
  explicit StringStream(std::string s) : s_(std::move(s)) {}
  std::size_t read(char* out, std::size_t n) override {
    n = std::min(n, s_.size() - pos_);
    std::copy_n(s_.data() + pos_, n, out);
    pos_ += n;
    return n;
  }

 private:
  std::string s_;
  std::size_t pos_ = 0;
};

struct TempDir {
  fs::path path;
  TempDir() {
    std::random_device rd;
    path = fs::temp_directory_path() / ("pbr-test-" + std::to_string(rd()));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::string base64(const std::string& in) {
  static const std::string chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int val = 0, bits_ = -8;
  for (const char c : in) {
    const auto p = chars.find(c);
    if (p == std::string::npos) continue;
    val = (val << 6) + static_cast<int>(p);
    bits_ += 6;
    if (bits_ >= 0) {
      out += static_cast<char>((val >> bits_) & 0xFF);
      bits_ -= 8;
    }
  }
  return out;
}

std::string opens_word(pbr::Opens o) { return o == pbr::Opens::kind ? "kind" : "container"; }

std::vector<std::string> sorted(std::vector<std::string> v) {
  std::sort(v.begin(), v.end());
  return v;
}

std::vector<std::string> sorted(const json& j) {
  std::vector<std::string> v;
  for (const auto& x : j) v.push_back(x.get<std::string>());
  return sorted(v);
}

void same_cells(const std::vector<pbr::Datum>& got, const json& want, const std::string& where) {
  INFO(where);
  REQUIRE(got.size() == want.size());
  for (std::size_t i = 0; i < got.size(); ++i) {
    INFO("row " << i);
    if (const auto* x = std::get_if<double>(&got[i]); x && std::isnan(*x)) {
      CHECK((want[i].is_string() && std::isnan(from_bits(want[i].get<std::string>()))));  // any NaN for NaN
    } else {
      CHECK(cell_json(got[i]) == want[i]);
    }
  }
}

void check_read(const fs::path& path, const json& expected, const ojson& ordered) {
  if (expected["opens"] == false) {
    try {
      (void)pbr::Container::open(path);
      FAIL("opened; expected refused: " << expected["refusal"]);
    } catch (const pbr::Refused& e) {
      INFO(e.what());
      CHECK(e.reason == expected["refusal"].get<std::string>());
      if (expected.contains("needs")) CHECK(e.needs == expected["needs"].get<std::string>());
    }
    return;
  }
  {
    const auto c = pbr::Container::open(path);
    CHECK(opens_word(c.opens) == expected["opens"].get<std::string>());
    CHECK(c.state == expected["state"].get<std::string>());
    CHECK(as_json(c.manifest) == expected["manifest"]);
    json parts = json::object();
    for (const auto& [p, part] : c.parts) parts[p] = {{"listed", part.listed}, {"hash", c.check(p)}};
    CHECK(parts == expected["parts"]);
    CHECK(sorted(c.unknown) == sorted(expected["unknown"]));
    CHECK(c.stopped == expected.value("stopped", false));
    // the edit marks (container.md 2.8): each one's number, word, whether it is in force and may be undone now
    const auto marks = pbr::marks(c.manifest);
    json got = json::array();
    for (const auto& m : marks)
      got.push_back({{"n", m.n}, {"what", m.what}, {"in_force", m.in_force}, {"undoable", m.undoable}});
    CHECK(got == expected.value("edits", json::array()));
    CHECK(pbr::edited(marks) == expected.value("edited", false));
  }
  if (expected["opens"] != "kind") {
    CHECK_THROWS_AS(pbr::Results::open(path), pbr::Error);
    return;
  }
  const auto r = pbr::Results::open(path);
  CHECK(sorted(r.unknown()) == sorted(expected["unknown"]));
  CHECK(r.stopped() == expected.value("stopped", false));
  if (ordered.contains("tables"))
    for (const auto& [table_id, columns] : ordered["tables"].items()) {
      const auto got = r.columns(table_id);
      std::vector<std::string> got_ids, want_ids;
      for (const auto& c : got) got_ids.push_back(c.id);
      for (const auto& [id, values] : columns.items()) want_ids.push_back(id);
      INFO("table " << table_id);
      CHECK(got_ids == want_ids);  // the header's order
      for (const auto& c : got) same_cells(c.values, json(columns[c.id]), table_id + "/" + c.id);
    }
  json events = json::array(), parameters = json::array(), log = json::array();
  bool events_signal = false;
  if (r.container.has("events.csv")) {
    const auto header = r.container.csv("events.csv").header();
    events_signal = std::find(header.begin(), header.end(), "signal") != header.end();
  }
  for (const auto& e : r.events()) {
    json row = {{"t", opt_bits(e.t)},
                {"kind", opt(e.kind)},
                {"name", opt(e.name)},
                {"value", opt(e.value)},
                {"note", opt(e.note)}};
    if (events_signal) row["signal"] = opt(e.signal);
    events.push_back(std::move(row));
  }
  for (const auto& p : r.parameters())
    parameters.push_back({{"kind", opt(p.kind)},
                          {"name", opt(p.name)},
                          {"value", cell_json(p.value)},
                          {"type", opt(p.type)},
                          {"unit", opt(p.unit)},
                          {"path", opt(p.path)},
                          {"description", opt(p.description)}});
  for (const auto& l : r.log())
    log.push_back({{"wall", opt(l.wall)},
                   {"t", opt_bits(l.t)},
                   {"level", opt(l.level)},
                   {"source", opt(l.source)},
                   {"text", opt(l.text)}});
  CHECK(events == expected.value("events", json::array()));
  CHECK(parameters == expected.value("parameters", json::array()));
  CHECK(log == expected.value("log", json::array()));
  for (const auto* s : r.signals) {  // every signal reads as a series of its table's rows
    const auto series = r.series(s->string_or("id"));
    CHECK(series.value.size() == series.t.size());
  }
}

// Who a write case's change is by: the writer of input.json, the app and note of the change itself.
pbr::Change change_of(const ojson& given, const ojson& what) {
  pbr::Change by;
  by.app = what.at("app").get<std::string>();
  by.app_version = what.value("app_version", "");
  by.note = what.value("note", "");
  by.via = given.at("writer").at("via").get<std::string>();
  by.by = given.at("writer").at("by").get<std::string>();
  by.at = given.at("writer").at("at").at("datetime").get<std::string>();
  return by;
}

// An edit's value and rows as a write case gives them.
pbr::Datum given_datum(const ojson& v) {
  if (v.is_null()) return {};
  if (v.is_object()) return from_bits(v.at("f64").get<std::string>());
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<std::int64_t>();
  return v.get<std::string>();
}

pbr::ResultsOp given_op(const ojson& op) {
  const std::string name = op.at("op").get<std::string>();
  pbr::RowSelection at;
  if (op.contains("rows")) at.rows = op["rows"].get<std::vector<std::size_t>>();
  if (name == "set") {
    pbr::SetCells set{.table = op.at("table"), .column = op.at("column"), .at = at};
    for (const auto& v : op.at("values")) set.values.push_back(given_datum(v));
    return set;
  }
  if (name == "clear") return pbr::ClearCells{.table = op.at("table"), .column = op.at("column"), .at = at};
  if (name == "delete_rows") return pbr::DeleteRows{.table = op.at("table"), .at = at};
  FAIL("a write case's op this test does not know: " << name);
  return pbr::RemovePart{};
}

void write_case(const fs::path& c, const fs::path& out, pbr::Form form) {
  const auto given = read_json<ojson>(c / "input.json");
  const fs::path source = c / (form == pbr::Form::folder ? "source" : "source.pbr");
  if (given.contains("patch")) {
    const auto& what = given["patch"];
    pbr::ResultsPatch patch;
    if (what.contains("title")) patch.title = what["title"].get<std::string>();
    if (what.contains("description")) patch.description = what["description"].get<std::string>();
    if (what.contains("views")) patch.views = from_json(what["views"]).items();
    CHECK(pbr::patch_results(source, out, patch, change_of(given, what), form) > 0);
    return;
  }
  if (given.contains("edit")) {
    const auto& what = given["edit"];
    pbr::ResultsEdit edit;
    edit.summary = what.value("summary", "");
    for (const auto& op : what.at("ops")) edit.ops.push_back(given_op(op));
    CHECK(pbr::edit_results(source, out, edit, change_of(given, what), form) > 0);
    return;
  }
  if (given.contains("undo")) {
    const auto& what = given["undo"];
    CHECK(pbr::undo_results(source, out, what.at("edit").get<int>(), change_of(given, what), form) > 0);
    return;
  }
  if (given.contains("subset")) {
    const auto& what = given["subset"];
    pbr::ResultsSubset subset;
    subset.signals = what.at("signals").get<std::vector<std::string>>();
    subset.range = std::pair{from_bits(what.at("range")[0]["f64"].get<std::string>()),
                             from_bits(what.at("range")[1]["f64"].get<std::string>())};
    subset.parameters = what.value("parameters", true);
    subset.change = change_of(given, what);
    subset.from = what.at("from").at("path").get<std::string>();
    pbr::subset_results(source, out, subset, form);
    return;
  }
  if (fs::exists(c / "source")) {  // a rewrite: what is changed, and the rest kept
    pbr::rewrite(
        source, out,
        [&](pbr::Value& m) {
          m.set("title", given.at("title").get<std::string>());
          m.get_or_add("results", pbr::Value::table())
              .get_or_add("view", pbr::Value::array())
              .push_back(from_json(given.at("add_view")));
        },
        {}, form);
    return;
  }
  const pbr::Value manifest = from_json(given["manifest"]);
  if (given.contains("parts")) {  // a container writer
    pbr::Writer w(out, manifest);
    for (const auto& p : given["parts"]) {
      const std::string data =
          p.contains("base64") ? base64(p["base64"].get<std::string>()) : p["text"].get<std::string>();
      w.add(p["path"].get<std::string>(), data, p["type"].get<std::string>(), p.value("role", std::string()),
            p.contains("extra") ? from_json(p["extra"]) : pbr::Value());
    }
    w.close(form);
    return;
  }
  pbr::ResultsWriter w(out, manifest);
  fill(w, given);
  w.close(form);
}

void check_zip(const fs::path& path, const std::map<std::string, std::string>& want) {
  const auto c = pbr::Container::open(path);
  std::vector<std::string> got_parts, want_parts;
  for (const auto& [p, part] : c.parts) got_parts.push_back(p);
  for (const auto& [p, data] : want)
    if (p != "manifest.toml") want_parts.push_back(p);
  CHECK(got_parts == want_parts);
  CHECK(c.read("manifest.toml") == want.at("manifest.toml"));
  for (const auto& p : got_parts) {
    INFO(p);
    CHECK(c.read(p) == want.at(p));
    CHECK(c.check(p) == "ok");
  }
  auto entries = pbr::read_zip_directory(pbr::Beneath::to_read(path));
  std::stable_sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });  // as their data lies
  REQUIRE(!entries.empty());
  CHECK(entries.front().name == "manifest.toml");
  CHECK(entries.front().method == 0);
  for (const auto& e : entries) {
    INFO(e.name);
    CHECK(e.dos_date == 0x21);  // 1980-01-01
    CHECK(e.dos_time == 0);
    CHECK((e.flags & 0x800) != 0);
  }
#ifndef _WIN32
  if (std::system("command -v unzip >/dev/null 2>&1") == 0) {
    const std::string cmd = "unzip -tq '" + path.string() + "' >/dev/null";
    CHECK(std::system(cmd.c_str()) == 0);
  }
#endif
}

}  // namespace

TEST_CASE("pbr: numbers.csv, every double's one spelling and what a reader takes and refuses", "[pbr]") {
  pbr::Rows rows("numbers.csv", std::make_unique<StringStream>(slurp(fixtures() / "numbers.csv")));
  REQUIRE(rows.header() == std::vector<std::string>{"bits", "hex", "text", "use", "note"});
  pbr::Row row;
  int n = 0;
  while (rows.next(row)) {
    const std::string text = row[2].value_or(""), use = *row[3];
    INFO("text " << text << ", " << use << ": " << row[4].value_or(""));
    if (use == "refuse") {
      CHECK_THROWS_AS(pbr::parse_double(text), pbr::Error);
      continue;
    }
    const double want = from_bits(*row[0]);
    const double got = pbr::parse_double(text);
    if (std::isnan(want)) CHECK(std::isnan(got));
    else CHECK(bits(got) == *row[0]);
    if (use == "both") CHECK(pbr::format_double(want) == text);
    ++n;
  }
  CHECK(n > 40);
}

TEST_CASE("pbr: every read/ fixture reads to its expected values", "[pbr]") {
  int n = 0;
  for (const auto& [name, c] : cases("read")) {
    const auto expected = read_json<json>(c / "expected.json");
    const auto ordered = read_json<ojson>(c / "expected.json");
    for (const auto& form : expected["forms"]) {
      DYNAMIC_SECTION(name << " (" << form.get<std::string>() << ")") {
        check_read(c / (form == "folder" ? "folder" : "file.pbr"), expected, ordered);
      }
      ++n;
    }
  }
  CHECK(n > 40);
}

TEST_CASE("pbr: a manifest is TOML 1.0; what only 1.1 reads is refused", "[pbr]") {
  // TOML 1.0, every form near one of 1.1's: read
  for (const char* ok : {
           "a = 2026-12-09T14:42:09Z\nb = 2026-12-09T14:42:09+01:00\nc = 2026-12-09 14:42:09.5-05:30\nd = 07:32:00\n",
           "a = { b = 1, c = [\n  1,\n  2,\n] }\n",               // an array in an inline table may break lines
           "a = [\n  { b = 1 }, # a comment\n  { c = 2 },\n]\n",  // and an array may end with a comma
           "a = \"{ b = 1,\\n}\"\nb = '\\e \\x41'\nc = \"\\\\e\"\n",  // braces and escapes as a string's text
           "a = \"\"\"\n{ x,\n}\n\"\"\"\nb = '''\n12:30\n'''\nc = \"\"\"q\"\"\"\"\n",
           "# { a = 1,\n# 12:30\n[t]\n\"12:30\" = 1\n",
       }) {
    INFO(ok);
    CHECK_NOTHROW(pbr::parse_manifest(ok));
  }
  // TOML 1.1 only: refused, after the parse
  for (const char* only_1_1 : {
           "a = { b = 1,\n  c = 2 }\n",
           "a = { b = 1, }\n",
           "a = [{ b = 1 }, { c = 2, }]\n",
           "a = 2026-12-09T14:42Z\n",
           "a = 07:32\n",
           "a = \"\\e[0m\"\n",
           "a = \"\\x41\"\n",
           "a = \"\"\"\nb \\x41\"\"\"\n",
       }) {
    INFO(only_1_1);
    CHECK_THROWS_WITH(pbr::parse_manifest(only_1_1), Catch::Matchers::ContainsSubstring("TOML 1.1"));
  }
}

TEST_CASE("pbr: a deflated part reads the same in reads of any size", "[pbr]") {
  // a reader that asks for a few bytes at a time gets what inflate held back before the input runs out
  const fs::path dir = fixtures() / "read/results/two-rates";
  const std::string whole = slurp(dir / "folder/tables/main.csv");
  const auto c = pbr::Container::open(dir / "file.pbr");
  for (const std::size_t size : {std::size_t{1}, std::size_t{4}, std::size_t{7}, std::size_t{1} << 16}) {
    INFO("reads of " << size);
    auto in = c.open_part("tables/main.csv");
    std::string got(size, '\0'), all;
    while (const std::size_t n = in->read(got.data(), size)) all.append(got.data(), n);
    CHECK(all == whole);
  }
}

TEST_CASE("pbr: every write/ fixture writes each part's exact bytes", "[pbr]") {
  TempDir tmp;
  int n = 0;
  for (const auto& [name, c] : cases("write")) {
    const auto want = files_of(c / "folder");
    for (const auto form : {pbr::Form::folder, pbr::Form::zip}) {
      const std::string form_name = form == pbr::Form::folder ? "folder" : "zip";
      DYNAMIC_SECTION(name << " (" << form_name << ")") {
        const fs::path out = tmp.path / (name + "-" + form_name + ".pbr");
        write_case(c, out, form);
        if (form == pbr::Form::folder) {
          const auto got = files_of(out);
          std::vector<std::string> got_names, want_names;
          for (const auto& [p, d] : got) got_names.push_back(p);
          for (const auto& [p, d] : want) want_names.push_back(p);
          CHECK(got_names == want_names);
          for (const auto& [p, data] : want) {
            INFO(p);
            CHECK(got.contains(p));
            if (got.contains(p)) CHECK(got.at(p) == data);
          }
        } else {
          check_zip(out, want);
        }
        for (const auto& e : fs::directory_iterator(tmp.path))  // nothing left beside: no .writing, no .zipping
          CHECK(e.path().filename().string().front() != '.');
      }
    }
    ++n;
  }
  CHECK(n >= 18);
}

TEST_CASE("pbr: a date and time has one spelling, however it was given", "[pbr]") {
  for (const auto& [given, spelt] : std::map<std::string, std::string>{
           {"2026-12-09T14:42:09Z", "2026-12-09T14:42:09Z"},
           {"2026-12-09t14:42:09.0z", "2026-12-09T14:42:09Z"},
           {"2026-12-09 14:42:09.25+00:00", "2026-12-09T14:42:09.250Z"},
           {"2026-12-09T14:42:09.0129999Z", "2026-12-09T14:42:09.012Z"},
           {"2027-01-01T00:29:59.5+09:30", "2026-12-31T14:59:59.500Z"},
           {"2028-02-28T19:00:00-05:00", "2028-02-29T00:00:00Z"},
           {"2026-12-09T14:42:09", "2026-12-09T14:42:09"},  // local, and what is no date and time: as it is
           {"2026-12-09T14:42:09.250", "2026-12-09T14:42:09.250"},
           {"2026-12-09", "2026-12-09"},
           {"2026-02-30T00:00:00Z", "2026-02-30T00:00:00Z"},
           {"2026-12-09T14:42:09.Z", "2026-12-09T14:42:09.Z"},
           {"2026-12-09T14:42:09Zz", "2026-12-09T14:42:09Zz"},
           {"", ""}})
    CHECK(pbr::Value::datetime(given).as_string() == spelt);
  CHECK(pbr::parse_manifest("t = 2026-12-09T15:42:09.25+01:00\nu = 2026-12-09T14:42:09.5\n").at("t").as_string() == "2026-12-09T14:42:09.250Z");
}

TEST_CASE("pbr: a writer appends rows as it goes, and a crash leaves a readable folder", "[pbr]") {
  TempDir tmp;
  const fs::path target = tmp.path / "run.pbr";
  pbr::Value m;
  m.set("created", pbr::Value::datetime("2026-12-09T14:42:09Z"));
  pbr::Value origin;
  origin.set("app", "simplicial");
  m.set("origin", origin);
  pbr::Value signal;
  signal.set("id", "x");
  signal.set("table", "main");
  pbr::Value results;
  results.set("signal", pbr::Value::array({signal}));
  m.set("results", results);
  {
    pbr::ResultsWriter w(target, m);
    auto& rows = w.open_table("main", {"t", "x"});
    rows.append({0.0, 1.0});
    rows.append({0.5, std::numeric_limits<double>::quiet_NaN()});
    rows.flush();
    // the folder beside the target is a results file while it writes
    const auto r = pbr::Results::open(tmp.path / ".run.pbr.writing");
    CHECK(r.stopped());
    const auto cols = r.columns("main");
    REQUIRE(cols.size() == 2);
    CHECK(cols[1].values.size() == 2);
    rows.append({1.0, -0.0});
    w.close();
  }
  const auto r = pbr::Results::open(target);
  CHECK(!r.stopped());
  CHECK(r.table("main")->at("rows").as_int() == 3);
  const auto s = r.series("x");
  REQUIRE(s.t.size() == 3);
  CHECK(bits(std::get<double>(s.value[2][0])) == "8000000000000000");
  for (const auto& [p, status] : r.check()) CHECK(status == "ok");
}

namespace {

// A small results file with a title, two signals and a parameter, saved at `path`.
void write_small(const fs::path& path, pbr::Form form = pbr::Form::zip) {
  pbr::Value m;
  m.set("created", pbr::Value::datetime("2026-12-09T14:42:09Z"));
  m.set("title", "A run");
  pbr::Value x, v, results;
  x.set("id", "x");
  x.set("table", "main");
  v.set("id", "v");
  v.set("table", "main");
  results.set("signal", pbr::Value::array({x, v}));
  m.set("results", results);
  pbr::ResultsWriter w(path, m);
  auto& main = w.open_table("main", {"t", "x", "v"});
  for (int i = 0; i < 4; ++i) main.append({i * 0.5, i * 1.0, i * 2.0});
  w.parameters({{.kind = "variable", .name = "k", .value = 2.0}});
  w.close(form);
}

std::vector<std::string> hidden_in(const fs::path& folder) {
  std::vector<std::string> names;
  for (const auto& e : fs::directory_iterator(folder))
    if (e.path().filename().string().front() == '.') names.push_back(e.path().filename().string());
  return names;
}

pbr::Change by(const std::string& app, const std::string& who, const std::string& at) {
  pbr::Change c;
  c.app = app;
  c.by = who;
  c.at = at;
  return c;
}

}  // namespace

TEST_CASE("pbr: meta changes in a row by one app and person are one mark that keeps the oldest values", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  pbr::ResultsPatch patch;
  patch.title = "First";
  CHECK(pbr::patch_results(file, file, patch, by("articula", "a@one", "2026-12-14T10:00:00Z")) == 1);
  patch.title = "Second";
  patch.description = "Words";
  CHECK(pbr::patch_results(file, file, patch, by("articula", "a@one", "2026-12-14T11:00:00Z")) == 1);
  {
    const auto r = pbr::Results::open(file);
    CHECK(r.manifest().at("version").as_string() == "1.1");
    CHECK(r.manifest().at("title").as_string() == "Second");
    const auto marks = pbr::marks(r.manifest());
    REQUIRE(marks.size() == 1);
    CHECK(marks[0].what == "meta");
    CHECK(!pbr::edited(marks));  // a title or a description does not make a file Edited
    CHECK(marks[0].entry->at("summary").as_string() == "Changed title, description");
    CHECK(marks[0].entry->at("at").as_string() == "2026-12-14T11:00:00Z");
    CHECK(marks[0].entry->at("via").as_string().starts_with("c++"));  // a library alone
    CHECK(r.container.read("edits/1/manifest.toml") == "absent = [\"description\"]\ntitle = \"A run\"\n");
    for (const auto& [part, status] : r.check()) CHECK(status == "ok");
  }
  // another person, or another app, gets a mark of their own
  patch.title = "Third";
  CHECK(pbr::patch_results(file, file, patch, by("articula", "b@two", "2026-12-14T12:00:00Z")) == 2);
  patch.title = "Fourth";
  CHECK(pbr::patch_results(file, file, patch, by("simplicial", "b@two", "2026-12-14T13:00:00Z")) == 3);
  const auto r = pbr::Results::open(file);
  CHECK(r.container.read("edits/2/manifest.toml") == "title = \"Second\"\n");
  CHECK(r.container.read("edits/3.ndjson") == "{\"do\":\"manifest\",\"from\":\"edits/3/manifest.toml\"}\n");
  CHECK(hidden_in(tmp.path).empty());
}

TEST_CASE("pbr: a change that changes nothing writes nothing; an empty title removes it", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  const std::string before = slurp(file);
  const auto written = fs::last_write_time(file);
  pbr::ResultsPatch same;
  same.title = "A run";
  same.description = "";
  same.views = std::vector<pbr::Value>{};
  CHECK(pbr::patch_results(file, file, same) == 0);
  CHECK(slurp(file) == before);
  CHECK((fs::last_write_time(file) == written));  // libc++ can't print a file time
  pbr::ResultsPatch none;
  none.title = "";
  CHECK(pbr::patch_results(file, file, none) == 1);
  const auto r = pbr::Results::open(file);
  CHECK(!r.manifest().contains("title"));
  CHECK(r.container.read("edits/1/manifest.toml") == "title = \"A run\"\n");
  // who and when, filled in
  const auto& mark = r.manifest().at("edit").items().at(0);
  CHECK(mark.at("app").as_string() == "script");
  CHECK((mark.at("by").as_string() == "unknown" || mark.at("by").as_string().find('@') != std::string::npos));
  CHECK(mark.at("at").as_string().ends_with("Z"));
}

TEST_CASE("pbr: a saved file written again is not held up by a folder a stopped write left", "[pbr][edit]") {
  TempDir tmp;
  for (const auto form : {pbr::Form::zip, pbr::Form::folder}) {
    DYNAMIC_SECTION((form == pbr::Form::zip ? "zip" : "folder")) {
      const fs::path file = tmp.path / "a.pbr";
      write_small(file, form);
      fs::create_directories(tmp.path / ".a.pbr.writing");  // a run of the same name that stopped
      fs::permissions(file, fs::perms::owner_all, fs::perm_options::replace);
      pbr::ResultsPatch patch;
      patch.title = "Kept";
      CHECK(pbr::patch_results(file, file, patch, {}, form) == 1);
      CHECK(pbr::Results::open(file).manifest().at("title").as_string() == "Kept");
      CHECK(fs::is_directory(file) == (form == pbr::Form::folder));
      CHECK(fs::status(file).permissions() == fs::perms::owner_all);  // who may read it stays
      CHECK(hidden_in(tmp.path) == std::vector<std::string>{".a.pbr.writing"});  // the stopped run's is left alone
    }
  }
}

TEST_CASE("pbr: a file still being written is not changed", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  pbr::Value m;
  m.set("created", pbr::Value::datetime("2026-12-09T14:42:09Z"));
  pbr::Value results;
  results.set("signal", pbr::Value::array());
  m.set("results", results);
  pbr::ResultsWriter w(tmp.path / "run.pbr", m);
  pbr::ResultsPatch patch;
  patch.title = "No";
  CHECK_THROWS_AS(pbr::patch_results(tmp.path / ".run.pbr.writing", tmp.path / "b.pbr", patch), pbr::Error);
  CHECK(!fs::exists(tmp.path / "b.pbr"));
  w.abort();
}

TEST_CASE("pbr: a subset that keeps everything is a copy, with no mark of its own", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr", copy = tmp.path / "b.pbr";
  write_small(file);
  pbr::ResultsPatch patch;
  patch.title = "Kept";
  pbr::patch_results(file, file, patch);
  pbr::subset_results(file, copy, {.signals = std::vector<std::string>{"x", "v"}, .drop_parameters = {"setting"}});
  const auto r = pbr::Results::open(copy);
  CHECK(pbr::marks(r.manifest()).size() == 1);
  CHECK(r.container.has("edits/1.ndjson"));
  CHECK(r.manifest().at("edit").items().at(0).contains("undo"));
  CHECK(r.manifest().at("created").as_string() == "2026-12-09T14:42:09Z");
  // one signal left out: its own mark, and what the earlier one replaced is gone
  const fs::path some = tmp.path / "c.pbr";
  pbr::subset_results(file, some, {.signals = std::vector<std::string>{"x"}});
  const auto s = pbr::Results::open(some);
  const auto marks = pbr::marks(s.manifest());
  REQUIRE(marks.size() == 2);
  CHECK(marks[1].what == "subset");
  CHECK(pbr::edited(marks));
  CHECK(marks[1].entry->at("summary").as_string() == "Subset of a.pbr: x");
  CHECK(!marks[1].entry->contains("spans"));
  CHECK(!s.manifest().at("edit").items().at(0).contains("undo"));
  CHECK(!s.container.has("edits/1.ndjson"));
  CHECK(s.parameters().size() == 1);
}

namespace {

// One edit of `file` in place, by the same person each time.
int edit(const fs::path& file, std::vector<pbr::ResultsOp> ops, const std::string& summary = {}) {
  return pbr::edit_results(file, file, {.ops = std::move(ops), .summary = summary},
                           by("articula", "a@one", "2026-12-14T10:00:00Z"));
}

const pbr::Value& mark_of(const pbr::Results& r, std::size_t n) { return r.manifest().at("edit").items().at(n - 1); }

std::vector<std::string> strings_of(const pbr::Value& list) {
  std::vector<std::string> out;
  for (const auto& v : list.items()) out.push_back(v.as_string());
  return out;
}

int undo(const fs::path& file, int mark = 0) {
  return pbr::undo_results(file, file, mark, by("articula", "a@one", "2026-12-14T11:00:00Z"));
}

// What a file holds apart from its history: every part an edit can change, and the manifest less the marks.
struct Holds {
  std::map<std::string, std::string> parts;
  pbr::Value manifest;
  bool operator==(const Holds&) const = default;
};

Holds holds(const fs::path& file) {
  const auto r = pbr::Results::open(file);
  Holds h{{}, r.manifest()};
  for (const auto* key : {"edit", "part", "version", "kind_version"}) h.manifest.erase(key);
  for (const auto& [path, part] : r.container.parts)
    if (!path.starts_with("edits/")) h.parts[path] = r.container.read(path);
  return h;
}

}  // namespace

TEST_CASE("pbr: an edit keeps what it replaced, in the reverse order of its ops", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);  // t 0, 0.5, 1, 1.5; x 0..3; v 0, 2, 4, 6; k = 2

  // a value for every row of a time range, one row deleted, a parameter
  CHECK(edit(file, {pbr::SetCells{.table = "main", .column = "x", .at = {.range = std::pair{0.5, 1.0}}, .value = 9.0},
                    pbr::DeleteRows{.table = "main", .at = {.rows = {0}}},
                    pbr::SetParameter{.name = "k", .value = 3.5}}) == 1);
  {
    const auto r = pbr::Results::open(file);
    CHECK(mark_of(r, 1).at("what").as_string() == "data");
    CHECK(mark_of(r, 1).at("summary").as_string() == "Set 2 values of x; Deleted 1 row of main; Set parameter k");
    CHECK(strings_of(mark_of(r, 1).at("parts")) == std::vector<std::string>{"parameters.csv", "tables/main.csv"});
    CHECK(mark_of(r, 1).at("spans").items().at(0).at("from").as_double() == 0.0);  // the deleted row's t too
    CHECK(mark_of(r, 1).at("spans").items().at(0).at("to").as_double() == 1.0);
    CHECK(r.table("main")->at("rows").as_int() == 3);
    CHECK(r.parameters().at(0).value == pbr::Datum(std::string("3.5")));
    CHECK(r.container.read("edits/1.ndjson") ==
          "{\"do\":\"cells\",\"part\":\"parameters.csv\",\"column\":\"value\",\"rows\":[0],\"was\":[\"2\"]}\n"
          "{\"do\":\"rows\",\"part\":\"tables/main.csv\",\"at\":[0],\"rows\":[[\"0\",\"0\",\"0\"]]}\n"
          "{\"do\":\"cells\",\"part\":\"tables/main.csv\",\"column\":\"x\",\"rows\":[1,2],\"was\":[\"1\",\"2\"]}\n"
          "{\"do\":\"manifest\",\"from\":\"edits/1/manifest.toml\"}\n");
    for (const auto& [part, status] : r.check()) CHECK(status == "ok");
  }

  // a signal added and another removed: every row changes
  pbr::Value w;
  w.set("id", "w");
  w.set("shape", pbr::Value::array({pbr::Value(std::int64_t{2})}));
  CHECK(edit(file, {pbr::AddSignal{.table = "main", .signal = w, .values = {{1.0, 2.0}, {3.0, {}}, {5.0, 6.0}}},
                    pbr::RemoveSignal{.signal = "v"}}) == 2);
  {
    const auto r = pbr::Results::open(file);
    CHECK(mark_of(r, 2).at("what").as_string() == "data");
    CHECK(mark_of(r, 2).at("summary").as_string() == "Added signal w; Removed signal v");
    const auto columns = r.columns("main");
    REQUIRE(columns.size() == 4);
    CHECK(columns[2].id == "w[1]");
    CHECK(columns[3].values[1] == pbr::Datum());
    CHECK(r.container.read("edits/2.ndjson") ==
          "{\"do\":\"column\",\"part\":\"tables/main.csv\",\"column\":\"v\",\"at\":2,\"was\":[\"2\",\"4\",\"6\"]}\n"
          "{\"do\":\"drop\",\"part\":\"tables/main.csv\",\"column\":\"w[2]\"}\n"
          "{\"do\":\"drop\",\"part\":\"tables/main.csv\",\"column\":\"w[1]\"}\n"
          "{\"do\":\"manifest\",\"from\":\"edits/2/manifest.toml\"}\n");
    CHECK(mark_of(r, 2).at("spans").items().at(0).at("from").as_double() == 0.5);
    for (const auto& [part, status] : r.check()) CHECK(status == "ok");
  }

  // a unit is data with no part changed; three rows in a row are written as a run
  CHECK(edit(file, {pbr::SetSignal{.signal = "x", .unit = "mm"}}) == 3);
  CHECK(edit(file, {pbr::ClearCells{.table = "main", .column = "x", .at = {.rows = {2, 0, 1}}}}, "Gap") == 4);
  const auto r = pbr::Results::open(file);
  CHECK(mark_of(r, 3).at("what").as_string() == "data");
  CHECK(mark_of(r, 3).at("summary").as_string() == "Changed unit of x");
  CHECK(!mark_of(r, 3).contains("parts"));
  CHECK(!mark_of(r, 3).contains("spans"));
  CHECK(mark_of(r, 4).at("summary").as_string() == "Gap");
  CHECK(r.container.read("edits/4.ndjson") ==
        "{\"do\":\"cells\",\"part\":\"tables/main.csv\",\"column\":\"x\",\"rows\":[[0,2]],\"was\":[\"9\",\"9\",\"3\"]}\n");
  CHECK(hidden_in(tmp.path).empty());
}

TEST_CASE("pbr: an extra part and a signal's name are quiet edits", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  CHECK(edit(file, {pbr::PutPart{.path = "notes/spike.md", .type = "text/markdown", .role = "note", .text = "one\n"}}) == 1);
  CHECK(edit(file, {pbr::PutPart{.path = "notes/spike.md", .type = "text/markdown", .role = "note", .text = "two\n"}}) == 2);
  const std::string twice = slurp(file);  // put again as it is: nothing changes
  CHECK(edit(file, {pbr::PutPart{.path = "notes/spike.md", .type = "text/markdown", .role = "note", .text = "two\n"}}) == 0);
  CHECK(slurp(file) == twice);
  CHECK(edit(file, {pbr::RemovePart{.path = "notes/spike.md"}}) == 3);
  {
    const auto r = pbr::Results::open(file);
    CHECK(mark_of(r, 1).at("what").as_string() == "parts");
    CHECK(mark_of(r, 1).at("summary").as_string() == "Added part notes/spike.md");
    CHECK(strings_of(mark_of(r, 1).at("before")) == std::vector<std::string>{""});
    CHECK(mark_of(r, 2).at("summary").as_string() == "Replaced part notes/spike.md");
    CHECK(mark_of(r, 3).at("summary").as_string() == "Removed part notes/spike.md");
    CHECK(strings_of(mark_of(r, 3).at("after")) == std::vector<std::string>{""});
    CHECK(!r.container.has("notes/spike.md"));
    CHECK(r.container.read("edits/2/notes/spike.md") == "one\n");
    CHECK(r.container.read("edits/3/notes/spike.md") == "two\n");
    CHECK(r.container.read("edits/1.ndjson") == "{\"do\":\"remove\",\"part\":\"notes/spike.md\"}\n");
    CHECK(r.container.read("edits/3.ndjson") ==
          "{\"do\":\"put\",\"part\":\"notes/spike.md\",\"from\":\"edits/3/notes/spike.md\","
          "\"type\":\"text/markdown\",\"role\":\"note\"}\n");
    CHECK(!pbr::edited(pbr::marks(r.manifest())));
  }
  // a name is a meta mark, one with a title changed just before by the same person
  pbr::ResultsPatch patch;
  patch.title = "Kept";
  CHECK(pbr::patch_results(file, file, patch, by("articula", "a@one", "2026-12-14T09:00:00Z")) == 4);
  CHECK(edit(file, {pbr::SetSignal{.signal = "x", .name = "Position"}}) == 4);
  const auto r = pbr::Results::open(file);
  CHECK(mark_of(r, 4).at("summary").as_string() == "Changed title, name of x");
  CHECK(r.container.read("edits/4/manifest.toml").starts_with("title = \"A run\"\n\n[[results.signal]]\n"));
  CHECK(r.signal("x")->at("name").as_string() == "Position");
}

TEST_CASE("pbr: an edit that can't apply, or changes nothing, writes nothing", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  const std::string before = slurp(file);
  const pbr::RowSelection first{.rows = {0}};
  pbr::Value x;
  x.set("id", "x");
  pbr::Value labelled;  // one label for two elements
  labelled.set("id", "w");
  labelled.set("shape", pbr::Value::array({pbr::Value(std::int64_t{2})}));
  labelled.set("labels", pbr::Value::array({pbr::Value("a")}));
  const pbr::SetCells fine{.table = "main", .column = "x", .at = first, .value = 5.0};
  const std::vector<pbr::ResultsOp> wrong = {
      pbr::SetCells{.table = "main", .column = "t", .at = first, .value = 1.0},
      pbr::SetCells{.table = "main", .column = "y", .at = first, .value = 1.0},
      pbr::SetCells{.table = "other", .column = "x", .at = first, .value = 1.0},
      pbr::SetCells{.table = "main", .column = "x", .at = {.rows = {4}}, .value = 1.0},
      pbr::SetCells{.table = "main", .column = "x", .at = {.rows = {1, 1}}, .value = 1.0},
      pbr::SetCells{.table = "main", .column = "x", .at = {.range = std::pair{5.0, 6.0}}, .value = 1.0},
      pbr::SetCells{.table = "main", .column = "x", .at = first, .values = {1.0, 2.0}},
      pbr::SetCells{.table = "main", .column = "x", .at = first},
      pbr::SetCells{.table = "main", .column = "x", .at = first, .value = std::string("text")},
      pbr::AddSignal{.table = "main", .signal = x, .values = {{1.0}, {1.0}, {1.0}, {1.0}}},
      pbr::AddSignal{.table = "main", .signal = labelled, .values = {{1.0, 1.0}, {1.0, 1.0}, {1.0, 1.0}, {1.0, 1.0}}},
      pbr::RemoveSignal{.signal = "y"},
      pbr::SetParameter{.name = "none", .value = 1.0},
      pbr::PutPart{.path = "tables/main.csv", .type = "text/csv", .role = "note", .text = ""},
      pbr::PutPart{.path = "edits/1.ndjson", .type = "text/plain", .role = "note", .text = ""},
      pbr::PutPart{.path = "notes/a.md", .type = "text/markdown", .role = "table", .text = ""},
      pbr::RemovePart{.path = "parameters.csv"},
  };
  for (std::size_t i = 0; i < wrong.size(); ++i) {
    INFO("op " << i);
    CHECK_THROWS_AS(edit(file, {fine, wrong[i]}), pbr::Invalid);
  }
  CHECK(edit(file, {pbr::SetCells{.table = "main", .column = "x", .at = first, .value = 0.0}}) == 0);
  CHECK(edit(file, {pbr::SetSignal{.signal = "x", .unit = ""}}) == 0);
  CHECK(edit(file, {}) == 0);
  CHECK(slurp(file) == before);
  CHECK(hidden_in(tmp.path).empty());
}

TEST_CASE("pbr: some of a results file, its signals and its time, the rest kept as it was", "[pbr]") {
  TempDir tmp;
  const fs::path whole = tmp.path / "whole.pbr";
  pbr::Value m;
  m.set("created", pbr::Value::datetime("2026-12-09T14:42:09Z"));
  m.set("title", "A run");
  pbr::Value results;
  pbr::Value ctrl;
  ctrl.set("id", "ctrl");
  ctrl.set("kind", "changes");
  results.set("table", pbr::Value::array({ctrl}));
  const auto signal = [](const std::string& id, const std::string& table, int width = 0) {
    pbr::Value s;
    s.set("id", id);
    s.set("table", table);
    if (width) s.set("shape", pbr::Value::array({pbr::Value(std::int64_t{width})}));
    return s;
  };
  results.set("signal", pbr::Value::array({signal("x", "main"), signal("v", "main", 2), signal("u", "ctrl")}));
  pbr::Value view;
  view.set("name", "both");
  view.set("signals", pbr::Value::array({pbr::Value("x"), pbr::Value("u")}));
  pbr::Value only_u;
  only_u.set("name", "u alone");
  only_u.set("signals", pbr::Value::array({pbr::Value("u")}));
  results.set("view", pbr::Value::array({view, only_u}));
  pbr::Value finished;
  finished.set("status", "finished");
  results.set("run", finished);
  m.set("results", results);
  {
    pbr::ResultsWriter w(whole, m);
    auto& main = w.open_table("main", {"t", "x", "v[1]", "v[2]"});
    for (int i = 0; i <= 8; ++i) main.append({i * 0.25, i * 1.0, -0.0, std::numeric_limits<double>::quiet_NaN()});
    auto& changes = w.open_table("ctrl", {"t", "u"});
    changes.append({0.0, 1.0});
    changes.append({0.3, 2.0});
    changes.append({0.8, 3.0});
    changes.append({1.5, 4.0});
    w.events({{.t = 0.25, .kind = "monitor", .name = "a"},
              {.t = 0.75, .kind = "monitor", .name = "b"},
              {.kind = "note", .name = "untimed"},
              {.t = 2.0, .kind = "stop", .name = "run-1", .value = std::string("finished")}});
    w.parameters({{.kind = "variable", .name = "k", .value = 2.0},
                  {.kind = "prop", .name = "mass", .value = 1.5},
                  {.kind = "setting", .name = "dt", .value = 0.25}});
    w.add("extensions/other/kept.txt", "an app's own\n", "text/plain", "extension");
    w.close();
  }

  SECTION("some signals: a table none of them is on goes, a dropped signal's columns go, the views follow") {
    const fs::path some = tmp.path / "some.pbr";
    pbr::subset_results(whole, some, {.signals = std::vector<std::string>{"x"}});
    const auto r = pbr::Results::open(some);
    REQUIRE(r.tables.size() == 1);
    CHECK(r.tables[0]->string_or("id") == "main");
    CHECK(r.table("main")->at("rows").as_int() == 9);
    REQUIRE(r.signals.size() == 1);
    CHECK(r.signals[0]->string_or("id") == "x");
    const auto cols = r.columns("main");
    REQUIRE(cols.size() == 2);
    CHECK(cols[1].id == "x");
    CHECK(!r.container.parts.contains("tables/ctrl.csv"));
    const auto& views = r.manifest().at("results").at("view");
    REQUIRE(views.size() == 1);
    CHECK(views.items()[0].at("signals").size() == 1);
    CHECK(r.manifest().at("title").as_string() == "A run");
    CHECK(r.container.read("extensions/other/kept.txt") == "an app's own\n");
    CHECK(r.parameters().size() == 3);
    for (const auto& [p, status] : r.check()) CHECK(status == "ok");
  }

  SECTION("the parameters left out, part and all") {
    const fs::path bare = tmp.path / "bare.pbr";
    pbr::subset_results(whole, bare, {.parameters = false});
    const auto r = pbr::Results::open(bare);
    CHECK(!r.container.has("parameters.csv"));
    CHECK(r.manifest().at("edit").items().at(0).at("summary").as_string() ==
          "Subset of whole.pbr: x, v, u; no parameters");
  }

  SECTION("a time range, and parameters' kinds left out") {
    const fs::path part = tmp.path / "part.pbr";
    pbr::subset_results(whole, part, {.range = std::pair{0.5, 1.0}, .drop_parameters = {"variable", "prop"}});
    const auto r = pbr::Results::open(part);
    const auto x = r.series("x");
    REQUIRE(x.t.size() == 3);
    CHECK(x.t.front() == 0.5);
    CHECK(x.t.back() == 1.0);
    const auto v = r.series("v");
    CHECK(bits(std::get<double>(v.value[0][0])) == "8000000000000000");
    CHECK(std::isnan(std::get<double>(v.value[0][1])));
    // a changes table keeps the value at the range's start: its last row before it
    const auto u = r.series("u");
    REQUIRE(u.t.size() == 2);
    CHECK(u.t[0] == 0.3);
    CHECK(u.t[1] == 0.8);
    CHECK(r.table("ctrl")->at("rows").as_int() == 2);
    const auto events = r.events();
    // the run's stop is kept outside the range: it says how the run ended
    REQUIRE(events.size() == 3);
    CHECK(events[0].name == "b");
    CHECK(events[1].name == "untimed");
    CHECK(events[2].kind == "stop");
    const auto params = r.parameters();
    REQUIRE(params.size() == 1);
    CHECK(params[0].kind == "setting");
    const auto& mark = r.manifest().at("edit").items().at(0);
    CHECK(mark.at("summary").as_string() == "Subset of whole.pbr: x, v, u; t 0.5 to 1; fewer parameters");
    const auto& run = r.manifest().at("results").at("run");
    CHECK(run.at("start").as_double() == 0.5);
    CHECK(run.at("stop").as_double() == 1.0);
    CHECK(r.manifest().at("results").at("view").size() == 2);
    for (const auto& [p, status] : r.check()) CHECK(status == "ok");
  }
}

namespace {

// The results kind as the library held it in code before the kinds registry (1.0, simplicial engine/pbr at bf8b1fd):
// every 1.0 fixture's manifest must still write byte for byte as before.
const std::map<pbr::KeyPath, std::vector<std::string>> kResultsKeysBefore = {
    {{"results"}, {"model", "guaranteed", "reference", "tolerance", "run", "solver", "table", "signal", "view"}},
    {{"results", "tolerance"}, {"rtol", "atol"}},
    {{"results", "run"}, {"id", "status", "started", "finished", "start", "stop"}},
    {{"results", "solver"}, {"name", "rtol", "atol", "dt", "max_step"}},
    {{"results", "table"}, {"id", "part", "kind", "unit", "dt", "rows"}},
    {{"results", "signal"},
     {"id", "table", "name", "unit", "display_unit", "path", "description", "type", "interpolation", "shape",
      "tolerance"}},
    {{"results", "signal", "tolerance"}, {"rtol", "atol"}},
    {{"results", "view"}, {"name", "mode", "signals", "x", "y", "cursors", "display_units", "hidden"}},
};

// Results 1.1 (paperboat#597): adds labels and start_date to [[results.signal]].
const std::map<pbr::KeyPath, std::vector<std::string>> kResultsKeys11 = {
    {{"results"}, {"model", "guaranteed", "reference", "tolerance", "run", "solver", "table", "signal", "view"}},
    {{"results", "tolerance"}, {"rtol", "atol"}},
    {{"results", "run"}, {"id", "status", "started", "finished", "start", "stop"}},
    {{"results", "solver"}, {"name", "rtol", "atol", "dt", "max_step"}},
    {{"results", "table"}, {"id", "part", "kind", "unit", "dt", "rows"}},
    {{"results", "signal"},
     {"id", "table", "name", "unit", "display_unit", "path", "description", "type", "interpolation", "shape", "labels",
      "start_date", "tolerance"}},
    {{"results", "signal", "tolerance"}, {"rtol", "atol"}},
    {{"results", "view"}, {"name", "mode", "signals", "x", "y", "cursors", "display_units", "hidden"}},
};

}  // namespace

TEST_CASE("pbr: the results kind comes from the kinds registry, as results 1.1", "[pbr][kinds]") {
  const pbr::Kind* k = pbr::find_kind("results");
  REQUIRE(k);
  CHECK(k->name == "results");
  CHECK(k->major == 1);
  CHECK(k->minor == 1);
  CHECK(k->roles == std::set<std::string>{"table", "events", "parameters"});
  CHECK(k->primary_roles == std::set<std::string>{"flow", "model", "script", "cell"});
  CHECK(k->keys == kResultsKeys11);
  CHECK(k->inline_keys == std::set<std::string>{"tolerance"});
  CHECK(k->unknown);
  CHECK(pbr::find_kind("station") == nullptr);  // listed in the registry by its own plan, not yet here
  CHECK(pbr::find_kind("") == nullptr);

  // what is embedded is the registry's file as it is in docs/pbr/kinds
  const pbr::Kind on_disk = pbr::parse_kind(slurp(fs::path(PBR_KINDS) / "results.toml"));
  CHECK(on_disk.keys == k->keys);
  CHECK(on_disk.roles == k->roles);
  CHECK(on_disk.inline_keys == k->inline_keys);
}

TEST_CASE("pbr: every 1.0 fixture's manifest is written byte for byte as with the 1.0 table before", "[pbr][kinds]") {
  pbr::Kind before = *pbr::find_kind("results");
  before.keys = kResultsKeysBefore;
  before.inline_keys = {"tolerance"};
  int n = 0;
  for (const auto& group : {"read", "write"})
    for (const auto& [name, c] : cases(group)) {
      const fs::path manifest = c / "folder" / "manifest.toml";
      if (!fs::exists(manifest)) continue;
      pbr::Value m;
      try {
        m = pbr::parse_manifest(slurp(manifest));
      } catch (const pbr::Error&) {
        continue;  // a case a reader refuses
      }
      if (m.string_or("kind") != "results" || m.string_or("kind_version") != "1.0") continue;
      INFO(group << "/" << name);
      CHECK(pbr::dump_manifest(m, pbr::find_kind("results")) == pbr::dump_manifest(m, &before));
      ++n;
    }
  CHECK(n > 20);
}

TEST_CASE("pbr: event columns and signal keys must agree with the declared results version", "[pbr]") {
  TempDir tmp;
  const auto target = tmp.path / "events.pbr";
  pbr::Value m;
  m.set("kind_version", "1.0");
  const std::vector<pbr::Event> events = {{.t = 0.0, .kind = "mode", .name = "start", .signal = "x"}};

  SECTION("an explicit 1.0 cannot include a signal column") {
    pbr::ResultsWriter w(target, m);
    w.table("main", {{"t", {0.0}}, {"x", {1.0}}});
    CHECK_THROWS_WITH(w.events(events), Catch::Matchers::ContainsSubstring("kind_version"));
    w.abort();
    CHECK_FALSE(fs::exists(target));
  }
  SECTION("an explicit 1.0 cannot include labels or a start date") {
    for (const auto& attrs : {"shape = [1]\nlabels = [\"a\"]", "start_date = 2026-12-14T09:00:00Z"}) {
      m.set("results", pbr::parse_manifest(std::string("[[signal]]\nid = \"x\"\ntable = \"main\"\n") + attrs));
      CHECK_THROWS_WITH(pbr::ResultsWriter(target, m), Catch::Matchers::ContainsSubstring("kind_version"));
    }
  }
  SECTION("signal metadata added after opening the writer is checked at close") {
    pbr::ResultsWriter w(target, m);
    w.table("main", {{"t", {0.0}}, {"x", {1.0}}});
    w.manifest().find("results")->find("signal")->items().front().set("start_date", pbr::Value::datetime("2026-12-14T09:00:00Z"));
    CHECK_THROWS_WITH(w.close(), Catch::Matchers::ContainsSubstring("kind_version"));
    w.abort();
  }
  SECTION("an empty event list stays 1.0") {
    pbr::ResultsWriter w(target, m);
    w.table("main", {{"t", {0.0}}, {"x", {1.0}}});
    w.events({});
    w.close();
    const auto r = pbr::Results::open(target);
    CHECK(r.container.kind_version == "1.0");
    CHECK(r.container.read("events.csv") == "t,kind,name,value,note\n");
    CHECK(r.events().empty());
  }
  SECTION("a signal event alone selects 1.1 or agrees with an explicit 1.1") {
    SECTION("implicit") { m = pbr::Value{}; }
    SECTION("explicit") { m.set("kind_version", "1.1"); }
    pbr::ResultsWriter w(target, m);
    w.table("main", {{"t", {0.0}}, {"x", {1.0}}});
    w.events(events);
    CHECK(pbr::Results::open(tmp.path / ".events.pbr.writing").container.kind_version == "1.1");
    w.close();
    const auto r = pbr::Results::open(target);
    CHECK(r.container.kind_version == "1.1");
    CHECK(r.container.read("events.csv") == "t,kind,name,value,note,signal\n0,mode,start,,,x\n");
  }
}

TEST_CASE("pbr: a signal column that comes late reaches the events already written", "[pbr]") {
  TempDir tmp;
  const fs::path target = tmp.path / "events.pbr";
  pbr::ResultsWriter w(target, pbr::Value{});
  w.table("main", {{"t", {0.0}}, {"x", {1.0}}});
  // what a cell may be: missing, empty, and text with the dialect's own characters
  w.events({{.t = 0.5, .kind = "mode", .name = "a,b", .value = "", .note = "said \"go\"\nthen stopped"}});
  w.events({{.kind = "monitor"}});
  w.events({{.t = 1, .kind = "mode", .name = "c", .signal = std::string("x")}});
  w.events({{.t = 2, .kind = "mode", .name = "d"}});
  w.close();
  const auto r = pbr::Results::open(target);
  CHECK(r.container.read("events.csv") ==
        "t,kind,name,value,note,signal\n"
        "0.5,mode,\"a,b\",\"\",\"said \"\"go\"\"\nthen stopped\",\n"
        ",monitor,,,,\n"
        "1,mode,c,,,x\n"
        "2,mode,d,,,\n");
  CHECK(r.check().at("events.csv") == "ok");
  CHECK(std::distance(fs::directory_iterator(tmp.path), fs::directory_iterator{}) == 1);  // nothing left beside it
}

TEST_CASE("pbr: results 1.1 lowest kind_version, canonical signal key order and subset per-signal events", "[pbr]") {
  TempDir tmp;

  // plain 1.0 stays kind_version 1.0 and omits events.csv's signal column
  {
    const fs::path f = tmp.path / "plain.pbr";
    pbr::Value m;
    m.set("created", pbr::Value::datetime("2026-12-14T09:00:00Z"));
    pbr::ResultsWriter w(f, m);
    w.table("main", {{"t", {0.0, 1.0}}, {"x", {1.0, 2.0}}});
    w.events({{.t = 0.5, .kind = "mode", .name = "a"}});
    w.close();
    const auto r = pbr::Results::open(f);
    CHECK(r.container.kind_version == "1.0");
    CHECK(r.container.csv("events.csv").header() == std::vector<std::string>{"t", "kind", "name", "value", "note"});
  }

  // 1.1 features (start_date, labels, per-signal events) raise kind_version to 1.1, keep canonical key order,
  // and subset drops per-signal events of dropped signals while keeping run-wide events
  const fs::path f11 = tmp.path / "series.pbr";
  {
    pbr::Value m;
    m.set("created", pbr::Value::datetime("2026-12-14T09:00:00Z"));
    pbr::Value sig1;
    sig1.set("id", "pos");
    sig1.set("table", "main");
    sig1.set("tolerance", [] {
      pbr::Value t;
      t.set("atol", 1e-9);
      return t;
    }());
    sig1.set("start_date", pbr::Value::datetime("2026-12-14T09:00:00Z"));
    sig1.set("labels", pbr::Value::array({pbr::Value("x"), pbr::Value("y")}));
    sig1.set("shape", pbr::Value::array({pbr::Value(std::int64_t{2})}));
    pbr::Value sig2;
    sig2.set("id", "u");
    sig2.set("table", "main");
    pbr::Value res;
    res.set("signal", pbr::Value::array({sig1, sig2}));
    m.set("results", res);

    pbr::ResultsWriter w(f11, m);
    w.table("main", {{"t", {0.0, 1.0}}, {"pos[1]", {0.0, 1.0}}, {"pos[2]", {2.0, 3.0}}, {"u", {0.0, 5.0}}});
    w.events({{.t = 0.25, .kind = "mode", .name = "step", .signal = std::string("u")},
              {.t = 0.5, .kind = "crossing", .name = "hit", .signal = std::string("pos")},
              {.t = 1.0, .kind = "stop", .name = "stop"}});
    w.close();
  }
  const auto r11 = pbr::Results::open(f11);
  CHECK(r11.container.kind_version == "1.1");
  CHECK(r11.unknown().empty());
  const std::string mtext = r11.container.read("manifest.toml");
  CHECK(mtext.find("shape = [2]\nlabels = [\"x\", \"y\"]\nstart_date = 2026-12-14T09:00:00Z\ntolerance = { atol = 1e-9 }\n") !=
        std::string::npos);

  const fs::path sub = tmp.path / "sub.pbr";
  pbr::subset_results(f11, sub, {.signals = std::vector<std::string>{"pos"}});
  const auto rs = pbr::Results::open(sub);
  const auto ev = rs.events();
  REQUIRE(ev.size() == 2);
  CHECK(ev[0].name == "hit");
  CHECK(ev[0].signal == "pos");
  CHECK(ev[1].name == "stop");
  CHECK(!ev[1].signal.has_value());
}

TEST_CASE("pbr: a kind's file that breaks its shape is refused", "[pbr][kinds]") {
  CHECK_THROWS_AS(pbr::parse_kind("kind_version = \"1.0\"\n"), pbr::Error);
  CHECK_THROWS_AS(pbr::parse_kind("kind = \"x\"\nkind_version = \"1\"\n"), pbr::Error);
  CHECK_THROWS_AS(pbr::parse_kind("kind = \"x\"\nkind_version = \"1.0\"\nroles = \"table\"\n"), pbr::Error);
  CHECK_THROWS_AS(pbr::parse_kind("kind = \"x\"\nkind_version = \"1.0\"\n[layout]\n\"y.z\" = [\"a\"]\n"), pbr::Error);
  const pbr::Kind k = pbr::parse_kind("kind = \"x\"\nkind_version = \"2.3\"\n[layout]\nx = [\"a\", \"b\"]\n\"x.c\" = [\"d\"]\n");
  CHECK(k.major == 2);
  CHECK(k.minor == 3);
  CHECK(k.keys.at({"x"}) == std::vector<std::string>{"a", "b"});
  CHECK(k.keys.at({"x", "c"}) == std::vector<std::string>{"d"});
  CHECK(!k.unknown);  // a kind the library has no reader of
}

// pbr-fuzz's input (pb#614, run 49453440034): a Zip64 end record puts the central directory at 512, 2^64 - 80 bytes
// long. 512 + that wraps to 432, under the file's 980 bytes, and the reader made a string of 2^64 - 80 bytes:
// std::length_error, and whatever opened the file aborted. It is refused, as a zip whose directory isn't in it.
TEST_CASE("pbr: a zip whose central directory's size wraps past 2^64 is refused, never read (pb#614)", "[pbr]") {
  const fs::path f = fs::path(PBR_REGRESSIONS) / "zip-directory-size-wraps.pbr";
  REQUIRE(fs::file_size(f) == 980);
  CHECK_THROWS_MATCHES(pbr::Container::open(f), pbr::Error,
                       Catch::Matchers::MessageMatches(Catch::Matchers::ContainsSubstring("its central directory is past its end")));
}

// Found by reading the code (pb#618): the directory's last entry has a 4-byte extra field, Zip64's (id 1), that says it
// is 24 bytes long, and the entry's size is 0xFFFFFFFF, so a reader that went by that length read the size's 8 bytes
// past the end of the directory. An extra field that runs past its own end is a broken directory, as Python's zipfile
// says too ("Corrupt extra field").
TEST_CASE("pbr: a zip whose Zip64 extra field runs past its end is refused, never read past (pb#618)", "[pbr]") {
  const fs::path f = fs::path(PBR_REGRESSIONS) / "zip-extra-field-past-end.pbr";
  REQUIRE(fs::file_size(f) == 104);
  CHECK_THROWS_MATCHES(pbr::Container::open(f), pbr::Error,
                       Catch::Matchers::MessageMatches(Catch::Matchers::ContainsSubstring("a broken central directory")));
}

TEST_CASE("pbr: a large table is zipped for speed, a smaller one and other parts at the default level (#1154)", "[pbr]") {
  TempDir tmp;
  const auto table = [](std::size_t bytes) {  // values that come again far apart: the default level finds them, level 1 few
    std::mt19937_64 random(7);
    std::vector<std::string> values(600);
    for (auto& v : values) v = "," + std::to_string(random() % 1'000'000) + "," + std::to_string(random() % 1'000'000) + "\n";
    std::string csv = "t,x,y\n";
    for (std::size_t i = 0; csv.size() < bytes; ++i) csv += std::to_string(i) + values[random() % values.size()];
    return csv;
  };
  const std::string large = table(std::size_t{5} << 20), small = table(std::size_t{1} << 20);
  const fs::path folder = tmp.path / "folder";
  fs::create_directories(folder / "tables");
  fs::create_directories(folder / "sources");
  for (const auto& [name, bytes] : {std::pair<std::string, std::string>{"manifest.toml", "format = \"paperboat\"\n"},
                                    {"tables/large.csv", large},
                                    {"tables/small.csv", small},
                                    {"sources/large.txt", large}})
    std::ofstream(folder / name, std::ios::binary) << bytes;
  pbr::zip_folder(folder, tmp.path / "a.pbr");
  std::map<std::string, std::uint64_t> packed;
  for (const auto& e : pbr::read_zip_directory(pbr::Beneath::to_read(tmp.path / "a.pbr"))) packed[e.name] = e.compressed;

  // what a level makes of some bytes, as an entry holds them
  const auto at = [](const std::string& data, int level) {
    mz_stream z{};
    REQUIRE(mz_deflateInit2(&z, level, MZ_DEFLATED, -MZ_DEFAULT_WINDOW_BITS, 9, MZ_DEFAULT_STRATEGY) == MZ_OK);
    std::vector<unsigned char> out(data.size() + data.size() / 8 + 1024);
    z.next_in = reinterpret_cast<const unsigned char*>(data.data());
    z.avail_in = static_cast<unsigned>(data.size());
    z.next_out = out.data();
    z.avail_out = static_cast<unsigned>(out.size());
    REQUIRE(mz_deflate(&z, MZ_FINISH) == MZ_STREAM_END);
    const std::uint64_t made = z.total_out;
    mz_deflateEnd(&z);
    return made;
  };
  const auto about = [](std::uint64_t got, std::uint64_t want) { return got > want * 98 / 100 && got < want * 102 / 100; };
  // the data tells the two levels apart
  REQUIRE(at(large, MZ_BEST_SPEED) > at(large, MZ_DEFAULT_LEVEL) * 105 / 100);
  REQUIRE(at(small, MZ_BEST_SPEED) > at(small, MZ_DEFAULT_LEVEL) * 105 / 100);
  CHECK(about(packed.at("tables/large.csv"), at(large, MZ_BEST_SPEED)));
  CHECK(about(packed.at("tables/small.csv"), at(small, MZ_DEFAULT_LEVEL)));
  CHECK(about(packed.at("sources/large.txt"), at(large, MZ_DEFAULT_LEVEL)));
}

TEST_CASE("pbr: undo puts back what each edit replaced, and undoing the undo makes it again", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);

  pbr::Value w;
  w.set("id", "w");
  w.set("shape", pbr::Value::array({pbr::Value(std::int64_t{2})}));
  const std::vector<std::vector<pbr::ResultsOp>> edits = {
      // cells by time range, rows deleted on both sides of a kept one, a parameter
      {pbr::SetCells{.table = "main", .column = "x", .at = {.range = std::pair{0.5, 1.0}}, .value = 9.0},
       pbr::DeleteRows{.table = "main", .at = {.rows = {0, 2}}}, pbr::SetParameter{.name = "k", .value = 3.5}},
      // a vector added, a signal removed
      {pbr::AddSignal{.table = "main", .signal = w, .values = {{1.0, 2.0}, {3.0, {}}}},
       pbr::RemoveSignal{.signal = "v"}},
      {pbr::SetSignal{.signal = "x", .unit = "mm", .description = "where it is"}},
      {pbr::PutPart{.path = "notes/a.md", .type = "text/markdown", .role = "note", .text = "one\n"}},
      {pbr::PutPart{.path = "notes/a.md", .type = "text/markdown", .role = "note", .text = "two\n"}},
      {pbr::RemovePart{.path = "notes/a.md"}},
      // every cell of the table: kept whole
      {pbr::SetCells{.table = "main", .column = "x", .at = {.rows = {0, 1}}, .value = 7.0},
       pbr::ClearCells{.table = "main", .column = "w[1]", .at = {.rows = {0, 1}}},
       pbr::ClearCells{.table = "main", .column = "w[2]", .at = {.rows = {0, 1}}}},
      {pbr::DeleteRows{.table = "main", .at = {.rows = {0, 1}}}},
  };

  std::vector<Holds> was;
  for (std::size_t i = 0; i < edits.size(); ++i) {
    INFO("edit " << i);
    was.push_back(holds(file));
    const int made = edit(file, edits[i]);
    const Holds now = holds(file);
    CHECK(!(now == was.back()));

    const int undone = undo(file);
    CHECK(holds(file) == was.back());
    {
      const auto r = pbr::Results::open(file);
      const auto& mark = mark_of(r, static_cast<std::size_t>(undone));
      CHECK(mark.at("what").as_string() == "undo");
      CHECK(mark.at("summary").as_string() == "Undid edit " + std::to_string(made));
      CHECK(mark.at("undoes").as_int() == made);
      CHECK(!pbr::marks(r.manifest())[static_cast<std::size_t>(made - 1)].in_force);
      for (const auto& [part, status] : r.check()) CHECK(status == "ok");
    }

    undo(file, undone);  // a redo
    CHECK(holds(file) == now);
    CHECK(pbr::marks(pbr::Results::open(file).manifest())[static_cast<std::size_t>(made - 1)].undoable);
    for (const auto& [part, status] : pbr::Results::open(file).check()) CHECK(status == "ok");
  }

  // back to the run as it was written, the newest edit first
  for (std::size_t i = edits.size(); i-- > 0;) {
    INFO("edit " << i);
    undo(file);
    CHECK(holds(file) == was[i]);
  }
  CHECK(!pbr::edited(pbr::marks(pbr::Results::open(file).manifest())));
  CHECK_THROWS_AS(undo(file), pbr::Conflict);
  CHECK(hidden_in(tmp.path).empty());
}

TEST_CASE("pbr: a title changed is undone and redone like data", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  const Holds was = holds(file);
  pbr::patch_results(file, file, {.title = "Another", .description = "with one"},
                     by("articula", "a@one", "2026-12-14T10:00:00Z"));
  const Holds now = holds(file);
  const int undone = undo(file);
  CHECK(holds(file) == was);
  undo(file, undone);
  CHECK(holds(file) == now);
}

TEST_CASE("pbr: an undo that is not allowed writes nothing", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file, pbr::Form::folder);
  CHECK_THROWS_AS(undo(file), pbr::Conflict);  // nothing to undo
  const auto set = [&](double x) {
    return pbr::edit_results(file, file, {.ops = {pbr::SetCells{.table = "main", .column = "x", .at = {.rows = {0}}, .value = x}}},
                             by("articula", "a@one", "2026-12-14T10:00:00Z"), pbr::Form::folder);
  };
  const auto back = [&](int mark) {
    return pbr::undo_results(file, file, mark, by("articula", "a@one", "2026-12-14T11:00:00Z"), pbr::Form::folder);
  };
  set(5.0);
  set(6.0);
  const auto unchanged = [&](const auto& attempt) {
    const auto before = files_of(file);
    attempt();
    CHECK(files_of(file) == before);
    CHECK(hidden_in(tmp.path).empty());
  };
  unchanged([&] { CHECK_THROWS_AS(back(1), pbr::Conflict); });  // edit 2 first
  unchanged([&] { CHECK_THROWS_AS(back(3), pbr::Invalid); });
  CHECK(back(2) == 3);
  unchanged([&] { CHECK_THROWS_AS(back(2), pbr::Conflict); });  // undone already
  CHECK(back(1) == 4);
  CHECK(back(4) == 5);                                          // a redo
  unchanged([&] { CHECK_THROWS_AS(back(3), pbr::Conflict); });  // of the newest undo only (container.md 2.8)

  // records this writer can't read
  const fs::path records = file / "edits/5.ndjson";
  const std::string good = slurp(records);
  std::ofstream(records, std::ios::binary) << "{\"do\":\"reshape\",\"part\":\"tables/main.csv\"}\n";
  unchanged([&] { CHECK_THROWS_AS(back(5), pbr::Conflict); });
  for (const char* damaged :
       {"not json\n", "{\"do\":\"cells\"}\n", "{\"do\":\"drop\",\"part\":\"tables/main.csv\",\"column\":\"t\"}\n",
        "{\"do\":\"cells\",\"part\":\"tables/main.csv\",\"column\":\"x\",\"rows\":[[0,1000000000000]],\"was\":[]}\n"}) {
    INFO(damaged);
    std::ofstream(records, std::ios::binary | std::ios::trunc) << damaged;
    unchanged([&] { CHECK_THROWS_AS(back(5), pbr::Error); });
  }
  std::ofstream(records, std::ios::binary | std::ios::trunc) << good;

  // a part changed by a writer that left no mark
  std::ofstream(file / "tables/main.csv", std::ios::binary | std::ios::app) << "2,4,8\n";
  unchanged([&] { CHECK_THROWS_AS(back(5), pbr::Conflict); });
}

TEST_CASE("pbr: a subset has nothing to undo", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr", some = tmp.path / "b.pbr";
  write_small(file);
  edit(file, {pbr::SetCells{.table = "main", .column = "x", .at = {.rows = {0}}, .value = 5.0}});
  pbr::ResultsSubset subset;
  subset.range = std::pair{0.0, 0.5};
  pbr::subset_results(file, some, subset);
  CHECK_THROWS_AS(undo(some), pbr::Conflict);
  CHECK_THROWS_AS(undo(some, 1), pbr::Conflict);  // the source's edit, whose values the subset may not have
}

TEST_CASE("pbr: a signal's key set and set back is not named", "[pbr][edit]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  write_small(file);
  CHECK(edit(file, {pbr::SetSignal{.signal = "x", .name = "A"}, pbr::SetSignal{.signal = "v", .name = "B"},
                    pbr::SetSignal{.signal = "x", .name = ""}, pbr::SetSignal{.signal = "v", .name = "C"}}) == 1);
  CHECK(edit(file, {pbr::SetSignal{.signal = "x", .unit = "m"}, pbr::SetSignal{.signal = "x", .unit = ""}}) == 0);
  CHECK(edit(file, {pbr::SetSignal{.signal = "x", .name = "A"}, pbr::SetCells{.table = "main", .column = "x", .at = {.rows = {0}}, .value = 5.0},
                    pbr::SetSignal{.signal = "x", .name = ""}}) == 2);
  const auto r = pbr::Results::open(file);
  CHECK(mark_of(r, 1).at("summary").as_string() == "Changed name of v");
  CHECK(mark_of(r, 2).at("summary").as_string() == "Set 1 value of x");
}

TEST_CASE("pbr: a long log keeps its first 10 000 lines and its last 1 000, and stays short on disk", "[pbr]") {
  TempDir tmp;
  const auto line = [](int i) {
    return pbr::LogLine{.wall = "2026-12-09T14:42:" + std::to_string(10 + i / 1000) + "Z", .level = "info", .text = "line " + std::to_string(i)};
  };
  const auto written = [&](int lines) {
    const fs::path file = tmp.path / (std::to_string(lines) + ".pbr");
    pbr::ResultsWriter w(file);
    std::size_t most = 0;
    for (int i = 0; i < lines;) {
      std::vector<pbr::LogLine> batch;
      for (int end = std::min(lines, i + 700); i < end; ++i) batch.push_back(line(i));
      w.log(batch);
      most = std::max(most, static_cast<std::size_t>(std::ranges::count(slurp(tmp.path / ("." + file.filename().string() + ".writing") / "log.csv"), '\n')));
    }
    w.close();
    CHECK(most <= 1 + 10'000 + 2'001);
    const auto r = pbr::Results::open(file);
    for (const auto& [part, status] : r.check()) CHECK(status == "ok");
    return r.log();
  };

  const auto whole = written(11'000);
  REQUIRE(whole.size() == 11'000);
  CHECK(whole[10'000].text == "line 10000");

  const auto cut = written(14'500);
  REQUIRE(cut.size() == 11'001);
  CHECK(cut[9'999].text == "line 9999");
  CHECK(cut[10'000].text == "3500 lines left out");
  CHECK(cut[10'000].wall == line(10'000).wall);
  CHECK(!cut[10'000].t);
  CHECK(cut[10'000].level == "info");
  CHECK(cut[10'000].source == "log");
  CHECK(cut[10'001].text == "line 13500");
  CHECK(cut.back().text == "line 14499");
}

TEST_CASE("pbr: keys, tokens and passwords are left out, and the log says so", "[pbr]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  // made of pieces, so that no scanner takes this file for a leak
  const std::string token = std::string("ghp_") + "Example0Example0Example0", model = std::string("sk-") + "proj-Example0Example0Example0",
                    begin = std::string("-----BEGIN ") + "PRIVATE KEY-----", end = std::string("-----END ") + "PRIVATE KEY-----",
                    body = "MIIEvQIBADANBgkqhkiG9w0BAQEFAASC";
  const auto at = [](int second) { return "2026-12-09T14:42:1" + std::to_string(second) + "Z"; };
  const auto said = [&](int second, const std::string& text) {
    return pbr::LogLine{.wall = at(second), .level = "info", .source = "script", .text = text};
  };
  const std::vector<std::string> kept = {"a task-scheduler-of-the-controller-model ran", "token=3 of 8", "if password == nil", "Bearer of news",
                                         "see https://example.org:8080/a@b", "secret=false",
                                         "the npm_config_registry_and_some_other_long_setting_name is set",
                                         "class sk-spinner-wave-rect-1-animation"};

  pbr::Value solver;
  solver.set("name", "Dopri5");
  solver.set("options", "password=hunter2 verbose");
  pbr::Value results, m;
  results.set("solver", solver);
  m.set("results", results);
  pbr::ResultsWriter w(file, m);
  std::vector<pbr::LogLine> lines = {said(0, "no key here")};
  for (const auto& text : kept) lines.push_back(said(0, text));
  lines.push_back(said(1, "cloning with " + token + " now"));
  lines.push_back(said(2, "PGPASSWORD=\"two words\" psql"));
  lines.push_back(said(2, "git clone https://someone:letmein@example.org/x.git"));
  lines.push_back(said(2, "Authorization: Bearer abcdefghij0123456789.xyz"));
  lines.push_back(said(3, begin));
  lines.push_back(said(3, body));
  lines.push_back(said(3, "another block's output, in between"));
  w.log(lines);
  w.log({said(4, body), said(4, end), said(4, "after the key")});  // the key goes on into the next batch
  w.parameters({{.kind = "setting", .name = "llm.api_key", .value = std::string("anything at all")},
                {.kind = "setting", .name = "note", .value = "use " + model}});
  w.parameters({{.kind = "variable", .name = "k", .value = 2.0}});
  w.source("models/run.py", "KEY = \"" + token + "\"\n");
  w.source("models/clean.py", "password = input()\n");
  pbr::Value uploaded;  // a copy a caller puts itself
  uploaded.set("path", "models/up.py");
  uploaded.set("copied", "sources/models/up.py");
  w.manifest().get_or_add("source", pbr::Value::array()).push_back(uploaded);
  w.add("sources/models/up.py", "KEY = \"" + token + "\"\n", "text/plain", "source");
  w.close(pbr::Form::folder);

  for (const auto& [path, data] : files_of(file)) {
    INFO(path);
    for (const std::string& secret : {token, model, body, std::string("two words"), std::string("letmein"), std::string("hunter2"),
                                      std::string("abcdefghij0123456789"), std::string("anything at all")})
      CHECK(data.find(secret) == std::string::npos);
  }
  CHECK(!fs::exists(file / "sources/models/run.py"));
  CHECK(fs::exists(file / "sources/models/clean.py"));

  const auto r = pbr::Results::open(file);
  const auto log = r.log();
  std::vector<std::string> texts;
  for (const auto& l : log) texts.push_back(l.text.value_or(""));
  for (const auto& text : kept) CHECK(std::ranges::count(texts, text) == 1);
  CHECK(std::ranges::count(texts, "cloning with [removed] now") == 1);
  CHECK(std::ranges::count(texts, "PGPASSWORD=\"[removed]\" psql") == 1);
  CHECK(std::ranges::count(texts, "git clone https://someone:[removed]@example.org/x.git") == 1);
  CHECK(std::ranges::count(texts, "Authorization: Bearer [removed]") == 1);
  CHECK(std::ranges::count(texts, "another block's output, in between") == 1);
  CHECK(std::ranges::count(texts, "after the key") == 1);
  REQUIRE(log.size() >= 2);
  CHECK(log[log.size() - 3].text == "models/run.py not copied: it holds what looks like a secret");
  CHECK(log[log.size() - 2].text == "sources/models/up.py not copied: it holds what looks like a secret");
  CHECK(!fs::exists(file / "sources/models/up.py"));
  for (const auto& s : r.manifest().at("source").items())
    CHECK(s.contains("copied") == (s.at("path").as_string() == "models/clean.py"));
  CHECK(log.back().text == "8 secrets removed");  // the solver's, five in the log, two parameters
  CHECK(log.back().source == "log");
  CHECK(log.back().wall == at(1));
  CHECK(r.parameters().at(0).value == pbr::Datum(std::string("[removed]")));
  CHECK(r.parameters().at(1).value == pbr::Datum(std::string("use [removed]")));
  CHECK(r.parameters().size() == 3);
  CHECK(r.manifest().at("results").at("solver").at("options").as_string() == "password=[removed] verbose");

  // an edit leaves them out too
  pbr::edit_results(file, file, {.ops = {pbr::SetParameter{.name = "note", .value = token}}}, by("articula", "a@one", at(5)), pbr::Form::folder);
  CHECK(pbr::Results::open(file).parameters().at(1).value == pbr::Datum(std::string("[removed]")));
}

TEST_CASE("pbr: a password in a setting stays out of every part of a results file", "[pbr]") {
  using V = pbr::Value;
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  const std::string secret = "hunter2-hunter2";
  const std::string flow = "{\n  \"nodes\": [{\"id\": \"said\", \"params\": {\"value\": \"password=" + secret + "\"}}]\n}\n";
  V origin, app, m;
  origin.set("app", "app");
  app.set("api_key", V(secret));
  app.set("rows", V::array({V("user=me password=" + secret), V("plain")}));
  m.set("title", "with password=" + secret);
  m.set("origin", origin);
  m.get_or_add("extensions", V::table()).set("app", app);
  pbr::ResultsWriter w(file, m);

  // an app's own part: each string by its key's name, or by the name beside it, however often one is in another
  w.add("extensions/app/run.json",
        "{\n  \"graph\": {\"value\": \"password=" + secret +
            "\", \"k\": 1.50, \"é\": \"\\u00e9\\n\"},\n"
            "  \"variables\": [{\"value\": \"" +
            secret +
            "\", \"name\": \"my_password\"}, {\"name\": \"k\", \"value\": \"2\"}],\n"
            "  \"db.password\": {\"value\": [\"" +
            secret +
            "\"], \"unit\": \"1\"},\n"
            "  \"within\": \"{\\\"secret\\\": \\\"" +
            secret +
            "\\\"}\",\n"
            "  \"said\": \"a \\\"b\\\"\\tpassword=\\\"" +
            secret + "\\\" é\"\n}\n",
        "application/json", "extension");
  w.add("extensions/app/lines.ndjson", "{\"password\":\"" + secret + "\"}\n{\"n\":1}\n", "application/x-ndjson", "extension");
  w.append("extensions/app/notes.txt", "password=" + secret + " first\nnothing here\n");
  w.append("extensions/app/notes.txt", "none\n");
  // a text signal: counted as often as its text changes
  auto& rows = w.open_table("main", {"t", "x"});
  rows.append({0.0, 1.0});
  auto& modes = w.manifest().find("results")->get_or_add("signal", V::array());
  for (const char* id : {"said", "ctrl.token"}) {
    V s;
    s.set("id", id);
    s.set("table", "texts");
    s.set("type", "text");
    modes.push_back(std::move(s));
  }
  auto& texts = w.open_table("texts", {"t", "said", "ctrl.token"});
  for (int i = 0; i < 3; ++i) texts.append({i * 1.0, "password=" + secret, i ? pbr::Datum(secret) : pbr::Datum()});
  texts.append({3.0, "password=[removed]", ""});
  w.events({{.t = 1.0, .kind = "state", .name = "password", .value = secret, .note = "now password=" + secret}});
  w.parameters({{.kind = "parameter", .name = "value", .value = "password=" + secret, .path = "said.value", .description = "= password=" + secret}});

  // sources: a flow by its strings; in a program, a value that is written out
  w.source("flows/a.psf", flow, {}, "flow");
  w.source("flows/b.psf", "{\"variables\": [{\"name\": \"password\", \"value\": \"" + secret + "\"}]}", {}, "flow");
  w.source("flows/c.psf", "{\"nodes\": [{\"id\": \"password\"}]}", {}, "flow");
  w.source("notes.txt", "password = pw\n");
  w.add("sources/copied.psf", flow, "text/plain", "source");
  const std::vector<std::string> clean = {"password = input()", "password = getpass.getpass()", "f(user, password=pw)", "ask(\"password\")", "x = f\"password={pw}\"",
                                          "url = \"postgres://me:$pw@host/x\"", "s = \"password=\" + pw", "if password == \"\"", "password = \"\""};
  const std::vector<std::string> not_clean = {"password = \"" + secret + "\"", "f(user, password='" + secret + "')", "x = \"user=me;password=" + secret + "\"",
                                              "password = 1234", "url = \"postgres://me:" + secret + "@host/x\""};
  for (std::size_t i = 0; i < clean.size(); ++i) w.source("clean" + std::to_string(i) + ".py", "import x\n" + clean[i] + "\n");
  for (std::size_t i = 0; i < not_clean.size(); ++i) w.source("not" + std::to_string(i) + ".jl", "x = 1\n" + not_clean[i] + "\n");
  w.close(pbr::Form::folder);

  for (const auto& [path, data] : files_of(file)) {
    INFO(path);
    CHECK(data.find(secret) == std::string::npos);
  }
  const auto r = pbr::Results::open(file);
  CHECK(r.container.read("extensions/app/run.json") ==
        "{\n  \"graph\": {\"value\": \"password=[removed]\", \"k\": 1.50, \"é\": \"\\u00e9\\n\"},\n"
        "  \"variables\": [{\"value\": \"[removed]\", \"name\": \"my_password\"}, {\"name\": \"k\", \"value\": \"2\"}],\n"
        "  \"db.password\": {\"value\": [\"[removed]\"], \"unit\": \"1\"},\n"
        "  \"within\": \"{\\\"secret\\\": \\\"[removed]\\\"}\",\n"
        "  \"said\": \"a \\\"b\\\"\\tpassword=\\\"[removed]\\\" é\"\n}\n");
  CHECK(r.container.read("extensions/app/lines.ndjson") == "{\"password\":\"[removed]\"}\n{\"n\":1}\n");
  CHECK(r.container.read("extensions/app/notes.txt") == "password=[removed] first\nnothing here\nnone\n");
  CHECK(r.container.read("tables/texts.csv") ==
        "t,said,ctrl.token\n0,password=[removed],\n1,password=[removed],[removed]\n2,password=[removed],[removed]\n3,password=[removed],\"\"\n");
  CHECK(r.container.read("events.csv") == "t,kind,name,value,note\n1,state,password,[removed],now password=[removed]\n");
  CHECK(r.container.read("parameters.csv") ==
        "kind,name,value,type,unit,path,description\nparameter,value,password=[removed],text,,said.value,= password=[removed]\n");
  CHECK(r.manifest().at("title").as_string() == "with password=[removed]");
  CHECK(r.manifest().at("extensions").at("app").at("api_key").as_string() == "[removed]");
  CHECK(r.manifest().at("extensions").at("app").at("rows").items()[0].as_string() == "user=me password=[removed]");

  std::vector<std::string> kept, said, left;
  for (const auto& s : r.manifest().at("source").items()) (s.contains("copied") ? kept : left).push_back(s.at("path").as_string());
  std::vector<std::string> want = {"flows/c.psf"}, without = {"flows/a.psf", "flows/b.psf", "notes.txt"};
  for (std::size_t i = 0; i < clean.size(); ++i) want.push_back("clean" + std::to_string(i) + ".py");
  for (std::size_t i = 0; i < not_clean.size(); ++i) without.push_back("not" + std::to_string(i) + ".jl");
  CHECK(kept == want);
  CHECK(left == without);
  without.insert(without.begin() + 3, "sources/copied.psf");
  for (const auto& l : r.log()) said.push_back(l.text.value_or(""));
  for (auto& path : without) path += " not copied: it holds what looks like a secret";
  without.push_back("16 secrets removed");  // three of the manifest, five in run.json, two in other parts, two cells, two and two in the rows
  CHECK(said == without);
}

TEST_CASE("pbr: a value removed for its name stays out of what is written after it", "[pbr]") {
  using V = pbr::Value;
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  const std::string key = std::string("k3y-") + "7f2a9c1e4b", longer = key + "-00ff";
  V origin, m, results, table, signals = V::array({});
  origin.set("app", "app");
  table.set("id", "main");
  table.set("kind", "changes");
  for (const char* id : {"state", "api_token", "echo"}) {
    V s;
    s.set("id", id);
    s.set("table", "main");
    s.set("type", "text");
    signals.push_back(s);
  }
  results.set("table", V::array({table}));
  results.set("signal", signals);
  m.set("origin", origin);
  m.set("title", "run of " + key);
  m.set("results", results);
  pbr::ResultsWriter w(file, m);

  auto& rows = w.open_table("main", {"t", "state", "api_token", "echo"});
  rows.append({0.0, "x " + key + " y", std::string("letters-only"), std::string("letters-only")});
  rows.append({1.0, "x " + key + " y", key, "sent " + key});  // the column's name removes it; what comes after goes too
  rows.append({2.0, "x " + key + " y", longer, longer + " " + key});  // one looked at before is looked at again
  w.add("extensions/app/run.json",
        "{\"nodes\": [{\"id\": \"" + key + "\", \"params\": {\"value\": \"at " + key + "\"}}], \"edges\": [{\"from\": [\"" +
            key + "\"]}], \"" + key + "\": 1}",
        "application/json", "extension");
  w.add("extensions/app/lines.txt", "GET /" + key + "/state\nstarting\n", "text/plain", "extension");
  w.source("models/run.py", "post('" + key + "')\n");
  w.parameters({{"parameter", "value", std::string("hunter2"), {}, {}, "mail_password.value", {}},
                {"parameter", "subject", std::string("hello"), {}, {}, "mail_password.subject", {}},
                {"parameter", "value", std::string("hunter2"), {}, {}, "echo.value", {}}});
  w.close();

  const auto r = pbr::Results::open(file);
  CHECK(r.manifest().at("title").as_string() == "run of [removed]");
  CHECK(r.container.read("tables/main.csv") ==
        "t,state,api_token,echo\n"
        "0,x " +
            key +
            " y,[removed],letters-only\n"
            "1,x " +
            key +
            " y,[removed],sent [removed]\n"
            "2,x [removed] y,[removed],[removed] [removed]\n");
  CHECK(r.container.read("extensions/app/run.json") ==
        "{\"nodes\": [{\"id\": \"" + key + "\", \"params\": {\"value\": \"at [removed]\"}}], \"edges\": [{\"from\": [\"" +
            key + "\"]}], \"" + key + "\": 1}");
  CHECK(r.container.read("extensions/app/lines.txt") == "GET /[removed]/state\nstarting\n");
  CHECK_FALSE(r.container.parts.contains("sources/models/run.py"));
  CHECK(r.container.read("parameters.csv") ==
        "kind,name,value,type,unit,path,description\n"
        "parameter,value,[removed],text,,mail_password.value,\n"
        "parameter,subject,[removed],text,,mail_password.subject,\n"
        "parameter,value,hunter2,text,,echo.value,\n");

  // an edit goes by the path too
  pbr::ResultsEdit edit;
  edit.ops.push_back(pbr::SetParameter{"subject", std::string("plain")});
  const fs::path edited = tmp.path / "b.pbr";
  pbr::edit_results(file, edited, edit, {.app = "app"});
  CHECK(pbr::Results::open(edited).container.read("parameters.csv").find("plain") == std::string::npos);

  for (const char* name : {"password", "DB_PASSWD", "api_token", "x.apikey"}) CHECK(pbr::names_secret(name));
  for (const char* name : {"value", "tokens", "secret_of", ""}) CHECK_FALSE(pbr::names_secret(name));
}

TEST_CASE("pbr: an edit leaves a password out of what it writes", "[pbr]") {
  TempDir tmp;
  const fs::path file = tmp.path / "a.pbr";
  const std::string secret = "hunter2-hunter2";
  pbr::ResultsWriter w(file);
  w.table("main", {{"t", {0.0, 1.0}}, {"said", {"a", "b"}}});
  w.close();
  pbr::Value added;
  added.set("id", "more");
  added.set("type", "text");
  added.set("description", "password=" + secret);
  pbr::Change change = by("app", "a@one", "2026-12-09T14:42:11Z");
  change.note = "password=" + secret;
  pbr::edit_results(file, file,
                    {.ops = {pbr::SetCells{.table = "main", .column = "said", .at = {.rows = {0}}, .values = {}, .value = "password=" + secret},
                             pbr::AddSignal{.table = "main", .signal = added, .values = {{"password=" + secret}, {"c"}}},
                             pbr::SetSignal{.signal = "said", .description = "password=" + secret},
                             pbr::PutPart{.path = "note.md", .type = "text/markdown", .role = "note", .text = "password=" + secret + "\n"}},
                     .summary = {}},
                    change);
  pbr::Value extension;
  extension.set("password", secret);
  pbr::patch_results(file, file, {.title = "password=" + secret, .extensions = {{"app", extension}}}, change);
  const auto r = pbr::Results::open(file);
  for (const auto& [path, part] : r.container.parts) {
    INFO(path);
    CHECK(r.container.read(path).find(secret) == std::string::npos);
  }
  CHECK(r.container.read("tables/main.csv") == "t,said,more\n0,password=[removed],password=[removed]\n1,b,c\n");
  CHECK(r.container.read("note.md") == "password=[removed]\n");
  CHECK(r.manifest().at("title").as_string() == "password=[removed]");
  CHECK(r.manifest().at("extensions").at("app").at("password").as_string() == "[removed]");
}

TEST_CASE("pbr: secrets are looked for in one pass, however many a part holds", "[pbr]") {
  TempDir tmp;
  pbr::ResultsWriter w(tmp.path / "a.pbr");
  std::string text;
  for (int i = 0; i < 30000; ++i) text += "password=a ://u:p@h bearer abcdefghijklmnop -eyJ-sk-";  // one line of 1.6 MB
  const auto begun = std::chrono::steady_clock::now();
  w.add("extensions/app/long.txt", text, "text/plain", "extension");
  w.add("extensions/app/deep.json", std::string(1'000'000, '['), "application/json", "extension");
  CHECK(std::chrono::steady_clock::now() - begun < std::chrono::seconds(20));
  w.close();
  CHECK(pbr::Results::open(tmp.path / "a.pbr").log().back().text == "90000 secrets removed");
}

namespace {

// A CSV in hand, as import_csv reads one.
std::function<std::unique_ptr<pbr::Stream>()> csv_of(const std::string& text) {
  struct Text : pbr::Stream {
    explicit Text(std::string s) : bytes(std::move(s)) {}
    std::size_t read(char* out, std::size_t n) override {
      const std::size_t take = std::min(n, bytes.size() - at);
      std::memcpy(out, bytes.data() + at, take);
      at += take;
      return take;
    }
    std::string bytes;
    std::size_t at = 0;
  };
  return [text] { return std::make_unique<Text>(text); };
}

std::string exported(const fs::path& file, const pbr::Export& what = {}) {
  std::string out;
  pbr::export_csv(pbr::Results::open(file), what, [&](std::string_view s) {
    out += s;
    return true;
  });
  return out;
}

// The kit's signals of Export › CSV (test/pbr/resultsImport.test.ts), each on a table of its own.
fs::path traces(const fs::path& dir) {
  constexpr double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  auto signal = [](const std::string& id, const std::string& table) {
    pbr::Value s;
    s.set("id", id);
    s.set("table", table);
    return s;
  };
  pbr::Value w = signal("motor.w", "a"), u = signal("u", "b"), c = signal("c", "c"), pos = signal("pos", "a");
  w.set("unit", "rad/s");
  u.set("name", "say, \"u\"");
  pos.set("name", "Position");
  pos.set("unit", "m");
  pos.set("shape", pbr::Value::array({pbr::Value(2)}));
  pbr::Value results, manifest;
  results.set("signal", pbr::Value::array({w, u, c, pos}));
  manifest.set("results", results);
  pbr::ResultsWriter out(dir / "traces.pbr", manifest);
  auto& a = out.open_table("a", {"t", "motor.w", "pos[1]", "pos[2]"});
  const double times[] = {0, 0.5, 1, 1, 1.5}, speeds[] = {-0.0, nan, 2, 3, inf};
  for (int i = 0; i < 5; ++i) a.append({times[i], speeds[i], 1.0 * i, std::monostate{}});
  auto& b = out.open_table("b", {"t", "u"});
  b.append({0.0, -inf});
  b.append({1.0, 1e-300});
  b.append({2.0, 5.0});
  auto& n = out.open_table("c", {"t", "c"});
  n.append({nan, 1.0});
  n.append({0.5, 2.0});
  out.close();
  return dir / "traces.pbr";
}

}  // namespace

TEST_CASE("pbr: Export › CSV writes the signals on one time base, as the kit does", "[pbr][convert]") {
  TempDir tmp;
  const fs::path file = traces(tmp.path);
  // the kit's golden text
  CHECK(exported(file, {.signals = {"motor.w", "u"}}) ==
        "t (s),motor.w (rad/s),\"say, \"\"u\"\"\"\n0,-0,-Inf\n0.5,NaN,\n1,2,1e-300\n1,3,\n1.5,Inf,\n2,,5\n");
  // a range, both ends in; a time that is NaN is no row
  CHECK(exported(file, {.signals = {"motor.w", "c"}, .from = 0.5, .to = 1}) ==
        "t (s),motor.w (rad/s),c\n0.5,NaN,2\n1,2,\n1,3,\n");
  // a signal of a shape is each of its elements, once
  CHECK(exported(file, {.signals = {"pos", "pos[2]"}, .to = 0.5}) == "t (s),Position[1] (m),Position[2] (m)\n0,0,\n0.5,1,\n");
  // an element is its signal's name with its index; a missing cell is empty
  CHECK(exported(file, {.signals = {"pos[2]", "pos[1]"}, .to = 0.5}) ==
        "t (s),Position[2] (m),Position[1] (m)\n0,,0\n0.5,,1\n");
  CHECK(exported(file).starts_with("t (s),motor.w (rad/s),\"say, \"\"u\"\"\",c,Position[1] (m),Position[2] (m)\n"));
  CHECK_THROWS_WITH(exported(file, {.signals = {"none"}}), "no signal none");
  // two tables whose t are in different units are no one time base
  pbr::Value ms, x, y, results, manifest;
  ms.set("id", "m");
  ms.set("unit", "ms");
  x.set("id", "x");
  x.set("table", "m");
  y.set("id", "y");
  y.set("table", "s");
  results.set("table", pbr::Value::array({ms}));
  results.set("signal", pbr::Value::array({x, y}));
  manifest.set("results", results);
  pbr::ResultsWriter out(tmp.path / "units.pbr", manifest);
  out.open_table("m", {"t", "x"}).append({0.0, 1.0});
  out.open_table("s", {"t", "y"}).append({0.0, 1.0});
  out.close();
  CHECK_THROWS_WITH(exported(tmp.path / "units.pbr"), "t is in ms in one table and in s in another");
  CHECK(exported(tmp.path / "units.pbr", {.signals = {"x"}}) == "t (ms),x\n0,1\n");
}

TEST_CASE("pbr: Import › CSV makes a results file of a CSV, units from its headers", "[pbr][convert]") {
  TempDir tmp;
  const fs::path file = tmp.path / "bench.pbr";
  pbr::import_csv(csv_of("\xEF\xBB\xBFt (s),motor.w (rad/s),i,note,i\r\n0,-0,1,start,\r\n0.5,NaN,2,,7\r\n"
                         "1,Inf,-Inf,load on,8\r\n\r\n1,-inf,nan,,9\r\n"),
                  file, {.title = "Bench", .app = "julix", .created = "2026-12-09T12:00:00Z", .units = {{"i", "A"}}});
  const auto r = pbr::Results::open(file);
  CHECK(r.manifest().at("title").as_string() == "Bench");
  CHECK(r.manifest().at("origin").at("app").as_string() == "julix");
  CHECK(r.manifest().at("results").at("run").at("stop").as_double() == 1);
  std::vector<std::string> signals;
  for (const auto* s : r.signals)
    signals.push_back(s->string_or("id") + " " + s->string_or("unit", "-") + " " + pbr::signal_type(*s));
  CHECK(signals == std::vector<std::string>{"motor.w rad/s f64", "i A f64", "note - text", "i_2 A f64"});
  CHECK(r.container.read("tables/main.csv") ==
        "t,motor.w,i,note,i_2\n0,-0,1,start,\n0.5,NaN,2,,7\n1,Inf,-Inf,load on,8\n1,-Inf,NaN,,9\n");
  CHECK(r.check().at("tables/main.csv") == "ok");

  // what Export › CSV writes reads back to the same columns
  const std::string csv = exported(file);
  CHECK(csv.starts_with("t (s),motor.w (rad/s),i (A),note,i_2 (A)\n"));
  pbr::import_csv(csv_of(csv), tmp.path / "again.pbr");
  CHECK(exported(tmp.path / "again.pbr") == csv);

  // a header's unit, a column with no name, short and long rows
  pbr::import_csv(csv_of("time, f(x) (1) ,\n0,1,2,3,4\n1\n"), tmp.path / "heads.pbr");
  CHECK(exported(tmp.path / "heads.pbr") == "t (s),f(x) (1),c2\n0,1,2\n1,,\n");

  // a unit in square brackets too: after a space any with a letter or a sign, straight after the name one that Paperboat
  // knows. A bracket that is no unit stays in the name.
  pbr::import_csv(csv_of("t,level [cm],load [ % ],R [Ω],T [°C],w[rad/s],d[m],h[cm],q [1],k[i],\"a[2,3]\",[V]\n"),
                  tmp.path / "square.pbr");
  const auto square = pbr::Results::open(tmp.path / "square.pbr");
  std::vector<std::string> units;
  for (const auto* s : square.signals) units.push_back(s->string_or("unit", "-"));
  CHECK(units == std::vector<std::string>{"cm", "%", "Ω", "°C", "rad/s", "m", "-", "-", "-", "-", "-"});
  CHECK(square.container.read("tables/main.csv") == "t,level,load,R,T,w,d,h(cm),q [1],k(i),\"a(2,3)\",(V)\n");

  // a whole block of elements is one signal of its shape; a part of one keeps its names, its id without brackets
  pbr::import_csv(csv_of("t,v[2],\"R[1,1]\",v[1],\"R[1,2]\",q[2],x[1].y\n0,2,3,1,4,5,6\n"), tmp.path / "blocks.pbr");
  const auto blocks = pbr::Results::open(tmp.path / "blocks.pbr");
  std::vector<std::string> made;
  for (const auto* s : blocks.signals)
    made.push_back(s->string_or("id") + " " + s->string_or("name", "-") + " " + std::to_string(pbr::element_ids(*s).size()));
  CHECK(made == std::vector<std::string>{"v - 2", "R - 2", "q(2) q[2] 1", "x(1).y x[1].y 1"});
  REQUIRE(blocks.signal("R"));
  CHECK(blocks.signal("R")->at("shape").size() == 2);
  CHECK(blocks.container.read("tables/main.csv") == "t,v[1],v[2],\"R[1,1]\",\"R[1,2]\",q(2),x(1).y\n0,1,2,3,4,5,6\n");
}

TEST_CASE("pbr: Import › CSV refuses a CSV without its times, and writes nothing", "[pbr][convert]") {
  TempDir tmp;
  const fs::path file = tmp.path / "out.pbr";
  CHECK_THROWS_WITH(pbr::import_csv(csv_of("t,x\n1,0\n0,1\n"), file), "row 3: the time 0 comes before 1");
  CHECK_THROWS_WITH(pbr::import_csv(csv_of("t,x\nsoon,0\n"), file), "row 2: the time is not a number");
  CHECK_THROWS_WITH(pbr::import_csv(csv_of("t,x\n,0\n"), file), "row 2: the time is not a number");
  CHECK_THROWS_WITH(pbr::import_csv(csv_of("t\n0\n"), file), "a CSV to import needs a time column and another");
  CHECK_THROWS_AS(pbr::import_csv(csv_of(""), file), pbr::Error);
  CHECK(fs::is_empty(tmp.path));
}

// A CSV read where it is (from=) is read twice, and another program may add to it or write it again in between.
TEST_CASE("pbr: Import › CSV of a file that changes while it is read", "[pbr][convert]") {
  TempDir tmp;
  const auto changing = [](std::string first, std::string then) {
    return [first = std::move(first), then = std::move(then), opened = std::make_shared<int>(0)] {
      return csv_of((*opened)++ ? then : first)();
    };
  };
  pbr::import_csv(changing("t,x\n0,1\n1,2\n", "t,x\n0,1\n1,2\n2,3\n"), tmp.path / "grown.pbr");
  CHECK(pbr::Results::open(tmp.path / "grown.pbr").container.read("tables/main.csv") == "t,x\n0,1\n1,2\n");
  CHECK_THROWS_WITH(pbr::import_csv(changing("t,x\n0,1\n1,2\n", "t,x\n0,1\n,2\n"), tmp.path / "cut.pbr"),
                    "row 3: the time is not a number");
  CHECK_FALSE(fs::exists(tmp.path / "cut.pbr"));
  // shorter: at the end of a row, and inside the last one, where 25 would be read as 2
  for (const std::string then : {"t,x\n0,1\n", "t,x\n0,1\n1,2"}) {
    CHECK_THROWS_WITH(pbr::import_csv(changing("t,x\n0,1\n1,25\n", then), tmp.path / "short.pbr"),
                      "the file changed while it was read");
    CHECK_FALSE(fs::exists(tmp.path / "short.pbr"));
  }
}

namespace {

// The kit's signals of Export › MAT (test/pbr/resultsExport.test.ts), each on a table of its own, with its parameters
// and, beside them, a text signal and an i64 and a bool with a missing cell.
fs::path mat_run(const fs::path& dir) {
  const double nan = std::nan(""), inf = std::numeric_limits<double>::infinity();
  auto signal = [](const std::string& id, const std::string& table, const std::string& unit = {},
                   const std::string& type = {}) {
    pbr::Value s;
    s.set("id", id);
    s.set("table", table);
    if (!unit.empty()) s.set("unit", unit);
    if (!type.empty()) s.set("type", type);
    return s;
  };
  pbr::Value results, manifest;
  results.set("signal", pbr::Value::array({signal("motor.w", "a", "rad/s"), signal("ctrl.u", "b", "V"), signal("1st", "c"),
                                           signal("motor_w", "d"), signal("s", "a", "", "text"),
                                           signal("n", "e", "µm", "i64"), signal("on", "e", "", "bool")}));
  manifest.set("results", results);
  pbr::ResultsWriter w(dir / "mat.pbr", manifest);
  auto& a = w.open_table("a", {"t", "motor.w", "s"});
  const double times[] = {0, 0.5, 1, 1}, speeds[] = {-0.0, nan, 2.5, inf};
  for (int i = 0; i < 4; ++i) a.append({times[i], speeds[i], std::string("x")});
  auto& b = w.open_table("b", {"t", "ctrl.u"});
  b.append({0.0, 12.0});
  b.append({1.0, 7.0});
  w.open_table("c", {"t", "1st"}).append({0.0, 1.0});
  w.open_table("d", {"t", "motor_w"});
  auto& e = w.open_table("e", {"t", "n", "on"});
  e.append({0.0, std::int64_t{-3}, true});
  e.append({1.0, std::monostate{}, false});
  e.append({2.0, std::int64_t{5}, std::monostate{}});
  w.parameters({{.kind = "parameter", .name = "motor.J", .value = 0.0125, .type = "f64"},
                {.kind = "setting", .name = "solver", .value = std::string("rk45"), .type = "text"}});
  w.close();
  return dir / "mat.pbr";
}

std::string mat_of(const fs::path& file, pbr::Export what = {}) {
  std::string out;
  what.created = "2026-12-09T12:00:00Z";
  pbr::export_mat(pbr::Results::open(file), what, [&](std::string_view s) {
    out += s;
    return true;
  });
  return out;
}

}  // namespace

TEST_CASE("pbr: Export › MAT writes a MATLAB v7 file, each variable compressed", "[pbr][convert]") {
  TempDir tmp;
  const fs::path file = mat_run(tmp.path);
  const std::string mat = mat_of(file);
  CHECK(mat.starts_with("MATLAB 5.0 MAT-file, Platform: paperboat, Created on: 2026-12-09T12:00:00Z"));
  REQUIRE(mat.size() > 128);
  CHECK(mat.substr(124, 4) == std::string("\x00\x01IM", 4));
  auto u32 = [&](std::size_t at) {
    std::uint32_t x = 0;
    for (int k = 0; k < 4; ++k) x |= std::uint32_t{static_cast<unsigned char>(mat.at(at + static_cast<std::size_t>(k)))} << (8 * k);
    return x;
  };
  std::size_t variables = 0, at = 128;
  for (; at < mat.size(); at += 8 + u32(at + 4), ++variables) CHECK(u32(at) == 15);
  CHECK(at == mat.size());
  CHECK(variables == 7);  // motor.w, ctrl.u, 1st, motor_w, n, on and the parameters: the text signal is left out
  CHECK_THROWS_WITH(mat_of(file, {.signals = {"s"}}), "s is text: a MAT file's signals are numbers");
  CHECK_THROWS_WITH(mat_of(file, {.signals = {"none"}}), "no signal none");
}

TEST_CASE("pbr: Export › MAT of a table that doesn't say its rows is the same file", "[pbr][convert]") {
  TempDir tmp;
  const fs::path run = tmp.path / "run.pbr";
  std::vector<pbr::Value> signals;
  std::vector<std::string> ids = {"t"};
  for (int i = 0; i < 30; ++i) {  // more than are read at once while the rows are not known
    pbr::Value signal;
    ids.push_back("x" + std::to_string(i));
    signal.set("id", ids.back());
    signal.set("table", "main");
    signals.push_back(std::move(signal));
  }
  pbr::Value results, manifest;
  results.set("signal", pbr::Value::array(std::move(signals)));
  manifest.set("results", results);
  pbr::ResultsWriter w(run, manifest);
  auto& table = w.open_table("main", ids);
  for (int row = 0; row < 5; ++row) {
    std::vector<pbr::Datum> values = {static_cast<double>(row)};
    for (int i = 0; i < 30; ++i) values.emplace_back(static_cast<double>(100 * row + i));
    table.append(values);
  }
  w.close(pbr::Form::folder);
  const std::string said = mat_of(run);

  // as a run that is being written, or was stopped, has it
  std::stringstream text;
  text << std::ifstream(run / "manifest.toml").rdbuf();
  std::string without = text.str();
  const auto at = without.find("\nrows = 5\n");
  REQUIRE(at != std::string::npos);
  without.erase(at, std::string("\nrows = 5").size());
  std::ofstream(run / "manifest.toml") << without;
  CHECK(mat_of(run) == said);
}

TEST_CASE("pbr: Export › MAT reads back in SciPy", "[pbr][convert][scipy]") {
  const char* env = std::getenv("PYTHON");
  const std::string python = env && *env ? env : "python3";
  if (std::system(("\"" + python + "\" -c \"import scipy.io\" >/dev/null 2>&1").c_str()) != 0) {
    if (std::getenv("REQUIRE_SCIPY")) FAIL("SciPy is meant to be here");
    SKIP("SciPy is not installed");
  }
  TempDir tmp, scripts;
  const fs::path file = mat_run(tmp.path);
  std::ofstream(scripts.path / "read.py") << R"py(
import json, sys, math
import numpy, scipy.io
m = scipy.io.loadmat(sys.argv[1], squeeze_me=True, struct_as_record=False)
def num(x):
    x = float(x)
    if math.isnan(x): return "NaN"
    if math.isinf(x): return "Inf" if x > 0 else "-Inf"
    if x == 0 and math.copysign(1, x) < 0: return "-0"
    return x
def arr(a): return [num(v) for v in numpy.atleast_1d(a)]
def text(x): return x if isinstance(x, str) else "".join(str(c) for c in x.ravel())
out = {}
for k, v in m.items():
    if k.startswith("__"): continue
    if k == "parameters":
        out[k] = {f: (getattr(v, f) if isinstance(getattr(v, f), str) else num(getattr(v, f))) for f in v._fieldnames}
    else:
        out[k] = {"fields": list(v._fieldnames), "time": arr(v.time), "values": arr(v.values), "unit": text(v.unit)}
print(json.dumps(out))
)py";
  auto read = [&](const pbr::Export& what) {
    std::ofstream(tmp.path / "run.mat", std::ios::binary) << mat_of(file, what);
    const std::string command = "\"" + python + "\" -I \"" + (scripts.path / "read.py").string() + "\" \"" +
                                (tmp.path / "run.mat").string() + "\" > \"" + (tmp.path / "out.json").string() + "\"";
    REQUIRE(std::system(command.c_str()) == 0);
    return read_json<json>(tmp.path / "out.json");
  };
  auto variable = [](const json& time, const json& values, const std::string& unit) {
    return json{{"fields", {"time", "values", "unit"}}, {"time", time}, {"values", values}, {"unit", unit}};
  };
  const json all = read({});
  CHECK(all == json{{"motor_w", variable({0, 0.5, 1, 1}, {"-0", "NaN", 2.5, "Inf"}, "rad/s")},
                    {"ctrl_u", variable({0, 1}, {12, 7}, "V")},
                    {"x1st", variable({0}, {1}, "")},
                    {"motor_w_2", variable(json::array(), json::array(), "")},
                    {"n", variable({0, 1, 2}, {-3, "NaN", 5}, "µm")},
                    {"on", variable({0, 1, 2}, {1, 0, "NaN"}, "")},
                    {"parameters", {{"motor_J", 0.0125}, {"solver", "rk45"}}}});
  // the columns asked, in the order asked, over the range
  const json some = read({.signals = {"on", "motor.w"}, .from = 0.5, .to = 1});
  CHECK(some.at("on") == variable({1}, {0}, ""));
  CHECK(some.at("motor_w") == variable({0.5, 1, 1}, {"NaN", 2.5, "Inf"}, "rad/s"));
  CHECK(some.size() == 3);  // and the parameters
}

namespace {

// A dsres file as Dymola writes one (binNormal): the variables' names, where dataInfo puts each, and the data by row.
struct DsresFile {
  std::vector<std::string> names, descriptions;
  std::vector<std::pair<std::int32_t, std::int32_t>> info;  // matrix, index (negated: below 0)
  std::vector<std::vector<double>> data1, data2;            // by variable, the time first
  std::string bytes() const {
    std::string out;
    auto matrix = [&](const std::string& name, std::int32_t type, std::int32_t rows, std::int32_t cols,
                      const std::string& data) {
      for (const std::int32_t x : {type, rows, cols, 0, static_cast<std::int32_t>(name.size() + 1)})
        out.append(reinterpret_cast<const char*>(&x), 4);
      out += name;
      out.push_back('\0');
      out += data;
    };
    auto chars = [&](const std::string& name, const std::vector<std::string>& texts) {
      std::size_t width = 1;
      for (const auto& text : texts) width = std::max(width, text.size());
      std::string data;
      for (std::size_t k = 0; k < width; ++k)
        for (const auto& text : texts) data.push_back(k < text.size() ? text[k] : ' ');
      matrix(name, 51, static_cast<std::int32_t>(texts.size()), static_cast<std::int32_t>(width), data);
    };
    auto numbers = [&](const std::string& name, const std::vector<std::vector<double>>& by_variable) {
      std::string data;
      for (const auto& column : by_variable)
        data.append(reinterpret_cast<const char*>(column.data()), column.size() * 8);
      const std::size_t times = by_variable.empty() ? 0 : by_variable[0].size();
      matrix(name, 0, static_cast<std::int32_t>(times), static_cast<std::int32_t>(by_variable.size()), data);
    };
    chars("Aclass", {"Atrajectory", "1.1", "", "binNormal"});
    chars("name", names);
    chars("description", descriptions);
    std::string where;
    for (int column = 0; column < 4; ++column)
      for (const auto& [m, index] : info) {
        const std::int32_t x = column == 0 ? m : column == 1 ? index
                                                             : 0;
        where.append(reinterpret_cast<const char*>(&x), 4);
      }
    matrix("dataInfo", 20, static_cast<std::int32_t>(info.size()), 4, where);
    numbers("data_1", data1);
    numbers("data_2", data2);
    return out;
  }
};

const fs::path kImport = PBR_IMPORT;

}  // namespace

TEST_CASE("pbr: Import › MAT makes the kit's .pbr of OpenModelica's and Dymola's results", "[pbr][convert]") {
  for (const char* name : {"om_res.mat", "dymola_dsres.mat"}) {
    INFO(name);
    TempDir tmp;
    pbr::import_dsres(slurp(kImport / name), {}, tmp.path / "motor.pbr",
                      {.title = "Motor", .app = "simplicial", .created = "2026-12-09T12:00:00Z"}, pbr::Form::folder);
    for (const char* part : {"manifest.toml", "parameters.csv", "tables/main.csv"})
      CHECK(slurp(tmp.path / "motor.pbr" / part) == slurp(kImport / "motor" / part));
  }
}

TEST_CASE("pbr: Import › MAT with OpenModelica's _init.xml keeps what it says of each variable", "[pbr][convert]") {
  TempDir tmp;
  pbr::import_dsres(slurp(kImport / "om_res.mat"), slurp(kImport / "motor_init.xml"), tmp.path / "motor.pbr");
  const auto r = pbr::Results::open(tmp.path / "motor.pbr");
  CHECK(r.manifest().at("results").at("model").as_string() == "Motor");
  // the discrete one has a table of its own, with a row only where it changes: not at the event's second row
  CHECK(r.container.read("tables/changes.csv") == "t,motor.w\n0,0\n0.125,1.5\n0.25,2.75\n0.375,3.5\n0.5,3.875\n");
  CHECK(r.container.read("tables/main.csv") ==
        "t,motor.i,motor.tau\n0,10,-10\n0.125,6.5,-6.5\n0.25,4.25,-4.25\n0.25,-1,1\n0.375,-0.5,0.5\n0.5,-0.25,0.25\n");
  CHECK(r.table("changes")->string_or("kind") == "changes");
  CHECK(r.signal("motor.w")->string_or("description") == "Speed & direction");
  CHECK_FALSE(r.signal("motor.w")->contains("display_unit"));  // the unit itself is not another to show it in
  CHECK(r.signal("motor.tau")->string_or("unit") == "N.m");    // what the XML leaves out is the file's
  CHECK(r.container.read("parameters.csv") ==
        "kind,name,value,type,unit,path,description\n"
        "parameter,motor.J,0.0125,f64,kg.m2,,Inertia\n"
        "parameter,motor.k,0.05,f64,N.m/A,,Motor constant\n"
        "parameter,motor.kind,\"DC, brushed\",text,,,The motor's kind\n"
        "initial,motor.w,0,f64,rad/s,,Speed & direction\n");
}

TEST_CASE("pbr: Import › MAT reads arrays as shapes, and Booleans and integers by their types", "[pbr][convert]") {
  DsresFile f;
  f.names = {"time", "x[2]", "x[1]", "on", "off", "n", "gains[1]", "gains[2]"};
  f.descriptions = {"[s]", "Position [m]", "Position [m]", "", "", "Count", "", ""};
  f.info = {{0, 1}, {2, 2}, {2, 3}, {2, 4}, {2, -4}, {2, 5}, {1, 2}, {1, -2}};
  f.data1 = {{0, 1}, {3, 3}};
  f.data2 = {{0, 1}, {20, 21}, {10, 11}, {0, 1}, {4, 5}};
  const std::string xml =
      R"(<fmiModelDescription modelName="M"><ModelVariables>)"
      R"(<ScalarVariable name="on" variability="discrete"><Boolean /></ScalarVariable>)"
      R"(<ScalarVariable name="off" variability="discrete"><Boolean /></ScalarVariable>)"
      R"(<ScalarVariable name="n" variability="discrete"><Integer start="4" fixed="true" /></ScalarVariable>)"
      R"(<![CDATA[ <ScalarVariable name="x[1]" variability="discrete"> ]]></ModelVariables></fmiModelDescription>)";
  TempDir tmp;
  pbr::import_dsres(f.bytes(), xml, tmp.path / "arrays.pbr");
  const auto r = pbr::Results::open(tmp.path / "arrays.pbr");
  CHECK(r.signal("x")->at("shape").items().at(0).as_int() == 2);
  CHECK(r.signal("x")->string_or("unit") == "m");
  CHECK(r.container.read("tables/main.csv") == "t,x[1],x[2]\n0,10,20\n1,11,21\n");
  CHECK(r.container.read("tables/changes.csv") == "t,on,off,n\n0,0,1,4\n1,1,0,5\n");
  CHECK(r.container.read("parameters.csv") ==
        "kind,name,value,type,unit,path,description\n"
        "parameter,gains[1],3,f64,,,\nparameter,gains[2],-3,f64,,,\n"
        "initial,n,4,i64,,,Count\n");

  // nothing is written of a file that is not what it says
  const fs::path out = tmp.path / "no.pbr";
  const std::string bytes = f.bytes();
  CHECK_THROWS_AS(pbr::import_dsres(bytes.substr(0, bytes.size() - 9), {}, out), pbr::Error);
  CHECK_THROWS_AS(pbr::import_dsres("not a MAT file at all, however long it is", {}, out), pbr::Error);
  CHECK_THROWS_WITH(pbr::import_dsres(bytes, "<xml/>", out),
                    "not an _init.xml of OpenModelica: it has no ScalarVariable");
  CHECK_THROWS_AS(pbr::import_dsres(bytes, "<ScalarVariable name=", out), pbr::Error);
  DsresFile past = f;
  past.info[1] = {2, 99};
  CHECK_THROWS_WITH(pbr::import_dsres(past.bytes(), {}, out), "x[2]: dataInfo points past data_2");
  CHECK_FALSE(fs::exists(out));
  CHECK_FALSE(fs::exists(tmp.path / ".no.pbr.writing"));
}

// ---- files are opened beneath their folder, never through a link ----

namespace {

struct Places {  // a folder the library works in, and one it has nothing to do in
  TempDir tmp;
  fs::path in = fs::canonical(tmp.path) / "in", out = fs::canonical(tmp.path) / "out";
  Places() {
    fs::create_directories(in / "runs");
    fs::create_directories(out / "tables");
    std::ofstream(out / "own.txt") << "own";
    std::ofstream(out / "tables/main.csv") << "own";
  }
  void untouched() const {
    CHECK(slurp(out / "own.txt") == "own");
    CHECK(slurp(out / "tables/main.csv") == "own");
    CHECK(std::distance(fs::directory_iterator(out), fs::directory_iterator()) == 2);
    CHECK(std::distance(fs::directory_iterator(out / "tables"), fs::directory_iterator()) == 1);
  }
};

pbr::Value small_manifest() {
  return pbr::parse_manifest(
      "kind = \"results\"\nkind_version = \"1.0\"\ncreated = 2026-12-09T14:42:09Z\n[origin]\napp = \"test\"\n[results]\n");
}

void replace_by_link(const fs::path& at, const fs::path& to) {
  fs::remove_all(at);
  fs::create_symlink(to, at);
}

}  // namespace

TEST_CASE("pbr: a run of 20 000 variables writes and reads; one too large says how many fit (#1157)", "[pbr][results]") {
  TempDir tmp;
  // `count` signals in one table, each with a unit and a description of `length` characters, and one row
  const auto write = [&](const fs::path& file, std::size_t count, std::size_t length) {
    std::vector<pbr::Value> signals;
    std::vector<std::string> ids = {"t"};
    for (std::size_t i = 0; i < count; ++i) {
      pbr::Value s;
      ids.push_back("powertrain.gear_" + std::to_string(i) + ".flange_a.phi");
      s.set("id", ids.back());
      s.set("table", "main");
      s.set("unit", "rad");
      s.set("description", std::string(length, 'a'));
      signals.push_back(std::move(s));
    }
    pbr::Value m, results;
    m.set("created", pbr::Value::datetime("2026-12-28T10:00:00Z"));
    results.set("signal", pbr::Value::array(std::move(signals)));
    m.set("results", results);
    pbr::ResultsWriter w(file, m);
    w.open_table("main", ids).append(std::vector<pbr::Datum>(ids.size(), 1.0));
    w.close();
  };
  write(tmp.path / "large.pbr", 20'000, 40);
  const auto c = pbr::Container::open(tmp.path / "large.pbr");
  CHECK(c.read(std::string(pbr::kManifest)).size() > std::size_t{2} << 20);  // over the 1 MiB it was
  CHECK(c.manifest.at("results").at("signal").items().size() == 20'000);
  CHECK_THROWS_WITH(write(tmp.path / "too-large.pbr", 2'000, 10'000),
                    Catch::Matchers::ContainsSubstring("these 2000 variables is 20 MiB, over the 16 MiB") &&
                        Catch::Matchers::ContainsSubstring("like them fit"));
  CHECK(std::distance(fs::directory_iterator(tmp.path), fs::directory_iterator{}) == 1);  // nothing of it stays
}

TEST_CASE("pbr: a file is written beneath its folder, through no link", "[pbr][beneath]") {
  const Places p;
  const fs::path file = p.in / "runs/r.pbr", folder = p.in / "runs/.r.pbr.writing";
  const auto link = [](const std::string& name) {
    return Catch::Matchers::MessageMatches(Catch::Matchers::ContainsSubstring(name + " is a symbolic link"));
  };
  for (const auto form : {pbr::Form::zip, pbr::Form::folder}) {
    pbr::Writer w(file, small_manifest());
    w.append("tables/main.csv", "text/csv", "table") << "t,x\n0,1\n";

    SECTION("the manifest" + std::string(form == pbr::Form::zip ? "" : ", as a folder")) {
      replace_by_link(folder / "manifest.toml", p.out / "own.txt");
      CHECK_THROWS_MATCHES(w.write_manifest(), pbr::Refused, link("manifest.toml"));
      CHECK_THROWS_AS(w.close(form), pbr::Refused);
    }
    SECTION("a part" + std::string(form == pbr::Form::zip ? "" : ", as a folder")) {
      fs::create_symlink(p.out / "own.txt", folder / "note.txt");
      CHECK_THROWS_MATCHES(w.add("note.txt", "new", "text/plain"), pbr::Refused, link("note.txt"));
      CHECK_THROWS_AS(w.append("note.txt", "text/plain"), pbr::Refused);
    }
    SECTION("a folder of parts" + std::string(form == pbr::Form::zip ? "" : ", as a folder")) {
      replace_by_link(folder / "tables", p.out / "tables");
      CHECK_THROWS_MATCHES(w.add("tables/other.csv", "new", "text/csv"), pbr::Refused, link("tables"));
      CHECK_THROWS_AS(w.close(form), pbr::Refused);
    }
    SECTION("the folder it is written in" + std::string(form == pbr::Form::zip ? "" : ", as a folder")) {
      replace_by_link(folder, p.out);
      CHECK_THROWS_MATCHES(w.write_manifest(), pbr::Refused, link(".r.pbr.writing"));
      CHECK_THROWS_AS(w.close(form), pbr::Refused);
    }
    w.abort();
    p.untouched();
    CHECK_FALSE(fs::exists(file));
    CHECK_FALSE(fs::exists(folder));
  }
}

TEST_CASE("pbr: what is no part of a file is not packed into it", "[pbr][beneath]") {
  const Places p;
  pbr::Writer w(p.in / "r.pbr", small_manifest());
  w.add("note.txt", "a note", "text/plain");
  fs::create_symlink(p.out / "own.txt", p.in / ".r.pbr.writing/other.txt");
  CHECK_THROWS_AS(w.close(), pbr::Refused);
  CHECK_FALSE(fs::exists(p.in / "r.pbr"));
  CHECK_FALSE(fs::exists(p.in / ".r.pbr.zipping"));
  CHECK(slurp(p.in / ".r.pbr.writing/note.txt") == "a note");  // what was written stays, to be read

  // nor is a pipe waited for
  REQUIRE(::mkfifo((p.in / ".r.pbr.writing/pipe.txt").c_str(), 0600) == 0);
  CHECK_THROWS_AS(w.add("pipe.txt", "x", "text/plain"), pbr::Error);
  p.untouched();
}

TEST_CASE("pbr: a file is put in the folder it was begun in", "[pbr][beneath]") {
  const Places p;
  SECTION("a folder whose place another took") {
    pbr::Writer w(p.in / "runs/r.pbr", small_manifest());
    fs::rename(p.in / "runs", p.in / "moved");
    fs::create_symlink(p.out, p.in / "runs");
    w.close();
    CHECK(fs::exists(p.in / "moved/r.pbr"));
  }
  SECTION("in a folder where no link is followed") {
    pbr::no_links_in(p.in);
    pbr::Writer w(p.in / "runs/r.pbr", small_manifest());
    replace_by_link(p.in / "runs", p.out);
    CHECK_THROWS_AS(w.close(), pbr::Refused);
    CHECK_THROWS_AS(pbr::Writer(p.in / "runs/s.pbr", small_manifest()), pbr::Refused);
    CHECK_THROWS_AS(pbr::zip_folder(p.in / "runs", p.in / "z.pbr"), pbr::Refused);
  }
  SECTION("the names it takes on the way") {
    pbr::Writer w(p.in / "r.pbr", small_manifest());
    fs::create_symlink(p.out / "own.txt", p.in / ".r.pbr.zipping");
    CHECK_THROWS_AS(w.close(), pbr::Refused);
  }
  p.untouched();
}

TEST_CASE("pbr: a file is read beneath its folder, through no link", "[pbr][beneath]") {
  const Places p;
  pbr::no_links_in(p.in);
  for (const char* name : {"runs/zip.pbr", "runs/folder.pbr"}) {
    pbr::Writer w(p.in / name, small_manifest());
    w.add("note.txt", "a note", "text/plain");
    w.close(std::string(name).ends_with("zip.pbr") ? pbr::Form::zip : pbr::Form::folder);
  }
  const auto zip = pbr::Container::open(p.in / "runs/zip.pbr"), folder = pbr::Container::open(p.in / "runs/folder.pbr");
  CHECK(zip.read("note.txt") == "a note");
  CHECK(folder.read("note.txt") == "a note");

  replace_by_link(p.in / "runs/folder.pbr/note.txt", p.out / "own.txt");
  CHECK_THROWS_AS(folder.read("note.txt"), pbr::Refused);
  CHECK_THROWS_AS(pbr::Container::open(p.in / "runs/folder.pbr"), pbr::Refused);

  fs::rename(p.in / "runs", p.out / "runs");
  fs::create_symlink(p.out / "runs", p.in / "runs");
  CHECK_THROWS_AS(zip.read("note.txt"), pbr::Refused);
  CHECK_THROWS_AS(pbr::Container::open(p.in / "runs/zip.pbr"), pbr::Refused);
  fs::remove(p.in / "runs");
  fs::rename(p.out / "runs", p.in / "runs");
  CHECK(zip.read("note.txt") == "a note");
  p.untouched();
}

TEST_CASE("pbr: a person's own links lead to their files as before", "[pbr][beneath]") {
  const Places p;
  fs::create_symlink(p.in / "runs", p.in / "latest");
  {
    pbr::Writer w(p.in / "latest/deep/er/r.pbr", small_manifest());
    w.add("note.txt", "a note", "text/plain");
    w.close();
  }
  CHECK(fs::exists(p.in / "runs/deep/er/r.pbr"));
  fs::create_symlink(p.in / "runs/deep/er/r.pbr", p.in / "last.pbr");
  CHECK(pbr::Container::open(p.in / "last.pbr").read("note.txt") == "a note");
  CHECK(pbr::Container::open(p.in / "latest/deep/er/r.pbr").read("note.txt") == "a note");
}

namespace {

// ---- a file written again takes the entries it doesn't change as they are (#1162) ----

void put_le(std::string& s, std::uint64_t v, int bytes) {
  for (int i = 0; i < bytes; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}

std::uint32_t crc32_of(const std::string& s) {
  std::uint32_t c = 0xFFFFFFFF;
  for (const char b : s) {
    c ^= static_cast<unsigned char>(b);
    for (int i = 0; i < 8; ++i) c = (c >> 1) ^ (0xEDB88320 & (0U - (c & 1)));
  }
  return ~c;
}

// Deflate's stored blocks: a writer that compressed the text again would not make them.
std::string stored_blocks(const std::string& s) {
  std::string out;
  std::size_t at = 0;
  do {
    const std::size_t n = std::min<std::size_t>(s.size() - at, 0xFFFF);
    out += static_cast<char>(at + n == s.size() ? 1 : 0);
    put_le(out, n, 2);
    put_le(out, ~n & 0xFFFF, 2);
    out += s.substr(at, n);
    at += n;
  } while (at < s.size());
  return out;
}

// A zip made here, as no writer of ours makes one: the manifest first, then each part, the CSV and TOML ones deflated in
// stored blocks and the others stored; parameters.csv with its CRC and sizes after its bytes (a data descriptor).
void zip_by_hand(const fs::path& path, const std::map<std::string, std::string>& parts) {
  std::vector<std::string> names = {"manifest.toml"};
  for (const auto& [name, data] : parts)
    if (name != "manifest.toml") names.push_back(name);
  std::string zip, central;
  for (const auto& name : names) {
    const std::string& data = parts.at(name);
    const bool deflated = name != "manifest.toml" && (name.ends_with(".csv") || name.ends_with(".toml"));
    const std::string packed = deflated ? stored_blocks(data) : data;
    const std::size_t offset = zip.size();
    const bool after = name == "parameters.csv";
    const auto header = [&](std::string& to, bool said) {
      put_le(to, after ? 0x808 : 0x800, 2);
      put_le(to, deflated ? 8 : 0, 2);
      put_le(to, 0, 2);
      put_le(to, 0x21, 2);
      put_le(to, said ? crc32_of(data) : 0, 4);
      put_le(to, said ? packed.size() : 0, 4);
      put_le(to, said ? data.size() : 0, 4);
      put_le(to, name.size(), 2);
      put_le(to, 0, 2);
    };
    put_le(zip, 0x04034b50, 4);
    put_le(zip, 20, 2);
    header(zip, !after);
    zip += name + packed;
    if (after) {
      put_le(zip, 0x08074b50, 4);
      put_le(zip, crc32_of(data), 4);
      put_le(zip, packed.size(), 4);
      put_le(zip, data.size(), 4);
    }
    put_le(central, 0x02014b50, 4);
    put_le(central, 0x0314, 2);
    put_le(central, 20, 2);
    header(central, true);
    put_le(central, 0, 6);  // no comment, the first disk, no internal attributes
    put_le(central, std::uint32_t{0644} << 16, 4);
    put_le(central, offset, 4);
    central += name;
  }
  std::string end;
  put_le(end, 0x06054b50, 4);
  put_le(end, 0, 4);
  put_le(end, names.size(), 2);
  put_le(end, names.size(), 2);
  put_le(end, central.size(), 4);
  put_le(end, zip.size(), 4);
  put_le(end, 0, 2);
  std::ofstream(path, std::ios::binary) << zip << central << end;
}

// Each entry as it lies in the zip: what the directory says of it, and its bytes.
std::map<std::string, std::tuple<int, std::uint32_t, std::uint64_t, std::string>> entries_of(const fs::path& zip) {
  const std::string file = slurp(zip);
  const auto le16 = [&](std::size_t at) {
    return static_cast<std::size_t>(static_cast<unsigned char>(file[at]) | static_cast<unsigned char>(file[at + 1]) << 8);
  };
  std::map<std::string, std::tuple<int, std::uint32_t, std::uint64_t, std::string>> out;
  for (const auto& e : pbr::read_zip_directory(pbr::Beneath::to_read(zip))) {
    const auto at = static_cast<std::size_t>(e.offset);
    out[e.name] = {e.method, e.crc, e.size, file.substr(at + 30 + le16(at + 26) + le16(at + 28), e.compressed)};
  }
  return out;
}

const std::string kBlob = "extensions/me/blob.bin";

// A results file with a table, parameters and a binary part, in a zip no writer of ours made. Each part's bytes.
std::map<std::string, std::string> by_hand(const fs::path& path) {
  const fs::path made = path.string() + ".made";
  write_small(made);
  std::string blob;
  for (int i = 0; i < 100'000; ++i) blob += static_cast<char>(i % 251);
  pbr::rewrite(made, made, {}, {{kBlob, blob}});
  std::map<std::string, std::string> parts;
  {
    const auto c = pbr::Container::open(made);
    parts["manifest.toml"] = c.read("manifest.toml");
    for (const auto& [name, part] : c.parts) parts[name] = c.read(name);
  }
  fs::remove(made);
  zip_by_hand(path, parts);
  return parts;
}

pbr::ResultsPatch titled(const std::string& title) {
  pbr::ResultsPatch patch;
  patch.title = title;
  return patch;
}

}  // namespace

TEST_CASE("pbr: a file written again takes the entries it doesn't change as they are (#1162)", "[pbr][edit]") {
  TempDir tmp;
  const fs::path source = tmp.path / "a.pbr", out = tmp.path / "b.pbr";
  const auto parts = by_hand(source);
  const auto was = entries_of(source);
  REQUIRE(std::get<0>(was.at("tables/main.csv")) == 8);
  const auto kept = [&](const fs::path& file, const std::vector<std::string>& names) {
    const auto now = entries_of(file);
    for (const auto& name : names) {
      CAPTURE(file, name);
      CHECK(now.at(name) == was.at(name));
    }
    for (const auto& [part, status] : pbr::Results::open(file).check()) CHECK(status == "ok");
  };
  const std::vector<std::string> every = {"tables/main.csv", "parameters.csv", kBlob};
  const auto by_me = by("articula", "a@one", "2026-12-14T10:00:00Z");

  CHECK(pbr::patch_results(source, out, titled("Renamed"), by_me) == 1);
  kept(out, every);
  CHECK(pbr::Results::open(out).manifest().at("title").as_string() == "Renamed");
  CHECK(entries_of(out).at("manifest.toml") != was.at("manifest.toml"));

  pbr::rewrite(source, out);
  kept(out, every);

  fs::copy_file(source, out, fs::copy_options::overwrite_existing);
  CHECK(edit(out, {pbr::SetSignal{.signal = "x", .unit = "mm"}}) == 1);  // in place
  kept(out, every);

  pbr::subset_results(source, tmp.path / "all.pbr", {.signals = std::vector<std::string>{"x", "v"}});
  kept(tmp.path / "all.pbr", every);

  // a part that changes is written anew, the others not
  const std::string table = "t,x,v\n0,1,2\n";
  pbr::rewrite(source, out, {}, {{"tables/main.csv", table}});
  kept(out, {"parameters.csv", kBlob});
  CHECK(entries_of(out).at("tables/main.csv") != was.at("tables/main.csv"));
  CHECK(pbr::Container::open(out).read("tables/main.csv") == table);

  // the folder form has each part's own bytes, and gives them to a zip again
  const fs::path folder = tmp.path / "f.pbr", again = tmp.path / "g.pbr";
  pbr::rewrite(source, folder, {}, {}, pbr::Form::folder);
  for (const auto& name : every) CHECK(files_of(folder).at(name) == parts.at(name));
  pbr::rewrite(folder, again);
  for (const auto& name : every) CHECK(pbr::Container::open(again).read(name) == parts.at(name));
  for (const auto& name : every) CHECK(files_of(folder).at(name) == parts.at(name));  // nothing was moved away
  CHECK(entries_of(source) == was);
  CHECK(hidden_in(tmp.path).empty());
}

TEST_CASE("pbr: a damaged entry goes over as it is, and reading it says so (#1162)", "[pbr][edit]") {
  TempDir tmp;
  const fs::path source = tmp.path / "a.pbr", out = tmp.path / "b.pbr";
  const auto parts = by_hand(source);
  std::string bytes = slurp(source);
  const auto at = bytes.find(parts.at(kBlob));
  REQUIRE(at != std::string::npos);
  bytes[at + 500] = static_cast<char>(bytes[at + 500] ^ 1);
  std::ofstream(source, std::ios::binary) << bytes;
  const auto damaged = entries_of(source).at(kBlob);

  CHECK(pbr::patch_results(source, out, titled("Renamed"), by("articula", "a@one", "2026-12-14T10:00:00Z")) == 1);
  CHECK(entries_of(out).at(kBlob) == damaged);
  CHECK_THROWS_WITH(pbr::Container::open(out).read(kBlob), Catch::Matchers::ContainsSubstring("CRC"));
  // into a folder it is inflated, so it is found at once, and nothing is left
  CHECK_THROWS_WITH(pbr::rewrite(source, tmp.path / "f.pbr", {}, {}, pbr::Form::folder),
                    Catch::Matchers::ContainsSubstring("CRC"));
  CHECK(!fs::exists(tmp.path / "f.pbr"));
  CHECK(hidden_in(tmp.path).empty());
}

TEST_CASE("pbr: an entry whose local header says something else than the directory is not copied (#1162)",
          "[pbr][edit]") {
  TempDir tmp;
  const fs::path source = tmp.path / "a.pbr";
  by_hand(source);
  const std::string whole = slurp(source);
  std::size_t local = 0;
  for (const auto& e : pbr::read_zip_directory(pbr::Beneath::to_read(source)))
    if (e.name == kBlob) local = static_cast<std::size_t>(e.offset);
  REQUIRE(local > 0);
  const std::size_t record = whole.rfind(kBlob) - 46;  // its record in the central directory
  const auto refused = [&](std::string bytes, const std::string& why) {
    CAPTURE(why);
    std::ofstream(source, std::ios::binary) << bytes;
    CHECK_THROWS_MATCHES(pbr::rewrite(source, source), pbr::Refused,
                         Catch::Matchers::MessageMatches(Catch::Matchers::ContainsSubstring(why)));
    CHECK(slurp(source) == bytes);
    CHECK(hidden_in(tmp.path).empty());
  };
  const auto with = [&](std::size_t at, char byte) {
    std::string bytes = whole;
    bytes[at] = byte;
    return bytes;
  };
  const std::string says = "its local header doesn't say";
  refused(with(local, 'X'), "no local header");
  refused(with(local + 30, 'X'), says);                                   // another name
  refused(with(local + 8, 8), says);                                      // another method
  refused(with(local + 6, 1), says);                                      // encrypted
  refused(with(record + 20, '\x01'), "it is stored, yet its two sizes");  // the compressed size alone
  std::string longer = whole;
  longer[record + 23] = longer[record + 27] = '\x7f';  // both sizes past the end of the file
  refused(longer, "its bytes end early");
}
