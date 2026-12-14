// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads popup in the controller:
// its entry (Ctrl+J; the "..." menu's Downloads row opens the downloads page
// instead), where it opens,
// whose downloads it lists, when it reads them again and what its rows and
// footer ask of the framework. Driven through the controller's public
// interface with the page's and the overlay page's messages.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_downloads_source.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyCtrl;
using phi_framework::ShellId;

constexpr int kIdcShowDownloads = 40012;
constexpr int32_t kVkJ = 0x4A;

std::string Row(int id, const char* state, const char* name = "f.bin") {
  return "{\"id\":" + std::to_string(id) + ",\"name\":\"" + name +
         "\",\"url\":\"http://h/" + name + "\",\"host\":\"h\",\"path\":\"/d/" +
         name + "\",\"state\":\"" + state +
         "\",\"paused\":false,\"received\":1,\"total\":2,\"speed\":0,"
         "\"endTime\":0,\"exists\":true,\"danger\":\"normal\"}";
}

class DownloadsTest : public testing::Test {
 protected:
  DownloadsTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetDownloadsSource(&downloads_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first window, showing default-space with Browser 100 and three tabs.
  ShellId Start() {
    if (tabs_.windows.count(100) == 0) {
      tabs_.windows[100] = ThreeTabs();
    }
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return first_;
  }
  // Switches `shell` to `space` and answers the Browser request that causes
  // (token = the number of requests so far), as `window`.
  void Visit(ShellId shell,
             const char* space,
             int64_t window,
             const char* profile = "Default") {
    const size_t before = instances_.requested_profiles.size();
    Page(shell,
         std::string("{\"v\":1,\"type\":\"space_select\",\"space_id\":\"") +
             space + "\"}");
    ASSERT_EQ(instances_.requested_profiles.size(), before + 1);
    tabs_.windows[window] = ThreeTabs();
    framework_.RequestedBrowser(window, before + 1, profile);
    host_.RunTasks();
  }
  // A second Phi window (Ctrl+N): it shows the Space of the window used
  // last, with `window` as that Space's Browser.
  ShellId SecondWindow(int64_t window) {
    tabs_.windows[window] = ThreeTabs();
    const ShellId shell = framework_.ChromiumBrowser(window);
    EXPECT_NE(shell, 0);
    controller_.OnShellPageReady(shell);
    host_.RunTasks();
    return shell;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  void RightClickTab(ShellId shell, int tab, int x = 30, int y = 40) {
    Page(shell, "{\"v\":1,\"type\":\"tab_menu\",\"id\":" + std::to_string(tab) +
                    ",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }
  void RightClickArea(ShellId shell, int x = 50, int y = 600) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }

  // The menu opens at (x, y): the page names the "..." button's box, 24
  // square, and the menu opens 2 below it.
  void OpenAppMenu(ShellId shell, int x = 250, int y = 58) {
    Page(shell, "{\"v\":1,\"type\":\"app_menu\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y - 26) +
                    ",\"width\":24,\"height\":24}");
  }

  // The last "open" the overlay was told of for `shell`: its JSON, "" for none.
  std::string LastOpen(ShellId shell, const char* kind) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find(std::string("\"kind\":\"") + kind + "\"") !=
              std::string::npos) {
        return json;
      }
    }
    return "";
  }
  static uint32_t IdOf(const std::string& open) { return OverlayId(open); }
  void Choose(ShellId shell, const char* item) {
    const std::string open = LastOpen(shell, "menu");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void Press(ShellId shell, const char* button, const char* text = nullptr) {
    const std::string open = LastOpen(shell, "dialog");
    ASSERT_FALSE(open.empty());
    std::string json =
        "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(IdOf(open)) +
        ",\"button\":\"" + button + "\"";
    if (text) {
      json += std::string(",\"text\":\"") + text + "\"";
    }
    controller_.OnOverlayMessage(shell, (json + "}").c_str());
    host_.RunTasks();
  }
  void Dismiss(ShellId shell, const char* reason, const char* kind) {
    const std::string open = LastOpen(shell, kind);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"reason\":\"" + reason + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  size_t PostsWith(ShellId shell, const std::string& needle) {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell && post.json.find(needle) != std::string::npos) {
        ++count;
      }
    }
    return count;
  }
  std::string LastPage(ShellId shell, const std::string& needle) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell == shell &&
          host_.posts[i].json.find(needle) != std::string::npos) {
        return host_.posts[i].json;
      }
    }
    return "";
  }

  // Ctrl+J in `shell` with the presented instance `window`.
  void CtrlJ(ShellId shell, int64_t window) {
    bool handled = false;
    controller_.OnShellKey(shell, window, kVkJ, kShellKeyCtrl, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  // The page's answer to open_downloads: the "..." button's box and the
  // client area's size. The default opens the popup at (12, 52).
  void Anchor(ShellId shell,
              int x = 12,
              int y = 26,
              int view_width = 1000,
              int view_height = 700) {
    Page(shell, "{\"v\":1,\"type\":\"downloads\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) +
                    ",\"width\":24,\"height\":24,\"view_width\":" +
                    std::to_string(view_width) +
                    ",\"view_height\":" + std::to_string(view_height) + "}");
  }
  // A press of the framework outside the overlay (rule 43), and the page's
  // word that the press reached the "..." button.
  void OutsidePress(ShellId shell, int x, int y) {
    controller_.OnOverlayOutsidePress(shell, x, y);
    host_.RunTasks();
  }
  // The sidebar footer's downloads button, 24
  // square at (x, y): the page's answer to open_downloads naming it, its
  // click, and the word that a press reached it.
  void FooterAnchor(ShellId shell,
                    int x = 16,
                    int y = 660,
                    int view_width = 1000,
                    int view_height = 700) {
    Page(shell, "{\"v\":1,\"type\":\"downloads\",\"footer\":true,\"x\":" +
                    std::to_string(x) + ",\"y\":" + std::to_string(y) +
                    ",\"width\":24,\"height\":24,\"view_width\":" +
                    std::to_string(view_width) +
                    ",\"view_height\":" + std::to_string(view_height) + "}");
  }
  void FooterClick(ShellId shell, int x = 16, int y = 660) {
    Page(shell, "{\"v\":1,\"type\":\"downloads_button\",\"x\":" +
                    std::to_string(x) + ",\"y\":" + std::to_string(y) +
                    ",\"width\":24,\"height\":24,\"view_width\":1000,"
                    "\"view_height\":700}");
  }
  void FooterPress(ShellId shell, bool left = true) {
    Page(shell,
         std::string("{\"v\":1,\"type\":\"downloads_button_press\",\"left\":") +
             (left ? "true" : "false") + "}");
  }
  void MorePress(ShellId shell, bool left = true) {
    Page(shell, std::string("{\"v\":1,\"type\":\"more_press\",\"left\":") +
                    (left ? "true" : "false") + "}");
  }
  void Action(ShellId shell, int download, const char* action) {
    const std::string open = LastOpen(shell, "downloads");
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"download_action\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"download\":" +
                std::to_string(download) + ",\"action\":\"" + action + "\"}")
                   .c_str());
    host_.RunTasks();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  FakeDownloadsSource downloads_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

// --- The entries -----------------------------------------------------------

// The popup opens under the "..." button, which only the page knows: the
// client asks it (a Linux choice).
TEST_F(DownloadsTest,
       CtrlJAsksThePageWhereTheButtonIsAndRunsNoChromiumCommand) {
  const ShellId shell = Start();
  CtrlJ(shell, 100);
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_downloads\""), 1u);
  for (const std::string& call : commands_.calls) {
    EXPECT_EQ(call.find(std::to_string(kIdcShowDownloads)), std::string::npos)
        << call;
  }
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
}

