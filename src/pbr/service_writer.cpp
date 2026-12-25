// A run written through the pbr service: ResultsWriter's calls as requests on write/{id} (docs/pbr/api.md 2.3). Tables
// and their rows, which come while a run goes, are sent by a thread of the writer's; every other call waits for its
// answer. Rows go as columns frames, a batch at a time; the manifest is kept here, and what changed in it goes with the
// next table and with the last request.
#include <paperboat/pbr/service_writer.hpp>

#include <bit>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <set>
#include <thread>

#include <nlohmann/json.hpp>

#include "internal.hpp"

namespace paperboat::pbr {

using ojson = nlohmann::ordered_json;

namespace {

constexpr std::size_t kBatchRows = 65536;                    // the most rows of a table in one request,
constexpr std::size_t kBatchBytes = std::size_t{4} << 20;    // about their bytes,
constexpr std::size_t kRecordsBytes = std::size_t{1} << 20;  // and those of an events, parameters or log request
constexpr std::size_t kWaitingBytes = std::size_t{64} << 20;  // of rows made faster than the service writes them: then a flush waits

// The container's keys the service writes itself.
bool services_own(const std::string& key) {
  static const std::set<std::string> own = {"format", "kind", "version", "kind_version", "state", "part", "edit"};
  return own.contains(key);
}

// A manifest's value as JSON; `at` is where it is. JSON has no time: the service makes one of the text at these keys and
// of none elsewhere, and it has no number that is not finite.
ojson said(const Value& v, const std::string& at) {
  static const std::set<std::string> times = {"created", "results.run.started", "results.run.finished", "results.signal.start_date"};
  if (v.is_datetime() != times.contains(at)) throw Error("the pbr service takes " + at + (v.is_datetime() ? " as no date and time" : " as a date and time"));
  switch (v.type()) {
    case Value::Type::boolean: return v.as_bool();
    case Value::Type::integer: return v.as_int();
    case Value::Type::floating:
      if (!std::isfinite(v.as_double())) throw Error("the pbr service takes no " + format_double(v.as_double()) + " in a manifest: " + at);
      return v.as_double();
    case Value::Type::string:
    case Value::Type::datetime: return v.as_string();
    case Value::Type::array: {
      ojson a = ojson::array();
      for (const auto& x : v.items()) a.push_back(said(x, at));
      return a;
    }
    case Value::Type::table: {
      ojson o = ojson::object();
      for (std::size_t i = 0; i < v.size(); ++i) o[v.keys()[i]] = said(v.items()[i], at.empty() ? v.keys()[i] : at + "." + v.keys()[i]);
      return o;
    }
  }
  return nullptr;
}

// A table's entry without what the service adds.
ojson said_table(const Value& entry) {
  ojson table = said(entry, "results.table");
  table.erase("part");
  table.erase("rows");
  return table;
}

std::string text(const ojson& j) { return j.dump(-1, ' ', false, ojson::error_handler_t::replace); }

ojson opt(const std::optional<std::string>& s) { return s ? ojson(*s) : ojson(nullptr); }
ojson opt(const std::optional<double>& x) {
  if (!x) return nullptr;
  return std::isfinite(*x) ? ojson(*x) : ojson(format_double(*x));
}

}  // namespace

struct ServiceWriter::State {
  // A table's rows, held until there are some to send: a column's values one after another, as a frame has them; a
  // table with text as CSV.
  class Rows : public RunWriter::TableRows {
   public:
    Rows(State& writer, std::string id, std::vector<std::string> ids, std::vector<std::string> types)
        : writer_(writer), id_(std::move(id)), ids_(std::move(ids)), types_(std::move(types)), columns_(ids_.size()), csv_(std::ranges::find(types_, "text") != types_.end()) {
      for (std::size_t i = 0; i < types_.size(); ++i) columns_[i].width = types_[i] == "bool" ? 1 : 8;
    }

    void append(const std::vector<Datum>& given) override {
      if (given.size() != ids_.size())
        throw Error("table " + id_ + ": " + std::to_string(given.size()) + " values for " + std::to_string(ids_.size()) + " columns");
      std::vector<Datum> row;  // whole, before any column has a value of it
      for (std::size_t i = 0; i < given.size(); ++i) {
        try {
          row.push_back(std::holds_alternative<std::monostate>(given[i]) ? Datum() : typed(given[i], types_[i]));
        } catch (const Error& e) {
          throw Error("table " + id_ + ", column " + ids_[i] + ": " + e.what());
        }
      }
      if (csv_) {
        Row cells;
        for (std::size_t i = 0; i < row.size(); ++i) cells.push_back(to_cell(row[i], types_[i]));
        text_ += format_row(cells);
      } else {
        for (std::size_t i = 0; i < row.size(); ++i) columns_[i].push(row[i], held_);
      }
      ++held_;
      ++rows_;
      if (held_ >= kBatchRows || (csv_ ? text_.size() : held_ * ids_.size() * 8) >= kBatchBytes) flush();
    }

