// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// One link at a time, reaped without blocking and without a SIGCHLD handler.

#include "client/link_opener.h"

#include <spawn.h>
#include <sys/types.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "client/test/fake_shell_host.h"
#include "gtest/gtest.h"

extern char** environ;

namespace phi_client {
namespace {

class LinkOpenerTest : public testing::Test {
 protected:
  LinkOpenerTest()
      : opener_(
            &host_,
            [this](const std::string& url) {
              spawned_.push_back(url);
              return spawn_pid_;
            },
            [this](int pid) {
              reap_calls_.push_back(pid);
              return ended_;
            },
            /*poll_ms=*/50) {}

  void TearDown() override {
    // Let the opener's polling tasks run out (they free their contexts).
    ended_ = true;
    for (int i = 0; i < 3; ++i) {
      host_.RunTasks();
    }
  }

  FakeShellHost host_;
  std::vector<std::string> spawned_;
  std::vector<int> reap_calls_;
  int spawn_pid_ = 4242;
  bool ended_ = false;
  LinkOpener opener_;
};

TEST_F(LinkOpenerTest, TheFirstRequestStartsTheProgramWithTheUrl) {
  EXPECT_TRUE(opener_.Open("http://phibrowser.com/terms/"));
  EXPECT_EQ(spawned_,
            (std::vector<std::string>{"http://phibrowser.com/terms/"}));
}

TEST_F(LinkOpenerTest, AnotherRequestWhileOneRunsIsIgnored) {
  EXPECT_TRUE(opener_.Open("http://phibrowser.com/terms/"));
  EXPECT_FALSE(opener_.Open("http://phibrowser.com/privacy/"));
  EXPECT_FALSE(opener_.Open("http://phibrowser.com/privacy/"));
  EXPECT_EQ(spawned_.size(), 1u);
}

TEST_F(LinkOpenerTest, OnceTheChildEndedTheNextRequestStartsAgain) {
  EXPECT_TRUE(opener_.Open("a"));
  ended_ = true;
  EXPECT_TRUE(opener_.Open("b"));
  EXPECT_EQ(spawned_, (std::vector<std::string>{"a", "b"}));
  EXPECT_EQ(reap_calls_.front(), 4242);
}

TEST_F(LinkOpenerTest, TheChildIsReapedByATaskWithoutAnotherRequest) {
  EXPECT_TRUE(opener_.Open("a"));
  EXPECT_TRUE(reap_calls_.empty()) << "nothing waits inside Open";
  ended_ = true;
  host_.RunTasks();
  EXPECT_EQ(reap_calls_, (std::vector<int>{4242}));
  // Reaped: the next request needs no wait of its own.
  reap_calls_.clear();
  EXPECT_TRUE(opener_.Open("b"));
  EXPECT_TRUE(reap_calls_.empty());
}

TEST_F(LinkOpenerTest, ARunningChildIsAskedAgainLaterNotWaitedFor) {
  EXPECT_TRUE(opener_.Open("a"));
  // Each task asks, finds it running, and posts itself again.
  for (int round = 0; round < 3; ++round) {
    host_.RunTasks();
  }
  EXPECT_EQ(reap_calls_.size(), 3u);
  EXPECT_FALSE(opener_.Open("b")) << "still running";
  ended_ = true;
  host_.RunTasks();
  EXPECT_TRUE(opener_.Open("b"));
}

TEST_F(LinkOpenerTest, AProgramThatCannotStartIsNotRemembered) {
  spawn_pid_ = -1;
  EXPECT_FALSE(opener_.Open("a"));
  spawn_pid_ = 77;
  EXPECT_TRUE(opener_.Open("b"));
}

TEST(LinkOpenerRealTest, ARealChildIsStartedAndReaped) {
  FakeShellHost host;
  std::vector<std::string> unused;
  LinkOpener opener(
      &host,
      [](const std::string&) {
        // A short real child standing in for xdg-open.
        char* argv[] = {const_cast<char*>("true"), nullptr};
        pid_t pid = 0;
        return posix_spawnp(&pid, "true", nullptr, nullptr, argv, environ) == 0
                   ? static_cast<int>(pid)
                   : -1;
      },
      LinkOpener::WaitNoHang(), 10);
  EXPECT_TRUE(opener.Open("x"));
  int waited = 0;
  // The child ends within moments; the tasks reap it.
  while (waited++ < 200 && !opener.Open("again")) {
    usleep(10000);
    host.RunTasks();
  }
  EXPECT_LT(waited, 200) << "the child never ended";
  // The second child is reaped by the polling too; run the tasks out so no
  // context is left.
  for (int i = 0; i < 100; ++i) {
    usleep(10000);
    host.RunTasks();
  }
}

}  // namespace
}  // namespace phi_client
