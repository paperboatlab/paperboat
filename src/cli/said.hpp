// The CLI's words (paperboat-ui docs/export.md): a message of its catalogue, src/cli/messages.toml (embedded, as
// commands.toml is), its {values} filled in. A refusal says it with its id: `--json` prints the id as `msg` beside
// `error`, and the Launcher's toast of it has Learn more on the message's page in the docs (app "paperboat").
// paperboatd says its own the same way (said::error), its id as `msg` in the control protocol's error, which the CLI
// passes on. `npm run docs:export -w @paperboat/launcher` writes the catalogue to docs/export/paperboat/messages.json.
#pragma once

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <toml++/toml.hpp>

extern const char* const kMessagesToml;

namespace said {

using Values = std::initializer_list<std::pair<std::string_view, std::string>>;

/** The catalogue, read once. */
inline const toml::table& catalogue() {
  static const toml::table t = toml::parse(std::string_view(kMessagesToml));
  return t;
}

/** A message's words, its {values} filled in; a value not given stays `{name}`, so a miss shows. An id the catalogue
 *  lacks is a bug (the tests read every one the code says). */
inline std::string words(std::string_view id, Values values = {}) {
  if (const auto* list = catalogue()["message"].as_array())
    for (const auto& n : *list) {
      const auto* m = n.as_table();
      if (!m || (*m)["id"].value_or(std::string_view()) != id) continue;
      const std::string_view t = (*m)["title"].value_or(std::string_view());
      std::string out;
      for (std::size_t i = 0; i < t.size();) {
        const auto open = t.find('{', i), close = open == std::string_view::npos ? open : t.find('}', open);
        if (close == std::string_view::npos) {
          out.append(t.substr(i));
          break;
        }
        out.append(t.substr(i, open - i));
        const auto key = t.substr(open + 1, close - open - 1);
        // a hole is {word}, as the kit's: any other brace is the words' own (`{ path = "packages/{name}" }`)
        if (key.empty() || !std::ranges::all_of(key, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; })) {
          out += '{';
          i = open + 1;
          continue;
        }
        bool filled = false;
        for (const auto& [k, v] : values)
          if (k == key) {
            out += v;
            filled = true;
            break;
          }
        if (!filled) out.append(t.substr(open, close - open + 1));
        i = close + 1;
      }
      return out;
    }
  throw std::logic_error("no message " + std::string(id) + " in src/cli/messages.toml");
}

/** A message as an exception, for code without a Failure of its own (paperboatd): what() is its words, id its id. */
struct Said : std::runtime_error {
  std::string id;
  Said(std::string id_, const std::string& words) : std::runtime_error(words), id(std::move(id_)) {}
};

/** The message as an exception: `throw said::error("paperboat.msg.unknown-op", {{"op", op}})`. */
inline Said error(std::string_view id, Values values = {}) { return Said(std::string(id), words(id, values)); }

}  // namespace said
