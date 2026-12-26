// The canonical TOML form of an asset file (docs/editor.md "Canonical form"): what the editor
// writes. No comment or format preservation; key order carries no meaning, so keys are sorted
// (`kind` first at the top level); arrays (rows, `include`, `remove`, vectors) keep their order.
// Parsing the output gives the same Value (kinds included: an int stays an int, a float a float).
#pragma once

#include <string>

#include "assets/value.hpp"

namespace mc2vr::assets {

// `root` (a table) as canonical TOML text, ending in a newline. ValueError on a value TOML can't
// hold (None).
std::string write_toml(const Value &root);

// A value as its inline TOML text (`[0.13, -0.02, 0.12]`, `{ a = 1 }`): what follows `key = `.
std::string toml_inline(const Value &v);
// A value for messages and dumps: its inline TOML text, `(none)` for no value.
std::string value_text(const Value &v);
// A float as its canonical TOML text: shortest round-trip digits, always a float ("1.0",
// "-0.0", "1e-05", "inf", "nan").
std::string toml_float(double x);
// A key as written: bare if it can be, else a quoted string.
std::string toml_key(const std::string &k);
// A string value: a literal string ('…') if it holds a backslash and can be one, else a basic one.
std::string toml_string(const std::string &s);

// The value with every table's keys sorted (the order load_toml gives): a canonical Value for
// comparison.
Value sorted(const Value &v);
// Strict equality: as Value::operator== but an int never equals a float (the writer must keep
// kinds) and tables compare in their stored order.
bool identical(const Value &a, const Value &b);

}  // namespace mc2vr::assets
