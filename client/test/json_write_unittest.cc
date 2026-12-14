// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/json_write.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/overlay_json.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// |json| must read back, strictly, as |value|. Not for a whole double that
// fits an int: it is written as "40" and reads back as an int.
template <typename Container>
void ExpectReadsBack(const std::string& json, const Container& value) {
  const std::optional<base::Value> read =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!read.has_value()) {
    FAIL() << json;
  }
  EXPECT_TRUE(*read == base::Value(value.Clone())) << json;
}

TEST(JsonWriteTest, WritesEmptyContainers) {
  EXPECT_EQ("{}", WriteJson(base::DictValue()));
  EXPECT_EQ("[]", WriteJson(base::ListValue()));
  ExpectReadsBack("{}", base::DictValue());
  ExpectReadsBack("[]", base::ListValue());
}

TEST(JsonWriteTest, WritesNestedValuesCompactlyWithSortedKeys) {
  base::ListValue list;
  list.Append(1);
  list.Append(base::DictValue().Set("b", true).Set("a", base::Value()));
  list.Append(base::ListValue());
  base::DictValue dict;
  dict.Set("type", "state");
  dict.Set("v", 1);
  dict.Set("items", std::move(list));
  dict.Set("ratio", 0.25);

  const std::string json = WriteJson(dict);
  EXPECT_EQ(
      R"({"items":[1,{"a":null,"b":true},[]],"ratio":0.25,"type":"state","v":1})",
      json);
  ExpectReadsBack(json, dict);
}

TEST(JsonWriteTest, WritesAListOnItsOwn) {
  base::ListValue list;
  list.Append("a");
  list.Append(base::DictValue().Set("n", 2));

  const std::string json = WriteJson(list);
  EXPECT_EQ(R"(["a",{"n":2}])", json);
  ExpectReadsBack(json, list);
}

TEST(JsonWriteTest, EscapesStrings) {
  struct Case {
    std::string_view text;
    std::string_view written;
  };
  const Case cases[] = {
      {"say \"hi\"", R"("say \"hi\"")"},
      {"a\\b", R"("a\\b")"},
      {"<b>", R"("\u003Cb>")"},
      {"a/b", R"("a/b")"},
      {"a\nb\tc", R"("a\nb\tc")"},
      {"\x1f", R"("\u001F")"},
      {std::string_view("a\0b", 3), R"("a\u0000b")"},
      {"\xE2\x80\xA8\xE2\x80\xA9", R"("\u2028\u2029")"},
      {"\xF0\x9F\x98\x80", "\"\xF0\x9F\x98\x80\""},
  };
  for (const Case& c : cases) {
    base::DictValue dict;
    dict.Set("s", c.text);
    const std::string json = WriteJson(dict);
    EXPECT_EQ("{\"s\":" + std::string(c.written) + "}", json);
    ExpectReadsBack(json, dict);
  }
}

TEST(JsonWriteTest, WritesAWholeDoubleWithoutAFraction) {
  base::ListValue list;
  list.Append(40.0);
  list.Append(-1.0);
  list.Append(-0.0);
  list.Append(0.5);

  EXPECT_EQ("[40,-1,0,0.5]", WriteJson(list));
}

TEST(JsonWriteTest, GivesNothingForAValueTheWriterRefuses) {
  base::DictValue dict;
  dict.Set("ok", 1);
  dict.Set("blob", base::Value(base::Value::BlobStorage{1, 2}));
  EXPECT_EQ("", WriteJson(dict));

  base::ListValue deep;
  const auto wrap = [&deep] {
    base::ListValue outer;
    outer.Append(std::move(deep));
    deep = std::move(outer);
  };
  for (int containers = 1; containers < 200; ++containers) {
    wrap();
  }
  EXPECT_EQ(std::string(200, '[') + std::string(200, ']'), WriteJson(deep));
  wrap();
  EXPECT_EQ("", WriteJson(deep));
}

