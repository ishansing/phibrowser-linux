// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The tab menu, the menu of the empty area, the "..." menu and the Space
// actions behind them. The controller is driven through its public
// interface; the menus
// are opened with the page's messages and answered like the overlay page
// answers them.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/about_window.h"
#include "client/linux_shell_controller.h"
#include "client/pin_store.h"
#include "client/profile_list.h"
#include "client/settings_window.h"
#include "client/shell_json.h"
#include "client/space_host.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

class MenusTest : public testing::Test {
 protected:
  MenusTest() : controller_(&host_, &NoResource, 10, 10) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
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

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeCommandHost commands_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

// --- The tab menu ----------------------------------------------------------

TEST_F(MenusTest, ARightClickOnATabOpensItsMenuAtThePoint) {
  const ShellId shell = Start();
  RightClickTab(shell, 2, 30, 40);
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"x\":30"), std::string::npos);
  EXPECT_NE(open.find("\"y\":40"), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"duplicate\""), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"close_others\""), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"move:s2\""), std::string::npos);
  EXPECT_EQ(open.find("\"id\":\"move:default-space\""), std::string::npos);
}

TEST_F(MenusTest, ARightClickOnATabThatIsNotListedOpensNothing) {
  const ShellId shell = Start();
  RightClickTab(shell, 99);
  EXPECT_TRUE(LastOpen(shell, "menu").empty());
}

TEST_F(MenusTest, DuplicateOpensTheSameAddressInAForegroundTab) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "duplicate");
  EXPECT_EQ(tabs_.CountCalls("open 100 https://two/"), 1);
  EXPECT_EQ(tabs_.CountCalls("open"), 1);
}

// Unload Tab (issue #7): the loaded background tab is replaced, at its
// place, by an unloaded tab of the same page, then closed.
TEST_F(MenusTest, UnloadTabReplacesTheLoadedTabWithAnUnloadedOneAtItsPlace) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  tabs_.calls.clear();
  Choose(shell, "unload_tab");
  EXPECT_EQ(tabs_.CountCalls("background_batch 100 https://two/|T2 before 3"),
            1);
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 1);
}

// A grouped tab keeps its group: the unloaded tab rejoins it before the
// loaded one closes.
TEST_F(MenusTest, UnloadTabKeepsTheTabsGroup) {
  tabs_.windows[100] = ThreeTabs();
  tabs_.windows[100].items[1].group_id = "g1";
  TabGroup group;
  group.id = "g1";
  tabs_.windows[100].groups.push_back(group);
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  tabs_.calls.clear();
  Choose(shell, "unload_tab");
  EXPECT_EQ(tabs_.CountCalls("group_add 100 g1 9000"), 1);
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 1);
}

// --- Split view ---------------------------------------------------------

// The calls of the split actions, in order: the move, the new tab and the
// split (fake_tab_backend.h spells them "after", "open", "split").
std::vector<std::string> SplitCalls(const FakeTabBackend& tabs) {
  std::vector<std::string> calls;
  for (const std::string& call : tabs.calls) {
    if (call.rfind("after ", 0) == 0 || call.rfind("open ", 0) == 0 ||
        call.rfind("split ", 0) == 0 || call.rfind("activate ", 0) == 0 ||
        call.rfind("join ", 0) == 0) {
      calls.push_back(call);
    }
  }
  return calls;
}

// Split view: tabs 1 to 5, the panes of the split s1 are
// `panes` in that order, `active` the active tab.
TabsSnapshot WithSplit(std::vector<int32_t> panes, int32_t active) {
  TabsSnapshot tabs = ThreeTabs();
  for (int32_t id = 4; id <= 5; ++id) {
    TabItem more = tabs.items[2];
    more.id = id;
    more.title = "T" + std::to_string(id);
    more.url = "https://t" + std::to_string(id) + "/";
    tabs.items.push_back(more);
  }
  for (TabItem& tab : tabs.items) {
    tab.active = tab.id == active;
    if (std::find(panes.begin(), panes.end(), tab.id) != panes.end()) {
      tab.split_id = "s1";
    }
  }
  TabSplit split;
  split.id = "s1";
  split.tabs = std::move(panes);
  tabs.splits = {split};
  return tabs;
}

bool MenuHas(const std::string& menu, const char* item) {
  return menu.find("\"id\":\"" + std::string(item) + "\"") != std::string::npos;
}

// Mac Tab.swift:869-876: "Split with Current" makes the active tab the left
// pane and the pressed one the right, side by side. The framework orders the
// panes by strip position (tab_strip_model.cc AddToNewSplit), so the pressed
// tab is first put right after the active one in the active tab's group, as
// Mac's bridge does (tabs_proxy.cc ArrangeAroundAnchor; t8, 11-30).
TEST_F(MenusTest, SplitWithCurrentPutsThePressedTabRightOfTheActiveOne) {
  const ShellId shell = Start();  // Tabs 1 (active), 2, 3.
  RightClickTab(shell, 3);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"after 100 3 1 ", "split 100 1 3"}));
}

TEST_F(MenusTest, SplitWithCurrentOnATabAboveTheActiveOneMovesItAfter) {
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[0].active = false;
  tabs.items[2].active = true;
  tabs_.windows[100] = tabs;
  const ShellId shell = Start();
  RightClickTab(shell, 1);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"after 100 1 3 ", "split 100 3 1"}));
}

TEST_F(MenusTest, SplitWithCurrentDoesNotMoveATabAlreadyRightAfter) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"split 100 1 2"}));
}

TEST_F(MenusTest, SplitWithCurrentTakesThePressedTabIntoTheActiveTabsGroup) {
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[0].group_id = "ga";
  tabs.items[1].group_id = "gb";
  tabs_.windows[100] = tabs;
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"after 100 2 1 ga", "split 100 1 2"}));
}

// Mac BrowserState+Split.swift:1976-1999, :2180-2245: "Open as Split" opens
// a new tab page in the foreground, beside its partner and in the partner's
// group, the partner left and the new tab right; the new tab is the active
// pane. A new tab page whatever "New tab behavior" says.
TEST_F(MenusTest, OpenAsSplitPairsThePressedTabWithANewTabOnItsRight) {
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[0].group_id = "ga";
  tabs_.windows[100] = tabs;
  const ShellId shell = Start();
  RightClickTab(shell, 1);
  Choose(shell, "open_as_split");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "after 100 9000 1 ga",
                                      "split 100 9000 1"}));
}

// With the active tab a pane of a split that has room, the menu of
// another tab is "Split with Current" now (the test below); with a full
// split it is "Open as Split" and pairs the pressed tab with a new tab, as
// on a tab with no split around (Mac Tab.swift:1033-1036 resolves no route,
// Tab+Sidebar.swift:315-319).
TEST_F(MenusTest, OpenAsSplitOnATabThatIsNotActiveIsTheSame) {
  tabs_.windows[100] = WithSplit({1, 2, 4, 5}, 1);
  const ShellId shell = Start();
  RightClickTab(shell, 3);
  EXPECT_TRUE(MenuHas(LastOpen(shell, "menu"), "open_as_split"));
  Choose(shell, "open_as_split");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "after 100 9000 3 ",
                                      "split 100 9000 3"}));
}

// The panes take the strip's order: a refused move would put the pressed tab
// left, so no split is made.
TEST_F(MenusTest, ARefusedMoveMakesNoSplit) {
  const ShellId shell = Start();
  tabs_.moves_after_succeed = false;
  RightClickTab(shell, 3);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"after 100 3 1 "}));
  tabs_.calls.clear();
  RightClickTab(shell, 1);
  Choose(shell, "open_as_split");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "after 100 9000 1 "}));
}

TEST_F(MenusTest, OpenAsSplitThatOpensNoTabMakesNoSplit) {
  const ShellId shell = Start();
  RightClickTab(shell, 1);
  tabs_.actions_succeed = false;
  Choose(shell, "open_as_split");
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"open 100 "}));
}

// The route is decided again when the row is chosen (Mac performSplitAction
// resolves it on invocation, Tab.swift:818-821): a pressed tab that is in a
// split by then, or an active tab that is, gets nothing.
TEST_F(MenusTest, SplitWithCurrentDoesNothingOnceEitherTabIsSplit) {
  const ShellId shell = Start();
  RightClickTab(shell, 3);
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[0].split_id = "s1";
  tabs.items[1].split_id = "s1";
  tabs_.windows[100] = tabs;
  ViewOf view(100, tabs);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kSplits);
  Choose(shell, "split_with_current");
  EXPECT_TRUE(SplitCalls(tabs_).empty());
}

// Mac Tab.swift:875-881 (.joinFocusedSplit): the pressed tab joins the
// active pane's split right after it (BrowserState+Split.swift:1068-1080,
// AddTabToSplitById); no move and no new split.
TEST_F(MenusTest, SplitWithCurrentJoinsTheActivePanesSplitRightAfterIt) {
  tabs_.windows[100] = WithSplit({1, 2}, 1);
  const ShellId shell = Start();
  RightClickTab(shell, 3);
  EXPECT_TRUE(MenuHas(LastOpen(shell, "menu"), "split_with_current"));
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"join 100 s1 3 1"}));
}

TEST_F(MenusTest, SplitWithCurrentJoinsAfterTheActivePaneOfThree) {
  tabs_.windows[100] = WithSplit({1, 3, 2}, 3);
  const ShellId shell = Start();
  RightClickTab(shell, 4);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"join 100 s1 4 2"}));
}

// A refused join is the end of it: no pair is made instead.
TEST_F(MenusTest, ARefusedJoinDoesNothingElse) {
  tabs_.windows[100] = WithSplit({1, 2}, 2);
  const ShellId shell = Start();
  tabs_.joins_succeed = false;
  RightClickTab(shell, 4);
  Choose(shell, "split_with_current");
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"join 100 s1 4 2"}));
}

// Mac TabSplitActionRoute.resolve (Tab.swift:1033-1036): a full split takes
// no pane; the menu is "Open as Split" (Tab+Sidebar.swift:305-320).
TEST_F(MenusTest, ASplitFullByTheTimeOfTheChoiceJoinsNothing) {
  tabs_.windows[100] = WithSplit({1, 2, 3}, 1);
  const ShellId shell = Start();
  RightClickTab(shell, 4);
  EXPECT_TRUE(MenuHas(LastOpen(shell, "menu"), "split_with_current"));
  // The split is full by the time the row is chosen.
  const TabsSnapshot full = WithSplit({1, 2, 3, 5}, 1);
  tabs_.windows[100] = full;
  ViewOf view(100, full);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kSplits);
  host_.RunTasks();
  Choose(shell, "split_with_current");
  EXPECT_TRUE(SplitCalls(tabs_).empty());
  RightClickTab(shell, 4);
  EXPECT_TRUE(MenuHas(LastOpen(shell, "menu"), "open_as_split"));
  EXPECT_FALSE(MenuHas(LastOpen(shell, "menu"), "split_with_current"));
}

// "Split with New Tab", by Ctrl+Shift+\ and the "..." row.
class SplitWithNewTabTest : public MenusTest {
 protected:
  bool Key(ShellId shell) {
    bool handled = false;
    controller_.OnShellKey(
        shell, 100, 0xDC,
        phi_framework::kShellKeyCtrl | phi_framework::kShellKeyShift, &handled);
    host_.RunTasks();
    return handled;
  }
  // Whether the open "..." menu's row can be chosen.
  bool RowEnabled(ShellId shell) {
    const std::string row =
        OverlayMenuRow(LastOpen(shell, "menu"), "app_split_with_new_tab");
    EXPECT_FALSE(row.empty());
    return !row.empty() && row.find("\"enabled\":false") == std::string::npos;
  }
};

// Mac splitFocusedTabWithNewTab (BrowserState+Split.swift:1847-1864) is the
// "Open as Split" of the focused tab (Tab.swift:859-861): the same calls.
TEST_F(SplitWithNewTabTest, TheKeyDoesWhatOpenAsSplitOfTheCurrentTabDoes) {
  TabsSnapshot tabs = ThreeTabs();
  tabs.items[0].group_id = "ga";
  tabs_.windows[100] = tabs;
  const ShellId shell = Start();
  EXPECT_TRUE(Key(shell));
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "after 100 9000 1 ga",
                                      "split 100 9000 1"}));
}

TEST_F(SplitWithNewTabTest, TheMenuRowDoesTheSame) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  EXPECT_TRUE(RowEnabled(shell));
  Choose(shell, "app_split_with_new_tab");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "after 100 9000 1 ",
                                      "split 100 9000 1"}));
}

// A pane of a split with room gets a new tab page as the pane right
// after it (Mac BrowserState+Split.swift:1846-1857, openNewTabIntoSplit
// :2004-2010), in the foreground (:2063); the framework moves it beside the
// split and into its group (AddTabToSplitById).
TEST_F(SplitWithNewTabTest, APaneOfASplitWithRoomGetsANewPaneRightAfterIt) {
  tabs_.windows[100] = WithSplit({1, 2}, 1);
  const ShellId shell = Start();
  EXPECT_TRUE(Key(shell));
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "join 100 s1 9000 1"}));
}

TEST_F(SplitWithNewTabTest, TheMenuRowOnAPaneOfThreeAddsAfterThatPane) {
  tabs_.windows[100] = WithSplit({1, 3, 2}, 3);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  EXPECT_TRUE(RowEnabled(shell));
  Choose(shell, "app_split_with_new_tab");
  EXPECT_EQ(SplitCalls(tabs_),
            (std::vector<std::string>{"open 100 ", "join 100 s1 9000 2"}));
}

// Mac canSplitFocusedTabWithNewTab (BrowserState+Split.swift:1837): a full
// split has no room.
TEST_F(SplitWithNewTabTest, APaneOfAFullSplitGetsNothing) {
  tabs_.windows[100] = WithSplit({1, 2, 3, 4}, 2);
  const ShellId shell = Start();
  EXPECT_TRUE(Key(shell));
  OpenAppMenu(shell);
  EXPECT_FALSE(RowEnabled(shell));
  EXPECT_TRUE(SplitCalls(tabs_).empty());
}

TEST_F(SplitWithNewTabTest, ANewTabThatDoesNotOpenJoinsNothing) {
  tabs_.windows[100] = WithSplit({1, 2}, 2);
  const ShellId shell = Start();
  tabs_.actions_succeed = false;
  EXPECT_TRUE(Key(shell));
  EXPECT_EQ(SplitCalls(tabs_), (std::vector<std::string>{"open 100 "}));
}

// Mac BrowserState+Split.swift:1834: not in placeholder mode, for a pane too.
TEST_F(SplitWithNewTabTest, APaneInAnEmptiedWindowGetsNothing) {
  tabs_.windows[100] = WithSplit({1, 2}, 1);
  const ShellId shell = Start();
  controller_.OnPlaceholderModeChanged(100, true);
  host_.RunTasks();
  EXPECT_TRUE(Key(shell));
  EXPECT_TRUE(SplitCalls(tabs_).empty());
}

