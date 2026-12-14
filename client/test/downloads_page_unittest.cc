// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The client's half of the downloads page: which page's query reaches the
// backend, which answer reaches which page, the file check after an answer,
// the events, the actions, and the guard for an off-the-record Browser.

#include "client/downloads_page.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/default_browser.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

class FakeDownloadsBackend final : public ProfileDownloadsBackend {
 public:
  struct Action {
    std::string profile;
    std::string guid;
    std::string verb;
  };
  int64_t Query(const std::string& profile_ids_json) override {
    queries.push_back(profile_ids_json);
    return refuse ? 0 : next_id++;
  }
  bool Act(const std::string& profile_id,
           const std::string& guid,
           const std::string& verb) override {
    actions.push_back({profile_id, guid, verb});
    return !refuse;
  }
  std::vector<DownloadsProfile> Profiles() override { return profiles; }

  std::vector<std::string> queries;
  std::vector<Action> actions;
  std::vector<DownloadsProfile> profiles = {{"Default", "Person 1"},
                                            {"Profile 2", "Work"}};
  int64_t next_id = 100;
  bool refuse = false;
};

// Runs the work and its `done` at once, or keeps both until RunAll when
// `hold` is set (the worker has not finished yet).
struct FakeOffUi {
  bool hold = false;
  std::vector<std::pair<std::function<void()>, std::function<void()>>> held;
  OffUiThread Get() {
    return [this](std::function<void()> work, std::function<void()> done) {
      if (hold) {
        held.emplace_back(std::move(work), std::move(done));
        return;
      }
      work();
      done();
    };
  }
  void RunAll() {
    auto jobs = std::move(held);
    held.clear();
    for (auto& [work, done] : jobs) {
      work();
      done();
    }
  }
};

constexpr char kQuery[] = R"({"v":1,"type":"downloads_query","request":3,)"
                          R"("profileIds":["Default","Profile 2"]})";
constexpr char kProfiles[] =
    R"({"v":1,"type":"downloads_profiles","profiles":[)"
    R"({"id":"Default","name":"Person 1"},{"id":"Profile 2","name":"Work"}]})";
// One complete download (rule 60's keys) whose file is /dl/a.zip.
constexpr char kItem[] =
    R"({"canOpenDownload":true,"canResume":false,"canShowInFolder":true,)"
    R"("currentSpeed":0,"dangerType":0,"endTime":1700000005000,)"
    R"("fileExternallyRemoved":false,"fileNameToReportUser":"a.zip",)"
    R"("guid":"g1","insecureDownloadStatus":0,"isDangerous":false,)"
    R"("isDone":true,"isInsecure":false,"isOffTheRecord":false,)"
    R"("isPaused":false,"mimeType":"application/zip","percentComplete":100,)"
    R"("profileId":"Default","receivedBytes":10,"startTime":1700000000000,)"
    R"("state":1,"targetFilePath":"/dl/a.zip","totalBytes":10,)"
    R"("url":"http://127.0.0.1:8000/a.zip"})";

std::string Items(const std::string& item) {
  return "[" + item + "]";
}
std::string Reply(int request,
                  const std::string& items,
                  const std::string& failed) {
  return R"({"v":1,"type":"downloads_reply","request":)" +
         std::to_string(request) + R"(,"items":)" + items + R"(,"failed":)" +
         failed + "}";
}
std::string Replace(std::string text,
                    const std::string& from,
                    const std::string& to) {
  text.replace(text.find(from), from.size(), to);
  return text;
}

class DownloadsPagesTest : public testing::Test {
 protected:
  DownloadsPagesTest()
      : pages_(
            std::make_unique<DownloadsPages>(&backend_,
                                             off_ui_.Get(),
                                             [this](const std::string& path) {
                                               checked_.push_back(path);
                                               return missing_.count(path) == 0;
                                             })) {}

