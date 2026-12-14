// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell's duties of "Use your account's
// data" (LinuxShellController::TakeSpacesOffForReplace) after the account
// check: (c) the Spaces loaded, (e) default-space stored on a Profile that
// stays, (f) every other stored Space taken off as DeleteSpace's steps 1
// and 2 do, retreating to default-space exactly, its parked windows
// dropped, no row deleted, the restore record written. Mac
// DataCoreReplace.swift:219-245, DataCoreAppBridges.swift:56-117,
// SpaceManager.swift:15263-15276. Duty (d) is in agent_downloads_unittest.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_user_space_open.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/restore_record.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class ReplaceDutiesTest : public testing::Test {
 protected:
  ReplaceDutiesTest() : controller_(&host_, &NoResource, 10, 5) {
    source_.spaces = {Space("default-space"), Space("s2"),
                      Space("s3", "Profile 1")};
    controller_.SetSpaces(&source_, &instances_);
  }

  void TearDown() override { host_.RunTasks(); }

  // The shell opens and shows the default Space's Browser 100.
  void Start() {
    controller_.OnProfileLoaded();
    framework_.ChromiumBrowser(100, "Default");
    host_.RunTasks();
  }

  // The window used last switches to `space`, whose Browser `browser` comes.
  void Show(const std::string& space, int64_t browser) {
    UserSpaceWindows& windows = controller_;
    windows.OpenUserSpaceBrowser(space, /*activate=*/true,
                                 [](int64_t, bool) {});
    framework_.RequestedBrowser(browser, instances_.next_token - 1);
    host_.RunTasks();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// (f): the window on s2 goes back to default-space's Browser, s2's and s3's
// Browsers close, no row is deleted and the restore record is written.
TEST_F(ReplaceDutiesTest, EveryOtherSpaceIsTakenOffWithoutDeletingARow) {
  Start();
  Show("s2", 200);
  ASSERT_EQ(200, host_.presents.back().window);
  const size_t writes = source_.record_writes.size();
  EXPECT_EQ(std::nullopt, controller_.TakeSpacesOffForReplace({"Profile 1"}));
  EXPECT_EQ(100, host_.presents.back().window);
  EXPECT_EQ(std::vector<int64_t>{200}, host_.forced_closes);
  EXPECT_TRUE(source_.deletions.empty());
  EXPECT_EQ(3u, source_.spaces.size());
  EXPECT_GT(source_.record_writes.size(), writes);
}

// (f), Mac :15263-15276: the retreat is default-space exactly, not the
// window's previous Space (DeleteSpace's first choice) nor the Space that
// holds the default role.
TEST_F(ReplaceDutiesTest, TheRetreatIsDefaultSpaceExactly) {
  source_.default_space = "s3";
  Start();
  Show("s3", 300);
  Show("s2", 200);
  const size_t presents = host_.presents.size();
  EXPECT_EQ(std::nullopt, controller_.TakeSpacesOffForReplace({}));
  ASSERT_LT(presents, host_.presents.size());
  EXPECT_EQ(100, host_.presents[presents].window);
  EXPECT_EQ(100, host_.presents.back().window);
  EXPECT_TRUE(source_.deletions.empty());
}

// (e): default-space missing, or on a Profile that goes, refuses; nothing
// is taken off.
TEST_F(ReplaceDutiesTest, TheDefaultSpaceMustStay) {
  Start();
  Show("s2", 200);
  EXPECT_EQ(std::optional<std::string>("default_space"),
            controller_.TakeSpacesOffForReplace({"Default"}));
  EXPECT_TRUE(host_.forced_closes.empty());
  EXPECT_EQ(200, host_.presents.back().window);
}

// (c): without the store's Spaces the shell cannot tell.
TEST(ReplaceDutiesNoSpacesTest, NoSpacesIsUnknown) {
  FakeShellHost host;
  LinuxShellController controller(&host, &NoResource, 10, 5);
  EXPECT_EQ(std::optional<std::string>("unknown"),
            controller.TakeSpacesOffForReplace({}));
}

// (f): a parked window of a Space that goes is dropped, as a deletion
// drops it; the Space's row stays.
TEST_F(ReplaceDutiesTest, ParkedWindowsOfAGoingSpaceAreDropped) {
  session_restore::RestoreEntry entry;
  entry.window_map = {{7, "default-space"}, {8, "s2"}};
  entry.active_space = "default-space";
  entry.landing = true;
  source_.record = {entry};
  controller_.SetProfiles({{"Default", "Person 1", true}});
  controller_.OnProfileLoaded();
  controller_.OnColdStartParkedWindows(
      R"([{"profile":"Default","windowIds":[8]}])");
  framework_.SessionRestoredBrowser(100, 7);
  for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
    host_.RunTasks();
  }
  ASSERT_TRUE(instances_.dropped.empty());
  EXPECT_EQ(std::nullopt, controller_.TakeSpacesOffForReplace({}));
  EXPECT_EQ((std::vector<std::pair<std::string, int>>{{"Default", 8}}),
            instances_.dropped);
  EXPECT_TRUE(source_.deletions.empty());
}

}  // namespace
}  // namespace phi_client