// Mac BrowserState+Split.swift:1834: not in placeholder mode.
TEST_F(SplitWithNewTabTest, AnEmptiedWindowGetsNothing) {
  const ShellId shell = Start();
  controller_.OnPlaceholderModeChanged(100, true);
  host_.RunTasks();
  EXPECT_TRUE(Key(shell));
  OpenAppMenu(shell);
  EXPECT_FALSE(RowEnabled(shell));
  EXPECT_TRUE(SplitCalls(tabs_).empty());
}

// The split's own rows. Tabs 2 and 3 are the panes.
class SplitRowsTest : public MenusTest {
 protected:
  static TabsSnapshot Split(bool horizontal = false, int32_t active = 1) {
    TabsSnapshot tabs = ThreeTabs();
    tabs.items[1].split_id = "s7";
    tabs.items[2].split_id = "s7";
    for (TabItem& tab : tabs.items) {
      tab.active = tab.id == active;
    }
    TabSplit split;
    split.id = "s7";
    split.horizontal = horizontal;
    split.tabs = {2, 3};
    tabs.splits = {split};
    return tabs;
  }
  // The first window with `tabs`, the calls forgotten.
  ShellId StartWith(const TabsSnapshot& tabs) {
    tabs_.windows[100] = tabs;
    const ShellId shell = Start();
    tabs_.calls.clear();
    return shell;
  }
  // The row `item` of the menu of tab 3.
  void ChooseFor3(const TabsSnapshot& tabs, const char* item) {
    const ShellId shell = StartWith(tabs);
    RightClickTab(shell, 3);
    Choose(shell, item);
  }
  std::vector<std::string> Calls() const {
    std::vector<std::string> calls;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("split_style", 0) != 0) {
        calls.push_back(call);
      }
    }
    return calls;
  }
};

TEST_F(SplitRowsTest, ReversePanesNamesTheSplit) {
  ChooseFor3(Split(), "reverse_panes");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"reverse 100 s7"}));
}

// Mac convertSplitLayout (Tab+Sidebar.swift:1224-1230): the other layout.
TEST_F(SplitRowsTest, ConvertTurnsSideBySideIntoStacked) {
  ChooseFor3(Split(), "convert_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"layout 100 s7 horizontal"}));
}

TEST_F(SplitRowsTest, ConvertTurnsStackedIntoSideBySide) {
  ChooseFor3(Split(/*horizontal=*/true), "convert_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"layout 100 s7 vertical"}));
}

TEST_F(SplitRowsTest, RemoveFromSplitEndsTheSplit) {
  ChooseFor3(Split(), "remove_from_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"unsplit 100 s7"}));
}

// Mac SpaceSessionController+Actions.swift:617-656: the inactive pane first.
TEST_F(SplitRowsTest, CloseClosesEveryPaneTheActiveOneLast) {
  ChooseFor3(Split(false, /*active=*/2), "close");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"close 100 3", "close 100 2"}));
}

TEST_F(SplitRowsTest, CloseSplitClosesEveryPane) {
  ChooseFor3(Split(), "close_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"close 100 2", "close 100 3"}));
}

// Mac openURLsAsSplit (BrowserState+Split.swift:2380-2397, :2432-2475): the
// panes' addresses open again at the end of the strip, the second one the
// active pane of the new split, in the same layout.
TEST_F(SplitRowsTest, DuplicateSplitOpensBothAddressesAsANewSplit) {
  ChooseFor3(Split(), "duplicate_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"open 100 https://two/",
                                               "open 100 https://t3/",
                                               "split 100 9001 9000"}));
}

TEST_F(SplitRowsTest, DuplicateOfAStackedSplitIsStacked) {
  ChooseFor3(Split(/*horizontal=*/true), "duplicate_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{
                         "open 100 https://two/", "open 100 https://t3/",
                         "split 100 9001 9000", "layout 100 s1 horizontal"}));
}

// Every address is tried even when a tab does not open; no split is made.
TEST_F(SplitRowsTest, DuplicateSplitThatOpensNoTabMakesNoSplit) {
  const ShellId shell = StartWith(Split(true));
  tabs_.actions_succeed = false;
  RightClickTab(shell, 3);
  Choose(shell, "duplicate_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"open 100 https://two/",
                                               "open 100 https://t3/"}));
}

// Mac openURLsAsSplit (BrowserState+Split.swift:2375-2397): a pair of
// the first two addresses, then each further one opened and added at the
// end once the split is up (:596-611, slot = the pane count), in the split's
// layout; each new tab in the foreground (:2063), so the last is active.
TEST_F(SplitRowsTest, DuplicateOfThreePanesMakesAPairThenAddsTheThird) {
  TabsSnapshot tabs = WithSplit({1, 3, 2}, 1);
  tabs.splits[0].horizontal = true;
  tabs_.next_split = 5;
  ChooseFor3(tabs, "duplicate_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{
                         "open 100 https://t1/", "open 100 https://t3/",
                         "split 100 9001 9000", "layout 100 s5 horizontal",
                         "open 100 https://two/", "join 100 s5 9002 2"}));
}

TEST_F(SplitRowsTest, DuplicateOfFourPanesAddsTwo) {
  tabs_.next_split = 5;
  ChooseFor3(WithSplit({4, 3, 2, 1}, 1), "duplicate_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{
                         "open 100 https://t4/", "open 100 https://t3/",
                         "split 100 9001 9000", "open 100 https://two/",
                         "join 100 s5 9002 2", "open 100 https://t1/",
                         "join 100 s5 9003 3"}));
}

// A refused join leaves the rest to open as normal tabs: every address
// gets a tab.
TEST_F(SplitRowsTest, DuplicateWithARefusedPaneStillOpensEveryAddress) {
  tabs_.next_split = 5;
  const ShellId shell = StartWith(WithSplit({4, 3, 2, 1}, 1));
  tabs_.joins_succeed = false;
  RightClickTab(shell, 3);
  Choose(shell, "duplicate_split");
  EXPECT_EQ(Calls(), (std::vector<std::string>{
                         "open 100 https://t4/", "open 100 https://t3/",
                         "split 100 9001 9000", "open 100 https://two/",
                         "join 100 s5 9002 2", "open 100 https://t1/"}));
}

// Mac Tab+Sidebar.swift:1120-1123: every pane's address, or nothing.
TEST_F(SplitRowsTest, DuplicateOfThreePanesWithAnAddressMissingDoesNothing) {
  TabsSnapshot tabs = WithSplit({1, 3, 2}, 1);
  const ShellId shell = StartWith(tabs);
  RightClickTab(shell, 3);
  tabs.items[1].url = "";
  tabs_.windows[100] = tabs;
  ViewOf view(100, tabs);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kBulk);
  host_.RunTasks();
  tabs_.calls.clear();
  Choose(shell, "duplicate_split");
  EXPECT_TRUE(Calls().empty());
}

// The split is looked up when the row is chosen: gone by then, nothing (Mac
// closeSplit too, Tab+Sidebar.swift:1205-1214: no group, nothing).
TEST_F(SplitRowsTest, TheRowsDoNothingOnceTheSplitHasEnded) {
  const ShellId shell = StartWith(ThreeTabs());
  const auto changed = [this](const TabsSnapshot& tabs) {
    tabs_.windows[100] = tabs;
    ViewOf view(100, tabs);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kSplits);
    host_.RunTasks();
  };
  for (const char* item : {"duplicate_split", "reverse_panes", "convert_split",
                           "remove_from_split", "close_split"}) {
    SCOPED_TRACE(item);
    changed(Split());
    const std::string before = LastOpen(shell, "menu");
    RightClickTab(shell, 3);
    const std::string menu = LastOpen(shell, "menu");
    ASSERT_NE(menu, before) << "no new menu opened";
    ASSERT_NE(menu.find("\"id\":\"" + std::string(item) + "\""),
              std::string::npos);
    changed(ThreeTabs());
    tabs_.calls.clear();
    Choose(shell, item);
    EXPECT_TRUE(Calls().empty());
  }
}

// --- Move Focused Pane and the close button with Alt ---------------------

// Mac movePaneBackward / movePaneForward (Tab+Sidebar.swift:1186-1203): the
// FOCUSED pane moves one slot (moveTabInSplit, BrowserState+Split.swift:
// 1133-1140), whichever pane's menu was opened. Tab 2 is the active pane in
// the middle; the menu is tab 3's.
TEST_F(SplitRowsTest, MoveFocusedPaneLeftMovesTheActivePaneOneSlot) {
  ChooseFor3(WithSplit({1, 2, 3}, 2), "move_pane_back");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"move_pane 100 2 0"}));
}

TEST_F(SplitRowsTest, MoveFocusedPaneRightMovesTheActivePaneOneSlot) {
  ChooseFor3(WithSplit({1, 2, 3, 4}, 2), "move_pane_forward");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"move_pane 100 2 2"}));
}

// A refused move does nothing else.
TEST_F(SplitRowsTest, ARefusedMoveDoesNothingElse) {
  tabs_.moves_in_split_succeed = false;
  ChooseFor3(WithSplit({1, 2, 3}, 2), "move_pane_back");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"move_pane 100 2 0"}));
}

// The focused pane is looked up when the row is chosen (Mac's actions read
// the slot again, :1189-1202): at that end by then, or no pane focused,
// nothing.
TEST_F(SplitRowsTest, TheMoveRowsDoNothingWhenThePaneCannotMoveAnyMore) {
  const ShellId shell = StartWith(WithSplit({1, 2, 3}, 2));
  const auto changed = [this](const TabsSnapshot& tabs) {
    tabs_.windows[100] = tabs;
    ViewOf view(100, tabs);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kSplits);
    host_.RunTasks();
  };
  const struct {
    const char* item;
    TabsSnapshot then;
  } cases[] = {{"move_pane_back", WithSplit({2, 1, 3}, 2)},
               {"move_pane_forward", WithSplit({1, 3, 2}, 2)},
               {"move_pane_back", WithSplit({1, 2, 3}, 5)}};
  for (const auto& [item, then] : cases) {
    SCOPED_TRACE(item);
    changed(WithSplit({1, 2, 3}, 2));
    RightClickTab(shell, 3);
    changed(then);
    tabs_.calls.clear();
    Choose(shell, item);
    EXPECT_TRUE(Calls().empty());
  }
}

// Mac closeTapped with the drop symbol (SidebarCellViews.swift:1154-1162):
// removeTabFromSplit takes that pane out, the others stay split
// (BrowserState+Split.swift:1111-1122, RemoveTabFromSplitById).
TEST_F(SplitRowsTest, TheCloseButtonWithAltTakesThePaneOutOfAWideSplit) {
  const ShellId shell = StartWith(WithSplit({1, 2, 3}, 1));
  Page(shell, R"({"v":1,"type":"tab_remove_from_split","id":2})");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"unpane 100 2"}));
}

// A pair: Mac ends the split itself (:1116-1118), both panes stay open.
TEST_F(SplitRowsTest, TheCloseButtonWithAltOnAPairEndsTheSplit) {
  const ShellId shell = StartWith(Split());
  Page(shell, R"({"v":1,"type":"tab_remove_from_split","id":3})");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"unsplit 100 s7"}));
}

TEST_F(SplitRowsTest, ARefusedRemovalDoesNothingElse) {
  const ShellId shell = StartWith(WithSplit({1, 2, 3}, 1));
  tabs_.removals_from_split_succeed = false;
  Page(shell, R"({"v":1,"type":"tab_remove_from_split","id":3})");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"unpane 100 3"}));
}

// An id that is no pane of a split, or no tab of the window: nothing.
TEST_F(SplitRowsTest, TheRemovalOfATabInNoSplitDoesNothing) {
  const ShellId shell = StartWith(WithSplit({1, 2, 3}, 1));
  Page(shell, R"({"v":1,"type":"tab_remove_from_split","id":4})");
  Page(shell, R"({"v":1,"type":"tab_remove_from_split","id":77})");
  EXPECT_TRUE(Calls().empty());
}

// A split's segment has the close button and the double click a tab row has:
// one pane closes (Mac SidebarCellViews.swift:1065-1071, :1215-1221), the
// double click only while the setting is on and no modifier is held
// (Tab.swift:755-763).
TEST_F(SplitRowsTest, ASegmentsCloseClosesThatPaneOnly) {
  const ShellId shell = StartWith(Split());
  Page(shell, R"({"v":1,"type":"tab_close","id":3})");
  EXPECT_EQ(Calls(), (std::vector<std::string>{"close 100 3"}));
}

TEST_F(SplitRowsTest, ASegmentsDoubleClickFollowsTheSetting) {
  const ShellId shell = StartWith(Split());
  constexpr char kDouble[] =
      R"({"v":1,"type":"tab_double_click","id":3,"ctrl":false,)"
      R"("shift":false,"alt":false,"meta":false})";
  Page(shell, kDouble);
  EXPECT_TRUE(Calls().empty());
  controller_.SetDoubleClickClosesTabs(true);
  Page(shell, R"({"v":1,"type":"tab_double_click","id":3,"ctrl":false,)"
              R"("shift":true,"alt":false,"meta":false})");
  EXPECT_TRUE(Calls().empty());
  Page(shell, kDouble);
  EXPECT_EQ(Calls(), (std::vector<std::string>{"close 100 3"}));
}

// SetSplitViewStyle (phi_framework_api.h:1040-1051): the page's split_style
// goes to the Browser the window presents, once per change, and to each
// Browser the window presents later (Windows PushSplitViewStyle pushes every
// Browser and skips an unchanged one, phi_shell_window.cc:1249-1328).
constexpr char kSplitStyle[] =
    R"({"v":1,"type":"split_style","focus":"#D95757FF",)"
    R"("background":"#E4A2A0FF","divider":"#FAFAFAFF","border":"#0000000A"})";

