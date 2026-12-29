#pragma once
// What the library's sources share and its users don't see.
#include <paperboat/pbr/results.hpp>  // pbr.hpp with it

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace paperboat::pbr {

// Where each of a table's columns is, to find many by name: a table may have 100 000 (#1157).
inline std::unordered_map<std::string_view, std::size_t> places(const std::vector<std::string>& names) {
  std::unordered_map<std::string_view, std::size_t> out;
  out.reserve(names.size());
  for (std::size_t i = 0; i < names.size(); ++i) out.try_emplace(names[i], i);
  return out;
}

// The keys the container names, in its order: a writer writes them so, a reader counts the others as unknown.
const std::map<KeyPath, std::vector<std::string>>& container_keys();
const std::set<std::string>& container_roles();  // source, log, extension

std::pair<int, int> major_minor(const Value* v, const std::string& what);

const Kind& results_kind();  // the registry's results kind (kinds.cpp)
std::string compiler();       // "c++ gcc 14.2.0": what a library writer with no name of its own is (results.cpp)
std::string now_utc();        // the time as a manifest holds it, to the second (results.cpp)
// What the disk said of the write that has just failed, as a filesystem_error, like a folder that can't be made (writer.cpp).
[[noreturn]] void cannot_write(const std::filesystem::path& file);
// A date and time as a writer spells it (container.md 2.7): in UTC with Z, whole seconds without a fraction, else
// milliseconds as three digits. A local one, and any other text, as it is (value.cpp).
std::string spelt_time(std::string_view s);
void make_doubles(Value& manifest);  // the results kind's numbers as doubles, however a caller gave them (results.cpp)

// `s` for a URL or a header: every byte but a letter, a digit, - . _ and ~ as %XX (client.cpp).
std::string percent(std::string_view s);

// ---- the edit marks a writer leaves (container.md 2.8, 5.7; edit.cpp) ----

// ---- a container written again (writer.cpp) ----

struct NewPart {
  std::string data, type, role;
  Value extra = {};  // the keys its kind adds to its [[part]]
};
Value again_manifest(const Container& c);  // its manifest less `format`, `state` and [[part]]
std::map<std::string, Value> listed_parts(const Container& c);  // each listed part's [[part]] entry, by path
Value entry_extra(const Value& entry);  // an entry less what a writer fills in again (path, type, role, bytes, hash)
// `c` written again as `target` with `manifest`: `parts` written anew, every other part kept as it was.
void write_again(const Container& c, const std::filesystem::path& target, Value manifest,
                 const std::map<std::string, NewPart>& parts, Form form);

// A manifest fragment's text (edits/<n>/manifest.toml): the canonical manifest, `absent` first (manifest.cpp).
std::string dump_fragment(const Value& fragment, const Kind* kind);

// One key a change changed: where it is in the manifest, and the word a meta mark's summary names it by.
struct Changed {
  KeyPath path;
  std::string word;
};
const Value* find_at(const Value& table, const KeyPath& path);  // the value at a path of keys, nullptr when not there
void set_at(Value& table, const KeyPath& path, Value value);    // the tables on the way added
void erase_at(Value& table, const KeyPath& path);  // the tables on the way that it leaves empty removed too
// The text of a manifest fragment that puts back `changed`'s old values, `was`'s (container.md 2.8), added to
// `fragment` (empty, or the one a merged mark already has, whose older values stay).
std::string fragment_of(Value fragment, const Value& was, const std::vector<Changed>& changed, const Kind* kind);
// The meta mark for `changed`: the last mark's when that is a meta mark of the same app and person, else a new one.
// `parts` gets the undo parts to write. Returns the mark's number.
int meta_mark(const Container& c, Value& manifest, const Value& was, const std::vector<Changed>& changed,
              const Change& change, std::map<std::string, NewPart>& parts);

// ---- what a writer leaves out: what looks like a key, token or password (container.md 5.6; secrets.cpp) ----

inline constexpr std::string_view kRemoved = "[removed]";
// Each replaces what it finds with kRemoved and returns how many. A JSON table or list is gone through string by string,
// each as a setting of its key's name. `open`: a private key block has begun and not ended, over the lines of a log.
// `followed`: the values removed for their names, which come out of the texts after them too; a writer of a run has it.
int remove_secrets(std::string& text, bool& open, Followed* followed = nullptr);
// of a setting, all of it when its name says so
int remove_secrets(std::string& value, const std::string& name, Followed* followed = nullptr);
int remove_secrets(Value& value, const std::string& name, Followed* followed = nullptr);  // of a manifest's
// of a text part: whole lines, unless it is JSON
int remove_secrets_of_part(std::string& text, bool& open, Followed* followed = nullptr);
// a source that is then not copied
bool holds_secret(std::string_view source, std::string_view path, Followed* followed = nullptr);
// the name a parameter's row goes by: its own, or a part of its path that says it is a secret
std::string secret_by(const std::string& name, const std::optional<std::string>& path);

// A value as a cell of its type; nullopt for missing (results.cpp).
Cell to_cell(const Datum& d, const std::string& type);
// A value as its type holds it: a whole number for an f64, an i64 of its digits; Error for one that is not of the type.
Datum typed(Datum d, const std::string& type);

// ---- what the two writers of a run share (results.cpp) ----

void begin_results(Value& manifest);  // `created`, `origin` and [results] with its lists, where the caller gave none
Value& table_entry(Value& manifest, const std::string& id);  // its [[results.table]], added when there is none
Value& source_entry(Value& manifest, const std::string& path, const std::string& role);  // its [[source]], the same
// The type of each of a table's columns, t first. A column with no signal gets one, its type its values' in `columns`.
std::vector<std::string> column_types(Value& manifest, const std::string& table_id, const std::vector<std::string>& ids,
                                      const std::vector<Column>* columns);
std::vector<std::string> column_ids(const std::string& table_id, const std::vector<Column>& columns);
void append_columns(RunWriter::TableRows& rows, const std::vector<Column>& columns);
std::pair<Cell, std::string> spelt_value(const Parameter& p);  // its value's text and its type

// `change` with everything it leaves empty filled in.
Change filled(Change change);
// Appends `mark` (its what, summary and the rest; at, app, via, by and note come from `change`) to [[edit]] and makes
// the manifest version 1.1, which marks need.
void add_mark(Value& manifest, const Change& change, Value mark);
std::vector<std::string> results_unknown(const Container& c);  // what a reader of results 1.0 doesn't know (results.cpp)

// ---- what an import makes of the columns it is given (convert.cpp) ----

struct Imported {  // a column: its name as the source spells it, its unit, type ("" for f64) and table
  std::string name, unit, type, table;
};
struct ImportedSignal {
  std::string id, name;  // the name only where the id is not the source's: an id holds no bracket (results.md)
  std::vector<std::int64_t> shape;   // none for a scalar
  std::vector<std::size_t> columns;  // the columns it is, row-major
};
// Each column a signal of its own, but `x[1]`, `x[2]` and `R[1,1]` … that are a whole block of one unit, type and
// table: one signal of that shape, where the first of them is.
std::vector<ImportedSignal> imported_signals(const std::vector<Imported>& columns);
Value signal_entry(const ImportedSignal& signal, const Imported& of);  // its [[results.signal]]

// The kinds registry's files, embedded when the library is built (kinds.cpp.in): each kind's name and its TOML.
struct KindFile {
  const char* name;
  const char* toml;
};
extern const KindFile kKindFiles[];
extern const std::size_t kKindFileCount;

class Sha256 {
 public:
  void add(const char* data, std::size_t n);
  void add(std::string_view data) { add(data.data(), data.size()); }
  std::string hex();

 private:
  void compress();
  std::array<std::uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::array<unsigned char, 64> block_{};
  std::size_t used_ = 0;
  std::uint64_t bits_ = 0;
};

// A zip entry as its central directory gives it.
struct ZipEntry {
  std::string name;
  std::uint16_t made_by = 0, flags = 0, method = 0, dos_time = 0, dos_date = 0;
  std::uint32_t crc = 0, external_attr = 0;
  std::uint64_t compressed = 0, size = 0, offset = 0;
};

// Every entry of a zip, in the central directory's order; Refused("not-container") when it is not a zip.
std::vector<ZipEntry> read_zip_directory(const Beneath& zip);
// An entry's bytes, inflated when deflated, its CRC checked at the end.
std::unique_ptr<Stream> open_zip_entry(const Beneath& zip, const ZipEntry& e);
// An entry of another zip, put into a zip as it is: the file it is in, and what that file's directory says of it.
struct Copied {
  Beneath zip;
  ZipEntry entry;
};
// The zip of `folder`'s files and of `copied`'s entries, by path, in the order zip_folder of pbr.hpp has them.
void zip_folder(const Beneath& folder, const Beneath& target, const std::map<std::string, std::string>& types,
                const std::map<std::string, std::shared_ptr<const Copied>>& copied = {});
// A file's bytes, from `offset`, `length` of them (all when nullopt).
std::unique_ptr<Stream> open_file(const std::filesystem::path& file, std::uint64_t offset = 0,
                                  std::optional<std::uint64_t> length = std::nullopt);
std::unique_ptr<Stream> open_file(const Beneath& file, std::uint64_t offset = 0,
                                  std::optional<std::uint64_t> length = std::nullopt);

bool is_utf8(std::string_view s);
// The computer's host name, "" when it can't be told: a mark's `by` is someone at it.
std::string this_host();
std::string this_person();  // user@host, or "unknown"
// A path in lower case, as a case clash is found (container.md 1.2): Unicode's default mapping for ASCII, Latin-1,
// Latin Extended-A, Greek and Cyrillic.
std::u32string folded(std::string_view path);

}  // namespace paperboat::pbr
