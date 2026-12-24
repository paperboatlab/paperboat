#pragma once
// Small text helpers of the CLI's, here so its tests reach them.
#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>

namespace paperboat::text {

// The end of a command's output for an error message: its last 1500 characters or so, from the start of a line (a
// tail that began mid-line read as "compiler ABI info…", QA N2). The whole output when it is short, or when its last
// 1500 characters hold no line break.
inline std::string tail_of(const std::string& out) {
  constexpr std::size_t kTail = 1500;
  if (out.size() <= kTail) return out;
  const std::size_t from = out.size() - kTail;
  if (from > 0 && out[from - 1] == '\n') return out.substr(from);
  const std::size_t line = out.find('\n', from);
  return line == std::string::npos || line + 1 == out.size() ? out.substr(from) : out.substr(line + 1);
}

// tail_of, with the output's first `ERROR:` line in front when the tail cut it off: Julia's error line is above its
// stack frames, and only the frames were kept (QA of 0.6.0, NB7).
inline std::string tail_with_error(const std::string& out) {
  const std::string tail = tail_of(out);
  const std::size_t cut = out.size() - tail.size();
  for (std::size_t at = 0; at < cut;) {
    const std::size_t end = out.find('\n', at);
    if (out.compare(at, 6, "ERROR:") == 0) return out.substr(at, end == std::string::npos ? std::string::npos : end - at) + "\n…\n" + tail;
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return tail;
}

// The columns a text takes on a terminal: its characters, not its bytes (an arrow or a mark is one column, not three:
// the VERSION column of an update, QA of 0.6.0, N1a).
inline std::size_t columns(std::string_view s) {
  std::size_t n = 0;
  for (const char c : s) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
  return n;
}

// "1 package", "2 packages"
inline std::string count_of(std::size_t n, const std::string& one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// Why git couldn't fetch a repository, in plain words, from what it said (#687: "fatal: …" reached the Launcher's toast).
// A host that asks for a name says so of a private repository and of one that isn't there (GitHub), and so do these words.
inline std::string fetch_words(std::string git) {
  for (auto& c : git) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const auto has = [&](std::initializer_list<const char*> words) {
    return std::any_of(words.begin(), words.end(), [&](const char* w) { return git.find(w) != std::string::npos; });
  };
  if (has({"could not resolve", "couldn't connect", "could not connect", "failed to connect", "connection refused", "unreachable", "timed out", "connection reset", "no answer in", "operation too slow"}))
    return "its host doesn't answer";
  if (has({"not finished in"})) return "it comes too slowly";
  if (has({"could not read username", "authentication failed", "permission denied", "error: 40", "not found", "does not exist", "does not appear to be a git repository"}))
    return "there is no repository there, or it is private";
  return "git could not read it";
}

// A tool's error output (tar's, gzip's) inside a message of one line (QA N13): its lines trimmed and joined with "; ",
// the blank ones dropped. "tar: \ngzip: stdin: unexpected end of file\ntar: Child returned status 1\n" is
// "gzip: stdin: unexpected end of file; tar: Child returned status 1" (a line that is only "tar:" says nothing).
inline std::string one_line(std::string_view out) {
  std::string joined;
  while (!out.empty()) {
    const std::size_t end = out.find('\n');
    std::string_view line = out.substr(0, end);
    out = end == std::string_view::npos ? std::string_view() : out.substr(end + 1);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) line.remove_prefix(1);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.remove_suffix(1);
    if (line.empty() || (line.back() == ':' && line.find(' ') == std::string_view::npos)) continue;
    if (!joined.empty()) joined += "; ";
    joined += line;
  }
  return joined;
}

}  // namespace paperboat::text
