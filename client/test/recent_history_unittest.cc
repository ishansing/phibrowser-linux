// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data of the History menu's two sections: the recently closed
// tabs the framework lists, and how a long title is shortened for a row.

#include "client/recent_history.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// What SearchTabsDataJson returns (phi_framework_api.h:1309-1318); sessionId
// arrives as a number with ".0" (as measured).
constexpr char kJson[] = R"({
  "openTabs": [{"tabId": 12.0, "windowId": 34.0, "title": "open", "url": "https://open.example/"}],
  "recentlyClosed": [
    {"sessionId": 56.0, "title": "Alpha", "url": "https://a.example/", "lastActiveText": "1 minute ago"},
    {"sessionId": 57, "title": "", "url": "https://b.example/x"},
    {"sessionId": 58.0, "title": "Gamma", "url": "https://c.example/"}
  ]
})";

TEST(ParseRecentlyClosedTest,
     ReadsTheEntriesNewestFirstAsTheFrameworkListsThem) {
  const std::vector<ClosedTab> tabs = ParseRecentlyClosed(kJson, 10);
  ASSERT_EQ(3u, tabs.size());
  EXPECT_EQ(56, tabs[0].session_id);
  EXPECT_EQ("Alpha", tabs[0].title);
  EXPECT_EQ("https://a.example/", tabs[0].url);
  EXPECT_EQ(57, tabs[1].session_id);
  EXPECT_EQ("", tabs[1].title);
  EXPECT_EQ("https://b.example/x", tabs[1].url);
  EXPECT_EQ(58, tabs[2].session_id);
}

TEST(ParseRecentlyClosedTest, KeepsOnlyTheFirstLimitEntries) {
  const std::vector<ClosedTab> tabs = ParseRecentlyClosed(kJson, 2);
  ASSERT_EQ(2u, tabs.size());
  EXPECT_EQ(57, tabs[1].session_id);
  EXPECT_TRUE(ParseRecentlyClosed(kJson, 0).empty());
}

TEST(ParseRecentlyClosedTest, SkipsEntriesThatCannotBeRestored) {
  const std::vector<ClosedTab> tabs =
      ParseRecentlyClosed(R"({"recentlyClosed": [
    {"title": "no id", "url": "https://a.example/"},
    {"sessionId": 0, "title": "zero", "url": "https://a.example/"},
    {"sessionId": -3, "title": "negative", "url": "https://a.example/"},
    {"sessionId": "9", "title": "string id", "url": "https://a.example/"},
    {"sessionId": 5, "title": "no url"},
    {"sessionId": 6, "title": 7, "url": "https://t.example/"},
    5,
    {"sessionId": 8, "title": "kept", "url": "https://k.example/"}
  ]})",
                          10);
  ASSERT_EQ(1u, tabs.size());
  EXPECT_EQ(8, tabs[0].session_id);
}

TEST(ParseRecentlyClosedTest, GivesNothingForTextThatIsNotTheList) {
  for (const char* json : {"", "not json", "[]", "{}",
                           R"({"recentlyClosed": 5})", R"({"openTabs": []})"}) {
    EXPECT_TRUE(ParseRecentlyClosed(json, 10).empty()) << json;
  }
}

// Mac shortens a menu title in the middle to 400 points
// (history_menu_bridge.mm:315-318, menu_text_elider_mac.h:17); Linux counts
// width units instead of measuring (ASCII 1, wide characters 2).
TEST(ElideMiddleTest, LeavesAShortTitleAlone) {
  EXPECT_EQ("", ElideMiddle(""));
  EXPECT_EQ("Alpha", ElideMiddle("Alpha"));
  const std::string exact(kMenuTitleMaxUnits, 'a');
  EXPECT_EQ(exact, ElideMiddle(exact));
}

TEST(ElideMiddleTest, CutsALongTitleInTheMiddleWithAnEllipsis) {
  const std::string title = std::string(40, 'a') + std::string(40, 'z');
  EXPECT_EQ(std::string(28, 'a') + "\xE2\x80\xA6" + std::string(27, 'z'),
            ElideMiddle(title));
}

TEST(ElideMiddleTest, CountsWideCharactersAsTwoAndKeepsEachWhole) {
  std::string title;
  for (int i = 0; i < 40; ++i) {
    title += "\xE3\x81\x82";  // U+3042, a wide character
  }
  std::string expected;
  for (int i = 0; i < 14; ++i) {
    expected += "\xE3\x81\x82";
  }
  expected += "\xE2\x80\xA6";
  for (int i = 0; i < 13; ++i) {
    expected += "\xE3\x81\x82";
  }
  EXPECT_EQ(expected, ElideMiddle(title));
}

TEST(ElideMiddleTest, DoesNotSplitACharacterOfSeveralBytes) {
  // 4-byte characters, wide: nothing may be cut inside one.
  std::string title;
  for (int i = 0; i < 50; ++i) {
    title += "\xF0\x9F\x98\x80";
  }
  const std::string out = ElideMiddle(title);
  EXPECT_NE(std::string::npos, out.find("\xE2\x80\xA6"));
  EXPECT_EQ(0u, (out.size() - 3) % 4);
  EXPECT_LT(out.size(), title.size());
}

TEST(ElideMiddleTest, ToleratesBytesThatAreNotUtf8) {
  const std::string title(80, '\xFF');
  const std::string out = ElideMiddle(title);
  EXPECT_LT(out.size(), title.size());
  EXPECT_NE(std::string::npos, out.find("\xE2\x80\xA6"));
}

}  // namespace
// Rule 42 (phi_linux_shell_api.h): [{"url","title","visitTime"}], newest
// first, at most 15 pages.
constexpr char kVisitedJson[] = R"([
  {"url": "https://a.example/", "title": "Alpha", "visitTime": 1764000000000.0},
  {"url": "https://b.example/x", "title": "", "visitTime": 1763999000000}
])";

TEST(ParseRecentVisitedTest, ReadsTheUrlAndTheTitleInTheFrameworksOrder) {
  const std::vector<VisitedPage> pages = ParseRecentVisited(kVisitedJson, 15);
  ASSERT_EQ(2u, pages.size());
  EXPECT_EQ("https://a.example/", pages[0].url);
  EXPECT_EQ("Alpha", pages[0].title);
  EXPECT_EQ("https://b.example/x", pages[1].url);
  EXPECT_EQ("", pages[1].title);
}

TEST(ParseRecentVisitedTest, KeepsOnlyTheFirstLimitPages) {
  EXPECT_EQ(1u, ParseRecentVisited(kVisitedJson, 1).size());
  EXPECT_TRUE(ParseRecentVisited(kVisitedJson, 0).empty());
}

TEST(ParseRecentVisitedTest,
     SkipsEntriesWithoutAUrlAndTakesNothingElseAsAList) {
  const std::vector<VisitedPage> pages = ParseRecentVisited(
      R"([{"title": "no url"}, {"url": 5}, 7, {"url": ""},
          {"url": "https://ok.example/", "title": 3},
          {"url": "https://ok.example/y", "title": "Y"}])",
      15);
  ASSERT_EQ(1u, pages.size());
  EXPECT_EQ("https://ok.example/y", pages[0].url);
  for (const char* text : {"", "[]", "{}", "null", "nonsense", "[1,2"}) {
    EXPECT_TRUE(ParseRecentVisited(text, 15).empty()) << text;
  }
}

}  // namespace phi_client