TEST(JsonWriteTest, WritesIntegersInPlainDigits) {
  using Int = std::numeric_limits<int32_t>;
  struct Case {
    int64_t n;
    std::string_view written;
    bool stays_int;
  };
  const Case cases[] = {
      {0, "0", true},
      {-1, "-1", true},
      {Int::max(), "2147483647", true},
      {Int::min(), "-2147483648", true},
      {int64_t{Int::max()} + 1, "2147483648", false},
      {int64_t{Int::min()} - 1, "-2147483649", false},
      {1733616000000, "1733616000000", false},  // milliseconds
      {int64_t{1} << 53, "9007199254740992", false},
      {-(int64_t{1} << 53), "-9007199254740992", false},
  };
  for (const Case& c : cases) {
    EXPECT_EQ(c.stays_int, JsonNumber(c.n).is_int()) << c.n;
    base::DictValue dict;
    dict.Set("n", JsonNumber(c.n));
    const std::string json = WriteJson(dict);
    EXPECT_EQ("{\"n\":" + std::string(c.written) + "}", json);
    ExpectReadsBack(json, dict);
  }
}

TEST(JsonWriteTest, WritesUnsignedIntegersInPlainDigits) {
  struct Case {
    uint64_t n;
    std::string_view written;
    bool stays_int;
  };
  const Case cases[] = {
      {0, "0", true},
      {2147483647, "2147483647", true},
      {2147483648, "2147483648", false},
      {std::numeric_limits<uint32_t>::max(), "4294967295", false},
      {uint64_t{1} << 53, "9007199254740992", false},
  };
  for (const Case& c : cases) {
    EXPECT_EQ(c.stays_int, JsonNumber(c.n).is_int()) << c.n;
    base::ListValue list;
    list.Append(JsonNumber(c.n));
    const std::string json = WriteJson(list);
    EXPECT_EQ("[" + std::string(c.written) + "]", json);
    ExpectReadsBack(json, list);
  }
}

// A double holds 53 bits: above 2^53 the nearest one (ties to even) is sent.
TEST(JsonWriteTest, LosesLowDigitsAboveTwoToThe53) {
  base::ListValue list;
  list.Append(JsonNumber((int64_t{1} << 53) + 1));
  list.Append(JsonNumber((int64_t{1} << 53) + 3));
  list.Append(JsonNumber((uint64_t{1} << 53) + 1));

  const std::string json = WriteJson(list);
  EXPECT_EQ("[9007199254740992,9007199254740996,9007199254740992]", json);
  ExpectReadsBack(json, list);
}

// The core's writer gives plain digits for a whole double in [-2^63, 2^63).
TEST(JsonWriteTest, SwitchesToAnExponentAtTwoToThe63) {
  constexpr uint64_t kTwoTo63 = uint64_t{1} << 63;
  base::ListValue list;
  list.Append(JsonNumber(kTwoTo63 - 1024));  // the double next below
  list.Append(JsonNumber(std::numeric_limits<int64_t>::min()));
  list.Append(JsonNumber(kTwoTo63));
  list.Append(JsonNumber(std::numeric_limits<int64_t>::max()));  // rounds up
  list.Append(JsonNumber(std::numeric_limits<uint64_t>::max()));
  list.Append(-9223372036854777856.0);  // the double next below -2^63

  const std::string json = WriteJson(list);
  EXPECT_EQ(
      "[9223372036854774784,-9223372036854775808,9.223372036854776e+18,"
      "9.223372036854776e+18,1.8446744073709552e+19,-9.223372036854778e+18]",
      json);
  ExpectReadsBack(json, list);
}

// Compiling is the test: none of these needs a cast or is ambiguous.
TEST(JsonWriteTest, TakesEveryIntegerTypeInUse) {
  const int a = 1;
  const long b = 2;
  const unsigned c = 3;
  const size_t d = 4;
  const uint32_t e = 5;
  const int64_t f = 6;
  const uint64_t g = 7;
  base::ListValue list;
  list.Append(JsonNumber(a));
  list.Append(JsonNumber(b));
  list.Append(JsonNumber(c));
  list.Append(JsonNumber(d));
  list.Append(JsonNumber(e));
  list.Append(JsonNumber(f));
  list.Append(JsonNumber(g));

  EXPECT_EQ("[1,2,3,4,5,6,7]", WriteJson(list));
}

// The second size at which the core's writer takes an exponent: a double with
// a fraction, from 1e12 on or below 0.000001. No coordinate or ratio the
// client sends is near either.
TEST(JsonWriteTest, WritesAFarOutFractionWithAnExponent) {
  base::ListValue list;
  list.Append(999999999999.5);
  list.Append(1000000000000.5);
  list.Append(0.000001);
  list.Append(0.0000001);

  const std::string json = WriteJson(list);
  EXPECT_EQ("[999999999999.5,1.0000000000005e+12,0.000001,1e-7]", json);
  ExpectReadsBack(json, list);
}