TEST_F(MenusTest, TheSplitStyleGoesToThePresentedBrowserOncePerChange) {
  const ShellId shell = Start();
  EXPECT_EQ(tabs_.CountCalls("split_style"), 0);
  Page(shell, kSplitStyle);
  Page(shell, kSplitStyle);
  EXPECT_EQ(tabs_.calls.back(),
            "split_style 100 FFD95757 FFE4A2A0 FFFAFAFA 0A000000 0");
  EXPECT_EQ(tabs_.CountCalls("split_style"), 1);
  Page(
      shell,
      R"({"v":1,"type":"split_style","focus":"#1E7099FF",)"
      R"("background":"#3A3A3AFF","divider":"#252525FF","border":"#FFFFFF0F"})");
  EXPECT_EQ(tabs_.CountCalls("split_style"), 2);
  EXPECT_EQ(tabs_.calls.back(),
            "split_style 100 FF1E7099 FF3A3A3A FF252525 0FFFFFFF 0");
}

// Each Space has its own colours (Windows pushes each Browser its Space's
// palette): the page's style is the Space its sidebar shows, and a Browser
// shown later gets its own Space's style, never the one before it.
constexpr char kOtherSplitStyle[] =
    R"({"v":1,"type":"split_style","focus":"#73BD4BFF",)"
    R"("background":"#B5D896FF","divider":"#FAFAFAFF","border":"#0000000A"})";

TEST_F(MenusTest, EachBrowserGetsTheSplitStyleOfItsOwnSpace) {
  const ShellId shell = Start();
  Page(shell, kSplitStyle);
  Visit(shell, "s2", 200);
  EXPECT_EQ(tabs_.CountCalls("split_style 200"), 0)
      << "the first Space's colours went to the second's Browser";
  Page(shell, kOtherSplitStyle);
  EXPECT_EQ(tabs_.CountCalls("split_style 200 FF73BD4B"), 1);
  Page(shell,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  Page(shell, kSplitStyle);
  // Browser 100 has its Space's colours already; 200 kept its own.
  EXPECT_EQ(tabs_.CountCalls("split_style 100"), 1);
  EXPECT_EQ(tabs_.CountCalls("split_style"), 2);
}

// Mac: every Space's split has its own ring
// (SplitPaneHostView.swift:2022-2028). The New Space form's preview arrives
// while the first Space is still the current one, so its Browser gets the
// draft's colours; the page then sends the colours of each Space the window
// shows, also when they repeat the last ones, and each Browser ends with its
// own Space's.
constexpr char kSelectDefaultSpace[] =
    R"({"v":1,"type":"space_select","space_id":"default-space"})";

TEST_F(MenusTest, AFormsPreviewIsReplacedWhenItIsCancelled) {
  const ShellId shell = Start();
  Page(shell, kSplitStyle);       // The Space's own.
  Page(shell, kOtherSplitStyle);  // The preview.
  Page(shell, kSplitStyle);       // Cancel.
  EXPECT_EQ(tabs_.calls.back(),
            "split_style 100 FFD95757 FFE4A2A0 FFFAFAFA 0A000000 0");
  EXPECT_EQ(tabs_.CountCalls("split_style"), 3);
}

TEST_F(MenusTest, ASpaceMadeWithThePreviewedColoursGetsThem) {
  const ShellId shell = Start();
  Page(shell, kSplitStyle);       // The first Space's own.
  Page(shell, kOtherSplitStyle);  // The preview.
  Visit(shell, "s2", 200);
  Page(shell, kOtherSplitStyle);  // The new Space's.
  EXPECT_EQ(tabs_.CountCalls("split_style 200 FF73BD4B"), 1);
  Page(shell, kSelectDefaultSpace);
  Page(shell, kSplitStyle);
  EXPECT_EQ(tabs_.calls.back(),
            "split_style 100 FFD95757 FFE4A2A0 FFFAFAFA 0A000000 0");
  EXPECT_EQ(tabs_.CountCalls("split_style 200"), 1);
}

TEST_F(MenusTest, TwoSpacesOfTheSameColoursBothGetThem) {
  const ShellId shell = Start();
  Page(shell, kSplitStyle);
  Visit(shell, "s2", 200);
  Page(shell, kSplitStyle);
  EXPECT_EQ(tabs_.CountCalls("split_style 100 FFD95757"), 1);
  EXPECT_EQ(tabs_.CountCalls("split_style 200 FFD95757"), 1);
}

// The page's message can arrive before the new Space has its Browser: it is
// kept for the Space and given to the Browser as it is presented.
TEST_F(MenusTest, ASpaceWithoutABrowserYetKeepsItsStyle) {
  const ShellId shell = Start();
  Page(shell, kSplitStyle);
  Page(shell, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s2\"}");
  Page(shell, kSplitStyle);
  EXPECT_EQ(tabs_.CountCalls("split_style 200"), 0);
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, instances_.requested_profiles.size(),
                              "Default");
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("split_style 200 FFD95757"), 1);
}

TEST_F(MenusTest, AMalformedSplitStyleIsDropped) {
  const ShellId shell = Start();
  Page(shell, R"({"v":1,"type":"split_style","focus":"#D95757FF"})");
  Page(
      shell,
      R"({"v":1,"type":"split_style","focus":"#D95757","background":"#E4A2A0FF",)"
      R"("divider":"#FAFAFAFF","border":"#0000000A"})");
  EXPECT_EQ(tabs_.CountCalls("split_style"), 0);
}

TEST_F(MenusTest, DuplicateOfATabWithoutAnAddressDoesNothing) {
  tabs_.windows[100] = ThreeTabs("");
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "duplicate");
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
}

TEST_F(MenusTest, CopyLinkHandsThePageTheAddressAndTheClientDoesNothing) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  EXPECT_NE(LastOpen(shell, "menu").find("\"copy\":\"https://two/\""),
            std::string::npos);
  const size_t calls = tabs_.calls.size();
  Choose(shell, "copy_link");
  EXPECT_EQ(tabs_.calls.size(), calls);
}

TEST_F(MenusTest, CloseClosesThatTabNotTheActiveOne) {
  const ShellId shell = Start();
  RightClickTab(shell, 3);
  Choose(shell, "close");
  EXPECT_EQ(tabs_.CountCalls("close 100 3"), 1);
  EXPECT_EQ(tabs_.CountCalls("close"), 1);
}

TEST_F(MenusTest, CloseOtherTabsClosesEveryTabButTheOne) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "close_others");
  EXPECT_EQ(tabs_.CountCalls("close 100 1"), 1);
  EXPECT_EQ(tabs_.CountCalls("close 100 3"), 1);
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 0);
}

TEST_F(MenusTest, CloseTabsAboveAndBelowCloseTheStripNeighbours) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "close_above");
  EXPECT_EQ(tabs_.CountCalls("close 100 1"), 1);
  EXPECT_EQ(tabs_.CountCalls("close"), 1);
  RightClickTab(shell, 2);
  Choose(shell, "close_below");
  EXPECT_EQ(tabs_.CountCalls("close 100 3"), 1);
  EXPECT_EQ(tabs_.CountCalls("close"), 2);
}

TEST_F(MenusTest, AGreyItemDoesNothingWhenItsIdArrivesAnyway) {
  const ShellId shell = Start();
  RightClickTab(shell, 1);  // Nothing above the first tab.
  Choose(shell, "close_above");
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
}

TEST_F(MenusTest, ADismissedMenuDoesNothing) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Dismiss(shell, "outside", "menu");
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
}

TEST_F(MenusTest, ATabThatWentAwayWhileTheMenuWasOpenIsNotClosed) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  TabsSnapshot now = ThreeTabs();
  now.items.erase(now.items.begin() + 1);
  tabs_.windows[100] = now;
  ViewOf view(100, now);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kTabs);
  Choose(shell, "close");
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
}

TEST_F(MenusTest, CloseOthersUsesTheTabsOfTheMomentOfTheChoice) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  TabsSnapshot now = ThreeTabs();
  now.items.erase(now.items.begin());  // Tab 1 closed meanwhile.
  tabs_.windows[100] = now;
  ViewOf view(100, now);
  controller_.OnWindowChanged(view.view,
                              phi_framework::WindowChangeReason::kTabs);
  Choose(shell, "close_others");
  EXPECT_EQ(tabs_.CountCalls("close 100 3"), 1);
  EXPECT_EQ(tabs_.CountCalls("close 100 1"), 0);
}

// --- Move to Space ----------------------------------------------------------

TEST_F(MenusTest, WithOneSpaceThereIsNoMoveToSpace) {
  source_.spaces = {StyledSpace("default-space")};
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  EXPECT_EQ(LastOpen(shell, "menu").find("move_to_space"), std::string::npos);
}

TEST_F(MenusTest, MovingToAVisitedSpaceMovesTheTabAndShowsThatSpace) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  Page(shell,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  RightClickTab(shell, 2);
  Choose(shell, "move:s2");
  EXPECT_EQ(tabs_.CountCalls("move 100 2 200"), 1);
  EXPECT_NE(LastPage(shell, "\"current\":\"s2\""), "");
  EXPECT_EQ(host_.presented_instance(shell), 200);
}

// A tab moved from another Space is no user's new tab:
// "Open new tabs" at the top does not place it.
TEST_F(MenusTest, AtTheTopAMovedTabIsNotPlaced) {
  const ShellId shell = Start();
  controller_.SetNewTabsAtTop(true);
  Visit(shell, "s2", 200);
  Page(shell, R"({"v":1,"type":"space_select","space_id":"default-space"})");
  RightClickTab(shell, 2);
  Choose(shell, "move:s2");
  EXPECT_EQ(tabs_.CountCalls("move 100 2 200"), 1);
  EXPECT_EQ(tabs_.CountCalls("place "), 0);
}

TEST_F(MenusTest, MovingToAnUnvisitedSpaceCreatesItsBrowserThenMoves) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "move:s2");
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_EQ(tabs_.CountCalls("move"), 0);  // Nothing to move into yet.
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, 1);
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("move 100 2 200"), 1);
  EXPECT_EQ(host_.presented_instance(shell), 200);
}

TEST_F(MenusTest,
       MovingToASpaceOfAnotherProfileReopensTheAddressAndClosesTheTab) {
  const ShellId shell = Start();
  RightClickTab(shell, 2);
  Choose(shell, "move:s3");
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_EQ(instances_.requested_profiles[0], "Work");
  tabs_.windows[200] = ThreeTabs();
  framework_.RequestedBrowser(200, 1, "Work");
  host_.RunTasks();
  EXPECT_EQ(tabs_.CountCalls("move"), 0);  // A page cannot cross profiles.
  EXPECT_EQ(tabs_.CountCalls("open 200 https://two/"), 1);
  EXPECT_EQ(tabs_.CountCalls("close 100 2"), 1);
}

TEST_F(MenusTest, ARefusedMoveOfAVisitedSpaceLeavesTheWindowWhereItIs) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  Page(shell,
       "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  tabs_.moves_succeed = false;
  RightClickTab(shell, 2);
  Choose(shell, "move:s2");
  EXPECT_EQ(host_.presented_instance(shell), 100);
}

// --- A loading tab moved to another Browser keeps its progress ------------
//
// Mac: a tab's progress is its page's own (Tab.swift:488-490, the web
// contents' loadProgress) and Move to Space moves that page into the target
// Space's window (SpaceManager.swift:6243-6249), whose header then reads the
// current tab's progress (WebContentHeader.swift:425-435).

class MovedProgressTest : public MenusTest {
 protected:
  // default-space shows Browser 100 (tabs 1-3, 1 active) and s2 was visited
  // as Browser 200 (tabs 7 and 8); tab 2 reported 0.4 in Browser 100.
  ShellId StartLoadingTwo() {
    const ShellId shell = Start();
    Visit(shell, "s2", 200);
    tabs_.windows[200] = Others();
    Snapshot(200, tabs_.windows[200]);
    Page(shell, R"({"v":1,"type":"space_select","space_id":"default-space"})");
    controller_.OnTabLoadProgress(100, 2, 0.4);
    return shell;
  }
  static TabsSnapshot Others() {
    TabsSnapshot others;
    for (int32_t id : {7, 8}) {
      TabItem tab;
      tab.id = id;
      tab.url = "https://t" + std::to_string(id) + "/";
      tab.active = id == 7;
      others.items.push_back(tab);
    }
    return others;
  }
  // Browser 100 without tab 2.
  static TabsSnapshot SourceAfter() {
    TabsSnapshot source = ThreeTabs();
    source.items.erase(source.items.begin() + 1);
    return source;
  }
  // Browser 200 with tab 2 at its end, active, as Chromium inserts it.
  static TabsSnapshot TargetAfter() {
    TabsSnapshot target = Others();
    target.items[0].active = false;
    TabItem moved = ThreeTabs().items[1];
    moved.active = true;
    target.items.push_back(moved);
    target.nav.url = moved.url;
    return target;
  }
  void Snapshot(int64_t window, const TabsSnapshot& tabs) {
    ViewOf view(window, tabs);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kTabs);
    host_.RunTasks();
  }
  // The real Move to Space of tab 2: the framework moves it at once (the
  // backend's state), its snapshots come later (posted, in no fixed order).
  void MoveTwoToS2(ShellId shell) {
    tabs_.on_move = [this] {
      tabs_.windows[100] = SourceAfter();
      tabs_.windows[200] = TargetAfter();
    };
    RightClickTab(shell, 2);
    Choose(shell, "move:s2");
    ASSERT_EQ(tabs_.CountCalls("move 100 2 200"), 1);
    ASSERT_EQ(host_.presented_instance(shell), 200);
  }
  std::string LastNav(ShellId shell) {
    return SliceOf(LastPage(shell, "\"nav\""), "nav");
  }
};

TEST_F(MovedProgressTest, TheTargetsSnapshotAfterTheSourcesKeepsTheProgress) {
  const ShellId shell = StartLoadingTwo();
  MoveTwoToS2(shell);
  Snapshot(100, SourceAfter());
  Snapshot(200, TargetAfter());
  EXPECT_TRUE(HasMembers(LastNav(shell), R"({"progress":0.4})"))
      << LastNav(shell);
}

TEST_F(MovedProgressTest, TheTargetsSnapshotBeforeTheSourcesKeepsTheProgress) {
  const ShellId shell = StartLoadingTwo();
  MoveTwoToS2(shell);
  Snapshot(200, TargetAfter());
  Snapshot(100, SourceAfter());
  EXPECT_TRUE(HasMembers(LastNav(shell), R"({"progress":0.4})"))
      << LastNav(shell);
}

// The moved tab's record is the target Browser's now: the source closing
// takes only the records of the tabs it still holds.
TEST_F(MovedProgressTest, TheSourceClosingKeepsTheMovedTabsProgress) {
  const ShellId shell = StartLoadingTwo();
  controller_.OnTabLoadProgress(100, 1, 0.3);
  MoveTwoToS2(shell);
  Snapshot(100, SourceAfter());
  Snapshot(200, TargetAfter());
  host_.KillWindow(100);
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  EXPECT_EQ(1u, controller_.LoadProgressCountForTest());
  controller_.OnTabLoadProgress(200, 7, 0.2);  // Another tab, not shown.
  EXPECT_TRUE(HasMembers(LastNav(shell), R"({"progress":0.4})"))
      << LastNav(shell);
}

