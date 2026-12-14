// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The drive table: which user tab an agent drives, the user's
// take-back, and the time limits, over a fake framework whose clock and
// delayed tasks the test drives (no sleeping). Expected behaviour is Mac's
// AgentUserSpaceDriveRegistry.swift (REG) at f616b194; the line each test
// follows is named on it.

#include "client/agent_drive_table.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Tabs = std::vector<int32_t>;

constexpr int64_t kSecond = 1000;
constexpr int64_t kMinute = 60 * kSecond;

// The framework and the process as the table sees them: the pushes of the
// reclaimed set are recorded, delayed tasks wait for the test's clock.
class FakePort : public AgentDriveTablePort {
 public:
  void SetUserReclaimedTabs(const Tabs& tabs) override {
    Tabs sorted = tabs;
    std::sort(sorted.begin(), sorted.end());
    pushes.push_back(sorted);
  }
  bool PostDelayed(int delay_ms, std::function<void()> task) override {
    ++posted;
    if (!post_ok) {
      return false;
    }
    tasks.push_back({now + delay_ms, seq++, std::move(task)});
    return true;
  }
  int64_t NowMs() override { return now; }
  void Log(const std::string& line) override { logs.push_back(line); }

  // Moves the clock to `to`, running every task that falls due on the way,
  // each at its own time.
  void RunUntil(int64_t to) {
    for (;;) {
      auto due = std::min_element(
          tasks.begin(), tasks.end(), [](const Task& a, const Task& b) {
            return a.at != b.at ? a.at < b.at : a.seq < b.seq;
          });
      if (due == tasks.end() || due->at > to) {
        break;
      }
      Task task = std::move(*due);
      tasks.erase(due);
      now = std::max(now, task.at);
      task.run();
    }
    now = to;
  }
  void Advance(int64_t ms) { RunUntil(now + ms); }
  // The clock jumps without the tasks running (a suspended machine): they
  // run late, at the new time.
  void Jump(int64_t ms) {
    now += ms;
    for (Task& task : tasks) {
      task.at = std::min(task.at, now);
    }
  }

  struct Task {
    int64_t at;
    int seq;
    std::function<void()> run;
  };
  std::vector<Tabs> pushes;
  std::vector<Task> tasks;
  std::vector<std::string> logs;
  int64_t now = 100000;
  int seq = 0;
  int posted = 0;
  bool post_ok = true;
};

class AgentDriveTableTest : public testing::Test {
 protected:
  static int64_t SweepInterval() { return AgentDriveTable::kSweepIntervalMs; }

  AgentDriveTableTest() {
    table_->SetOnChanged([this](int32_t tab) { changed_.push_back(tab); });
  }

  FakePort port_;
  std::unique_ptr<AgentDriveTable> table_ =
      std::make_unique<AgentDriveTable>(port_);
  std::vector<int32_t> changed_;
};

// REG:117-144: a session's first drive arms the mask on that tab.
TEST_F(AgentDriveTableTest, ADriveArmsTheTab) {
  table_->OnDrove(7, 1, 100);

  EXPECT_TRUE(table_->IsDriven(7));
  EXPECT_TRUE(table_->HasHold(7));
  EXPECT_FALSE(table_->IsReclaimed(7));
  EXPECT_FALSE(table_->IsDriven(8));
  EXPECT_EQ(changed_, Tabs{7});
}

// REG:192-208, phi_framework_api.h:522-526: reading is not claiming.
TEST_F(AgentDriveTableTest, AnObservationWithNoDriveArmsNothing) {
  table_->OnObserved(7, 1, 100);

  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_TRUE(changed_.empty());
  EXPECT_TRUE(port_.tasks.empty());
}

// REG:211-217: the session's real close event drops its hold.
TEST_F(AgentDriveTableTest, AStopDropsTheSessionsHold) {
  table_->OnDrove(7, 1, 100);
  changed_.clear();

  table_->OnStopped(7, 100);

  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_EQ(changed_, Tabs{7});
}

// REG:212: a stop names a session; one with no hold changes nothing, also
// when it names a held tab (Windows phi_agent_drive_registry.cc:66-75).
TEST_F(AgentDriveTableTest, AStopBeforeAnyDriveChangesNothing) {
  table_->OnStopped(7, 100);
  table_->OnDrove(7, 1, 200);
  changed_.clear();
  table_->OnStopped(7, 100);

  EXPECT_TRUE(table_->IsDriven(7));
  EXPECT_TRUE(changed_.empty());
  EXPECT_TRUE(port_.pushes.empty());
}

