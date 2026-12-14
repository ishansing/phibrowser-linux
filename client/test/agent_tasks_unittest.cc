// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_tasks.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The lifetimes in ms, written out from Mac AgentSpaceManager.swift:384-399
// (120 s, 30 min, 1 h), not from the constants under test.
constexpr int64_t kDriving = int64_t{120} * 1000;
constexpr int64_t kInterRound = int64_t{1800} * 1000;
constexpr int64_t kCeiling = int64_t{3600} * 1000;
constexpr int64_t kT0 = 1'000'000;

TEST(AgentTasksTest, ATaskBeginsStartingWithNoBrowserAndTheFirstNumber) {
  AgentTasks tasks;
  const AgentTask* task = tasks.Begin("t1", "cap-a", "Claude Code", false, kT0);
  ASSERT_NE(nullptr, task);
  EXPECT_EQ("t1", task->task_id);
  EXPECT_EQ("cap-a", task->owner);
  EXPECT_EQ("Claude Code", task->agent_name);
  EXPECT_EQ(1, task->number);
  EXPECT_EQ(0, task->window);
  EXPECT_EQ("starting", task->status);
  EXPECT_EQ(AgentOwnership::kAgent, task->ownership);
  EXPECT_EQ(kT0 + kDriving, task->deadline_ms);
  EXPECT_FALSE(tasks.empty());
}

// The card of a handoff lives as long as the handoff is pending;
// each handoff has a number that only grows, so a later one is told from an
// earlier one and from the card another task had.
TEST(AgentTasksTest, EachHandoffGetsALargerNumberAndClearingEndsIt) {
  AgentTasks tasks;
  tasks.Begin("a", "cap", "", false, kT0);
  tasks.Begin("b", "cap", "", false, kT0);
  EXPECT_EQ(0u, tasks.Find("a")->handoff_serial);
  tasks.SetHandoff("a", "Sign in");
  tasks.SetHandoff("b", "");
  EXPECT_EQ("Sign in", tasks.Find("a")->handoff_message);
  EXPECT_GT(tasks.Find("a")->handoff_serial, 0u);
  EXPECT_GT(tasks.Find("b")->handoff_serial, tasks.Find("a")->handoff_serial);
  tasks.SetHandoff("a", "again");
  EXPECT_GT(tasks.Find("a")->handoff_serial, tasks.Find("b")->handoff_serial);
  tasks.ClearHandoff("a");
  EXPECT_EQ(0u, tasks.Find("a")->handoff_serial);
  EXPECT_EQ("", tasks.Find("a")->handoff_message);
  EXPECT_GT(tasks.Find("b")->handoff_serial, 0u);
}

// A kept task that finished is nobody's to hand off from: its old handoff
// must not come back as a card when it runs again.
TEST(AgentTasksTest, AKeptFinishedTaskHasNoPendingHandoff) {
  AgentTasks tasks;
  tasks.Begin("p", "cap", "", true, kT0);
  tasks.SetHandoff("p", "Sign in");
  tasks.Finish("p", true, "");
  EXPECT_EQ(0u, tasks.Find("p")->handoff_serial);
  EXPECT_EQ("", tasks.Find("p")->handoff_message);
}

TEST(AgentTasksTest, NumbersAreTheLowestFreeAndComeBackWhenATaskEnds) {
  AgentTasks tasks;
  tasks.Begin("a", "cap", "", false, kT0);
  tasks.Begin("b", "cap", "", false, kT0);
  tasks.Begin("c", "cap", "", false, kT0);
  tasks.Remove("b");
  const AgentTask* d = tasks.Begin("d", "cap", "", false, kT0);
  ASSERT_NE(nullptr, d);
  EXPECT_EQ(2, d->number);
  const AgentTask* e = tasks.Begin("e", "cap", "", false, kT0);
  ASSERT_NE(nullptr, e);
  EXPECT_EQ(4, e->number);
}