// A tab that left its Browser and is in no other Browser's snapshot by that
// Browser's next one was closed: its record goes (no growth without bound).
TEST_F(MovedProgressTest, ATabThatLeftForNoBrowserIsForgotten) {
  StartLoadingTwo();
  Snapshot(100, SourceAfter());  // Tab 2 closed while it loads.
  Snapshot(100, SourceAfter());  // The Browser's next snapshot.
  EXPECT_EQ(0u, controller_.LoadProgressCountForTest());
}

// --- The menu of the empty area ----------------------------------------------

TEST_F(MenusTest, ARightClickOnTheEmptyAreaOpensTheAreaMenu) {
  const ShellId shell = Start();
  RightClickArea(shell, 50, 600);
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"id\":\"new_tab\""), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"delete_space\""), std::string::npos);
  EXPECT_EQ(OverlayMenuRow(open, "delete_space").find("\"enabled\":false"),
            std::string::npos);
}

// --- The "..." app menu --------------------------------------------------

TEST_F(MenusTest, TheAppMenuMessageOpensTheAppMenuAtThePoint) {
  const ShellId shell = Start();
  OpenAppMenu(shell, 250, 58);
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"id\":\"app_new_tab\""), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"app_dev_tools\""),
            std::string::npos);  // nested
  EXPECT_NE(open.find("\"x\":250"), std::string::npos);
  EXPECT_NE(open.find("\"y\":58"), std::string::npos);
  // The framework was asked whether the Chromium rows are enabled.
  bool asked = false;
  for (const std::string& call : commands_.calls) {
    asked = asked || call == "enabled 100 35003";
  }
  EXPECT_TRUE(asked);
}

// The Settings row opens the settings window, as Ctrl+, does.
TEST_F(MenusTest, TheSettingsRowOpensTheSettingsWindow) {
  SettingsWindow settings(&host_);
  controller_.SetSettings(&settings);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_settings");
  ASSERT_NE(settings.shell(), 0);
  EXPECT_EQ(host_.kinds[settings.shell()], phi_framework::kShellKindSettings);
  controller_.SetSettings(nullptr);
}

// The Spaces menu's "URL Rules..." opens the settings window
// and its next state opens the editor (Mac AppController+Menu.swift:
// 2652-2662, openURLRulesEditor :3407; on Linux a layer of the settings
// window).
TEST_F(MenusTest, TheUrlRulesRowOpensTheEditorInTheSettingsWindow) {
  SettingsWindow settings(&host_);
  controller_.SetSettings(&settings);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_url_rules");
  ASSERT_NE(settings.shell(), 0);
  EXPECT_EQ(host_.kinds[settings.shell()], phi_framework::kShellKindSettings);
  settings.OnPageReady(settings.shell());
  ASSERT_FALSE(host_.posts.empty());
  EXPECT_NE(host_.posts.back().json.find(R"("url_rules_open":true)"),
            std::string::npos);
  controller_.SetSettings(nullptr);
}

// The About row opens the About window, also behind the
// access gate (Mac AppController+Menu.swift:3979-3982).
TEST_F(MenusTest, TheAboutRowOpensTheAboutWindow) {
  AboutWindow about(&host_);
  controller_.SetAbout(&about);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_about");
  ASSERT_NE(about.shell(), 0);
  EXPECT_EQ(host_.kinds[about.shell()], phi_framework::kShellKindAbout);
  controller_.SetAbout(nullptr);
}

TEST_F(MenusTest, AppMenuClientRowsRunTheShortcutsCommand) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_new_tab");
  EXPECT_EQ(commands_.calls.back(), "new_tab 100 ''");
  OpenAppMenu(shell);
  Choose(shell, "app_reopen_tab");
  EXPECT_EQ(commands_.calls.back(), "exec 100 34028");
  OpenAppMenu(shell);
  Choose(shell, "app_new_window");
  EXPECT_EQ(commands_.calls.back(), "exec 100 34000");
  OpenAppMenu(shell);
  Choose(shell, "app_back");
  EXPECT_EQ(commands_.calls.back(), "back 100");
  OpenAppMenu(shell);
  Choose(shell, "app_forward");
  EXPECT_EQ(commands_.calls.back(), "forward 100");
}

TEST_F(MenusTest, AppMenuQuitIsTheFrameworksQuit) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_quit");
  EXPECT_EQ(1, host_.quit_requests);
}

TEST_F(MenusTest, AppMenuChromiumRowsExecuteTheirCommand) {
  const ShellId shell = Start();
  const struct {
    const char* id;
    const char* call;
  } rows[] = {{"app_print", "exec 100 35003"},
              {"app_find", "exec 100 37000"},
              {"app_zoom_in", "exec 100 38001"},
              {"app_zoom_out", "exec 100 38003"},
              {"app_zoom_reset", "exec 100 38002"},
              {"app_save_page", "exec 100 35004"},
              {"app_task_manager", "exec 100 40006"},
              {"app_view_source", "exec 100 35002"},
              {"app_dev_tools", "exec 100 40004"}};
  for (const auto& row : rows) {
    OpenAppMenu(shell);
    Choose(shell, row.id);
    EXPECT_EQ(commands_.calls.back(), row.call) << row.id;
  }
}

// The History submenu lists the recently closed tabs, read when the
// menu opens (Windows refreshes its History group at open,
// phi_app_menu.cc:354-355,659-663), at most the 10 Mac lists
// (history_menu_bridge.mm:68), through the menu's own instance.
std::string ClosedJson(int count, int first_id = 100) {
  std::string json = "{\"openTabs\":[],\"recentlyClosed\":[";
  for (int i = 0; i < count; ++i) {
    json += std::string(i ? "," : "") +
            "{\"sessionId\":" + std::to_string(first_id + i) +
            ".0,\"title\":\"Closed " + std::to_string(i) +
            "\",\"url\":\"https://c" + std::to_string(i) + ".example/\"}";
  }
  return json + "]}";
}

TEST_F(MenusTest,
       TheAppMenuListsTheRecentlyClosedTabsOfTheInstanceNewestFirst) {
  tabs_.search_json[100] = ClosedJson(2);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  const size_t first = open.find("\"id\":\"app_closed:100\"");
  const size_t second = open.find("\"id\":\"app_closed:101\"");
  ASSERT_NE(first, std::string::npos);
  ASSERT_NE(second, std::string::npos);
  EXPECT_LT(first, second);
  EXPECT_TRUE(OverlayHas(
      open, R"({"label":"Closed 0","page_url":"https://c0.example/"})"));
  EXPECT_EQ(1, tabs_.CountCalls("searchtabs 100"));
}

TEST_F(MenusTest, TheAppMenuListsAtMostTenRecentlyClosedTabs) {
  tabs_.search_json[100] = ClosedJson(12);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("app_closed:109"), std::string::npos);
  EXPECT_EQ(open.find("app_closed:110"), std::string::npos);
}

TEST_F(MenusTest, TheRecentlyClosedTabsAreReadAgainEachTimeTheMenuOpens) {
  tabs_.search_json[100] = ClosedJson(1, 100);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  EXPECT_NE(LastOpen(shell, "menu").find("app_closed:100"), std::string::npos);
  Choose(shell, "app_new_tab");
  tabs_.search_json[100] = ClosedJson(1, 200);
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_EQ(open.find("app_closed:100"), std::string::npos);
  EXPECT_NE(open.find("app_closed:200"), std::string::npos);
}

TEST_F(MenusTest, ChoosingAClosedRowRestoresItIntoTheInstanceTheMenuWasUsedOn) {
  tabs_.search_json[100] = ClosedJson(2);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_closed:101");
  EXPECT_EQ(1, tabs_.CountCalls("openclosed 100 101"));
  EXPECT_EQ(1, tabs_.CountCalls("openclosed"));
}

TEST_F(MenusTest, AClosedRowThatIsNotInTheMenuIsNotRestored) {
  tabs_.search_json[100] = ClosedJson(1);
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_closed:999");
  OpenAppMenu(shell);
  Choose(shell, "app_closed:abc");
  EXPECT_EQ(0, tabs_.CountCalls("openclosed"));
}

// Shell header rule 42: the visited pages come from the shell host, up to 15,
// read when the menu opens through the menu's own instance; the first call for
// a profile only starts the query (it answers "[]"), so the Browser is read
// when it is presented, long before the menu.
std::string VisitedJson(int count, const char* prefix = "V") {
  std::string json = "[";
  for (int i = 0; i < count; ++i) {
    json += std::string(i ? "," : "") + "{\"url\":\"https://v" +
            std::to_string(i) + ".example/\",\"title\":\"" + prefix +
            std::to_string(i) +
            "\",\"visitTime\":" + std::to_string(1764000000000 - i) + "}";
  }
  return json + "]";
}

int Reads(const FakeShellHost& host, int64_t window) {
  int count = 0;
  for (int64_t read : host.visited_reads) {
    count += read == window ? 1 : 0;
  }
  return count;
}

TEST_F(MenusTest, TheVisitedPagesAreAskedForWhenABrowserIsPresented) {
  Start();
  EXPECT_GE(Reads(host_, 100), 1);
}

TEST_F(MenusTest, TheAppMenuListsTheVisitedPagesNewestFirstUnderTheirHeading) {
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(2);
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  const size_t heading = open.find("\"label\":\"Recently Visited\"");
  const size_t first = open.find("\"id\":\"app_visited:0\"");
  const size_t second = open.find("\"id\":\"app_visited:1\"");
  ASSERT_NE(heading, std::string::npos);
  ASSERT_NE(first, std::string::npos);
  EXPECT_LT(heading, first);
  EXPECT_LT(first, second);
  EXPECT_TRUE(
      OverlayHas(open, R"({"label":"V0","page_url":"https://v0.example/"})"));
}

TEST_F(MenusTest, TheAppMenuListsAtMostFifteenVisitedPages) {
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(17);
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("app_visited:14"), std::string::npos);
  EXPECT_EQ(open.find("app_visited:15"), std::string::npos);
}

TEST_F(MenusTest, TheVisitedPagesAreReadAgainEachTimeTheMenuOpens) {
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(1, "Old");
  OpenAppMenu(shell);
  EXPECT_NE(LastOpen(shell, "menu").find("\"label\":\"Old0\""),
            std::string::npos);
  Choose(shell, "app_new_tab");
  host_.visited_json[100] = VisitedJson(1, "New");
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_EQ(open.find("Old0"), std::string::npos);
  EXPECT_NE(open.find("\"label\":\"New0\""), std::string::npos);
}

TEST_F(MenusTest, WithNoVisitedPagesTheHeadingStillStands) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"label\":\"Recently Visited\""), std::string::npos);
  EXPECT_EQ(open.find("app_visited:"), std::string::npos);
}

TEST_F(MenusTest, ChoosingAVisitedRowOpensItInTheCurrentTab) {
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(2);
  OpenAppMenu(shell);
  tabs_.calls.clear();
  Choose(shell, "app_visited:1");
  EXPECT_EQ((std::vector<std::string>{"navigate 100 https://v1.example/"}),
            tabs_.calls);
}

// From a pinned or bookmark tab the page opens in a new foreground tab
// and the bound tab stays.
TEST_F(MenusTest, ChoosingAVisitedRowFromABoundTabOpensANewForegroundTab) {
  tabs_.windows[100] = ThreeTabs();
  tabs_.windows[100].items[0].tag = "bookmark:b1";
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(2);
  OpenAppMenu(shell);
  tabs_.calls.clear();
  Choose(shell, "app_visited:0");
  EXPECT_EQ((std::vector<std::string>{"open 100 https://v0.example/"}),
            tabs_.calls);
}

TEST_F(MenusTest, AVisitedRowThatIsNotInTheMenuOpensNothing) {
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(1);
  OpenAppMenu(shell);
  tabs_.calls.clear();
  Choose(shell, "app_visited:5");
  OpenAppMenu(shell);
  Choose(shell, "app_visited:abc");
  EXPECT_EQ(0, tabs_.CountCalls("navigate"));
  EXPECT_EQ(0, tabs_.CountCalls("open "));
}

TEST_F(MenusTest, TheChangeNotificationReadsTheListAgainForThatBrowser) {
  Start();
  const int before = Reads(host_, 100);
  controller_.OnRecentVisitedPagesChanged(100);
  EXPECT_EQ(before + 1, Reads(host_, 100));
}

TEST_F(MenusTest, AnUnknownAppMenuItemDoesNothing) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_new_tab");  // A chosen row does something...
  ASSERT_FALSE(commands_.calls.empty());
  OpenAppMenu(shell);
  const size_t before = commands_.calls.size();
  Choose(shell, "app_nope");  // ...an unknown one does not.
  EXPECT_EQ(before, commands_.calls.size());
}

TEST_F(MenusTest, DeleteSpaceIsGreyWithOneSpaceLeft) {
  source_.spaces = {StyledSpace("default-space")};
  const ShellId shell = Start();
  RightClickArea(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(OverlayMenuRow(open, "delete_space").find("\"enabled\":false"),
            std::string::npos);
  Choose(shell, "delete_space");
  EXPECT_TRUE(LastOpen(shell, "dialog").empty());
}

TEST_F(MenusTest, NewTabAndReopenGoThroughTheKeysPath) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "new_tab");
  ASSERT_FALSE(commands_.calls.empty());
  EXPECT_EQ(commands_.calls.back(), "new_tab 100 ''");
  RightClickArea(shell);
  Choose(shell, "reopen_closed_tab");
  ASSERT_FALSE(commands_.calls.empty());
  EXPECT_EQ(commands_.calls.back(), "exec 100 34028");
}

TEST_F(MenusTest, NewSpaceOpensTheCreateFormInThatWindow) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "new_space");
  EXPECT_EQ(PostsWith(shell, "open_create_form"), 1u);
}

// --- Rename ------------------------------------------------------------------

TEST_F(MenusTest, RenameAsksWithTheNamePrefilledAndAppliesTheTrimmedName) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "rename_space");
  const std::string open = LastOpen(shell, "dialog");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"title\":\"Rename Space\""), std::string::npos);
  EXPECT_NE(open.find("\"body\":\"Enter a new name for this Space.\""),
            std::string::npos);
  EXPECT_NE(open.find("\"value\":\"Name default-space\""), std::string::npos);
  EXPECT_NE(open.find("\"theme\":\"mint\""), std::string::npos);
  Press(shell, "rename", "  Work  ");
  ASSERT_EQ(source_.updates.size(), 1u);
  EXPECT_EQ(source_.updates[0], "default-space|Work|<keep>");
  EXPECT_NE(LastPage(shell, "\"name\":\"Work\""), "");
}

TEST_F(MenusTest, RenameToNothingOrToTheSameNameDoesNothing) {
  const ShellId shell = Start();
  for (const char* text :
       {"", "   ", "Name default-space", " Name default-space "}) {
    RightClickArea(shell);
    Choose(shell, "rename_space");
    Press(shell, "rename", text);
  }
  EXPECT_TRUE(source_.updates.empty());
}

