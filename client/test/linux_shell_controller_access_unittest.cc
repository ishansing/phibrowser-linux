// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The access gate: every path that opens a Phi window asks it. Mac
// and Windows both keep the windows shut while login is required: Mac
// registers the Browser as a hidden "dangling" window
// (SpaceSessionControllersManager.swift:121-131), Windows refuses to open a
// shell of its own (phi_coordinator.cc:821-824, :2425-2440).

#include <string>
#include <vector>
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/pinned_tabs.h"
#include "client/test/fake_pin_store.h"

#include "client/linux_shell_controller.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = false;
};

class AccessGateTest : public testing::Test {
 protected:
  AccessGateTest() : controller_(&host_, &NoResource, 10, 9) {
    source_.spaces = {Space("default-space"), Space("s2", "Profile 2")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetAccessGate(&gate_);
  }
  void TearDown() override { host_.RunTasks(); }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeGate gate_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(AccessGateTest, ABlockedProfileLoadOpensNoWindow) {
  controller_.OnProfileLoaded();
  EXPECT_EQ(0, host_.create_calls);
  EXPECT_TRUE(host_.shows.empty());
}

TEST_F(AccessGateTest, ABlockedBrowserGetsNoShellOfItsOwn) {
  controller_.OnProfileLoaded();
  // The startup Browser, then a second one (Ctrl+N, a link): neither makes a
  // Phi window.
  EXPECT_EQ(0, framework_.ChromiumBrowser(100));
  EXPECT_EQ(0, framework_.ChromiumBrowser(101));
  EXPECT_EQ(0, host_.create_calls);
}

TEST_F(AccessGateTest, ABlockedBrowserDoesNotJoinAnOpenWindow) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  const ShellId first = host_.shows[0];
  framework_.ChromiumBrowser(100);
  // Access is withdrawn (sign-out under way): a late Browser opens nothing.
  gate_.open = false;
  EXPECT_EQ(0, framework_.ChromiumBrowser(101));
  EXPECT_EQ(1, host_.create_calls);
  EXPECT_EQ(1u, host_.shows.size());
  EXPECT_EQ(first, host_.shows[0]);
}

TEST_F(AccessGateTest, GrantingAccessOpensTheDefaultWindowOnce) {
  controller_.OnProfileLoaded();
  gate_.open = true;
  controller_.OpenPhiWindow();
  EXPECT_EQ(1, host_.create_calls);
  ASSERT_EQ(1u, host_.shows.size());
  // The window needs a Browser: the default Space's profile is asked for.
  ASSERT_EQ(1u, instances_.requested_profiles.size());
  EXPECT_EQ("Default", instances_.requested_profiles[0]);
  // A second grant (or the late first profile) does not open another.
  controller_.OpenPhiWindow();
  controller_.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
}

TEST_F(AccessGateTest, TheRequestedBrowserLandsInTheNewWindow) {
  controller_.OnProfileLoaded();
  gate_.open = true;
  controller_.OpenPhiWindow();
  const ShellId shell = host_.shows[0];
  EXPECT_EQ(shell, framework_.RequestedBrowser(200, 1));
  EXPECT_EQ(1u, instances_.bound.size());
  EXPECT_EQ(200, instances_.bound[0].first);
}

TEST_F(AccessGateTest, GrantingBeforeAnyProfileWaitsForTheProfile) {
  gate_.open = true;
  controller_.OpenPhiWindow();
  EXPECT_EQ(0, host_.create_calls);  // No profile loaded yet.
  controller_.OnProfileLoaded();     // The normal path takes over.
  EXPECT_EQ(1, host_.create_calls);
}

TEST_F(AccessGateTest, CloseAllWindowsClosesEveryOneAndTheirBrowsers) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  framework_.ChromiumBrowser(100);
  // Two more windows, each with its Browser (Ctrl+N twice).
  framework_.ChromiumBrowser(101);
  framework_.ChromiumBrowser(102);
  ASSERT_EQ(3, host_.create_calls);

  controller_.CloseAllWindows();