TEST(AgentTasksTest, SpaceIdsAreCountedForTheRunAndNotReused) {
  AgentTasks tasks;
  ASSERT_NE(nullptr, tasks.Begin("a", "cap", "", false, kT0));
  EXPECT_EQ("agentspace-1", tasks.Find("a")->space_id);
  tasks.Remove("a");
  ASSERT_NE(nullptr, tasks.Begin("b", "cap", "", false, kT0));
  EXPECT_EQ("agentspace-2", tasks.Find("b")->space_id);
  EXPECT_EQ(1, tasks.Find("b")->number);
}

TEST(AgentTasksTest, ATaskIdIsOneTaskWhoeverAsks) {
  AgentTasks tasks;
  ASSERT_NE(nullptr, tasks.Begin("t", "cap-a", "", false, kT0));
  EXPECT_EQ(nullptr, tasks.Begin("t", "cap-a", "", false, kT0));
  EXPECT_EQ(nullptr, tasks.Begin("t", "cap-b", "", false, kT0));
  EXPECT_EQ("cap-a", tasks.Find("t")->owner);
}

TEST(AgentTasksTest, AnotherOwnersTaskLooksUnknown) {
  AgentTasks tasks;
  tasks.Begin("t", "cap-a", "", false, kT0);
  EXPECT_NE(nullptr, tasks.FindOwned("cap-a", "t"));
  EXPECT_EQ(nullptr, tasks.FindOwned("cap-b", "t"));
  EXPECT_EQ(nullptr, tasks.FindOwned("cap-a", "nope"));
}

TEST(AgentTasksTest, BindingGivesTheBrowserAndRuns) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  EXPECT_TRUE(tasks.Bind("t", 7));
  EXPECT_EQ(7, tasks.Find("t")->window);
  EXPECT_EQ("running", tasks.Find("t")->status);
  EXPECT_EQ("t", tasks.FindByWindow(7)->task_id);
  EXPECT_EQ(nullptr, tasks.FindByWindow(8));
  EXPECT_FALSE(tasks.Bind("nope", 9));
}

TEST(AgentTasksTest, TasksAndWindowsAreListedPerOwner) {
  AgentTasks tasks;
  tasks.Begin("a", "cap-a", "", false, kT0);
  tasks.Begin("b", "cap-b", "", false, kT0);
  tasks.Begin("c", "cap-a", "", false, kT0);
  tasks.Bind("a", 10);
  tasks.Bind("b", 20);
  // "c" has no Browser yet: listed as a task, no window.
  const std::vector<AgentTask> mine = tasks.TasksOf("cap-a");
  ASSERT_EQ(2u, mine.size());
  EXPECT_EQ("a", mine[0].task_id);
  EXPECT_EQ("c", mine[1].task_id);
  EXPECT_EQ(std::vector<int64_t>{10}, tasks.WindowsOf("cap-a"));
  EXPECT_EQ(std::vector<int64_t>{20}, tasks.WindowsOf("cap-b"));
  EXPECT_TRUE(tasks.WindowsOf("cap-c").empty());
  EXPECT_EQ((std::vector<std::string>{"cap-a", "cap-b"}), tasks.Owners());
}

TEST(AgentTasksTest, ATaskNobodyTouchesExpiresAfterTheDrivingWindow) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  EXPECT_TRUE(tasks.Expired(kT0 + kDriving - 1).empty());
  EXPECT_EQ(std::vector<std::string>{"t"}, tasks.Expired(kT0 + kDriving + 1));
}