// REG:212: the stop drops the hold where the session is NOW, whatever tab
// the report names (it may have moved since).
TEST_F(AgentDriveTableTest, AStopDropsTheHoldWhereverTheSessionMoved) {
  table_->OnDrove(7, 1, 100);
  table_->OnDrove(8, 1, 100);

  table_->OnStopped(7, 100);

  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->HasHold(8));
}

// REG:123-132: one session holds one tab; naming another tab moves it, in
// one turn.
TEST_F(AgentDriveTableTest, TheSameSessionOnASecondTabMovesItsHold) {
  table_->OnDrove(7, 1, 100);
  changed_.clear();

  table_->OnDrove(8, 1, 100);

  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_TRUE(table_->IsDriven(8));
  std::sort(changed_.begin(), changed_.end());
  EXPECT_EQ(changed_, (Tabs{7, 8}));
}

// REG:326-332: two drivers on one tab; the mask goes with the last.
TEST_F(AgentDriveTableTest, TwoSessionsOnOneTabUnmaskWithTheLast) {
  table_->OnDrove(7, 1, 100);
  table_->OnDrove(7, 1, 200);
  changed_.clear();

  table_->OnStopped(7, 100);
  EXPECT_TRUE(table_->IsDriven(7));
  EXPECT_TRUE(changed_.empty());

  table_->OnStopped(7, 200);
  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_EQ(changed_, Tabs{7});
}

// A repeated drive (the framework re-arms once a second) is no change.
TEST_F(AgentDriveTableTest, ARepeatedDriveIsNoChange) {
  table_->OnDrove(7, 1, 100);
  table_->OnDrove(7, 1, 100);

  EXPECT_EQ(changed_, Tabs{7});
}

// Ids the framework never gives (phi_ids.h TabId: a positive int32).
TEST_F(AgentDriveTableTest, ATabIdOutsideTheFrameworksRangeIsIgnored) {
  table_->OnDrove(0, 1, 100);
  table_->OnDrove(-3, 1, 101);
  table_->OnDrove(int64_t{1} << 40, 1, 102);

  EXPECT_TRUE(changed_.empty());
  EXPECT_FALSE(table_->HasHold(0));
}

// REG:65, :370-375 (`now - lastSeen > idleTimeout`, so not yet at exactly
// 30 s), checked every 2 s (REG:71): a hold nothing refreshed goes between
// 30 and 32 s. A management verb's hold has no stop at all
// (phi_framework_api.h:1808-1810): this is how its mask goes.
TEST_F(AgentDriveTableTest, AnUnrefreshedHoldGoesAtTheFirstCheckAfter30s) {
  table_->OnDrove(7, 1, 100);
  changed_.clear();

  port_.Advance(30 * kSecond);
  EXPECT_TRUE(table_->IsDriven(7));
  EXPECT_TRUE(changed_.empty());

  port_.Advance(2 * kSecond);
  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_EQ(changed_, Tabs{7});
}

// REG:197-207: an observation keeps the hold alive across an agent's
// thinking time.
TEST_F(AgentDriveTableTest, AnObservationRefreshesTheHold) {
  table_->OnDrove(7, 1, 100);
  port_.Advance(20 * kSecond);
  table_->OnObserved(7, 1, 100);

  port_.Advance(30 * kSecond);  // 50 s after the drive, 30 after the read.
  EXPECT_TRUE(table_->IsDriven(7));
  port_.Advance(2 * kSecond);
  EXPECT_FALSE(table_->IsDriven(7));
}

// REG:197-207: the observation refreshes every hold on the tab, also one
// filed under another session.
TEST_F(AgentDriveTableTest, AnObservationRefreshesEveryHoldOnTheTab) {
  table_->OnDrove(7, 1, 100);
  port_.Advance(20 * kSecond);
  table_->OnObserved(7, 1, 555);

  port_.Advance(30 * kSecond);
  EXPECT_TRUE(table_->IsDriven(7));
}

// REG:344-361: the check runs only while there is a hold or a take-back;
// an empty table has nothing queued that does anything.
TEST_F(AgentDriveTableTest, TheCheckRunsOnlyWhileTheTableHasSomething) {
  table_->OnObserved(7, 1, 100);
  EXPECT_EQ(port_.posted, 0);

  table_->OnDrove(7, 1, 100);
  EXPECT_EQ(port_.posted, 1);
  table_->OnDrove(8, 1, 200);
  EXPECT_EQ(port_.posted, 1);  // One check for the whole table.

  table_->OnStopped(7, 100);
  table_->OnStopped(8, 200);
  const int posted = port_.posted;
  port_.Advance(10 * kMinute);
  EXPECT_EQ(port_.posted, posted);  // The check stopped with the table.
  EXPECT_TRUE(port_.tasks.empty());

  table_->OnDrove(9, 1, 300);  // And starts again with it.
  EXPECT_EQ(port_.posted, posted + 1);
  port_.Advance(32 * kSecond);
  EXPECT_FALSE(table_->IsDriven(9));
}