TEST_F(MenusTest, CancellingOrEscapingRenameDoesNothing) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "rename_space");
  Press(shell, "cancel", "Other");
  RightClickArea(shell);
  Choose(shell, "rename_space");
  Dismiss(shell, "escape", "dialog");
  EXPECT_TRUE(source_.updates.empty());
}

TEST_F(MenusTest, ARefusedRenameChangesNothingOnAnyPage) {
  const ShellId shell = Start();
  source_.store_refuses = true;
  RightClickArea(shell);
  Choose(shell, "rename_space");
  Press(shell, "rename", "Work");
  EXPECT_EQ(PostsWith(shell, "\"name\":\"Work\""), 0u);
}

// The settings window's rename ends in the same function
// as the strip's dialog, so the same rule holds (trim; empty or unchanged
// does nothing; an id that is not an editable Space does nothing).
TEST_F(MenusTest, TheSettingsRenameAppliesTheTrimmedNameOfThatSpace) {
  const ShellId shell = Start();
  controller_.RenameSpaceForSettings("s2", "  Play  ");
  ASSERT_EQ(source_.updates.size(), 1u);
  EXPECT_EQ(source_.updates[0], "s2|Play|<keep>");
  EXPECT_NE(LastPage(shell, "\"name\":\"Play\""), "");
}

TEST_F(MenusTest,
       TheSettingsRenameToNothingTheSameNameOrAnUnknownIdDoesNothing) {
  Start();
  controller_.RenameSpaceForSettings("s2", "");
  controller_.RenameSpaceForSettings("s2", "   ");
  controller_.RenameSpaceForSettings("s2", " Name s2 ");
  controller_.RenameSpaceForSettings("no-such-space", "Play");
  EXPECT_TRUE(source_.updates.empty());
}

TEST_F(MenusTest, RenamingReachesEveryWindowShowingTheList) {
  const ShellId shell = Start();
  const ShellId other = SecondWindow(300);
  RightClickArea(shell);
  Choose(shell, "rename_space");
  Press(shell, "rename", "Shared");
  EXPECT_NE(LastPage(other, "\"name\":\"Shared\""), "");
}

// --- Change Icon and Edit Theme
// ------------------------------------------------

// The row asks the page for the current Space item's
// box, the picker opens in the overlay under it, and its choice is stored
// for that Space and shown.
TEST_F(MenusTest, ChangeIconOpensThePickerInTheOverlayAndAppliesTheChoice) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "change_icon");
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_icon_picker\""), 1u);
  EXPECT_TRUE(LastOpen(shell, "icon_picker").empty());
  Page(
      shell,
      R"j({"v":1,"type":"icon_picker","space_id":"default-space","x":10,)j"
      R"j("y":40,"width":24,"height":24,"view_width":1000,"view_height":700})j");
  const std::string open = LastOpen(shell, "icon_picker");
  ASSERT_FALSE(open.empty());
  EXPECT_EQ(PostsWith(shell, MakeIconPickerStateMessage(true)), 1u);
  controller_.OnOverlayMessage(
      shell,
      ("{\"v\":1,\"type\":\"choose\",\"id\":" + std::to_string(IdOf(open)) +
       ",\"item\":\"phi:phi-icon-view-grid-add\"}")
          .c_str());
  host_.RunTasks();
  ASSERT_EQ(source_.updates.size(), 1u);
  EXPECT_EQ(source_.updates[0],
            "default-space|<keep>|phi:phi-icon-view-grid-add");
  EXPECT_NE(LastPage(shell, "phi:phi-icon-view-grid-add"), "");
  EXPECT_EQ(PostsWith(shell, MakeIconPickerStateMessage(false)), 1u);
}

// An emoji of the catalog is a Space icon too (Mac IconPickerSelection.swift:
// 19-33, :48-53): stored as "emoji:<id>" and shown; a value that is no id
// of the catalog (lower case) is not stored.
TEST_F(MenusTest, ChangeIconStoresAnEmojiOfTheCatalog) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "change_icon");
  Page(
      shell,
      R"j({"v":1,"type":"icon_picker","space_id":"default-space","x":10,)j"
      R"j("y":40,"width":24,"height":24,"view_width":1000,"view_height":700})j");
  const std::string open = LastOpen(shell, "icon_picker");
  ASSERT_FALSE(open.empty());
  for (const char* item : {"emoji:1f680", "emoji:1F680"}) {
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(IdOf(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
    EXPECT_EQ(source_.updates.empty(), item == std::string("emoji:1f680"));
  }
  ASSERT_EQ(source_.updates.size(), 1u);
  EXPECT_EQ(source_.updates[0], "default-space|<keep>|emoji:1F680");
  EXPECT_NE(LastPage(shell, "emoji:1F680"), "");
}

// The page no longer chooses the icon itself: its old action is unknown.
TEST_F(MenusTest, ThePagesOldIconActionChangesNothing) {
  const ShellId shell = Start();
  Page(shell,
       R"j({"v":1,"type":"space_icon","icon":"phi:phi-icon-view-grid-add"})j");
  EXPECT_TRUE(source_.updates.empty());
}

// Edit Theme is the same handshake with its own pair:
// the row asks, the page answers with the box of the current Space's item,
// the strip opens in the overlay (the shell page draws nothing), and the
// choice is stored for the Space that was current and shown.
TEST_F(MenusTest, EditThemeOpensTheStripInTheOverlayAndAppliesTheChoice) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "edit_theme");
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_theme_picker\""), 1u);
  EXPECT_TRUE(LastOpen(shell, "theme_picker").empty());
  Page(
      shell,
      R"j({"v":1,"type":"theme_picker","space_id":"default-space","x":10,)j"
      R"j("y":40,"width":24,"height":24,"view_width":1000,"view_height":700})j");
  const std::string open = LastOpen(shell, "theme_picker");
  ASSERT_FALSE(open.empty());
  EXPECT_EQ(PostsWith(shell, MakeIconPickerStateMessage(true)), 1u);
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"coral\"}")
                 .c_str());
  host_.RunTasks();
  ASSERT_EQ(source_.themes.size(), 1u);
  EXPECT_EQ(source_.themes[0], "default-space|coral");
  EXPECT_NE(LastPage(shell, "\"theme\":\"coral\""), "");
  EXPECT_EQ(PostsWith(shell, MakeIconPickerStateMessage(false)), 1u);
}

// The page no longer chooses the theme itself: its old action is unknown.
TEST_F(MenusTest, ThePagesOldThemeActionChangesNothing) {
  const ShellId shell = Start();
  Page(shell, R"j({"v":1,"type":"space_theme","theme":"coral"})j");
  EXPECT_TRUE(source_.themes.empty());
}

// A value that is no built-in theme id is dropped by the overlay and the
// strip stays; the store sees nothing.
TEST_F(MenusTest, ATraitorThemeIsRefused) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "edit_theme");
  Page(
      shell,
      R"j({"v":1,"type":"theme_picker","space_id":"default-space","x":10,)j"
      R"j("y":40,"width":24,"height":24,"view_width":1000,"view_height":700})j");
  const std::string open = LastOpen(shell, "theme_picker");
  ASSERT_FALSE(open.empty());
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"nope\"}")
                 .c_str());
  host_.RunTasks();
  EXPECT_TRUE(source_.themes.empty());
}

TEST_F(MenusTest, IconAndThemeActOnTheSpaceOfTheWindowThatAsked) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  RightClickArea(shell);
  Choose(shell, "edit_theme");
  Page(shell,
       R"j({"v":1,"type":"theme_picker","space_id":"s2","x":10,"y":40,)j"
       R"j("width":24,"height":24,"view_width":1000,"view_height":700})j");
  const std::string open = LastOpen(shell, "theme_picker");
  ASSERT_FALSE(open.empty());
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"iris\"}")
                 .c_str());
  host_.RunTasks();
  ASSERT_EQ(source_.themes.size(), 1u);
  EXPECT_EQ(source_.themes[0], "s2|iris");
}

// --- The "..." menu
// ------------------------------------------------------------

TEST_F(MenusTest, TheOverflowMenuListsEverySpaceAndSwitchesToTheChosenOne) {
  const ShellId shell = Start();
  Page(shell, R"j({"v":1,"type":"space_overflow","x":200,"y":60})j");
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"id\":\"space:s3\""), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"new_space\""), std::string::npos);
  Choose(shell, "space:s2");
  EXPECT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_NE(LastPage(shell, "\"current\":\"s2\""), "");
}

TEST_F(MenusTest, EachRowOfTheOverflowMenuNamesItsSpacesProfile) {
  const ShellId shell = Start();
  ProfileInfo first;
  first.id = "Default";
  first.name = "Person 1";
  ProfileInfo work;
  work.id = "Work";
  work.name = "Work";
  controller_.SetProfiles({first, work});
  Page(shell, R"j({"v":1,"type":"space_overflow","x":200,"y":60})j");
  const std::string open = LastOpen(shell, "menu");
  EXPECT_TRUE(OverlayHas(
      open, R"({"id":"space:default-space","label":"Name default-space",)"
            R"("icon":"phi:phi-icon-mail","detail":"Person 1"})"));
  EXPECT_TRUE(OverlayHas(open,
                         R"({"label":"Name s3","icon":"phi:phi-icon-mail",)"
                         R"("detail":"Work"})"));
}

TEST_F(MenusTest, TheOverflowMenusNewSpaceOpensTheForm) {
  const ShellId shell = Start();
  Page(shell, R"j({"v":1,"type":"space_overflow","x":200,"y":60})j");
  Choose(shell, "new_space");
  EXPECT_EQ(PostsWith(shell, "open_create_form"), 1u);
}

// --- The New Space form's Profile row
// -------------------------------------------------

// Mac CreateSpacePanel.swift:252-262: the assignable profiles by display
// name, in the list's order, a divider, "New Profile..." (U+2026).
TEST_F(MenusTest, TheFormsProfileMenuListsTheProfilesThenNewProfile) {
  const ShellId shell = Start();
  ProfileInfo first;
  first.id = "Default";
  first.name = "Your Phi";
  ProfileInfo work;
  work.id = "Profile 1";
  work.name = "Work";
  controller_.SetProfiles({first, work});
  Page(shell, R"j({"v":1,"type":"space_profile_menu","x":180,"y":96})j");
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"x\":180,\"y\":96"), std::string::npos) << open;
  EXPECT_TRUE(
      OverlayHas(open, R"({"id":"profile:Default","label":"Your Phi"})"));
  EXPECT_TRUE(OverlayHas(open, R"({"id":"profile:Profile 1","label":"Work"})"));
  EXPECT_TRUE(OverlayHas(open,
                         "{\"id\":\"new_profile\",\"label\":\"New Profile"
                         "\xE2\x80\xA6\"}"));
  const size_t a = open.find("\"id\":\"profile:Default\"");
  const size_t b = open.find("\"id\":\"profile:Profile 1\"");
  const size_t divider = open.find("\"separator\":true");
  const size_t create = open.find("\"id\":\"new_profile\"");
  ASSERT_NE(a, std::string::npos) << open;
  ASSERT_NE(b, std::string::npos) << open;
  ASSERT_NE(divider, std::string::npos) << open;
  ASSERT_NE(create, std::string::npos) << open;
  EXPECT_LT(a, b);
  EXPECT_LT(b, divider);
  EXPECT_LT(divider, create);
  // Mac's menu marks no row (plain Buttons): the pill shows the choice.
  EXPECT_EQ(open.find("\"checked\":true"), std::string::npos) << open;
}

TEST_F(MenusTest, AProfileChosenInTheFormsMenuGoesBackToThatPage) {
  const ShellId shell = Start();
  ProfileInfo work;
  work.id = "Profile 1";
  work.name = "Work";
  controller_.SetProfiles({work});
  Page(shell, R"j({"v":1,"type":"space_profile_menu","x":180,"y":96})j");
  Choose(shell, "profile:Profile 1");
  EXPECT_NE(LastPage(shell, "\"type\":\"space_profile\""), "");
  EXPECT_EQ(Member(LastPage(shell, "\"type\":\"space_profile\""), "profile"),
            R"("Profile 1")");
  EXPECT_EQ(PostsWith(shell, "open_profile_dialog"), 0u);
}

TEST_F(MenusTest, NewProfileInTheFormsMenuOpensThePagesDialog) {
  const ShellId shell = Start();
  Page(shell, R"j({"v":1,"type":"space_profile_menu","x":180,"y":96})j");
  Choose(shell, "new_profile");
  EXPECT_EQ(PostsWith(shell, "open_profile_dialog"), 1u);
  EXPECT_EQ(PostsWith(shell, "\"type\":\"space_profile\""), 0u);
}

// A row whose profile has left the list since the menu opened selects
// nothing (the form never takes a profile the client lacks).
TEST_F(MenusTest, AProfileThatLeftTheListSinceTheMenuOpenedIsNotTaken) {
  const ShellId shell = Start();
  ProfileInfo work;
  work.id = "Profile 1";
  work.name = "Work";
  controller_.SetProfiles({work});
  Page(shell, R"j({"v":1,"type":"space_profile_menu","x":180,"y":96})j");
  controller_.SetProfiles({});
  Choose(shell, "profile:Profile 1");
  EXPECT_EQ(PostsWith(shell, "\"type\":\"space_profile\""), 0u);
}

// --- Deleting a Space
// ----------------------------------------------------------

// With Space-scoped pinned tabs the body names them too (Mac
// SyncedDeletionConfirmation.swift:54-71, the scope read when it opens, :45);
// a change afterwards leaves the open confirmation as it was.
TEST_F(MenusTest, DeletesBodyIsTheStoredScopesAtOpening) {
  const std::string both =
      "Bookmarks and pinned tabs belonging to this Space will also be removed. "
      "This action cannot be undone.";
  const std::string bookmarks =
      "Bookmarks belonging to this Space will also be removed. This action "
      "cannot be undone.";
  const std::pair<PinnedTabScope, std::string> cases[] = {
      {PinnedTabScope::kSpace, both},
      {PinnedTabScope::kApp, bookmarks},
      {PinnedTabScope::kProfile, bookmarks},
  };
  const ShellId shell = Start();
  for (const auto& [scope, body] : cases) {
    source_.pins.scope = scope;
    RightClickArea(shell);
    Choose(shell, "delete_space");
    const std::string open = LastOpen(shell, "dialog");
    EXPECT_NE(open.find(body), std::string::npos) << open;
    controller_.ChangePinScopeForSettings(scope == PinnedTabScope::kSpace
                                              ? PinnedTabScope::kApp
                                              : PinnedTabScope::kSpace,
                                          "");
    host_.RunTasks();
    EXPECT_EQ(LastOpen(shell, "dialog"), open);
    Press(shell, "cancel");
  }
  EXPECT_TRUE(source_.deletions.empty());
}

