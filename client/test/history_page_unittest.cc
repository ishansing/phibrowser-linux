// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The client's half of the History page: what each page may ask
// of the framework's history, for which profile, and which answers and
// notices reach which page.

#include "client/history_page.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/history_page_json.h"
#include "client/test/fake_history_backend.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kVisitsQuery[] =
    R"({"v":1,"type":"history_query","id":7,"query":{"kind":"visits",)"
    R"("keyword":"cat","host":"","begin":1700000000,"end":1700086400,)"
    R"("cursor":"","limit":150}})";
// What QueryHistory gets for kVisitsQuery (phi_framework_api.h:2143-2149).
constexpr char kVisitsForwarded[] =
    R"({"begin":1700000000,"cursor":"","end":1700086400,"host":"",)"
    R"("keyword":"cat","kind":"visits","limit":150})";
constexpr char kPayload[] =
    R"({"nextCursor":"","visits":[{"id":"9","time":1700000001.25,)"
    R"("title":"Cats","url":"http://127.0.0.1/cats"}]})";

class HistoryPagesTest : public testing::Test {
 protected:
  HistoryPagesTest() : pages_(&backend_) {}

  void Add(HistoryPages::PageId page,
           const std::string& profile,
           bool incognito = false) {
    pages_.AddPage(
        page, profile, incognito,
        [this, page](const std::string& j) { posts_[page].push_back(j); });
  }
  std::string Last(HistoryPages::PageId page) {
    const auto& list = posts_[page];
    return list.empty() ? "" : list.back();
  }

  FakeHistoryBackend backend_;
  HistoryPages pages_;
  std::map<HistoryPages::PageId, std::vector<std::string>> posts_;
};

TEST_F(HistoryPagesTest, ReadyTellsThePageToStart) {
  Add(1, "Default");
  pages_.OnPageReady(1);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_profile"})", Last(1)));
}

// The page is told the id that names it in its icon paths
// (/historyicon/<id>/...), and told again whenever an icon may have arrived
// (Mac HistoryListView.swift:1052-1066 replaces the globe when the loader
// answers). An Incognito window's page lists nothing and is told nothing.
TEST_F(HistoryPagesTest, IconsReadyTellsThePageItsIdForIconPaths) {
  Add(5, "Default");
  Add(6, "Default", /*incognito=*/true);
  pages_.OnIconsReady(5);
  pages_.OnIconsReady(6);
  pages_.OnIconsReady(7);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_icons","panel":5})", Last(5)));
  EXPECT_TRUE(posts_[6].empty());
  EXPECT_TRUE(posts_[7].empty());
}

TEST_F(HistoryPagesTest, AQueryRunsForTheWindowsProfileAndItsReplyComesBack) {
  Add(1, "Profile 2");
  pages_.OnPageMessage(1, kVisitsQuery);
  ASSERT_EQ(backend_.queries.size(), 1u);
  EXPECT_EQ(backend_.queries[0].profile, "Profile 2");
  EXPECT_EQ(backend_.queries[0].json, kVisitsForwarded);
  EXPECT_TRUE(posts_[1].empty());

  pages_.OnHistoryReply(100, 0, kPayload);
  EXPECT_TRUE(JsonEq(std::string(R"({"v":1,"type":"history_reply","id":7,)"
                                 R"("status":0,"result":)") +
                         kPayload + "}",
                     Last(1)));
  // Answered once: a second reply with that id reaches nobody.
  posts_[1].clear();
  pages_.OnHistoryReply(100, 0, kPayload);
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryPagesTest, TwoPagesOfTwoProfilesGetTheirOwnReplies) {
  Add(1, "Default");
  Add(2, "Profile 1");
  pages_.OnPageMessage(1, kVisitsQuery);  // request 100
  pages_.OnPageMessage(2, kVisitsQuery);  // request 101, same page id 7
  ASSERT_EQ(backend_.queries.size(), 2u);
  EXPECT_EQ(backend_.queries[0].profile, "Default");
  EXPECT_EQ(backend_.queries[1].profile, "Profile 1");

  pages_.OnHistoryReply(101, 0, R"({"nextCursor":"","visits":[]})");
  EXPECT_TRUE(posts_[1].empty());
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_reply","id":7,"status":0,)"
                     R"("result":{"nextCursor":"","visits":[]}})",
                     Last(2)));
  pages_.OnHistoryReply(100, 0, kPayload);
  EXPECT_EQ(posts_[1].size(), 1u);
  EXPECT_EQ(posts_[2].size(), 1u);
}

