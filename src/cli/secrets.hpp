#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

// What signs in stays with the command. Before a text is passed on, a link's user, password, query and fragment, a key or
// token known by its form, and the value after a word that names a secret are struck out of it: "…" stands there.
class Secrets {
 public:
  // `typed`: the command's words. The parts of their links are struck out where a text has them on their own, too.
  explicit Secrets(const std::vector<std::string>& typed);
  void strike(std::string& text) const;
  void strike(nlohmann::json& value) const;  // every string it holds

 private:
  std::vector<std::string> parts_;  // longest first
};
