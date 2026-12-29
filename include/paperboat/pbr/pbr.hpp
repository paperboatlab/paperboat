#pragma once
// The Paperboat container, `.pbr` (paperboat's docs/pbr/container.md): read and write it, as a zip or a folder.
//
//   auto c = paperboat::pbr::Container::open("runs/motor-step.pbr");
//   c.kind, c.manifest.find("title"), c.parts;           // what it is, the manifest's values, every part
//   auto rows = c.csv("tables/main.csv");                 // a table, row by row: a missing cell is nullopt
//   c.check("tables/main.csv");                           // "ok", "wrong" or "unchecked"
//
//   paperboat::pbr::Writer w("out.pbr", manifest);       // the folder .out.pbr.writing/ while it writes
//   w.add("tables/main.csv", "t,x\n0,1\n", "text/csv", "table");
//   w.close();                                            // the zip, or w.close(Form::folder)
//
// A reader refuses what the container's rules refuse (Refused, its reason one of the conformance words:
// not-container, path, link, method, version) and flags the rest: a part not listed, a hash that doesn't match, what
// a newer minor added (`unknown`). The kinds this library knows (results, results.hpp) are read as their kind; any
// other opens as a container only. Held byte for byte to paperboat's conformance fixtures (engine/tests/pbr).
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "paperboat/files/files.hpp"

namespace paperboat::pbr {

// The container version a file is written as: the lowest that has what the file uses. An edit mark makes it "1.1".
inline constexpr std::string_view kVersion = "1.0";
inline constexpr int kMajor = 1;
inline constexpr std::string_view kManifest = "manifest.toml";
inline constexpr std::size_t kManifestLimit = std::size_t{16} << 20;  // signals are named in it: about 100 000 with units and descriptions

using files::Beneath;
using files::Error;        // a container, a part or a value that breaks the container's rules
using files::no_links_in;  // for a program that works in a folder others write in too, a project or a hub
using files::Refused;      // a reader refuses the file. `reason`: not-container, path, link, method or version (with `needs`)

// A change that can't be made to this file: a row or a column that isn't there, a value that isn't the column's type.
struct Invalid : Error {
  using Error::Error;
};
// A change the file's state does not allow: an undo of a mark that may not be undone, or of parts changed since.
struct Conflict : Error {
  using Error::Error;
};
// A file is where one was to go only when nothing is there.
struct Exists : Error {
  using Error::Error;
};

// ---- numbers (container.md 3.3) ----

// A double in the one spelling every writer gives it: the shortest round trip, laid out as ECMAScript's
// Number.prototype.toString lays it out, with -0, NaN, Inf and -Inf.
std::string format_double(double x);
// A cell's text to a double, correctly rounded; Error for what a reader refuses (a space, a hex float, ...).
double parse_double(std::string_view text);
std::int64_t parse_i64(std::string_view text);
bool parse_bool(std::string_view text);  // 0 or 1

// ---- the manifest's values ----

// A TOML value as the manifest holds it. A table keeps its keys in the order they were read or given; a date and
// time is kept as its RFC 3339 text (container.md 2.7 writes it as given).
class Value {
 public:
  enum class Type { boolean,
                    integer,
                    floating,
                    string,
                    datetime,
                    array,
                    table };

  Value() : type_(Type::table) {}  // an empty table
  Value(bool b) : type_(Type::boolean), b_(b) {}
  Value(int i) : type_(Type::integer), i_(i) {}
  Value(std::int64_t i) : type_(Type::integer), i_(i) {}
  Value(double d) : type_(Type::floating), d_(d) {}
  Value(const char* s) : type_(Type::string), s_(s) {}
  Value(std::string s) : type_(Type::string), s_(std::move(s)) {}
  Value(std::string_view s) : type_(Type::string), s_(s) {}
  static Value table() { return {}; }
  static Value array(std::vector<Value> items = {});
  static Value datetime(std::string rfc3339);

  Type type() const { return type_; }
  bool is_table() const { return type_ == Type::table; }
  bool is_array() const { return type_ == Type::array; }
  bool is_string() const { return type_ == Type::string; }
  bool is_integer() const { return type_ == Type::integer; }
  bool is_double() const { return type_ == Type::floating; }
  bool is_bool() const { return type_ == Type::boolean; }
  bool is_datetime() const { return type_ == Type::datetime; }
  // an array of one or more tables: written as [[...]] where the depth allows (container.md 2.7)
  bool is_tables() const;

  bool as_bool() const;
  std::int64_t as_int() const;
  double as_double() const;               // an integer too
  const std::string& as_string() const;   // a string's, or a date and time's text
  std::string string_or(std::string_view key, std::string fallback = {}) const;  // a table's string, else fallback

