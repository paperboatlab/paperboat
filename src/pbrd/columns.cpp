// The column cache (docs/pbr/api.md 6).
#include "columns.hpp"

#include "changes.hpp"  // lock_of
#include "shared.hpp"
#include "thin.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <thread>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../pbr/internal.hpp"  // Sha256

namespace paperboat::pbrd {

namespace fs = std::filesystem;
namespace pbr = paperboat::pbr;

namespace {

// The smallest blocks, and how many of one size make the next.
constexpr std::uint64_t kBlock = 64, kFan = 16;
constexpr std::uint32_t kNone = 0xFFFFFFFF;  // a block with no sample to compare
// The bytes of a group of rows, which are held until they are written: so few that one column read out of its groups
// takes few pages.
constexpr std::uint64_t kGroup = std::uint64_t{4} << 20;
constexpr std::size_t kHeld = std::size_t{32} << 20;  // the blocks' bytes held before they are written out
// What a reader going forward has passed is let go this much at a time: it holds about this and a group of the cache.
constexpr std::uint64_t kBehind = std::uint64_t{2} << 20;

// A file of the cache, mapped to be read.
class Map {
 public:
  Map() = default;
  Map(const Map&) = delete;
  Map& operator=(const Map&) = delete;
  ~Map() {
    if (data_) ::munmap(data_, size_);
    if (fd_ >= 0) ::close(fd_);
  }
  bool open(const fs::path& p, std::uint64_t size) {
    if (size == 0) return true;
    fd_ = ::open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat st{};
    return fd_ >= 0 && ::fstat(fd_, &st) == 0 && static_cast<std::uint64_t>(st.st_size) == size && map(size);
  }
  // The file of `of` mapped once more, for a reader that lets go of what it has passed while others read that one.
  bool again(const Map& of) {
    if (!of.data_) return true;
    fd_ = ::fcntl(of.fd_, F_DUPFD_CLOEXEC, 0);
    return fd_ >= 0 && map(of.size_);
  }
  const char* data() const { return static_cast<const char*>(data_); }
  // For a reader going forward: the pages before `to` are let go, kBehind or more at a time.
  void passed(std::uint64_t to) {
    if (to < gone_ + kBehind) return;
    static const auto page = static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE));
    const std::uint64_t end = std::min<std::uint64_t>(to, size_) / page * page;
    if (end <= gone_) return;
    afresh(gone_, end);
    gone_ = end;
  }
  // Lets every page go, for a reader that starts at the front again.
  void forget() {
    if (data_) afresh(0, size_);
    gone_ = 0;
  }

 private:
  bool map(std::uint64_t size) {
    void* m = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd_, 0);
    if (m == MAP_FAILED) return false;
    data_ = m;
    size_ = size;
    return true;
  }
  // Maps the file over these bytes again, which takes their pages out of the process on Linux and on a Mac alike; a
  // Mac's madvise would be no more than a hint. They are read from the file again if asked for.
  void afresh(std::uint64_t from, std::uint64_t to) {
    if (::mmap(static_cast<char*>(data_) + from, to - from, PROT_READ, MAP_PRIVATE | MAP_FIXED, fd_,
               static_cast<off_t>(from)) == MAP_FAILED)
      throw std::runtime_error("cannot map the column cache again");
  }

  void* data_ = nullptr;
  std::size_t size_ = 0;
  std::uint64_t gone_ = 0;  // the bytes before it have been let go
  int fd_ = -1;
};

// A numeric column's type, asked of every row it looks at: never by its name there.
enum class Type { f64,
                  i64,
                  boolean };
Type type_of(const std::string& name) { return name == "f64" ? Type::f64 : name == "i64" ? Type::i64
                                                                                         : Type::boolean; }

