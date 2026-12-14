// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/overlay_json.h"

#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// CountJsonArrayItems sizes the overlay's panels: the number of items of the
// array base::JSONReader reads, 0 for any other text.

TEST(CountJsonArrayItemsTest, ANestedArrayOrObjectIsOneItem) {
  EXPECT_EQ(3u, CountJsonArrayItems(R"([[1,2],{"a":[3,4],"b":5},6])"));
}

TEST(CountJsonArrayItemsTest, WhatAStringHoldsIsNotCounted) {
  EXPECT_EQ(2u, CountJsonArrayItems(R"(["a,]\"b",2])"));
}

TEST(CountJsonArrayItemsTest, AnEmptyArrayHasNoItems) {
  EXPECT_EQ(0u, CountJsonArrayItems("[]"));
  EXPECT_EQ(0u, CountJsonArrayItems(" [ \t\r\n] \n"));
}

TEST(CountJsonArrayItemsTest, AnUnterminatedArrayCountsNothing) {
  EXPECT_EQ(0u, CountJsonArrayItems("[1,2"));
  EXPECT_EQ(0u, CountJsonArrayItems("[1,[2]"));
  EXPECT_EQ(0u, CountJsonArrayItems(R"(["a])"));
}

TEST(CountJsonArrayItemsTest, TextThatIsNotAnArrayCountsNothing) {
  EXPECT_EQ(0u, CountJsonArrayItems(""));
  EXPECT_EQ(0u, CountJsonArrayItems("{}"));
  EXPECT_EQ(0u, CountJsonArrayItems(R"("[1]")"));
  EXPECT_EQ(0u, CountJsonArrayItems("5"));
}

TEST(CountJsonArrayItemsTest, TrailingGarbageCountsNothing) {
  EXPECT_EQ(0u, CountJsonArrayItems("[1] x"));
  EXPECT_EQ(0u, CountJsonArrayItems("[1][2]"));
}

// The core's reader decides: text that is not JSON has no items. The text is
// always the client's own writer's.
TEST(CountJsonArrayItemsTest, WhatIsInsideTheBracketsIsChecked) {
  EXPECT_EQ(0u, CountJsonArrayItems("[1,]"));
  EXPECT_EQ(0u, CountJsonArrayItems("[,,]"));
  EXPECT_EQ(0u, CountJsonArrayItems("[1 2]"));
  EXPECT_EQ(0u, CountJsonArrayItems("[1}"));
  EXPECT_EQ(0u, CountJsonArrayItems("[abc]"));
}

// The core's reader decides these too.
TEST(CountJsonArrayItemsTest, WhatTheReaderRefusesHasNoItems) {
  EXPECT_EQ(0u, CountJsonArrayItems("[01]"));
  EXPECT_EQ(0u, CountJsonArrayItems("[1e400]"));
  EXPECT_EQ(0u, CountJsonArrayItems("[\"a\nb\"]"));
  EXPECT_EQ(0u,
            CountJsonArrayItems(std::string(200, '[') + std::string(200, ']')));
}

// The core's reader decides: it skips a byte order mark.
TEST(CountJsonArrayItemsTest, AByteOrderMarkIsSkipped) {
  EXPECT_EQ(1u, CountJsonArrayItems("\xEF\xBB\xBF[1]"));
}

}  // namespace
}  // namespace phi_client
