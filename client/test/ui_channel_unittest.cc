// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/ui_channel.h"

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "client/test/fake_ui_poster.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Contract: the header's comment (phi_linux_shell_api.h rules 1 and 7 give
// the poster's side). The "UI thread" is the thread running the test.
class UiChannelTest : public ::testing::Test {
 protected:
  UiChannelTest() : channel_(std::make_unique<UiChannel>(&poster_, 20)) {}
  FakeUiPoster poster_;
  std::unique_ptr<UiChannel> channel_;
};

TEST_F(UiChannelTest, ATaskFromAWorkerRunsOnTheUiThreadWhileRetained) {
  channel_->Retain();
  std::thread::id ran_on;
  std::thread worker([&] {
    EXPECT_TRUE(channel_->Post([&] { ran_on = std::this_thread::get_id(); }));
  });
  worker.join();
  EXPECT_EQ(std::thread::id(), ran_on);  // not inside Post, not yet
  poster_.Advance(20);
  EXPECT_EQ(std::this_thread::get_id(), ran_on);
}

TEST_F(UiChannelTest, ATaskIsNeverRunInsidePost) {
  channel_->Retain();
  bool ran = false;
  EXPECT_TRUE(channel_->Post([&] { ran = true; }));
  EXPECT_FALSE(ran);
  poster_.Advance(20);
  EXPECT_TRUE(ran);
}

TEST_F(UiChannelTest, TasksRunInTheOrderTheyWereQueued) {
  channel_->Retain();
  std::vector<int> order;
  for (int i = 0; i < 50; ++i) {
    channel_->Post([&order, i] { order.push_back(i); });
  }
  poster_.Advance(20);
  ASSERT_EQ(50u, order.size());
  for (int i = 0; i < 50; ++i) {
    EXPECT_EQ(i, order[i]);
  }
}

TEST_F(UiChannelTest, NothingIsScheduledWhileNothingHoldsTheChannel) {
  std::thread worker([&] { channel_->Post([] {}); });
  worker.join();
  EXPECT_EQ(0, poster_.posted());
  EXPECT_EQ(0u, poster_.pending());
}

TEST_F(UiChannelTest, ATaskQueuedBeforeRetainRunsOnceRetained) {
  bool ran = false;
  std::thread worker([&] { channel_->Post([&] { ran = true; }); });
  worker.join();
  channel_->Retain();
  poster_.Advance(20);
  EXPECT_TRUE(ran);
}

TEST_F(UiChannelTest, ATaskPostedFromTheUiThreadIsScheduledAtOnce) {
  bool ran = false;
  channel_->Post([&] { ran = true; });
  EXPECT_EQ(1, poster_.RunDue());  // delay 0, no poll interval to wait
  EXPECT_TRUE(ran);
}

TEST_F(UiChannelTest, PollingContinuesWhileRetainedAndStopsAfterRelease) {
  channel_->Retain();
  poster_.Advance(20);
  poster_.Advance(20);
  EXPECT_EQ(1u, poster_.pending());  // still armed
  channel_->Release();
  poster_.Advance(20);  // the armed poll runs, finds nothing held
  EXPECT_EQ(0u, poster_.pending());
  int posted = poster_.posted();
  poster_.Advance(1000);
  EXPECT_EQ(posted, poster_.posted());
}

TEST_F(UiChannelTest, TwoHoldersKeepItPollingUntilBothRelease) {
  channel_->Retain();
  channel_->Retain();
  channel_->Release();
  poster_.Advance(20);
  EXPECT_EQ(1u, poster_.pending());
  channel_->Release();
  poster_.Advance(20);
  EXPECT_EQ(0u, poster_.pending());
}

TEST_F(UiChannelTest, ReleasingMoreThanRetainedDoesNotUnderflow) {
  channel_->Release();
  channel_->Retain();
  poster_.Advance(20);
  EXPECT_EQ(1u, poster_.pending());
}

TEST_F(UiChannelTest, ATaskThatPostsRunsTheNewTaskInALaterBatch) {
  channel_->Retain();
  std::vector<int> order;
  channel_->Post([&] {
    order.push_back(1);
    channel_->Post([&] { order.push_back(3); });
    order.push_back(2);
  });
  poster_.Advance(20);
  // 3 came after 2: the queued task did not run inside the task that queued it.
  EXPECT_EQ((std::vector<int>{1, 2, 3}), order);
}