TEST_F(DownloadsTest, ThePagesAnchorOpensThePopupWithTheInstancesRows) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(3, "complete", "a.pdf") + "]";
  downloads_.reads.clear();
  downloads_.extra_reads.clear();
  Anchor(shell, 12, 26);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_EQ(downloads_.reads, (std::vector<int64_t>{100}));
  EXPECT_EQ(downloads_.extra_reads, (std::vector<int64_t>{100}));
  const std::string open = LastOpen(shell, "downloads");
  EXPECT_NE(open.find("\"x\":12,\"y\":52"), std::string::npos) << open;
  EXPECT_NE(open.find("a.pdf"), std::string::npos) << open;
}

// Linux-differs: under the button,
// its left edge on the button's, 2 below it. A Linux choice:
// kept 8 inside the Phi window as a menu is (the page's placeMenu did this
// while the popup covered the client area); the room left below is the most
// the popup may be high, and it scrolls inside beyond that.
TEST_F(DownloadsTest, ThePopupOpensUnderTheButtonInsideTheWindow) {
  const ShellId shell = Start();
  Anchor(shell, 12, 26, 1000, 700);
  std::string open = LastOpen(shell, "downloads");
  EXPECT_TRUE(OverlayHas(open, R"({"x":12,"y":52,"max_height":640})")) << open;
  EXPECT_EQ(port_.shows.back().rect.x, 12);
  EXPECT_EQ(port_.shows.back().rect.y, 52);
  Dismiss(shell, "escape", "downloads");
  // A button far right in a narrow, low window.
  Anchor(shell, 300, 26, 400, 337);
  open = LastOpen(shell, "downloads");
  EXPECT_TRUE(OverlayHas(open, R"({"x":52,"y":52,"max_height":277})")) << open;
  Dismiss(shell, "escape", "downloads");
  // The button not drawn (the sidebar hidden): its box is empty at 0, 0.
  Page(shell,
       "{\"v\":1,\"type\":\"downloads\",\"x\":0,\"y\":0,\"width\":0,"
       "\"height\":0,\"view_width\":1000,\"view_height\":700}");
  open = LastOpen(shell, "downloads");
  EXPECT_TRUE(OverlayHas(open, R"({"x":8,"y":8,"max_height":684})")) << open;
}

// A press outside closes the popup and reaches what
// is below (rule 43; Mac's NSPopover .transient, measured on a real Mac).
TEST_F(DownloadsTest, APressOutsideClosesThePopup) {
  const ShellId shell = Start();
  Anchor(shell);
  OutsidePress(shell, 600, 400);
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
}

// Mac's button toggles its popover (SidebarBottomBar.swift:165-171,
// `state.isDownloadPopoverShown.toggle()`): the press on the button the
// popup hangs from closes it and opens nothing. Here that button is "...",
// so its click, which follows the press that closed the popup, opens no app
// menu.
TEST_F(DownloadsTest, APressOnTheButtonClosesThePopupAndOpensNoMenu) {
  const ShellId shell = Start();
  Anchor(shell, 12, 26);
  OutsidePress(shell, 20, 30);  // in the button's 12, 26, 24 x 24
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  MorePress(shell);
  OpenAppMenu(shell, 12, 52);
  EXPECT_FALSE(controller_.overlay().MenuOpen(shell));
  // The next click on the button is the menu's again.
  MorePress(shell);
  OpenAppMenu(shell, 12, 52);
  EXPECT_TRUE(controller_.overlay().MenuOpen(shell));
}