    void flush() override {
      if (held_ == 0) return;
      std::string body = std::move(text_);
      if (!csv_) {
        ojson head = {{"columns", ojson::array()}, {"rows", held_}};
        std::string values;
        for (std::size_t i = 0; i < ids_.size(); ++i) {
          Column& c = columns_[i];
          ojson column = {{"id", ids_[i]}, {"type", types_[i]}};
          values += c.values;
          if (!c.missing.empty()) {
            column["missing"] = true;
            c.missing.resize((held_ + 7) / 8);
            values += c.missing;
          }
          head["columns"].push_back(std::move(column));
          c.values.clear();
          c.missing.clear();
        }
        body = text(head) + "\n" + values;
      }
      text_.clear();
      held_ = 0;
      writer_.later({"POST", "results/rows", std::move(body), {{"table", id_}}, csv_ ? "text/csv" : "application/vnd.paperboat.columns"});
    }

    std::int64_t rows() const override { return rows_; }

   private:
    struct Column {
      std::size_t width = 8;
      std::string values = {}, missing = {};  // missing: a bit a row, as far as the last one that has no value

      void push(const Datum& d, std::size_t row) {
        std::uint64_t bits = 0;
        if (const auto* x = std::get_if<double>(&d)) bits = std::bit_cast<std::uint64_t>(*x);
        else if (const auto* i = std::get_if<std::int64_t>(&d)) bits = std::bit_cast<std::uint64_t>(*i);
        else if (const auto* b = std::get_if<bool>(&d)) bits = *b ? 1 : 0;
        else {
          missing.resize(row / 8 + 1);
          missing.back() = static_cast<char>(static_cast<unsigned char>(missing.back()) | (1u << (row % 8)));
        }
        for (std::size_t k = 0; k < width; ++k) values += static_cast<char>((bits >> (8 * k)) & 0xFF);
      }
    };
    State& writer_;
    std::string id_;
    std::vector<std::string> ids_, types_;
    std::vector<Column> columns_;
    bool csv_;
    std::string text_ = {};
    std::size_t held_ = 0;
    std::int64_t rows_ = 0;
  };

  struct Call {
    std::string method, what;  // what: after write/{id}/
    std::string body = {};
    std::vector<std::pair<std::string, std::string>> query = {};
    std::string type = "application/json";
  };

  Client service;
  bool kept = false;
  std::string root = {}, id = {}, path = {};
  Value manifest = {}, told = {};  // told: as the service was given it
  std::map<std::string, std::unique_ptr<Rows>> tables = {};

  // The thread that sends what a run's own must not wait for, and says that this writer is still there
  std::mutex mutex = {};
  std::condition_variable change = {};
  std::deque<Call> calls = {};     // to send, in order; the first may be on its way
  std::size_t waiting = 0;         // the bytes of their bodies
  std::exception_ptr wrong = {};   // why one of them was not taken: none after it is sent
  bool ended = false;
  std::thread sender = {};

  explicit State(Client s) : service(std::move(s)) {}
  ~State() { end(); }

  void work(std::chrono::milliseconds alive) {
    std::unique_lock lock(mutex);
    while (true) {
      const bool any = change.wait_for(lock, alive, [&] { return ended || !calls.empty(); });
      if (any && calls.empty()) return;
      Call call = any ? std::move(calls.front()) : Call{"POST", ""};
      const std::size_t bytes = call.body.size();
      lock.unlock();
      std::exception_ptr why;
      try {
        ask(std::move(call));
      } catch (const std::exception&) {
        if (any) why = std::current_exception();  // else the next call says what is wrong
      }
      lock.lock();
      if (!any) continue;
      waiting -= bytes;
      calls.pop_front();
      if (why) wrong = why, calls.clear(), waiting = 0;
      change.notify_all();
    }
  }

  // Sent by the thread, after what is to be sent already; an Error of one before it, which may be long past.
  void later(Call call) {
    std::unique_lock lock(mutex);
    if (ended) {
      lock.unlock();
      ask(std::move(call));
      return;
    }
    change.wait(lock, [&] { return wrong || waiting < kWaitingBytes; });
    if (wrong) std::rethrow_exception(wrong);
    waiting += call.body.size();
    calls.push_back(std::move(call));
    change.notify_all();
  }

