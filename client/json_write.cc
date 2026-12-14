// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/json_write.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_writer.h"
#include "base/values.h"

namespace phi_client {

namespace {

std::string Write(base::ValueView value) {
  std::string json;
  // On failure the writer leaves the text it had reached, which is not JSON.
  if (!base::JSONWriter::WriteWithOptions(
          value, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION,
          &json)) {
    json.clear();
  }
  return json;
}

template <typename T>
base::Value Number(T n) {
  if (std::in_range<int>(n)) {
    return base::Value(static_cast<int>(n));
  }
  return base::Value(static_cast<double>(n));
}

}  // namespace

std::string WriteJson(const base::DictValue& value) {
  return Write(value);
}

std::string WriteJson(const base::ListValue& value) {
  return Write(value);
}

std::string JsonQuoted(std::string_view text) {
  return Write(base::Value(text));
}

base::Value JsonNumber(int64_t n) {
  return Number(n);
}

base::Value JsonNumber(uint64_t n) {
  return Number(n);
}

base::Value JsonFixed3(double d) {
  if (!std::isfinite(d)) {
    return base::Value(0);
  }
  // Rounded in decimal text, so that halfway cases go as "%.3f" takes them
  // (d * 1000 would round some the other way). 320 holds the largest double.
  std::array<char, 320> text;
  const int length = std::snprintf(text.data(), text.size(), "%.3f", d);
  double rounded = 0;
  // from_chars takes a pointer range: the part snprintf wrote.
  std::from_chars(text.data(), text.data() + length, rounded,
                  std::chars_format::general);
  return base::Value(rounded);
}

}  // namespace phi_client