TEST_F(MenusTest, DeleteAsksWithMacsWordsAndCancelDoesNothing) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "delete_space");
  const std::string open = LastOpen(shell, "dialog");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("Delete \xE2\x80\x9CName default-space\xE2\x80\x9D?"),
            std::string::npos);
  EXPECT_NE(open.find("Bookmarks belonging to this Space will also be removed. "
                      "This action cannot be undone."),
            std::string::npos);
  EXPECT_TRUE(OverlayHas(open,
                         R"({"id":"delete","label":"Delete","default":true,)"
                         R"("destructive":true})"));
  Press(shell, "cancel");
  EXPECT_TRUE(source_.deletions.empty());
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Dismiss(shell, "escape", "dialog");
  EXPECT_TRUE(source_.deletions.empty());
  EXPECT_TRUE(host_.forced_closes.empty());
}

TEST_F(MenusTest,
       DeletingTheCurrentSpaceRetreatsToThePreviousOneThenClosesItsBrowser) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);  // Previous: default-space; now s2.
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Press(shell, "delete");
  EXPECT_EQ(host_.presented_instance(shell), 100);  // Back to default-space.
  ASSERT_EQ(host_.forced_closes.size(), 1u);
  EXPECT_EQ(host_.forced_closes[0], 200);
  ASSERT_EQ(source_.deletions.size(), 1u);
  EXPECT_EQ(source_.deletions[0], "s2|");  // Not the default: no hand-off.
}

TEST_F(MenusTest, TheDeletedSpaceIsGoneFromTheListEveryWindowGets) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Press(shell, "delete");
  const std::string state = LastPage(shell, "\"items\"");
  ASSERT_FALSE(state.empty());
  EXPECT_EQ(state.find("\"id\":\"s2\""), std::string::npos);
  EXPECT_NE(state.find("\"id\":\"s3\""), std::string::npos);
}

TEST_F(MenusTest, ABeforeunloadPageDoesNotHoldItBack) {
  // The close is the framework's forced one, never the asking close of the
  // user: no RequestCloseShell, and the Browser is not asked politely.
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Press(shell, "delete");
  EXPECT_EQ(host_.forced_closes.size(), 1u);
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(MenusTest, WithoutAPreviousSpaceAWindowGoesToTheDefaultSpace) {
  const ShellId a = Start();
  Visit(a, "s2", 200);
  // A second window opened while a is used shows s2 and has no previous
  // Space.
  const ShellId b = SecondWindow(300);
  ASSERT_NE(LastPage(b, "\"current\":\"s2\""), "");
  const size_t requests = instances_.requested_profiles.size();
  RightClickArea(a);
  Choose(a, "delete_space");
  Press(a, "delete");
  EXPECT_NE(LastPage(a, "\"current\":\"default-space\""), "");
  // b has no default-space Browser of its own: it asks for one.
  EXPECT_NE(LastPage(b, "\"current\":\"default-space\""), "");
  EXPECT_EQ(instances_.requested_profiles.size(), requests + 1);
}

TEST_F(MenusTest, DeletingTheDefaultSpaceHandsTheRoleToTheFirstRemainingOne) {
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Press(shell, "delete");
  ASSERT_EQ(source_.deletions.size(), 1u);
  EXPECT_EQ(source_.deletions[0], "default-space|s2");
  EXPECT_EQ(source_.default_space, "s2");
}

TEST_F(MenusTest, TheRecordedStartupSpaceIsNotTheDeletedOneAfterwards) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Press(shell, "delete");
  EXPECT_NE(source_.last_active, "s2");
}

TEST_F(MenusTest, ASpaceShownInTwoWindowsIsLeftByBothAndClosedInBoth) {
  const ShellId a = Start();
  Visit(a, "s2", 200);
  const ShellId b = SecondWindow(300);  // Shows s2 too, with Browser 300.
  ASSERT_NE(LastPage(b, "\"current\":\"s2\""), "");
  RightClickArea(a);
  Choose(a, "delete_space");
  Press(a, "delete");
  ASSERT_EQ(host_.forced_closes.size(), 2u);
  EXPECT_EQ(host_.forced_closes[0] + host_.forced_closes[1], 500);
  EXPECT_NE(LastPage(a, "\"current\":\"default-space\""), "");
  EXPECT_NE(LastPage(b, "\"current\":\"default-space\""), "");
  ASSERT_EQ(source_.deletions.size(), 1u);
}

TEST_F(MenusTest,
       ADeletionThatTheStoreRefusesKeepsTheSpaceButLeavesItsWindows) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  source_.store_refuses = true;
  RightClickArea(shell);
  Choose(shell, "delete_space");
  Press(shell, "delete");
  ASSERT_EQ(source_.deletions.size(), 1u);
  EXPECT_EQ(source_.spaces.size(), 3u);
  EXPECT_EQ(host_.presented_instance(shell), 100);
  // The list the pages have still has it.
  const std::string state = LastPage(shell, "\"items\"");
  EXPECT_TRUE(state.empty() ||
              state.find("\"id\":\"s2\"") != std::string::npos);
}

// The settings window's delete ends in the same function
// as the strip's Delete, so a window showing the Space goes back and its
// Browser is closed the same way; the client decides whether the id may go.
TEST_F(MenusTest, TheSettingsDeleteDoesWhatTheStripsDeleteDoes) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);  // Previous: default-space; now s2.
  controller_.DeleteSpaceForSettings("s2");
  EXPECT_EQ(host_.presented_instance(shell), 100);  // Back to default-space.
  ASSERT_EQ(host_.forced_closes.size(), 1u);
  EXPECT_EQ(host_.forced_closes[0], 200);
  ASSERT_EQ(source_.deletions.size(), 1u);
  EXPECT_EQ(source_.deletions[0], "s2|");
  const std::string state = LastPage(shell, "\"items\"");
  ASSERT_FALSE(state.empty());
  EXPECT_EQ(state.find("\"id\":\"s2\""), std::string::npos);
}

// The data core asks, inside the store's DeleteSpace, whether a window still
// holds the Space (hide_space). The controller has moved every Phi window
// off it and asked its Browsers to close; those close from a later task
// (phi_linux_shell_api.h rule 35), so at that moment the Browser is still
// known but must not count: the Space is not held and is deleted.
TEST_F(MenusTest, ASpaceWhoseBrowserIsClosingIsNotHeldWhenItsRowsGo) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  ASSERT_NE(source_.observer, nullptr);
  std::vector<SpaceHold> holds;
  source_.on_delete = [&](const std::string& space_id) {
    holds.push_back(source_.observer->Holds(space_id));
  };
  controller_.DeleteSpaceForSettings("s2");
  ASSERT_EQ(host_.forced_closes.size(), 1u);  // Asked, not closed yet.
  EXPECT_EQ(holds, (std::vector<SpaceHold>{SpaceHold::kNone}));
  ASSERT_EQ(source_.deletions.size(), 1u);
}

// A Space a Phi window shows is held (the store must answer NOT_HIDDEN:
// the controller could not take the window off it); the others are not.
TEST_F(MenusTest, ASpaceAPhiWindowShowsIsHeld) {
  const ShellId shell = Start();
  Visit(shell, "s2", 200);
  ASSERT_NE(source_.observer, nullptr);
  EXPECT_EQ(source_.observer->Holds("s2"), SpaceHold::kHeld);
  EXPECT_EQ(source_.observer->Holds("s3"), SpaceHold::kNone);
  // Its Browser stays, hidden, after the window went back; no window
  // shows it.
  Page(shell, R"({"v":1,"type":"space_select","space_id":"default-space"})");
  EXPECT_EQ(source_.observer->Holds("default-space"), SpaceHold::kHeld);
  EXPECT_EQ(source_.observer->Holds("s2"), SpaceHold::kNone);
}

TEST_F(MenusTest, TheSettingsDeleteRefusesAnUnknownIncognitoOrAgentId) {
  Start();
  controller_.DeleteSpaceForSettings("no-such-space");
  controller_.DeleteSpaceForSettings("");
  controller_.DeleteSpaceForSettings("space.incognito.1");
  controller_.DeleteSpaceForSettings("agentspace-1");
  EXPECT_TRUE(source_.deletions.empty());
  EXPECT_TRUE(host_.forced_closes.empty());
}

TEST_F(MenusTest, TheSettingsDeleteRefusesTheLastStoredSpace) {
  source_.spaces = {StyledSpace("default-space")};
  Start();
  controller_.DeleteSpaceForSettings("default-space");
  EXPECT_TRUE(source_.deletions.empty());
  EXPECT_TRUE(host_.forced_closes.empty());
}

TEST_F(MenusTest, TheLastSpaceCannotBeDeletedEvenByAForgedChoice) {
  source_.spaces = {StyledSpace("default-space")};
  const ShellId shell = Start();
  RightClickArea(shell);
  Choose(shell, "delete_space");
  EXPECT_TRUE(source_.deletions.empty());
  EXPECT_TRUE(host_.forced_closes.empty());
}

// --- The "..." menu's Extensions submenu ------------------------------------

constexpr char kAlphaId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kBetaId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

// ListExtensionsJson with one row (the framework header's format).
std::string OneExtension(const char* id, const char* name) {
  return std::string("[{\"id\":\"") + id + "\",\"name\":\"" + name +
         "\",\"pinned\":false,\"visible\":true,\"enabled\":true}]";
}

// The rows come from the list the client keeps for the presented instance;
// opening the menu does not ask the framework again.
TEST_F(MenusTest, TheAppMenuListsThePresentedInstancesExtensions) {
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  const ShellId shell = Start();
  tabs_.calls.clear();
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find(std::string("\"id\":\"app_extension:") + kAlphaId +
                      "\",\"label\":\"Alpha\""),
            std::string::npos)
      << open;
  EXPECT_EQ(0, tabs_.CountCalls("extensions"));
}

TEST_F(MenusTest, AnotherProfilesSpaceListsThatProfilesExtensions) {
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  tabs_.extensions_json[300] = OneExtension(kBetaId, "Beta");
  const ShellId shell = Start();
  Visit(shell, "s3", 300, "Work");
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"label\":\"Beta\""), std::string::npos) << open;
  EXPECT_EQ(open.find("\"label\":\"Alpha\""), std::string::npos) << open;
}

// The list can change while the menu is closed: the next menu has it.
TEST_F(MenusTest, TheNextAppMenuHasTheListAsItIsThen) {
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_new_tab");
  tabs_.extensions_json[100] = OneExtension(kBetaId, "Beta");
  controller_.OnExtensionsChanged(100);
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"label\":\"Beta\""), std::string::npos);
  EXPECT_EQ(open.find("\"label\":\"Alpha\""), std::string::npos);
}

// The sidebar footer's profile button opens its
// menu 5 above the button's box; a chosen row runs on the presented Browser.
TEST_F(MenusTest, TheProfileButtonOpensItsMenuAndItsRowsRun) {
  const ShellId shell = Start();
  const std::string click =
      "{\"v\":1,\"type\":\"profile_menu\",\"x\":8,\"y\":660,"
      "\"width\":24,\"height\":24}";
  Page(shell, click);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"x\":8,\"y\":655"), std::string::npos) << open;
  EXPECT_NE(open.find("\"label\":\"Download List\""), std::string::npos)
      << open;
  commands_.calls.clear();
  Choose(shell, "app_download_list");
  EXPECT_NE(std::find(commands_.calls.begin(), commands_.calls.end(),
                      "new_tab 100 'chrome://downloads'"),
            commands_.calls.end())
      << testing::PrintToString(commands_.calls);

  Page(shell, click);
  tabs_.calls.clear();
  commands_.calls.clear();
  Choose(shell, "app_new_tab");
  EXPECT_NE(std::find(commands_.calls.begin(), commands_.calls.end(),
                      "new_tab 100 ''"),
            commands_.calls.end())
      << testing::PrintToString(commands_.calls);
}

// Needs sign-in, which a build without it (PHI_OSS_BUILD) does not have; there
// the profile menu has no Sign in row (app_menu_ui_unittest.cc).
#if !defined(PHI_OSS_BUILD)
// The profile menu's "Sign in" asks the
// access side for the login page, through the hook the delegate sets.
TEST_F(MenusTest, SignInFromTheProfileMenuAsksForTheLoginPage) {
  int asked = 0;
  controller_.SetSignInRequester([&asked] { ++asked; });
  const ShellId shell = Start();
  Page(shell,
       "{\"v\":1,\"type\":\"profile_menu\",\"x\":8,\"y\":660,"
       "\"width\":24,\"height\":24}");
  Choose(shell, "app_sign_in");
  EXPECT_EQ(1, asked);
}
#endif  // !defined(PHI_OSS_BUILD)

// Windows phi_app_menu.cc:1257-1260: chrome://extensions in a new tab of the
// active Browser.
TEST_F(MenusTest, ManageExtensionsOpensTheExtensionsPageInANewTab) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  tabs_.calls.clear();
  Choose(shell, "app_manage_extensions");
  EXPECT_EQ((std::vector<std::string>{"open 100 chrome://extensions"}),
            tabs_.calls);
}

TEST_F(MenusTest, ManageExtensionsFromAnotherSpaceOpensInThatSpacesBrowser) {
  const ShellId shell = Start();
  Visit(shell, "s3", 300, "Work");
  OpenAppMenu(shell);
  tabs_.calls.clear();
  Choose(shell, "app_manage_extensions");
  EXPECT_EQ((std::vector<std::string>{"open 300 chrome://extensions"}),
            tabs_.calls);
}

// A Space whose Browser has not come: no Browser, so Manage Extensions is grey
// (Windows :763-766) and there are no rows.
TEST_F(MenusTest, WithoutABrowserManageExtensionsIsGreyAndNothingIsListed) {
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  const ShellId shell = Start();
  Page(shell, "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"s3\"}");
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_TRUE(OverlayHas(
      open, R"({"id":"app_manage_extensions","label":"Manage Extensions",)"
            R"("enabled":false})"))
      << open;
  EXPECT_EQ(open.find("app_extension:"), std::string::npos);
}

// Windows phi_shell_window.cc:2603-2620: an extension's
// row runs its action, anchored at the "..." button; nothing else happens.
TEST_F(MenusTest, AnExtensionsRowRunsItsAction) {
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  const ShellId shell = Start();
  OpenAppMenu(shell);
  tabs_.calls.clear();
  const size_t commands = commands_.calls.size();
  Choose(shell, (std::string("app_extension:") + kAlphaId).c_str());
  EXPECT_TRUE(tabs_.calls.empty());
  EXPECT_EQ(commands, commands_.calls.size());
  EXPECT_EQ(std::vector<std::string>{std::to_string(shell) +
                                     ":100:" + kAlphaId + ":250,32,24x24"},
            host_.extension_triggers);
}

