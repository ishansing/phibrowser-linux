// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The delegate's wiring of the drive table:
// the framework's three reports, its window snapshots and window closes
// reach the table, and the table's pushes reach the framework's
// SetUserReclaimedTabs through the delegate's port.

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_drive_table.h"
#include "client/client_delegate.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_shell_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Only compared, never dereferenced.
phi_framework::PhiFramework* FakeFramework() {
  static int storage = 0;
  return reinterpret_cast<phi_framework::PhiFramework*>(&storage);
}

class RecordingDrivePort final : public AgentDriveTablePort {
 public:
  void SetUserReclaimedTabs(const std::vector<int32_t>& tabs) override {
    pushes.push_back(tabs);
  }
  bool PostDelayed(int /*delay_ms*/, std::function<void()> task) override {
    tasks.push_back(std::move(task));
    return true;
  }
  int64_t NowMs() override { return now; }
  void Log(const std::string& /*line*/) override {}
  void RunTasks() {
    std::vector<std::function<void()>> due;
    due.swap(tasks);
    for (auto& task : due) {
      task();
    }
  }

  std::vector<std::vector<int32_t>> pushes;
  std::vector<std::function<void()>> tasks;
  int64_t now = 1000;
};

phi_framework::WindowSnapshotView Snapshot(
    int64_t window,
    std::vector<phi_framework::TabSnapshotView>& tabs) {
  phi_framework::WindowSnapshotView view;
  view.window = phi_framework::WindowId(window);
  view.tabs = tabs.data();
  view.tab_count = tabs.size();
  return view;
}

phi_framework::TabSnapshotView Tab(int32_t id) {
  phi_framework::TabSnapshotView tab;
  tab.id = phi_framework::TabId(id);
  return tab;
}

TEST(ClientDelegateDriveTest, TheFrameworksReportsReachTheTable) {
  ClientDelegate delegate;
  RecordingDrivePort port;
  delegate.SetDriveTablePortForTest(&port);
  EXPECT_EQ(nullptr, delegate.agent_drives());
  delegate.OnAgentDroveUserSpaceTab(7, 1, 100);  // Before the framework.

  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  ASSERT_NE(nullptr, delegate.agent_drives());
  AgentDriveTable& table = *delegate.agent_drives();
  EXPECT_FALSE(table.HasHold(7));

  delegate.OnAgentDroveUserSpaceTab(7, 1, 100);
  EXPECT_TRUE(table.IsDriven(7));
  delegate.OnAgentStoppedUserSpaceTab(7, 100);
  EXPECT_FALSE(table.HasHold(7));

  delegate.OnAgentObservedUserSpaceTab(8, 1, 200);
  EXPECT_FALSE(table.HasHold(8));
  delegate.OnAgentDroveUserSpaceTab(8, 1, 200);
  port.now += int64_t{20} * 1000;
  delegate.OnAgentObservedUserSpaceTab(8, 1, 200);
  port.now += int64_t{20} * 1000;
  port.RunTasks();
  EXPECT_TRUE(table.IsDriven(8));  // The observation refreshed it.

  table.TakeControl(8);
  EXPECT_EQ(port.pushes.back(), std::vector<int32_t>{8});
}

TEST(ClientDelegateDriveTest, WindowSnapshotsAndClosesSettleGoneTabs) {
  ClientDelegate delegate;
  RecordingDrivePort port;
  delegate.SetDriveTablePortForTest(&port);
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  AgentDriveTable& table = *delegate.agent_drives();

  std::vector<phi_framework::TabSnapshotView> both = {Tab(7), Tab(8)};
  delegate.OnWindowChanged(Snapshot(1, both),
                           phi_framework::WindowChangeReason::kTabs);
  std::vector<phi_framework::TabSnapshotView> nine = {Tab(9)};
  delegate.OnWindowChanged(Snapshot(2, nine),
                           phi_framework::WindowChangeReason::kTabs);
  delegate.OnAgentDroveUserSpaceTab(7, 1, 100);
  delegate.OnAgentDroveUserSpaceTab(9, 2, 200);
  table.TakeControl(7);

  std::vector<phi_framework::TabSnapshotView> eight = {Tab(8)};
  delegate.OnWindowChanged(Snapshot(1, eight),
                           phi_framework::WindowChangeReason::kTabs);
  delegate.OnBrowserWindowClosing(2);
  port.RunTasks();

  EXPECT_FALSE(table.IsReclaimed(7));
  EXPECT_FALSE(table.HasHold(7));
  EXPECT_FALSE(table.HasHold(9));
  EXPECT_EQ(port.pushes.back(), std::vector<int32_t>{});
}

// The delegate goes first (a test; the library never frees it): a check
// still queued does nothing.
TEST(ClientDelegateDriveTest, ACheckQueuedPastTheDelegateDoesNothing) {
  RecordingDrivePort port;
  {
    ClientDelegate delegate;
    delegate.SetDriveTablePortForTest(&port);
    delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
    delegate.agent_drives()->TakeControl(7);
  }
  port.pushes.clear();
  port.now += int64_t{31} * 60 * 1000;

  port.RunTasks();

  EXPECT_TRUE(port.pushes.empty());
}

// The shell controller takes the table's change
// notice (it posts a refresh of the windows' covers), whichever of the shell
// and the framework comes first.
TEST(ClientDelegateDriveTest, TheTablesChangesReachTheShell) {
  for (const bool shell_first : {true, false}) {
    FakeShellHost host;
    LinuxShellController shell(&host, &NoResource, 10, 1);
    ClientDelegate delegate;
    RecordingDrivePort port;
    delegate.SetDriveTablePortForTest(&port);
    if (shell_first) {
      delegate.SetShell(&shell);
    }
    delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
    if (!shell_first) {
      delegate.SetShell(&shell);
    }
    host.RunTasks();
    ASSERT_TRUE(host.tasks.empty());
    delegate.OnAgentDroveUserSpaceTab(7, 1, 100);
    EXPECT_EQ(host.tasks.size(), 1u) << shell_first;
    host.RunTasks();
  }
}

}  // namespace
}  // namespace phi_client
