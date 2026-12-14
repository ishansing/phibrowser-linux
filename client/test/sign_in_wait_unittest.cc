// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The signing-in page's 90 s
// over a fake clock whose delayed tasks the test runs (no sleeping). Mac:
// LoginViewController.swift at f616b194 (:40 the 90 s, :400-409 the attempt
// id and the work item, :589-597 the hint that leaves the waiting view).
// Linux-differs: the time counts only while the waiting state shows.

#include "client/sign_in_wait.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kSecond = 1000;
constexpr int64_t kMinute = 60 * kSecond;

class FakeClock {
 public:
  void PostDelayed(int delay_ms, std::function<void()> task) {
    tasks.push_back({now + delay_ms, seq++, std::move(task)});
  }
  // Moves the clock to `to`, running every task that falls due on the way.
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
  // A stalled thread or a suspended machine: the clock moves on and every
  // task due by then runs late, at once.
  void Stall(int64_t ms) {
    now += ms;
    RunUntil(now);
  }

  struct Task {
    int64_t at;
    int seq;
    std::function<void()> run;
  };
  int64_t now = 0;
  int seq = 0;
  std::vector<Task> tasks;
};

class SignInWaitTest : public testing::Test {
 protected:
  std::unique_ptr<SignInWait> Make() {
    return std::make_unique<SignInWait>(
        [this](int delay_ms, std::function<void()> task) {
          clock_.PostDelayed(delay_ms, std::move(task));
        },
        [this](bool shown) { hints_.push_back(shown); });
  }
  FakeClock clock_;
  std::vector<bool> hints_;  // What the page was told, in order.
};

// Mac :409, :404-407: 90 s after the waiting phase began, the way back.
TEST_F(SignInWaitTest, NinetySecondsOfWaitingShowTheWayBack) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(90 * kSecond - 1);
  EXPECT_TRUE(hints_.empty()) << "nothing before 90 s";
  EXPECT_FALSE(wait->hint_shown());
  clock_.Advance(1);
  EXPECT_EQ(hints_, std::vector<bool>{true});
  EXPECT_TRUE(wait->hint_shown());
}

// Mac :589-597: the hint does not end the waiting; nothing more fires.
TEST_F(SignInWaitTest, TheHintStaysAndNothingMoreFires) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(90 * kSecond);
  wait->SetWaiting(true);  // Still waiting: no new count.
  clock_.Advance(10 * kMinute);
  EXPECT_EQ(hints_, std::vector<bool>{true});
  EXPECT_TRUE(clock_.tasks.empty());
}

// Mac :415-416: the phase ends before 90 s (success, failure,
// cancel, the window closes): the timer's fire later changes nothing.
TEST_F(SignInWaitTest, AWaitThatEndsEarlyNeverShowsTheHint) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(30 * kSecond);
  wait->SetWaiting(false);
  clock_.Advance(10 * kMinute);
  EXPECT_TRUE(hints_.empty());
  EXPECT_FALSE(wait->hint_shown());
}

// The object is gone (the client shuts down) before the posted
// task runs: the task touches nothing of it (ASan in --sanitize).
TEST_F(SignInWaitTest, AFireAfterTheObjectIsGoneDoesNothing) {
  auto wait = Make();
  wait->SetWaiting(true);
  wait.reset();
  clock_.Advance(90 * kSecond);
  EXPECT_TRUE(hints_.empty());
}

// Mac :400-407 (the attempt id): a new waiting phase has
// its own full 90 s; the earlier phase's task cannot show the hint for it.
TEST_F(SignInWaitTest, EachEntryIntoTheWaitStartsAFreshNinetySeconds) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(60 * kSecond);
  wait->SetWaiting(false);  // The identity page shows, or a retry.
  clock_.Advance(5 * kSecond);
  wait->SetWaiting(true);        // Waiting again, 65 s after the first entry.
  clock_.Advance(89 * kSecond);  // The first task fell due 25 s ago.
  EXPECT_TRUE(hints_.empty()) << "the first phase's task is void";
  clock_.Advance(1 * kSecond);
  EXPECT_EQ(hints_, std::vector<bool>{true});
}

// Linux-differs: the identity page becomes visible at
// 89.9 s: no hint; it becomes visible after the hint showed: the hint goes.
TEST_F(SignInWaitTest, TheIdentityPageAt89Point9SecondsShowsNoHint) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(89900);
  wait->SetWaiting(false);
  clock_.Advance(10 * kSecond);
  EXPECT_TRUE(hints_.empty());
}

TEST_F(SignInWaitTest, TheIdentityPageAfterTheHintTakesTheHintAway) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(90 * kSecond);
  wait->SetWaiting(false);
  EXPECT_EQ(hints_, (std::vector<bool>{true, false}));
  EXPECT_FALSE(wait->hint_shown());
}

// Leaving a wait that never showed the hint tells the page nothing.
TEST_F(SignInWaitTest, LeavingBeforeTheHintTellsThePageNothing) {
  auto wait = Make();
  wait->SetWaiting(false);
  wait->SetWaiting(true);
  wait->SetWaiting(false);
  EXPECT_TRUE(hints_.empty());
}

// The task runs late (a stalled thread, a suspended machine):
// once, never twice; a late run after the phase ended is the earlier phase-end
// case.
TEST_F(SignInWaitTest, ALateFireShowsTheHintOnce) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Stall(30 * kMinute);
  clock_.Stall(30 * kMinute);
  EXPECT_EQ(hints_, std::vector<bool>{true});
}

TEST_F(SignInWaitTest, ALateFireAfterThePhaseEndedDoesNothing) {
  auto wait = Make();
  wait->SetWaiting(true);
  clock_.Advance(10 * kSecond);
  wait->SetWaiting(false);
  clock_.Stall(30 * kMinute);
  EXPECT_TRUE(hints_.empty());
}

}  // namespace
}  // namespace phi_client