TEST_F(HistoryPagesTest, AFailedQueryCarriesItsStatusAndNoResult) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.OnHistoryReply(100, 3, "");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":7,"status":3,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, AReplyThatIsNoObjectIsNoResult) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.OnHistoryReply(100, 0, "[1,2]");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":7,"status":6,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, AnIncognitoWindowsPageIsAnsweredWithoutAQuery) {
  // The framework would serve the regular history.
  Add(1, "Default", /*incognito=*/true);
  pages_.OnPageMessage(1, kVisitsQuery);
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":7,"status":1,"result":null})",
      Last(1)));
  pages_.OnPageMessage(1,
                       R"({"v":1,"type":"history_around","id":8,"anchor":"9",)"
                       R"("end":1700086400,"older":true,"cursor":""})");
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":8,"status":1,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest,
       AReplyAfterThePageIsGoneIsDroppedAndItsQueryCancelled) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.RemovePage(1);
  EXPECT_FALSE(pages_.HasPage(1));
  ASSERT_EQ(backend_.cancels.size(), 1u);
  EXPECT_EQ(backend_.cancels[0],
            std::make_pair(std::string("Default"), int64_t{100}));
  pages_.OnHistoryReply(100, 7, "");
  EXPECT_TRUE(posts_[1].empty());
  // A message for it later does nothing.
  pages_.OnPageMessage(1, kVisitsQuery);
  EXPECT_EQ(backend_.queries.size(), 1u);
}

TEST_F(HistoryPagesTest, TheChangeNoticeReachesOnlyThePagesOfThatProfile) {
  Add(1, "Default");
  Add(2, "Profile 1");
  Add(3, "Default", /*incognito=*/true);
  pages_.OnHistoryChanged("Default", 0);
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"history_changed","deleted":false})", Last(1)));
  EXPECT_TRUE(posts_[2].empty());
  EXPECT_TRUE(posts_[3].empty());
  pages_.OnHistoryChanged("Profile 1", 1);
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"history_changed","deleted":true})", Last(2)));
  EXPECT_EQ(posts_[1].size(), 1u);
}

TEST_F(HistoryPagesTest, TheWebsiteFilterIsTheFrameworksExactHost) {
  // Mac ChromiumHistoryProvider.swift:147-151.
  backend_.hosts["WWW.Example.com."] = "www.example.com";
  Add(1, "Default");
  pages_.OnPageMessage(
      1, R"({"v":1,"type":"history_query","id":7,"query":{"kind":"visits",)"
         R"("keyword":"","host":"WWW.Example.com.","begin":0,"end":5,)"
         R"("cursor":"","limit":150}})");
  ASSERT_EQ(backend_.queries.size(), 1u);
  EXPECT_EQ(backend_.queries[0].json,
            R"({"begin":0,"cursor":"","end":5,"host":"www.example.com",)"
            R"("keyword":"","kind":"visits","limit":150})");
}

TEST_F(HistoryPagesTest, AnUnusableWebsiteIsRefusedWithoutAQuery) {
  Add(1, "Default");
  pages_.OnPageMessage(
      1, R"({"v":1,"type":"history_query","id":7,"query":{"kind":"visits",)"
         R"("keyword":"","host":"*.example","begin":0,"end":5,)"
         R"("cursor":"","limit":150}})");
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_reply","id":7,"status":2,)"
                     R"("result":null,"reason":"host"})",
                     Last(1)));
}

TEST_F(HistoryPagesTest, GroupsAndAGroupsVisitsCarryTheirDays) {
  Add(1, "Default");
  pages_.OnPageMessage(
      1, R"({"v":1,"type":"history_query","id":7,"query":{"kind":"groups",)"
         R"("keyword":"","host":"","begin":86400,"end":200000,)"
         R"("dayStarts":[86400,172800],"cursor":"c1","limit":150}})");
  pages_.OnPageMessage(
      1, R"({"v":1,"type":"history_query","id":8,"query":{)"
         R"("kind":"groupVisits","groupId":"g1","keyword":"","host":"",)"
         R"("begin":86400,"end":200000,"dayStarts":[86400,172800],)"
         R"("cursor":"","limit":50}})");
  ASSERT_EQ(backend_.queries.size(), 2u);
  EXPECT_EQ(backend_.queries[0].json,
            R"({"begin":86400,"cursor":"c1","dayStarts":[86400,172800],)"
            R"("end":200000,"host":"","keyword":"","kind":"groups",)"
            R"("limit":150})");
  EXPECT_EQ(backend_.queries[1].json,
            R"({"begin":86400,"cursor":"","dayStarts":[86400,172800],)"
            R"("end":200000,"groupId":"g1","host":"","keyword":"",)"
            R"("kind":"groupVisits","limit":50})");
}

