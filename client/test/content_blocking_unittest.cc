// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The client's content blocking model: what it asks of the framework and
// when, and who hears of the answers.

#include "client/content_blocking.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "client/content_blocking_state.h"
#include "client/test/fake_content_blocking_backend.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Calls = std::vector<FakeContentBlockingBackend::Call>;
using Lines = std::vector<std::string>;

constexpr char kAllOff[] = R"({"blockAds":false})";
constexpr char kAdsOn[] = R"({"blockAds":true})";

class ContentBlockingTest : public testing::Test,
                            public ContentBlockingObserver {
 protected:
  ContentBlockingTest() {
    model_->SetBackend(&backend_);
    model_->AddObserver(this);
  }
  void OnContentBlockingStateChanged(const std::string& profile_id) override {
    log_.push_back("changed " + profile_id);
  }
  // Logs the answer under `name`.
  ContentBlocking::Done Log(const std::string& name) {
    return [this, name](bool ok, const std::string& text) {
      log_.push_back(name + (ok ? " ok " : " failed ") + text);
    };
  }
  void RunTasks() {
    std::vector<std::function<void()>> tasks;
    tasks.swap(tasks_);
    for (const std::function<void()>& task : tasks) {
      task();
    }
  }
  // Reads `profile_id` for the first time and forgets that it happened.
  void Known(const std::string& profile_id, const char* json = kAllOff) {
    model_->State(profile_id);
    model_->OnReply(backend_.next_id - 1, true, json);
    backend_.calls.clear();
    backend_.next_id = 100;
    log_.clear();
  }

  // Asks for one change of each kind.
  void ChangeAll() {
    model_->SetCategory("Default", ContentBlockingCategory::kCookieBanners,
                        true, Log("category"));
    model_->SetList("Default", "easylist", false, Log("list"));
    model_->AddCustomList("Default", "Mine", "", "||ads.test^", Log("add"));
    model_->RemoveCustomList("Default", "custom-1", Log("remove"));
    model_->DownloadLists("Default", {"easylist", "a\"b"}, Log("download"));
  }

  FakeContentBlockingBackend backend_;
  std::vector<std::function<void()>> tasks_;
  std::unique_ptr<ContentBlocking> model_ =
      std::make_unique<ContentBlocking>([this](std::function<void()> task) {
        tasks_.push_back(std::move(task));
      });
  Lines log_;
};

TEST_F(ContentBlockingTest, AsksNothingUntilAStateIsAskedFor) {
  model_->OnChanged("Default");
  RunTasks();
  EXPECT_EQ(backend_.calls, Calls());

  EXPECT_EQ(model_->State("Default"), nullptr);
  EXPECT_EQ(backend_.calls, (Calls{{"read", "Default"}}));
  // Asked again before and after the answer: still the one read.
  EXPECT_EQ(model_->State("Default"), nullptr);
  model_->OnReply(100, true, kAdsOn);
  ASSERT_NE(model_->State("Default"), nullptr);
  EXPECT_TRUE(model_->State("Default")->block_ads);
  EXPECT_EQ(backend_.calls.size(), 1u);
  EXPECT_EQ(log_, (Lines{"changed Default"}));
}

TEST_F(ContentBlockingTest, AChangeOfAnotherProfileNobodyAskedForReadsNothing) {
  Known("Default");
  model_->OnChanged("Profile 1");
  model_->OnChanged(nullptr);
  EXPECT_EQ(backend_.calls, Calls());
}

TEST_F(ContentBlockingTest, AChangeReadsTheProfileAgain) {
  Known("Default");
  model_->OnChanged("Default");
  EXPECT_EQ(backend_.calls, (Calls{{"read", "Default"}}));
  model_->OnReply(100, true, kAdsOn);
  EXPECT_TRUE(model_->State("Default")->block_ads);
  EXPECT_EQ(log_, (Lines{"changed Default"}));
}

TEST_F(ContentBlockingTest, ChangesDuringAReadGiveExactlyOneMoreRead) {
  Known("Default");
  model_->OnChanged("Default");
  model_->OnChanged("Default");
  model_->OnChanged("Default");
  EXPECT_EQ(backend_.calls.size(), 1u);
  model_->OnReply(100, true, kAllOff);
  EXPECT_EQ(backend_.calls.size(), 2u);
  model_->OnReply(101, true, kAllOff);
  EXPECT_EQ(backend_.calls.size(), 2u);
  // A read that failed is followed by the one more as well.
  model_->OnChanged("Default");
  model_->OnChanged("Default");
  model_->OnReply(102, false, "unknown profile");
  EXPECT_EQ(backend_.calls.size(), 4u);
}