// The number WriteJson writes for JsonFixed3(d).
std::string Fixed3Text(double d) {
  base::ListValue list;
  list.Append(JsonFixed3(d));
  const std::string json = WriteJson(list);
  return json.size() < 2 ? json : json.substr(1, json.size() - 2);
}

// Whether the overlay's cursor message writes |text| for an x of |d|.
bool OverlayWrites(double d, const std::string& text) {
  return MakeOverlayAgentCursor(d, 7).find("\"x\":" + text + ",") !=
         std::string::npos;
}

TEST(JsonWriteTest, RoundsToThreeDecimalsAsTheOverlayDoes) {
  struct Case {
    double d;
    std::string_view written;
  };
  const Case cases[] = {
      {40, "40"},
      {120.5, "120.5"},
      {0.5, "0.5"},
      {1.0 / 3, "0.333"},
      {2.0 / 3, "0.667"},
      {-2.0 / 3, "-0.667"},
      {-0.0, "0"},
      {-0.0004, "0"},
      {0.001, "0.001"},
      {1234.5678, "1234.568"},
      // Halfway as typed, not as stored: d * 1000 would round these up.
      {1.0005, "1"},
      {0.1235, "0.123"},
      {-4.9985, "-4.998"},
  };
  for (const Case& c : cases) {
    EXPECT_EQ(c.written, Fixed3Text(c.d)) << c.d;
    EXPECT_TRUE(OverlayWrites(c.d, std::string(c.written))) << c.d;
  }
}

// Halfway cases, where rounding d * 1000 would differ from rounding the
// exact binary value as "%.3f" does.
TEST(JsonWriteTest, RoundsHalfwayCasesAsTheOverlayDoes) {
  for (int i = -5000; i <= 5000; ++i) {
    const double d = (i * 10 + 5) / 10000.0;
    const std::string text = Fixed3Text(d);
    ASSERT_TRUE(OverlayWrites(d, text)) << d << " gave " << text;
  }
}

// The overlay's own formatting writes "nan" and "inf", which is not JSON.
TEST(JsonWriteTest, WritesZeroForAValueThatIsNotFinite) {
  using Double = std::numeric_limits<double>;
  EXPECT_EQ("0", Fixed3Text(Double::quiet_NaN()));
  EXPECT_EQ("0", Fixed3Text(-Double::quiet_NaN()));
  EXPECT_EQ("0", Fixed3Text(Double::infinity()));
  EXPECT_EQ("0", Fixed3Text(-Double::infinity()));
}

// Far beyond any coordinate: the whole value is kept, not a cut-off text.
TEST(JsonWriteTest, KeepsAHugeValueWhole) {
  const double huge = std::numeric_limits<double>::max();
  EXPECT_EQ(huge, JsonFixed3(huge).GetIfDouble());
  EXPECT_EQ(-huge, JsonFixed3(-huge).GetIfDouble());
}

// One string's JSON text, for a place that is no message: a script's literal.
TEST(JsonWriteTest, QuotesOneStringAsTheWriterDoes) {
  struct Case {
    std::string_view text;
    std::string_view quoted;
  };
  const Case cases[] = {
      {"", R"("")"},
      {"say \"hi\"", R"("say \"hi\"")"},
      {"a\\b", R"("a\\b")"},
      {"a&b", R"("a&b")"},
      // No "</script>" can end an inline script early.
      {"</script>", R"("\u003C/script>")"},
      {"a\nb\x01", R"("a\nb\u0001")"},
      // Line terminators of JavaScript before ES2019.
      {"\xE2\x80\xA8\xE2\x80\xA9", R"("\u2028\u2029")"},
      {"\xF0\x9F\x98\x80", "\"\xF0\x9F\x98\x80\""},
      {std::string_view("a\0b", 3), R"("a\u0000b")"},
      // One U+FFFD for the maximal invalid subpart.
      {"a\xE2\x82z", "\"a\xEF\xBF\xBDz\""},
  };
  for (const Case& c : cases) {
    EXPECT_EQ(c.quoted, JsonQuoted(c.text));
  }
}

}  // namespace
}  // namespace phi_client
