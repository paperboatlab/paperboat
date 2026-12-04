#pragma once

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

// Whether fits() can read `range` (the empty range is any version).
bool valid_range(std::string_view range);

// Whether `version` is a whole version, strictly, with nothing around it: "v"? and three numbers of up to nine digits,
// then an optional -suffix or +suffix of [0-9A-Za-z.-] (1.2.3, v1.2.3, 0.1.0-beta.19). A package's own version and a
// pinned registry version must be one.
bool valid_version(std::string_view version);

}  // namespace paperboat