// Mac: only the popover's own button toggles it (SidebarBottomBar.swift:
// 165-171); a press elsewhere is that control's.
TEST_F(DownloadsTest, APressThatClosedThePopupElsewhereLeavesTheButtonsMenu) {
  const ShellId shell = Start();
  Anchor(shell, 12, 26);
  OutsidePress(shell, 600, 400);
  MorePress(shell);
  OpenAppMenu(shell, 12, 52);
  EXPECT_TRUE(controller_.overlay().MenuOpen(shell));
}

// Mac: every press outside closes a .transient popover (as measured;
// rule 43 reports every button); a right or middle press clicks nothing.
// A Linux choice: the next press on the button is a press
// of its own, so its click opens the menu.
TEST_F(DownloadsTest, APressOnTheButtonWithoutAClickLeavesTheNextOne) {
  const ShellId shell = Start();
  Anchor(shell, 12, 26);
  OutsidePress(shell, 20, 30);
  MorePress(shell, /*left=*/false);  // no click follows
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  // The button's click from the keyboard (Enter) has no press before it.
  OpenAppMenu(shell, 12, 52);
  EXPECT_TRUE(controller_.overlay().MenuOpen(shell));
}

// Windows' toggle (phi_app_menu.cc MenuToggleDownloads); Mac's button
// toggles too (SidebarBottomBar.swift:165-176).
TEST_F(DownloadsTest, CtrlJWithThePopupOpenClosesItAndAsksNothing) {
  const ShellId shell = Start();
  Anchor(shell);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  const size_t asked = PostsWith(shell, "\"type\":\"open_downloads\"");
  CtrlJ(shell, 100);
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_downloads\""), asked);
}

// --- The sidebar footer's downloads button ---------------------------------

// Mac shows the popover above the button (SidebarBottomBar.swift:360-364,
// preferredEdge .maxY), 340 x 317 whatever its rows (:307, :353). Linux:
// its left edge on the button's (Windows phi_downloads_popover.cc, kAbove),
// 2 above it, kept 8 inside the client area; Mac's 317 high, or the room
// above when that is less (a Linux choice).
TEST_F(DownloadsTest, TheFootersAnchorOpensThePopupAboveTheButton) {
  const ShellId shell = Start();
  FooterAnchor(shell, 16, 660, 1000, 700);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  const std::string open = LastOpen(shell, "downloads");
  EXPECT_TRUE(
      OverlayHas(open, R"({"x":16,"y":341,"max_height":317,"fill":true})"))
      << open;
  EXPECT_EQ(port_.shows.back().rect.x, 16);
  EXPECT_EQ(port_.shows.back().rect.y, 341);
  EXPECT_EQ(port_.shows.back().rect.height, 317);
}

TEST_F(DownloadsTest, AboveTheButtonItKeepsInsideTheWindow) {
  const ShellId shell = Start();
  // Little room above: as high as the room, 8 from the top.
  FooterAnchor(shell, 16, 200, 1000, 240);
  std::string open = LastOpen(shell, "downloads");
  EXPECT_TRUE(
      OverlayHas(open, R"({"x":16,"y":8,"max_height":190,"fill":true})"))
      << open;
  EXPECT_EQ(port_.shows.back().rect.height, 190);
  Dismiss(shell, "escape", "downloads");
  // A button near the right edge of a narrow window: 8 from that edge.
  FooterAnchor(shell, 300, 660, 400, 700);
  open = LastOpen(shell, "downloads");
  EXPECT_TRUE(OverlayHas(open, R"({"x":52,"y":341})")) << open;
}

// Mac: the button toggles its popover (SidebarBottomBar.swift:210-213).
TEST_F(DownloadsTest, TheFooterButtonsClickOpensThePopupAboveIt) {
  const ShellId shell = Start();
  FooterClick(shell, 16, 660);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_TRUE(OverlayHas(LastOpen(shell, "downloads"), R"({"x":16,"y":341})"));
  // No question to the page: the click carries the box.
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_downloads\""), 0u);
}

TEST_F(DownloadsTest, ASecondPressOnTheFooterButtonClosesThePopupOnly) {
  const ShellId shell = Start();
  FooterClick(shell, 16, 660);
  const std::string first = LastOpen(shell, "downloads");
  OutsidePress(shell, 20, 670);  // in the button's 16, 660, 24 x 24
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  FooterPress(shell);
  FooterClick(shell, 16, 660);
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_EQ(LastOpen(shell, "downloads"), first);
  // The next click opens it again.
  FooterPress(shell);
  FooterClick(shell, 16, 660);
  EXPECT_TRUE(controller_.overlay().DownloadsOpen(shell));
}

// Ctrl+J anchors at the footer's button (Windows
// phi_shell_window.cc ToggleDownloadsPopover); its click toggles too.
TEST_F(DownloadsTest, AFooterButtonPressClosesAPopupCtrlJOpened) {
  const ShellId shell = Start();
  CtrlJ(shell, 100);
  FooterAnchor(shell, 16, 660);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  OutsidePress(shell, 20, 670);
  FooterPress(shell);
  FooterClick(shell, 16, 660);
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
}