// --- The app menu's Spaces submenu ------------------------------------------

std::vector<ProfileInfo> TwoProfiles() {
  ProfileInfo first;
  first.id = "Default";
  first.name = "Person 1";
  ProfileInfo work;
  work.id = "Profile 1";
  work.name = "Work";
  return {first, work};
}

TEST_F(MenusTest, TheAppMenuListsThisWindowsSpacesWithItsOwnTicked) {
  const ShellId first = Start();
  Visit(first, "s2", 101);
  const ShellId second = SecondWindow(200);
  controller_.OnOverlayReady(second);
  Page(second, R"j({"v":1,"type":"space_select","space_id":"default-space"})j");
  OpenAppMenu(first);
  const std::string one = LastOpen(first, "menu");
  OpenAppMenu(second);
  const std::string two = LastOpen(second, "menu");
  const auto ticked = [](const std::string& menu, const std::string& id) {
    return OverlayMenuRow(menu, "space:" + id).find("\"checked\":true") !=
           std::string::npos;
  };
  EXPECT_TRUE(ticked(one, "s2")) << one;
  EXPECT_FALSE(ticked(one, "default-space")) << one;
  EXPECT_TRUE(ticked(two, "default-space")) << two;
  EXPECT_FALSE(ticked(two, "s2")) << two;
}

TEST_F(MenusTest, TheSpacesSubmenuIsReadAgainEachTimeTheMenuOpens) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  EXPECT_NE(LastOpen(shell, "menu").find("No Profiles to Delete"),
            std::string::npos);
  controller_.SetProfiles(TwoProfiles());
  RightClickArea(shell);
  Choose(shell, "rename_space");
  Press(shell, "rename", "Home");
  OpenAppMenu(shell);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_NE(open.find("\"label\":\"Home\""), std::string::npos) << open;
  EXPECT_NE(open.find("\"id\":\"app_delete_profile:Profile 1\""),
            std::string::npos)
      << open;
}

TEST_F(MenusTest, TheSpacesRowsRunWhatTheSidebarMenuRuns) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "new_space");
  EXPECT_EQ(PostsWith(shell, "open_create_form"), 1u);
  OpenAppMenu(shell);
  Choose(shell, "change_icon");
  EXPECT_EQ(PostsWith(shell, "open_icon_picker"), 1u);
  OpenAppMenu(shell);
  Choose(shell, "edit_theme");
  EXPECT_EQ(PostsWith(shell, "\"type\":\"open_theme_picker\""), 1u);
  OpenAppMenu(shell);
  Choose(shell, "rename_space");
  Press(shell, "rename", "Home");
  ASSERT_EQ(source_.updates.size(), 1u);
  EXPECT_EQ(source_.updates[0], "default-space|Home|<keep>");
  OpenAppMenu(shell);
  Choose(shell, "delete_space");
  EXPECT_NE(LastOpen(shell, "dialog").find("Delete \xE2\x80\x9CHome"),
            std::string::npos);
}

TEST_F(MenusTest, NextPreviousAndASpaceRowSwitchAsTheKeysAndTheStripDo) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "app_next_space");
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  EXPECT_NE(LastPage(shell, "\"current\":\"s2\""), "");
  OpenAppMenu(shell);
  Choose(shell, "app_previous_space");
  EXPECT_NE(LastPage(shell, "\"current\":\"default-space\""), "");
  OpenAppMenu(shell);
  Choose(shell, "space:s3");
  EXPECT_NE(LastPage(shell, "\"current\":\"s3\""), "");
}

// Mac AppController+Menu.swift:1144-1147: the name is asked and the profile
// made; nothing else. The page's own dialog (the New Space form's).
TEST_F(MenusTest, NewProfileOpensThePagesNameDialog) {
  const ShellId shell = Start();
  OpenAppMenu(shell);
  Choose(shell, "new_profile");
  EXPECT_EQ(PostsWith(shell, "open_profile_dialog"), 1u);
  EXPECT_EQ(PostsWith(shell, "open_create_form"), 0u);
  EXPECT_TRUE(instances_.requested_profiles.empty());
}

// A chosen row of the "..." menu, and the sidebar's Space rows,
// come back to the controller as a MenuCommand (client/menu_command.h) that
// RunMenuCommand runs. One row per command kind: it reaches the operation
// it reached before the command (f479cda:client/linux_shell_menus.cc:
// 245-345, :605-652).
struct CommandKindRow {
  const char* kind;
  // The menu the row is chosen in: the "..." menu, or the sidebar's menu of
  // the empty area in Space s2 (the Change Profile rows are only there).
  bool area;
  std::string item;
  // What shows the operation ran: a page message, a dialog, a tab backend
  // call, a Chromium command, a Browser asked for, an extension run.
  enum class Seen {
    kPage,
    kDialog,
    kTabCall,
    kCommand,
    kBrowserAsked,
    kExtension
  };
  Seen seen;
  std::string needle;
};

class MenuCommandKindsTest
    : public MenusTest,
      public testing::WithParamInterface<CommandKindRow> {};

TEST_P(MenuCommandKindsTest, EachKindReachesTheOperationItReachedBefore) {
  const CommandKindRow& row = GetParam();
  tabs_.search_json[100] = ClosedJson(1, 100);
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(1);
  controller_.SetProfiles(TwoProfiles());
  if (row.area) {
    Visit(shell, "s2", 101);
    RightClickArea(shell);
  } else {
    OpenAppMenu(shell);
  }
  ASSERT_NE(LastOpen(shell, "menu").find("\"id\":\"" + row.item + "\""),
            std::string::npos)
      << row.item;
  const size_t asked = instances_.requested_profiles.size();
  tabs_.calls.clear();
  commands_.calls.clear();
  Choose(shell, row.item.c_str());
  using Seen = CommandKindRow::Seen;
  switch (row.seen) {
    case Seen::kPage:
      EXPECT_EQ(PostsWith(shell, row.needle), 1u) << row.kind;
      break;
    case Seen::kDialog:
      EXPECT_NE(LastOpen(shell, "dialog").find(row.needle), std::string::npos)
          << row.kind;
      break;
    case Seen::kTabCall:
      EXPECT_EQ(tabs_.calls, std::vector<std::string>{row.needle}) << row.kind;
      break;
    case Seen::kCommand:
      EXPECT_EQ(commands_.calls, std::vector<std::string>{row.needle})
          << row.kind;
      break;
    case Seen::kBrowserAsked:
      EXPECT_EQ(instances_.requested_profiles.size(), asked + 1) << row.kind;
      break;
    case Seen::kExtension:
      ASSERT_EQ(host_.extension_triggers.size(), 1u) << row.kind;
      EXPECT_NE(host_.extension_triggers[0].find(row.needle), std::string::npos)
          << row.kind;
      break;
  }
}

// The press on "..." no longer takes the
// keyboard from the web page, so a row whose effect is UI in the SHELL PAGE
// (the create-Space form, the theme picker, the New Profile box)
// gives the shell page the keyboard itself when it runs; rows that open
// overlay dialogs or act on the web page leave it where it is (as
// bookmarks_ui.cc and address_panel_ui.cc do for their own UI). The icon
// picker is an overlay item: it takes the keyboard
// itself (shell rules 30, 31).
TEST_P(MenuCommandKindsTest, OnlyRowsOfShellPageUiGiveItTheKeyboard) {
  const CommandKindRow& row = GetParam();
  tabs_.search_json[100] = ClosedJson(1, 100);
  tabs_.extensions_json[100] = OneExtension(kAlphaId, "Alpha");
  const ShellId shell = Start();
  host_.visited_json[100] = VisitedJson(1);
  controller_.SetProfiles(TwoProfiles());
  if (row.area) {
    Visit(shell, "s2", 101);
    RightClickArea(shell);
  } else {
    OpenAppMenu(shell);
  }
  host_.focus_log.clear();
  // Not Choose(): it runs the posted tasks at once.
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  controller_.OnOverlayMessage(
      shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
              std::to_string(IdOf(open)) + ",\"item\":\"" + row.item + "\"}")
                 .c_str());
  // After the menu has gone (it gives the keyboard back to the web page
  // when it hides): from a later task, not inside the row's callback.
  EXPECT_EQ(
      std::count(host_.focus_log.begin(), host_.focus_log.end(), "shell-page"),
      0)
      << row.kind;
  host_.RunTasks();
  const std::string kind = row.kind;
  const bool shell_page_ui = kind == "kNewSpace" || kind == "kNewProfile";
  EXPECT_EQ(
      std::count(host_.focus_log.begin(), host_.focus_log.end(), "shell-page"),
      shell_page_ui ? 1 : 0)
      << kind;
}

using Seen = CommandKindRow::Seen;
INSTANTIATE_TEST_SUITE_P(
    AllKinds,
    MenuCommandKindsTest,
    testing::Values(
        CommandKindRow{"kNewSpace", false, "new_space", Seen::kPage,
                       "open_create_form"},
        CommandKindRow{"kSelectSpace", false, "space:s2", Seen::kBrowserAsked,
                       ""},
        CommandKindRow{"kRenameSpace", false, "rename_space", Seen::kDialog,
                       "\"id\":\"rename\""},
        CommandKindRow{"kChangeIcon", false, "change_icon", Seen::kPage,
                       "open_icon_picker"},
        CommandKindRow{"kEditTheme", false, "edit_theme", Seen::kPage,
                       "open_theme_picker"},
        CommandKindRow{"kDeleteSpace", false, "delete_space", Seen::kDialog,
                       "\"id\":\"delete\""},
        CommandKindRow{"kChangeProfile", true, "change_profile:Profile 1",
                       Seen::kDialog, "\"id\":\"change\""},
        CommandKindRow{"kNewProfile", false, "new_profile", Seen::kPage,
                       "open_profile_dialog"},
        CommandKindRow{"kDeleteProfile", false, "app_delete_profile:Profile 1",
                       Seen::kDialog, "\"id\":\"delete\""},
        CommandKindRow{"kReopenClosedTab", false, "app_closed:100",
                       Seen::kTabCall, "openclosed 100 100"},
        CommandKindRow{"kOpenVisited", false, "app_visited:0", Seen::kTabCall,
                       "navigate 100 https://v0.example/"},
        CommandKindRow{"kOpenInNewTab", false, "app_manage_extensions",
                       Seen::kTabCall, "open 100 chrome://extensions"},
        CommandKindRow{"kChromium", false, "app_print", Seen::kCommand,
                       "exec 100 35003"},
        CommandKindRow{"kRunExtension", false,
                       std::string("app_extension:") + kAlphaId,
                       Seen::kExtension, kAlphaId},
        CommandKindRow{"kKey", false, "app_new_tab", Seen::kCommand,
                       "new_tab 100 ''"}),
    [](const testing::TestParamInfo<CommandKindRow>& info) {
      return std::string(info.param.kind).substr(1);
    });

// The kinds the sidebar's context menus added
// (ContextMenusUi). The tab menu's Pin and bookmark rows and the area menu's
// New Folder have their own tests (linux_shell_controller_pinned_unittest.cc
// PinInTheTabMenuMakesARecordAndMarksTheTab, linux_shell_controller_
// bookmarks_unittest.cc for add_bookmark, folder_new and new_folder).
struct ContextKindRow {
  const char* kind;
  enum class Menu { kTab, kArea, kProfile };
  Menu menu;
  std::string item;
  enum class Seen { kPage, kTabCall, kCommand, kBrowserAsked };
  Seen seen;
  std::string needle;
};

class ContextMenuCommandKindsTest
    : public MenusTest,
      public testing::WithParamInterface<ContextKindRow> {};

TEST_P(ContextMenuCommandKindsTest,
       EachKindReachesTheOperationItReachedBefore) {
  const ContextKindRow& row = GetParam();
  const ShellId shell = Start();
  controller_.SetProfiles(TwoProfiles());
  switch (row.menu) {
    case ContextKindRow::Menu::kTab:
      RightClickTab(shell, 2);
      break;
    case ContextKindRow::Menu::kArea:
      RightClickArea(shell);
      break;
    case ContextKindRow::Menu::kProfile:
      Page(shell, R"j({"v":1,"type":"space_profile_menu","x":180,"y":96})j");
      break;
  }
  ASSERT_NE(LastOpen(shell, "menu").find("\"id\":\"" + row.item + "\""),
            std::string::npos)
      << row.item;
  const size_t asked = instances_.requested_profiles.size();
  const size_t posts = PostsWith(shell, row.needle);
  tabs_.calls.clear();
  commands_.calls.clear();
  Choose(shell, row.item.c_str());
  using Seen = ContextKindRow::Seen;
  switch (row.seen) {
    case Seen::kPage:
      EXPECT_EQ(PostsWith(shell, row.needle), posts + 1) << row.kind;
      break;
    case Seen::kTabCall:
      EXPECT_EQ(tabs_.CountCalls(row.needle), 1) << row.kind;
      break;
    case Seen::kCommand:
      EXPECT_EQ(commands_.calls, std::vector<std::string>{row.needle})
          << row.kind;
      break;
    case Seen::kBrowserAsked:
      EXPECT_EQ(instances_.requested_profiles.size(), asked + 1) << row.kind;
      break;
  }
}

using ContextMenu = ContextKindRow::Menu;
using ContextSeen = ContextKindRow::Seen;
INSTANTIATE_TEST_SUITE_P(
    NewKinds,
    ContextMenuCommandKindsTest,
    testing::Values(
        ContextKindRow{"kChooseProfile", ContextMenu::kProfile,
                       "profile:Profile 1", ContextSeen::kPage,
                       MakeSpaceProfileMessage("Profile 1")},
        ContextKindRow{"kDuplicateTab", ContextMenu::kTab, "duplicate",
                       ContextSeen::kTabCall, "open 100 https://two/"},
        ContextKindRow{"kNewTabGroup", ContextMenu::kTab, "new_tab_group",
                       ContextSeen::kTabCall, "group 100 2"},
        ContextKindRow{"kCloseTabs", ContextMenu::kTab, "close_others",
                       ContextSeen::kTabCall, "close 100 3"},
        ContextKindRow{"kMoveTabToSpace", ContextMenu::kTab, "move:s2",
                       ContextSeen::kBrowserAsked, ""},
        ContextKindRow{"kNewTabInWindow", ContextMenu::kArea, "new_tab",
                       ContextSeen::kCommand, "new_tab 100 ''"},
        ContextKindRow{"kReopenClosedTabInWindow", ContextMenu::kArea,
                       "reopen_closed_tab", ContextSeen::kCommand,
                       "exec 100 34028"}),
    [](const testing::TestParamInfo<ContextKindRow>& info) {
      return std::string(info.param.kind).substr(1);
    });

// --- Tab groups: the header's presses and menu -----------------------------
// Mac TabGroupSidebarItem.swift:71-284, SidebarTabListViewController.swift:
// 5635-5648. The group "g1" holds tabs 1 and 2 (or 2 and 3).

