// The pbr service's Export and Import (docs/pbr/api.md 2.5).
#include "exports.hpp"

#include "changes.hpp"  // lock_of, and the guards of a file that is written
#include "shared.hpp"

#include <paperboat/pbr/convert.hpp>

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>

#include <sys/stat.h>
#include <unistd.h>

#include "../pbr/internal.hpp"  // Sha256, now_utc, open_file, folded

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;

namespace {

constexpr std::uint64_t kInitBytes = std::uint64_t{64} << 20;  // of an _init.xml

// ---- what is asked ----

// What an export is of: a format, signals (none: every one) and a time range.
struct Chosen {
  std::string as;
  std::vector<std::string> signals = {};
  std::optional<double> from = {}, to = {};
};

std::string format_of(const std::string& as) {
  if (as != "csv" && as != "mat" && as != "pbr") invalid("as is csv, mat or pbr");
  return as;
}

void check_range(const Chosen& what) {
  if (what.from && what.to && *what.from > *what.to) invalid("from is after to");
  if (what.as == "pbr" && what.from.has_value() != what.to.has_value())
    invalid("a .pbr is cut from a time to a time: from and to together");
}

Chosen chosen_in_query(const Request& r) {
  Chosen what{format_of(required(r, "as")), listed_ids(query(r, "signals"))};
  for (const auto& [name, at] : {std::pair{"from", &what.from}, std::pair{"to", &what.to}})
    if (const std::string v = query(r, name); !v.empty()) {
      *at = number(v, name);
      if (!std::isfinite(**at)) invalid(std::string(name) + " is \"" + v + "\", not a time of the table");
    }
  check_range(what);
  return what;
}

Chosen chosen_in_body(const ojson& body) {
  Chosen what{format_of(text_of(body, "as"))};
  if (body.contains("signals"))
    for (const auto& s : list_of(body, "signals")) {
      if (!s.is_string()) invalid("signals are ids");
      what.signals.push_back(s.get<std::string>());
    }
  for (const auto& [name, at] : {std::pair{"from", &what.from}, std::pair{"to", &what.to}})
    if (body.contains(name)) {
      if (!body[name].is_number()) invalid(std::string(name) + " is a number");
      *at = body[name].get<double>();
    }
  check_range(what);
  return what;
}

// Each signal asked is one of the file's, by its id or by an element's.
void check_signals(const pbr::Results& res, const Chosen& what, const std::string& path) {
  std::set<std::string> known;
  for (const auto* s : res.signals) {
    known.insert(s->string_or("id"));
    if (what.as != "pbr")  // a .pbr keeps a signal whole
      for (auto& e : pbr::element_ids(*s)) known.insert(std::move(e));
  }
  for (const auto& id : what.signals)
    if (!known.contains(id)) missing("no signal " + id + " in " + path);
}

// ---- a download's name ----

// The kit's rule for a file name from a title (paperboat-ui's fileStem): its letters and numbers in lower case, each
// run of anything else one -, at most 60 characters, or "results".
std::string file_stem(const std::string& title) {
  std::string out;
  std::size_t characters = 0;
  bool gap = false;
  for (const char32_t c : pbr::folded(title)) {
    // past ASCII: every character but the punctuation and the symbols a title is likely to hold
    const bool word = c < 0x80    ? std::isalnum(static_cast<int>(c)) != 0
                      : c >= 0xC0 ? c != 0xD7 && c != 0xF7 && !(c >= 0x2000 && c <= 0x206F) &&
                                        !(c >= 0x20A0 && c <= 0x2BFF) && !(c >= 0x3000 && c <= 0x303F)
                                  : c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA;
    if (!word) {
      gap = !out.empty();
      continue;
    }
    if (characters + (gap ? 1 : 0) >= 60) break;
    if (gap) out.push_back('-'), ++characters;
    gap = false;
    ++characters;
    const auto byte = [&](char32_t b) { out.push_back(static_cast<char>(static_cast<unsigned char>(b))); };
    if (c < 0x80) {
      byte(c);
    } else if (c < 0x800) {
      byte(0xC0 | (c >> 6)), byte(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      byte(0xE0 | (c >> 12)), byte(0x80 | ((c >> 6) & 0x3F)), byte(0x80 | (c & 0x3F));
    } else {
      byte(0xF0 | (c >> 18)), byte(0x80 | ((c >> 12) & 0x3F)), byte(0x80 | ((c >> 6) & 0x3F)), byte(0x80 | (c & 0x3F));
    }
  }
  return out.empty() ? "results" : out;
}

// Content-Disposition of a download: the name, and for a browser that reads only ASCII one with _ for the rest.
std::string attachment(const std::string& name) {
  std::string plain, encoded;
  for (const char ch : name) {
    const auto c = static_cast<unsigned char>(ch);
    plain.push_back(c >= 0x20 && c < 0x7F && c != '"' && c != '\\' ? ch : '_');
    if ((c < 0x80 && std::isalnum(c)) || c == '-' || c == '.' || c == '_') {
      encoded.push_back(ch);
    } else {
      char hex[4];
      std::snprintf(hex, sizeof hex, "%%%02X", c);
      encoded += hex;
    }
  }
  return "attachment; filename=\"" + plain + "\"; filename*=UTF-8''" + encoded;
}

// ---- the bytes of an export ----

using Body = std::function<void(const pbr::Sink&)>;

// A download: the bytes `body` hands its sink, named, with their hash as a trailer.
Response attached(const std::string& type, const std::string& name, Body body) {
  Response out;
  out.headers = {{"Content-Type", type}, {"Content-Disposition", attachment(name)}, {"Trailer", "Paperboat-Hash"}};
  out.stream = [body = std::move(body)](const Write& write) -> Headers {
    pbr::Sha256 h;
    bool ok = true;
    body([&](std::string_view s) {
      h.add(s);
      ok = ok && write(s);
      return ok;
    });
    if (!ok) return {};
    return {{"Paperboat-Hash", "sha256:" + h.hex()}};
  };
  return out;
}

// The CSV or MAT of a file, its parts held to the service's limits. It checks what it can before it gives a byte, so
// that a wrong request is an answer and not a download cut short.
Body converted(const File& f, const Chosen& what, const Limits& limits, const std::string& created) {
  // a MAT file holds the parameters as one variable, built whole
  if (what.as == "mat" && f.c->has("parameters.csv") && f.c->size("parameters.csv") > limits.row_bytes)
    throw ApiError(413, "limit",
                   f.path + ": its parameters.csv is over " + std::to_string(limits.row_bytes) + " bytes");
  const std::shared_ptr<const pbr::Results> res = f.results;
  check_signals(*res, what, f.path);
  pbr::Export e;
  e.signals = what.signals;
  e.from = what.from;
  e.to = what.to;
  e.created = created;
  e.rows = [c = f.c, limits](const std::string& part) {
    return pbr::Rows(part, open_part(*c, part, limits), limits.row_bytes);
  };
  const auto run = what.as == "csv" ? pbr::export_csv : pbr::export_mat;
  run(*res, e, [](std::string_view) { return false; });  // the header goes first, and no more is asked for
  return [res, e = std::move(e), run](const pbr::Sink& out) { run(*res, e, out); };
}

// A file that goes when the last who holds it does: a subset on its way out.
struct Scratch {
  explicit Scratch(const fs::path& folder) {
    static std::atomic<std::uint64_t> made{0};
    if (folder.empty()) throw std::runtime_error("there is no folder to make the download in");
    fs::create_directories(folder);
    path = folder / (std::to_string(::getpid()) + "-" + std::to_string(++made) + ".pbr");
  }
  Scratch(const Scratch&) = delete;
  Scratch& operator=(const Scratch&) = delete;
  ~Scratch() {
    std::error_code ec;
    fs::remove(path, ec);
  }
  fs::path path;
};

// ---- a file written into the folder ----

// `target` written whole or not at all: beside it under a hidden name, then renamed over it. Answers its size and hash.
std::pair<std::uint64_t, std::string> write_whole(const fs::path& target, const std::string& path, const Body& body) {
  static std::atomic<std::uint64_t> made{0};
  const pbr::Beneath whole = pbr::Beneath::to_write(target);
  whole.make_parents();
  const pbr::Beneath part = whole.beside("." + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".export");
  std::ofstream out = part.write();
  struct Gone {
    const pbr::Beneath& part;
    ~Gone() {
      try {
        part.remove();
      } catch (const std::exception&) {
      }
    }
  } gone{part};
  pbr::Sha256 h;
  std::uint64_t bytes = 0;
  body([&](std::string_view s) {
    h.add(s);
    bytes += s.size();
    out.write(s.data(), static_cast<std::streamsize>(s.size()));
    return out.good();
  });
  out.close();
  if (!out.good()) pbr::cannot_write(path);
  part.rename(whole);
  return {bytes, h.hex()};
}

// A file of the folder that an import reads: a plain one, of a size it may have.
fs::path input(const Root& root, const std::string& path, std::uint64_t most, const Limits& limits) {
  const fs::path at = resolve(root, path, limits.path_bytes);
  struct stat st{};
  if (::lstat(at.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) invalid(path + " is not a file");
  if (static_cast<std::uint64_t>(st.st_size) > most)
    throw ApiError(413, "limit", path + " is over " + std::to_string(most) + " bytes");
  return at;
}

std::string whole(const fs::path& file) {
  const auto in = pbr::open_file(file);
  std::string out;
  std::vector<char> buf(std::size_t{1} << 16);
  while (const std::size_t n = in->read(buf.data(), buf.size())) out.append(buf.data(), n);
  return out;
}

// The bytes of an upload as a stream.
class Borrowed : public pbr::Stream {
 public:
  explicit Borrowed(std::string_view s) : s_(s) {}
  std::size_t read(char* out, std::size_t n) override {
    n = std::min(n, s_.size());
    std::memcpy(out, s_.data(), n);
    s_.remove_prefix(n);
    return n;
  }

 private:
  std::string_view s_;
};

// The checks of a file that is about to be written as `path`, whatever it is.
void check_target(const Root& root, const std::string& path, const Limits& limits, const Writes& writes) {
  (void)resolve(root, path, limits.path_bytes, false);
  if (under(path, root.readonly_paths)) throw ApiError(403, "refused", path + " is in a read-only path");
  const fs::path target = root.dir / fs::path(path);
  check_not_written(root, path, writes);
  if (is_there(writing_folder(target))) throw ApiError(409, "conflict", path + ": a write that stopped left it");
  if (fs::is_directory(target)) throw ApiError(409, "conflict", path + " is a folder: it is not written over");
  check_may_change(root, path);
}

}  // namespace

Response Exports::download(const Root& root, const Request& r, const Limits& limits, const Stamp& stamp,
                           const std::string& version, const Writes& writes, const fs::path& scratch) {
  const std::string path = required(r, "path");
  const Chosen what = chosen_in_query(r);
  const File f = results_file(root, path, limits);
  const std::string stem = file_stem(f.c->manifest.string_or("title"));
  const std::string now = stamp.at.empty() ? pbr::now_utc() : stamp.at;
  if (what.as == "csv") return attached("text/csv; charset=utf-8", stem + ".csv", converted(f, what, limits, now));
  if (what.as == "mat") return attached("application/x-matlab-data", stem + ".mat", converted(f, what, limits, now));

  check_not_written(root, path, writes);
  check_signals(*f.results, what, path);
  pbr::ResultsSubset subset;
  subset.change.app = query(r, "app", "paperboat");
  subset.change.via = "paperboatd " + version;
  subset.change.by = stamp.by;
  subset.change.at = now;
  subset.from = path;
  if (!what.signals.empty()) subset.signals = what.signals;
  if (what.from) subset.range = std::pair{*what.from, *what.to};
  auto made = std::make_shared<Scratch>(scratch);
  {
    const std::shared_ptr<std::mutex> one = lock_of(f.at);
    const std::lock_guard held(*one);
    pbr::subset_results(f.at, made->path, subset);
  }
  return attached("application/vnd.paperboat.pbr", stem + (what.from ? "-detail" : "") + ".pbr",
                  [made](const pbr::Sink& out) {
                    const auto in = pbr::open_file(made->path);
                    std::vector<char> buf(std::size_t{1} << 16);
                    while (const std::size_t n = in->read(buf.data(), buf.size()))
                      if (!out({buf.data(), n})) return;
                  });
}

Response Exports::export_into(const Root& root, const Request& r, const Limits& limits, const Stamp& stamp,
                              const std::string& version, Writes& writes, Changes& changes, const Changes::Spools& spools) {
  const ojson body = json_body(r, limits);
  only(body, {"app", "app_version", "note", "path", "as", "signals", "from", "to", "target"}, "export");
  const Chosen what = chosen_in_body(body);
  const std::string path = text_of(body, "path");
  if (path.empty()) invalid("export names the file it is of, as path");
  if (!body.contains("target") || !body["target"].is_object()) invalid("export takes target: { path } or { name, dir }");
  const ojson& target_of = body["target"];
  only(target_of, {"path", "name", "dir"}, "target");

  if (what.as == "pbr") {  // a subset by another name (api.md 2.4)
    ojson subset = {{"source", {{"path", path}}}, {"to", target_of}, {"saved", "user"}};
    for (const char* key : {"app", "app_version", "note"})
      if (body.contains(key)) subset[key] = body[key];
    if (!what.signals.empty()) subset["signals"] = what.signals;
    if (what.from) subset["range"] = {*what.from, *what.to};
    Request as_subset = r;
    as_subset.route = "subset";
    as_subset.body = subset.dump();
    return changes.handle(root, as_subset, limits, stamp, version, writes, spools);
  }

  if (r.headers.contains("if-match")) invalid("If-Match names a results file's state: a CSV or a MAT file has none");
  const std::string extension = "." + what.as;
  const std::string now = stamp.at.empty() ? pbr::now_utc() : stamp.at;
  std::string to = text_of(target_of, "path");
  const std::string name = text_of(target_of, "name");
  if (to.empty() == name.empty()) invalid("target is a path, or a name");
  NameHeld held_name(writes, root);
  if (!name.empty()) to = held_name.take(text_of(target_of, "dir", "runs"), name, now, extension);
  if (!to.ends_with(extension)) throw ApiError(400, "path", to + ": this export ends " + extension);

  const fs::path source = resolve(root, path, limits.path_bytes), target = root.dir / fs::path(to);
  const std::shared_ptr<std::mutex> one = lock_of(root.dir / fs::path(path)), other = lock_of(target);
  std::unique_lock<std::mutex> held(*one, std::defer_lock), held_too(*other, std::defer_lock);
  if (one == other) invalid("an export is a new file: target is not its source");
  std::lock(held, held_too);
  check_target(root, to, limits, writes);
  std::error_code ec;
  if (fs::equivalent(source, target, ec)) invalid("an export is a new file: target is not its source");
  const File f = results_file(root, path, limits);
  const auto [bytes, hash] = writing_to(to, [&] { return write_whole(target, to, converted(f, what, limits, now)); });
  return json_answer({{"path", to}, {"bytes", bytes}, {"sha256", "sha256:" + hash}});
}

Response Exports::import_file(const Root& root, const Request& r, const Limits& limits, const Stamp& stamp,
                              Writes& writes) {
  const std::string as = required(r, "as"), name = query(r, "name");
  std::string to = query(r, "target");
  if (as != "csv" && as != "mat") invalid("as is csv or mat");
  if (to.empty() == name.empty()) invalid("import takes target=, or name= and dir=");
  if (name.empty() && r.query.contains("dir")) invalid("dir= goes with name=");
  const std::string from = query(r, "from"), init = query(r, "init");
  if (from.empty() == r.body.empty()) invalid("import takes the file as its body, or from= one of the folder");
  if (!init.empty() && as != "mat") invalid("init= goes with as=mat");

  pbr::Import options;
  options.created = stamp.at.empty() ? pbr::now_utc() : stamp.at;
  options.title =
      query(r, "title", !from.empty() ? fs::path(from).stem().string() : name.empty() ? fs::path(to).stem().string()
                                                                                      : name);
  options.app = query(r, "app");
  if (const std::string given = query(r, "units"); !given.empty()) {
    const ojson units = ojson::parse(given, nullptr, false);
    if (!units.is_object()) invalid("units is a JSON object, a unit for each column named");
    for (const auto& [column, unit] : units.items()) {
      if (!unit.is_string()) invalid("units." + column + " is text");
      options.units[column] = unit.get<std::string>();
    }
  }

  fs::path source;
  // a CSV is read in blocks, so it may be of any size; a MAT file is read whole, as an upload is
  if (!from.empty())
    source = input(root, from, as == "csv" ? std::numeric_limits<std::uint64_t>::max() : limits.upload_bytes, limits);
  NameHeld held_name(writes, root);  // a free name, so that no file is written over
  if (!name.empty()) to = held_name.take(query(r, "dir", "runs"), name, options.created);
  if (!to.ends_with(".pbr")) throw ApiError(400, "path", to + ": a results file ends .pbr");
  const fs::path target = root.dir / fs::path(to);
  const std::shared_ptr<std::mutex> one = lock_of(target);
  const std::lock_guard held(*one);
  check_target(root, to, limits, writes);
  std::error_code ec;
  if (!source.empty() && fs::equivalent(source, target, ec)) invalid("an import is a new file: target is not from=");
  if (r.headers.contains("if-match")) {
    if (!is_there(target)) throw ApiError(412, "hash", to + " is not there");
    check_match(r, open_file(root, to, limits));
  }
  if (as == "csv") {
    if (before_) before_(root, to, false);
    const auto bytes = [&]() -> std::unique_ptr<pbr::Stream> {
      if (source.empty()) return std::make_unique<Borrowed>(r.body);
      return pbr::open_file(source);
    };
    writing_to(to, [&] { pbr::import_csv(bytes, target, options); });
  } else {
    std::string read, xml;
    if (!source.empty()) read = whole(source);
    if (!init.empty()) xml = whole(input(root, init, kInitBytes, limits));
    if (before_) before_(root, to, false);
    writing_to(to, [&] { pbr::import_dsres(source.empty() ? std::string_view(r.body) : std::string_view(read), xml, target, options); });
  }

  const File made = open_file(root, to, limits);
  Response out = json_answer(head_json(made));
  add_etag(out, made);
  return out;
}

}  // namespace paperboat::pbrd
