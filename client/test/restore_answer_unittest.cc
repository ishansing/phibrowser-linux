// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/restore_answer.h"

#include <optional>
#include <string>

#include "base/values.h"
#include "client/json_write.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The shape the framework writes: base::JSONWriter over a dictionary
// (phi_framework_impl.cc, RestoreTabs).
TEST(RestoreAnswerTest, ReadsTheShapeTheFrameworkWrites) {
  EXPECT_EQ(RestoredTabId(R"({"k":42})", "k"), 42);
}

TEST(RestoreAnswerTest, SpacingAndOtherMembersDoNotMatter) {
  EXPECT_EQ(RestoredTabId(" { \"x\" : 7 ,\n \"k\" :\t42 } ", "k"), 42);
  EXPECT_EQ(RestoredTabId(R"({"j":5,"k":9,"z":1})", "k"), 9);
}

TEST(RestoreAnswerTest, NothingRestoredIsNothing) {
  EXPECT_EQ(RestoredTabId("{}", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"j":5})", "k"), std::nullopt);
}

TEST(RestoreAnswerTest, AKeyInsideAStringIsNotAMember) {
  EXPECT_EQ(RestoredTabId(R"({"j":"\"k\":5"})", "k"), std::nullopt);
}

TEST(RestoreAnswerTest, ThingsThatAreNotTheAnswerAreRefused) {
  EXPECT_EQ(RestoredTabId("", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId("[]", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":"42"})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":4.5})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":42)", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":42} x)", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":-3})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":0})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":99999999999})", "k"), std::nullopt);
}

// From here: input at the edges of JSON. The framework writes the answer with
// base::JSONWriter over int values, so none of these arrive.

// The core's reader decides: every JSON escape in a key is read.
TEST(RestoreAnswerEdgeTest, AnyJsonEscapeInAKeyIsRead) {
  EXPECT_EQ(RestoredTabId(R"({"\u006b":42})", "k"), 42);
  EXPECT_EQ(RestoredTabId(R"({"a\/b":7})", "a/b"), 7);
  EXPECT_EQ(RestoredTabId(R"({"a\nb":7,"k":42})", "k"), 42);
  EXPECT_EQ(RestoredTabId(R"({"a\"\\b":7})", "a\"\\b"), 7);
}

// The core's reader decides: a bare control character is not JSON, and an
// invalid byte becomes U+FFFD before the key is looked up.
TEST(RestoreAnswerEdgeTest, BytesInAKeyAreChecked) {
  EXPECT_EQ(RestoredTabId("{\"a\nb\":7}", "a\nb"), std::nullopt);
  EXPECT_EQ(RestoredTabId("{\"a\x80\":7}", "a\x80"), std::nullopt);
  EXPECT_EQ(RestoredTabId("{\"a\x80\":7}", "a\xEF\xBF\xBD"), 7);
}

TEST(RestoreAnswerEdgeTest, TheEmptyKeyIsAKey) {
  EXPECT_EQ(RestoredTabId(R"({"":5})", ""), 5);
  EXPECT_EQ(RestoredTabId(R"({"":5,"k":42})", "k"), 42);
}

// Too large an id is nothing for its own key and does not spoil the others.
TEST(RestoreAnswerEdgeTest, TheLargestIdIsInt32Max) {
  EXPECT_EQ(RestoredTabId(R"({"k":2147483647})", "k"), 2147483647);
  EXPECT_EQ(RestoredTabId(R"({"k":2147483648})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"j":2147483648,"k":42})", "k"), 42);
}

// A fraction spoils the whole answer however large the number is.
TEST(RestoreAnswerEdgeTest, AHugeFractionIsNotAWholeNumber) {
  EXPECT_EQ(RestoredTabId(R"({"j":3000000000.5,"k":42})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"j":2147483647.5,"k":42})", "k"), std::nullopt);
}

// The core's reader decides: the writer writes these keys with escapes, which
// are read.
TEST(RestoreAnswerEdgeTest, AKeyTheWriterEscapesIsRead) {
  for (const char* key : {"<", "\x01", "\xE2\x80\xA8"}) {
    EXPECT_EQ(RestoredTabId(WriteJson(base::DictValue().Set(key, 42)), key), 42)
        << key;
  }
}

// The core's reader decides: it gives any whole number past int32 as the same
// double, however it was written, so another member may now be 3e9; and it
// refuses a number past what a double holds.
TEST(RestoreAnswerEdgeTest, HowAnotherMembersHugeNumberIsWritten) {
  EXPECT_EQ(RestoredTabId(R"({"j":3e9,"k":42})", "k"), 42);
  EXPECT_EQ(RestoredTabId(R"({"j":3000000000.0,"k":42})", "k"), 42);
  EXPECT_EQ(RestoredTabId(R"({"k":3e9})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":3000000000.0})", "k"), std::nullopt);
  const std::string digits(400, '9');
  EXPECT_EQ(RestoredTabId("{\"j\":" + digits + ",\"k\":42}", "k"),
            std::nullopt);
}

// A sign, a fraction or an exponent spoils the whole answer, in any member.
TEST(RestoreAnswerEdgeTest, OnlyPlainDigitsAreAValue) {
  EXPECT_EQ(RestoredTabId(R"({"j":-3,"k":42})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":-0})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":5.0})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":5e0})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":5E0})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"j":5.0,"k":42})", "k"), std::nullopt);
}

// The core's reader decides: a leading zero is not JSON.
TEST(RestoreAnswerEdgeTest, LeadingZerosAreRefused) {
  EXPECT_EQ(RestoredTabId(R"({"k":05})", "k"), std::nullopt);
}

TEST(RestoreAnswerEdgeTest, OnlyJsonWhitespaceIsWhitespace) {
  EXPECT_EQ(RestoredTabId("\r\n\t {\r\"k\"\n:\t42\r}\r\n", "k"), 42);
  EXPECT_EQ(RestoredTabId("{\v\"k\":42}", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId("{\"k\":42}\f", "k"), std::nullopt);
  // The core's reader decides: it skips a byte order mark.
  EXPECT_EQ(RestoredTabId("\xEF\xBB\xBF{\"k\":42}", "k"), 42);
  EXPECT_EQ(RestoredTabId(R"({/* c */"k":42})", "k"), std::nullopt);
}

TEST(RestoreAnswerEdgeTest, ANestedValueOrATrailingCommaIsRefused) {
  EXPECT_EQ(RestoredTabId(R"({"j":{"a":1},"k":42})", "k"), std::nullopt);
  EXPECT_EQ(RestoredTabId(R"({"k":42,})", "k"), std::nullopt);
}

TEST(RestoreAnswerEdgeTest, TheLastDuplicateDecides) {
  EXPECT_EQ(RestoredTabId(R"({"k":1,"k":2})", "k"), 2);
  EXPECT_EQ(RestoredTabId(R"({"k":1,"k":0})", "k"), std::nullopt);
  // The core's reader decides: an earlier value is gone, whatever it was.
  EXPECT_EQ(RestoredTabId(R"({"k":-1,"k":2})", "k"), 2);
  EXPECT_EQ(RestoredTabId(R"({"k":"x","k":2})", "k"), 2);
}

}  // namespace
}  // namespace phi_client
