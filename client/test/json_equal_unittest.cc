// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/test/json_equal.h"

#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

TEST(JsonEqTest, KeyOrderAndWhitespaceDoNotMatter) {
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"state","list":[{"a":1,"b":null}]})",
                     "{\n  \"list\": [ { \"b\": null, \"a\": 1 } ],\n"
                     "\t\"type\": \"state\",\r\n  \"v\": 1\n}\n"));
}

TEST(JsonEqTest, TheEscapeFormOfACharacterDoesNotMatter) {
  // The characters themselves against their escapes (U+2028 as UTF-8).
  EXPECT_TRUE(JsonEq("\"<b> / \\u001f\xe2\x80\xa8\"",
                     R"("\u003Cb\u003e \/ \u001F\u2028")"));
}

TEST(JsonEqTest, ADifferenceIsAFailure) {
  const struct {
    const char* what;
    const char* expected;
    const char* actual;
  } cases[] = {
      {"missing key", R"({"a":1,"b":2})", R"({"a":1})"},
      {"extra key", R"({"a":1})", R"({"a":1,"b":2})"},
      {"int against double", R"({"a":40})", R"({"a":40.0})"},
      {"double against int", "[1.0]", "[1]"},
      {"string", R"({"a":"x"})", R"({"a":"y"})"},
      {"number", R"({"a":1})", R"({"a":2})"},
      {"bool", "true", "false"},
      {"swapped items", "[1,2]", "[2,1]"},
      {"shorter list", "[1,2]", "[1]"},
      {"longer list", "[1]", "[1,2]"},
      {"null against a missing key", R"({"a":null})", "{}"},
      {"string against number", R"("1")", "1"},
      {"object against list", "{}", "[]"},
  };
  for (const auto& c : cases) {
    EXPECT_FALSE(JsonEq(c.expected, c.actual)) << c.what;
  }
}

TEST(JsonEqTest, TextThatIsNotJsonIsAFailureThatSaysWhich) {
  const testing::AssertionResult expected = JsonEq("{\"a\":}", "{}");
  EXPECT_FALSE(expected);
  EXPECT_STREQ("the expected text is not JSON: {\"a\":}",
               expected.failure_message());
  const testing::AssertionResult actual = JsonEq("{}", "[1,]");
  EXPECT_FALSE(actual);
  EXPECT_STREQ("the actual text is not JSON: [1,]", actual.failure_message());
  // Only RFC JSON: no comments, no line break inside a string.
  EXPECT_FALSE(JsonEq("1", "1 // one"));
  EXPECT_FALSE(JsonEq("\"a\\nb\"", "\"a\nb\""));
}

// The core's reader skips a byte order mark; JSON.parse of a page does not.
TEST(JsonEqTest, AByteOrderMarkIsNotJson) {
  EXPECT_FALSE(JsonEq("{}", "\xef\xbb\xbf{}"));
  EXPECT_FALSE(JsonEq("\xef\xbb\xbf{}", "{}"));
}

// Beyond 32 bits the reader has doubles only, so the two spellings meet.
TEST(JsonEqTest, AWholeNumberBeyond32BitsHasNoIntegerType) {
  EXPECT_TRUE(JsonEq("2147483648", "2147483648.0"));
  EXPECT_FALSE(JsonEq("2147483647", "2147483647.0"));
}

TEST(JsonEqTest, TheMessageNamesTheFirstDifferenceAndBothValues) {
  const auto message = [](const char* expected, const char* actual) {
    return std::string(JsonEq(expected, actual).failure_message());
  };
  EXPECT_EQ("JSON differs at $.tabs[2].title: expected \"c\", actual \"x\"",
            message(R"({"tabs":[{},{},{"title":"c"}],"z":1})",
                    R"({"tabs":[{},{},{"title":"x"}],"z":2})"));
  EXPECT_EQ("JSON differs at $.a: expected 40, actual 40.0",
            message(R"({"a":40})", R"({"a":40.0})"));
  EXPECT_EQ("JSON differs at $.b: expected null, actual (missing)",
            message(R"({"a":1,"b":null})", R"({"a":1})"));
  EXPECT_EQ("JSON differs at $.b: expected (missing), actual {\"c\":[]}",
            message("{}", R"({"b":{"c":[]}})"));
  EXPECT_EQ("JSON differs at $[1]: expected 2, actual (missing)",
            message("[1,2]", "[1]"));
  EXPECT_EQ("JSON differs at $: expected {}, actual []", message("{}", "[]"));
}

// A string member that holds JSON text (an overlay message's "json").
TEST(JsonEqTest, ANamedMemberIsComparedByTheJsonTextItHolds) {
  EXPECT_TRUE(JsonEq(R"({"id":14,"json":"[{\"a\":1,\"b\":[true]}]"})",
                     R"({"json":"[ {\"b\":[true],\"a\":1} ]","id":14})",
                     {"json"}));
  // At any depth, and inside a list.
  EXPECT_TRUE(JsonEq(R"({"p":[{"json":"{\"x\":\"<\",\"y\":2}"}]})",
                     R"({"p":[{"json":"{\"y\":2,\"x\":\"\\u003C\"}"}]})",
                     {"json"}));
  // Without the name the text is a string like any other.
  EXPECT_FALSE(JsonEq(R"({"json":"{\"a\":1,\"b\":2}"})",
                      R"({"json":"{\"b\":2,\"a\":1}"})"));
}

TEST(JsonEqTest, DifferentContentOfANamedMemberIsAFailure) {
  const testing::AssertionResult result = JsonEq(
      R"({"json":"[{\"a\":1}]"})", R"({"json":"[{\"a\":2}]"})", {"json"});
  EXPECT_FALSE(result);
  EXPECT_EQ("JSON differs at $.json<json>[0].a: expected 1, actual 2",
            std::string(result.failure_message()));
  EXPECT_FALSE(JsonEq(R"({"json":"[1]"})", R"({"json":"[1.0]"})", {"json"}));
  EXPECT_FALSE(JsonEq(R"({"json":"[1]"})", R"({})", {"json"}));
  EXPECT_FALSE(JsonEq(R"({})", R"({"json":"[1]"})", {"json"}));
}

TEST(JsonEqTest, ANamedMemberThatIsNotJsonTextIsAFailure) {
  const struct {
    const char* expected;
    const char* actual;
  } cases[] = {
      {R"({"json":"[1"})", R"({"json":"[1]"})"},
      {R"({"json":"[1]"})", R"({"json":"[1"})"},
      {R"({"json":"x"})", R"({"json":"x"})"},
      {R"({"json":""})", R"({"json":""})"},
      {R"({"json":[1]})", R"({"json":[1]})"},
      {R"({"json":null})", R"({"json":null})"},
  };
  for (const auto& c : cases) {
    const testing::AssertionResult result =
        JsonEq(c.expected, c.actual, {"json"});
    EXPECT_FALSE(result) << c.expected << " / " << c.actual;
    EXPECT_NE(std::string::npos,
              std::string(result.failure_message()).find("not a string of"))
        << result.failure_message();
  }
}

TEST(JsonEqTest, ANamedMemberBothSidesLeaveOutIsFine) {
  EXPECT_TRUE(JsonEq(R"({"id":14})", R"({"id":14})", {"json"}));
}

}  // namespace
}  // namespace phi_client