  void Add(DownloadsPages::PageId page, bool off_the_record = false) {
    pages_->AddPage(page, off_the_record, [this, page](const std::string& j) {
      posts_[page].push_back(j);
    });
  }
  void AddReady(DownloadsPages::PageId page, bool off_the_record = false) {
    Add(page, off_the_record);
    pages_->OnPageReady(page);
  }
  std::string Last(DownloadsPages::PageId page) {
    const auto& list = posts_[page];
    return list.empty() ? "" : list.back();
  }

  FakeDownloadsBackend backend_;
  FakeOffUi off_ui_;
  std::set<std::string> missing_;
  std::vector<std::string> checked_;
  std::unique_ptr<DownloadsPages> pages_;
  std::map<DownloadsPages::PageId, std::vector<std::string>> posts_;
};

// ---- profiles ---------------------------------------------------------------

TEST_F(DownloadsPagesTest, ReadyPostsTheProfilesReadAtThatMoment) {
  // Mac reads the profile list on appear (AllDownloadsListView.swift:93,
  // :186-189).
  Add(1);
  EXPECT_TRUE(posts_[1].empty());
  pages_->OnPageReady(1);
  EXPECT_TRUE(JsonEq(kProfiles, Last(1)));
  backend_.profiles = {{"Default", "Person 1"}};
  pages_->OnPageReady(1);
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"downloads_profiles","profiles":[)"
                     R"({"id":"Default","name":"Person 1"}]})",
                     Last(1)));
}

TEST_F(DownloadsPagesTest, ProfilesChangedReachesEveryPageThatSaidReady) {
  // AllDownloadsListView.swift:94-102: the page follows the profile list.
  AddReady(1);
  AddReady(2);
  Add(3);
  backend_.profiles = {{"Profile 2", "Work"}};
  pages_->OnProfilesChanged();
  const std::string expected =
      R"({"v":1,"type":"downloads_profiles","profiles":[)"
      R"({"id":"Profile 2","name":"Work"}]})";
  EXPECT_TRUE(JsonEq(expected, Last(1)));
  EXPECT_TRUE(JsonEq(expected, Last(2)));
  EXPECT_TRUE(posts_[3].empty());
}

// ---- queries and replies ----------------------------------------------------

TEST_F(DownloadsPagesTest,
       AQueryAsksForThePagesIdsAndOnlyThatPageGetsTheReply) {
  AddReady(1);
  AddReady(2);
  pages_->OnPageMessage(1, kQuery);
  ASSERT_EQ(backend_.queries.size(), 1u);
  EXPECT_EQ(backend_.queries[0], R"(["Default","Profile 2"])");
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), R"(["Gone"])");
  EXPECT_TRUE(JsonEq(Reply(3, Items(kItem), R"(["Gone"])"), Last(1)));
  EXPECT_EQ(posts_[2].size(), 1u);  // its profiles only
}

TEST_F(DownloadsPagesTest, RepliesThatCrossOverReachTheirOwnPages) {
  AddReady(1);
  AddReady(2);
  pages_->OnPageMessage(1, kQuery);  // backend 100
  pages_->OnPageMessage(
      2, R"({"v":1,"type":"downloads_query","request":3,"profileIds":[]})");
  pages_->OnProfileDownloadsReply(101, "[]", "[]");
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), "[]");
  EXPECT_TRUE(JsonEq(Reply(3, "[]", "[]"), Last(2)));
  EXPECT_TRUE(JsonEq(Reply(3, Items(kItem), "[]"), Last(1)));
}

TEST_F(DownloadsPagesTest, ARefusedQueryEndsAsAReplyWithEveryAskedIdFailed) {
  backend_.refuse = true;
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  EXPECT_TRUE(JsonEq(Reply(3, "[]", R"(["Default","Profile 2"])"), Last(1)));
}

TEST_F(DownloadsPagesTest, AnUnreadableReplyNamesEveryAskedIdFailed) {
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, "{", "[]");
  EXPECT_TRUE(JsonEq(Reply(3, "[]", R"(["Default","Profile 2"])"), Last(1)));
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(101, "[]", nullptr);
  EXPECT_TRUE(JsonEq(Reply(3, "[]", R"(["Default","Profile 2"])"), Last(1)));
}