// How `values` is laid out: groups of `group` rows, the last with what is left, and in each the columns one after
// another, each its values and then its mask, a bit a row. One file for them all: a file for each column made the
// first look at a table of 100 000 take minutes.
struct Layout {
  std::uint64_t rows = 0, group = 1, columns = 0, width = 0;  // width: the bytes of one row's values
  static std::uint64_t mask_bytes(std::uint64_t n) { return (n + 7) / 8; }
  std::uint64_t group_bytes(std::uint64_t n) const { return width * n + columns * mask_bytes(n); }
  std::uint64_t in(std::uint64_t g) const { return std::min(group, rows - g * group); }  // the rows of group g
  std::uint64_t group_start(std::uint64_t row) const { return row / group * group_bytes(group); }  // of the row's group
  // where column `index`, with `before` bytes of the other columns before it in a row, starts in a group of n rows
  static std::uint64_t start(std::uint64_t index, std::uint64_t before, std::uint64_t n) {
    return before * n + index * mask_bytes(n);
  }
  std::uint64_t bytes() const { return rows / group * group_bytes(group) + group_bytes(rows % group); }
};

struct Column {
  Type type = Type::f64;
  bool missing = false;  // has a row with no value
  std::uint64_t index = 0, before = 0;  // its place among the columns, and the bytes of a row before it
  const Layout* layout = nullptr;
  const char* values = nullptr;  // the cache's `values`, every column's
  const char* blocks = nullptr;  // its own of `blocks`

  std::size_t width() const { return type == Type::boolean ? 1 : 8; }
  // Its part of group g: its values, its mask, the group's first row and how many it has.
  struct Part {
    const char* values;
    const char* mask;
    std::uint64_t first, rows;
  };
  Part part(std::uint64_t g) const {
    const std::uint64_t n = layout->in(g);
    const char* at = values + g * layout->group_bytes(layout->group) + Layout::start(index, before, n);
    return {at, at + n * width(), g * layout->group, n};
  }
  static bool gap(const Part& p, std::uint64_t i) { return static_cast<unsigned char>(p.mask[i / 8]) >> (i % 8) & 1u; }
  bool there(std::uint64_t row) const {
    if (!missing) return true;
    const Part p = part(row / layout->group);
    return !gap(p, row - p.first);
  }
  // The first row of [from, to) with no value, else `to`: a word of the mask at a time.
  std::uint64_t first_missing(std::uint64_t from, std::uint64_t to) const {
    if (!missing) return to;
    while (from < to) {
      const Part p = part(from / layout->group);
      const std::uint64_t end = std::min(p.rows, to - p.first);
      for (std::uint64_t i = from - p.first; i < end;) {
        if (i % 64 == 0 && end - i >= 64) {
          std::uint64_t word;
          std::memcpy(&word, p.mask + i / 8, sizeof word);
          if (word == 0) {
            i += 64;
            continue;
          }
        }
        if (gap(p, i)) return p.first + i;
        ++i;
      }
      from = p.first + end;
    }
    return to;
  }
  std::uint64_t bits(std::uint64_t row) const {
    const Part p = part(row / layout->group);
    if (type == Type::boolean) return static_cast<unsigned char>(p.values[row - p.first]);
    std::uint64_t v = 0;
    std::memcpy(&v, p.values + (row - p.first) * 8, 8);  // this machine's own order, as it wrote them
    return v;
  }
  bool comparable(std::uint64_t row) const {
    return there(row) && (type != Type::f64 || !std::isnan(std::bit_cast<double>(bits(row))));
  }
  bool less(std::uint64_t a, std::uint64_t b) const {
    if (type == Type::f64) return std::bit_cast<double>(bits(a)) < std::bit_cast<double>(bits(b));
    if (type == Type::i64) return std::bit_cast<std::int64_t>(bits(a)) < std::bit_cast<std::int64_t>(bits(b));
    return bits(a) < bits(b);
  }
  pbr::Datum datum(std::uint64_t row) const {
    if (type == Type::f64) return std::bit_cast<double>(bits(row));
    if (type == Type::i64) return std::bit_cast<std::int64_t>(bits(row));
    return bits(row) != 0;
  }
};

// The rows of the lowest and highest seen, the first of equals kept.
struct Extremes {
  std::uint32_t low = kNone, high = kNone;
  void add(const Column& c, std::uint32_t lo, std::uint32_t hi) {
    if (lo != kNone && (low == kNone || c.less(lo, low))) low = lo;
    if (hi != kNone && (high == kNone || c.less(high, hi))) high = hi;
  }
  void row(const Column& c, std::uint64_t r) {
    if (c.comparable(r)) add(c, static_cast<std::uint32_t>(r), static_cast<std::uint32_t>(r));
  }
};

