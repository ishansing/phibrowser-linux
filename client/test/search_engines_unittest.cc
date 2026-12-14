// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The framework's search engine list (phi_framework_api.h:973-978:
// [{"keyword":"google.com","name":"Google","default":true}, ...]) as the
// settings page shows it.

#include "client/search_engines.h"

#include <string>
#include <vector>

#include "client/shell_json.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

TEST(SearchEnginesTest, ReadsTheListAndTheDefault) {
  std::string selected;
  const std::vector<SettingsSearchEngine> engines = ParseSearchEngines(
      R"([{"keyword":"google.com","name":"Google","default":false},)"
      R"({"keyword":"bing.com","name":"Microsoft Bing","default":true}])",
      &selected);
  ASSERT_EQ(engines.size(), 2u);
  EXPECT_EQ(engines[0].keyword, "google.com");
  EXPECT_EQ(engines[0].name, "Google");
  EXPECT_EQ(engines[1].name, "Microsoft Bing");
  EXPECT_EQ(selected, "bing.com");
}

TEST(SearchEnginesTest, NothingUsableIsAnEmptyList) {
  for (const char* json : {"", "{", "{}", "[]", "[1]", "null"}) {
    std::string selected = "x";
    EXPECT_TRUE(ParseSearchEngines(json, &selected).empty()) << json;
    EXPECT_EQ(selected, "") << json;
  }
  std::string selected;
  EXPECT_TRUE(ParseSearchEngines(nullptr, &selected).empty());
}

TEST(SearchEnginesTest, AnEntryWithoutKeywordOrNameIsLeftOut) {
  std::string selected;
  const std::vector<SettingsSearchEngine> engines = ParseSearchEngines(
      R"([{"keyword":"","name":"A"},{"keyword":"b","name":2},)"
      R"({"name":"C"},{"keyword":"d","name":"D"}])",
      &selected);
  ASSERT_EQ(engines.size(), 1u);
  EXPECT_EQ(engines[0].keyword, "d");
  EXPECT_EQ(selected, "");
}

}  // namespace
}  // namespace phi_client
