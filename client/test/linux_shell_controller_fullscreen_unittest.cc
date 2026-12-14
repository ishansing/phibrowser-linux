// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Phi window's fullscreen (shell ABI 12, rule 37).

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr int32_t kVkF11 = 0x7A;
constexpr int32_t kEnter = phi_framework::kShellWindowEnterFullscreen;
constexpr int32_t kExit = phi_framework::kShellWindowExitFullscreen;

class FullscreenTest : public testing::Test {
 protected:
  FullscreenTest() : controller_(&host_, &NoResource, 10, 12) {
    source_.spaces = {Space("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    controller_.OnShellPageReady(shell);
    host_.posts.clear();
    return shell;
  }
  // Chromium's logical state of instance 100 changes.
  void Hosted(int64_t window, bool fullscreen) {
    bool handled = false;
    controller_.OnHostedWindowFullscreen(window, fullscreen, &handled);
  }
  // The actions the host got, as "shell:action", after the posted tasks ran.
  std::vector<std::pair<ShellId, int32_t>> Actions() {
    Settle();
    return host_.window_actions;
  }
  // A command is a task that posts the window's own task.
  void Settle() {
    for (int i = 0; i < 4 && !host_.tasks.empty(); ++i) {
      host_.RunTasks();
    }
  }
  bool PostedContentFullscreen(ShellId shell, bool active) {
    const std::string want =
        std::string("\"content_fullscreen\":{\"active\":") +
        (active ? "true" : "false") + "}";
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell && post.json.find(want) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  FakeShellHost host_;
  FakeCommandHost commands_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(FullscreenTest,
       TheWindowIsAskedAtOnceNotFromALaterTask) {  // send-back 2, 2
  // The framework must know the asked state before any task of its own that
  // follows the window runs, so the call is made inside Chromium's request,
  // not after it.
  const ShellId shell = Open();
  Hosted(100, true);
  EXPECT_EQ(host_.window_actions,
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kEnter}}));
}

TEST_F(FullscreenTest, ANewPhiWindowIs1280By860) {  // A Linux choice.
  controller_.OnProfileLoaded();
  EXPECT_EQ(host_.last_width, 1280);
  EXPECT_EQ(host_.last_height, 860);
}

TEST_F(FullscreenTest, F11FromTheWebPageAsksTheWindowForFullscreenAndBack) {
  const ShellId shell = Open();
  bool handled = false;
  controller_.OnPageKey(100, kVkF11, false, false, false, &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kEnter}}));
  controller_.OnShellFrame(shell, phi_framework::kShellFrameFullscreen, ":");
  host_.window_actions.clear();
  handled = false;
  controller_.OnShellKey(shell, 100, kVkF11, 0, &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kExit}}));
}

TEST_F(FullscreenTest, F11InTheSidebarPageWorksToo) {
  const ShellId shell = Open();
  bool handled = false;
  controller_.OnShellKey(shell, 0, kVkF11, 0, &handled);
  EXPECT_TRUE(handled);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kEnter}}));
}

TEST_F(FullscreenTest, APageRequestFullscreensTheWindowAndItsEndLeavesIt) {
  const ShellId shell = Open();
  Hosted(100, true);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kEnter}}));
  controller_.OnShellFrame(shell, phi_framework::kShellFrameFullscreen, ":");
  host_.window_actions.clear();
  Hosted(100, false);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kExit}}));
}

TEST_F(FullscreenTest, AWindowTheUserFullscreenedStaysWhenAPageEnds) {
  const ShellId shell = Open();
  bool handled = false;
  controller_.OnShellKey(shell, 100, kVkF11, 0, &handled);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameFullscreen, ":");
  Settle();
  host_.window_actions.clear();
  // Chromium follows the window (the page finds it fullscreen): no request.
  controller_.OnShellFrame(shell,
                           phi_framework::kShellFrameFullscreen |
                               phi_framework::kShellFrameContentFullscreen,
                           ":");
  controller_.OnShellFrame(shell, phi_framework::kShellFrameFullscreen, ":");
  EXPECT_TRUE(Actions().empty());
}

TEST_F(FullscreenTest, APageOfAnotherPhiWindowFullscreensThatWindowOnly) {
  const ShellId first = Open();
  // Chromium's own Browser: a new window.
  const ShellId second = framework_.ChromiumBrowser(101);
  ASSERT_NE(second, 0);
  ASSERT_NE(second, first);
  Hosted(101, true);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{second, kEnter}}));
}

constexpr uint32_t kContent = phi_framework::kShellFrameContentFullscreen;

TEST_F(FullscreenTest, ThePageIsToldWhenItsPresentedInstanceHasAFullscreenTab) {
  const ShellId shell = Open();
  controller_.OnShellFrame(shell, kContent, ":");
  EXPECT_TRUE(PostedContentFullscreen(shell, true));
  host_.posts.clear();
  controller_.OnShellFrame(shell, 0, ":");
  EXPECT_TRUE(PostedContentFullscreen(shell, false));
}

TEST_F(FullscreenTest,
       TheStateIsTheFrameBitsNotAnOrderOfCallbacks) {  // review 6
  // The framework reads the Browser's own state: two tabs of one Browser that
  // enter and leave in any order cannot erase each other, there is only the
  // bit. The page hears each change once.
  const ShellId shell = Open();
  controller_.OnShellFrame(shell, kContent, ":");
  host_.posts.clear();
  controller_.OnShellFrame(shell, kContent | phi_framework::kShellFrameActive,
                           ":");
  EXPECT_FALSE(PostedContentFullscreen(shell, false));
  EXPECT_FALSE(PostedContentFullscreen(shell, true));
}

TEST_F(FullscreenTest, ThePageGetsTheStateInTheWholeStateToo) {
  const ShellId shell = Open();
  controller_.OnShellFrame(shell, kContent, ":");
  host_.posts.clear();
  controller_.OnShellPageReady(shell);
  EXPECT_TRUE(PostedContentFullscreen(shell, true));
}

TEST_F(FullscreenTest, TheOwnersBrowserGoingLeavesTheUsersWindowFullscreen) {
  // Mac: the owner is a weak reference (SpaceManager.swift:11412), so a
  // destroyed owner is nobody's and the window stays as it is; the user's F11
  // is the way out. The page's flag follows the frame bit.
  const ShellId shell = Open();
  Hosted(100, true);
  Settle();
  controller_.OnShellFrame(
      shell, phi_framework::kShellFrameFullscreen | kContent, ":");
  host_.window_actions.clear();
  controller_.OnBrowserWindowClosing(100);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameFullscreen, ":");
  EXPECT_TRUE(PostedContentFullscreen(shell, false));
  bool handled = false;
  controller_.OnShellKey(shell, 0, kVkF11, 0, &handled);
  EXPECT_EQ(Actions(),
            (std::vector<std::pair<ShellId, int32_t>>{{shell, kExit}}));
}

}  // namespace
}  // namespace phi_client