// How many blocks each level has over `rows`: the first of kBlock rows, each next of kFan of those below.
std::vector<std::uint64_t> levels(std::uint64_t rows) {
  std::vector<std::uint64_t> out;
  for (std::uint64_t size = kBlock; size <= rows; size *= kFan) out.push_back(rows / size);  // whole blocks only
  return out;
}

std::uint64_t blocks_bytes(std::uint64_t rows) {
  std::uint64_t n = 0;
  for (const std::uint64_t count : levels(rows)) n += count;
  return n * 2 * sizeof(std::uint32_t);
}

void put(const fs::path& p, const std::string& bytes) {
  std::ofstream out(p, std::ios::binary | std::ios::app);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  out.close();
  if (!out) throw std::runtime_error("cannot write " + p.string());
}

// The bytes a stream hands on, hashed as they pass.
class Hashed : public pbr::Stream {
 public:
  Hashed(std::unique_ptr<pbr::Stream> in, pbr::Sha256& hash) : in_(std::move(in)), hash_(hash) {}
  std::size_t read(char* out, std::size_t n) override {
    const std::size_t got = in_->read(out, n);
    hash_.add(out, got);
    return got;
  }

 private:
  std::unique_ptr<pbr::Stream> in_;
  pbr::Sha256& hash_;
};

// Reads a stream on a thread of its own, a few pieces ahead, so what it does (inflate, hash) runs beside what reads it:
// the first pass over a long run is then as long as its slowest step, not their sum.
class Ahead : public pbr::Stream {
 public:
  explicit Ahead(std::unique_ptr<pbr::Stream> in) : in_(std::move(in)), thread_([this] { run(); }) {}
  ~Ahead() override {
    {
      const std::lock_guard lock(mutex_);
      stop_ = true;
    }
    changed_.notify_all();
    thread_.join();
  }
  std::size_t read(char* out, std::size_t n) override {
    if (at_ == piece_.size()) {
      std::unique_lock lock(mutex_);
      changed_.wait(lock, [this] { return !pieces_.empty() || done_; });
      if (pieces_.empty()) {
        if (failed_) std::rethrow_exception(failed_);
        return 0;
      }
      piece_ = std::move(pieces_.front());
      pieces_.pop_front();
      at_ = 0;
      changed_.notify_all();
    }
    const std::size_t got = std::min(n, piece_.size() - at_);
    std::memcpy(out, piece_.data() + at_, got);
    at_ += got;
    return got;
  }

 private:
  void run() {
    try {
      for (;;) {
        std::string piece(std::size_t{256} << 10, '\0');
        piece.resize(in_->read(piece.data(), piece.size()));
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return pieces_.size() < 4 || stop_; });
        if (stop_ || piece.empty()) break;
        pieces_.push_back(std::move(piece));
        changed_.notify_all();
      }
    } catch (...) {
      const std::lock_guard lock(mutex_);
      failed_ = std::current_exception();
    }
    const std::lock_guard lock(mutex_);
    done_ = true;
    changed_.notify_all();
  }

  std::unique_ptr<pbr::Stream> in_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<std::string> pieces_;
  std::string piece_;  // the one being read
  std::size_t at_ = 0;
  std::exception_ptr failed_;
  bool done_ = false, stop_ = false;
  std::thread thread_;  // last: it uses the rest
};

}  // namespace

struct Columns::Data {
  Layout layout;
  Map t, values, blocks;
  std::vector<Column> columns;  // those asked for
  std::unordered_map<std::string, std::size_t> places;

  double time(std::uint64_t row) const {
    double x = 0;
    std::memcpy(&x, t.data() + row * 8, 8);
    return x;
  }
  // A reader going forward is done with the rows before `row`: their times and values are let go.
  void passed(std::uint64_t row) {
    t.passed(row * 8);
    values.passed(layout.group_start(row));
  }