TEST(AgentTasksTest, ATouchExtendsButNeverShortens) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Touch("t", kT0 + 60'000);
  EXPECT_EQ(kT0 + 60'000 + kDriving, tasks.Find("t")->deadline_ms);
  // A bought hour is not cut back by a later plain message.
  tasks.Ping("t", 3600, kT0 + 60'000);
  tasks.Touch("t", kT0 + 61'000);
  EXPECT_EQ(kT0 + 60'000 + kCeiling, tasks.Find("t")->deadline_ms);
}

TEST(AgentTasksTest, APingWithoutATtlIsATouch) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Ping("t", std::nullopt, kT0 + 100'000);
  EXPECT_EQ(kT0 + 100'000 + kDriving, tasks.Find("t")->deadline_ms);
}

TEST(AgentTasksTest, AnExplicitTtlIsAuthoritativeAndClamped) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Ping("t", 10, kT0);
  EXPECT_EQ(kT0 + 10'000, tasks.Find("t")->deadline_ms);
  tasks.Ping("t", 99999, kT0);
  EXPECT_EQ(kT0 + kCeiling, tasks.Find("t")->deadline_ms);
  // Mac clamps any value up to one second, 0 included.
  tasks.Ping("t", 0, kT0);
  EXPECT_EQ(kT0 + 1000, tasks.Find("t")->deadline_ms);
  EXPECT_EQ(std::vector<std::string>{"t"}, tasks.Expired(kT0 + 1001));
}

TEST(AgentTasksTest, APersistentTaskNeverExpires) {
  AgentTasks tasks;
  tasks.Begin("p", "cap", "", true, kT0);
  EXPECT_EQ(0, tasks.Find("p")->deadline_ms);
  tasks.Ping("p", 5, kT0);
  tasks.Touch("p", kT0);
  EXPECT_EQ(0, tasks.Find("p")->deadline_ms);
  EXPECT_TRUE(tasks.Expired(kT0 + kCeiling * 10).empty());
}

TEST(AgentTasksTest, TheUsersControlPausesTheClockAndHandingBackGivesTheGrace) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.SetOwnership("t", AgentOwnership::kUser, kT0);
  EXPECT_EQ(AgentOwnership::kUser, tasks.Find("t")->ownership);
  tasks.Ping("t", 5, kT0);
  EXPECT_TRUE(tasks.Expired(kT0 + kCeiling * 10).empty());
  tasks.SetOwnership("t", AgentOwnership::kAgent, kT0 + 500'000);
  EXPECT_EQ(kT0 + 500'000 + kInterRound, tasks.Find("t")->deadline_ms);
}

TEST(AgentTasksTest, ARoundStartResetsTheDrivingWindowAndIdleLeavesIt) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Ping("t", 3600, kT0);
  const std::string running = "running";
  const std::string caption = "Reading the page";
  tasks.SetState("t", &caption, &running, kT0 + 1000);
  EXPECT_EQ(kT0 + 1000 + kDriving, tasks.Find("t")->deadline_ms);
  EXPECT_EQ("Reading the page", tasks.Find("t")->caption);
  const std::string idle = "idle";
  tasks.SetState("t", nullptr, &idle, kT0 + 2000);
  EXPECT_EQ("idle", tasks.Find("t")->status);
  EXPECT_EQ(kT0 + 1000 + kDriving, tasks.Find("t")->deadline_ms);
  EXPECT_EQ("Reading the page", tasks.Find("t")->caption);
}

TEST(AgentTasksTest, ResetTtlSetsExactlyAndClamps) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.ResetTtl("t", 30, kT0);
  EXPECT_EQ(kT0 + 30'000, tasks.Find("t")->deadline_ms);
  tasks.ResetTtl("t", 0, kT0);
  EXPECT_EQ(kT0 + 1000, tasks.Find("t")->deadline_ms);
}

TEST(AgentTasksTest, ARemovedTaskIsGoneEverywhere) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Bind("t", 5);
  tasks.Remove("t");
  EXPECT_EQ(nullptr, tasks.Find("t"));
  EXPECT_EQ(nullptr, tasks.FindByWindow(5));
  EXPECT_TRUE(tasks.WindowsOf("cap").empty());
  EXPECT_TRUE(tasks.Expired(kT0 + kCeiling).empty());
  EXPECT_TRUE(tasks.empty());
}

TEST(AgentTasksTest, CallsForAnUnknownTaskChangeNothing) {
  AgentTasks tasks;
  tasks.Touch("x", kT0);
  tasks.Ping("x", 5, kT0);
  tasks.ResetTtl("x", 5, kT0);
  tasks.SetOwnership("x", AgentOwnership::kUser, kT0);
  tasks.Remove("x");
  EXPECT_TRUE(tasks.empty());
}

// Mac AgentSpaceManager.swift:1388-1394 (Windows phi_verbs_lifecycle.cc:
// 469-486): the task fails with the message, kept for the pill.
TEST(AgentTasksTest, MarkErrorFailsTheTaskWithItsMessage) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Bind("t", 300);
  tasks.MarkError("t", "the form would not submit");
  EXPECT_EQ("failed", tasks.Find("t")->status);
  EXPECT_EQ("the form would not submit", tasks.Find("t")->error_message);
  tasks.MarkError("nope", "x");
  EXPECT_EQ(nullptr, tasks.Find("nope"));
}

// Mac setRunState (AgentSpaceManager.swift:1341-1347): a failed task keeps
// its status whatever run state the driver reports after (the skill flips
// to idle at every round's end); the caption still changes, and a failed
// task's clock is not reset.
TEST(AgentTasksTest, AFailedTaskKeepsItsStatus) {
  AgentTasks tasks;
  tasks.Begin("t", "cap", "", false, kT0);
  tasks.Bind("t", 300);
  tasks.MarkError("t", "error");
  const std::string running = "running";
  const std::string idle = "idle";
  const std::string caption = "Retrying";
  tasks.SetState("t", &caption, &running, kT0 + 50'000);
  EXPECT_EQ("failed", tasks.Find("t")->status);
  EXPECT_EQ("Retrying", tasks.Find("t")->caption);
  EXPECT_EQ(kT0 + kDriving, tasks.Find("t")->deadline_ms);
  tasks.SetState("t", nullptr, &idle, kT0 + 60'000);
  EXPECT_EQ("failed", tasks.Find("t")->status);
}

// The pip's badge by Mac's precedence (SpacesStripView.swift:1346-1353):
// failed or an unseen error, then an unseen completion, then the user
// holding control, then idle, else working.
TEST(AgentTasksTest, TheBadgeFollowsMacsPrecedence) {
  AgentTask task;
  task.status = "running";
  EXPECT_EQ("working", AgentBadge(task));
  task.status = "starting";
  EXPECT_EQ("working", AgentBadge(task));
  task.status = "idle";
  EXPECT_EQ("idle", AgentBadge(task));
  task.ownership = AgentOwnership::kUser;
  EXPECT_EQ("user", AgentBadge(task));
  task.unseen_error = true;
  EXPECT_EQ("error", AgentBadge(task));
  task.unseen_error = false;
  task.status = "failed";
  EXPECT_EQ("error", AgentBadge(task));
  task.status = "completed";
  task.unseen_completion = true;
  EXPECT_EQ("completed", AgentBadge(task));
  task.unseen_completion = false;
  EXPECT_EQ("", AgentBadge(task));
}

// markError leaves the error unseen; showing the Space sees it, and a kept
// completion; the failed status stays (Mac AgentSpaceManager.swift:
// 1388-1394, :949-952).
TEST(AgentTasksTest, ShowingTheSpaceSeesWhatWasUnseen) {
  AgentTasks tasks;
  tasks.Begin("t", "a", "", true, kT0);
  tasks.Bind("t", 9);
  tasks.MarkError("t", "boom");
  EXPECT_TRUE(tasks.Find("t")->unseen_error);
  tasks.MarkSeen("t");
  EXPECT_FALSE(tasks.Find("t")->unseen_error);
  EXPECT_EQ("failed", tasks.Find("t")->status);
  tasks.Rebind("t");
  tasks.Finish("t", true, "");
  EXPECT_TRUE(tasks.Find("t")->unseen_completion);
  tasks.MarkSeen("t");
  EXPECT_FALSE(tasks.Find("t")->unseen_completion);
}

}  // namespace
}  // namespace phi_client