// Mac: a press outside a .transient popover is the press of what is below:
// "..." is not the popup's button here, so its
// click opens the app menu.
TEST_F(DownloadsTest, WithTheFooterAsAnchorTheMoreButtonOpensItsMenu) {
  const ShellId shell = Start();
  FooterAnchor(shell, 16, 660);
  // The "..." button's box is known from an earlier menu.
  OpenAppMenu(shell, 12, 52);
  Dismiss(shell, "escape", "menu");
  FooterAnchor(shell, 16, 660);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  OutsidePress(shell, 20, 30);  // on "..." at 12, 26
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  MorePress(shell);
  OpenAppMenu(shell, 12, 52);
  EXPECT_TRUE(controller_.overlay().MenuOpen(shell));
}

// The press on the footer's button that closed a popup hung from "..."
// is that button's own: its click opens the popup above it.
TEST_F(DownloadsTest, WithMoreAsAnchorTheFooterButtonOpensThePopupAboveIt) {
  const ShellId shell = Start();
  Anchor(shell, 12, 26);
  OutsidePress(shell, 20, 670);
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  FooterPress(shell);
  FooterClick(shell, 16, 660);
  ASSERT_TRUE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_TRUE(OverlayHas(LastOpen(shell, "downloads"), R"({"y":341})"));
}

TEST_F(DownloadsTest, ASecondAnchorWhileOpenLeavesThePopupAsItIs) {
  const ShellId shell = Start();
  Anchor(shell);
  const std::string first = LastOpen(shell, "downloads");
  Anchor(shell);
  EXPECT_EQ(LastOpen(shell, "downloads"), first);
  EXPECT_TRUE(controller_.overlay().DownloadsOpen(shell));
}

// Linux-differs: the "..." menu's Downloads row has no chord and opens the
// downloads page in the instance, as the popup's footer does; it does not
// open the popup. (Windows' row opens the popup, phi_app_menu.cc:241.)
TEST_F(DownloadsTest, TheAppMenusDownloadsRowOpensTheDownloadsPage) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  const std::string menu = LastOpen(shell, "menu");
  EXPECT_TRUE(JsonEq(R"({"id":"app_downloads","label":"Downloads"})",
                     OverlayMenuRow(menu, "app_downloads")))
      << menu;
  commands_.calls.clear();
  Choose(shell, "app_downloads");
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{"new_tab 100 'chrome://downloads'"}));
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_downloads\""), 0u);
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
}

// --- Reading -----------------------------------------------------------------

// A Linux choice (and the toasts need every change: a new
// download is found only by reading): the first read when the Phi window
// presents its Browser, then exactly one read per notification, with the
// popup open or not; nothing else reads.
TEST_F(DownloadsTest, EachChangeIsOneReadAndNothingElseReads) {
  const ShellId shell = Start();
  ASSERT_EQ(downloads_.reads, (std::vector<int64_t>{100}));
  host_.RunTasks();
  EXPECT_EQ(downloads_.reads.size(), 1u);
  controller_.OnDownloadsChanged(shell);
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(downloads_.reads.size(), 3u);
  Anchor(shell);
  ASSERT_EQ(downloads_.reads.size(), 4u);
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  const size_t before = port_.posts.size();
  for (int i = 0; i < 3; ++i) {
    controller_.OnDownloadsChanged(shell);
  }
  EXPECT_EQ(downloads_.reads.size(), 7u);
  EXPECT_EQ(downloads_.extra_reads.size(), 7u);
  size_t rows = 0;
  for (size_t i = before; i < port_.posts.size(); ++i) {
    const FakeOverlayPort::PostCall& post = port_.posts[i];
    if (post.json.find("\"type\":\"downloads_rows\"") != std::string::npos &&
        post.json.find("new.bin") != std::string::npos) {
      ++rows;
    }
  }
  EXPECT_EQ(rows, 3u);
  Dismiss(shell, "escape", "downloads");
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(downloads_.reads.size(), 8u);
  controller_.OnDownloadsChanged(shell + 1000);  // No such window.
  EXPECT_EQ(downloads_.reads.size(), 8u);
}

// Mac PhiChromiumCoordinator.swift:2026-2035 (a download goes
// to the windows of its profile AND its off-the-record state): the framework
// tells a shell of a download of the profile of an instance it holds (rules
// 44, 50), and the shell reads its presented instance's rows. An incognito
// window lists its own session's downloads; a normal window's list and
// toasts never get them, and the other way round.
TEST_F(DownloadsTest, AnIncognitoWindowAndANormalOneEachShowTheirOwnDownloads) {
  const ShellId normal = Start();
  tabs_.windows[300] = ThreeTabs();
  const ShellId incognito = framework_.IncognitoBrowser(300);
  ASSERT_NE(incognito, 0);
  controller_.OnOverlayReady(incognito);
  host_.RunTasks();
  downloads_.lists[100] = "[" + Row(1, "in_progress", "normal.bin") + "]";
  downloads_.lists[300] = "[" + Row(2, "in_progress", "incognito.bin") + "]";
  downloads_.reads.clear();
  controller_.OnDownloadsChanged(incognito);
  host_.RunTasks();
  EXPECT_EQ(downloads_.reads, (std::vector<int64_t>{300}));
  EXPECT_NE(LastOpen(incognito, "toasts").find("incognito.bin"),
            std::string::npos);
  EXPECT_EQ(LastOpen(incognito, "toasts").find("normal.bin"),
            std::string::npos);
  EXPECT_EQ(LastOpen(normal, "toasts").find("incognito.bin"),
            std::string::npos);
  downloads_.reads.clear();
  controller_.OnDownloadsChanged(normal);
  host_.RunTasks();
  EXPECT_EQ(downloads_.reads, (std::vector<int64_t>{100}));
  EXPECT_EQ(LastOpen(normal, "toasts").find("incognito.bin"),
            std::string::npos);
  Anchor(incognito);
  const std::string popup = LastOpen(incognito, "downloads");
  EXPECT_NE(popup.find("incognito.bin"), std::string::npos) << popup;
  EXPECT_EQ(popup.find("normal.bin"), std::string::npos) << popup;
  Dismiss(incognito, "escape", "downloads");
  Anchor(normal);
  const std::string normal_popup = LastOpen(normal, "downloads");
  EXPECT_NE(normal_popup.find("normal.bin"), std::string::npos) << normal_popup;
  EXPECT_EQ(normal_popup.find("incognito.bin"), std::string::npos)
      << normal_popup;
}

