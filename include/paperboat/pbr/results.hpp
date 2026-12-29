#pragma once
// The results kind of the Paperboat container (paperboat's docs/pbr/results.md): a run's signals, events, parameters
// and log.
//
//   auto r = paperboat::pbr::Results::open("runs/motor-step.pbr");
//   auto s = r.series("motor.w");                         // s.t, s.value (a vector's elements row-major), its entry
//   auto cols = r.columns("main");                        // {t, motor.w, ...}, each a column of cells
//
//   paperboat::pbr::ResultsWriter w("run.pbr", manifest); // a run as it goes: rows appended and flushed
//   auto& rows = w.open_table("main", {"t", "x"});
//   rows.append({0.0, 1.0});
//   w.close();
//
// Every double is written in the container's one spelling and read back bit for bit; what a newer minor adds is kept
// on rewrite and counted in `unknown`.
#include <paperboat/pbr/pbr.hpp>

#include <deque>
#include <map>
#include <set>
#include <variant>

namespace paperboat::pbr {

inline constexpr std::string_view kResultsVersion = "1.1";  // the newest results kind spec this library writes
inline constexpr std::size_t kCopyLimit = std::size_t{8} << 20;  // the plain-text sources copied in, in all (4.1)

// A table's cell as a value: missing, f64, i64, bool or text.
using Datum = std::variant<std::monostate, double, std::int64_t, bool, std::string>;

std::vector<std::string> element_ids(const Value& signal);  // its id, or pos[1], R[1,2]: 1-based, row-major
Datum decode(const Cell& cell, std::string_view type);       // a cell's text as its type's value
std::string signal_type(const Value& signal);                // its type, f64 when it says none

struct Column {
  std::string id;
  std::vector<Datum> values;
};

struct Series {
  const Value* signal = nullptr;  // its [[results.signal]] entry, in the Results it came from
  std::vector<double> t;
  std::vector<std::vector<Datum>> value;  // a row's value: one datum, or a vector's or matrix's elements row-major
};

// events.csv, parameters.csv and log.csv's rows. Read, every cell is its text but t; a missing cell is nullopt.
struct Event {
  std::optional<double> t = {};
  std::optional<std::string> kind = {}, name = {}, value = {}, note = {}, signal = {};
};
struct Parameter {
  std::optional<std::string> kind = {}, name = {};
  Datum value = {};  // read: its text, spelt as `type` says; written: a value, spelt as its type
  std::optional<std::string> type = {}, unit = {}, path = {}, description = {};
};
struct LogLine {
  std::optional<std::string> wall = {};  // RFC 3339 with Z
  std::optional<double> t = {};
  std::optional<std::string> level = {}, source = {}, text = {};
};

// A results file opened for reading: an Error unless it opens as results 1.x.
class Results {
 public:
  static Results open(const std::filesystem::path& source);
  static Results of(Container c);  // the same of a container already open

  Container container;
  const Value& manifest() const { return container.manifest; }
  std::vector<const Value*> tables;   // [[results.table]], in order
  std::vector<const Value*> signals;  // [[results.signal]] of a type this reader knows, in order
  const std::vector<std::string>& unknown() const { return container.unknown; }
  bool stopped() const { return container.stopped; }

  const Value* table(std::string_view id) const;
  const Value* signal(std::string_view id) const;
  const Value* primary_source() const;  // the first [[source]] whose role is flow, model, script or cell

  // A table's known columns, t and each signal's (a vector's elements by their ids), in the header's order.
  std::vector<Column> columns(std::string_view table_id) const;
  // A table's rows as they are read: `row` gets each known column's value, in columns()' order; false at the end.
  class TableRows {
   public:
    const std::vector<std::string>& ids() const { return ids_; }
    bool next(std::vector<Datum>& row);

   private:
    friend class Results;
    TableRows(Rows rows, std::vector<std::pair<std::size_t, std::string>> keep, std::vector<std::string> ids);
    Rows rows_;
    std::vector<std::pair<std::size_t, std::string>> keep_;  // the header's index and the column's type
    std::vector<std::string> ids_;
    Row cells_;
  };
  TableRows rows(std::string_view table_id) const;
  Series series(std::string_view signal_id) const;

