// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar width is kept per account. Mac ShellSplitViewController
// .swift:478 (0.3 s after the drag), :484-495 (read at open), :555-570 (write
// at close); AccountUserDefaults.swift:391-407.

#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/space_model.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

std::string Width(int w) {
  return R"({"v":1,"type":"set_sidebar_width","width":)" + std::to_string(w) +
         "}";
}

class SidebarWidthKeptTest : public testing::Test {
 protected:
  SidebarWidthKeptTest() : controller_(&host_, &NoResource, 10, 5) {
    SpaceInfo space;
    space.id = "default-space";
    space.name = "Name";
    space.color = "#112233";
    space.profile_id = "Default";
    source_.spaces = {space};
    controller_.SetSpaces(&source_, &instances_);
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    return host_.shows.empty() ? 0 : host_.shows.back();
  }
  // The posted tasks that carry the 300 ms delay.
  void RunDebounce() { host_.RunTasks(); }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(SidebarWidthKeptTest, ANewWindowGetsTheStoredWidth) {
  source_.sidebar_width = 333;
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar", R"({"width":333})"))
      << host_.posts.back().json;
}

TEST_F(SidebarWidthKeptTest, AStoredWidthBelowTheMinimumGivesTheDefault) {
  source_.sidebar_width = 100;
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar", R"({"width":240})"))
      << host_.posts.back().json;
}

TEST_F(SidebarWidthKeptTest, TheDragIsWrittenOnceAfterTheDelay) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell, Width(300).c_str());
  controller_.OnShellPageMessage(shell, Width(310).c_str());
  controller_.OnShellPageMessage(shell, Width(320).c_str());
  EXPECT_TRUE(source_.saved_widths.empty());
  bool delayed = false;
  for (const auto& task : host_.tasks) {
    delayed = delayed || task.delay_ms == 300;
  }
  EXPECT_TRUE(delayed);
  RunDebounce();
  ASSERT_EQ(1u, source_.saved_widths.size());
  EXPECT_EQ(320, source_.saved_widths[0]);
}

TEST_F(SidebarWidthKeptTest, TheWidthIsWrittenAtOnceWhenTheWindowCloses) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell, Width(280).c_str());
  EXPECT_TRUE(source_.saved_widths.empty());
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  ASSERT_EQ(1u, source_.saved_widths.size());
  EXPECT_EQ(280, source_.saved_widths[0]);
  // The late timer finds no window and writes nothing more.
  RunDebounce();
  EXPECT_EQ(1u, source_.saved_widths.size());
}

// Ctrl+Q: the framework closes the Browsers and the process ends, so the
// width must be written before the request goes on.
TEST_F(SidebarWidthKeptTest, TheWidthIsWrittenWhenTheUserQuits) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell, Width(290).c_str());
  EXPECT_TRUE(source_.saved_widths.empty());
  controller_.RequestQuit();
  ASSERT_EQ(1u, source_.saved_widths.size());
  EXPECT_EQ(290, source_.saved_widths[0]);
}

TEST_F(SidebarWidthKeptTest, TheWidthIsWrittenWhenTheUserAsksToCloseTheWindow) {
  ShellId shell = Open();
  controller_.OnShellPageMessage(shell, Width(290).c_str());
  controller_.OnShellCloseRequested(shell);
  ASSERT_EQ(1u, source_.saved_widths.size());
  EXPECT_EQ(290, source_.saved_widths[0]);
}

TEST_F(SidebarWidthKeptTest, AWindowThatWasNeverDraggedWritesNothingAtClose) {
  source_.sidebar_width = 333;
  ShellId shell = Open();
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  EXPECT_TRUE(source_.saved_widths.empty());
}