// The profile of the Phi window's current Space, i.e. the Browser
// it presents.
TEST_F(DownloadsTest, ASpaceSwitchClosesItAndItReopensWithThatSpacesBrowser) {
  const ShellId shell = Start();
  Anchor(shell);
  Visit(shell, "s3", 300, "Work");
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  Anchor(shell);
  EXPECT_EQ(downloads_.reads.back(), 300);
}

// --- Rows and footer
// -----------------------------------------------------------

TEST_F(DownloadsTest, ARowsActionReachesTheFrameworkWithItsVerb) {
  const ShellId shell = Start();
  downloads_.lists[100] =
      "[" + Row(3, "in_progress") + "," + Row(5, "complete", "done.txt") + "]";
  Anchor(shell);
  Action(shell, 3, "pause");
  Action(shell, 5, "open");
  Action(shell, 5, "show");
  Action(shell, 5, "remove");
  EXPECT_EQ(downloads_.acts,
            (std::vector<std::string>{"100 3 pause", "100 5 open", "100 5 show",
                                      "100 5 remove"}));
  EXPECT_TRUE(controller_.overlay().DownloadsOpen(shell));
}

TEST_F(DownloadsTest, RetryIsResumeAndDiscardIsRemove) {
  const ShellId shell = Start();
  std::string blocked = Row(6, "interrupted", "bad.exe");
  blocked.replace(blocked.find("\"normal\""), 8, "\"blocked\"");
  downloads_.lists[100] = "[" + Row(3, "interrupted") + "," + blocked + "]";
  downloads_.extras[100] =
      "[{\"url\":\"http://h/f.bin\",\"targetPath\":\"/d/f.bin\","
      "\"canResume\":true}]";
  Anchor(shell);
  Action(shell, 3, "retry");
  Action(shell, 6, "discard");
  EXPECT_EQ(downloads_.acts,
            (std::vector<std::string>{"100 3 resume", "100 6 remove"}));
}

TEST_F(DownloadsTest, AnActionTheRowDoesNotOfferNowIsDropped) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(3, "in_progress") + "]";
  Anchor(shell);
  // It finished meanwhile: no pause; and an id that is not listed.
  downloads_.lists[100] = "[" + Row(3, "complete") + "]";
  Action(shell, 3, "pause");
  Action(shell, 9, "remove");
  Action(shell, 3, "copy");
  EXPECT_TRUE(downloads_.acts.empty());
}

// Linux-differs: Mac's footer opens its Library's downloads section, which
// Linux does not build; it runs the same command as the menu rows (Mac
// CommandDispatcher.swift:186-198) and closes the popup.
TEST_F(DownloadsTest, TheFooterOpensTheDownloadsPageInTheInstance) {
  const ShellId shell = Start();
  Anchor(shell);
  commands_.calls.clear();
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"button\",\"id\":" +
              std::to_string(IdOf(LastOpen(shell, "downloads"))) +
              ",\"button\":\"page\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().DownloadsOpen(shell));
  EXPECT_EQ(commands_.calls,
            (std::vector<std::string>{"new_tab 100 'chrome://downloads'"}));
}

TEST_F(DownloadsTest, TheFooterSwitchesToAnOpenDownloadsTab) {
  const ShellId shell = Start();
  tabs_.windows[100].items[2].visible_url = "chrome://downloads/";
  Anchor(shell);
  commands_.calls.clear();
  tabs_.calls.clear();
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"button\",\"id\":" +
              std::to_string(IdOf(LastOpen(shell, "downloads"))) +
              ",\"button\":\"page\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("activate"), 1);
  EXPECT_TRUE(commands_.calls.empty());
}

// --- Toasts ------------------------------------------------------------------

constexpr int64_t kNow = 1795605760000;