  // A table: its keys in order and their values (items() is an array's values too).
  const std::vector<std::string>& keys() const { return keys_; }
  std::vector<Value>& items() { return items_; }
  const std::vector<Value>& items() const { return items_; }
  std::size_t size() const { return items_.size(); }
  bool contains(std::string_view key) const { return find(key) != nullptr; }
  Value* find(std::string_view key);
  const Value* find(std::string_view key) const;
  const Value& at(std::string_view key) const;  // Error when it is not there
  Value& set(std::string_view key, Value v);    // replaces the value in place, or appends the key
  Value& get_or_add(std::string_view key, Value v);  // the value, added as `v` when it is not there
  bool erase(std::string_view key);
  void push_back(Value v) { items_.push_back(std::move(v)); }

  // Equal values; doubles by their bits, any NaN equal to any NaN; a table's keys in any order.
  friend bool operator==(const Value& a, const Value& b);

 private:
  Type type_;
  bool b_ = false;
  std::int64_t i_ = 0;
  double d_ = 0;
  std::string s_;
  std::vector<std::string> keys_;
  std::vector<Value> items_;
};

// ---- the CSV dialect (container.md 3.1, 3.4) ----

using Cell = std::optional<std::string>;  // nullopt: missing (an empty unquoted cell)
using Row = std::vector<Cell>;

std::string format_cell(const Cell& cell);  // quoted only when it must be, the empty string as ""
std::string format_row(const Row& cells);   // the cells and "\n"

// A part's bytes as they are read: a file's, an inflated zip entry's.
class Stream {
 public:
  virtual ~Stream() = default;
  virtual std::size_t read(char* out, std::size_t n) = 0;  // 0 at the end
  std::string read_all();
};

// A part that goes past a limit a reader keeps (a row too long, a part that inflates too far): a reader's refusal of a
// file that may be hostile, which the service answers as `limit` (api.md 1.4).
struct LimitError : Error {
  using Error::Error;
};

// The most bytes one CSV row may hold (api.md 6): each cell counts as at least `kCellBytes`, so a row of commas is held
// to as much memory as one of text.
inline constexpr std::uint64_t kRowBytes = std::uint64_t{16} << 20;
inline constexpr std::uint64_t kCellBytes = 48;  // a Cell and its place in the row

// A CSV part's rows after its header, read as they are needed. A row with another number of cells than the header
// is an Error naming the part and the row; a row of more than `max_row_bytes` is a LimitError, so one long line of a
// hostile part is never held whole.
class Rows {
 public:
  Rows(std::string path, std::unique_ptr<Stream> stream, std::uint64_t max_row_bytes = kRowBytes);
  const std::vector<std::string>& header() const { return header_; }
  bool next(Row& row);  // false at the end
  bool next_any(Row& row);  // a row of however many cells it has, for a CSV that is not one of the format's
  std::size_t row_number() const { return n_; }  // the line of the row last read, the header's being 1
  const std::string& path() const { return path_; }