TEST_F(SidebarWidthKeptTest, OpenWindowsDoNotFollowAnotherWindowsWidth) {
  ShellId first = Open();
  framework_.ChromiumBrowser(100);
  controller_.OnShellPageReady(first);
  controller_.OnShellPageMessage(first, Width(400).c_str());
  RunDebounce();
  // Ctrl+N: a Browser of Chromium's own gets a shell of its own.
  ShellId second = framework_.ChromiumBrowser(300);
  ASSERT_NE(0, second);
  ASSERT_NE(first, second);
  controller_.OnShellPageReady(second);
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar", R"({"width":400})"));
  host_.posts.clear();
  controller_.OnShellPageMessage(second, Width(250).c_str());
  RunDebounce();
  controller_.OnShellPageReady(first);
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar", R"({"width":400})"))
      << host_.posts.back().json;
}

// With window buttons drawn in the head row the sidebar is
// never narrower than that row needs; the width the user chose is kept as it
// is.
constexpr char kLayoutLeft3[] = "close,minimize,maximize:";
constexpr char kLayoutRight[] = ":minimize,maximize,close";

TEST_F(SidebarWidthKeptTest, ALayoutWithButtonsOnTheLeftWidensANarrowSidebar) {
  source_.sidebar_width = 200;
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  host_.posts.clear();
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutLeft3);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar",
                      R"({"width":230,"min_width":230})"))
      << host_.posts.back().json;
  // The chosen width is not replaced: it is not written, and the layout
  // going back to the right gives it back.
  host_.posts.clear();
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutRight);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar", R"({"width":200})"))
      << host_.posts.back().json;
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  EXPECT_TRUE(source_.saved_widths.empty());
}

TEST_F(SidebarWidthKeptTest, AWideSidebarIsNotTouchedByTheLayout) {
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  host_.posts.clear();
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutLeft3);
  // Only the limit is new: the width stays 240.
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar",
                      R"({"width":240,"min_width":230})"))
      << host_.posts.back().json;
}

TEST_F(SidebarWidthKeptTest, TheDragStopsAtTheNarrowestWidth) {
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutLeft3);
  host_.posts.clear();
  controller_.OnShellPageMessage(shell, Width(193).c_str());
  RunDebounce();
  ASSERT_EQ(1u, source_.saved_widths.size());
  EXPECT_EQ(230, source_.saved_widths[0]);
  EXPECT_TRUE(SliceIs(host_.posts.back().json, "sidebar",
                      R"({"width":230,"min_width":230})"))
      << host_.posts.back().json;
}

// The head row holds fewer buttons in Balanced, so its narrowest width
// follows the mode; a change of it goes to the page with the mode, at once,
// and the width the user chose stays as stored (as a frame change does).
TEST_F(SidebarWidthKeptTest, AModeChangeThatMovesTheLimitSendsItAtOnce) {
  source_.sidebar_width = 200;
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutLeft3);
  host_.posts.clear();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_EQ(R"({"state":{"layout_mode":"balanced"},"type":"state","v":1})",
            host_.posts[0].json);
  EXPECT_TRUE(SliceIs(host_.posts[1].json, "sidebar", R"({"width":200})"))
      << host_.posts[1].json;
  host_.posts.clear();
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  ASSERT_EQ(2u, host_.posts.size());
  EXPECT_TRUE(SliceIs(host_.posts[1].json, "sidebar",
                      R"({"width":230,"min_width":230})"))
      << host_.posts[1].json;
  RunDebounce();
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  EXPECT_TRUE(source_.saved_widths.empty());
}

TEST_F(SidebarWidthKeptTest, AModeChangeThatKeepsTheLimitSendsOnlyTheMode) {
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutRight);
  host_.posts.clear();
  controller_.SetLayoutMode(LayoutMode::kBalanced);
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(R"({"state":{"layout_mode":"balanced"},"type":"state","v":1})",
            host_.posts[0].json);
}

TEST_F(SidebarWidthKeptTest, AskingForTheWidthItHasChoosesNothing) {
  source_.sidebar_width = 200;
  ShellId shell = Open();
  controller_.OnShellPageReady(shell);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameActive,
                           kLayoutLeft3);
  controller_.OnShellPageMessage(shell, Width(200).c_str());
  RunDebounce();
  EXPECT_TRUE(source_.saved_widths.empty());
}

}  // namespace
}  // namespace phi_client
