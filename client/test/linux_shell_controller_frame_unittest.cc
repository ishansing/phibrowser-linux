// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The page-drawn frame (shell ABI 11, rule 36): what the client tells the
// page about the window and what it does with the page's window buttons.

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr char kMinimize[] = R"({"v":1,"type":"window_minimize"})";
constexpr char kMaximize[] = R"({"v":1,"type":"window_maximize"})";
constexpr char kRestore[] = R"({"v":1,"type":"window_restore"})";
constexpr char kClose[] = R"({"v":1,"type":"window_close"})";

class FrameTest : public testing::Test {
 protected:
  FrameTest() : controller_(&host_, &NoResource, 10, 11) {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetSpaces(&source_, &instances_);
  }

  void TearDown() override { host_.RunTasks(); }

  // The first Phi window; its page is ready.
  ShellId Open() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    controller_.OnShellPageReady(shell);
    host_.posts.clear();
    return shell;
  }
  // A second Phi window: a Browser of Chromium's own gets a new one.
  ShellId OpenSecond() {
    const ShellId second = framework_.ChromiumBrowser(300);
    EXPECT_NE(second, 0);
    controller_.OnShellPageReady(second);
    host_.posts.clear();
    return second;
  }
  std::vector<std::string> PostsTo(ShellId shell) {
    std::vector<std::string> posts;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell) {
        posts.push_back(Canonical(post.json));
      }
    }
    return posts;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// Header rule 51: the page's island colours go to the
// framework for the window they came from, as ARGB.
constexpr char kIslandColors[] =
    R"({"v":1,"type":"island_colors","ground":"#B5D896FF",)"
    R"("glyph":"#000000D9","hover":"#00000014"})";

TEST_F(FrameTest, TheIslandColoursGoToTheFrameworkForTheirWindowOnly) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  ASSERT_NE(b, a);
  controller_.OnShellPageMessage(b, kIslandColors);
  ASSERT_EQ(host_.island_colors.size(), 1u);
  EXPECT_EQ(host_.island_colors[0].first, b);
  EXPECT_EQ(host_.island_colors[0].second,
            (std::array<uint32_t, 3>{0xFFB5D896u, 0xD9000000u, 0x14000000u}));
  EXPECT_TRUE(PostsTo(b).empty()) << "nothing is answered to the page";
}

TEST_F(FrameTest, MalformedIslandColoursAreDropped) {
  const ShellId a = Open();
  controller_.OnShellPageMessage(
      a,
      R"({"v":1,"type":"island_colors","ground":"#B5D896","glyph":"#000000D9","hover":"#00000014"})");
  controller_.OnShellPageMessage(a, R"({"v":1,"type":"island_colors"})");
  EXPECT_TRUE(host_.island_colors.empty());
}

TEST_F(FrameTest, AChangeOfTheFrameIsOneFrameSliceForThatWindowOnly) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  ASSERT_NE(b, a);
  ASSERT_NE(b, 0);
  controller_.OnShellFrame(
      a, phi_framework::kShellFrameMaximized | phi_framework::kShellFrameActive,
      "close:minimize,maximize");
  EXPECT_EQ(
      PostsTo(a),
      CanonicalAll(
          {R"({"v":1,"type":"state","state":{"frame":{"maximized":true,)"
           R"("fullscreen":false,"active":true,"tiled":false,)"
           R"("system":false,"leading":["close"],"trailing":["minimize","maximize"]}}})"}));
  EXPECT_TRUE(PostsTo(b).empty());
}

TEST_F(FrameTest, TheSystemFrameBitReachesOnlyTheWindowThatHasIt) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  controller_.OnShellFrame(a, phi_framework::kShellFrameSystem, ":close");
  controller_.OnShellFrame(b, phi_framework::kShellFrameActive, ":close");
  const std::vector<std::string> to_a = PostsTo(a);
  const std::vector<std::string> to_b = PostsTo(b);
  ASSERT_EQ(to_a.size(), 1u);
  ASSERT_EQ(to_b.size(), 1u);
  EXPECT_NE(to_a[0].find(R"("system":true)"), std::string::npos) << to_a[0];
  EXPECT_NE(to_b[0].find(R"("system":false)"), std::string::npos) << to_b[0];
}

TEST_F(FrameTest, TheSecondWindowKeepsItsOwnFrame) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  controller_.OnShellFrame(a, phi_framework::kShellFrameMaximized, ":close");
  controller_.OnShellFrame(b, phi_framework::kShellFrameTiled, "close:");
  host_.posts.clear();
  controller_.OnShellPageReady(a);
  controller_.OnShellPageReady(b);
  const std::vector<std::string> to_a = PostsTo(a);
  const std::vector<std::string> to_b = PostsTo(b);
  ASSERT_EQ(to_a.size(), 1u);
  ASSERT_EQ(to_b.size(), 1u);
  EXPECT_NE(to_a[0].find(R"("maximized":true)"), std::string::npos);
  EXPECT_NE(to_a[0].find(R"("trailing":["close"])"), std::string::npos);
  EXPECT_NE(to_b[0].find(R"("tiled":true)"), std::string::npos);
  EXPECT_NE(to_b[0].find(R"("leading":["close"])"), std::string::npos);
  EXPECT_NE(to_b[0].find(R"("maximized":false)"), std::string::npos);
}