TEST_F(DownloadsPagesTest, ALateReplyForARemovedPagePostsNothing) {
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->RemovePage(1);
  EXPECT_FALSE(pages_->HasPage(1));
  const size_t before = posts_[1].size();
  pages_->OnProfileDownloadsReply(100, "[]", "[]");
  EXPECT_EQ(posts_[1].size(), before);
}

TEST_F(DownloadsPagesTest, AReplyAskedBeforeAReloadIsDropped) {
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnPageReady(1);
  const size_t before = posts_[1].size();
  pages_->OnProfileDownloadsReply(100, "[]", "[]");
  EXPECT_EQ(posts_[1].size(), before);
}

TEST_F(DownloadsPagesTest, AnUnknownRequestPostsNothing) {
  AddReady(1);
  pages_->OnProfileDownloadsReply(55, "[]", "[]");
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, "[]", "[]");
  const size_t before = posts_[1].size();
  pages_->OnProfileDownloadsReply(100, "[]", "[]");  // answered once only
  EXPECT_EQ(posts_[1].size(), before);
}

// ---- the file check (DownloadsManager.swift:423-446) ------------------------

TEST_F(DownloadsPagesTest,
       AMissingCompletedFileIsAnsweredAsNotShowableNorOpenable) {
  missing_ = {"/dl/a.zip"};
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), "[]");
  EXPECT_EQ(checked_, std::vector<std::string>{"/dl/a.zip"});
  std::string item =
      Replace(kItem, R"("canOpenDownload":true)", R"("canOpenDownload":false)");
  item =
      Replace(item, R"("canShowInFolder":true)", R"("canShowInFolder":false)");
  EXPECT_TRUE(JsonEq(Reply(3, Items(item), "[]"), Last(1)));
}

TEST_F(DownloadsPagesTest, OnlyCompletedShowableFilesAreChecked) {
  // DownloadsManager.swift:426: state complete and canShowInFolder (which
  // is false for a file Chromium already knows is gone, :161).
  missing_ = {"/dl/a.zip"};
  AddReady(1);
  const std::string running = Replace(kItem, R"("state":1)", R"("state":0)");
  const std::string hidden =
      Replace(kItem, R"("canShowInFolder":true)", R"("canShowInFolder":false)");
  const std::string removed = Replace(kItem, R"("fileExternallyRemoved":false)",
                                      R"("fileExternallyRemoved":true)");
  const std::string items = "[" + running + "," + hidden + "," + removed + "]";
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, items.c_str(), "[]");
  EXPECT_TRUE(checked_.empty());
  EXPECT_TRUE(JsonEq(Reply(3, items, "[]"), Last(1)));
}

TEST_F(DownloadsPagesTest, TheReplyWaitsForTheCheckOffTheUiThread) {
  off_ui_.hold = true;
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), "[]");
  EXPECT_TRUE(checked_.empty());
  const size_t before = posts_[1].size();
  EXPECT_TRUE(JsonEq(kProfiles, Last(1)));
  off_ui_.RunAll();
  EXPECT_EQ(posts_[1].size(), before + 1);
  EXPECT_TRUE(JsonEq(Reply(3, Items(kItem), "[]"), Last(1)));
}

TEST_F(DownloadsPagesTest, ACheckThatEndsAfterThePageWentPostsNothing) {
  off_ui_.hold = true;
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), "[]");
  pages_->RemovePage(1);
  off_ui_.RunAll();
  EXPECT_TRUE(JsonEq(kProfiles, Last(1)));
}

TEST_F(DownloadsPagesTest, ACheckThatEndsAfterThePageIdCameBackPostsNothing) {
  // The id of a page that went may be used again: the old answer is not the
  // new page's, even when both pages asked with the same number.
  off_ui_.hold = true;
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), "[]");
  pages_->RemovePage(1);
  posts_[1].clear();
  AddReady(1);
  off_ui_.RunAll();
  ASSERT_EQ(posts_[1].size(), 1u);
  EXPECT_TRUE(JsonEq(kProfiles, Last(1)));
}

