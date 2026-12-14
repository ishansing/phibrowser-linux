// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The framework the client is built
// against is compiled in (build-client.py gives the unit tests the same
// values as the library; tools/framework_version.py).

#include "client/phi_version.h"

#include <cstddef>
#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

bool IsDigit(char c) {
  return c >= '0' && c <= '9';
}

bool IsLowerHex(char c) {
  return IsDigit(c) || (c >= 'a' && c <= 'f');
}

// Whether `text` is not empty and each of its characters passes `passes`.
bool EveryCharacter(const std::string& text, bool (*passes)(char)) {
  for (char c : text) {
    if (!passes(c)) {
      return false;
    }
  }
  return !text.empty();
}

TEST(PhiVersionTest, TheFrameworkCommitIsTwelveHexCharacters) {
  const std::string commit = FrameworkCommit();
  EXPECT_EQ(12u, commit.size()) << commit;
  EXPECT_TRUE(EveryCharacter(commit, IsLowerHex)) << commit;
}

TEST(PhiVersionTest, TheChromiumVersionIsFourNumbers) {
  const std::string version = FrameworkChromiumVersion();
  int parts = 0;
  size_t start = 0;
  while (start <= version.size()) {
    size_t end = version.find('.', start);
    if (end == std::string::npos) {
      end = version.size();
    }
    EXPECT_TRUE(EveryCharacter(version.substr(start, end - start), IsDigit))
        << version;
    ++parts;
    start = end + 1;
  }
  EXPECT_EQ(4, parts) << version;
}

}  // namespace
}  // namespace phi_client