TEST_F(HistoryPagesTest, VisitsAroundIsAContextQueryOfMacsSize) {
  // Mac ChromiumHistoryProvider.swift:28, :87-93.
  Add(1, "Default");
  pages_.OnPageMessage(1,
                       R"({"v":1,"type":"history_around","id":8,"anchor":"9",)"
                       R"("end":1700086400.5,"older":false,"cursor":"n2"})");
  ASSERT_EQ(backend_.queries.size(), 1u);
  EXPECT_EQ(backend_.queries[0].json,
            R"({"anchorVisitId":"9","cursor":"n2","end":1700086400.5,)"
            R"("kind":"context","limit":20,"older":false})");
  pages_.OnHistoryReply(100, 4, "");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":8,"status":4,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, WhatIsNotAPageMessageIsDropped) {
  Add(1, "Default");
  const char* const kBad[] = {
      "",
      "not json",
      "[]",
      // Another version.
      R"({"v":2,"type":"history_query","id":7,"query":{"kind":"visits",)"
      R"("keyword":"","host":"","begin":0,"end":5,"cursor":"","limit":1}})",
      // Unknown type.
      R"({"v":1,"type":"history_delete","id":7})",
      // A context query goes through history_around only.
      R"({"v":1,"type":"history_query","id":7,"query":{"kind":"context",)"
      R"("keyword":"","host":"","begin":0,"end":5,"cursor":"","limit":1}})",
      // No integral id above 0.
      R"({"v":1,"type":"history_query","id":1.5,"query":{"kind":"visits",)"
      R"("keyword":"","host":"","begin":0,"end":5,"cursor":"","limit":1}})",
      R"({"v":1,"type":"history_query","id":0,"query":{"kind":"visits",)"
      R"("keyword":"","host":"","begin":0,"end":5,"cursor":"","limit":1}})",
      // A field of the wrong type, a field missing.
      R"({"v":1,"type":"history_query","id":7,"query":{"kind":"visits",)"
      R"("keyword":3,"host":"","begin":0,"end":5,"cursor":"","limit":1}})",
      R"({"v":1,"type":"history_query","id":7,"query":{"kind":"groups",)"
      R"("keyword":"","host":"","begin":0,"end":5,"cursor":"","limit":1}})",
      R"({"v":1,"type":"history_around","id":8,"anchor":9,"end":5,)"
      R"("older":true,"cursor":""})",
  };
  for (const char* bad : kBad) {
    pages_.OnPageMessage(1, bad);
  }
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryPagesTest, AQueryTheFrameworkDidNotStartIsUnavailable) {
  backend_.refuse = true;
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":7,"status":6,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, AnotherProfileStartsThePageAgain) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.SetPageProfile(1, "Profile 1", false);
  ASSERT_EQ(backend_.cancels.size(), 1u);
  EXPECT_EQ(backend_.cancels[0].first, "Default");
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_profile"})", Last(1)));
  // The old profile's answer is not this page's any more.
  posts_[1].clear();
  pages_.OnHistoryReply(100, 0, kPayload);
  EXPECT_TRUE(posts_[1].empty());
  pages_.OnPageMessage(1, kVisitsQuery);
  EXPECT_EQ(backend_.queries.back().profile, "Profile 1");
  pages_.OnHistoryChanged("Default", 0);
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryPagesTest, TheSameProfileAgainChangesNothing) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.SetPageProfile(1, "Default", false);
  EXPECT_TRUE(backend_.cancels.empty());
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryPagesTest, BecomingIncognitoGuardsTheNextQuery) {
  Add(1, "Default");
  pages_.SetPageProfile(1, "Default", true);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_profile"})", Last(1)));
  pages_.OnPageMessage(1, kVisitsQuery);
  EXPECT_TRUE(backend_.queries.empty());
}

TEST_F(HistoryPagesTest, ADestroyedSetCancelsWhatIsRunning) {
  {
    HistoryPages pages(&backend_);
    pages.AddPage(1, "Default", false, [](const std::string&) {});
    pages.OnPageMessage(1, kVisitsQuery);
  }
  EXPECT_EQ(backend_.cancels.size(), 1u);
}

// ---- Deleting visits (Mac NativeHistoryModel.swift:458-490,
// ChromiumHistoryProvider.swift:95-126) -------------------------------------

constexpr char kDelete[] =
    R"({"v":1,"type":"history_delete","id":11,"ids":["9","12"]})";
constexpr char kExisting[] =
    R"({"v":1,"type":"history_existing","id":12,"ids":["12"]})";
constexpr char kDeletePayload[] =
    R"({"alreadyGone":[],"deleted":["9"],"failed":["12"]})";

TEST_F(HistoryPagesTest, ADeleteRunsForThePagesProfileWithItsIds) {
  Add(1, "Profile 2");
  Add(2, "Profile 2");
  pages_.OnPageMessage(1, kDelete);
  ASSERT_EQ(backend_.deletes.size(), 1u);
  EXPECT_EQ(backend_.deletes[0].profile, "Profile 2");
  EXPECT_EQ(backend_.deletes[0].json, R"(["9","12"])");
  EXPECT_TRUE(backend_.queries.empty());

  pages_.OnHistoryReply(100, 0, kDeletePayload);
  EXPECT_TRUE(JsonEq(std::string(R"({"v":1,"type":"history_reply","id":11,)"
                                 R"("status":0,"result":)") +
                         kDeletePayload + "}",
                     Last(1)));
  EXPECT_TRUE(posts_[2].empty());
}

TEST_F(HistoryPagesTest, AnExistingCheckRunsForThePagesProfileWithItsIds) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kExisting);
  ASSERT_EQ(backend_.existings.size(), 1u);
  EXPECT_EQ(backend_.existings[0].profile, "Default");
  EXPECT_EQ(backend_.existings[0].json, R"(["12"])");
  pages_.OnHistoryReply(100, 0, R"({"existing":["12"]})");
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_reply","id":12,"status":0,)"
                     R"("result":{"existing":["12"]}})",
                     Last(1)));
}