TEST_F(ContentBlockingTest, TwoProfilesDoNotDisturbEachOther) {
  model_->State("Default");
  model_->State("Profile 1");
  EXPECT_EQ(backend_.calls,
            (Calls{{"read", "Default"}, {"read", "Profile 1"}}));
  // Answered the other way round, with a change of one in between.
  model_->OnReply(101, true, kAdsOn);
  model_->OnChanged("Default");
  EXPECT_EQ(backend_.calls.size(), 2u);
  EXPECT_EQ(model_->State("Default"), nullptr);
  EXPECT_TRUE(model_->State("Profile 1")->block_ads);
  model_->OnReply(100, true, kAllOff);
  EXPECT_FALSE(model_->State("Default")->block_ads);
  EXPECT_EQ(
      backend_.calls,
      (Calls{{"read", "Default"}, {"read", "Profile 1"}, {"read", "Default"}}));
  EXPECT_EQ(log_, (Lines{"changed Profile 1", "changed Default"}));
}

TEST_F(ContentBlockingTest, ObserversHearNothingOfAnEqualState) {
  Known("Default", kAdsOn);
  model_->Refresh("Default", Log("refresh"));
  model_->OnReply(100, true, R"({"blockAds":true,"sessionBlockedCount":9})");
  EXPECT_EQ(log_, (Lines{"refresh ok "}));
}

TEST_F(ContentBlockingTest, ObserversHearOfADownloadThatOnlyMovedOn) {
  Known("Default",
        R"({"lists":[{"id":"a","downloading":true,"downloadedBytes":1}]})");
  model_->OnChanged("Default");
  model_->OnReply(
      100, true,
      R"({"lists":[{"id":"a","downloading":true,"downloadedBytes":2}]})");
  EXPECT_EQ(log_, (Lines{"changed Default"}));
}

TEST_F(ContentBlockingTest, ObserversHearBeforeTheOneWhoAsked) {
  Known("Default");
  model_->Refresh("Default", Log("refresh"));
  model_->OnReply(100, true, kAdsOn);
  EXPECT_EQ(log_, (Lines{"changed Default", "refresh ok "}));
}

// The read on its way began before the ask: its answer may be older than
// what the asker wants to see.
TEST_F(ContentBlockingTest, ARefreshDuringAReadHearsOfTheNextOne) {
  Known("Default");
  model_->Refresh("Default", Log("first"));
  model_->Refresh("Default", Log("second"));
  model_->Refresh("Default", Log("third"));
  model_->OnReply(100, true, kAllOff);
  EXPECT_EQ(log_, (Lines{"first ok "}));
  model_->OnReply(101, true, kAllOff);
  EXPECT_EQ(log_, (Lines{"first ok ", "second ok ", "third ok "}));
  EXPECT_EQ(backend_.calls.size(), 2u);
}

TEST_F(ContentBlockingTest, AFailedReadLeavesTheStateAsItWas) {
  Known("Default", kAdsOn);
  model_->Refresh("Default", Log("refused"));
  model_->OnReply(100, false, "unknown profile");
  model_->Refresh("Default", Log("garbled"));
  model_->OnReply(101, true, "not json");
  model_->Refresh("Default", Log("empty"));
  model_->OnReply(102, true, nullptr);
  EXPECT_TRUE(model_->State("Default")->block_ads);
  EXPECT_EQ(log_,
            (Lines{"refused failed unknown profile",
                   "garbled failed unreadable", "empty failed unreadable"}));
}

// A page asks for the state each time it draws: after a first read that
// failed that must not become a read per drawing.
TEST_F(ContentBlockingTest, AFailedFirstReadIsNotRepeatedByAsking) {
  model_->State("Default");
  model_->OnReply(100, false, "unknown profile");
  EXPECT_EQ(model_->State("Default"), nullptr);
  EXPECT_EQ(backend_.calls.size(), 1u);
  model_->Refresh("Default");
  model_->OnReply(101, true, kAdsOn);
  EXPECT_TRUE(model_->State("Default")->block_ads);
}

TEST_F(ContentBlockingTest, AReadTheFrameworkDidNotStartFailsFromATask) {
  backend_.refuse = true;
  model_->Refresh("Default", Log("refresh"));
  EXPECT_EQ(log_, Lines());
  RunTasks();
  EXPECT_EQ(log_, (Lines{"refresh failed unavailable"}));
  // Nothing is waited for: the next read starts at once.
  backend_.refuse = false;
  model_->OnChanged("Default");
  EXPECT_EQ(backend_.calls.size(), 2u);
}