  // The cache in `dir`, if it is whole and has every column of `wanted`.
  static std::unique_ptr<Data> open(const fs::path& dir,
                                    const std::vector<std::pair<std::string, std::string>>& wanted) {
    std::ifstream in(dir / "index.json", std::ios::binary);
    if (!in) return nullptr;
    const ojson index = ojson::parse(in, nullptr, false);
    if (!index.is_object() || !index.contains("rows") || !index.contains("group") || !index.contains("columns"))
      return nullptr;
    auto data = std::make_unique<Data>();
    Layout& layout = data->layout;
    layout.rows = index.at("rows").get<std::uint64_t>();
    layout.group = index.at("group").get<std::uint64_t>();
    if (layout.group == 0) return nullptr;
    struct Listed {
      const ojson* column;
      std::uint64_t index, before;
    };
    std::unordered_map<std::string_view, Listed> listed;  // not searched for each: there may be 100 000
    for (const auto& c : index.at("columns")) {
      listed.try_emplace(c.at("id").get_ref<const std::string&>(), Listed{&c, layout.columns, layout.width});
      ++layout.columns;
      layout.width += type_of(c.at("type").get<std::string>()) == Type::boolean ? 1u : 8u;
    }
    const std::uint64_t n = layout.rows, in_blocks = blocks_bytes(n);
    if (!data->t.open(dir / "t", n * 8) || !data->values.open(dir / "values", layout.bytes()) ||
        !data->blocks.open(dir / "blocks", layout.columns * in_blocks))
      return nullptr;
    for (const auto& [id, type] : wanted) {
      const auto it = listed.find(id);
      if (it == listed.end() || it->second.column->at("type") != type) return nullptr;
      Column c;
      c.type = type_of(type);
      c.missing = it->second.column->at("missing").get<bool>();
      c.index = it->second.index;
      c.before = it->second.before;
      c.layout = &data->layout;
      c.values = data->values.data();
      c.blocks = data->blocks.data() + c.index * in_blocks;
      data->places[id] = data->columns.size();
      data->columns.push_back(c);
    }
    return data;
  }

