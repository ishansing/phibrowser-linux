// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Compares the messages a test collected, one by one, by their content.

#ifndef CLIENT_TEST_MESSAGE_LIST_H_
#define CLIENT_TEST_MESSAGE_LIST_H_

#include <cstddef>
#include <string>
#include <vector>

#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {

// Success when both lists hold the same number of messages and each pair
// says the same (JsonEq).
inline testing::AssertionResult SameMessages(
    const std::vector<std::string>& expected,
    const std::vector<std::string>& actual) {
  if (expected.size() != actual.size()) {
    return testing::AssertionFailure() << "expected " << expected.size()
                                       << " messages, got " << actual.size();
  }
  for (size_t i = 0; i < expected.size(); ++i) {
    const testing::AssertionResult same = JsonEq(expected[i], actual[i]);
    if (!same) {
      return testing::AssertionFailure()
             << "message " << i << ": " << same.message();
    }
  }
  return testing::AssertionSuccess();
}

}  // namespace phi_client

#endif  // CLIENT_TEST_MESSAGE_LIST_H_