TEST_F(HistoryPagesTest, AnUnknownDeleteResultCarriesItsStatus) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kDelete);
  pages_.OnHistoryReply(100, 8, "");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":11,"status":8,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, AnIncognitoWindowsPageDeletesNothing) {
  Add(1, "Default", /*incognito=*/true);
  pages_.OnPageMessage(1, kDelete);
  pages_.OnPageMessage(1, kExisting);
  EXPECT_TRUE(backend_.deletes.empty());
  EXPECT_TRUE(backend_.existings.empty());
  ASSERT_EQ(posts_[1].size(), 2u);
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":11,"status":1,"result":null})",
      posts_[1][0]));
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":12,"status":1,"result":null})",
      posts_[1][1]));
}

TEST_F(HistoryPagesTest, BadIdListsAreDroppedWithoutACall) {
  Add(1, "Default");
  std::string many = R"({"v":1,"type":"history_delete","id":3,"ids":[)";
  for (int i = 1; i <= 501; ++i) {
    many += (i > 1 ? ",\"" : "\"") + std::to_string(i) + "\"";
  }
  many += "]}";
  const std::string bad[] = {
      many,
      R"({"v":1,"type":"history_delete","id":3,"ids":[]})",
      R"({"v":1,"type":"history_delete","id":3,"ids":["1",2]})",
      R"({"v":1,"type":"history_delete","id":3,"ids":"1"})",
      R"({"v":1,"type":"history_delete","id":3})",
      R"({"v":1,"type":"history_existing","id":3,"ids":[]})",
      R"({"v":1,"type":"history_existing","id":3,"ids":[null]})",
      R"({"v":1,"type":"history_existing","id":0,"ids":["1"]})",
  };
  for (const std::string& message : bad) {
    pages_.OnPageMessage(1, message);
  }
  EXPECT_TRUE(backend_.deletes.empty());
  EXPECT_TRUE(backend_.existings.empty());
  EXPECT_TRUE(posts_[1].empty());

  // 500 is allowed (phi_framework_api.h DeleteHistoryVisits).
  const std::string five_hundred =
      many.substr(0, many.rfind(",\"501\"")) + "]}";
  pages_.OnPageMessage(1, five_hundred);
  EXPECT_EQ(backend_.deletes.size(), 1u);
}

TEST_F(HistoryPagesTest, ADeleteOfAPageThatGoesIsCancelledAndItsReplyDropped) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kDelete);
  pages_.RemovePage(1);
  ASSERT_EQ(backend_.cancels.size(), 1u);
  EXPECT_EQ(backend_.cancels[0],
            std::make_pair(std::string("Default"), int64_t{100}));
  pages_.OnHistoryReply(100, 0, kDeletePayload);
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryPagesTest, ADeleteTheFrameworkDidNotStartIsUnavailable) {
  backend_.refuse = true;
  Add(1, "Default");
  pages_.OnPageMessage(1, kDelete);
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":11,"status":6,"result":null})",
      Last(1)));
}

// ---- The confirmation (Mac NativeHistoryViewController.swift:74-96) -------

constexpr char kConfirm[] =
    R"({"v":1,"type":"history_confirm_delete","id":5,"count":2})";

TEST_F(HistoryPagesTest, TheConfirmationIsAskedForThePageAndAnsweredToIt) {
  std::vector<std::pair<int, int64_t>> asked;
  pages_.AddPage(
      1, "Default", false,
      [this](const std::string& j) { posts_[1].push_back(j); },
      [&asked](int count, int64_t request) {
        asked.emplace_back(count, request);
      });
  pages_.OnPageMessage(1, kConfirm);
  ASSERT_EQ(asked.size(), 1u);
  EXPECT_EQ(asked[0], std::make_pair(2, int64_t{5}));
  EXPECT_TRUE(posts_[1].empty());

  pages_.OnDeleteConfirmed(1, 5, true);
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"history_confirmed","id":5,"confirmed":true})",
             Last(1)));
  pages_.OnDeleteConfirmed(1, 5, false);
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"history_confirmed","id":5,"confirmed":false})",
             Last(1)));
  // A page that is gone hears nothing.
  posts_[1].clear();
  pages_.RemovePage(1);
  pages_.OnDeleteConfirmed(1, 5, true);
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryPagesTest, WithoutAWayToAskTheConfirmationIsDeclined) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kConfirm);
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"history_confirmed","id":5,"confirmed":false})",
             Last(1)));
}

TEST_F(HistoryPagesTest, ABadConfirmationIsDropped) {
  int asked = 0;
  pages_.AddPage(
      1, "Default", false,
      [this](const std::string& j) { posts_[1].push_back(j); },
      [&asked](int, int64_t) { ++asked; });
  for (const char* bad :
       {R"({"v":1,"type":"history_confirm_delete","id":5,"count":0})",
        R"({"v":1,"type":"history_confirm_delete","id":5,"count":501})",
        R"({"v":1,"type":"history_confirm_delete","id":5,"count":1.5})",
        R"({"v":1,"type":"history_confirm_delete","id":5})"}) {
    pages_.OnPageMessage(1, bad);
  }
  EXPECT_EQ(asked, 0);
  EXPECT_TRUE(posts_[1].empty());
}