  // Writes the cache of the part into the empty folder `dir`. False: this part is not one to keep.
  static bool build(const fs::path& dir, const pbr::Container& file, const std::string& part, const std::string& sha256,
                    const std::vector<std::pair<std::string, std::string>>& wanted, const Limits& limits) {
    pbr::Sha256 hash;
    std::vector<bool> gaps(wanted.size(), false);
    std::vector<std::uint64_t> widths, befores;
    Layout layout;
    layout.columns = wanted.size();
    for (const auto& [id, type] : wanted) {
      widths.push_back(type_of(type) == Type::boolean ? 1 : 8);
      befores.push_back(layout.width);
      layout.width += widths.back();
    }
    layout.group = std::max<std::uint64_t>(kGroup / (layout.width + Layout::mask_bytes(layout.columns) + 8), 1);
    std::uint64_t n = 0;
    {
      // three threads: one inflates, one hashes, this one parses
      auto inflated = std::make_unique<Ahead>(open_part(file, part, limits));
      pbr::Rows table(part, std::make_unique<Ahead>(std::make_unique<Hashed>(std::move(inflated), hash)), limits.row_bytes);
      std::vector<std::size_t> at;
      const auto& header = table.header();
      const auto place = pbr::places(header);
      auto index = [&](const std::string& id) {
        const auto it = place.find(id);
        return it == place.end() ? header.size() : it->second;
      };
      const std::size_t t_at = index("t");
      for (const auto& [id, type] : wanted) at.push_back(index(id));
      if (t_at == header.size() || std::find(at.begin(), at.end(), header.size()) != at.end()) return false;

      std::string group(layout.group_bytes(layout.group), '\0'), times;
      // the `rows` rows of a group, its columns moved together when it is not a whole one
      auto out = [&](std::uint64_t rows) {
        put(dir / "t", times);
        times.clear();
        if (rows == layout.group) {
          put(dir / "values", group);
        } else {
          std::string last;
          last.reserve(layout.group_bytes(rows));
          for (std::size_t i = 0; i < wanted.size(); ++i) {
            const std::uint64_t from = Layout::start(i, befores[i], layout.group);
            last.append(group, from, widths[i] * rows);
            last.append(group, from + widths[i] * layout.group, Layout::mask_bytes(rows));
          }
          put(dir / "values", last);
        }
        std::fill(group.begin(), group.end(), '\0');
      };
      pbr::Row row;
      double last = -HUGE_VAL;
      std::uint64_t held = 0;  // rows in `group`
      while (table.next(row)) {
        if (!row[t_at] || n >= kNone) return false;
        const double x = pbr::parse_double(*row[t_at]);
        if (!std::isfinite(x) || x < last) return false;
        last = x;
        times.append(reinterpret_cast<const char*>(&x), 8);
        for (std::size_t i = 0; i < wanted.size(); ++i) {
          const pbr::Datum v = pbr::decode(row[at[i]], wanted[i].second);
          std::uint64_t bits = 0;
          if (const auto* d = std::get_if<double>(&v)) bits = std::bit_cast<std::uint64_t>(*d);
          else if (const auto* k = std::get_if<std::int64_t>(&v)) bits = static_cast<std::uint64_t>(*k);
          else if (const auto* b = std::get_if<bool>(&v)) bits = *b ? 1 : 0;
          const std::uint64_t from = Layout::start(i, befores[i], layout.group);
          std::memcpy(group.data() + from + held * widths[i], &bits, widths[i]);
          if (std::holds_alternative<std::monostate>(v)) {
            char& byte = group[from + widths[i] * layout.group + held / 8];
            byte = static_cast<char>(static_cast<unsigned char>(byte) | 1u << (held % 8));
            gaps[i] = true;
          }
        }
        ++n;
        if (++held == layout.group) {
          out(held);
          held = 0;
        }
      }
      out(held);
    }
    if (hash.hex() != sha256) return false;  // the key must say what the values are of

    layout.rows = n;
    Map values;
    if (!values.open(dir / "values", layout.bytes())) return false;
    ojson list = ojson::array();
    std::string blocks;
    // so many columns at a time that their values, some 16 MiB, are what is resident of the whole table
    const std::size_t together = static_cast<std::size_t>(std::max<std::uint64_t>((std::uint64_t{2} << 20) / (n + 1), 1));
    for (std::size_t i = 0; i < wanted.size(); ++i) {
      if (i % together == 0) values.forget();
      Column c;
      c.type = type_of(wanted[i].second);
      c.missing = gaps[i];
      c.index = i;
      c.before = befores[i];
      c.layout = &layout;
      c.values = values.data();
      std::vector<Extremes> below, level;
      for (std::uint64_t size = kBlock; size <= n; size *= kFan) {
        if (together == 1) values.forget();  // a column this long is let go as it is read, each time it is
        level.assign(static_cast<std::size_t>(n / size), {});
        for (std::size_t b = 0; b < level.size(); ++b) {
          if (together == 1) values.passed(layout.group_start(b * size));
          if (size == kBlock)
            for (std::uint64_t r = b * kBlock; r < (b + 1) * kBlock; ++r) level[b].row(c, r);
          else
            for (std::size_t k = b * kFan; k < (b + 1) * kFan; ++k) level[b].add(c, below[k].low, below[k].high);
          blocks.append(reinterpret_cast<const char*>(&level[b].low), 4);
          blocks.append(reinterpret_cast<const char*>(&level[b].high), 4);
        }
        below.swap(level);
      }
      if (blocks.size() >= kHeld) {
        put(dir / "blocks", blocks);
        blocks.clear();
      }
      list.push_back({{"id", wanted[i].first}, {"type", wanted[i].second}, {"missing", c.missing}});
    }
    put(dir / "blocks", blocks);
    // last: a folder without it is not whole
    put(dir / "index.json", ojson{{"rows", n}, {"group", layout.group}, {"columns", list}}.dump());
    return true;
  }
};