 private:
  bool parse(Row& row);
  int get();
  std::string path_;
  std::unique_ptr<Stream> stream_;
  std::vector<char> buf_;
  std::size_t pos_ = 0, end_ = 0;
  std::vector<std::string> header_;
  std::size_t n_ = 1;
  std::uint64_t max_row_bytes_;
};

// ---- paths and media types (container.md 1.2, 1.3, 4.1) ----

std::optional<std::string> path_problem(std::string_view path);  // why a part's path breaks the rules
void check_paths(const std::vector<std::string>& paths);          // Refused("path") for a bad path or a case clash
bool is_text(std::string_view media_type);
std::string media_type(std::string_view path);  // a copied source's, by its extension; text/plain for any other

// ---- kinds and the canonical manifest (container.md 2.7) ----

using KeyPath = std::vector<std::string>;

class Container;

// What the library knows of a kind, from its file in the kinds registry (docs/pbr/kinds/<kind>.toml, embedded when the
// library is built): its version, its part roles, the roles of a source that decides stale, its section's keys in
// order (a path of keys, the kind's name first), the sections written inline though they sit directly inside the
// kind's table; and from the library's code, what a reader of it counts as unknown.
struct Kind {
  std::string name;
  int major = 1, minor = 0;
  std::set<std::string> roles;
  std::set<std::string> primary_roles;
  std::set<std::string> extra_roles;  // the parts an edit may add and remove
  std::map<KeyPath, std::vector<std::string>> keys;
  std::set<std::string> inline_keys;
  std::function<std::vector<std::string>(const Container&)> unknown;
};

const Kind* find_kind(std::string_view name);  // a kind of the registry, nullptr for one it doesn't list
Kind parse_kind(std::string_view toml);         // a registry file's kind; Error when the file breaks its shape

// The canonical text of a manifest. `kind` gives its section's order; without it the kind's keys come as given.
std::string dump_manifest(const Value& manifest, const Kind* kind = nullptr);
// A manifest's TOML to its values, every table's keys in the order they were read; Error when it is not TOML.
Value parse_manifest(std::string_view text);
std::string toml_double(double x);  // a double in a manifest: .0 on a whole number, nan, inf and -inf

// ---- reading ----

// A file in the container: `listed` (in [[part]]), and from its entry `type`, `role` and every key of it.
struct Part {
  std::string path;
  bool listed = false;
  Value entry;
  std::string type, role;
  bool text() const { return type.empty() || is_text(type); }
};

struct ZipEntry;  // zip.cpp's
struct Copied;    // another zip's entry, to be put into a zip as it is

// What an open made of a file's manifest, for the next open of the same file to take instead of reading and checking
// it again (the pbr service: a manifest of 100 000 signals takes most of a second).
struct Parsed {
  Value manifest;
  std::vector<std::string> unknown;
};

enum class Opens { kind,
                   container };

// A container opened for reading, from a zip or a folder. Between reads only the folder it is in stays open.
class Container {
 public:
  // Refused when a reader must refuse it. `parsed`: its manifest isn't read again.
  static Container open(const std::filesystem::path& source, const Parsed* parsed = nullptr);
  Container(Container&&) noexcept;
  Container& operator=(Container&&) noexcept;
  ~Container();

  std::filesystem::path source;
  std::string form;  // "zip" or "folder"
  Value manifest;
  std::string kind, version, kind_version, state;
  bool stopped = false;  // a `writing` container: its text parts end at their last whole line
  Opens opens = Opens::container;
  const Kind* kind_spec = nullptr;
  std::map<std::string, Part> parts;  // every part but the manifest, in path order (their UTF-8 bytes)
  std::vector<std::string> unknown;   // what a reader of container 1.0, and of the kind, doesn't know

  bool has(std::string_view path) const;  // a part, or the manifest
  std::unique_ptr<Stream> open_part(const std::string& path) const;  // its bytes; cut at the last \n when stopped
  std::string read(const std::string& path) const;
  Rows csv(const std::string& path) const;
  std::string check(const std::string& path) const;  // "ok", "wrong" or "unchecked" (not listed, or writing)
  std::uint64_t size(const std::string& path) const;  // its bytes in the folder form (the zip's word for a zip's)
  std::optional<std::uint64_t> packed(const std::string& path) const;  // its bytes in the zip; nullopt in a folder

 private:
  Container();
  std::unique_ptr<Stream> raw(const std::string& path) const;
  void open_folder();
  void open_zip();
  void read_manifest(const Parsed* parsed);
  std::vector<std::string> find_unknown() const;
  std::unique_ptr<const Beneath> at_;
  std::set<std::string> files_;                                // the folder form's
  std::map<std::string, std::unique_ptr<ZipEntry>> entries_;  // the zip form's
  friend class Writer;                                         // which keeps an entry as it is
};

// ---- the edit marks (container.md 2.8, container 1.1) ----

// One [[edit]] entry: its number (from 1), what it says it is, and what follows from the marks after it.
struct Mark {
  int n = 0;
  std::string what;  // data, meta, parts, subset or undo; one a reader doesn't know counts as data
  int undoes = 0;    // an undo's: the mark it puts back
  bool in_force = false, undoable = false;
  const Value* entry = nullptr;  // its entry, in the manifest it was read from
  bool data() const;             // a full mark: data, subset, or a word this reader doesn't know
};
std::vector<Mark> marks(const Value& manifest);  // oldest first, as the file holds them
bool edited(const std::vector<Mark>& marks);     // a data or subset mark in force: the file shows as Edited

// Who made a change to a saved file and when, for its mark (container.md 2.8). The writer fills in what is left empty.
struct Change {
  std::string app = {};          // the app that asked for it; by default "script"
  std::string app_version = {};
  std::string note = {};         // the person's own words
  std::string via = {};          // who writes the file ("paperboatd 0.9.0"); by default "c++" and its compiler
  std::string by = {};           // the person, user@host; by default this computer's, "unknown" when it can't tell
  std::string at = {};           // RFC 3339 in UTC; by default now
};

// ---- writing ----

enum class Form { zip,
                  folder };

// The zip of a folder form: the manifest first and stored, then every part in path order, deflated, stored when its
// media type (`types`, by path) is binary; every entry dated 1980-01-01 00:00 with the UTF-8 flag.
void zip_folder(const std::filesystem::path& folder, const std::filesystem::path& target,
                const std::map<std::string, std::string>& types = {});

// What a Writer writes. A new file goes into `.<name>.writing/` beside it, which a write that stops leaves readable
// (container.md 1.6). A saved file written again (a rewrite, a subset) goes into a folder of its own, so one that
// stops leaves the file as it was and blocks no later write.
enum class Writing { file,
                     again };

// A run's folder `.<name>.writing/` holds this while a Writer writes into it: a file the writer keeps a lock on (flock)
// for as long as it writes, with its computer's name. It is no part of the container.
inline constexpr std::string_view kWriterMark = ".writer";
// What is known of the folder a run is written in: "writing" while its writer holds the mark; "stopped" when nobody does and
// this computer wrote it, or it has no mark (an earlier writer's); "" for another computer's, of which nobody here can tell.
std::string writer_state(const std::filesystem::path& folder);

// Writes a container: the folder form beside the target while it writes, its
// manifest first with state = "writing", then at close() the manifest complete, the zip made and renamed to the target
// in one step (or the folder renamed, with Form::folder). `manifest` is every manifest key but `format`, `state` and
// [[part]] (`version` defaults to this library's); `kind` and `kind_version` are required.
class Writer {
 public:
  Writer(const std::filesystem::path& target, Value manifest, const Kind* kind = nullptr,
         Writing writing = Writing::file);
  ~Writer();  // a Writer not closed leaves its folder, as a crash would: abort() removes it
  Writer(const Writer&) = delete;
  Writer& operator=(const Writer&) = delete;