TEST_F(ContentBlockingTest, EachChangeIsTheFrameworksCall) {
  Known("Default");
  ChangeAll();
  model_->SetCategory("Profile 1", ContentBlockingCategory::kAds, false);
  model_->SetCategory("Profile 1", ContentBlockingCategory::kTrackers, true);
  model_->SetList("Profile 1", "easylist", true);
  model_->AddCustomList("Profile 1", "Far", "http://127.0.0.1/l.txt", "");
  EXPECT_EQ(backend_.calls,
            (Calls{{"category", "Default", "cookie banners", "on"},
                   {"list", "Default", "easylist", "off"},
                   {"add", "Default", "Mine", "", "||ads.test^"},
                   {"remove", "Default", "custom-1"},
                   {"download", "Default", R"(["easylist","a\"b"])"},
                   {"category", "Profile 1", "ads", "off"},
                   {"category", "Profile 1", "trackers", "on"},
                   {"list", "Profile 1", "easylist", "on"},
                   {"add", "Profile 1", "Far", "http://127.0.0.1/l.txt", ""}}));
  EXPECT_EQ(log_, Lines());
}

TEST_F(ContentBlockingTest, EachAnswerReachesTheOneWhoAskedOnce) {
  Known("Default");
  ChangeAll();
  // Not in the order of the requests.
  model_->OnReply(104, false, "no downloadable list");
  model_->OnReply(102, true, "custom-2");
  model_->OnReply(100, true, "");
  model_->OnReply(101, false, "unknown list");
  model_->OnReply(103, true, nullptr);
  const Lines told = {"download failed no downloadable list", "add ok custom-2",
                      "category ok ", "list failed unknown list", "remove ok "};
  EXPECT_EQ(log_, told);
  model_->OnReply(102, true, "custom-2");
  EXPECT_EQ(log_, told);
}

TEST_F(ContentBlockingTest, AReadFollowsAChangeAcceptedOrRefused) {
  Known("Default");
  model_->SetCategory("Default", ContentBlockingCategory::kAds, true);
  EXPECT_EQ(backend_.calls.size(), 1u);
  EXPECT_FALSE(model_->State("Default")->block_ads);  // No guess ahead.
  model_->OnReply(100, true, "");
  ASSERT_EQ(backend_.calls.size(), 2u);
  EXPECT_EQ(backend_.calls[1], (Calls::value_type{"read", "Default"}));
  model_->OnReply(101, true, kAdsOn);
  EXPECT_TRUE(model_->State("Default")->block_ads);

  model_->SetList("Default", "nothing", true);
  model_->OnReply(102, false, "unknown list");
  ASSERT_EQ(backend_.calls.size(), 4u);
  EXPECT_EQ(backend_.calls[3], (Calls::value_type{"read", "Default"}));
  EXPECT_EQ(log_, (Lines{"changed Default"}));
}

TEST_F(ContentBlockingTest, AnAnswerDuringAReadGivesOneMoreRead) {
  Known("Default");
  model_->Refresh("Default");
  model_->SetCategory("Default", ContentBlockingCategory::kAds, true);
  model_->SetCategory("Default", ContentBlockingCategory::kTrackers, true);
  model_->OnReply(101, true, "");
  model_->OnReply(102, true, "");
  model_->OnChanged("Default");
  EXPECT_EQ(backend_.calls.size(), 3u);
  model_->OnReply(100, true, kAllOff);
  EXPECT_EQ(backend_.calls.size(), 4u);
  model_->OnReply(103, true, kAdsOn);
  EXPECT_EQ(backend_.calls.size(), 4u);
  EXPECT_TRUE(model_->State("Default")->block_ads);
}

// A change of a profile whose state was never read makes it one to follow.
TEST_F(ContentBlockingTest, AChangeBeforeAnyReadIsFollowedByTheFirst) {
  model_->DownloadLists("Default", {"easylist"});
  model_->OnReply(100, true, "");
  EXPECT_EQ(backend_.calls.size(), 2u);
  model_->OnReply(101, true, kAllOff);
  EXPECT_NE(model_->State("Default"), nullptr);
}

