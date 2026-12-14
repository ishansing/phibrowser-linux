// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The overlay demo (client/demo/, not in the shipped library) and the seam it
// uses in the controller: extra shortcuts, declared reserved and run from a
// later task.

#include "client/demo/overlay_demo.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

bool NoResource(std::string_view, std::string_view*) {
  return false;
}

constexpr uint32_t kMods = phi_framework::kShellKeyCtrl |
                           phi_framework::kShellKeyAlt |
                           phi_framework::kShellKeyShift;

class OverlayDemoTest : public testing::Test {
 protected:
  OverlayDemoTest()
      : controller_(&host_, &NoResource, 10, 9), demo_(&controller_) {
    controller_.SetOverlayPort(&port_);
    controller_.SetExtraShortcuts(&demo_);
    controller_.OnProfileLoaded();
    shell_ = host_.shows[0];
    controller_.OnOverlayReady(shell_);
    controller_.OnShellPageMessage(
        shell_,
        R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  }
  void TearDown() override { host_.RunTasks(); }

  bool Press(int32_t vk) {
    bool handled = false;
    controller_.OnShellKey(shell_, 0, vk, kMods, &handled);
    host_.RunTasks();
    return handled;
  }
  std::string LastPost() const {
    return port_.posts.empty() ? "" : port_.posts.back().json;
  }

  FakeShellHost host_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  OverlayDemo demo_;
  ShellId shell_ = 0;
};

TEST_F(OverlayDemoTest, TheOChordSignsOut) {
  int signed_out = 0;
  demo_.SetSignOut([&signed_out] { ++signed_out; });
  EXPECT_TRUE(Press('O'));
  EXPECT_EQ(signed_out, 1);
}

TEST_F(OverlayDemoTest, TheOChordWithNoSignOutDoesNothing) {
  EXPECT_TRUE(Press('O'));
  EXPECT_TRUE(port_.posts.empty());
}

TEST_F(OverlayDemoTest, ItsChordsAreReservedWithTheOthers) {
  for (char letter : std::string_view("MRBCLSDFNTO")) {
    const int32_t vk = static_cast<unsigned char>(letter);
    bool found = false;
    for (const auto& chord : host_.reserved) {
      found = found || (chord.vk == vk && chord.modifiers == kMods);
    }
    EXPECT_TRUE(found) << static_cast<char>(vk);
  }
}

TEST_F(OverlayDemoTest, AShortcutTheDemoDoesNotKnowIsNotHandled) {
  EXPECT_FALSE(Press('Z'));
  EXPECT_TRUE(port_.shows.empty());
}

TEST_F(OverlayDemoTest, TheMenuChordsOpenAMenuAtThePlaceTheirNameSays) {
  EXPECT_TRUE(Press('M'));
  EXPECT_TRUE(controller_.overlay().MenuOpen(shell_));
  EXPECT_TRUE(OverlayHas(LastPost(), R"({"x":340,"y":100})"))
      << LastPost();        // The content area's left and top, plus 80 and 60.
  EXPECT_TRUE(Press('R'));  // Replaces it.
  EXPECT_TRUE(OverlayHas(LastPost(), R"({"x":994,"y":100})"))
      << LastPost();  // The right edge less 6.
  EXPECT_TRUE(Press('B'));
  EXPECT_TRUE(OverlayHas(LastPost(), R"({"x":340,"y":594})")) << LastPost();
  EXPECT_TRUE(Press('C'));
  EXPECT_TRUE(OverlayHas(LastPost(), R"({"x":994,"y":594})")) << LastPost();
}

TEST_F(OverlayDemoTest, TheLongMenuHasFortyItemsAndTheSubmenuOneParent) {
  Press('L');
  size_t items = 0;
  for (size_t at = LastPost().find("\"label\""); at != std::string::npos;
       at = LastPost().find("\"label\"", at + 1)) {
    ++items;
  }
  EXPECT_EQ(items, 40u);
  Press('S');
  EXPECT_EQ(
      OverlayMember(OverlayFind(LastPost(), R"({"label":"Move to Space"})"),
                    "items")
          .rfind('[', 0),
      0u)
      << LastPost();
}

TEST_F(OverlayDemoTest, TheDialogChordsOpenADeleteDialogAndAFieldDialog) {
  Press('D');
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
  EXPECT_TRUE(OverlayHas(LastPost(), R"({"default":true,"destructive":true})"))
      << LastPost();
  controller_.OnOverlayMessage(
      shell_, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  Press('F');
  EXPECT_TRUE(
      OverlayHas(OverlayMember(LastPost(), "field"), R"({"value":"Work"})"))
      << LastPost();
}

TEST_F(OverlayDemoTest, TheNoticeChordsShowNoticesThatStay) {
  Press('N');
  Press('T');
  EXPECT_EQ(controller_.overlay().NoticeCount(shell_), 2u);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell_));
}

TEST_F(OverlayDemoTest, ADialogHoldsTheDemosOwnChordsToo) {
  Press('D');
  const size_t posts = port_.posts.size();
  EXPECT_TRUE(Press('M'));  // Taken, and nothing opens over the dialog.
  EXPECT_EQ(port_.posts.size(), posts);
  EXPECT_FALSE(controller_.overlay().MenuOpen(shell_));
}

// The H chord moves the clock the auto archive reads ahead; the rows it
// answers are the framework's, each time-since-active raised by that step.
TEST_F(OverlayDemoTest, TheAutoArchiveRowsAreMovedAheadByTheHChord) {
  EXPECT_TRUE(Press('H'));
  const int64_t ahead = DemoAutoArchiveAheadMs();
  ASSERT_GT(ahead, 0);
  EXPECT_TRUE(JsonEq(
      R"([{"id":3,"lastActiveElapsedMs":)" + std::to_string(1000 + ahead) +
          R"(,"audible":true,"capturing":false,"sharing":false,)"
          R"("fullscreen":false}])",
      DemoAutoArchiveStates(
          R"([{"id":3,"lastActiveElapsedMs":1000,"audible":true}])")));
  // An unknown time stays unknown.
  EXPECT_TRUE(
      JsonEq(R"([{"id":3,"lastActiveElapsedMs":-1,"audible":false,)"
             R"("capturing":false,"sharing":false,"fullscreen":false}])",
             DemoAutoArchiveStates(R"([{"id":3}])")));
}

}  // namespace
}  // namespace phi_client