class ToastsTest : public DownloadsTest {
 protected:
  ToastsTest() {
    controller_.SetClock([this] { return now_; });
  }
  // The toasts item's rows as last posted for `shell`, "" for none.
  std::string Toasts(ShellId shell) { return LastOpen(shell, "toasts"); }
  void RanOut(ShellId shell, int download) {
    const std::string open = Toasts(shell);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"toast_closed\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"download\":" +
                std::to_string(download) + ",\"reason\":\"timeout\"}")
                   .c_str());
    host_.RunTasks();
  }
  // A button of a toast: the page's download_action with the toasts' id.
  void ToastAction(ShellId shell, int download, const char* action) {
    const std::string open = Toasts(shell);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"download_action\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"download\":" +
                std::to_string(download) + ",\"action\":\"" + action + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void DismissToast(ShellId shell, int download) {
    const std::string open = Toasts(shell);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"toast_closed\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"download\":" +
                std::to_string(download) + ",\"reason\":\"dismiss\"}")
                   .c_str());
    host_.RunTasks();
  }
  // A download on a toast (a new one, running) that then reads as `row`.
  void ToastWith(ShellId shell, int id, const std::string& row) {
    downloads_.lists[100] = "[" + Row(id, "in_progress") + "]";
    controller_.OnDownloadsChanged(shell);
    downloads_.lists[100] = "[" + row + "]";
    controller_.OnDownloadsChanged(shell);
  }
  static std::string WithDanger(std::string row, const char* danger) {
    row.replace(row.find("\"normal\""), 8, std::string("\"") + danger + "\"");
    return row;
  }
  int64_t now_ = kNow;
};

// A Linux choice: records there when the Phi window
// appears give no toast, even a running one.
TEST_F(ToastsTest, RecordsThereWhenTheWindowAppearsGiveNoToast) {
  downloads_.lists[100] =
      "[" + Row(3, "in_progress", "old.bin") + "," + Row(2, "complete") + "]";
  const ShellId shell = Start();
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
  EXPECT_EQ(Toasts(shell), "");
}

// Stories 21, 22: a download that starts afterwards gets a toast at once,
// with nothing opened; its progress follows.
TEST_F(ToastsTest, ADownloadThatStartsAfterwardsGetsAToast) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_FALSE(port_.shows.back().focus);
  std::string open = Toasts(shell);
  EXPECT_NE(open.find("new.bin"), std::string::npos) << open;
  EXPECT_NE(open.find("\\\"received\\\":1,"), std::string::npos) << open;
  std::string more = Row(4, "in_progress", "new.bin");
  more.replace(more.find("\"received\":1"), 12, "\"received\":7");
  downloads_.lists[100] = "[" + more + "]";
  controller_.OnDownloadsChanged(shell);
  open = Toasts(shell);
  EXPECT_NE(open.find("\\\"received\\\":7,"), std::string::npos) << open;
}

// Mac's 5 s (DownloadsManager.swift:224-229), with the client's clock: a
// short download that ended before the first read after its start.
TEST_F(ToastsTest, AShortOneThatEndedWithinFiveSecondsGetsAToast) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(5, "complete", "quick.txt") + "]";
  downloads_.extras[100] =
      "[{\"url\":\"http://h/quick.txt\",\"targetPath\":\"/d/quick.txt\","
      "\"startTime\":" +
      std::to_string(kNow - 1000) + "}]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

TEST_F(ToastsTest, AnEndedOneThatStartedLongerAgoGetsNone) {
  const ShellId shell = Start();
  now_ = kNow + 60000;
  downloads_.lists[100] = "[" + Row(5, "complete", "quick.txt") + "]";
  downloads_.extras[100] =
      "[{\"url\":\"http://h/quick.txt\",\"targetPath\":\"/d/quick.txt\","
      "\"startTime\":" +
      std::to_string(kNow - 1000) + "}]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
}

// The page counts the time; a toast that left removes nothing: no
// action reaches the framework, the popup still lists the download, and it
// gets no toast again.
TEST_F(ToastsTest, AToastThatLeftRemovesNothing) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  RanOut(shell, 4);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
  EXPECT_TRUE(downloads_.acts.empty());
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
  Anchor(shell);
  EXPECT_NE(LastOpen(shell, "downloads").find("new.bin"), std::string::npos);
}