TEST_F(ContentBlockingTest, AChangeTheFrameworkDidNotStartFailsFromATask) {
  Known("Default");
  backend_.refuse = true;
  ChangeAll();
  EXPECT_EQ(backend_.calls.size(), 5u);
  EXPECT_EQ(log_, Lines());
  RunTasks();
  EXPECT_EQ(log_,
            (Lines{"category failed unavailable", "list failed unavailable",
                   "add failed unavailable", "remove failed unavailable",
                   "download failed unavailable"}));
  // No reply is waited for and nothing is read.
  model_->OnReply(0, true, "");
  EXPECT_EQ(backend_.calls.size(), 5u);
  EXPECT_EQ(log_.size(), 5u);
}

TEST_F(ContentBlockingTest, ACompletionMayAskForMore) {
  Known("Default");
  model_->AddCustomList("Default", "Mine", "", "||ads.test^",
                        [this](bool, const std::string& id) {
                          model_->SetList("Default", id, false, Log("untick"));
                          model_->RemoveObserver(this);
                        });
  model_->OnReply(100, true, "custom-2");
  EXPECT_EQ(backend_.calls[1], (Calls::value_type{"read", "Default"}));
  EXPECT_EQ(backend_.calls[2],
            (Calls::value_type{"list", "Default", "custom-2", "off"}));
  model_->OnReply(102, true, "");
  EXPECT_EQ(log_, (Lines{"untick ok "}));
}

TEST_F(ContentBlockingTest, AReplyToAnUnknownRequestIsIgnored) {
  model_->State("Default");
  model_->OnReply(7, true, kAdsOn);
  model_->OnReply(0, true, kAdsOn);
  EXPECT_EQ(model_->State("Default"), nullptr);
  model_->OnReply(100, true, kAllOff);
  // The same answer twice: the second is of no request.
  model_->OnReply(100, true, kAdsOn);
  EXPECT_FALSE(model_->State("Default")->block_ads);
  EXPECT_EQ(backend_.calls.size(), 1u);
}

TEST_F(ContentBlockingTest, ARemovedObserverHearsNothingEvenInTheSameRound) {
  struct Remover : ContentBlockingObserver {
    explicit Remover(ContentBlocking* model) : model(model) {}
    void OnContentBlockingStateChanged(const std::string&) override {
      ++heard;
      model->RemoveObserver(this);
      if (next) {
        model->RemoveObserver(next);
      }
    }
    ContentBlocking* const model;
    Remover* next = nullptr;
    int heard = 0;
  };
  Remover first(model_.get());
  Remover second(model_.get());
  first.next = &second;
  model_->AddObserver(&first);
  model_->AddObserver(&second);
  model_->State("Default");
  model_->OnReply(100, true, kAllOff);
  model_->Refresh("Default");
  model_->OnReply(101, true, kAdsOn);
  EXPECT_EQ(first.heard, 1);
  EXPECT_EQ(second.heard, 0);
  EXPECT_EQ(log_, (Lines{"changed Default", "changed Default"}));
}

TEST_F(ContentBlockingTest, WithoutABackendEveryRequestFails) {
  model_->SetBackend(nullptr);
  EXPECT_EQ(model_->State("Default"), nullptr);
  model_->Refresh("Default", Log("refresh"));
  ChangeAll();
  EXPECT_EQ(log_, Lines());
  RunTasks();
  EXPECT_EQ(
      log_,
      (Lines{"refresh failed unavailable", "category failed unavailable",
             "list failed unavailable", "add failed unavailable",
             "remove failed unavailable", "download failed unavailable"}));
}

TEST_F(ContentBlockingTest, AChangeAfterTheBackendIsGoneReadsNothing) {
  Known("Default", kAdsOn);
  model_->SetBackend(nullptr);
  model_->OnChanged("Default");
  EXPECT_EQ(backend_.calls, Calls());
  EXPECT_TRUE(model_->State("Default")->block_ads);
}

// The pages may be there before the framework is.
TEST_F(ContentBlockingTest, AStateAskedForBeforeTheBackendCameIsReadLater) {
  model_->SetBackend(nullptr);
  model_->State("Default");
  model_->Refresh("Default");
  model_->SetBackend(&backend_);
  EXPECT_EQ(backend_.calls, Calls());
  model_->State("Default");
  EXPECT_EQ(backend_.calls, (Calls{{"read", "Default"}}));
}

TEST_F(ContentBlockingTest, TheSameBackendAgainForgetsNothing) {
  model_->State("Default");
  model_->SetBackend(&backend_);
  model_->OnReply(100, true, kAdsOn);
  EXPECT_NE(model_->State("Default"), nullptr);
}