TEST_F(DownloadsPagesTest, AProfilesPostThatRemovesAPageReachesTheOthers) {
  // A host may close a page from inside its post.
  pages_->AddPage(1, false, [this](const std::string& json) {
    posts_[1].push_back(json);
    pages_->RemovePage(2);
  });
  AddReady(2);
  AddReady(3);
  pages_->OnPageReady(1);
  posts_[3].clear();
  pages_->OnProfilesChanged();
  EXPECT_TRUE(JsonEq(kProfiles, Last(3)));
}

TEST_F(DownloadsPagesTest, ACheckThatEndsAfterTheChannelWentDoesNothing) {
  off_ui_.hold = true;
  AddReady(1);
  pages_->OnPageMessage(1, kQuery);
  pages_->OnProfileDownloadsReply(100, Items(kItem).c_str(), "[]");
  pages_.reset();
  off_ui_.RunAll();
  EXPECT_TRUE(JsonEq(kProfiles, Last(1)));
}

// ---- events -----------------------------------------------------------------

TEST_F(DownloadsPagesTest, AnEventReachesEveryPageThatSaidReady) {
  AddReady(1);
  AddReady(2);
  Add(3);
  pages_->OnProfileDownloadEvent("Default", "g1", 0, kItem);
  const std::string expected =
      R"({"v":1,"type":"downloads_event","profileId":"Default","guid":"g1",)"
      R"("event":"created","item":)" +
      std::string(kItem) + "}";
  EXPECT_TRUE(JsonEq(expected, Last(1)));
  EXPECT_TRUE(JsonEq(expected, Last(2)));
  EXPECT_TRUE(posts_[3].empty());
}

TEST_F(DownloadsPagesTest, EveryEventHasItsName) {
  // phi_linux_shell_api.h kPhiDownloadCreated ... kPhiDownloadOpened.
  AddReady(1);
  const char* names[] = {"created",     "updated", "completed", "cancelled",
                         "interrupted", "paused",  "resumed",   "removed",
                         "destroyed",   "opened"};
  for (int32_t event = 0; event < 10; ++event) {
    const bool gone = event == 7 || event == 8;
    pages_->OnProfileDownloadEvent("Default", "g1", event, gone ? "" : kItem);
    EXPECT_NE(Last(1).find(std::string(R"("event":")") + names[event] + "\""),
              std::string::npos)
        << event;
    EXPECT_EQ(Last(1).find(R"("item":null)") != std::string::npos, gone)
        << event;
  }
}

TEST_F(DownloadsPagesTest, AnEventThatCannotBeReadIsDropped) {
  AddReady(1);
  const size_t before = posts_[1].size();
  pages_->OnProfileDownloadEvent("Default", "g1", 10, kItem);
  pages_->OnProfileDownloadEvent("Default", "g1", -1, kItem);
  pages_->OnProfileDownloadEvent("Default", "g1", 1, "");
  pages_->OnProfileDownloadEvent("Default", "g1", 1, "[1]");
  pages_->OnProfileDownloadEvent(nullptr, "g1", 1, kItem);
  pages_->OnProfileDownloadEvent("Default", nullptr, 1, kItem);
  pages_->OnProfileDownloadEvent("Default", "g1", 1, nullptr);
  EXPECT_EQ(posts_[1].size(), before);
}

// ---- actions
// ------------------------------------------------------------------

TEST_F(DownloadsPagesTest, AnActionWithAKnownVerbReachesTheBackend) {
  AddReady(1);
  const char* verbs[] = {"pause",
                         "resume",
                         "cancel",
                         "remove",
                         "open",
                         "show",
                         "validate-dangerous",
                         "validate-insecure"};
  for (const char* verb : verbs) {
    pages_->OnPageMessage(
        1, std::string(R"({"v":1,"type":"downloads_action",)") +
               R"("profileId":"Profile 2","guid":"g1","action":")" + verb +
               "\"}");
  }
  ASSERT_EQ(backend_.actions.size(), 8u);
  for (size_t i = 0; i < 8; ++i) {
    EXPECT_EQ(backend_.actions[i].profile, "Profile 2");
    EXPECT_EQ(backend_.actions[i].guid, "g1");
    EXPECT_EQ(backend_.actions[i].verb, verbs[i]);
  }
}