// The table empties and fills again before the stopped check's task comes
// due: that task must not start a second chain of checks beside the new one.
TEST_F(AgentDriveTableTest, ARefilledTableStillHasOneCheck) {
  table_->OnDrove(7, 1, 100);
  table_->OnStopped(7, 100);
  port_.Advance(kSecond);
  table_->OnDrove(8, 1, 200);

  port_.Advance(20 * kSecond);

  EXPECT_EQ(port_.tasks.size(), 1u);
}

// A check that emptied the table queues no further one.
TEST_F(AgentDriveTableTest, TheLastIdleHoldStopsTheCheck) {
  table_->OnDrove(7, 1, 100);
  port_.Advance(32 * kSecond);
  ASSERT_FALSE(table_->HasHold(7));

  EXPECT_TRUE(port_.tasks.empty());
}

// The check's lifetime against the table's: a check queued for a table that
// is gone does nothing (the posted task cannot be taken back).
TEST_F(AgentDriveTableTest, ACheckForADestroyedTableDoesNothing) {
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(8);
  table_.reset();
  port_.pushes.clear();

  port_.Advance(31 * kMinute);

  EXPECT_TRUE(port_.pushes.empty());
}

// Nowhere to post the check (no shell): the table still answers, and the
// next change tries again.
TEST_F(AgentDriveTableTest, ACheckThatCouldNotBePostedIsTriedAgain) {
  port_.post_ok = false;
  table_->OnDrove(7, 1, 100);
  EXPECT_TRUE(table_->IsDriven(7));

  port_.post_ok = true;
  table_->OnDrove(8, 1, 200);
  port_.Advance(32 * kSecond);
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->HasHold(8));
}

// REG:257-270: Take control drops the mask, keeps the hold (for "Hand
// back"), and tells the framework to refuse the tab's drivers.
TEST_F(AgentDriveTableTest, TakingControlUnmasksAndPushesTheTab) {
  table_->OnDrove(7, 1, 100);
  changed_.clear();

  table_->TakeControl(7);

  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_TRUE(table_->HasHold(7));
  EXPECT_TRUE(table_->IsReclaimed(7));
  EXPECT_TRUE(table_->IsReclaimedWithDriver(7));
  EXPECT_EQ(port_.pushes, std::vector<Tabs>{Tabs{7}});
  EXPECT_EQ(changed_, Tabs{7});
}

// REG:264-266: per tab, against every driver on it.
TEST_F(AgentDriveTableTest, TakingControlHoldsAgainstEveryDriverOfTheTab) {
  table_->OnDrove(7, 1, 100);
  table_->OnDrove(7, 1, 200);
  table_->OnDrove(8, 1, 300);

  table_->TakeControl(7);

  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_TRUE(table_->IsDriven(8));
  table_->TakeControl(8);
  EXPECT_EQ(port_.pushes.back(), (Tabs{7, 8}));
}

// REG:121: a report for a taken-back tab re-arms nothing (the framework
// refuses that driver; this keeps a refusal's report from masking).
TEST_F(AgentDriveTableTest, ADriveOnATakenBackTabArmsNothing) {
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);
  changed_.clear();

  table_->OnDrove(7, 1, 100);
  table_->OnDrove(7, 1, 200);

  EXPECT_FALSE(table_->IsDriven(7));
  EXPECT_TRUE(changed_.empty());
}

// REG:367-369: a taken-back hold does not idle out; its pill keeps "Hand
// back".
TEST_F(AgentDriveTableTest, ATakenBackHoldDoesNotIdleOut) {
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);

  port_.Advance(10 * kMinute);

  EXPECT_TRUE(table_->IsReclaimedWithDriver(7));
}

// REG:257-270 with no record: the take-back stands alone and still runs
// its 30 minutes on the check.
TEST_F(AgentDriveTableTest, ATakeBackWhileNobodyDrivesStandsAlone) {
  table_->TakeControl(7);

  EXPECT_TRUE(table_->IsReclaimed(7));
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->IsReclaimedWithDriver(7));
  EXPECT_EQ(port_.pushes, std::vector<Tabs>{Tabs{7}});
  EXPECT_EQ(port_.tasks.size(), 1u);
}