TEST_F(ToastsTest, TwoDownloadsGiveTwoToastsThatLeaveEachByItself) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "a.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  downloads_.lists[100] = "[" + Row(5, "in_progress", "b.bin") + "," +
                          Row(4, "in_progress", "a.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 2u);
  const std::string open = Toasts(shell);
  EXPECT_LT(open.find("a.bin"), open.find("b.bin")) << open;
  RanOut(shell, 4);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
  EXPECT_NE(Toasts(shell).find("b.bin"), std::string::npos);
}

// Mac keeps the toasts of a Space's Browser when the window switches to
// another Space of the same profile (each BrowserState hears the profile's
// downloads, OverlayToastViewModel.swift:75-82, PhiChromiumCoordinator.
// swift:2021-2034): the same download keeps its toast.
TEST_F(ToastsTest, ASpaceSwitchInTheSameProfileKeepsTheToast) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  downloads_.lists[200] = downloads_.lists[100];
  controller_.OnDownloadsChanged(shell);
  Visit(shell, "s2", 200);
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

// A menu opening and closing leaves the toast as it was.
TEST_F(ToastsTest, TheAppMenuLeavesTheToast) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  OpenAppMenu(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
  Dismiss(shell, "escape", "menu");
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

// --- Toasts: actions, safety, every window -----------------------------------

// Mac LivingDownloadsListView.swift:497-501: Show in Folder and
// the double click reach the framework; the toast stays.
TEST_F(ToastsTest, AFinishedToastsButtonsAndDoubleClickReachTheFramework) {
  const ShellId shell = Start();
  ToastWith(shell, 5, Row(5, "complete", "done.txt"));
  ToastAction(shell, 5, "show");
  ToastAction(shell, 5, "open");
  EXPECT_EQ(downloads_.acts,
            (std::vector<std::string>{"100 5 show", "100 5 open"}));
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

// Mac :508-515: Retry is resume, only where the row can resume.
TEST_F(ToastsTest, RetryOnAnInterruptedToastIsResumeWhenItCan) {
  const ShellId shell = Start();
  downloads_.extras[100] =
      "[{\"url\":\"http://h/f.bin\",\"targetPath\":\"/d/f.bin\","
      "\"canResume\":true}]";
  ToastWith(shell, 3, Row(3, "interrupted"));
  ToastAction(shell, 3, "retry");
  EXPECT_EQ(downloads_.acts, (std::vector<std::string>{"100 3 resume"}));
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

TEST_F(ToastsTest, RetryOnAToastThatCannotResumeIsDropped) {
  const ShellId shell = Start();
  ToastWith(shell, 3, Row(3, "interrupted"));
  // The toast is there: the action is dropped for what it asks, not because
  // there is nothing to ask of.
  ASSERT_EQ(controller_.overlay().ToastCount(shell), 1u);
  ToastAction(shell, 3, "retry");
  EXPECT_TRUE(downloads_.acts.empty());
}

// The ring is a cancel button (:262-303, :486-495) and cancelling removes the
// toast at once (LivingDownloadsManager.cancelDownload, :195-198); the
// download record stays (cancelled), nothing removes it.
TEST_F(ToastsTest, TheRingCancelsAndTakesTheToastAway) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  ToastAction(shell, 4, "cancel");
  EXPECT_EQ(downloads_.acts, (std::vector<std::string>{"100 4 cancel"}));
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
  // The cancelled record shows in the next read and gets no toast again.
  downloads_.lists[100] = "[" + Row(4, "cancelled", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
}

// Mac :204-206: Dismiss removes the toast only; nothing reaches the
// framework and the popup still lists the download.
TEST_F(ToastsTest, DismissRemovesTheToastAndNotTheDownload) {
  const ShellId shell = Start();
  ToastWith(shell, 5, Row(5, "complete", "done.txt"));
  DismissToast(shell, 5);
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
  EXPECT_TRUE(downloads_.acts.empty());
  Anchor(shell);
  EXPECT_NE(LastOpen(shell, "downloads").find("done.txt"), std::string::npos);
}

// Mac :63-87, DownloadItemRow.swift:276-300: Keep only on a warning;
// the toast stays (the count starts in the page once the warning is gone).
TEST_F(ToastsTest, KeepOnAWarningReachesTheFrameworkAndTheToastStays) {
  const ShellId shell = Start();
  ToastWith(shell, 6, WithDanger(Row(6, "in_progress", "x.exe"), "warning"));
  ToastAction(shell, 6, "keep");
  EXPECT_EQ(downloads_.acts, (std::vector<std::string>{"100 6 keep"}));
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

// A blocked one only discards, and that takes the toast with it (:211-214,
// LivingDownloadsManager.discardDownload).
TEST_F(ToastsTest, DiscardOnABlockedToastRemovesTheDownloadAndTheToast) {
  const ShellId shell = Start();
  ToastWith(shell, 6, WithDanger(Row(6, "in_progress", "x.exe"), "blocked"));
  ToastAction(shell, 6, "keep");
  EXPECT_TRUE(downloads_.acts.empty());
  ToastAction(shell, 6, "discard");
  EXPECT_EQ(downloads_.acts, (std::vector<std::string>{"100 6 remove"}));
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 0u);
}

// An action for a download that has no toast here, or that the row no longer
// offers, is dropped.
TEST_F(ToastsTest, AToastActionTheRowDoesNotOfferIsDropped) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  downloads_.lists[100] = "[" + Row(4, "complete", "new.bin") + "]";
  ToastAction(shell, 4, "pause");
  ToastAction(shell, 4, "copy");
  ToastAction(shell, 9, "remove");
  EXPECT_TRUE(downloads_.acts.empty());
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

// A toast has fewer buttons than the popup's row (Toasts.tsx buttonsOf): an
// action only the popup offers is dropped for a toast, whatever the row is
// (protocol/README.md toast action).
TEST_F(ToastsTest, AToastActionOnlyThePopupOffersIsDropped) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  controller_.OnDownloadsChanged(shell);
  ToastAction(shell, 4, "pause");
  ToastAction(shell, 4, "resume");
  ToastAction(shell, 4, "remove");
  ToastAction(shell, 4, "show");
  EXPECT_TRUE(downloads_.acts.empty());
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
  // The ring still cancels.
  ToastAction(shell, 4, "cancel");
  EXPECT_EQ(downloads_.acts, (std::vector<std::string>{"100 4 cancel"}));
}

TEST_F(ToastsTest, AFinishedToastHasNoRemoveAndNoCancel) {
  const ShellId shell = Start();
  ToastWith(shell, 5, Row(5, "complete", "done.txt"));
  ASSERT_EQ(controller_.overlay().ToastCount(shell), 1u);
  ToastAction(shell, 5, "remove");
  ToastAction(shell, 5, "cancel");
  EXPECT_TRUE(downloads_.acts.empty());
}

TEST_F(ToastsTest, AFailedToastThatCanResumeHasNoRemove) {
  const ShellId shell = Start();
  downloads_.extras[100] =
      "[{\"url\":\"http://h/f.bin\",\"targetPath\":\"/d/f.bin\","
      "\"canResume\":true}]";
  ToastWith(shell, 3, Row(3, "interrupted"));
  ASSERT_EQ(controller_.overlay().ToastCount(shell), 1u);
  ToastAction(shell, 3, "remove");
  EXPECT_TRUE(downloads_.acts.empty());
}

// Mac PhiChromiumCoordinator.swift:2021-2034: two Phi windows of one
// profile each get the toast; dismissing it in one leaves the other's.
TEST_F(ToastsTest, TwoWindowsOfTheProfileShowTheToastAndDismissAloneEach) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  ASSERT_NE(second, 0);
  controller_.OnOverlayReady(second);
  downloads_.lists[100] = "[" + Row(4, "in_progress", "new.bin") + "]";
  downloads_.lists[200] = downloads_.lists[100];
  controller_.OnDownloadsChanged(first);
  controller_.OnDownloadsChanged(second);
  EXPECT_EQ(controller_.overlay().ToastCount(first), 1u);
  EXPECT_EQ(controller_.overlay().ToastCount(second), 1u);
  DismissToast(first, 4);
  EXPECT_EQ(controller_.overlay().ToastCount(first), 0u);
  EXPECT_EQ(controller_.overlay().ToastCount(second), 1u);
  // A button of the second window's toast acts on that window's Browser.
  ToastAction(second, 4, "cancel");
  EXPECT_EQ(downloads_.acts, (std::vector<std::string>{"200 4 cancel"}));
}

// --- The sidebar footer's indicator -----------------------------------------

std::string Indicator(bool active, int permille, int started) {
  return std::string("{\"v\":1,\"type\":\"state\",\"state\":{") +
         "\"download_indicator\":{\"active\":" + (active ? "true" : "false") +
         ",\"permille\":" + std::to_string(permille) +
         ",\"started\":" + std::to_string(started) + "}}}";
}

TEST_F(DownloadsTest, TheFootersIndicatorFollowsTheDownloads) {
  const ShellId shell = Start();
  EXPECT_TRUE(
      JsonEq(Indicator(false, 0, 0), LastPage(shell, "download_indicator")));
  downloads_.lists[100] = "[" + Row(4, "in_progress") + "]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_TRUE(
      JsonEq(Indicator(true, 500, 1), LastPage(shell, "download_indicator")));
  // The same again says nothing.
  const size_t sent = PostsWith(shell, "download_indicator");
  controller_.OnDownloadsChanged(shell);
  EXPECT_EQ(PostsWith(shell, "download_indicator"), sent);
  downloads_.lists[100] = "[" + Row(4, "complete") + "]";
  controller_.OnDownloadsChanged(shell);
  EXPECT_TRUE(
      JsonEq(Indicator(false, 0, 1), LastPage(shell, "download_indicator")));
}

TEST_F(DownloadsTest, AReloadedPageGetsTheIndicatorWithItsState) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress") + "]";
  controller_.OnDownloadsChanged(shell);
  host_.posts.clear();
  controller_.OnShellPageReady(shell);
  EXPECT_TRUE(SliceIs(LastPage(shell, "\"sidebar\""), "download_indicator",
                      R"({"active":true,"permille":500,"started":1})"));
}