  // Sent now, once all before it has been; its answer.
  std::string send(Call call) {
    {
      std::unique_lock lock(mutex);
      change.wait(lock, [&] { return calls.empty(); });
      if (wrong) std::rethrow_exception(wrong);
    }
    return ask(std::move(call));
  }

  void end() {  // when all of it has been sent
    {
      const std::lock_guard lock(mutex);
      ended = true;
    }
    change.notify_all();
    if (sender.joinable()) sender.join();
  }

  std::string ask(Call call) const {
    if (!root.empty()) call.query.emplace_back("root", root);
    return service.take({call.method, "write/" + id + (call.what.empty() ? "" : "/" + call.what), std::move(call.query), {{"content-type", call.type}}, std::move(call.body)});
  }

  void records(const std::string& what, std::size_t n, const std::function<ojson(std::size_t)>& row) {
    std::size_t i = 0;
    do {  // one request for no rows, too: the part is then there, with its header
      std::string body = R"({"rows":[)";
      for (const std::size_t first = i; i < n && body.size() < kRecordsBytes; ++i) body += (i > first ? "," : "") + text(row(i));
      send({"POST", what, body + "]}"});
    } while (i < n);
  }

  Rows& begin(const std::string& table, const std::vector<std::string>& ids, std::vector<std::string> types) {
    Value& entry = table_entry(manifest, table);
    const std::string part = "tables/" + table + ".csv";
    if (entry.string_or("part", part) != part) throw Error("the pbr service writes table " + table + " as " + part);
    ojson signals = ojson::array();
    const std::set<std::string> columns(ids.begin(), ids.end());
    for (const auto& s : manifest.at("results").at("signal").items()) {
      const auto elements = element_ids(s);
      if (s.string_or("table") == table && std::ranges::any_of(elements, [&](const auto& e) { return columns.contains(e); }))
        signals.push_back(said(s, "results.signal"));
    }
    ojson body = {{"table", said_table(entry)}, {"signals", std::move(signals)}, {"columns", ids}};
    ojson news = changes();  // so that a run that stops has it, as the library's writer leaves one
    news.erase("results");
    if (!news.empty()) body["manifest"] = news;
    later({"POST", "results/table", text(body)});
    for (const auto& [key, value] : news.items()) told.set(key, manifest.at(key));
    entry.set("part", part);
    return *(tables[table] = std::make_unique<Rows>(*this, table, ids, std::move(types)));
  }

