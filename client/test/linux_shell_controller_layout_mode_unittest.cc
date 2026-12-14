// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The layout mode (Mac LayoutMode, PhiPreferences.swift:30-33)
// reaches every shell page as the slice `layout_mode`; a change tells every
// open Phi window at once (Mac applies a new mode to every window without a
// restart). The page
// draws the web header from it; the client computes no new rectangle.

#include <set>
#include <string>
#include <utility>
#include <vector>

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
using phi_framework::kShellKeyShift;
using phi_framework::ShellId;

class LayoutModeShellTest : public IncognitoSpaceTest {
 protected:
  std::vector<std::string> PostsTo(ShellId shell) const {
    std::vector<std::string> posts;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell) {
        posts.push_back(Canonical(post.json));
      }
    }
    return posts;
  }
};

constexpr char kBalanced[] =
    R"({"v":1,"type":"state","state":{"layout_mode":"balanced"}})";
constexpr char kPerformance[] =
    R"({"v":1,"type":"state","state":{"layout_mode":"performance"}})";

TEST_F(LayoutModeShellTest, AChangeIsOneSliceToEveryWindow) {
  const ShellId a = Start();
  tabs_.windows[300] = ThreeTabs();
  const ShellId b = framework_.ChromiumBrowser(300);
  ASSERT_NE(b, 0);
  controller_.OnShellPageReady(b);
  host_.RunTasks();
  host_.posts.clear();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  EXPECT_EQ(PostsTo(a), CanonicalAll({kBalanced}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({kBalanced}));
  EXPECT_EQ(LayoutMode::kBalanced, controller_.layout_mode());
  host_.posts.clear();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  EXPECT_TRUE(host_.posts.empty());
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  EXPECT_EQ(PostsTo(a), CanonicalAll({kPerformance}));
  EXPECT_EQ(PostsTo(b), CanonicalAll({kPerformance}));
}

TEST_F(LayoutModeShellTest, TheFullStateCarriesTheModeOnceKnown) {
  const ShellId a = Start();
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  ASSERT_FALSE(PostsTo(a).empty());
  EXPECT_EQ(PostsTo(a)[0].find("layout_mode"), std::string::npos);
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  EXPECT_NE(PostsTo(a)[0].find(R"("layout_mode":"balanced")"),
            std::string::npos)
      << PostsTo(a)[0];
}

TEST_F(LayoutModeShellTest, AWindowOpenedLaterIsToldTheModeInItsFullState) {
  Start();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  tabs_.windows[300] = ThreeTabs();
  const ShellId b = framework_.ChromiumBrowser(300);
  ASSERT_NE(b, 0);
  host_.posts.clear();
  controller_.OnShellPageReady(b);
  ASSERT_FALSE(PostsTo(b).empty());
  EXPECT_NE(PostsTo(b)[0].find(R"("layout_mode":"balanced")"),
            std::string::npos)
      << PostsTo(b)[0];
}

// The corner island is for Performance only (rule 62). Under Balanced the
// page draws the trailing window buttons in the web header itself, so the
// framework's island is switched off, at once and for every Phi window.
using IslandCalls = std::vector<std::pair<ShellId, bool>>;

TEST_F(LayoutModeShellTest, TheIslandFollowsTheModeOfEveryWindow) {
  const ShellId a = Start();
  tabs_.windows[300] = ThreeTabs();
  const ShellId b = framework_.ChromiumBrowser(300);
  ASSERT_NE(b, 0);
  controller_.OnShellPageReady(b);
  host_.RunTasks();
  // Performance is the default: the island needs no call to be on.
  EXPECT_TRUE(host_.island_enabled.empty());
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  ASSERT_EQ(2u, host_.island_enabled.size());
  EXPECT_EQ((std::set<ShellId>{a, b}),
            (std::set<ShellId>{host_.island_enabled[0].first,
                               host_.island_enabled[1].first}));
  for (const auto& call : host_.island_enabled) {
    EXPECT_FALSE(call.second);
  }
  host_.island_enabled.clear();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  EXPECT_TRUE(host_.island_enabled.empty());
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  ASSERT_EQ(2u, host_.island_enabled.size());
  for (const auto& call : host_.island_enabled) {
    EXPECT_TRUE(call.second);
  }
  EXPECT_NE(host_.island_enabled[0].first, host_.island_enabled[1].first);
}

TEST_F(LayoutModeShellTest, AWindowOpenedUnderBalancedNeverHasTheIsland) {
  const ShellId a = Start();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  ASSERT_EQ((IslandCalls{{a, false}}), host_.island_enabled);
  host_.island_enabled.clear();
  host_.shows.clear();
  tabs_.windows[300] = ThreeTabs();
  const ShellId b = framework_.ChromiumBrowser(300);
  ASSERT_NE(b, 0);
  // Only the new window is called, and before it is shown (a window shows
  // when ShowShell is called: no island pixel can be there before).
  EXPECT_EQ((IslandCalls{{b, false}}), host_.island_enabled);
}

TEST_F(LayoutModeShellTest, AWindowOpenedUnderPerformanceGetsNoCall) {
  Start();
  tabs_.windows[300] = ThreeTabs();
  ASSERT_NE(framework_.ChromiumBrowser(300), 0);
  EXPECT_TRUE(host_.island_enabled.empty());
}

// The one entry point. A menu row or the chord stores the mode through
// the callback the owner sets (as the settings cards do, ClientDelegate::
// SetLayoutMode); the fake store also hands the new mode back as
// SettingsChanged does.
class LayoutChoiceTest : public LayoutModeShellTest {
 protected:
  void SetUp() override {
    controller_.SetLayoutModeStore([this](LayoutMode mode) {
      stored_.push_back(mode);
      controller_.SetLayoutMode(mode);
    });
  }
  void Chord(ShellId shell) {
    Key(shell, 100, kVkL, kShellKeyCtrl | kShellKeyShift);
  }
  std::vector<LayoutMode> stored_;
};

TEST_F(LayoutChoiceTest, ApplyLayoutChoiceStoresOnceThroughTheCallback) {
  Start();
  controller_.ApplyLayoutChoice(LayoutMode::kBalanced);
  ASSERT_EQ(1u, stored_.size());
  EXPECT_EQ(LayoutMode::kBalanced, stored_[0]);
  controller_.ApplyLayoutChoice(LayoutMode::kPerformance);
  ASSERT_EQ(2u, stored_.size());
  EXPECT_EQ(LayoutMode::kPerformance, stored_[1]);
}

TEST_F(LayoutChoiceTest, WithoutAnOwnerNothingHappens) {
  Start();
  controller_.SetLayoutModeStore(nullptr);
  controller_.ApplyLayoutChoice(LayoutMode::kBalanced);
  EXPECT_TRUE(stored_.empty());
}

// Mac CommandDispatcher.swift:154-159: Balanced -> Performance, any other
// mode -> Balanced. A stored value this client does not know reads as the
// default, which is Balanced, so the chord gives Performance.
TEST_F(LayoutChoiceTest, TheChordTogglesBalancedAndPerformance) {
  const ShellId shell = Start();
  // The delegate tells the controller the stored mode at start; a user
  // without one reads the default.
  ASSERT_EQ(LayoutMode::kBalanced, kDefaultLayoutMode);
  controller_.SetLayoutMode(kDefaultLayoutMode);
  Chord(shell);
  EXPECT_EQ((std::vector<LayoutMode>{LayoutMode::kPerformance}), stored_);
  Chord(shell);
  EXPECT_EQ((std::vector<LayoutMode>{LayoutMode::kPerformance,
                                     LayoutMode::kBalanced}),
            stored_);
}

// The "..." rows and the tab area's rows run the same commands.
TEST_F(LayoutChoiceTest, BothMenusStoreTheChosenModeAndTickTheCurrentOne) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  ChooseIn(shell, "app_layout_balanced");
  EXPECT_EQ((std::vector<LayoutMode>{LayoutMode::kBalanced}), stored_);
  OpenAreaMenu(shell);
  EXPECT_NE(std::string::npos, LastMenu(shell).find("layout_balanced"));
  ChooseIn(shell, "layout_performance");
  EXPECT_EQ((std::vector<LayoutMode>{LayoutMode::kBalanced,
                                     LayoutMode::kPerformance}),
            stored_);
  OpenAppMenu(shell);
  ChooseIn(shell, "app_layout_performance");
  OpenAreaMenu(shell);
  ChooseIn(shell, "layout_balanced");
  EXPECT_EQ(4u, stored_.size());
  EXPECT_EQ(LayoutMode::kBalanced, stored_[3]);
}

}  // namespace
}  // namespace phi_client
