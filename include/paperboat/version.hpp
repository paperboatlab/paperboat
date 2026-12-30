#pragma once

#include <string>
#include <string_view>

namespace paperboat {

// The one version rule (pb#253): whether `version` is in `range`. The same rule as @paperboat/client's fits() and
// Simplicial's .pss toolkit check (simplicial#237); tests/data/fits.json holds the cases both pass.
//   ^1.2.3    1.2.3 or newer with the same major (0.x is not locked to its minor, unlike npm)
//   >=, <=, <  against that version;  1.2.3 or =1.2.3  exactly;  *  any
//   parts separated by spaces or commas must all fit:  >=1.0.0 <2.0.0
// The grammar is in src/lib/version.cpp. A version to test is read by its first three numbers (v1.2.3, 0.1.0-beta.19);
// no range, or a version that isn't one (dev, a checkout), fits; a range it can't read fits nothing.
bool fits(std::string_view version, std::string_view range);

// Whether `version` is past `range`: it doesn't fit, yet is no older than any version the range takes (10.1.0 for
// "10.0.0", 1.0.0 for "^0.2.0", 2.0.0 for ">=1.0.0 <2.0.0"). Such a version is newer than what is wanted: never an
// install that goes back (paperboat#259). A version that isn't one, or a range it can't read, is never past.
bool past(std::string_view version, std::string_view range);

// What a version past `range` means (paperboat#259): `base`, the version it was made with (the range's lowest lower
// bound, "10.0.0"; "" when it has none), and `breaks`, a newer major than it, or before 1.0 a newer minor (SemVer lets
// a 0.x minor break). The CLI and the kit word a newer row by it: "a newer major version: it may not open as made", else
// "newer than the 10.0.0 it was made with".
struct Past {
  std::string base;
  bool breaks = false;
};
Past past_of(std::string_view version, std::string_view range);

// The version that `version` has to reach for `range`, when it is older than the range wants: its highest lower bound
// ("0.21.0" for ">=0.21.0"). "" when `version` fits, when a newer one wouldn't, and for a range it can't read.
std::string needed(std::string_view version, std::string_view range);

// Whether fits() can read `range` (the empty range is any version).
bool valid_range(std::string_view range);

// Whether `version` is a whole version, strictly, with nothing around it: "v"? and three numbers of up to nine digits,
// then an optional -suffix or +suffix of [0-9A-Za-z.-] (1.2.3, v1.2.3, 0.1.0-beta.19). A package's own version and a
// pinned registry version must be one.
bool valid_version(std::string_view version);

}  // namespace paperboat
