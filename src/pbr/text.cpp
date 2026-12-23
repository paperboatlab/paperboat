// The CSV dialect (container.md 3.1, 3.4), part paths (1.2) and media types (1.3, 4.1).
#include <paperboat/pbr/pbr.hpp>

#include "internal.hpp"

#include <cstdint>
#include <map>

namespace paperboat::pbr {

// ---- the CSV dialect ----

std::string format_cell(const Cell& cell) {
  if (!cell) return {};
  const std::string& v = *cell;
  if (v.empty() || v.find_first_of(",\"\r\n") != std::string::npos || v.front() == ' ' || v.back() == ' ') {
    std::string out = "\"";
    for (const char c : v) {
      if (c == '"') out += '"';
      out += c;
    }
    return out + '"';
  }
  return v;
}

std::string format_row(const Row& cells) {
  std::string out;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (i) out += ',';
    out += format_cell(cells[i]);
  }
  return out + '\n';
}

std::string Stream::read_all() {
  std::string out;
  char buf[1 << 16];
  while (const std::size_t n = read(buf, sizeof buf)) out.append(buf, n);
  return out;
}

Rows::Rows(std::string path, std::unique_ptr<Stream> stream, std::uint64_t max_row_bytes)
    : path_(std::move(path)), stream_(std::move(stream)), buf_(std::size_t{1} << 16), max_row_bytes_(max_row_bytes) {
  Row header;
  bool got = false;
  try {
    got = parse(header);
  } catch (const LimitError& e) {
    throw LimitError(path_ + ", row 1: " + e.what());
  } catch (const Error& e) {
    throw Error(path_ + ", row 1: " + e.what());
  }
  if (!got) throw Error(path_ + ": no header");
  for (auto& h : header) header_.push_back(h.value_or(""));
}

int Rows::get() {
  if (pos_ == end_) {
    end_ = stream_->read(buf_.data(), buf_.size());
    pos_ = 0;
    if (end_ == 0) return -1;
  }
  return static_cast<unsigned char>(buf_[pos_++]);
}

// One row of cells; false at the end of the part. An empty unquoted cell is missing; \r\n is \n.
bool Rows::parse(Row& row) {
  row.clear();
  std::string cell;
  std::uint64_t used = 0;  // what the row holds so far, against max_row_bytes_
  const auto grow = [&](std::uint64_t by) {
    used += by;
    if (used > max_row_bytes_)
      throw LimitError("a row of more than " + std::to_string(max_row_bytes_) + " bytes: the part may not be a table");
  };
  int state = 0;  // 0 a cell's start, 1 in a bare cell, 2 in quotes, 3 a quote in quotes
  for (;;) {
    int c = get();
    if (c == '\r') {
      const int d = get();
      if (d == '\n') {
        c = '\n';
      } else if (d >= 0) {
        --pos_;  // the byte after a lone \r is read again
      }
    }
    if (c < 0) break;
    const char ch = static_cast<char>(c);
    if (state == 0 || state == 1) {
      if (ch == ',' || ch == '\n') {
        grow(kCellBytes);
        row.push_back(cell.empty() ? Cell{} : Cell{cell});
        cell.clear();
        state = 0;
        if (ch == '\n') return true;
      } else if (ch == '"') {
        if (state == 1) throw Error("a quote inside a bare cell: \"" + cell.substr(0, 64) + "\"");
        state = 2;
      } else {
        grow(1);
        cell += ch;
        state = 1;
      }
    } else if (state == 2) {
      if (ch == '"') {
        state = 3;
      } else {
        grow(1);
        cell += ch;
      }
    } else if (ch == '"') {  // state 3: a doubled quote
      grow(1);
      cell += '"';
      state = 2;
    } else if (ch == ',' || ch == '\n') {
      grow(kCellBytes);
      row.push_back(Cell{cell});
      cell.clear();
      state = 0;
      if (ch == '\n') return true;
    } else {
      throw Error("text after a closing quote: \"" + cell.substr(0, 64) + "\"");
    }
  }
  if (state == 2) throw Error("a quoted cell is not closed");
  if (!row.empty() || state != 0) {
    grow(kCellBytes);
    row.push_back(state == 3 ? Cell{cell} : cell.empty() ? Cell{}
                                                         : Cell{cell});
    return true;
  }
  return false;
}

bool Rows::next(Row& row) {
  if (!next_any(row)) return false;
  if (row.size() != header_.size())
    throw Error(path_ + ", row " + std::to_string(n_) + ": " + std::to_string(row.size()) + " cells, the header has " +
                std::to_string(header_.size()));
  return true;
}

bool Rows::next_any(Row& row) {
  bool got = false;
  try {
    got = parse(row);
  } catch (const LimitError& e) {
    throw LimitError(path_ + ", row " + std::to_string(n_ + 1) + ": " + e.what());
  } catch (const Error& e) {
    throw Error(path_ + ", row " + std::to_string(n_ + 1) + ": " + e.what());
  }
  if (!got) return false;
  ++n_;
  return true;
}

