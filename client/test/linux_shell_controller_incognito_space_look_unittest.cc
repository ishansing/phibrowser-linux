// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The overlay page draws Phi's own menus, dialogs
// and pop-ups dark while its window's current Space is an Incognito Space. It
// is told in the `shell` message ("space":"incognito"), again whenever the
// current Space changes between kinds, and in the answer to its `ready`.
// Mac: the window's theme is .incognito with the dark appearance while it
// shows an Incognito Space (SpaceManager.swift:12611-12615,
// BrowserThemeContext.swift:39-49).

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr uint32_t kAlt = phi_framework::kShellKeyAlt;
constexpr int32_t kVkN = 0x4E;
constexpr int32_t kVk1 = 0x31;

class IncognitoSpaceLookTest : public testing::Test {
 protected:
  IncognitoSpaceLookTest() : controller_(&host_, &NoResource, 10, 21) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2")};
    controller_.SetSpaces(&source_, &instances_);
    ProfileInfo profile;
    profile.id = "Default";
    profile.name = "Your Phi";
    controller_.SetProfiles({profile});
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start() {
    tabs_.windows[100] = ThreeTabs();
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    controller_.OnShellPageReady(first_);
    host_.RunTasks();
    return first_;
  }
  void Key(ShellId shell, int64_t window, int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(shell, window, vk, modifiers, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  void Arrives(int64_t window) {
    tabs_.windows[window] = ThreeTabs();
    framework_.RequestedBrowser(window, instances_.next_token - 1);
    host_.RunTasks();
  }
  // The `shell` messages posted to `shell`'s overlay page, in order.
  std::vector<std::string> ShellMessages(ShellId shell) const {
    std::vector<std::string> found;
    const std::string head = "post:" + std::to_string(shell) + ":";
    for (const std::string& entry : host_.overlay_log) {
      if (entry.rfind(head, 0) == 0 &&
          entry.find("\"type\":\"shell\"") != std::string::npos) {
        found.push_back(CanonicalJson(entry.substr(head.size())));
      }
    }
    return found;
  }
  static std::string Shell(ShellId shell, bool incognito_space) {
    return CanonicalJson(
        "{\"v\":1,\"type\":\"shell\",\"shell\":" + std::to_string(shell) +
        (incognito_space ? ",\"space\":\"incognito\"}" : "}"));
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

TEST_F(IncognitoSpaceLookTest, ANormalSpaceIsToldOnceAtReadyWithoutASpace) {
  Start();
  EXPECT_EQ(ShellMessages(first_),
            (std::vector<std::string>{Shell(first_, false)}));
}

TEST_F(IncognitoSpaceLookTest, EnteringAndLeavingItTellsTheOverlayBothWays) {
  Start();
  Key(first_, 100, kVkN, kCtrl | kAlt);
  Arrives(200);
  Key(first_, 200, kVk1, kCtrl);  // default-space.
  const std::vector<std::string> got = ShellMessages(first_);
  ASSERT_EQ(got.size(), 3u) << "ready, in, out";
  EXPECT_EQ(got[1], Shell(first_, true));
  EXPECT_EQ(got[2], Shell(first_, false));
}

TEST_F(IncognitoSpaceLookTest, AnotherSwitchOfTheSameKindSaysNothingNew) {
  Start();
  Key(first_, 100, kVk1 + 1, kCtrl);  // s2.
  Arrives(150);
  Key(first_, 150, kVk1, kCtrl);  // default-space.
  EXPECT_EQ(ShellMessages(first_).size(), 1u);
}

TEST_F(IncognitoSpaceLookTest, ANewOverlayPageOfAnIncognitoSpaceIsToldAtReady) {
  Start();
  Key(first_, 100, kVkN, kCtrl | kAlt);
  Arrives(200);
  // The overlay page is made again (its `ready`): the answer names the Space.
  controller_.OnOverlayReady(first_);
  const std::vector<std::string> got = ShellMessages(first_);
  EXPECT_EQ(got.back(), Shell(first_, true));
}

TEST_F(IncognitoSpaceLookTest, AnotherWindowsOverlayIsNotTold) {
  Start();
  const ShellId second = framework_.ChromiumBrowser(300);
  host_.RunTasks();
  controller_.OnShellPageReady(second);
  controller_.OnOverlayReady(second);
  host_.RunTasks();
  Key(first_, 100, kVkN, kCtrl | kAlt);
  Arrives(200);
  EXPECT_EQ(ShellMessages(second),
            (std::vector<std::string>{Shell(second, false)}));
}

}  // namespace
}  // namespace phi_client