TEST_F(UiChannelTest, ATaskMayReleaseTheChannel) {
  channel_->Retain();
  channel_->Post([&] { channel_->Release(); });
  poster_.Advance(20);
  poster_.Advance(20);
  EXPECT_EQ(0u, poster_.pending());
}

TEST_F(UiChannelTest, ShutdownDropsWhatIsPendingAndPostFails) {
  channel_->Retain();
  bool ran = false;
  channel_->Post([&] { ran = true; });
  channel_->Shutdown();
  poster_.RunAll();
  EXPECT_FALSE(ran);
  EXPECT_FALSE(channel_->Post([&] { ran = true; }));
  poster_.RunAll();
  EXPECT_FALSE(ran);
}

TEST_F(UiChannelTest, ShutdownIsIdempotentAndRetainAfterwardsDoesNothing) {
  channel_->Shutdown();
  channel_->Shutdown();
  int posted = poster_.posted();
  channel_->Retain();
  EXPECT_EQ(posted, poster_.posted());
}

TEST_F(UiChannelTest, AClosureIsDestroyedWhenDroppedByShutdown) {
  auto token = std::make_shared<int>(1);
  channel_->Retain();
  channel_->Post([token] {});
  EXPECT_EQ(2, token.use_count());
  channel_->Shutdown();
  EXPECT_EQ(1, token.use_count());
}

TEST_F(UiChannelTest, ADestroyedChannelLeavesLateAndNeverRunPostsHarmless) {
  channel_->Retain();
  bool ran = false;
  channel_->Post([&] { ran = true; });
  channel_.reset();   // frees the object; the poster still holds a task
  poster_.RunAll();   // runs late, after the channel is gone
  EXPECT_FALSE(ran);  // dropped by the destructor, nothing touched freed memory
}

TEST_F(UiChannelTest, PosterTasksThatNeverRunAreHarmless) {
  channel_->Retain();
  channel_->Post([] {});
  poster_.Drop();
  channel_.reset();  // must not crash or leak under ASan beyond the context
  SUCCEED();
}

TEST_F(UiChannelTest, ManyThreadsLoseNothingAndKeepEachThreadsOrder) {
  constexpr int kThreads = 8;
  constexpr int kEach = 2000;
  channel_->Retain();
  std::vector<std::vector<int>> seen(kThreads);
  std::atomic<bool> go{false};
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t] {
      while (!go.load()) {
      }
      for (int i = 0; i < kEach; ++i) {
        EXPECT_TRUE(channel_->Post([&seen, t, i] { seen[t].push_back(i); }));
      }
    });
  }
  go = true;
  // The UI thread polls while the workers post.
  int rounds = 0;
  auto done = [&] {
    size_t n = 0;
    for (auto& s : seen) {
      n += s.size();
    }
    return n == static_cast<size_t>(kThreads) * kEach;
  };
  while (!done() && rounds++ < 100000) {
    poster_.Advance(20);
    std::this_thread::yield();
  }
  for (auto& th : threads) {
    th.join();
  }
  poster_.Advance(20);
  ASSERT_TRUE(done());
  for (int t = 0; t < kThreads; ++t) {
    for (int i = 0; i < kEach; ++i) {
      ASSERT_EQ(i, seen[t][i]);
    }
  }
}

TEST_F(UiChannelTest, PostersRacingShutdownEitherRunOrFailNeverBoth) {
  channel_->Retain();
  std::atomic<int> accepted{0};
  std::atomic<int> ran{0};
  std::atomic<bool> stop{false};
  std::vector<std::thread> threads;
  threads.reserve(4);
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&] {
      while (!stop.load()) {
        if (channel_->Post([&] { ++ran; })) {
          ++accepted;
        }
      }
    });
  }
  for (int i = 0; i < 50; ++i) {
    poster_.Advance(20);
  }
  channel_->Shutdown();
  int ran_at_shutdown = ran.load();
  stop = true;
  for (auto& th : threads) {
    th.join();
  }
  poster_.RunAll();
  EXPECT_EQ(ran_at_shutdown, ran.load());  // nothing runs after Shutdown
  EXPECT_GE(accepted.load(), ran.load());
}

}  // namespace
}  // namespace phi_client