// ---- paths ----

namespace {

// The code points of a UTF-8 string; false when it isn't UTF-8.
bool decode_utf8(std::string_view s, std::u32string& out) {
  out.clear();
  for (std::size_t i = 0; i < s.size();) {
    const auto b = static_cast<unsigned char>(s[i]);
    std::size_t n = 0;
    char32_t cp = 0;
    if (b < 0x80) n = 1, cp = b;
    else if ((b & 0xE0) == 0xC0) n = 2, cp = b & 0x1Fu;
    else if ((b & 0xF0) == 0xE0) n = 3, cp = b & 0x0Fu;
    else if ((b & 0xF8) == 0xF0) n = 4, cp = b & 0x07u;
    else return false;
    if (i + n > s.size()) return false;
    for (std::size_t k = 1; k < n; ++k) {
      const auto c = static_cast<unsigned char>(s[i + k]);
      if ((c & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (c & 0x3Fu);
    }
    static constexpr char32_t kMin[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < kMin[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    out += cp;
    i += n;
  }
  return true;
}

// Unicode's default lower-case mapping for the scripts a path is likely to hold: ASCII, Latin-1, Latin Extended-A,
// Greek and Cyrillic (the engine carries no Unicode tables; a clash past these is not found).
char32_t lower(char32_t c) {
  if (c >= 'A' && c <= 'Z') return c + 32;
  if ((c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 32;
  if (c >= 0x100 && c <= 0x17F) {
    if (c == 0x130) return 'i';
    if (c == 0x178) return 0xFF;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c % 2 == 1) ? c + 1 : c;
    if (c == 0x138 || c == 0x149 || c == 0x17F) return c;
    return (c % 2 == 0) ? c + 1 : c;
  }
  if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) return c + 32;
  if (c >= 0x410 && c <= 0x42F) return c + 32;
  if (c >= 0x400 && c <= 0x40F) return c + 80;
  return c;
}

}  // namespace

bool is_utf8(std::string_view s) {
  std::u32string cps;
  return decode_utf8(s, cps);
}

std::u32string folded(std::string_view path) {
  std::u32string cps;
  decode_utf8(path, cps);
  for (auto& c : cps) c = lower(c);
  return cps;
}

namespace {

bool reserved(std::string_view name) {
  std::string base(name.substr(0, name.find('.')));
  for (auto& c : base)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  if (base == "con" || base == "prn" || base == "aux" || base == "nul") return true;
  return base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '1' && base[3] <= '9';
}

}  // namespace

std::optional<std::string> path_problem(std::string_view path) {
  if (path.empty() || path.front() == '/') return "an absolute or empty path";
  std::u32string cps;
  if (!decode_utf8(path, cps)) return "not UTF-8";
  if (path.size() > 255) return "longer than 255 bytes";
  for (const char32_t c : cps)
    if (c < 0x20 || c == 0x7F || c == '\\' || c == ':' || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' ||
        c == '*')
      return "a character a path may not hold";
  std::size_t start = 0;
  for (;;) {
    const std::size_t end = path.find('/', start);
    const std::string_view name =
        path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    if (name.empty() || name == "." || name == "..") return "a name '" + std::string(name) + "'";
    if (reserved(name)) return "a name Windows reserves, '" + std::string(name) + "'";
    if (name.back() == ' ' || name.back() == '.')
      return "a name ending in a space or a dot, '" + std::string(name) + "'";
    if (end == std::string_view::npos) break;
    start = end + 1;
  }
  return std::nullopt;
}

void check_paths(const std::vector<std::string>& paths) {
  std::map<std::u32string, std::string> seen;
  for (const auto& p : paths) {
    if (const auto problem = path_problem(p)) throw Refused("path", p + ": " + *problem, p);
    const auto [it, added] = seen.emplace(folded(p), p);
    if (!added) throw Refused("path", p + " and " + it->second + " differ only by case", p);
  }
}

// ---- media types ----

bool is_text(std::string_view t) {
  if (t.starts_with("text/")) return true;
  if (t == "application/toml" || t == "application/json" || t == "application/x-ndjson" || t == "image/svg+xml")
    return true;
  return t.ends_with("+json") || t.ends_with("+xml");
}

std::string media_type(std::string_view path) {
  const auto slash = path.rfind('/');
  const std::string_view name = path.substr(slash == std::string_view::npos ? 0 : slash + 1);
  const auto dot = name.rfind('.');
  if (dot == std::string_view::npos || dot == 0) return "text/plain";
  std::string ext(name.substr(dot));
  for (auto& c : ext)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  if (ext == ".csv") return "text/csv";
  if (ext == ".toml") return "application/toml";
  if (ext == ".json") return "application/json";
  if (ext == ".ndjson") return "application/x-ndjson";
  if (ext == ".svg") return "image/svg+xml";
  return "text/plain";
}

}  // namespace paperboat::pbr
