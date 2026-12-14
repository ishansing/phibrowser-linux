// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Compares two JSON texts by what they say, not by their bytes: for tests of
// writers whose key order and escape forms are not part of the contract.

#ifndef CLIENT_TEST_JSON_EQUAL_H_
#define CLIENT_TEST_JSON_EQUAL_H_

#include <set>
#include <string>
#include <string_view>

#include "gtest/gtest.h"

namespace phi_client {

// Success when both texts are RFC JSON of the same tree. Key order,
// whitespace and the escape form of a character do not matter; list order, a
// missing or extra key and the type of a number do: 1 and 1.0 differ. The
// parser keeps a whole number beyond 32 bits as a double, so there the
// spelling does not matter, and values equal as doubles are equal; of a key
// written twice it keeps the last. A failure names the path of the first
// difference ($.tabs[2].title) and both values.
testing::AssertionResult JsonEq(std::string_view expected,
                                std::string_view actual);

// The same, but a member whose name is in `json_text`, at any depth, is a
// string that holds JSON text (an overlay message's "json"), and that text is
// compared as above. Such a member that is not a string of JSON text on
// either side is a failure; one that both sides leave out is not.
testing::AssertionResult JsonEq(std::string_view expected,
                                std::string_view actual,
                                const std::set<std::string>& json_text);

}  // namespace phi_client

#endif  // CLIENT_TEST_JSON_EQUAL_H_