TEST_F(ContentBlockingTest, WhatAnEarlierBackendWasAskedIsForgotten) {
  Known("Default");
  model_->Refresh("Default", Log("old"));
  model_->Refresh("Default", Log("old, waiting"));
  FakeContentBlockingBackend other;
  model_->SetBackend(&other);
  model_->OnReply(100, true, kAdsOn);
  EXPECT_FALSE(model_->State("Default")->block_ads);
  // And it does not count as a read on its way.
  model_->Refresh("Default", Log("new"));
  EXPECT_EQ(other.calls, (Calls{{"read", "Default"}}));
  model_->OnReply(100, true, kAdsOn);
  EXPECT_TRUE(model_->State("Default")->block_ads);
  EXPECT_EQ(other.calls.size(), 1u);
  EXPECT_EQ(log_, (Lines{"changed Default", "new ok "}));
}

// Its answer will not come, so the next ask reads from the new one.
TEST_F(ContentBlockingTest, AFirstReadLostWithItsBackendIsStartedAgain) {
  model_->State("Default");
  FakeContentBlockingBackend other;
  model_->SetBackend(&other);
  EXPECT_EQ(model_->State("Default"), nullptr);
  EXPECT_EQ(other.calls, (Calls{{"read", "Default"}}));
  model_->OnReply(100, true, kAdsOn);
  EXPECT_NE(model_->State("Default"), nullptr);
}

TEST_F(ContentBlockingTest, ATaskThatRunsAfterTheModelIsGoneTellsNobody) {
  backend_.refuse = true;
  model_->Refresh("Default", Log("refresh"));
  model_.reset();
  RunTasks();
  EXPECT_EQ(log_, Lines());
}

// --- A download shown from the request on ---------------------------------

// One profile whose list is not on disk; the last download failed.
constexpr char kFailedList[] =
    R"({"lists":[{"id":"easylist","lastError":"http 500"},{"id":"other"}]})";
constexpr char kFetchingList[] =
    R"({"lists":[{"id":"easylist","downloading":true},{"id":"other"}]})";
constexpr char kListOnDisk[] =
    R"({"lists":[{"id":"easylist","available":true},{"id":"other"}]})";

class ContentBlockingDownloadTest : public ContentBlockingTest {
 protected:
  ContentBlockingDownloadTest() { Known("Default", kFailedList); }
  // What an observer that looks at the state is shown, as
  // "<downloading lists>|<errors>".
  void OnContentBlockingStateChanged(const std::string& profile_id) override {
    log_.push_back(Shown(profile_id));
  }
  std::string Shown(const std::string& profile_id = "Default") {
    const ContentBlockingState* state = model_->State(profile_id);
    if (!state) {
      return "none";
    }
    std::string downloading;
    std::string errors;
    for (const ContentBlockingList& list : state->lists) {
      downloading += list.downloading ? list.id + " " : "";
      errors += list.last_error;
    }
    return downloading + "|" + errors;
  }
};

TEST_F(ContentBlockingDownloadTest, IsShownFromTheRequestWithoutItsOldError) {
  model_->DownloadLists("Default", {"easylist", "unknown"});
  EXPECT_EQ(Shown(), "easylist |");
  EXPECT_EQ(log_, (Lines{"easylist |"}));
}

// The framework fetches: it says so in the read after its answer, and the
// list is shown as downloading without a break until the fetch ends.
TEST_F(ContentBlockingDownloadTest, ThatRunsIsShownUntilTheFetchEnds) {
  model_->DownloadLists("Default", {"easylist"});
  model_->OnReply(100, true, "");
  EXPECT_EQ(Shown(), "easylist |");
  model_->OnReply(101, true, kFetchingList);
  EXPECT_EQ(Shown(), "easylist |");
  model_->OnChanged("Default");
  model_->OnReply(102, true, kListOnDisk);
  EXPECT_EQ(log_, (Lines{"easylist |", "|"}));
}

TEST_F(ContentBlockingDownloadTest, ThatFailsShowsTheNewError) {
  model_->DownloadLists("Default", {"easylist"});
  model_->OnReply(100, true, "");
  model_->OnReply(101, true, kFetchingList);
  model_->OnChanged("Default");
  model_->OnReply(102, true,
                  R"({"lists":[{"id":"easylist",)"
                  R"("lastError":"http 404"},{"id":"other"}]})");
  EXPECT_EQ(log_, (Lines{"easylist |", "|http 404"}));
}