// REG:70, :307-310 (`< reclaimGrace`), :376-390 (`>= reclaimGrace`): a
// take-back lasts 30 minutes; at 30 minutes it has run out, its pill goes
// with it, and the framework is told.
TEST_F(AgentDriveTableTest, ATakeBackRunsOutAt30MinutesWithItsPill) {
  const int64_t taken = port_.now;
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);
  changed_.clear();

  port_.RunUntil(taken + 30 * kMinute - 1);
  EXPECT_TRUE(table_->IsReclaimed(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{7});

  port_.RunUntil(taken + 30 * kMinute);
  EXPECT_FALSE(table_->IsReclaimed(7));
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{});
  EXPECT_EQ(changed_, Tabs{7});

  // Nothing is left to check.
  port_.Advance(kMinute);
  EXPECT_TRUE(port_.tasks.empty());
}

// The take-back runs out in the very turn the agent drives again: the
// drive arms (REG:121 reads the take-back by the clock), and the check that
// follows still tells the framework.
TEST_F(AgentDriveTableTest, ATakeBackRunningOutAsTheAgentDrivesAgain) {
  const int64_t taken = port_.now;
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);
  port_.RunUntil(taken + 30 * kMinute - 1);

  port_.now = taken + 30 * kMinute;  // Before the check of that moment ran.
  table_->OnDrove(7, 1, 100);
  EXPECT_TRUE(table_->IsDriven(7));

  port_.RunUntil(port_.now);
  EXPECT_TRUE(table_->IsDriven(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{});
}

// A suspended machine: 31 minutes pass at once on the clock (it counts the
// sleep); the late check ends the take-back and tells the framework.
TEST_F(AgentDriveTableTest, ATakeBackRunsOutAcrossASuspend) {
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);

  port_.Jump(31 * kMinute);
  port_.RunUntil(port_.now);

  EXPECT_FALSE(table_->IsReclaimed(7));
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{});
}

// REG:277-288: Hand back lifts the take-back and masks again; the idle
// limit counts from then.
TEST_F(AgentDriveTableTest, HandingBackMasksAgainAndRestartsTheIdleLimit) {
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);
  port_.Advance(10 * kMinute);
  changed_.clear();

  table_->HandBack(7);

  EXPECT_TRUE(table_->IsDriven(7));
  EXPECT_FALSE(table_->IsReclaimed(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{});
  EXPECT_EQ(changed_, Tabs{7});
  port_.Advance(30 * kSecond);
  EXPECT_TRUE(table_->IsDriven(7));
  port_.Advance(2 * kSecond);
  EXPECT_FALSE(table_->IsDriven(7));
}

// REG:278: nothing to hand back without a driver.
TEST_F(AgentDriveTableTest, HandingBackWithNoDriverDoesNothing) {
  table_->TakeControl(7);
  const size_t pushes = port_.pushes.size();

  table_->HandBack(7);

  EXPECT_TRUE(table_->IsReclaimed(7));
  EXPECT_EQ(port_.pushes.size(), pushes);
}

// REG:295-305: Finish ends the episode: the pill goes, the take-back is
// lifted, and the agent is not blocked: its next drive masks again.
TEST_F(AgentDriveTableTest, FinishLiftsTheTakeBackAndDoesNotBlockTheAgent) {
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);
  table_->TakeControl(8);
  changed_.clear();

  table_->Finish(7);

  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->IsReclaimed(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{8});
  EXPECT_EQ(changed_, Tabs{7});

  table_->OnDrove(7, 1, 100);
  EXPECT_TRUE(table_->IsDriven(7));
}

// REG:221-229: a closed tab drops its holds and its take-back;
// Linux sees the close in the window's snapshot and settles it at the next
// check. The take-back's expiry later says nothing of the dead tab.
TEST_F(AgentDriveTableTest, AClosedTabDropsItsHoldsAndTakeBack) {
  table_->OnWindowTabs(1, {7, 8});
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);
  changed_.clear();

  table_->OnWindowTabs(1, {8});
  port_.Advance(SweepInterval());

  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->IsReclaimed(7));
  EXPECT_EQ(port_.pushes.back(), Tabs{});
  EXPECT_EQ(changed_, Tabs{7});
  const size_t pushes = port_.pushes.size();
  port_.Advance(31 * kMinute);
  EXPECT_EQ(port_.pushes.size(), pushes);
  EXPECT_TRUE(port_.tasks.empty());
}

