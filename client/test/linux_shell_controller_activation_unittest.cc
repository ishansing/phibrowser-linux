// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The controller tells its owner whether a Phi window is the active window
// (it starts a foreground sync round): at each Phi window's activation, and
// when none is active any more (its deactivation, its close, another window's
// activation). The sync's foreground round and the held device-key reads
// follow it (client/sync_gate.h PhiWindowFocus).

#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class ShellActivationTest : public testing::Test {
 protected:
  ShellActivationTest() : controller_(&host_, &NoResource, 10, 7) {
    source_.spaces = {Space("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetTabBackend(&backend_);
    controller_.SetOverlayPort(&port_);
    controller_.SetPhiWindowActivation(
        [this](bool active) { told_.push_back(active); });
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    return shell;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend backend_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  std::vector<bool> told_;
};

TEST_F(ShellActivationTest, EachActivationAndTheEndOfTheLastAreTold) {
  const ShellId shell = Start();
  ASSERT_NE(0, shell);
  told_.clear();
  controller_.OnShellActivated(shell);
  controller_.OnShellActivated(shell);
  controller_.OnShellDeactivated(shell);
  EXPECT_EQ((std::vector<bool>{true, true, false}), told_);
}

TEST_F(ShellActivationTest, ADeactivationWithoutAnActivePhiWindowIsNotTold) {
  const ShellId shell = Start();
  ASSERT_NE(0, shell);
  told_.clear();
  controller_.OnShellDeactivated(shell);
  EXPECT_TRUE(told_.empty());
}

TEST_F(ShellActivationTest, AnotherWindowsActivationEndsThePhiWindows) {
  const ShellId shell = Start();
  ASSERT_NE(0, shell);
  told_.clear();
  controller_.OnShellActivated(shell);
  controller_.OnShellActivated(shell + 1000);  // Not a Phi window.
  controller_.OnShellActivated(shell + 1000);
  EXPECT_EQ((std::vector<bool>{true, false}), told_);
}

}  // namespace
}  // namespace phi_client