namespace {

// A cache being made, or left half made: <sha256>.<number>.
bool unnamed(const fs::path& folder) { return folder.filename().string().find('.') != std::string::npos; }

// Each file a cache was made from, or read for, is a `from.<of the file and part>` in the cache's folder: what the
// bytes of the table were in had then, the part, and the file. So a cache goes with the last of the files that has
// its table: one deleted, or replaced by other data.
constexpr std::string_view kFrom = "from.";

struct Had {
  std::uintmax_t size = 0;
  std::int64_t time = 0;
  bool operator==(const Had&) const = default;
};

// The file a part's bytes are in: a folder's table is one of its own, a zip is the whole.
fs::path holding(const fs::path& file, const std::string& part) {
  std::error_code ec;
  return fs::is_directory(file, ec) ? file / fs::path(part) : file;
}

std::optional<Had> had(const fs::path& at) {
  std::error_code size_error, time_error;
  const std::uintmax_t size = fs::file_size(at, size_error);
  const fs::file_time_type time = fs::last_write_time(at, time_error);
  if (size_error || time_error) return std::nullopt;
  return Had{size, static_cast<std::int64_t>(time.time_since_epoch().count())};
}

struct From {
  Had then;
  std::string part, file;
};

std::optional<From> read_from(const fs::path& record) {
  std::ifstream in(record, std::ios::binary);
  From from;
  if (!(in >> from.then.size >> from.then.time) || in.get() != '\n' || !std::getline(in, from.part)) return std::nullopt;
  from.file.assign(std::istreambuf_iterator<char>(in), {});  // the rest: a path may hold a newline
  if (from.file.empty()) return std::nullopt;
  return from;
}

fs::path from_record(const fs::path& cache, const fs::path& file, const std::string& part) {
  return cache / (std::string(kFrom) + pbr::sha256_hex(file.string() + '\n' + part).substr(0, 32));
}

// Written whole or not at all: one half written would read as a file that is gone.
void note_from(const fs::path& cache, const fs::path& file, const std::string& part, const Had& then) {
  const fs::path record = from_record(cache, file, part);
  if (const auto was = read_from(record); was && was->then == then) return;
  std::random_device entropy;
  const fs::path making = cache / ("new." + std::to_string(entropy()));
  std::ofstream out(making, std::ios::binary);
  out << then.size << ' ' << then.time << '\n'
      << part << '\n'
      << file.string();
  out.close();
  std::error_code ec;
  if (out) fs::rename(making, record, ec);
  if (!out || ec) fs::remove(making, ec);
}

// A folder's table is a file of its own, which can be changed with the listing left as it was: its cache is taken
// only while the file is what it was when the cache was made from it. A zip's listing says what is in it.
bool unchanged(const fs::path& cache, const pbr::Container& file, const std::string& part, const Had& now) {
  if (file.form != "folder") return true;
  const auto was = read_from(from_record(cache, file.source, part));
  return was && was->then == now;
}

std::string hash_of(const pbr::Part& part) {
  std::string sha256 = part.entry.string_or("sha256");
  if (sha256.starts_with("sha256:")) sha256.erase(0, 7);
  return sha256;
}

// Whether the file a record of `cache` names still has its table. One that changed and does is noted as it is now, so
// it is not opened again; a folder's table is hashed for that, as its listing does not say what the file holds.
bool still_has(const fs::path& cache, const From& from) {
  const fs::path file = from.file;
  const std::optional<Had> now = had(holding(file, from.part));  // before it is read
  if (now == from.then) return true;                             // as it was: not opened
  struct stat st{};
  if (!now || ::lstat(file.c_str(), &st) != 0 || !(S_ISREG(st.st_mode) || S_ISDIR(st.st_mode))) return false;
  try {
    const pbr::Container c = pbr::Container::open(file);
    const auto part = c.parts.find(from.part);
    if (c.stopped || part == c.parts.end() || !part->second.listed || hash_of(part->second) != cache.filename().string()) return false;
    if (c.form == "folder" && c.check(from.part) != "ok") return false;
    note_from(cache, file, from.part, *now);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace

void clear_unfinished_columns(const fs::path& dir) {
  std::vector<fs::path> left;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code no;
    if (unnamed(it->path()) || !fs::exists(it->path() / "index.json", no)) left.push_back(it->path());
  }
  for (const fs::path& p : left) fs::remove_all(p, ec);
}

void drop_left_columns(const fs::path& dir) {
  std::error_code ec;
  std::vector<fs::path> caches;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (!unnamed(it->path())) caches.push_back(it->path());
  for (const fs::path& cache : caches) {
    const std::shared_ptr<std::mutex> one = lock_of(cache);
    const std::unique_lock making_it(*one, std::try_to_lock);
    if (!making_it) continue;
    bool kept = false;
    std::vector<fs::path> gone;
    std::error_code no;
    for (fs::directory_iterator it(cache, no), end; !no && it != end; it.increment(no)) {
      if (!it->path().filename().string().starts_with(kFrom)) continue;
      const auto from = read_from(it->path());
      if (from && still_has(cache, *from)) kept = true;
      else gone.push_back(it->path());
    }
    // one that names no file (made by a version before) goes by its age alone, as trim_columns has it
    if (!kept && !gone.empty()) fs::remove_all(cache, no);
    else
      for (const fs::path& record : gone) fs::remove(record, no);
  }
}

void trim_columns(const fs::path& dir, const fs::path& keep, std::uint64_t cap) {
  struct Kept {
    fs::file_time_type used;
    std::uint64_t bytes;
    fs::path path;
  };
  std::vector<Kept> all;
  std::uint64_t total = 0;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code no;
    Kept k{fs::last_write_time(it->path() / "index.json", no), 0, it->path()};
    if (no || unnamed(it->path())) continue;  // one being made
    for (fs::directory_iterator f(it->path(), no); !no && f != fs::directory_iterator(); f.increment(no))
      if (const auto size = f->file_size(no); !no) k.bytes += size;
    total += k.bytes;
    all.push_back(std::move(k));
  }
  std::sort(all.begin(), all.end(), [](const Kept& a, const Kept& b) { return a.used < b.used; });
  for (const Kept& k : all) {
    if (total <= cap) break;
    if (k.path == keep) continue;
    fs::remove_all(k.path, ec);  // a reader that has it mapped keeps what it has
    total -= k.bytes;
  }
}

Columns::Columns(std::unique_ptr<Data> data) : data_(std::move(data)) {}
Columns::~Columns() = default;

std::shared_ptr<const Columns> Columns::of(const fs::path& dir, const pbr::Container& file, const std::string& part,
                                           const std::vector<std::pair<std::string, std::string>>& columns,
                                           const std::vector<std::string>& asked, const Limits& limits) {
  if (dir.empty()) return nullptr;
  std::vector<std::pair<std::string, std::string>> read;
  const std::unordered_set<std::string_view> wanted(asked.begin(), asked.end());
  for (const auto& column : columns)
    if (wanted.contains(column.first)) read.push_back(column);
  const auto found = file.parts.find(part);
  // not one still being written, or left by a writer that stopped
  if (file.stopped || found == file.parts.end() || !found->second.listed) return nullptr;
  const std::string sha256 = hash_of(found->second);
  // the key names a folder: nothing but a hash may
  if (sha256.size() != 64 || sha256.find_first_not_of("0123456789abcdef") != std::string::npos) return nullptr;
  try {
    if (file.size(part) < kCachedFrom) return nullptr;
    const fs::path at = dir / sha256;
    std::error_code ec;
    // before its bytes are read: a change while they are shows next time
    const std::optional<Had> now = had(holding(file.source, part));
    if (!now) return nullptr;
    auto kept = [&]() -> std::shared_ptr<const Columns> {
      if (!unchanged(at, file, part, *now)) return nullptr;
      auto data = Data::open(at, read);
      if (!data) return nullptr;
      note_from(at, file.source, part, *now);
      fs::last_write_time(at / "index.json", fs::file_time_type::clock::now(), ec);  // used: the last to go
      return std::shared_ptr<const Columns>(new Columns(std::move(data)));
    };
    if (auto found_one = kept()) return found_one;
    // One call makes a part's cache, and those for the same part meanwhile wait for it: a page's plots asking at once
    // cost one pass. What it could not make, another pass would not either.
    const std::shared_ptr<std::mutex> one = lock_of(at);
    std::unique_lock making_it(*one, std::try_to_lock);
    if (!making_it) {
      making_it.lock();
      return kept();
    }
    if (auto found_one = kept()) return found_one;  // made since the first look
    std::random_device entropy;
    const fs::path making = dir / (sha256 + "." + std::to_string(entropy()));
    fs::create_directories(making);
    struct Cleanup {
      fs::path p;
      ~Cleanup() {
        std::error_code no;
        fs::remove_all(p, no);
      }
    } cleanup{making};
    if (!Data::build(making, file, part, sha256, columns, limits)) return nullptr;
    // the other files that read the one that is there now still have this table
    for (fs::directory_iterator it(at, ec), end; !ec && it != end; it.increment(ec))
      if (const std::string name = it->path().filename().string(); name.starts_with(kFrom)) {
        std::error_code no;
        fs::copy_file(it->path(), making / name, no);
      }
    note_from(making, file.source, part, *now);
    fs::remove_all(at, ec);  // one that is there but not whole, or made before a change
    fs::rename(making, at, ec);
    auto made = kept();
    if (made) trim_columns(dir, at, limits.cache_bytes);
    return made;
  } catch (const std::exception&) {  // the CSV says what is wrong with it when it is read itself
    return nullptr;
  }
}

std::uint64_t Columns::rows() const { return data_->layout.rows; }
double Columns::t(std::uint64_t row) const { return data_->time(row); }
void Columns::passed(std::uint64_t row) const { data_->passed(row); }
std::size_t Columns::place(const std::string& id) const { return data_->places.at(id); }
pbr::Datum Columns::value(std::size_t column, std::uint64_t row) const {
  const Column& c = data_->columns[column];
  return c.there(row) ? c.datum(row) : pbr::Datum(std::monostate{});
}

bool Columns::thin(const std::string& id, double from, double to, std::uint64_t buckets,
                   const std::function<bool(double, const pbr::Datum&)>& take) const {
  // t and the values mapped once more, for this call alone: it lets go of what it has passed while other threads thin
  // this cache's other columns
  Data own;
  own.layout = data_->layout;
  if (!own.t.again(data_->t) || !own.values.again(data_->values))
    throw std::runtime_error("cannot map the column cache again");
  Column c = data_->columns[place(id)];
  c.values = own.values.data();
  const std::uint64_t n = own.layout.rows;
  // the first row of [lo, hi) for which `past` holds, t never falling
  auto first_row = [&](std::uint64_t lo, std::uint64_t hi, const auto& past) {
    while (lo < hi) {
      const std::uint64_t mid = lo + (hi - lo) / 2;
      if (past(own.time(mid))) hi = mid;
      else lo = mid + 1;
    }
    return lo;
  };
  const std::uint64_t end = first_row(0, n, [&](double x) { return x > to; });
  std::uint64_t a = first_row(0, end, [&](double x) { return x >= from; });
  const Buckets cut(from, to, buckets);
  const std::vector<std::uint64_t> counts = levels(n);
  std::vector<std::uint64_t> starts;  // each level's first block, among all
  for (std::uint64_t at = 0; const std::uint64_t blocks : counts) starts.push_back(at), at += blocks;

  std::optional<std::uint64_t> previous;  // the last row handed on
  while (a < end) {
    own.passed(a);
    const std::uint64_t k = cut.of(own.time(a));
    auto later = [&](double x) { return cut.of(x) > k; };
    std::uint64_t step = 1;  // the next bucket's first row is near: looked for outwards from this one's
    while (a + step < end && !later(own.time(a + step))) step *= 2;
    const std::uint64_t b = first_row(a + step / 2, std::min(end, a + step), later);
    std::uint64_t first = a, last = b;
    while (first < b && !c.there(first)) ++first;
    if (first < b) {
      while (!c.there(last - 1)) --last;
      Extremes found;
      // rows one by one up to a block's edge, then the largest whole block that starts there and ends in the bucket
      for (std::uint64_t r = a; r < b;) {
        if (r % kBlock != 0 || r + kBlock > b) {
          for (const std::uint64_t stop = std::min(b, r - r % kBlock + kBlock); r < stop; ++r) found.row(c, r);
          continue;
        }
        std::size_t level = 0;
        std::uint64_t size = kBlock;
        while (level + 1 < starts.size() && r % (size * kFan) == 0 && r + size * kFan <= b) size *= kFan, ++level;
        std::uint32_t pair[2];
        std::memcpy(pair, c.blocks + (starts[level] + r / size) * 8, 8);
        found.add(c, pair[0], pair[1]);
        r += size;
      }
      std::array<std::uint64_t, 4> kept = {first, found.low == kNone ? first : found.low,
                                           found.high == kNone ? first : found.high, last - 1};
      std::sort(kept.begin(), kept.end());
      for (std::size_t i = 0; i < kept.size(); ++i) {
        if (i > 0 && kept[i] == kept[i - 1]) continue;
        if (previous) {
          const std::uint64_t gap = c.first_missing(*previous + 1, kept[i]);
          if (gap < kept[i] && !take(own.time(gap), std::monostate{})) return false;
        }
        if (!take(own.time(kept[i]), c.datum(kept[i]))) return false;
        previous = kept[i];
      }
    }
    a = b;
  }
  return true;
}

}  // namespace paperboat::pbrd
