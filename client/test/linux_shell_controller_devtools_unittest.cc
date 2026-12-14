// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// F12 and Ctrl+Shift+I run Chromium's developer tools commands
// on the presented Browser, also while the keyboard is in the sidebar.

#include <cstddef>
#include <cstdint>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr uint32_t kShift = phi_framework::kShellKeyShift;
// chrome/app/chrome_command_ids.h.
constexpr char kDevToolsCall[] = "exec 100 40004";
constexpr char kDevToolsToggleCall[] = "exec 100 40237";

class DevToolsKeyTest : public testing::Test {
 protected:
  DevToolsKeyTest() : controller_(&host_, &NoResource, 10, 12) {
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
    host_.RunTasks();
    return shell;
  }
  // The keyboard is in the sidebar: the shell's key callback.
  bool SidebarKey(ShellId shell, int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(shell, 100, vk, modifiers, &handled);
    host_.RunTasks();
    return handled;
  }
  // The keyboard is in the web page and the page left the key alone.
  bool PageKey(int32_t vk, bool ctrl, bool shift) {
    bool handled = false;
    controller_.OnPageKey(100, vk, ctrl, shift, false, &handled);
    host_.RunTasks();
    return handled;
  }
  size_t Calls(const std::string& call) {
    size_t count = 0;
    for (const std::string& made : commands_.calls) {
      count += made == call ? 1 : 0;
    }
    return count;
  }

  FakeShellHost host_;
  FakeCommandHost commands_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(DevToolsKeyTest, F12FromTheSidebarRunsTheToggleOnThePresentedBrowser) {
  const ShellId shell = Open();
  EXPECT_TRUE(SidebarKey(shell, kVkF12, 0));
  EXPECT_EQ(Calls(kDevToolsToggleCall), 1u);
  EXPECT_EQ(Calls(kDevToolsCall), 0u);
  // Again: the toggle again (Chromium closes the tools).
  EXPECT_TRUE(SidebarKey(shell, kVkF12, 0));
  EXPECT_EQ(Calls(kDevToolsToggleCall), 2u);
}

TEST_F(DevToolsKeyTest, CtrlShiftIFromTheSidebarRunsTheMenuRowsCommand) {
  const ShellId shell = Open();
  EXPECT_TRUE(SidebarKey(shell, kVkI, kCtrl | kShift));
  EXPECT_EQ(Calls(kDevToolsCall), 1u);
  EXPECT_EQ(Calls(kDevToolsToggleCall), 0u);
}

// Header rule 22: a key the page left alone comes to the client first, and
// Chromium's accelerators run only when it is not handled (browser_view.cc
// HandleKeyboardEvent). So the page path runs the command once, here.
TEST_F(DevToolsKeyTest, AKeyThePageLeftRunsTheCommandOnceAndIsHandled) {
  Open();
  EXPECT_TRUE(PageKey(kVkF12, false, false));
  EXPECT_EQ(Calls(kDevToolsToggleCall), 1u);
  EXPECT_TRUE(PageKey(kVkI, true, true));
  EXPECT_EQ(Calls(kDevToolsCall), 1u);
}

TEST_F(DevToolsKeyTest, PlaceholderModeRunsNothing) {
  const ShellId shell = Open();
  controller_.OnPlaceholderModeChanged(100, true);
  host_.RunTasks();
  SidebarKey(shell, kVkF12, 0);
  SidebarKey(shell, kVkI, kCtrl | kShift);
  EXPECT_EQ(Calls(kDevToolsToggleCall), 0u);
  EXPECT_EQ(Calls(kDevToolsCall), 0u);
}

TEST_F(DevToolsKeyTest, NoPresentedBrowserRunsNothing) {
  controller_.OnProfileLoaded();
  const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
  bool handled = false;
  controller_.OnShellKey(shell, 0, kVkF12, 0, &handled);
  host_.RunTasks();
  EXPECT_EQ(Calls(kDevToolsToggleCall), 0u);
  EXPECT_TRUE(commands_.calls.empty());
}

}  // namespace
}  // namespace phi_client