// A closed window (also a deleted Space's: its Browsers close,
// linux_shell_spaces.cc DeleteSpace) drops the holds on its tabs.
TEST_F(AgentDriveTableTest, AClosedWindowDropsTheHoldsOnItsTabs) {
  table_->OnWindowTabs(1, {7});
  table_->OnDrove(7, 1, 100);
  table_->OnDrove(9, 2, 200);  // A window no snapshot listed yet.
  changed_.clear();

  table_->OnWindowClosed(1);
  table_->OnWindowClosed(2);
  EXPECT_TRUE(table_->HasHold(7));  // Not before the check.
  port_.Advance(SweepInterval());

  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->HasHold(9));
  std::sort(changed_.begin(), changed_.end());
  EXPECT_EQ(changed_, (Tabs{7, 9}));
}

// A tab moving between windows is listed by neither for a moment: the
// framework sends both snapshots of one change in one task, the old window
// first when its id is lower (phi_framework_impl.cc FlushTabsChanged).
TEST_F(AgentDriveTableTest, ATabMovedToAnotherWindowKeepsItsTakeBack) {
  table_->OnWindowTabs(1, {7, 8});
  table_->OnWindowTabs(2, {9});
  table_->OnDrove(7, 1, 100);
  table_->TakeControl(7);

  table_->OnWindowTabs(1, {8});
  table_->OnWindowTabs(2, {9, 7});
  port_.Advance(SweepInterval());

  EXPECT_TRUE(table_->IsReclaimedWithDriver(7));
  // And it now lives in window 2: that window's close drops it.
  table_->OnWindowClosed(2);
  port_.Advance(SweepInterval());
  EXPECT_FALSE(table_->IsReclaimed(7));
}

// The last tab moved out: its old window closes before the new one's
// snapshot comes.
TEST_F(AgentDriveTableTest, TheLastTabMovedOutOfAClosingWindowKeepsItsHold) {
  table_->OnWindowTabs(1, {7});
  table_->OnDrove(7, 1, 100);

  table_->OnWindowClosed(1);
  table_->OnWindowTabs(2, {7});
  port_.Advance(SweepInterval());

  EXPECT_TRUE(table_->IsDriven(7));
}

// A tab the agent just opened is reported inside the open, before the
// window's snapshot lists it (phi_framework_api.h:1803-1806): not gone.
TEST_F(AgentDriveTableTest, ATabDrivenBeforeAnySnapshotListsItIsKept) {
  table_->OnWindowTabs(1, {8});
  table_->OnDrove(7, 1, 100);

  port_.Advance(SweepInterval());
  EXPECT_TRUE(table_->IsDriven(7));

  table_->OnWindowTabs(1, {7, 8});
  table_->OnWindowTabs(1, {8});
  port_.Advance(SweepInterval());
  EXPECT_FALSE(table_->HasHold(7));
}

// A report for a tab that is already gone (closed before the report was
// handled) cannot be told from a fresh one: it holds until the idle limit,
// and nothing is pushed for it.
TEST_F(AgentDriveTableTest, AReportForATabAlreadyGoneIdlesOut) {
  table_->OnWindowTabs(1, {7, 8});
  table_->OnWindowTabs(1, {8});
  table_->OnDrove(7, 1, 100);

  port_.Advance(30 * kSecond);
  EXPECT_TRUE(table_->HasHold(7));
  port_.Advance(2 * kSecond);
  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_TRUE(port_.pushes.empty());
}

// Callbacks on quit: the framework closes the DevTools sessions and stops
// each one; the table empties, the take-back alone keeps the check, and
// Finish then ends it (Mac and Windows have no quit state either).
TEST_F(AgentDriveTableTest, StopsArrivingAtQuitEmptyTheTable) {
  table_->OnDrove(7, 1, 100);
  table_->OnDrove(8, 2, 200);
  table_->TakeControl(8);

  table_->OnStopped(7, 100);
  table_->OnStopped(8, 200);
  table_->OnStopped(8, 200);

  EXPECT_FALSE(table_->HasHold(7));
  EXPECT_FALSE(table_->HasHold(8));
  EXPECT_TRUE(table_->IsReclaimed(8));
  table_->Finish(8);
  port_.Advance(kMinute);
  EXPECT_TRUE(port_.tasks.empty());
  EXPECT_EQ(port_.pushes.back(), Tabs{});
}

}  // namespace
}  // namespace phi_client