TEST_F(DownloadsPagesTest, AnActionOfTheWrongShapeIsDropped) {
  AddReady(1);
  const char* bad[] = {
      R"({"v":1,"type":"downloads_action","profileId":"Default","guid":"g1","action":"delete"})",
      R"({"v":1,"type":"downloads_action","profileId":"","guid":"g1","action":"open"})",
      R"({"v":1,"type":"downloads_action","profileId":"Default","guid":"","action":"open"})",
      R"({"v":1,"type":"downloads_action","guid":"g1","action":"open"})",
      R"({"v":1,"type":"downloads_action","profileId":"Default","action":"open"})",
      R"({"v":1,"type":"downloads_action","profileId":"Default","guid":"g1"})",
      R"({"v":1,"type":"downloads_action","profileId":1,"guid":"g1","action":"open"})",
      R"({"v":2,"type":"downloads_action","profileId":"Default","guid":"g1","action":"open"})",
  };
  for (const char* message : bad) {
    pages_->OnPageMessage(1, message);
  }
  EXPECT_TRUE(backend_.actions.empty());
}

TEST_F(DownloadsPagesTest, AMalformedQueryIsDropped) {
  AddReady(1);
  const char* bad[] = {
      "",
      "[]",
      R"({"v":1,"type":"downloads_query","request":3})",
      R"({"v":1,"type":"downloads_query","profileIds":[]})",
      R"({"v":1,"type":"downloads_query","request":0,"profileIds":[]})",
      R"({"v":1,"type":"downloads_query","request":1.5,"profileIds":[]})",
      R"({"v":1,"type":"downloads_query","request":"3","profileIds":[]})",
      R"({"v":1,"type":"downloads_query","request":3,"profileIds":"Default"})",
      R"({"v":1,"type":"downloads_query","request":3,"profileIds":[1]})",
      R"({"type":"downloads_query","request":3,"profileIds":[]})",
      R"({"v":1,"type":"downloads_other","request":3,"profileIds":[]})",
  };
  for (const char* message : bad) {
    pages_->OnPageMessage(1, message);
  }
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_EQ(posts_[1].size(), 1u);
}

TEST_F(DownloadsPagesTest, AMessageOfAnUnknownPageIsDropped) {
  pages_->OnPageMessage(9, kQuery);
  pages_->OnPageReady(9);
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(posts_[9].empty());
}

// ---- an off-the-record Browser's page ---------------------------------------

TEST_F(DownloadsPagesTest, AnOffTheRecordPageGetsNoProfilesNoEventsNoCalls) {
  // Linux-differs (the page is never shown in an
  // off-the-record Browser; this is the guard behind it, as the History
  // page's Incognito guard). Mac's aggregate list never takes an
  // off-the-record event either (DownloadsManager.swift:279).
  AddReady(1, /*off_the_record=*/true);
  EXPECT_TRUE(posts_[1].empty());
  pages_->OnPageMessage(1, kQuery);
  EXPECT_TRUE(backend_.queries.empty());
  EXPECT_TRUE(JsonEq(Reply(3, "[]", R"(["Default","Profile 2"])"), Last(1)));
  pages_->OnPageMessage(
      1,
      R"({"v":1,"type":"downloads_action","profileId":"Default","guid":"g1","action":"open"})");
  EXPECT_TRUE(backend_.actions.empty());
  pages_->OnProfilesChanged();
  pages_->OnProfileDownloadEvent("Default", "g1", 0, kItem);
  EXPECT_EQ(posts_[1].size(), 1u);
}

}  // namespace
}  // namespace phi_client
