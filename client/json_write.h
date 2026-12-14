// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_JSON_WRITE_H_
#define CLIENT_JSON_WRITE_H_

#include <cstdint>
#include <string>
#include <string_view>

#include "base/values.h"

namespace phi_client {

// The compact JSON text of |value|. A whole double is written without a
// fraction, so a count or a time in milliseconds reads the same whether it
// was stored as an int or, being too large for one, as a double. Keys come
// out sorted. A double with a fraction is written with an exponent from
// 1e12 on, and below 0.000001. Empty when the core's writer refuses the value
// (a binary member, or more than 200 containers inside one another).
//
// Call it from inside phi_client: outside, an unqualified WriteJson(dict)
// finds base::WriteJson, which writes a whole double as "40.0".
std::string WriteJson(const base::DictValue& value);
std::string WriteJson(const base::ListValue& value);

// The JSON text of the one string |text|, quotes included, for a place that
// is no message, such as a string literal inside a script. A message is built
// as a value and written by WriteJson, never from this.
std::string JsonQuoted(std::string_view text);

// |n| as a value: an int where it fits, else a double. Exact up to 2^53;
// beyond that the nearest double is kept and low digits are lost. WriteJson
// gives plain digits below 2^63 and an exponent from there on.
base::Value JsonNumber(int64_t n);
base::Value JsonNumber(uint64_t n);
// Without these an int or unsigned argument is ambiguous between the two.
inline base::Value JsonNumber(int n) {
  return base::Value(n);
}
inline base::Value JsonNumber(unsigned n) {
  return JsonNumber(static_cast<uint64_t>(n));
}

// |d| rounded to three decimals, as the overlay's coordinates are sent; a
// value that is not finite becomes 0.
base::Value JsonFixed3(double d);

}  // namespace phi_client

#endif  // CLIENT_JSON_WRITE_H_