// Clear History (Mac NativeHistoryModel.swift:492-506,
// ChromiumHistoryProvider.swift:128-141). Period raw values are the
// framework's (HistoryTypes.swift:242-244).
constexpr char kClear[] = R"({"v":1,"type":"history_clear","id":21,"period":2,)"
                          R"("include_site_data":true})";

TEST_F(HistoryPagesTest, AClearRunsForThePagesProfileWithItsPeriodAndFlag) {
  Add(1, "Profile 2");
  Add(2, "Profile 2");
  pages_.OnPageMessage(1, kClear);
  pages_.OnPageMessage(1, R"({"v":1,"type":"history_clear","id":22,"period":0,)"
                          R"("include_site_data":false})");
  ASSERT_EQ(backend_.clears.size(), 2u);
  EXPECT_EQ(backend_.clears[0].profile, "Profile 2");
  EXPECT_EQ(backend_.clears[0].period, 2);
  EXPECT_TRUE(backend_.clears[0].include_site_data);
  EXPECT_EQ(backend_.clears[1].period, 0);
  EXPECT_FALSE(backend_.clears[1].include_site_data);
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(backend_.deletes.empty());
  EXPECT_TRUE(posts_[1].empty());

  // ClearHistoryData's payload is "" also when it worked
  // (phi_framework_api.h ClearHistoryData): status 0 stays 0.
  pages_.OnHistoryReply(100, 0, "");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":21,"status":0,"result":null})",
      Last(1)));
  EXPECT_TRUE(posts_[2].empty());
}

TEST_F(HistoryPagesTest, AFailedClearCarriesItsStatus) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kClear);
  pages_.OnHistoryReply(100, 8, "");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":21,"status":8,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, AnIncognitoWindowsPageClearsNothing) {
  Add(1, "Default", /*incognito=*/true);
  pages_.OnPageMessage(1, kClear);
  EXPECT_TRUE(backend_.clears.empty());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":21,"status":1,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, ABadClearIsDroppedWithoutACall) {
  Add(1, "Default");
  const char* const bad[] = {
      R"({"v":1,"type":"history_clear","id":3,"period":5,"include_site_data":false})",
      R"({"v":1,"type":"history_clear","id":3,"period":-1,"include_site_data":false})",
      R"({"v":1,"type":"history_clear","id":3,"period":"1","include_site_data":false})",
      R"({"v":1,"type":"history_clear","id":3,"period":1.5,"include_site_data":false})",
      R"({"v":1,"type":"history_clear","id":3,"include_site_data":false})",
      R"({"v":1,"type":"history_clear","id":3,"period":1})",
      R"({"v":1,"type":"history_clear","id":3,"period":1,"include_site_data":1})",
  };
  for (const char* message : bad) {
    pages_.OnPageMessage(1, message);
  }
  EXPECT_TRUE(backend_.clears.empty());
  EXPECT_TRUE(posts_[1].empty());

  // The last period, all time, is allowed.
  pages_.OnPageMessage(1, R"({"v":1,"type":"history_clear","id":3,"period":4,)"
                          R"("include_site_data":false})");
  EXPECT_EQ(backend_.clears.size(), 1u);
}

TEST_F(HistoryPagesTest, AClearTheFrameworkDidNotStartIsUnavailable) {
  backend_.refuse = true;
  Add(1, "Default");
  pages_.OnPageMessage(1, kClear);
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":21,"status":6,"result":null})",
      Last(1)));
}

// ---- Opening visits (Mac NativeHistoryModel.swift:519-633) ----------------

constexpr char kOpenHere[] = R"({"v":1,"type":"history_open_here","id":3,)"
                             R"("url":"http://127.0.0.1:8000/a.html"})";
constexpr char kOpenTabs[] =
    R"({"v":1,"type":"history_open_tabs","id":4,"pages":[)"
    R"({"url":"http://127.0.0.1:8000/a.html","title":"A"},)"
    R"({"url":"file:///tmp/b.html","title":""},)"
    R"({"url":"https://localhost/c","title":"C"}]})";

// A page with an opener that records what it is asked and opens the pages
// whose index is in `opens`.
class HistoryOpenTest : public HistoryPagesTest {
 protected:
  void AddOpening(HistoryPages::PageId page, bool incognito = false) {
    HistoryPages::Opener opener;
    opener.here = [this](const std::string& url) { here_.push_back(url); };
    opener.tabs = [this](const std::vector<HistoryOpenPage>& pages) {
      std::string asked;
      for (const HistoryOpenPage& open : pages) {
        asked += open.url + "|" + open.title + ";";
      }
      tabs_.push_back(asked);
      if (on_tabs_) {
        on_tabs_();
      }
      return opens_;
    };
    opener.window = [this](const std::vector<std::string>& urls) {
      std::string asked;
      for (const std::string& url : urls) {
        asked += url + ";";
      }
      windows_.push_back(asked);
    };
    pages_.AddPage(
        page, "Default", incognito,
        [this, page](const std::string& j) { posts_[page].push_back(j); },
        nullptr, std::move(opener));
  }
  std::vector<std::string> here_;
  std::vector<std::string> tabs_;
  std::vector<std::string> windows_;
  std::vector<int> opens_;
  std::function<void()> on_tabs_;
};