TabsSnapshot GroupedThree(bool collapsed = false, bool first_two = true) {
  TabsSnapshot snapshot = ThreeTabs();
  const size_t start = first_two ? 0 : 1;
  snapshot.items[start].group_id = "g1";
  snapshot.items[start + 1].group_id = "g1";
  TabGroup group;
  group.id = "g1";
  group.title = "Work";
  group.color = phi_framework::TabGroupColor::kBlue;
  group.collapsed = collapsed;
  snapshot.groups = {group};
  return snapshot;
}

class GroupsTest : public MenusTest {
 protected:
  ShellId StartGrouped(bool collapsed = false, bool first_two = true) {
    tabs_.windows[100] = GroupedThree(collapsed, first_two);
    return Start();
  }
  void Header(ShellId shell, const char* type, const char* group) {
    Page(shell, std::string("{\"v\":1,\"type\":\"") + type + "\",\"guid\":\"" +
                    group + "\"}");
  }
  void HeaderMenu(ShellId shell, const char* group) {
    Page(shell, std::string("{\"v\":1,\"type\":\"group_menu\",\"guid\":\"") +
                    group + "\",\"x\":30,\"y\":40}");
  }
  void Collapse(ShellId shell, const char* group, bool collapsed) {
    Page(shell,
         std::string("{\"v\":1,\"type\":\"group_collapse\",\"guid\":\"") +
             group + "\",\"collapsed\":" + (collapsed ? "true" : "false") +
             "}");
  }
  // The calls but the snapshot reads.
  std::vector<std::string> Calls() const {
    std::vector<std::string> calls;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("snapshot", 0) != 0) {
        calls.push_back(call);
      }
    }
    return calls;
  }
  void Gone(ShellId shell) {
    TabsSnapshot now = ThreeTabs();
    tabs_.windows[100] = now;
    ViewOf view(100, now);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kTabs);
    host_.RunTasks();
    (void)shell;
  }
};

TEST_F(GroupsTest, ARightClickOnTheHeaderOpensTheGroupMenuAtThePoint) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  const std::string open = LastOpen(shell, "menu");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"x\":30"), std::string::npos);
  EXPECT_NE(open.find("\"id\":\"group_rename\""), std::string::npos);
  EXPECT_NE(open.find("\"label\":\"Collapse Group\""), std::string::npos);
  EXPECT_NE(open.find("\"swatch\":\"blue\""), std::string::npos);
}

TEST_F(GroupsTest, AHeaderOfAGroupThatIsNotListedOpensNothing) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "nope");
  EXPECT_TRUE(LastOpen(shell, "menu").empty());
}

TEST_F(GroupsTest, ACollapsedGroupsMenuSaysExpand) {
  const ShellId shell = StartGrouped(true);
  HeaderMenu(shell, "g1");
  EXPECT_NE(LastOpen(shell, "menu").find("\"label\":\"Expand Group\""),
            std::string::npos);
}

TEST_F(GroupsTest, TheRowsCallTheInterfaceWithTheGroupsId) {
  struct Row {
    const char* item;
    const char* call;
  };
  const Row rows[] = {
      {"group_color:red", "group_color 100 g1 red"},
      {"group_collapse", "group_collapse 100 g1 1"},
      {"group_ungroup", "group_ungroup 100 g1"},
      {"group_close", "group_close 100 g1"},
  };
  const ShellId shell = StartGrouped();
  for (const Row& row : rows) {
    tabs_.calls.clear();
    HeaderMenu(shell, "g1");
    Choose(shell, row.item);
    EXPECT_EQ(Calls(), std::vector<std::string>{row.call}) << row.item;
  }
}

// Mac TabGroupSidebarItem.closeTabsInDirection (:170-176): every member is
// the anchor. Tabs 2 and 3 are in "g1", tab 1 is before it.
TEST_F(GroupsTest, TheDirectionRowsCloseTheTabsOutsideTheGroup) {
  const ShellId shell = StartGrouped(/*collapsed=*/true, /*first_two=*/false);
  HeaderMenu(shell, "g1");
  EXPECT_NE(
      LastOpen(shell, "menu").find("\"label\":\"Close Tabs Above Group\""),
      std::string::npos);
  Choose(shell, "group_close_below");
  EXPECT_EQ(tabs_.CountCalls("close"), 0);
  HeaderMenu(shell, "g1");
  Choose(shell, "group_close_above");
  EXPECT_EQ(tabs_.CountCalls("close 100 1"), 1);
  EXPECT_EQ(tabs_.CountCalls("close"), 1);
}

// --- Tab groups: the tab's menu ----------------------------------------------
// Mac Tab+Sidebar.swift:824-900 and :1050-1110. Tabs 1 and 2 are in "g1",
// tab 3 is in no group (`first_two`).

TEST_F(GroupsTest, AddToGroupAddsTheTabToTheChosenGroup) {
  const ShellId shell = StartGrouped();
  RightClickTab(shell, 3);
  EXPECT_NE(LastOpen(shell, "menu").find("\"id\":\"group_pick:g1\""),
            std::string::npos);
  tabs_.calls.clear();
  Choose(shell, "group_pick:g1");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_add 100 g1 3"});
}

TEST_F(GroupsTest, MoveToNewGroupAndRemoveFromGroupCallTheInterface) {
  const ShellId shell = StartGrouped();
  RightClickTab(shell, 1);
  const std::string open = LastOpen(shell, "menu");
  EXPECT_EQ(open.find("\"id\":\"move_to_group\""), std::string::npos);
  tabs_.calls.clear();
  Choose(shell, "move_to_new_group");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group 100 1"});
  tabs_.calls.clear();
  RightClickTab(shell, 1);
  Choose(shell, "remove_from_group");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_remove 100 1"});
}

TEST_F(GroupsTest, ARefusedGroupCallLeavesTheListAsItWas) {
  const ShellId shell = StartGrouped();
  tabs_.actions_succeed = false;
  RightClickTab(shell, 3);
  tabs_.calls.clear();
  Choose(shell, "group_pick:g1");
  // The call was made and refused; the controller changes no state itself.
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_add 100 g1 3"});
  EXPECT_EQ(tabs_.windows[100].items[2].group_id, "");
}

TEST_F(GroupsTest, AGroupThatWentAwayWhileTheTabMenuWasOpenGetsNoCall) {
  const ShellId shell = StartGrouped();
  RightClickTab(shell, 3);
  Gone(shell);
  tabs_.calls.clear();
  Choose(shell, "group_pick:g1");
  EXPECT_TRUE(Calls().empty());
}

TEST_F(GroupsTest, ExpandOnACollapsedGroupAsksForOpen) {
  const ShellId shell = StartGrouped(true);
  HeaderMenu(shell, "g1");
  tabs_.calls.clear();
  Choose(shell, "group_collapse");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_collapse 100 g1 0"});
}

TEST_F(GroupsTest, AGroupThatWentAwayWhileTheMenuWasOpenGetsNoCall) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  Gone(shell);
  tabs_.calls.clear();
  Choose(shell, "group_ungroup");
  EXPECT_TRUE(Calls().empty());
}

TEST_F(GroupsTest, NewTabInGroupOpensANewTabPageAndJoinsItAsTheLastMember) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  tabs_.calls.clear();
  Choose(shell, "group_new_tab");
  // The tab opens at the end, is put before the tab after the group (tab 3),
  // and joins: the last member.
  EXPECT_EQ(Calls(), (std::vector<std::string>{"open 100 ", "place 100 9000 3",
                                               "group_add 100 g1 9000"}));
}

TEST_F(GroupsTest, NewTabInAGroupAtTheEndOfTheStripNeedsNoPlacing) {
  const ShellId shell = StartGrouped(false, false);
  HeaderMenu(shell, "g1");
  tabs_.calls.clear();
  Choose(shell, "group_new_tab");
  EXPECT_EQ(Calls(),
            (std::vector<std::string>{"open 100 ", "group_add 100 g1 9000"}));
}

TEST_F(GroupsTest, NewTabInGroupDoesNotFollowTheNewTabsAtTopSetting) {
  const ShellId shell = StartGrouped();
  controller_.SetNewTabsAtTop(true);
  HeaderMenu(shell, "g1");
  tabs_.calls.clear();
  Choose(shell, "group_new_tab");
  EXPECT_EQ(Calls().back(), "group_add 100 g1 9000");
  EXPECT_EQ(Calls().front(), "open 100 ");
}

TEST_F(GroupsTest, NewTabInGroupThatCouldNotOpenAddsNothing) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  tabs_.actions_succeed = false;
  tabs_.calls.clear();
  Choose(shell, "group_new_tab");
  EXPECT_EQ(tabs_.CountCalls("group_add"), 0);
}

TEST_F(GroupsTest, RenameOpensTheDialogWithTheTitleAndSavesWhatWasTyped) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  Choose(shell, "group_rename");
  const std::string open = LastOpen(shell, "dialog");
  ASSERT_FALSE(open.empty());
  EXPECT_NE(open.find("\"title\":\"Rename Group\""), std::string::npos);
  EXPECT_NE(open.find("Leave empty to use the auto-generated name."),
            std::string::npos);
  EXPECT_NE(open.find("\"value\":\"Work\""), std::string::npos);
  EXPECT_NE(open.find("\"placeholder\":\"Blue \xC2\xB7 2 tabs\""),
            std::string::npos);
  EXPECT_NE(open.find("\"label\":\"Save\""), std::string::npos);
  EXPECT_NE(open.find("\"label\":\"Cancel\""), std::string::npos);
  tabs_.calls.clear();
  Press(shell, "save", "  New name ");
  // Mac sends the field's text as it is.
  EXPECT_EQ(Calls(),
            std::vector<std::string>{"group_rename 100 g1   New name "});
}

TEST_F(GroupsTest, RenameWithAnEmptyFieldSendsTheEmptyText) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  Choose(shell, "group_rename");
  tabs_.calls.clear();
  Press(shell, "save", "");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_rename 100 g1 "});
}

TEST_F(GroupsTest, CancelAndAGroupThatWentAwaySendNothing) {
  const ShellId shell = StartGrouped();
  HeaderMenu(shell, "g1");
  Choose(shell, "group_rename");
  tabs_.calls.clear();
  Press(shell, "cancel");
  EXPECT_TRUE(Calls().empty());
  HeaderMenu(shell, "g1");
  Choose(shell, "group_rename");
  Gone(shell);
  tabs_.calls.clear();
  Press(shell, "save", "x");
  EXPECT_TRUE(Calls().empty());
}

TEST_F(GroupsTest, TheChevronAndTheTitleAskForTheOtherStateAndDrawNothingYet) {
  const ShellId shell = StartGrouped();
  host_.posts.clear();
  tabs_.calls.clear();
  Collapse(shell, "g1", true);
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_collapse 100 g1 1"});
  EXPECT_EQ(PostsWith(shell, "\"type\":\"state\""), 0u);
}

// A group that holds every tab of the Browser. The framework refuses
// that collapse (phi_framework_impl.cc SetTabGroupCollapsed); Mac opens a
// fresh foreground tab first (tab_groups_proxy.cc:1359-1361), so the client
// opens the tab and then asks for the collapse.
TabsSnapshot GroupedAll() {
  TabsSnapshot snapshot = GroupedThree();
  snapshot.items[2].group_id = "g1";
  return snapshot;
}

TEST_F(GroupsTest, CollapsingAGroupWithEveryTabOpensANewTabFirst) {
  tabs_.windows[100] = GroupedAll();
  const ShellId shell = Start();
  tabs_.calls.clear();
  Collapse(shell, "g1", true);
  EXPECT_EQ(Calls(),
            (std::vector<std::string>{"open 100 ", "group_collapse 100 g1 1"}));
}

TEST_F(GroupsTest, TheMenuRowCollapsesAGroupWithEveryTabAfterANewTab) {
  tabs_.windows[100] = GroupedAll();
  const ShellId shell = Start();
  HeaderMenu(shell, "g1");
  tabs_.calls.clear();
  Choose(shell, "group_collapse");
  EXPECT_EQ(Calls(),
            (std::vector<std::string>{"open 100 ", "group_collapse 100 g1 1"}));
}

TEST_F(GroupsTest, CollapsingAGroupWithATabOutsideOpensNoTab) {
  const ShellId shell = StartGrouped();
  tabs_.calls.clear();
  Collapse(shell, "g1", true);
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_collapse 100 g1 1"});
}

TEST_F(GroupsTest, APinnedOrBookmarkTabOfTheStripIsAnOutsideTab) {
  TabsSnapshot snapshot = GroupedAll();
  snapshot.items[2].group_id.clear();
  snapshot.items[2].tag = "pin-1";
  tabs_.windows[100] = snapshot;
  const ShellId shell = Start();
  tabs_.calls.clear();
  Collapse(shell, "g1", true);
  EXPECT_EQ(tabs_.CountCalls("open"), 0);
}

TEST_F(GroupsTest, ExpandingAGroupWithEveryTabOpensNoTab) {
  TabsSnapshot snapshot = GroupedAll();
  snapshot.groups[0].collapsed = true;
  tabs_.windows[100] = snapshot;
  const ShellId shell = Start();
  tabs_.calls.clear();
  Collapse(shell, "g1", false);
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_collapse 100 g1 0"});
}

TEST_F(GroupsTest, ANewTabThatCouldNotOpenLeavesTheGroupAsItIs) {
  tabs_.windows[100] = GroupedAll();
  const ShellId shell = Start();
  tabs_.actions_succeed = false;
  tabs_.calls.clear();
  Collapse(shell, "g1", true);
  EXPECT_EQ(tabs_.CountCalls("group_collapse"), 0);
}

TEST_F(GroupsTest, ARefusedCollapseChangesNothing) {
  const ShellId shell = StartGrouped();
  tabs_.actions_succeed = false;
  host_.posts.clear();
  Collapse(shell, "g1", true);
  EXPECT_EQ(host_.posts.size(), 0u);
}

TEST_F(GroupsTest, APressOnAGroupThatIsNotListedSendsNothing) {
  const ShellId shell = StartGrouped();
  tabs_.calls.clear();
  Collapse(shell, "nope", true);
  Header(shell, "group_close", "nope");
  EXPECT_TRUE(Calls().empty());
}

TEST_F(GroupsTest, TheHoverButtonClosesTheGroupWithoutAQuestion) {
  const ShellId shell = StartGrouped();
  tabs_.calls.clear();
  Header(shell, "group_close", "g1");
  EXPECT_EQ(Calls(), std::vector<std::string>{"group_close 100 g1"});
  EXPECT_TRUE(LastOpen(shell, "dialog").empty());
}

}  // namespace
}  // namespace phi_client