  std::vector<Event> events() const;
  std::vector<Parameter> parameters() const;
  std::vector<LogLine> log() const;
  std::map<std::string, std::string> check() const;  // every part's hash: "ok", "wrong" or "unchecked"

 private:
  explicit Results(Container c);
  std::vector<std::pair<std::string, std::string>> types(std::string_view table_id) const;
};

// What writes a run as it goes: ResultsWriter in this program, or ServiceWriter (service_writer.hpp) through the pbr
// service. The calls are the same and so are the file's bytes, so an app holds the one it has as a RunWriter.
class RunWriter {
 public:
  // A table being written row by row: append(row), a value per column in order; flush() to see it on disk.
  class TableRows {
   public:
    virtual ~TableRows() = default;
    virtual void append(const std::vector<Datum>& row) = 0;
    virtual void flush() = 0;
    virtual std::int64_t rows() const = 0;
  };

  virtual ~RunWriter() = default;
  virtual Value& manifest() = 0;
  virtual TableRows& open_table(const std::string& table_id, const std::vector<std::string>& ids) = 0;  // t first
  virtual void table(const std::string& table_id, const std::vector<Column>& columns) = 0;  // a whole table, t first
  // A source that made the run (container.md 4.1): its hash and size in its [[source]] (added with `role` when the
  // manifest has none for `path`); plain text is copied in, up to the writer's limit, to `copied` (by default
  // sources/<path>, a package's file under the package's path less .pst).
  virtual void source(const std::string& path, std::string_view data, const std::string& copied = {},
                      const std::string& role = {}) = 0;
  // Any other part, whole: an app's own under extensions/<app>/ (container.md 5.2).
  virtual void add(const std::string& path, std::string_view data, const std::string& type,
                   const std::string& role = {}) = 0;
  virtual void append(const std::string& path, std::string_view data) = 0;  // bytes at the end of a text part, begun if need be
  virtual void events(const std::vector<Event>& rows) = 0;                  // more may follow
  virtual void parameters(const std::vector<Parameter>& rows) = 0;  // a value that isn't text is spelt as its type; more may follow
  virtual void log(const std::vector<LogLine>& rows) = 0;           // more may follow
  virtual void close(Form form = Form::zip) = 0;
  virtual void abort() = 0;
};

// Whether a setting of this name is a secret, all of it: a name that ends in password, passwd, secret, token, api_key or
// apikey, in any case (container.md 5.6). For an app that takes such a setting out itself.
bool names_secret(std::string_view name);

// The values a writer removed for their names, which it takes out of what comes after them (secrets.cpp).
struct Followed {
  std::map<std::string, std::set<std::string>, std::less<>> by_start = {};  // by their first 8 bytes
  std::size_t count = 0;
};

// Writes a results file. `manifest` is what the caller gives: the container's keys and [results] with its tables and
// signals, without what the writer adds (each table's `part` and `rows`, a copied source's `sha256`, `bytes` and
// `copied`, the [[part]] list). `created` defaults to now and `origin` to a script in C++.
//
// While it writes, the file is the folder `.<name>.writing/` beside the target, a valid results file a crash leaves
// behind; close() makes the zip and renames it onto the target (Form::folder: the folder form).
// What looks like a key, token or password is left out of every text it is given (the log, the parameters, the events, a
// text column's cells, the manifest and an app's own parts), each replaced with [removed] and counted in a last line of
// the log; a source that holds one is not copied (container.md 5.6). One removed for its name is followed: it comes out
// of what is written after it too. The log keeps its first 10 000 lines and its last 1 000 (4.5).
class ResultsWriter : public RunWriter {
 public:
  ResultsWriter(const std::filesystem::path& target, Value manifest = {}, std::size_t copy_limit = kCopyLimit);
  ResultsWriter(const ResultsWriter&) = delete;  // its tables' rows know it
  ResultsWriter& operator=(const ResultsWriter&) = delete;

  class TableRows : public RunWriter::TableRows {
   public:
    void append(const std::vector<Datum>& row) override;
    void flush() override;  // filesystem_error when the disk does not take them
    std::int64_t rows() const override { return rows_; }