// Mac NativeHistoryModel.swift:550-557: in place has no result and no
// failure bar: the page is told nothing.
TEST_F(HistoryOpenTest, OpenHereLoadsTheUrlAndAnswersNothing) {
  AddOpening(1);
  pages_.OnPageMessage(1, kOpenHere);
  EXPECT_EQ(here_, std::vector<std::string>{"http://127.0.0.1:8000/a.html"});
  EXPECT_TRUE(tabs_.empty());
  EXPECT_TRUE(posts_[1].empty());
}

// Mac :615-633: the pages in order with their titles; the answer says which
// opened, by index.
TEST_F(HistoryOpenTest, OpenTabsGivesThePagesInOrderAndAnswersWhichOpened) {
  opens_ = {0, 2};
  AddOpening(1);
  pages_.OnPageMessage(1, kOpenTabs);
  EXPECT_EQ(tabs_, std::vector<std::string>{
                       "http://127.0.0.1:8000/a.html|A;file:///tmp/b.html|;"
                       "https://localhost/c|C;"});
  EXPECT_TRUE(here_.empty());
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"history_opened","id":4,"opened":[0,2]})",
                     Last(1)));
}

TEST_F(HistoryOpenTest, NoneOpenedIsAnEmptyList) {
  AddOpening(1);
  pages_.OnPageMessage(1, kOpenTabs);
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"history_opened","id":4,"opened":[]})", Last(1)));
}

// The opener may remove the page (a tab switch that re-enters): no answer.
TEST_F(HistoryOpenTest, APageGoneDuringTheOpenIsNotAnswered) {
  AddOpening(1);
  on_tabs_ = [this] { pages_.RemovePage(1); };
  pages_.OnPageMessage(1, kOpenTabs);
  EXPECT_EQ(tabs_.size(), 1u);
  EXPECT_TRUE(posts_[1].empty());
}

// The client checks again what the page checked: Mac's safe addresses
// (HistoryTypes.swift:299-302) and at most 50 pages (NativeHistoryModel.
// swift:539). Anything else is dropped without a call or an answer.
TEST_F(HistoryOpenTest, UnsafeOrTooManyOrMalformedOpensAreDropped) {
  AddOpening(1);
  std::string fifty_one =
      R"({"v":1,"type":"history_open_tabs","id":5,"pages":[)";
  for (int i = 0; i < 51; ++i) {
    fifty_one += std::string(i ? "," : "") + R"({"url":"http://127.0.0.1/)" +
                 std::to_string(i) + R"(","title":"t"})";
  }
  fifty_one += "]}";
  const std::string bad[] = {
      R"js({"v":1,"type":"history_open_here","id":3,"url":"javascript:alert(1)"})js",
      R"({"v":1,"type":"history_open_here","id":3,"url":"chrome://settings"})",
      R"({"v":1,"type":"history_open_here","id":3,"url":"http:///nohost"})",
      R"({"v":1,"type":"history_open_here","id":3,"url":7})",
      R"({"v":1,"type":"history_open_here","id":0,"url":"http://h/"})",
      R"({"v":1,"type":"history_open_tabs","id":4,"pages":[{"url":"http://h/","title":"ok"},{"url":"ftp://h/","title":"x"}]})",
      R"({"v":1,"type":"history_open_tabs","id":4,"pages":[]})",
      R"({"v":1,"type":"history_open_tabs","id":4,"pages":[{"url":"http://h/"}]})",
      R"({"v":1,"type":"history_open_tabs","id":4,"pages":{}})",
      fifty_one,
  };
  for (const std::string& message : bad) {
    pages_.OnPageMessage(1, message);
  }
  EXPECT_TRUE(here_.empty());
  EXPECT_TRUE(tabs_.empty());
  EXPECT_TRUE(posts_[1].empty());
}

// Fifty pages are allowed.
TEST_F(HistoryOpenTest, FiftyPagesOpen) {
  AddOpening(1);
  std::string fifty = R"({"v":1,"type":"history_open_tabs","id":5,"pages":[)";
  for (int i = 0; i < 50; ++i) {
    fifty += std::string(i ? "," : "") + R"({"url":"http://127.0.0.1/)" +
             std::to_string(i) + R"(","title":"t"})";
  }
  fifty += "]}";
  pages_.OnPageMessage(1, fifty);
  EXPECT_EQ(tabs_.size(), 1u);
}

// An Incognito window never shows the page: its opens are
// dropped.
TEST_F(HistoryOpenTest, AnIncognitoWindowsPageOpensNothing) {
  AddOpening(1, /*incognito=*/true);
  pages_.OnPageMessage(1, kOpenHere);
  pages_.OnPageMessage(1, kOpenTabs);
  EXPECT_TRUE(here_.empty());
  EXPECT_TRUE(tabs_.empty());
  EXPECT_TRUE(posts_[1].empty());
}

// A page whose host cannot open anything: dropped.
TEST_F(HistoryOpenTest, APageWithoutAnOpenerOpensNothing) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kOpenHere);
  pages_.OnPageMessage(1, kOpenTabs);
  EXPECT_TRUE(posts_[1].empty());
}