  Value manifest;  // what the next write_manifest() writes; a caller may change it as it goes
  bool over = true;  // false: close() puts the file only where nothing is; Exists when something is

  void write_manifest();  // state = "writing", the parts so far without their sizes and hashes
  // A whole part. `extra`: keys the kind adds to its [[part]] (a table).
  void add(const std::string& path, std::string_view data, const std::string& type, const std::string& role = {},
           const Value& extra = {});
  // A text part written as it goes (a run's table): a stream to write and flush, closed at close().
  std::ofstream& append(const std::string& path, const std::string& type, const std::string& role = {},
                        const Value& extra = {});
  // A part of `from` kept as it was, by a rewrite, and its [[part]] entry as it was (nullopt: not listed). Into a zip
  // from a zip, its entry goes over as it is, neither inflated nor read whole; else its bytes, a block at a time.
  void keep(const Container& from, const std::string& path, const std::optional<Value>& entry);
  // A part begun with append(), written anew: `make` gets what it was and where it goes now, which append() goes on with.
  void again(const std::string& path, const std::function<void(std::unique_ptr<Stream> was, std::ostream& out)>& make);
  void close(Form form = Form::zip);
  void abort();  // stop without a file: the folder is removed
  const std::filesystem::path& folder() const { return folder_; }

 private:
  Beneath file(const std::string& path);
  void entry(const std::string& path, const std::string& type, const std::string& role, const Value& extra);
  void write_manifest(const std::string& state, const Value& parts);
  Value full(const std::string& state, const Value& parts) const;
  void place(Form form, const std::map<std::string, std::string>& types);  // the written folder, to the target
  void unlock();                                                           // of kWriterMark, if it is held
  int mark_ = -1;                                                          // its descriptor, while it is
  std::filesystem::path target_, folder_;             // to say them
  std::unique_ptr<const Beneath> target_at_, folder_at_;  // to open them
  const Kind* kind_;
  Writing writing_;
  std::map<std::string, Value> parts_;      // path -> its [[part]] entry, without bytes and sha256
  std::map<std::string, Value> as_is_;      // path -> an entry kept as it was (a rewrite's parts it doesn't change)
  std::map<std::string, std::shared_ptr<const Copied>> copied_;  // path -> a zip's entry that isn't in the folder
  std::map<std::string, std::ofstream> open_;
  bool done_ = false;
};

// Write `source` again as `target` (the same path is fine), keeping every part, key and column as it was
// (container.md 5.1): `edit(manifest)` changes the manifest; `replace` maps a part's path to its new bytes. It leaves
// no edit mark: a change a person makes to a saved file is one of the functions that leaves one (patch_results).
void rewrite(const std::filesystem::path& source, const std::filesystem::path& target,
             const std::function<void(Value&)>& edit = {}, const std::map<std::string, std::string>& replace = {},
             Form form = Form::zip);

// SHA-256 as lowercase hex.
std::string sha256_hex(std::string_view data);

}  // namespace paperboat::pbr