   private:
    friend class ResultsWriter;
    struct Text {  // a text column's last cell, and what of it is written: a text is looked at, and counted, as it changes
      std::string given = {}, kept = {};
      std::size_t followed = 0;  // how many values were followed then: one more, and it is looked at again
    };
    ResultsWriter* writer_ = nullptr;
    std::string id_;
    std::vector<std::string> ids_, types_;
    std::vector<Text> texts_;  // by column
    std::ofstream* out_ = nullptr;
    std::int64_t rows_ = 0;
  };

  Value& manifest() override { return manifest_; }
  TableRows& open_table(const std::string& table_id, const std::vector<std::string>& ids) override;
  void table(const std::string& table_id, const std::vector<Column>& columns) override;
  void source(const std::string& path, std::string_view data, const std::string& copied = {},
              const std::string& role = {}) override;
  // source() of a file on this disk, which is not read whole when it is too big to copy in.
  void source_file(const std::string& path, const std::filesystem::path& file, const std::string& role = {});
  void add(const std::string& path, std::string_view data, const std::string& type, const std::string& role = {}) override;
  void append(const std::string& path, std::string_view data) override;
  void events(const std::vector<Event>& rows) override;
  void parameters(const std::vector<Parameter>& rows) override;
  void log(const std::vector<LogLine>& rows) override;
  void close(Form form = Form::zip) override;
  void abort() override;