// ---- Open in New Window ------------------------------------------------

constexpr char kOpenWindow[] =
    R"({"v":1,"type":"history_open_window","id":6,"urls":[)"
    R"("http://127.0.0.1:8000/a.html","file:///tmp/b.html"]})";

// Mac NativeHistoryViewController.swift:120-123: the URLs in order, in one
// new window; a void call: the page is told nothing.
TEST_F(HistoryOpenTest, OpenWindowGivesTheUrlsInOrderAndAnswersNothing) {
  AddOpening(1);
  pages_.OnPageMessage(1, kOpenWindow);
  EXPECT_EQ(windows_, std::vector<std::string>{
                          "http://127.0.0.1:8000/a.html;file:///tmp/b.html;"});
  EXPECT_TRUE(here_.empty());
  EXPECT_TRUE(tabs_.empty());
  EXPECT_TRUE(posts_[1].empty());
}

// Checked again as the page checked them (Mac NativeHistoryModel.swift:
// 559-572): safe addresses only, 1 to 50 of them; else no call.
TEST_F(HistoryOpenTest, UnsafeOrTooManyOrMalformedWindowOpensAreDropped) {
  AddOpening(1);
  std::string fifty_one =
      R"({"v":1,"type":"history_open_window","id":5,"urls":[)";
  for (int i = 0; i < 51; ++i) {
    fifty_one += std::string(i ? "," : "") + R"("http://127.0.0.1/)" +
                 std::to_string(i) + R"(")";
  }
  fifty_one += "]}";
  const std::string bad[] = {
      R"({"v":1,"type":"history_open_window","id":6,"urls":["http://h/","chrome://settings"]})",
      R"js({"v":1,"type":"history_open_window","id":6,"urls":["javascript:alert(1)"]})js",
      R"({"v":1,"type":"history_open_window","id":6,"urls":[]})",
      R"({"v":1,"type":"history_open_window","id":6,"urls":[7]})",
      R"({"v":1,"type":"history_open_window","id":6,"urls":"http://h/"})",
      R"({"v":1,"type":"history_open_window","id":6})",
      fifty_one,
  };
  for (const std::string& message : bad) {
    pages_.OnPageMessage(1, message);
  }
  EXPECT_TRUE(windows_.empty());
  EXPECT_TRUE(posts_[1].empty());
}

TEST_F(HistoryOpenTest, FiftyUrlsOpenInANewWindow) {
  AddOpening(1);
  std::string fifty = R"({"v":1,"type":"history_open_window","id":5,"urls":[)";
  for (int i = 0; i < 50; ++i) {
    fifty += std::string(i ? "," : "") + R"("http://127.0.0.1/)" +
             std::to_string(i) + R"(")";
  }
  fifty += "]}";
  pages_.OnPageMessage(1, fifty);
  EXPECT_EQ(windows_.size(), 1u);
}

// Never from an Incognito window's page; nor from a page
// whose host opens no windows.
TEST_F(HistoryOpenTest, AnIncognitoOrOpenerlessPageOpensNoWindow) {
  AddOpening(1, /*incognito=*/true);
  pages_.OnPageMessage(1, kOpenWindow);
  EXPECT_TRUE(windows_.empty());
  Add(2, "Default");
  pages_.OnPageMessage(2, kOpenWindow);
  EXPECT_TRUE(posts_[1].empty());
  EXPECT_TRUE(posts_[2].empty());
}

// Mac historyURLIsSafe (HistoryTypes.swift:299-302).
TEST(HistoryUrlIsSafeTest, FileOrHttpWithAHost) {
  EXPECT_TRUE(HistoryUrlIsSafe("file:///tmp/a.html"));
  EXPECT_TRUE(HistoryUrlIsSafe("FILE:///tmp/a.html"));
  EXPECT_TRUE(HistoryUrlIsSafe("http://127.0.0.1:8000/a.html"));
  EXPECT_TRUE(HistoryUrlIsSafe("HTTPS://Example.test/?q=1#f"));
  EXPECT_TRUE(HistoryUrlIsSafe("http://[::1]:8000/"));
  EXPECT_TRUE(HistoryUrlIsSafe("http://user:pw@h.test/"));
  EXPECT_FALSE(HistoryUrlIsSafe(""));
  EXPECT_FALSE(HistoryUrlIsSafe("http://"));
  EXPECT_FALSE(HistoryUrlIsSafe("http:///a"));
  EXPECT_FALSE(HistoryUrlIsSafe("http:h.test"));
  EXPECT_FALSE(HistoryUrlIsSafe("http://:80/"));
  EXPECT_FALSE(HistoryUrlIsSafe("https://user@/"));
  EXPECT_FALSE(HistoryUrlIsSafe("ftp://h.test/"));
  EXPECT_FALSE(HistoryUrlIsSafe("javascript:alert(1)"));
  EXPECT_FALSE(HistoryUrlIsSafe("chrome://history/"));
  EXPECT_FALSE(HistoryUrlIsSafe("1http://h/"));
  EXPECT_FALSE(HistoryUrlIsSafe("://h/"));
}

}  // namespace
}  // namespace phi_client

