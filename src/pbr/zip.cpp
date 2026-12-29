// The zip form (container.md 1.5): its central directory read with Zip64 and data descriptors, entries stored or
// deflated, and the writer that zips a folder form. miniz does the deflate and the inflate, nothing else: what an
// entry may be is the container's to decide, so the zip itself is read and written here.
#include <algorithm>
#include <cstring>

#include <miniz.h>

#include "internal.hpp"

namespace paperboat::pbr {

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50, kEnd64 = 0x06064b50,
                        kLocator64 = 0x07064b50;
constexpr std::uint32_t kMax32 = 0xFFFFFFFF;
constexpr std::uint64_t kQuickTable = std::uint64_t{4} << 20;  // from this size on a table is compressed for speed
constexpr std::uint16_t kDate = (1 << 5) | 1;  // 1980-01-01, 00:00

std::uint16_t u16(const unsigned char* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
std::uint32_t u32(const unsigned char* p) {
  return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
         static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
std::uint64_t u64(const unsigned char* p) { return u32(p) | static_cast<std::uint64_t>(u32(p + 4)) << 32; }

void put16(std::string& s, std::uint64_t v) {
  for (int i = 0; i < 2; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}
void put32(std::string& s, std::uint64_t v) {
  for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}
void put64(std::string& s, std::uint64_t v) {
  for (int i = 0; i < 8; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
}

// At most `n` bytes at `offset`: never more than the file holds there, whatever an offset or a size read from the file
// says (pb#614), so a short read is how a size past the end shows, and the caller refuses the zip.
std::string read_at(std::ifstream& f, std::uint64_t offset, std::size_t n) {
  f.clear();
  f.seekg(0, std::ios::end);
  const auto end = f.tellg();
  const std::uint64_t size = end > 0 ? static_cast<std::uint64_t>(end) : 0;
  if (offset >= size) return {};
  std::string out(static_cast<std::size_t>(std::min<std::uint64_t>(n, size - offset)), '\0');
  f.seekg(static_cast<std::streamoff>(offset));
  f.read(out.data(), static_cast<std::streamsize>(out.size()));
  out.resize(static_cast<std::size_t>(f.gcount()));
  return out;
}

const unsigned char* bytes(const std::string& s) { return reinterpret_cast<const unsigned char*>(s.data()); }

class FileStream : public Stream {
 public:
  FileStream(const Beneath& file, std::uint64_t offset, std::optional<std::uint64_t> length)
      : f_(file.read()), left_(length.value_or(UINT64_MAX)) {
    f_.seekg(static_cast<std::streamoff>(offset));
  }
  std::size_t read(char* out, std::size_t n) override {
    n = static_cast<std::size_t>(std::min<std::uint64_t>(n, left_));
    if (n == 0) return 0;
    f_.read(out, static_cast<std::streamsize>(n));
    const auto got = static_cast<std::size_t>(f_.gcount());
    left_ -= got;
    return got;
  }

 private:
  std::ifstream f_;
  std::uint64_t left_;
};

// An entry's bytes as they come out, checked against its CRC at the end.
class EntryStream : public Stream {
 public:
  EntryStream(std::unique_ptr<Stream> in, const ZipEntry& e) : in_(std::move(in)), e_(e), inflate_(e.method == 8) {
    if (inflate_) {
      std::memset(&z_, 0, sizeof z_);
      if (mz_inflateInit2(&z_, -MZ_DEFAULT_WINDOW_BITS) != MZ_OK) throw Error(e.name + ": cannot inflate");
      buf_.resize(std::size_t{1} << 16);
      z_.next_in = reinterpret_cast<const unsigned char*>(buf_.data());  // empty, but never null: inflate adds to it
    }
  }
  ~EntryStream() override {
    if (inflate_) mz_inflateEnd(&z_);
  }
  std::size_t read(char* out, std::size_t n) override {
    std::size_t got = 0;
    if (!inflate_) {
      got = in_->read(out, n);
    } else {
      z_.next_out = reinterpret_cast<unsigned char*>(out);
      z_.avail_out = static_cast<unsigned>(std::min<std::size_t>(n, 1u << 30));
      while (!ended_ && z_.avail_out > 0) {
        // inflate first: what it holds back from a short read comes out before any more input is fetched
        const int r = mz_inflate(&z_, MZ_NO_FLUSH);
        if (r == MZ_STREAM_END) {
          ended_ = true;
          break;
        }
        if (r != MZ_OK && r != MZ_BUF_ERROR) throw Error(e_.name + ": its deflated data is broken");
        const bool some = reinterpret_cast<char*>(z_.next_out) != out;
        if (z_.avail_in == 0) {
          if (some) break;  // some out, and more input to fetch: hand back what there is
          const std::size_t m = in_->read(buf_.data(), buf_.size());
          if (m == 0) throw Error(e_.name + ": its deflated data ends early");
          z_.next_in = reinterpret_cast<const unsigned char*>(buf_.data());
          z_.avail_in = static_cast<unsigned>(m);
        } else if (r == MZ_BUF_ERROR) {
          throw Error(e_.name + ": its deflated data is broken");  // input and room, yet no way on
        }
      }
      got = static_cast<std::size_t>(reinterpret_cast<char*>(z_.next_out) - out);
    }
    crc_ = mz_crc32(crc_, reinterpret_cast<const unsigned char*>(out), got);
    total_ += got;
    // a zip bomb stops here: never more bytes than the central directory says the entry holds
    if (total_ > e_.size) throw Error(e_.name + ": its bytes run past the size the zip gives");
    if (got == 0 && n > 0 && !checked_) {
      checked_ = true;
      if (crc_ != e_.crc || total_ != e_.size) throw Error(e_.name + ": its bytes don't match the zip's CRC or size");
    }
    return got;
  }

 private:
  std::unique_ptr<Stream> in_;
  ZipEntry e_;
  bool inflate_, ended_ = false, checked_ = false;
  mz_stream z_{};
  std::vector<char> buf_;
  mz_ulong crc_ = MZ_CRC32_INIT;
  std::uint64_t total_ = 0;
};

// An entry's local header. `big`: its sizes are in a Zip64 field, which begins 4 bytes after the name.
std::string local_header(const std::string& name, std::uint16_t method, bool big, std::uint64_t crc,
                         std::uint64_t compressed, std::uint64_t size) {
  std::string h;
  put32(h, kLocal);
  put16(h, big ? 45 : 20);
  put16(h, 0x800);  // a UTF-8 name
  put16(h, method);
  put16(h, 0);
  put16(h, kDate);
  put32(h, crc);
  put32(h, big ? kMax32 : compressed);
  put32(h, big ? kMax32 : size);
  put16(h, name.size());
  put16(h, big ? 20 : 0);
  h += name;
  if (big) {
    put16(h, 1);
    put16(h, 16);
    put64(h, size);
    put64(h, compressed);
  }
  return h;
}

// An entry's record, added to the central directory. `big`: as its local header.
void central_record(std::string& central, const std::string& name, std::uint16_t method, bool big, std::uint64_t crc,
                    std::uint64_t compressed, std::uint64_t size, std::uint64_t offset) {
  std::string extra;
  const bool z64 = size >= kMax32 || compressed >= kMax32 || offset >= kMax32;
  if (z64) {
    put16(extra, 1);
    put16(extra, 24);
    put64(extra, size);
    put64(extra, compressed);
    put64(extra, offset);
  }
  put32(central, kCentral);
  put16(central, 0x0300 | (z64 || big ? 45 : 20));  // made on Unix
  put16(central, z64 || big ? 45 : 20);
  put16(central, 0x800);
  put16(central, method);
  put16(central, 0);
  put16(central, kDate);
  put32(central, crc);
  put32(central, z64 ? kMax32 : compressed);
  put32(central, z64 ? kMax32 : size);
  put16(central, name.size());
  put16(central, extra.size());
  put16(central, 0);
  put16(central, 0);
  put16(central, 0);
  put32(central, std::uint32_t{0644} << 16);
  put32(central, z64 ? kMax32 : offset);
  central += name;
  central += extra;
}

// Another zip's entry, put in as it is: its compressed bytes, CRC and sizes, a block at a time. Nothing is inflated, so
// the CRC is not looked at and damage stays for a reader to find. Its local header must say what its directory does.
void copy_entry(std::fstream& out, std::string& central, const Copied& from, std::vector<char>& buf) {
  const ZipEntry& e = from.entry;
  const auto refused = [&](const std::string& why) { return Refused("not-container", e.name + ": " + why, e.name); };
  std::ifstream in = from.zip.read();
  const std::string local = read_at(in, e.offset, 30);
  if (local.size() < 30 || u32(bytes(local)) != kLocal) throw refused("no local header where the zip says");
  const std::size_t name = u16(bytes(local) + 26), more = u16(bytes(local) + 28);
  if ((u16(bytes(local) + 6) & 1) || u16(bytes(local) + 8) != e.method || read_at(in, e.offset + 30, name) != e.name)
    throw refused("its local header doesn't say what the zip's directory does");
  if (e.method == 0 && e.compressed != e.size) throw refused("it is stored, yet its two sizes differ");
  const bool big = e.size >= kMax32 || e.compressed >= kMax32;
  const std::uint64_t offset = static_cast<std::uint64_t>(out.tellp());
  const std::string header = local_header(e.name, e.method, big, e.crc, e.compressed, e.size);
  out.write(header.data(), static_cast<std::streamsize>(header.size()));
  in.clear();
  in.seekg(static_cast<std::streamoff>(e.offset + 30 + name + more));
  for (std::uint64_t left = e.compressed; left > 0;) {
    in.read(buf.data(), static_cast<std::streamsize>(std::min<std::uint64_t>(left, buf.size())));
    const auto got = static_cast<std::size_t>(in.gcount());
    if (got == 0) throw refused("its bytes end early");
    out.write(buf.data(), static_cast<std::streamsize>(got));
    left -= got;
  }
  central_record(central, e.name, e.method, big, e.crc, e.compressed, e.size, offset);
}

}  // namespace

std::unique_ptr<Stream> open_file(const Beneath& file, std::uint64_t offset, std::optional<std::uint64_t> length) {
  return std::make_unique<FileStream>(file, offset, length);
}

std::unique_ptr<Stream> open_file(const fs::path& file, std::uint64_t offset, std::optional<std::uint64_t> length) {
  return open_file(Beneath::to_read(file), offset, length);
}

std::vector<ZipEntry> read_zip_directory(const Beneath& zip) {
  std::ifstream f = zip.read();
  f.seekg(0, std::ios::end);
  const auto size = static_cast<std::uint64_t>(f.tellg());
  const std::uint64_t tail_at = size > 65557 ? size - 65557 : 0;
  const std::string tail = read_at(f, tail_at, static_cast<std::size_t>(size - tail_at));
  const auto not_zip = [&](const std::string& why) {
    return Refused("not-container", zip.at().string() + ": not a zip: " + why);
  };
  std::optional<std::size_t> end;
  for (std::size_t i = tail.size() >= 22 ? tail.size() - 22 + 1 : 0; i-- > 0;)
    if (u32(bytes(tail) + i) == kEnd) {
      end = i;
      break;
    }
  if (!end) throw not_zip("no end of central directory");
  const unsigned char* e = bytes(tail) + *end;
  std::uint64_t count = u16(e + 10), cd_size = u32(e + 12), cd_offset = u32(e + 16);
  if (*end >= 20 && u32(e - 20) == kLocator64) {
    const std::uint64_t at = u64(e - 20 + 8);
    const std::string rec = read_at(f, at, 56);
    if (rec.size() < 56 || u32(bytes(rec)) != kEnd64) throw not_zip("a broken Zip64 end record");
    count = u64(bytes(rec) + 32);
    cd_size = u64(bytes(rec) + 40);
    cd_offset = u64(bytes(rec) + 48);
  }
  // never cd_offset + cd_size: a Zip64 record's two can wrap past 2^64 to a sum under the size (pb#614)
  if (cd_size > size || cd_offset > size - cd_size) throw not_zip("its central directory is past its end");
  const std::string cd = read_at(f, cd_offset, static_cast<std::size_t>(cd_size));
  std::vector<ZipEntry> out;
  std::size_t p = 0;
  for (std::uint64_t i = 0; i < count; ++i) {
    if (p + 46 > cd.size() || u32(bytes(cd) + p) != kCentral) throw not_zip("a broken central directory");
    const unsigned char* c = bytes(cd) + p;
    ZipEntry z;
    z.made_by = u16(c + 4);
    z.flags = u16(c + 8);
    z.method = u16(c + 10);
    z.dos_time = u16(c + 12);
    z.dos_date = u16(c + 14);
    z.crc = u32(c + 16);
    z.compressed = u32(c + 20);
    z.size = u32(c + 24);
    const std::size_t nlen = u16(c + 28), xlen = u16(c + 30), clen = u16(c + 32);
    z.external_attr = u32(c + 38);
    z.offset = u32(c + 42);
    if (p + 46 + nlen + xlen + clen > cd.size()) throw not_zip("a broken central directory");
    z.name = cd.substr(p + 46, nlen);
    // Zip64's extra field: the 64-bit values of the classic fields at their maximum, in this order. A field that says
    // it runs past the extra field's end is a broken directory (pb#618; Python's zipfile refuses it too), never read
    // past; fewer than 4 bytes left over (zipalign's padding) are no field and are passed over.
    const std::size_t xend = p + 46 + nlen + xlen;
    for (std::size_t x = p + 46 + nlen; x + 4 <= xend;) {
      const std::uint16_t id = u16(bytes(cd) + x), len = u16(bytes(cd) + x + 2);
      if (x + 4 + len > xend) throw not_zip("a broken central directory");
      if (id == 0x0001) {
        std::size_t q = x + 4;
        const std::size_t qend = x + 4 + len;
        auto take = [&](std::uint64_t& v) {
          if (v == kMax32 && q + 8 <= qend) v = u64(bytes(cd) + q), q += 8;
        };
        take(z.size);
        take(z.compressed);
        take(z.offset);
      }
      x += 4 + len;
    }
    out.push_back(std::move(z));
    p += 46 + nlen + xlen + clen;
  }
  return out;
}

std::unique_ptr<Stream> open_zip_entry(const Beneath& zip, const ZipEntry& e) {
  std::ifstream f = zip.read();
  const std::string local = read_at(f, e.offset, 30);
  if (local.size() < 30 || u32(bytes(local)) != kLocal) throw Error(e.name + ": no local header where the zip says");
  const std::uint64_t data = e.offset + 30 + u16(bytes(local) + 26) + u16(bytes(local) + 28);
  return std::make_unique<EntryStream>(open_file(zip, data, e.compressed), e);
}

// ---- writing ----

void zip_folder(const fs::path& folder, const fs::path& target, const std::map<std::string, std::string>& types) {
  zip_folder(Beneath::to_read(folder), Beneath::to_write(target), types);
}

void zip_folder(const Beneath& folder, const Beneath& target, const std::map<std::string, std::string>& types,
                const std::map<std::string, std::shared_ptr<const Copied>>& copied) {
  std::vector<std::string> names = folder.files();
  for (const auto& [name, from] : copied) names.push_back(name);
  std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
    if ((a == kManifest) != (b == kManifest)) return a == kManifest;
    return a < b;
  });
  std::fstream out = target.remake();
  std::string central;
  std::uint64_t count = 0;
  std::vector<char> in_buf(std::size_t{1} << 16), out_buf(std::size_t{1} << 16);
  for (const auto& name : names) {
    ++count;
    if (const auto as = copied.find(name); as != copied.end()) {
      copy_entry(out, central, *as->second, in_buf);
      continue;
    }
    const Beneath src = folder.in(name);
    const std::uint64_t size = src.bytes();
    const auto t = types.find(name);
    const bool stored = name == kManifest || (t != types.end() && !is_text(t->second));
    const std::uint16_t method = stored ? 0 : 8;
    const bool big = size + size / 16 + 1024 >= kMax32;  // a deflate a little longer than its input still fits
    const std::uint64_t offset = static_cast<std::uint64_t>(out.tellp());
    const std::string local = local_header(name, method, big, 0, 0, 0);  // the CRC and sizes are written once known
    out.write(local.data(), static_cast<std::streamsize>(local.size()));

    std::ifstream in = src.read();
    mz_ulong crc = MZ_CRC32_INIT;
    std::uint64_t compressed = 0;
    if (stored) {
      while (in) {
        in.read(in_buf.data(), static_cast<std::streamsize>(in_buf.size()));
        const auto n = static_cast<std::size_t>(in.gcount());
        if (n == 0) break;
        crc = mz_crc32(crc, reinterpret_cast<const unsigned char*>(in_buf.data()), n);
        out.write(in_buf.data(), static_cast<std::streamsize>(n));
        compressed += n;
      }
    } else {
      mz_stream z{};
      // a large table at level 1: 5 to 6 times as fast as the default, for a file 8 to 10 % larger (#1154)
      const int level = size >= kQuickTable && name.ends_with(".csv") ? MZ_BEST_SPEED : MZ_DEFAULT_LEVEL;
      if (mz_deflateInit2(&z, level, MZ_DEFLATED, -MZ_DEFAULT_WINDOW_BITS, 9, MZ_DEFAULT_STRATEGY) != MZ_OK)
        throw Error("cannot deflate " + name);
      bool done = false;
      while (!done) {
        in.read(in_buf.data(), static_cast<std::streamsize>(in_buf.size()));
        const auto n = static_cast<std::size_t>(in.gcount());
        crc = mz_crc32(crc, reinterpret_cast<const unsigned char*>(in_buf.data()), n);
        z.next_in = reinterpret_cast<const unsigned char*>(in_buf.data());
        z.avail_in = static_cast<unsigned>(n);
        const int flush = n == 0 ? MZ_FINISH : MZ_NO_FLUSH;
        do {
          z.next_out = reinterpret_cast<unsigned char*>(out_buf.data());
          z.avail_out = static_cast<unsigned>(out_buf.size());
          const int r = mz_deflate(&z, flush);
          if (r == MZ_STREAM_END) done = true;
          else if (r != MZ_OK && r != MZ_BUF_ERROR) {
            mz_deflateEnd(&z);
            throw Error("cannot deflate " + name);
          }
          const std::size_t made = out_buf.size() - z.avail_out;
          out.write(out_buf.data(), static_cast<std::streamsize>(made));
          compressed += made;
        } while (z.avail_out == 0 || (flush == MZ_FINISH && !done));
      }
      mz_deflateEnd(&z);
    }
    const auto end = out.tellp();
    std::string patch;
    put32(patch, crc);
    out.seekp(static_cast<std::streamoff>(offset + 14));
    out.write(patch.data(), 4);
    patch.clear();
    if (big) {
      put64(patch, size);
      put64(patch, compressed);
      out.seekp(static_cast<std::streamoff>(offset + 30 + name.size() + 4));
    } else {
      put32(patch, compressed);
      put32(patch, size);
      out.seekp(static_cast<std::streamoff>(offset + 18));
    }
    out.write(patch.data(), static_cast<std::streamsize>(patch.size()));
    out.seekp(end);

    central_record(central, name, method, big, crc, compressed, size, offset);
  }
  const std::uint64_t cd_offset = static_cast<std::uint64_t>(out.tellp());
  out.write(central.data(), static_cast<std::streamsize>(central.size()));
  std::string end;
  const bool z64 = count >= 0xFFFF || cd_offset >= kMax32 || central.size() >= kMax32;
  if (z64) {
    const std::uint64_t at = static_cast<std::uint64_t>(out.tellp());
    put32(end, kEnd64);
    put64(end, 44);
    put16(end, 0x0300 | 45);
    put16(end, 45);
    put32(end, 0);
    put32(end, 0);
    put64(end, count);
    put64(end, count);
    put64(end, central.size());
    put64(end, cd_offset);
    put32(end, kLocator64);
    put32(end, 0);
    put64(end, at);
    put32(end, 1);
  }
  put32(end, kEnd);
  put16(end, 0);
  put16(end, 0);
  put16(end, z64 ? 0xFFFF : count);
  put16(end, z64 ? 0xFFFF : count);
  put32(end, z64 ? kMax32 : central.size());
  put32(end, z64 ? kMax32 : cd_offset);
  put16(end, 0);
  out.write(end.data(), static_cast<std::streamsize>(end.size()));
  out.close();
  if (!out) cannot_write(target.at());
}

}  // namespace paperboat::pbr