  // What the manifest has now and was not told: a table's keys each by itself, as the service merges them; the tables
  // and signals whole, in their order.
  ojson changes() const {
    ojson out = ojson::object();
    for (std::size_t i = 0; i < manifest.size(); ++i) {
      const std::string& key = manifest.keys()[i];
      const Value& v = manifest.items()[i];
      const Value* was = told.find(key);
      if (services_own(key) || (was && *was == v)) continue;
      out[key] = said(v, key);
      if (key != "results") continue;
      for (std::size_t k = 0; k < v.size(); ++k)  // a secret of the solver's settings is taken out, and counted, once
        if (const Value* had = was ? was->find(v.keys()[k]) : nullptr; had && *had == v.items()[k]) out[key].erase(v.keys()[k]);
      if (const Value* list = v.find("table")) {
        out[key]["table"] = ojson::array();
        for (const auto& t : list->items()) out[key]["table"].push_back(said_table(t));
      }
    }
    return out;
  }
};

ServiceWriter::ServiceWriter(Client service, Place place, Value manifest, std::chrono::milliseconds alive)
    : state_(std::make_unique<State>(std::move(service))) {
  State& s = *state_;
  s.kept = !place.spool.empty();
  s.root = s.kept ? "spool:" + place.spool : place.root;
  s.manifest = std::move(manifest);
  if (s.manifest.string_or("kind", "results") != "results") throw Error("a run is a results file, not " + s.manifest.string_or("kind"));
  for (const auto& key : s.manifest.keys())
    if (key != "kind" && services_own(key)) throw Error("the pbr service writes a manifest's " + key + " itself");
  begin_results(s.manifest);

  ojson given = ojson::object();
  for (std::size_t i = 0; i < s.manifest.size(); ++i)
    if (const std::string& key = s.manifest.keys()[i]; key != "kind") given[key] = said(s.manifest.items()[i], key);
  s.told = s.manifest;
  for (const char* list : {"table", "signal"}) {  // told as each table begins
    given["results"].erase(list);
    s.told.find("results")->erase(list);
  }
  ojson body = {{"kind", "results"}, {"manifest", std::move(given)}};
  for (const auto& [key, value] : std::map<std::string, std::string>{{"spool", place.spool}, {"path", place.path}, {"name", place.name}, {"dir", place.dir}})
    if (!value.empty()) body[key] = value;
  if (place.keep) body["keep"] = place.keep;
  if (place.group) body["group"] = *place.group;
  if (place.automatic) body["auto"] = true;
  std::vector<std::pair<std::string, std::string>> query;
  if (!s.kept && !s.root.empty()) query.emplace_back("root", s.root);
  const auto made = ojson::parse(s.service.take({"POST", "write", std::move(query), {}, text(body)}));
  s.id = made.at("id").get<std::string>();
  s.path = made.at("path").get<std::string>();
  s.sender = std::thread([&s, alive] { s.work(alive); });
}

ServiceWriter::~ServiceWriter() = default;

const std::string& ServiceWriter::path() const { return state_->path; }
Value& ServiceWriter::manifest() { return state_->manifest; }

RunWriter::TableRows& ServiceWriter::open_table(const std::string& table_id, const std::vector<std::string>& ids) {
  return state_->begin(table_id, ids, column_types(state_->manifest, table_id, ids, nullptr));
}

void ServiceWriter::table(const std::string& table_id, const std::vector<Column>& columns) {
  const auto ids = column_ids(table_id, columns);
  State::Rows& rows = state_->begin(table_id, ids, column_types(state_->manifest, table_id, ids, &columns));
  append_columns(rows, columns);
  rows.flush();
}

void ServiceWriter::source(const std::string& path, std::string_view data, const std::string& copied, const std::string& role) {
  std::vector<std::pair<std::string, std::string>> query = {{"path", path}};
  if (!copied.empty()) query.emplace_back("copied", copied);
  if (!role.empty()) query.emplace_back("role", role);
  const auto said = ojson::parse(state_->send({"POST", "source", std::string(data), std::move(query), "application/octet-stream"}));
  Value& entry = source_entry(state_->manifest, path, role);
  entry.set("sha256", said.at("sha256").get<std::string>());
  entry.set("bytes", said.at("bytes").get<std::int64_t>());
  if (said.at("copied").is_string()) entry.set("copied", said["copied"].get<std::string>());
  else entry.erase("copied");
}

void ServiceWriter::add(const std::string& path, std::string_view data, const std::string& type, const std::string& role) {
  std::vector<std::pair<std::string, std::string>> query = {{"part", path}, {"type", type}};
  if (!role.empty()) query.emplace_back("role", role);
  state_->send({"PUT", "part", std::string(data), std::move(query), "application/octet-stream"});
}

void ServiceWriter::append(const std::string& path, std::string_view data) {
  state_->send({"POST", "append", std::string(data), {{"part", path}}, "application/octet-stream"});
}

void ServiceWriter::events(const std::vector<Event>& rows) {
  state_->records("results/events", rows.size(), [&](std::size_t i) {
    const Event& e = rows[i];
    ojson row = {{"t", opt(e.t)}, {"kind", opt(e.kind)}, {"name", opt(e.name)}, {"value", opt(e.value)}, {"note", opt(e.note)}};
    if (e.signal) row["signal"] = *e.signal;
    return row;
  });
}

void ServiceWriter::parameters(const std::vector<Parameter>& rows) {
  state_->records("results/parameters", rows.size(), [&](std::size_t i) {
    const Parameter& p = rows[i];
    const auto [value, type] = spelt_value(p);
    return ojson{{"kind", opt(p.kind)}, {"name", opt(p.name)}, {"value", opt(value)}, {"type", type}, {"unit", opt(p.unit)}, {"path", opt(p.path)}, {"description", opt(p.description)}};
  });
}

void ServiceWriter::log(const std::vector<LogLine>& rows) {
  state_->records("results/log", rows.size(), [&](std::size_t i) {
    const LogLine& l = rows[i];
    return ojson{{"wall", opt(l.wall)}, {"t", opt(l.t)}, {"level", opt(l.level)}, {"source", opt(l.source)}, {"text", opt(l.text)}};
  });
}

void ServiceWriter::close(Form form) {
  State& s = *state_;
  if ((form == Form::folder) != s.kept) throw Error("the pbr service writes a kept run as a folder and any other file as a zip");
  for (const auto& [id, rows] : s.tables) {
    rows->flush();
    table_entry(s.manifest, id).set("rows", rows->rows());
  }
  make_doubles(s.manifest);
  s.end();
  s.send({"POST", "finish", text({{"manifest", s.changes()}})});
}

void ServiceWriter::abort() {
  {
    const std::lock_guard lock(state_->mutex);
    if (state_->calls.size() > 1) state_->calls.resize(1);  // the first may be on its way
  }
  state_->end();
  try {
    state_->ask({"DELETE", ""});
  } catch (const Error&) {
    // it went with the service, or was closed
  }
}

}  // namespace paperboat::pbr
