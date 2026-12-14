// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The base:: functions the client may call that the core's headers declare
// (phi-client-core/core/client/compat/base/) and its Linux port (port/base/)
// does not define. Their behaviour is that of the Windows client's
// client/compat/base.cc. Should the core's port define one of them later, the
// two definitions fail the link: remove the one here.

#include <array>
#include <charconv>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>

#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"

namespace base {

namespace {

template <typename T>
std::string IntegerToString(T value) {
  std::array<char, 32> buffer;
  // to_chars takes a pointer range; this one is the whole array.
  const auto result =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  return std::string(buffer.data(), result.ptr);
}

// The value of |c| as a digit of |radix| (10 or 16), or -1.
int DigitValue(char c, int radix) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (radix == 16 && c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (radix == 16 && c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

// base's rules: *output always gets what was read so far; leading space, any
// other character that is no digit, or overflow (which stores the limit) give
// false.
template <typename T>
bool ParseInteger(std::string_view input, int radix, T* output) {
  constexpr std::string_view kSpace = " \t\n\v\f\r";
  constexpr T kMin = std::numeric_limits<T>::min();
  constexpr T kMax = std::numeric_limits<T>::max();
  *output = 0;
  bool valid = true;
  while (!input.empty() && kSpace.find(input.front()) != kSpace.npos) {
    valid = false;
    input.remove_prefix(1);
  }
  bool negative = false;
  if (!input.empty() && input.front() == '-') {
    if (!std::is_signed_v<T>) {
      return false;
    }
    negative = true;
    input.remove_prefix(1);
  } else if (!input.empty() && input.front() == '+') {
    input.remove_prefix(1);
  }
  // "0x" is a prefix only when something follows it.
  if (radix == 16 && input.size() > 2 &&
      (input.starts_with("0x") || input.starts_with("0X"))) {
    input.remove_prefix(2);
  }
  if (input.empty()) {
    return false;
  }
  const T base_value = static_cast<T>(radix);
  T value = 0;
  for (const char c : input) {
    const int digit = DigitValue(c, radix);
    if (digit < 0) {
      *output = value;
      return false;
    }
    const T step = static_cast<T>(digit);
    // A negative number is built downwards, so that the minimum is reached.
    if (negative ? value < (kMin + step) / base_value
                 : value > (kMax - step) / base_value) {
      *output = negative ? kMin : kMax;
      return false;
    }
    value = negative ? value * base_value - step : value * base_value + step;
  }
  *output = value;
  return valid;
}

}  // namespace

std::string NumberToString(unsigned value) {
  return IntegerToString(value);
}
std::string NumberToString(unsigned long value) {
  return IntegerToString(value);
}
std::string NumberToString(long long value) {
  return IntegerToString(value);
}
std::string NumberToString(unsigned long long value) {
  return IntegerToString(value);
}

std::string HexEncodeLower(base::span<const uint8_t> bytes) {
  static constexpr std::string_view kHex = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (const uint8_t byte : bytes) {
    out.push_back(kHex[byte >> 4]);
    out.push_back(kHex[byte & 0xF]);
  }
  return out;
}

bool StringToInt(std::string_view input, int* output) {
  return ParseInteger(input, 10, output);
}

bool StringToInt64(std::string_view input, int64_t* output) {
  return ParseInteger(input, 10, output);
}

bool HexStringToUInt(std::string_view input, uint32_t* output) {
  return ParseInteger(input, 16, output);
}

}  // namespace base
