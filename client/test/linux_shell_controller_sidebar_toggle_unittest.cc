// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Hiding and showing the sidebar of a Balanced Phi window. Mac
// keeps one value for every shell window (PhiPreferences.swift:368-375,
// "One state for both sides and every shell window"), read when a window is
// made (ShellSplitViewController.swift:493-510); the toggle acts on the
// active window only (AppController+Menu.swift:1437-1449) and does nothing
// in the traditional layout (BrowserState.swift:1562-1568). The page draws
// the sidebar; the client tells it `sidebar.hidden` (protocol/README.md).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_shell_host.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::kShellKeyCtrl;
using phi_framework::ShellId;

class SidebarToggleTest : public IncognitoSpaceTest {
 protected:
  void SetUp() override {
    controller_.SetSidebarHidden(
        false, [this](bool hidden) { stored_.push_back(hidden); });
    controller_.SetLayoutMode(LayoutMode::kBalanced);
  }
  void CtrlS(ShellId shell, int64_t window) {
    Key(shell, window, kVkS, kShellKeyCtrl);
  }
  // The sidebar slices posted to `shell`, as compact JSON with sorted keys.
  std::vector<std::string> SidebarSlices(ShellId shell) const {
    std::vector<std::string> slices;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell != shell) {
        continue;
      }
      if (std::optional<base::Value> slice = StateSlice(post.json, "sidebar")) {
        slices.push_back(Canonical(*slice));
      }
    }
    return slices;
  }
  // Whether the full state `shell`'s page gets now says hidden.
  bool FullStateHidden(ShellId shell) {
    host_.posts.clear();
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell != shell) {
        continue;
      }
      if (std::optional<base::Value> slice = StateSlice(post.json, "sidebar")) {
        return slice->is_dict() &&
               slice->GetDict().FindBool("hidden").value_or(false);
      }
    }
    ADD_FAILURE() << "no sidebar slice in the full state";
    return false;
  }
  ShellId Second(int64_t window) {
    tabs_.windows[window] = ThreeTabs();
    const ShellId shell = framework_.ChromiumBrowser(window);
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    return shell;
  }
  std::vector<bool> stored_;
};

// Mac AppController+Menu.swift:1437-1449: the active window only; the value
// is stored (PhiPreferences.swift:368-375) and a window made later reads it
// (ShellSplitViewController.swift:493-510).
TEST_F(SidebarToggleTest, SidebarToggleHidesTheFocusedWindowOnlyAndStores) {
  const ShellId a = Start();
  const ShellId b = Second(300);
  host_.posts.clear();
  CtrlS(a, 100);
  EXPECT_EQ(SidebarSlices(a),
            std::vector<std::string>({R"({"hidden":true,"width":240})"}));
  EXPECT_TRUE(SidebarSlices(b).empty());
  EXPECT_EQ(std::vector<bool>({true}), stored_);
  EXPECT_FALSE(FullStateHidden(b));
  const ShellId c = Second(500);
  EXPECT_TRUE(FullStateHidden(c));
  host_.posts.clear();
  CtrlS(a, 100);
  EXPECT_EQ(SidebarSlices(a), std::vector<std::string>({R"({"width":240})"}));
  EXPECT_EQ(std::vector<bool>({true, false}), stored_);
}

// In Performance the command does nothing and the value
// is untouched; the window keeps its own state for Balanced (Mac:
// BrowserState.swift:1564, the traditional layout returns).
TEST_F(SidebarToggleTest, SidebarToggleDoesNothingInPerformance) {
  const ShellId a = Start();
  CtrlS(a, 100);
  ASSERT_EQ(std::vector<bool>({true}), stored_);
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  host_.posts.clear();
  CtrlS(a, 100);  // Key() asserts it is taken.
  EXPECT_TRUE(SidebarSlices(a).empty());
  EXPECT_EQ(std::vector<bool>({true}), stored_);
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  EXPECT_TRUE(FullStateHidden(a));
}

// A standalone Incognito window opens shown whatever is
// stored, toggles itself and stores nothing (Mac MainSplitViewController.
// swift:14-20 keeps its own split).
TEST_F(SidebarToggleTest,
       SidebarToggleIncognitoWindowStartsShownAndNeverStores) {
  controller_.SetSidebarHidden(
      true, [this](bool hidden) { stored_.push_back(hidden); });
  Start();
  tabs_.windows[700] = ThreeTabs();
  const ShellId incognito = framework_.IncognitoBrowser(700);
  ASSERT_NE(0, incognito);
  controller_.OnShellPageReady(incognito);
  host_.RunTasks();
  EXPECT_FALSE(FullStateHidden(incognito));
  host_.posts.clear();
  CtrlS(incognito, 700);
  EXPECT_EQ(SidebarSlices(incognito),
            std::vector<std::string>({R"({"hidden":true,"width":240})"}));
  CtrlS(incognito, 700);
  EXPECT_TRUE(stored_.empty());
  // A normal window opened next reads the stored value, not the Incognito
  // window's.
  EXPECT_TRUE(FullStateHidden(Second(800)));
}

// Mac AppController+Menu.swift:3584-3611: not in the placeholder-disabled
// list; the command needs the window, not a page.
TEST_F(SidebarToggleTest, SidebarToggleWorksInAPlaceholderWindow) {
  const ShellId a = Start();
  controller_.OnPlaceholderModeChanged(100, true);
  host_.RunTasks();
  host_.posts.clear();
  CtrlS(a, 100);
  EXPECT_EQ(std::vector<bool>({true}), stored_);
  EXPECT_EQ(SidebarSlices(a),
            std::vector<std::string>({R"({"hidden":true,"width":240})"}));
}

// The head-row and header buttons (Mac WebContentHeader.swift:248-249,
// SidebarHeaderView.swift:955-957) and the "..." row run the same command for
// their own window; extra members of the message are ignored.
TEST_F(SidebarToggleTest, SidebarTogglePageButtonAndMenuRowActOnTheirWindow) {
  const ShellId a = Start();
  const ShellId b = Second(300);
  host_.posts.clear();
  Page(b, R"({"v":1,"type":"toggle_sidebar","extra":1})");
  EXPECT_EQ(SidebarSlices(b),
            std::vector<std::string>({R"({"hidden":true,"width":240})"}));
  EXPECT_TRUE(SidebarSlices(a).empty());
  OpenAppMenu(a);
  ChooseIn(a, "app_toggle_sidebar");
  EXPECT_EQ(SidebarSlices(a),
            std::vector<std::string>({R"({"hidden":true,"width":240})"}));
  EXPECT_EQ(std::vector<bool>({true, true}), stored_);
}

}  // namespace
}  // namespace phi_client