  EXPECT_EQ(3u, host_.closes.size());
  // Every shell was forced closed (rule 5/16), none asked politely.
  EXPECT_TRUE(host_.close_requests.empty());
  // The controller holds no window any more: a Browser has no shell.
  gate_.open = false;
  EXPECT_EQ(0, framework_.ChromiumBrowser(103));
}

// The sign-out discard empties Undo Close synchronously, so it must
// wait for the closed windows' Browsers to be gone (phi_framework_api.h:985-
// 990: the Windows client "closes their tabs first"); CloseShell only asks them
// to close (phi_linux_shell_api.h rule 16).
TEST_F(AccessGateTest, AfterCloseAllTheWaitEndsWhenTheirBrowsersAreGone) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  controller_.CloseAllWindows();
  int done = 0;
  controller_.AfterClosedBrowsersGone([&done] { ++done; });
  host_.RunTasks();
  EXPECT_EQ(0, done);
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  EXPECT_EQ(0, done);
  controller_.OnBrowserWindowClosing(101);
  EXPECT_EQ(0, done) << "not from inside the closing callback (rule 4)";
  host_.RunTasks();
  EXPECT_EQ(1, done);
  host_.RunTasks();
  EXPECT_EQ(1, done);
}

TEST_F(AccessGateTest, WithNoBrowserToWaitForTheWaitEndsFromATask) {
  gate_.open = true;
  controller_.OnProfileLoaded();  // A window whose Browser has not come.
  controller_.CloseAllWindows();
  int done = 0;
  controller_.AfterClosedBrowsersGone([&done] { ++done; });
  EXPECT_EQ(0, done);
  host_.RunTasks();
  EXPECT_EQ(1, done);
}

TEST_F(AccessGateTest, AfterCloseAllTheNextGrantOpensAFreshWindow) {
  gate_.open = true;
  controller_.OnProfileLoaded();
  framework_.ChromiumBrowser(100);
  framework_.ChromiumBrowser(101);
  controller_.CloseAllWindows();
  gate_.open = false;

  gate_.open = true;
  controller_.OpenPhiWindow();
  EXPECT_EQ(3, host_.create_calls);  // Two before, one new.
  EXPECT_EQ(3u, host_.shows.size());
  const ShellId fresh = host_.shows.back();
  EXPECT_EQ(fresh, framework_.RequestedBrowser(300, 1));
}

// A data account switch gives the controller another store: its pinned
// records and Spaces replace the old ones (the old store is gone).
TEST_F(AccessGateTest, ANewSpaceSourceBringsItsOwnSpacesAndPins) {
  FakeTabBackend tabs;
  controller_.SetTabBackend(&tabs);
  FakePinStore* old_pins = &source_.pins;
  PinRecord old_pin;
  old_pin.guid = "PIN-OLD";
  old_pin.url = "https://old/";
  old_pins->records.push_back(old_pin);
  controller_.SetSpaces(&source_, &instances_);  // Same source: kept.

  FakeSpaceSource other;
  other.spaces = {Space("b-space")};
  PinRecord new_pin;
  new_pin.guid = "PIN-NEW";
  new_pin.url = "https://new/";
  other.pins.records.push_back(new_pin);
  controller_.SetSpaces(&other, &instances_);

  gate_.open = true;
  controller_.OnProfileLoaded();
  ASSERT_EQ(1u, host_.shows.size());
  framework_.ChromiumBrowser(100);
  controller_.OnShellPageReady(host_.shows[0]);
  host_.RunTasks();
  std::string all;
  for (const FakeShellHost::Post& post : host_.posts) {
    all += post.json;
  }
  EXPECT_NE(std::string::npos, all.find("b-space"));
  EXPECT_EQ(std::string::npos, all.find("s2"));
  EXPECT_NE(std::string::npos, all.find("PIN-NEW"));
  EXPECT_EQ(std::string::npos, all.find("PIN-OLD"));
}

TEST_F(AccessGateTest, WithoutAGateNothingChanges) {
  LinuxShellController plain(&host_, &NoResource, 10, 9);
  plain.OnProfileLoaded();
  EXPECT_EQ(1, host_.create_calls);
}

}  // namespace
}  // namespace phi_client
