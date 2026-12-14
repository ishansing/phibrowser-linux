// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shell_ui_poster.h"

#include <thread>

#include "client/test/fake_shell_host.h"
#include "client/ui_channel.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The Linux shell interface's PostTask (phi_linux_shell_api.h rule 7, UI
// thread only) is what a UiChannel posts through in the product.
TEST(ShellUiPosterTest, ForwardsTheTaskTheContextAndTheDelay) {
  FakeShellHost host;
  ShellUiPoster poster(&host);
  int context = 0;
  poster.PostToUi([](void* c) { ++*static_cast<int*>(c); }, &context, 25);
  ASSERT_EQ(1u, host.tasks.size());
  EXPECT_EQ(25, host.tasks[0].delay_ms);
  EXPECT_EQ(&context, host.tasks[0].context);
  host.tasks[0].fn(host.tasks[0].context);
  EXPECT_EQ(1, context);
}

TEST(ShellUiPosterTest, AChannelOverItRunsAWorkersTaskThroughPostTask) {
  FakeShellHost host;
  ShellUiPoster poster(&host);
  UiChannel channel(&poster, 10);
  channel.Retain();
  bool ran = false;
  std::thread worker([&] { channel.Post([&] { ran = true; }); });
  worker.join();
  ASSERT_EQ(1u, host.tasks.size());
  EXPECT_EQ(10,
            host.tasks[0].delay_ms);  // The poll, not a call from the worker.
  auto first = host.tasks;
  host.tasks.clear();
  for (auto& t : first) {
    t.fn(t.context);  // Each context is run once: the task frees it.
  }
  EXPECT_TRUE(ran);
  channel.Shutdown();
  // The poll that re-armed itself and is still pending is harmless when run
  // late, after Shutdown.
  auto rest = host.tasks;
  host.tasks.clear();
  for (auto& t : rest) {
    t.fn(t.context);
  }
  EXPECT_TRUE(host.tasks.empty());
}

}  // namespace
}  // namespace phi_client
