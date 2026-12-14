// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The base:: functions the core's headers declare and its Linux port does not
// define (client/base_port.cc). The expected values are what the Windows
// client's client/compat/base.cc gives; the line numbers are of that file.

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "gtest/gtest.h"

namespace {

// base::NumberToString gives std::to_string's text for the integer types the
// client writes: at 0, at each type's limits and below zero.
template <typename T>
void ExpectTheSameTextAsStd() {
  for (const T value :
       {T{0}, std::numeric_limits<T>::min(), std::numeric_limits<T>::max()}) {
    EXPECT_EQ(std::to_string(value), base::NumberToString(value));
  }
}

TEST(BasePortTest, WritesTheSameTextAsStdToString) {
  ExpectTheSameTextAsStd<int>();
  ExpectTheSameTextAsStd<unsigned>();
  ExpectTheSameTextAsStd<long>();
  ExpectTheSameTextAsStd<unsigned long>();
  EXPECT_EQ(std::to_string(-1), base::NumberToString(-1));
  EXPECT_EQ(std::to_string(-1L), base::NumberToString(-1L));
}

// :114-118: std::to_chars' decimal text.
TEST(BasePortTest, WritesUnsignedAndLongLongNumbers) {
  using Unsigned = std::numeric_limits<unsigned>;
  using UnsignedLong = std::numeric_limits<unsigned long>;
  using LongLong = std::numeric_limits<long long>;
  using UnsignedLongLong = std::numeric_limits<unsigned long long>;

  EXPECT_EQ("0", base::NumberToString(0U));  // :201
  EXPECT_EQ("4294967295", base::NumberToString(Unsigned::max()));
  EXPECT_EQ("0", base::NumberToString(0UL));  // :203
  EXPECT_EQ("18446744073709551615", base::NumberToString(UnsignedLong::max()));
  EXPECT_EQ("0", base::NumberToString(0LL));  // :204
  EXPECT_EQ("9223372036854775807", base::NumberToString(LongLong::max()));
  EXPECT_EQ("-9223372036854775808", base::NumberToString(LongLong::min()));
  EXPECT_EQ("0", base::NumberToString(0ULL));  // :205
  EXPECT_EQ("18446744073709551615",
            base::NumberToString(UnsignedLongLong::max()));
}

// :288-297: two lower-case digits per byte, high one first.
TEST(BasePortTest, WritesBytesAsLowerCaseHex) {
  const std::array<uint8_t, 3> bytes = {0x00, 0x0f, 0xff};

  EXPECT_EQ("", base::HexEncodeLower(base::span<const uint8_t>()));
  EXPECT_EQ("000fff", base::HexEncodeLower(bytes));
}

// :272-274 over ParseInteger, :128-188: the value read so far is stored even
// when the answer is false, and overflow stores the limit it passed.
TEST(BasePortTest, ReadsAnInt) {
  struct Case {
    std::string_view input;
    bool ok;
    int value;
  };
  constexpr auto kMin = std::numeric_limits<int>::min();
  constexpr auto kMax = std::numeric_limits<int>::max();
  const auto cases = std::to_array<Case>({
      {"42", true, 42},              // :183-187
      {"-42", true, -42},            // :140-145
      {"+42", true, 42},             // :146-148
      {"2147483647", true, kMax},    // :178-182
      {"-2147483648", true, kMin},   // :178-182
      {"2147483648", false, kMax},   // :180
      {"-2147483649", false, kMin},  // :180
      {"", false, 0},                // :153-155
      {"-", false, 0},               // :153-155
      {"+", false, 0},               // :153-155
      {" 42", false, 42},            // :133-137
      {"\t\n\v\f\r42", false, 42},   // :134
      {"42 ", false, 42},            // :166-168
      {"42abc", false, 42},          // :166-168
      {"abc", false, 0},             // :166-168
      {"0x1f", false, 0},            // :149 (radix 16 only)
  });
  for (const Case& c : cases) {
    int value = 7;
    EXPECT_EQ(c.ok, base::StringToInt(c.input, &value)) << c.input;
    EXPECT_EQ(c.value, value) << c.input;
  }
}

// :278-280 over the same ParseInteger.
TEST(BasePortTest, ReadsAnInt64) {
  struct Case {
    std::string_view input;
    bool ok;
    int64_t value;
  };
  constexpr auto kMin = std::numeric_limits<int64_t>::min();
  constexpr auto kMax = std::numeric_limits<int64_t>::max();
  const auto cases = std::to_array<Case>({
      {"42", true, 42},                       // :183-187
      {"-42", true, -42},                     // :140-145
      {"9223372036854775807", true, kMax},    // :178-182
      {"-9223372036854775808", true, kMin},   // :178-182
      {"9223372036854775808", false, kMax},   // :180
      {"-9223372036854775809", false, kMin},  // :180
      {"", false, 0},                         // :153-155
      {"-", false, 0},                        // :153-155
      {" 42", false, 42},                     // :133-137
      {"42 ", false, 42},                     // :166-168
      {"42abc", false, 42},                   // :166-168
  });
  for (const Case& c : cases) {
    int64_t value = 7;
    EXPECT_EQ(c.ok, base::StringToInt64(c.input, &value)) << c.input;
    EXPECT_EQ(c.value, value) << c.input;
  }
}

// :284-286 over the same ParseInteger with radix 16. The limit is the value,
// not the number of digits.
TEST(BasePortTest, ReadsAHexUInt) {
  struct Case {
    std::string_view input;
    bool ok;
    uint32_t value;
  };
  constexpr auto kMax = std::numeric_limits<uint32_t>::max();
  const auto cases = std::to_array<Case>({
      {"1a2f", true, 0x1a2f},      // :162-163
      {"1A2F", true, 0x1a2f},      // :164-165
      {"ffffffff", true, kMax},    // :178-182
      {"00000000ff", true, 0xff},  // :178-182
      {"0xff", true, 0xff},        // :149-152
      {"0XFF", true, 0xff},        // :149-152
      {"+ff", true, 0xff},         // :146-148
      {"100000000", false, kMax},  // :180
      {"", false, 0},              // :153-155
      {"-1", false, 0},            // :141-143
      {"g", false, 0},             // :166-168
      {"1g", false, 1},            // :166-168
      {"0x", false, 0},            // :149 needs a digit after the prefix
      {" ff", false, 0xff},        // :133-137
      {"ff ", false, 0xff},        // :166-168
  });
  for (const Case& c : cases) {
    uint32_t value = 7;
    EXPECT_EQ(c.ok, base::HexStringToUInt(c.input, &value)) << c.input;
    EXPECT_EQ(c.value, value) << c.input;
  }
}

}  // namespace