namespace phi_client {
namespace {

// Every number of `a` reads back as the same double from `b`. The reply is
// parsed and written again, so a whole double such as 3.0 is written as 3 and
// read as an integer: the page's JSON.parse reads both as the number 3.
bool SameNumbers(const base::Value& a, const base::Value& b) {
  if (a.is_dict() && b.is_dict()) {
    if (a.GetDict().size() != b.GetDict().size()) {
      return false;
    }
    for (const auto [key, value] : a.GetDict()) {
      const base::Value* other = b.GetDict().Find(key);
      if (!other || !SameNumbers(value, *other)) {
        return false;
      }
    }
    return true;
  }
  if (a.is_list() && b.is_list()) {
    if (a.GetList().size() != b.GetList().size()) {
      return false;
    }
    for (size_t i = 0; i < a.GetList().size(); ++i) {
      if (!SameNumbers(a.GetList()[i], b.GetList()[i])) {
        return false;
      }
    }
    return true;
  }
  if ((a.is_int() || a.is_double()) && (b.is_int() || b.is_double())) {
    return a.GetDouble() == b.GetDouble();
  }
  return a == b;
}

std::optional<base::Value> Parse(const std::string& text) {
  return base::JSONReader::Read(text, base::JSON_PARSE_RFC);
}

std::string FixtureText(const std::string& name) {
  std::ifstream file(std::filesystem::path(__FILE__).parent_path() / ".." /
                     ".." / "protocol" / "fixtures" / "client-to-history" /
                     (name + ".json"));
  std::stringstream text;
  text << file.rdbuf();
  return text.str();
}

TEST_F(HistoryPagesTest, ANumberOfTheReplyReadsBackAsTheSameDouble) {
  Add(1, "Default");
  // 13-digit milliseconds, 2^53, 0.1, 1e-7, a whole double and a negative.
  const std::string payload =
      R"({"nextCursor":"c","visits":[{"id":"9","time":1700000001234,)"
      R"("a":9007199254740992,"b":0.1,"c":1e-7,"d":3.0,"e":-2.5,)"
      R"("f":1700000001.25}]})";
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.OnHistoryReply(100, 0, payload.c_str());
  const auto reply = Parse(Last(1));
  if (!reply || !reply->is_dict()) {
    FAIL() << Last(1);
  }
  const base::Value* result = reply->GetDict().Find("result");
  ASSERT_TRUE(result);
  const auto sent = Parse(payload);
  if (!sent) {
    FAIL() << payload;
  }
  EXPECT_TRUE(SameNumbers(*sent, *result));
  // 3.0 -> 3: the number is the same, only the text has no fraction.
  EXPECT_NE(Last(1).find("\"d\":3,"), std::string::npos) << Last(1);
}

TEST_F(HistoryPagesTest, EveryReplyFixtureKeepsItsNumbers) {
  Add(1, "Default");
  int request = 100;
  for (const char* name : {"reply", "deleted", "existing", "cleared"}) {
    SCOPED_TRACE(name);
    const auto fixture = Parse(FixtureText(name));
    if (!fixture || !fixture->is_dict()) {
      FAIL() << name;
    }
    const base::Value* result = fixture->GetDict().Find("result");
    if (!result || !result->is_dict()) {
      continue;
    }
    std::string payload;
    ASSERT_TRUE(base::JSONWriter::Write(*result, &payload));
    posts_[1].clear();
    pages_.OnPageMessage(1, kVisitsQuery);
    pages_.OnHistoryReply(request++, 0, payload.c_str());
    const auto reply = Parse(Last(1));
    if (!reply || !reply->is_dict()) {
      FAIL() << Last(1);
    }
    const base::Value* written = reply->GetDict().Find("result");
    ASSERT_TRUE(written);
    EXPECT_TRUE(SameNumbers(*result, *written));
  }
}

TEST_F(HistoryPagesTest, APayloadThatDoesNotParseIsTheFailedRequestReply) {
  Add(1, "Default");
  pages_.OnPageMessage(1, kVisitsQuery);
  pages_.OnHistoryReply(100, 0, "{\"visits\":[");
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"history_reply","id":7,"status":6,"result":null})",
      Last(1)));
}

TEST_F(HistoryPagesTest, AThousandVisitsAreParsedAndWrittenQuickly) {
  Add(1, "Default");
  std::string payload = R"({"nextCursor":"","visits":[)";
  for (int i = 0; i < 1000; ++i) {
    payload += (i ? "," : "") + std::string(R"({"id":")") + std::to_string(i) +
               R"(","time":1700000001.25,"title":"Title )" + std::to_string(i) +
               R"(","url":"http://127.0.0.1/p)" + std::to_string(i) + R"("})";
  }
  payload += "]}";
  pages_.OnPageMessage(1, kVisitsQuery);
  const auto start = std::chrono::steady_clock::now();
  pages_.OnHistoryReply(100, 0, payload.c_str());
  const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(
                          std::chrono::steady_clock::now() - start)
                          .count();
  std::cerr << "history reply of 1000 visits: " << micros << " us\n";
  EXPECT_FALSE(Last(1).empty());
}

}  // namespace
}  // namespace phi_client