 private:
  void set_version();
  std::unique_ptr<TableRows> rows_of(const std::string& table_id, const std::vector<std::string>& ids, std::vector<std::string> types);
  Value manifest_to_write();  // manifest_ less its secrets
  std::ofstream& log_out();   // log.csv, begun
  void log_line(const std::string& wall, const std::string& line);
  void cut_log();  // log.csv as its first lines, what was left out and its last lines
  // log.csv while it is written
  struct Log {
    std::ofstream* out = nullptr;
    std::uint64_t lines = 0, head = 0, after = 0, left_out = 0;  // head: the bytes of the first lines; after: on disk past them
    std::deque<std::pair<std::string, std::string>> last = {};    // the last lines, each with its wall
    std::string left_out_wall = {};
  };
  Log log_;
  bool parameters_begun_ = false, key_open_ = false;
  std::map<std::string, bool> part_key_open_;  // a private key goes on in the next bytes of this part
  int removed_ = 0, manifest_removed_ = 0;     // secrets left out; of the manifest, as it was last written
  std::string removed_wall_;                   // of the first log line one was left out of
  std::vector<std::string> not_copied_;        // the sources that hold one
  Followed followed_;
  Value manifest_;
  bool caller_kind_version_ = false;
  bool event_signals_ = false, events_begun_ = false;
  std::size_t copy_limit_, copied_ = 0;
  std::unique_ptr<Writer> w_;
  std::map<std::string, std::unique_ptr<TableRows>> tables_;
};

// The quiet changes to a results file: what it says of itself, its saved views and an app's own table under
// [extensions]. An empty title or description removes it; `views` and each extension replace what was there.
struct ResultsPatch {
  std::optional<std::string> title = {}, description = {};
  std::optional<std::vector<Value>> views = {};  // replaces them all
  std::map<std::string, Value> extensions = {};  // each app's table; an empty one removes it
};
// `source` written as `target` (the same path is fine) with `patch` in it, every other part, key and column kept as it
// was (container.md 5.1), and the change left as a `meta` mark (2.8), one with the last mark when that is a meta mark
// of the same app and person. Returns the mark's number; 0 when the patch changes nothing, and then a `target` that is
// the source is not written. A file still being written, or stopped, is refused.
int patch_results(const std::filesystem::path& source, const std::filesystem::path& target, const ResultsPatch& patch,
                  const Change& change = {}, Form form = Form::zip);

// Which rows of a table an edit means: these (0-based, below the header), or every row with from <= t <= to.
struct RowSelection {
  std::vector<std::size_t> rows = {};
  std::optional<std::pair<double, double>> range = {};
};

// The operations an edit is made of (results.md "Edits"). A table is named by its id, a column by its header
// (motor.w, pos[2]). An edit never changes a `t` column.
struct SetCells {
  std::string table, column;
  RowSelection at = {};
  std::vector<Datum> values = {};  // one for each row, in the rows' order; or `value` for every one of them
  std::optional<Datum> value = {};
};
struct ClearCells {  // to missing
  std::string table, column;
  RowSelection at = {};
};
struct DeleteRows {
  std::string table;
  RowSelection at = {};
};
struct AddSignal {  // its columns at the table's end
  std::string table;
  Value signal = {};                            // its [[results.signal]] entry
  std::vector<std::vector<Datum>> values = {};  // each row's elements, row-major; one for a scalar
};
struct RemoveSignal {
  std::string signal;
};
struct SetSignal {  // the keys given are set, an empty one removed
  std::string signal;
  std::optional<std::string> name = {}, unit = {}, display_unit = {}, description = {};
};
struct SetParameter {  // the value of parameters.csv's row of this name
  std::string name;
  Datum value = {};
};
struct PutPart {  // an extra part (a note, an attachment) added or replaced
  std::string path, type, role, text;
};
struct RemovePart {
  std::string path;
};
using ResultsOp = std::variant<SetCells, ClearCells, DeleteRows, AddSignal, RemoveSignal, SetSignal, SetParameter,
                               PutPart, RemovePart>;

struct ResultsEdit {
  std::vector<ResultsOp> ops = {};
  std::string summary = {};  // by default the ops' words (results.md "Edits")
};
// `source` written as `target` (the same path is fine) with the ops made, in their order, in one rewrite that leaves
// one mark (container.md 2.8): `data` when a table, a parameter, a signal or a unit changed, else `parts` or `meta`.
// What it replaced is kept in edits/ so it can be undone; the first edit to replace more than half of a table keeps
// that table whole instead. Returns the mark's number, 0 when nothing differs (and then a `target` that is the source
// is not written). Invalid for an op that can't apply, and then nothing is written; a file still being written, or
// stopped, is refused.
int edit_results(const std::filesystem::path& source, const std::filesystem::path& target, const ResultsEdit& edit,
                 const Change& change = {}, Form form = Form::zip);

// `source` written as `target` (the same path is fine) with what mark `mark` replaced put back, or with `mark` 0 what
// the newest mark in force that is not an undo replaced. It leaves a mark of its own (`undo`), so undoing that one is
// a redo (container.md 2.8). Returns the new mark's number. Invalid when there is no such mark; Conflict when it may
// not be undone or a part has changed since; and then nothing is written. A file still being written, or stopped, is
// refused.
int undo_results(const std::filesystem::path& source, const std::filesystem::path& target, int mark = 0,
                 const Change& change = {}, Form form = Form::zip);

// Some of a results file: the paperboat-ui kit's resultsSubset (Export › Results), and Simplicial's Save results.
struct ResultsSubset {
  std::optional<std::vector<std::string>> signals = {};  // the signals kept, by id; nullopt: every one
  std::optional<std::pair<double, double>> range = {};    // the time kept, both ends in; nullopt: the whole run
  std::set<std::string> drop_parameters = {};             // the kinds of parameters.csv's rows left out
  bool parameters = true;                                 // false: parameters.csv is left out
  Change change = {};                                     // for the subset's mark
  std::string from = {};  // the source as the mark names it ("runs/motor-step.pbr"); by default its file name
  std::string saved = {};  // the new file's origin.saved ("user" for Save results…); empty: as the source's
  bool over = true;        // false: only where nothing is; Exists when something is, which stays as it is
};
// `source` written again as `target` with only `subset` of it. A table none of the kept signals is on is left out; a
// kept table keeps t, its kept signals' columns and any column no signal names. With a range, a table keeps its rows in
// it (a `changes` table also the last row before it, the value at its start), events.csv its events in it (and those
// with no time, and the run's stop: how it ended), and a [results.run] gets the range as its start and stop. Every other
// part, key and column, known or not, is kept as it was (container.md 5.1). The tables are read and written row by row.
//
// A subset that leaves something out is a new file, `created` now, with a `subset` mark naming its source (5.7): the
// source's marks are kept without their undo parts, which held rows this file may not have. One that keeps everything
// is a copy, with no mark of its own.
void subset_results(const std::filesystem::path& source, const std::filesystem::path& target,
                    const ResultsSubset& subset, Form form = Form::zip);

}  // namespace paperboat::pbr