// The framework accepts a download it then skips, shortly after a failed
// one: nothing of its state changes, and still the wait has to end.
TEST_F(ContentBlockingDownloadTest, ThatIsSkippedEndsWithTheOldError) {
  model_->DownloadLists("Default", {"easylist"});
  model_->OnReply(100, true, "");
  model_->OnReply(101, true, kFailedList);
  EXPECT_EQ(log_, (Lines{"easylist |", "|http 500"}));
}

TEST_F(ContentBlockingDownloadTest, ThatIsRefusedEndsWithTheOldError) {
  model_->DownloadLists("Default", {"easylist"}, Log("download"));
  model_->OnReply(100, false, "no downloadable list");
  model_->OnReply(101, true, kFailedList);
  EXPECT_EQ(log_, (Lines{"easylist |", "download failed no downloadable list",
                         "|http 500"}));
}

TEST_F(ContentBlockingDownloadTest, ThatDidNotStartEndsFromATask) {
  backend_.refuse = true;
  model_->DownloadLists("Default", {"easylist"}, Log("download"));
  EXPECT_EQ(log_, (Lines{"easylist |"}));
  RunTasks();
  EXPECT_EQ(log_,
            (Lines{"easylist |", "|http 500", "download failed unavailable"}));
}

// Whatever becomes of the read after the answer, nothing stays downloading.
TEST_F(ContentBlockingDownloadTest, EndsWhenTheReadAfterItsAnswerFails) {
  model_->DownloadLists("Default", {"easylist"});
  model_->OnReply(100, true, "");
  model_->OnReply(101, false, "unknown profile");
  EXPECT_EQ(log_, (Lines{"easylist |", "|http 500"}));
  model_->DownloadLists("Default", {"easylist"});
  model_->OnReply(102, true, "");
  model_->OnReply(103, true, "not json");
  EXPECT_EQ(Shown(), "|http 500");
}

TEST_F(ContentBlockingDownloadTest, EndsWhenTheReadAfterItsAnswerDidNotStart) {
  model_->DownloadLists("Default", {"easylist"});
  backend_.refuse = true;
  model_->OnReply(100, true, "");
  EXPECT_EQ(log_, (Lines{"easylist |"}));
  RunTasks();
  EXPECT_EQ(log_, (Lines{"easylist |", "|http 500"}));
}

// A read that began before the answer may show the lists as they were
// before the download began: it does not end what is shown.
TEST_F(ContentBlockingDownloadTest, IsNotEndedByAReadThatBeganBeforeTheAnswer) {
  model_->DownloadLists("Default", {"easylist"});
  model_->OnChanged("Default");             // 101
  model_->OnReply(100, true, "");           // Wants one more read.
  model_->OnReply(101, true, kFailedList);  // 102 begins.
  EXPECT_EQ(Shown(), "easylist |");
  model_->OnReply(102, true, kListOnDisk);
  EXPECT_EQ(log_, (Lines{"easylist |", "|"}));
}

TEST_F(ContentBlockingDownloadTest, TwoDownloadsEndEachWithItsOwnAnswer) {
  model_->DownloadLists("Default", {"easylist"});
  model_->DownloadLists("Default", {"other"});
  EXPECT_EQ(Shown(), "easylist other |");
  model_->OnReply(101, false, "no downloadable list");
  model_->OnReply(102, true, kFailedList);
  EXPECT_EQ(Shown(), "easylist |");
  model_->OnReply(100, true, "");
  model_->OnReply(103, true, kFailedList);
  EXPECT_EQ(log_, (Lines{"easylist |", "easylist other |", "easylist |",
                         "|http 500"}));
}

TEST_F(ContentBlockingDownloadTest, EndsFromATaskWhenItsBackendGoes) {
  model_->DownloadLists("Default", {"easylist"});
  model_->SetBackend(nullptr);
  RunTasks();
  EXPECT_EQ(log_, (Lines{"easylist |", "|http 500"}));
}

// A refused download is not a look at the profile: the first ask still reads.
TEST_F(ContentBlockingDownloadTest, OfAProfileNeverReadMarksNothing) {
  backend_.refuse = true;
  model_->DownloadLists("Profile 1", {"easylist"});
  RunTasks();
  EXPECT_EQ(log_, Lines());
  backend_.refuse = false;
  EXPECT_EQ(Shown("Profile 1"), "none");
  EXPECT_EQ(backend_.calls.back(), (Calls::value_type{"read", "Profile 1"}));
}

}  // namespace
}  // namespace phi_client