// The window's current profile's downloads only, also right after a
// Space switch, with no notification.
TEST_F(DownloadsTest, TheIndicatorIsOfTheProfileTheWindowPresents) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress") + "]";
  controller_.OnDownloadsChanged(shell);
  Visit(shell, "s3", 300, "Work");
  EXPECT_TRUE(
      JsonEq(Indicator(false, 0, 1), LastPage(shell, "download_indicator")));
  // No toast for the switch's read: the popup and the toasts are unchanged.
  EXPECT_EQ(controller_.overlay().ToastCount(shell), 1u);
}

TEST_F(DownloadsTest, AWindowOnAnotherProfileShowsNoBar) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  ASSERT_NE(second, 0);
  Visit(second, "s3", 300, "Work");
  downloads_.lists[100] = "[" + Row(4, "in_progress") + "]";
  controller_.OnDownloadsChanged(first);
  controller_.OnDownloadsChanged(second);
  EXPECT_TRUE(
      JsonEq(Indicator(true, 500, 1), LastPage(first, "download_indicator")));
  // Never changed, so last said with the second window's full state.
  EXPECT_TRUE(SliceIs(LastPage(second, "download_indicator"),
                      "download_indicator",
                      R"({"active":false,"permille":0,"started":0})"));
}

// A switch to a Space whose Browser has not come: nothing is presented, so
// nothing of the Space left is shown.
TEST_F(DownloadsTest, TheBarGoesWhileTheNextSpaceHasNoBrowser) {
  const ShellId shell = Start();
  downloads_.lists[100] = "[" + Row(4, "in_progress") + "]";
  controller_.OnDownloadsChanged(shell);
  Page(shell, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s3\"}");
  EXPECT_TRUE(
      JsonEq(Indicator(false, 0, 1), LastPage(shell, "download_indicator")));
}

// Rule 19: a vetoed close presents another instance.
TEST_F(DownloadsTest, ACancelledCloseShowsTheInstancePresentedAfterIt) {
  const ShellId shell = Start();
  Visit(shell, "s3", 300, "Work");
  downloads_.lists[100] = "[" + Row(4, "in_progress") + "]";
  controller_.OnShellCloseRequested(shell);
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  controller_.OnShellCloseCancelled(shell);
  host_.RunTasks();
  EXPECT_NE(LastPage(shell, "download_indicator").find("\"active\":true"),
            std::string::npos);
}

}  // namespace
}  // namespace phi_client