TEST_F(FrameTest, AFrameBeforeThePageIsReadyIsInTheFullStateAfterwards) {
  controller_.OnProfileLoaded();
  const ShellId a = host_.shows.at(0);
  framework_.ChromiumBrowser(100);
  host_.page_ready = false;
  controller_.OnShellFrame(a, phi_framework::kShellFrameActive,
                           ":minimize,maximize,close");
  EXPECT_TRUE(host_.posts.empty());
  host_.page_ready = true;
  controller_.OnShellPageReady(a);
  ASSERT_EQ(host_.posts.size(), 1u);
  EXPECT_TRUE(
      SliceIs(host_.posts[0].json, "frame",
              R"({"maximized":false,"fullscreen":false,)"
              R"("active":true,"tiled":false,"system":false,"leading":[],)"
              R"("trailing":["minimize","maximize","close"]})"))
      << host_.posts[0].json;
}

TEST_F(FrameTest, AWindowTheFrameWasNeverToldAboutHasNoFrameSlice) {
  controller_.OnProfileLoaded();
  const ShellId a = host_.shows.at(0);
  controller_.OnShellPageReady(a);
  ASSERT_EQ(host_.posts.size(), 1u);
  EXPECT_EQ(host_.posts[0].json.find(R"("frame":)"), std::string::npos);
}

TEST_F(FrameTest, TheSameFrameAgainSendsNothing) {
  const ShellId a = Open();
  controller_.OnShellFrame(a, phi_framework::kShellFrameActive, ":close");
  host_.posts.clear();
  controller_.OnShellFrame(a, phi_framework::kShellFrameActive, ":close");
  EXPECT_TRUE(host_.posts.empty());
  controller_.OnShellFrame(a, 0, ":close");
  EXPECT_EQ(host_.posts.size(), 1u);
}

TEST_F(FrameTest, ADeadOrUnknownShellsFrameIsIgnored) {
  const ShellId a = Open();
  controller_.OnShellFrame(999, 1, ":close");
  controller_.OnShellFrame(0, 1, ":close");
  host_.Destroy(a);
  controller_.OnShellClosed(a);
  controller_.OnShellFrame(a, 1, ":close");
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(FrameTest, TheButtonLayoutKeepsOnlyKnownNamesOnceEach) {
  const ShellId a = Open();
  controller_.OnShellFrame(
      a, 0, "appmenu,close,close,minimize:maximize,icon,maximize,close,,");
  const std::vector<std::string> posts = PostsTo(a);
  // The frame slice, and the sidebar's new narrowest width (two buttons are
  // drawn in the head row).
  ASSERT_EQ(posts.size(), 2u);
  EXPECT_NE(posts[1].find(R"("min_width":198)"), std::string::npos) << posts[1];
  EXPECT_NE(posts[0].find(R"("leading":["close","minimize"])"),
            std::string::npos)
      << posts[0];
  EXPECT_NE(posts[0].find(R"("trailing":["maximize"])"), std::string::npos)
      << posts[0];
}

TEST_F(FrameTest, ALayoutWithoutAColonIsLeadingOnlyNothing) {
  const ShellId a = Open();
  controller_.OnShellFrame(a, 0, "");
  const std::vector<std::string> posts = PostsTo(a);
  ASSERT_EQ(posts.size(), 1u);
  EXPECT_TRUE(HasMembers(SliceOf(posts[0], "frame"),
                         R"({"leading":[],"trailing":[]})"));
}

TEST_F(FrameTest, TheWindowButtonsActOnTheWindowTheMessageCameFrom) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  controller_.OnShellPageMessage(b, kMinimize);
  controller_.OnShellPageMessage(a, kMaximize);
  controller_.OnShellPageMessage(a, kRestore);
  EXPECT_EQ(host_.window_actions,
            (std::vector<std::pair<ShellId, int32_t>>{
                {b, phi_framework::kShellWindowMinimize},
                {a, phi_framework::kShellWindowMaximize},
                {a, phi_framework::kShellWindowRestore}}));
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(FrameTest, TheCloseButtonIsTheUsersCloseOfThatWindow) {
  const ShellId a = Open();
  const ShellId b = OpenSecond();
  controller_.OnShellPageMessage(b, kClose);
  EXPECT_EQ(host_.close_requests, (std::vector<ShellId>{b}));
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_TRUE(host_.window_actions.empty());
  (void)a;
}

TEST_F(FrameTest, AWindowButtonOfADeadWindowDoesNothing) {
  const ShellId a = Open();
  host_.Destroy(a);
  controller_.OnShellClosed(a);
  controller_.OnShellPageMessage(a, kMaximize);
  controller_.OnShellPageMessage(a, kClose);
  EXPECT_TRUE(host_.window_actions.empty());
  EXPECT_TRUE(host_.close_requests.empty());
}

}  // namespace
}  // namespace phi_client
