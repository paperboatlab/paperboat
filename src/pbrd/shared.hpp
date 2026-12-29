#pragma once
// What the service's routes share: service.cpp (reading) and writes.cpp (the files being written).
#include "service.hpp"

#include <paperboat/pbr/pbr.hpp>
#include <paperboat/pbr/results.hpp>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace paperboat::pbrd {

// An answer of api.md 1.4.
struct ApiError : std::runtime_error {
  ApiError(int s, std::string c, const std::string& m, std::string p = {})
      : std::runtime_error(m), status(s), code(std::move(c)), part(std::move(p)) {}
  int status;
  std::string code, part;
};

[[noreturn]] void missing(const std::string& m, const std::string& part = {});
[[noreturn]] void invalid(const std::string& m, const std::string& part = {});

Response json_answer(const ojson& j, int status = 200);
double number(const std::string& text, const std::string& what);  // never NaN
std::vector<std::string> listed_ids(const std::string& s);        // a query's list: at its commas, each id decoded
void only(const ojson& body, std::initializer_list<std::string_view> keys, const std::string& what);
const ojson& list_of(const ojson& j, const char* key);
ojson double_json(double x);  // NaN and the infinities as words (api.md 1.3)
ojson json_body(const Request& r, const Limits& limits, std::uint64_t most = 0);  // a JSON object, within json_bytes or `most`
std::string query(const Request& r, const std::string& key, const std::string& fallback = {});
std::string required(const Request& r, const std::string& key);

// The file `path` names in `root`: by the container's path rules, beneath the root, never through a link nor a hidden
// name, but the writing folder of a file that is being written or was left by a crash (container.md 1.6). With
// `must_exist` false a path that is not there is checked as far as it exists.
std::filesystem::path resolve(const Root& root, const std::string& path, std::uint64_t path_bytes,
                              bool must_exist = true);
bool under(const std::string& path, const std::vector<std::string>& dirs);

// A file's identity and what changes when it is written, as find's cache has it.
using FileStamp = std::array<std::int64_t, 5>;

// A container, opened for one request.
struct File {
  std::string path;          // as asked
  std::filesystem::path at;  // on disk
  std::shared_ptr<paperboat::pbr::Container> c;
  std::shared_ptr<const paperboat::pbr::Results> results;  // of c, when it is a results file
  std::string etag;                                        // the manifest's, when it was already made
  std::optional<FileStamp> stamp;  // of the zip, or a folder's manifest.toml, when it stayed while c was opened
};
File open_file(const Root& root, const std::string& path, const Limits& limits);
ojson head_json(const File& f, bool live = false);  // `live`: the service is writing it
std::string etag(const paperboat::pbr::Container& c);  // the manifest's hash, as If-Match names it
ojson value_json(const paperboat::pbr::Value& v);
std::string bare_hash(std::string h);  // a hash without its "sha256:"
// What lies between a signal's rows: its own word, else its table's kind's.
std::string interpolation(const paperboat::pbr::Value& signal, const paperboat::pbr::Value* table);
[[noreturn]] void not_kind(const paperboat::pbr::Container& c);  // a kind's route on another kind's file
const paperboat::pbr::Value* kind_file(const std::string& kind);  // the registry's, none for a kind it does not have
// A source file against the hash kept of it: current, stale or missing (container.md 2.3).
std::string source_state_of(const Root& root, const std::string& path, const std::string& sha256, const Limits& limits);
// The [[source]] that decides stale, the first whose role the kind calls primary (container.md 2.3), or none.
const paperboat::pbr::Value* primary_source(const paperboat::pbr::Value& manifest, const std::string& kind);

// A part's bytes, never more than it may hold (api.md 6).
std::unique_ptr<paperboat::pbr::Stream> open_part(const paperboat::pbr::Container& c, const std::string& part,
                                                  const Limits& limits);

// What a caller sends. A time is a string in from_json's Value: whoever knows the keys makes a time of it.
paperboat::pbr::Value from_json(const ojson& j, int depth = 0);
void make_time(paperboat::pbr::Value& table, const std::string& key);  // its string at `key` as a time, checked
std::string text_of(const ojson& j, const char* key, const std::string& fallback = {});
std::filesystem::path writing_folder(const std::filesystem::path& target);  // .<name>.writing, beside it

}  // namespace paperboat::pbrd
